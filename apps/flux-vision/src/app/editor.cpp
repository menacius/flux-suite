#include "editor.h"

#include "core/audio/vst-rack.h"

#include "app-settings.h"
#include "catalog.h"
#include "workspace.h"

#include "core/media/probe.h"
#include "core/plugins.h"

#include "engine/plugins/plugin-manager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace flux::vision {

Editor *Editor::s_instance = nullptr;

namespace {
constexpr int kUndoSteps = 200;
}

Editor::Editor(std::shared_ptr<broadcaster::engine::D3D12Context> context)
{
    s_instance = this;
    VstRack::instance().open();
    const QString cache = Workspace::cachePath();
    m_sounds = std::make_shared<AudioCache>(cache);
    m_sounds->clean(60);
    /* Moved in the settings: what is in the folder before is of no use. */
    AppSettings *settings = AppSettings::instance();
    QStringList left = settings->value(QStringLiteral("cacheFoldersLeft")).toStringList();
    left.append(settings->value(QStringLiteral("cacheFolderUsed")).toString());
    for (const QString &before : std::as_const(left))
        if (!before.isEmpty() && before != cache)
            AudioCache::empty(before);
    settings->setValue(QStringLiteral("cacheFoldersLeft"), QStringList());
    settings->setValue(QStringLiteral("cacheFolderUsed"), cache);
    m_cacheFolder = cache;
    m_sounds->setLimit(qint64(cacheLimit()) << 30, true);
    m_sounds->setReady([this](const QString &) {
        QMetaObject::invokeMethod(this, [this] { emit drawn(); }, Qt::QueuedConnection);
    });
    const LUID luid = context->adapterLuid();
    m_motion = std::make_shared<MotionServer>(
        false, QStringLiteral("%1:%2").arg(ulong(luid.HighPart), 0, 16).arg(luid.LowPart, 0, 16));
    m_titleSounds = std::make_shared<TitleSounds>(m_motion, cache);
    m_titleSound = [sounds = m_titleSounds](const MediaItem &item, double until, bool exact) {
        return sounds->path(item, until, exact);
    };
    m_player = std::make_unique<Player>(context, m_sounds, m_motion, m_titleSound);
    applyAudio();
    m_player->speakers().setTold([this] {
        QMetaObject::invokeMethod(this, [this] {
            emit audioStateChanged();
            /* Once for each thing that goes wrong: not while it is tried again. */
            const QString problem = m_player->speakers().state().problem;
            if (!problem.isEmpty() && AppSettings::instance()->value(QStringLiteral("audioEngine")).toString().size())
                complain(tr("Sound: %1.").arg(problem));
        }, Qt::QueuedConnection);
    });
    m_motion->setArrived([this] {
        QMetaObject::invokeMethod(this, [this] {
            if (!m_player->playing())
                m_player->refresh();
        }, Qt::QueuedConnection);
    });
    connect(m_player.get(), &Player::ended, this, [this] {
        tick();
        emit playingChanged();
    }, Qt::QueuedConnection);
    connect(m_player.get(), &Player::shown, this, [this](int monitor) {
        if (monitor != Player::Program)
            return;
        const QStringList now = m_player->problems();
        if (now != m_problems) {
            m_problems = now;
            emit problemsChanged();
        }
    }, Qt::QueuedConnection);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this](const QString &file) {
        /* Flux Motion writes a new file in its place. */
        QTimer::singleShot(400, this, [this, file] {
            if (!QFileInfo::exists(file))
                return;
            m_watcher.addPath(file);
            /* Saved from a Flux Motion that opened it before the project was. */
            if (const QString to = m_movedGraphics.value(file); !to.isEmpty()) {
                QFile from(file), copy(to);
                if (from.open(QIODevice::ReadOnly) && copy.open(QIODevice::WriteOnly))
                    copy.write(from.readAll());
                return;
            }
            readParts({file});
            work({}, [motion = m_motion, file, this](Task &) -> Finish {
                MediaItem fresh;
                fresh.path = file;
                if (!motion->describe(fresh))
                    return {};
                return [this, file, fresh] {
                    const Project before = m_project;
                    for (MediaItem &item : m_project.media)
                        if (item.kind == MediaKind::Title && item.path == file) {
                            item.settings = fresh.settings;
                            item.duration = fresh.duration;
                            item.audio = fresh.audio;
                            m_thumbnails.removeIf([&](auto it) { return it.key().startsWith(item.id + QLatin1Char(' ')); });
                        }
                    changed(before);
                    m_player->refresh();
                };
            });
        });
    });
    m_ticker.setInterval(15);
    m_ticker.setTimerType(Qt::PreciseTimer);
    connect(&m_ticker, &QTimer::timeout, this, &Editor::tick);
    m_watch.setInterval(200);
    connect(&m_watch, &QTimer::timeout, this, &Editor::watchActivity);
    m_watch.start();
    m_settled.setSingleShot(true);
    m_settled.setInterval(700);
    connect(&m_settled, &QTimer::timeout, this, &Editor::dropStale);
    m_autosave.setSingleShot(true);
    m_autosave.setInterval(20000);
    connect(&m_autosave, &QTimer::timeout, this, &Editor::autosave);
    m_saving.setSingleShot(true);
    connect(&m_saving, &QTimer::timeout, this, [this] {
        if (!m_modified || m_path.isEmpty())
            return;
        if (m_dragging) /* in the middle of one: a little later */
            m_saving.start(2000);
        else
            save();
    });
    connect(AppSettings::instance(), &AppSettings::changed, this, &Editor::followAutosave);
    loadCatalog();
    newProject();
}

Editor::~Editor()
{
    VstRack::instance().halt();
    for (auto &[task, thread] : m_work) {
        task->stop = true;
        if (thread.joinable())
            thread.join();
    }
    m_player.reset();
    VstRack::instance().shut();
    m_motion->setArrived({});
    m_sounds->setReady({});
    /* Closed as it should be: there is nothing to bring back. */
    QFile::remove(recoveryPath());
    s_instance = nullptr;
}

Editor *Editor::create(QQmlEngine *, QJSEngine *)
{
    QJSEngine::setObjectOwnership(s_instance, QJSEngine::CppOwnership);
    return s_instance;
}

/* ---- the project's file ---- */

QString Editor::projectName() const
{
    return m_path.isEmpty() ? tr("Untitled") : QFileInfo(m_path).completeBaseName();
}

QStringList Editor::recent() const
{
    QStringList list;
    const QStringList kept = AppSettings::instance()->value(QStringLiteral("recentProjects")).toStringList();
    for (const QString &path : kept)
        if (QFileInfo::exists(path))
            list << path;
    return list;
}

void Editor::addRecent(const QString &path)
{
    QStringList list = recent();
    list.removeAll(path);
    list.prepend(path);
    AppSettings::instance()->setValue(QStringLiteral("recentProjects"), QVariant(list.mid(0, 12)));
    emit recentChanged();
}

void Editor::setProject(Project project, const QString &path, bool modified)
{
    m_player->pause();
    stopRecent();
    m_player->clearStills();
    m_sounds->release();
    m_project = std::move(project);
    plugins::resolve(m_project);
    m_path = path;
    m_modified = modified;
    m_saving.stop();
    m_movedGraphics.clear();
    m_undo.clear();
    m_redo.clear();
    m_merge.clear();
    m_dragging = false;
    m_selection.clear();
    m_transition = 0;
    m_caption = 0;
    m_reference = {};
    emit referenceChanged();
    emit captionChanged();
    m_thumbnails.clear();
    m_thumbnailsAsked.clear();
    m_thumbnailBytes = 0;
    m_settled.stop();
    m_staled.clear();
    m_scrubbing.clear();
    m_scrub.reset();
    m_source.clear();
    m_player->setSource({});
    m_position = 0;
    m_places.clear();
    m_before.clear();
    m_player->setProject(m_project);
    VstRack::instance().follow(m_project);
    updatePreview();
    m_player->seek(Player::Program, 0);
    watchTitles();
    emit fileChanged();
    emit historyChanged();
    emit mediaChanged();
    emit sequenceChanged();
    emit positionChanged();
    emit playingChanged();
    emit sourceChanged();
    emit sourceTimeChanged();
    emit selectionChanged();
    updateForm();
    updateMulticam();
    emit projectOpened();
}

void Editor::newProject()
{
    Project project;
    addSequence(project, edit::make_sequence(project, tr("Sequence 1"), 1920, 1080, {25, 1}, 3, 3));
    project.current = project.sequences.first().id;
    setProject(std::move(project), {}, false);
}

bool Editor::open(const QUrl &file) { return openPath(file.toLocalFile()); }

bool Editor::openPath(const QString &path)
{
    Project project;
    QString error;
    if (!load_project(path, project, &error)) {
        complain(tr("%1 could not be opened: %2").arg(QFileInfo(path).fileName(), error));
        return false;
    }
    if (!project.active() && !project.sequences.isEmpty())
        project.current = project.sequences.first().id;
    setProject(std::move(project), QFileInfo(path).absoluteFilePath(), false);
    addRecent(m_path);
    int missing = 0;
    for (const MediaItem &item : std::as_const(m_project.media))
        missing += !item.path.isEmpty() && !QFileInfo::exists(item.path);
    if (missing)
        complain(tr("%n file(s) of the project are missing. Right-click them in the project to find them.", nullptr, missing));
    return true;
}

bool Editor::save()
{
    keepPlugins();
    if (m_path.isEmpty()) {
        emit askedToSave();
        return false;
    }
    QString error;
    if (!save_project(m_path, m_project, &error)) {
        complain(tr("The project could not be saved: %1").arg(error));
        return false;
    }
    m_modified = false;
    m_autosave.stop();
    m_saving.stop();
    QFile::remove(recoveryPath());
    addRecent(m_path);
    emit fileChanged();
    return true;
}

bool Editor::saveAs(const QUrl &file)
{
    QString path = file.toLocalFile();
    if (path.isEmpty())
        return false;
    if (!path.endsWith(QLatin1Char('.') + QLatin1String(kProjectSuffix), Qt::CaseInsensitive))
        path += QLatin1Char('.') + QLatin1String(kProjectSuffix);
    /* Graphics put in before the project had a place go beside it. */
    const QString from = QDir(Workspace::dataRootPath() + QStringLiteral("/graphics")).absolutePath() + QLatin1Char('/');
    m_path = QFileInfo(path).absoluteFilePath();
    const QString to = graphicsFolder();
    const Project before = m_project;
    for (MediaItem &item : m_project.media) {
        if (item.kind != MediaKind::Title || !item.path.startsWith(from, Qt::CaseInsensitive))
            continue;
        const QString copy = to + QLatin1Char('/') + QFileInfo(item.path).fileName();
        QDir().mkpath(to);
        if (QFileInfo::exists(copy) || QFile::copy(item.path, copy)) {
            m_movedGraphics.insert(item.path, copy);
            item.path = copy;
        }
    }
    changed(before);
    return save();
}

QString Editor::recoveryPath() const { return Workspace::dataRootPath() + QStringLiteral("/recovery.") + QLatin1String(kProjectSuffix); }

QString Editor::recovered() const
{
    const QFileInfo file(recoveryPath());
    return file.exists() ? QLocale().toString(file.lastModified(), QLocale::ShortFormat) : QString();
}

void Editor::openRecovered()
{
    Project project;
    QString error;
    if (!load_project(recoveryPath(), project, &error)) {
        complain(error);
        return;
    }
    setProject(std::move(project), {}, true);
}

void Editor::dropRecovered() { QFile::remove(recoveryPath()); }

void Editor::autosave()
{
    if (!m_modified)
        return;
    QDir().mkpath(Workspace::dataRootPath());
    QString error;
    save_project(recoveryPath(), m_project, &error);
}

/* The project's own file, so long after the first change that is not in it. */
void Editor::followAutosave()
{
    const AppSettings *settings = AppSettings::instance();
    const QVariant minutes = settings->value(QStringLiteral("autosaveMinutes"));
    const int every = std::clamp(minutes.isValid() ? minutes.toInt() : 5, 1, 120) * 60000;
    if (!m_modified || m_path.isEmpty() || !settings->value(QStringLiteral("autosave")).toBool())
        m_saving.stop();
    else if (!m_saving.isActive() || m_savingEvery != every)
        m_saving.start(m_savingEvery = every);
}

/* ---- changes ---- */

/* Once, when a slider has come to rest: each of them is a whole sequence to draw. */
void Editor::dropStale()
{
    for (const QString &id : std::exchange(m_staled, {})) {
        const QString of = id + QLatin1Char(' ');
        m_thumbnails.removeIf([&](auto it) { return it.key().startsWith(of); });
        m_thumbnailsAsked.removeIf([&](auto it) { return it.key().startsWith(of); });
        emit pictureStale(id);
    }
}

void Editor::touch()
{
    /* The pictures of what holds this sequence are of how it was. */
    if (const Sequence *s = active())
        for (const MediaItem &item : std::as_const(m_project.media))
            if (!item.sequence.isEmpty() && (item.sequence == s->id || m_project.nests(s->id, item.sequence))) {
                m_staled.insert(item.id);
                m_settled.start();
            }
    if (!m_modified) {
        m_modified = true;
        emit fileChanged();
    }
    if (!m_autosave.isActive())
        m_autosave.start();
    if (!m_saving.isActive())
        followAutosave();
}

/* Tells everybody what is another than it was. */
void Editor::changed(const Project &before)
{
    const Sequence *was = before.active(), *is = active();
    const bool media = !(before.media == m_project.media) || before.bins != m_project.bins ||
                       before.sequences.size() != m_project.sequences.size() || before.current != m_project.current ||
                       (was && is && (was->name != is->name || (!m_dragging && was->length() != is->length())));
    const bool sequence = !was != !is || (was && is && !(*was == *is));
    if (!media && !sequence && before == m_project)
        return;
    m_player->setProject(m_project);
    VstRack::instance().follow(m_project);
    if (sequence) {
        if (was && is && (was->width != is->width || was->height != is->height || was->id != is->id))
            updatePreview();
        /* What was chosen may be gone. */
        const qsizetype chosen = m_selection.size();
        m_selection.removeIf([&](qint64 id) { return !is || !is->clip(id); });
        const Transition *x = chosenTransition();
        if (m_transition && !x)
            m_transition = 0;
        if (chosen != m_selection.size())
            emit selectionChanged();
        emit sequenceChanged();
    }
    if (media) {
        watchTitles();
        emit mediaChanged();
        if (!m_source.isEmpty() && !std::as_const(m_project).item(m_source)) {
            m_source.clear();
            m_player->setSource({});
        }
        emit sourceChanged();
    }
    updateForm();
    updateMulticam();
    if (!m_dragging)
        touch();
}

void Editor::change(const QString &name, const Change &what, const QString &merge)
{
    if (!active())
        return;
    if (m_dragging)
        endDrag(false);
    const Project before = m_project;
    const edit::Ids selection = m_selection;
    /* Only now, after the copy: this gives the project lists of its own.
     * Taken before it, what is changed would be shared with `before`. */
    Sequence *sequence = m_project.active();
    what(m_project, *sequence);
    update_multicams(m_project);
    if (before == m_project)
        return;
    if (merge.isEmpty() || merge != m_merge || m_undo.isEmpty()) {
        m_undo.append({before, selection, name});
        if (m_undo.size() > kUndoSteps)
            m_undo.removeFirst();
    }
    m_merge = merge;
    m_redo.clear();
    changed(before);
    emit historyChanged();
}

void Editor::beginDrag(const QString &name)
{
    m_dragging = true;
    m_dragBase = m_project;
    m_dragSelection = m_selection;
    m_dragName = name;
}

void Editor::drag(const Change &what)
{
    if (!m_dragging)
        return;
    const Project before = m_project;
    m_project = m_dragBase;
    if (Sequence *sequence = m_project.active())
        what(m_project, *sequence);
    update_multicams(m_project);
    changed(before);
}

void Editor::endDrag(bool keep)
{
    if (!m_dragging)
        return;
    const Project before = m_project;
    m_dragging = false;
    if (!keep) {
        m_project = m_dragBase;
        changed(before);
    } else if (!(m_dragBase == m_project)) {
        m_undo.append({m_dragBase, m_dragSelection, m_dragName});
        m_redo.clear();
        m_merge.clear();
        touch();
        emit historyChanged();
    }
    m_dragBase = {};
}

void Editor::undo()
{
    if (m_undo.isEmpty() || m_dragging)
        return;
    State state = m_undo.takeLast();
    m_redo.append({m_project, m_selection, state.name});
    const Project before = m_project;
    m_project = std::move(state.project);
    m_selection = state.selection;
    m_merge.clear();
    changed(before);
    emit selectionChanged();
    emit historyChanged();
}

void Editor::redo()
{
    if (m_redo.isEmpty() || m_dragging)
        return;
    State state = m_redo.takeLast();
    m_undo.append({m_project, m_selection, state.name});
    const Project before = m_project;
    m_project = std::move(state.project);
    m_selection = state.selection;
    m_merge.clear();
    changed(before);
    emit selectionChanged();
    emit historyChanged();
}

/* ---- choosing ---- */

edit::Ids Editor::together(const edit::Ids &clips) const
{
    const Sequence *sequence = active();
    return m_linking && sequence ? edit::linked(*sequence, clips) : clips;
}

void Editor::select(const edit::Ids &clips, bool add)
{
    edit::Ids now = add ? m_selection + clips : clips;
    if (now == m_selection && !m_transition)
        return;
    m_selection = now;
    m_transition = 0;
    m_merge.clear();
    emit selectionChanged();
    updateForm();
}

void Editor::selectTransition(qint64 id)
{
    m_selection.clear();
    m_transition = id;
    m_merge.clear();
    emit selectionChanged();
    updateForm();
}

const Clip *Editor::primary(const Track **track) const
{
    const Sequence *sequence = active();
    if (!sequence)
        return nullptr;
    const Clip *best = nullptr;
    /* Video from the top down, then audio. */
    const QList<int> video = sequence->rows(true), audio = sequence->rows(false);
    QList<int> rows(video.rbegin(), video.rend());
    rows += audio;
    for (const int row : std::as_const(rows))
        for (const Clip &clip : sequence->tracks[row].clips)
            if (m_selection.contains(clip.id)) {
                if (track)
                    *track = &sequence->tracks[row];
                best = &clip;
                return best;
            }
    return best;
}

/* Of a picture with its sound, the half the panel is at. */
const Clip *Editor::shownClip(const Track **track) const
{
    if (m_soundSide && active())
        for (const int row : active()->rows(false))
            for (const Clip &clip : active()->tracks[row].clips)
                if (m_selection.contains(clip.id)) {
                    if (track)
                        *track = &active()->tracks[row];
                    return &clip;
                }
    return primary(track);
}

void Editor::showSide(bool sound)
{
    if (m_soundSide == sound)
        return;
    m_soundSide = sound;
    m_merge.clear();
    updateForm();
}

const Transition *Editor::chosenTransition(const Track **track) const
{
    const Sequence *sequence = active();
    if (!sequence || !m_transition)
        return nullptr;
    for (const Track &t : sequence->tracks)
        for (const Transition &x : t.transitions)
            if (x.id == m_transition) {
                if (track)
                    *track = &t;
                return &x;
            }
    return nullptr;
}

/* ---- lists for the windows ---- */

QVariantMap Editor::sequence() const
{
    const Sequence *s = active();
    if (!s)
        return {};
    return {{QStringLiteral("id"), s->id},
            {QStringLiteral("name"), s->name},
            {QStringLiteral("multicam"), multicamOf(s->id) != nullptr},
            {QStringLiteral("width"), s->width},
            {QStringLiteral("height"), s->height},
            {QStringLiteral("fps"), s->rate.fps()},
            {QStringLiteral("length"), s->length()},
            {QStringLiteral("lengthText"), timecode(s->length(), s->rate)},
            {QStringLiteral("in"), s->in},
            {QStringLiteral("out"), s->out},
            {QStringLiteral("volume"), s->volume},
            {QStringLiteral("effects"), int(s->effects.size())}};
}

QVariantList Editor::sequences() const
{
    QVariantList list;
    for (const Sequence &s : m_project.sequences)
        list.append(QVariantMap{{QStringLiteral("id"), s.id},
                                {QStringLiteral("name"), s.name},
                                {QStringLiteral("multicam"), multicamOf(s.id) != nullptr},
                                {QStringLiteral("open"), s.id == m_project.current}});
    return list;
}

QVariantList Editor::tracks() const
{
    QVariantList list;
    int rows[2] = {0, 0};
    if (const Sequence *s = active())
        for (const Track &t : s->tracks)
            list.append(QVariantMap{{QStringLiteral("id"), t.id},
                                    {QStringLiteral("name"), t.name},
                                    {QStringLiteral("code"), QStringLiteral("%1%2").arg(QLatin1Char(t.video ? 'V' : 'A')).arg(++rows[t.video])},
                                    {QStringLiteral("video"), t.video},
                                    {QStringLiteral("locked"), t.locked},
                                    {QStringLiteral("hidden"), t.hidden},
                                    {QStringLiteral("mute"), t.mute},
                                    {QStringLiteral("solo"), t.solo},
                                    {QStringLiteral("sync"), t.sync},
                                    {QStringLiteral("target"), t.target},
                                    {QStringLiteral("volume"), t.volume},
                                    {QStringLiteral("pan"), t.pan},
                                    {QStringLiteral("effects"), int(t.effects.size())},
                                    {QStringLiteral("empty"), t.clips.isEmpty()}});
    return list;
}

QVariantMap Editor::clip() const
{
    const Track *track = nullptr;
    if (const Transition *x = chosenTransition(&track)) {
        const TransitionKind *kind = transition_kind(x->kind);
        return {{QStringLiteral("transition"), true},
                {QStringLiteral("id"), x->id},
                {QStringLiteral("name"), kind ? kind->name : x->kind},
                {QStringLiteral("video"), track->video}};
    }
    const Clip *c = shownClip(&track);
    const Sequence *s = active();
    if (!c)
        return {};
    const MediaItem *item = m_project.item(c->media);
    return {{QStringLiteral("id"), c->id},
            {QStringLiteral("name"), c->name.isEmpty() && item ? item->name : c->name},
            {QStringLiteral("media"), c->media},
            {QStringLiteral("kind"), item ? QLatin1String(media_kind_id(item->kind)) : QLatin1String()},
            {QStringLiteral("video"), track->video},
            {QStringLiteral("picture"), [this] {
                 const Track *on = nullptr;
                 return primary(&on) && on->video;
             }()},
            {QStringLiteral("sound"), !soundClips().isEmpty()},
            {QStringLiteral("enabled"), c->enabled},
            {QStringLiteral("speed"), c->speed * 100},
            {QStringLiteral("reverse"), c->reverse},
            {QStringLiteral("keepPitch"), c->settings.value(QStringLiteral("keep_pitch"), QStringLiteral("1")) == QLatin1String("1")},
            {QStringLiteral("linked"), c->link != 0},
            {QStringLiteral("start"), c->start},
            {QStringLiteral("end"), c->end()},
            {QStringLiteral("lengthText"), timecode(c->length, s->rate)},
            {QStringLiteral("startText"), timecode(c->start, s->rate)}};
}

/* ---- work away from the interface ---- */

QVariantMap Editor::task() const
{
    const QVariantList all = tasks();
    return all.isEmpty() ? QVariantMap{} : all.first().toMap();
}

QVariantList Editor::tasks() const
{
    QVariantList list;
    for (auto it = m_work.rbegin(); it != m_work.rend(); ++it) {
        const Task &task = *it->first;
        if (task.done || task.title.isEmpty())
            continue;
        const double progress = task.progress, seconds = double(task.since.elapsed()) / 1000;
        std::lock_guard lock(task.mutex);
        list.append(QVariantMap{{QStringLiteral("id"), task.id},
                                {QStringLiteral("title"), task.title},
                                {QStringLiteral("progress"), progress},
                                {QStringLiteral("at"), task.at},
                                {QStringLiteral("all"), task.all},
                                {QStringLiteral("name"), task.name},
                                {QStringLiteral("seconds"), std::floor(seconds)},
                                /* Only once it has gone on long enough to tell. */
                                {QStringLiteral("left"), progress > 0.03 && seconds > 3 ? std::ceil(seconds / progress - seconds) : -1.0},
                                {QStringLiteral("stopping"), task.stop.load()}});
    }
    return list;
}

void Editor::cancelTask(int id)
{
    for (const auto &[task, thread] : m_work)
        if (!task->done && (id ? task->id == id : task == m_task))
            task->stop = true;
    emit taskChanged();
}

void Editor::work(const QString &title, std::function<Finish(Task &)> job)
{
    std::erase_if(m_work, [](auto &w) {
        if (w.first.use_count() > 1)
            return false;
        w.second.join();
        return true;
    });
    auto task = std::make_shared<Task>();
    task->title = title;
    task->id = ++m_taskId;
    task->since.start();
    auto running = task;
    std::thread thread([this, running = std::move(running), job = std::move(job)]() mutable {
        Finish finish = job(*running);
        QMetaObject::invokeMethod(this, [this, of = running, finish = std::move(finish), stopped = running->stop.load()] {
            of->done = true;
            if (!of->title.isEmpty()) {
                if (m_task == of) {
                    m_task.reset();
                    for (const auto &[other, thread] : m_work)
                        if (!other->done && !other->title.isEmpty())
                            m_task = other;
                }
                emit taskChanged();
            }
            if (finish && !stopped)
                finish();
        }, Qt::QueuedConnection);
        running.reset();
    });
    if (!title.isEmpty())
        m_task = task;
    m_work.emplace_back(std::move(task), std::move(thread));
    if (!title.isEmpty()) {
        m_ticker.start();
        emit taskChanged();
    }
}

/* ---- plugins and what they add ---- */

void Editor::loadCatalog()
{
    catalog::load(m_videoEffects, m_audioEffects, m_plugins);
    emit catalogChanged();
}

QVariantList Editor::plugins() const { return m_plugins; }

QVariantMap Editor::effectKind(const QString &kind) const
{
    for (const QVariantList *list : {&m_videoEffects, &m_audioEffects})
        for (const QVariant &entry : *list)
            if (const QVariantMap map = entry.toMap(); map.value(QStringLiteral("kind")) == kind)
                return map;
    return {};
}

QVariantList Editor::transitions() const { return catalog::transitions(); }

} // namespace flux::vision
