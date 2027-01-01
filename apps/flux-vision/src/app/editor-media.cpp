/* The media of the project: files, graphics, sets, sequences; and playing. */

#include "editor.h"

#include "engine/media/asio-input.h"
#include "engine/media/audio-input.h"

#include "app-settings.h"
#include "workspace.h"

#include "core/media/probe.h"
#include "core/motion/new-title.h"

#include "flux-render/sets.h"

#include <QDataStream>
#include <QSaveFile>
#include <QThreadPool>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace flux::vision {

/* A text clip's settings that are its look, and not the clip's. */
static constexpr const char *kTextLook[] = {"font", "size", "bold", "italic", "color", "align", "leading", "tracking", "stroke",
                                            "stroke_color", "shadow", "box", "box_color", "box_opacity", "place"};

/* ---- lists ---- */

QVariantList Editor::media() const
{
    QSet<QString> used;
    for (const Sequence &s : m_project.sequences)
        for (const Track &track : s.tracks)
            for (const Clip &clip : track.clips)
                used.insert(clip.media);
    const Rate rate = active() ? active()->rate : Rate{};
    QVariantList list;
    for (const MediaItem &item : m_project.media) {
        const double duration = m_project.durationOf(item);
        QString info = item.info;
        if (item.kind == MediaKind::Sequence) {
            if (const Sequence *s = m_project.sequence(item.sequence))
                info = QStringLiteral("%1×%2 %3 fps").arg(s->width).arg(s->height).arg(s->rate.fps(), 0, 'g', 4);
        } else if (item.kind == MediaKind::Multicam) {
            info = tr("%n camera(s)", nullptr, int(item.angles.size()));
        } else if (item.kind == MediaKind::Title) {
            info = QStringLiteral("%1×%2").arg(item.width).arg(item.height);
        }
        list.append(QVariantMap{
            {QStringLiteral("id"), item.id},
            {QStringLiteral("name"), item.name},
            {QStringLiteral("kind"), QLatin1String(media_kind_id(item.kind))},
            {QStringLiteral("bin"), item.bin},
            {QStringLiteral("label"), item.label},
            {QStringLiteral("info"), info},
            {QStringLiteral("path"), QDir::toNativeSeparators(item.path)},
            {QStringLiteral("sequence"), item.sequence},
            {QStringLiteral("seconds"), duration},
            {QStringLiteral("duration"), duration > 0 ? timecode(rate.frames(duration), rate) : QString()},
            {QStringLiteral("video"), item.video},
            {QStringLiteral("audio"), item.audio},
            {QStringLiteral("color"), item.settings.value(QStringLiteral("color"))},
            {QStringLiteral("proxy"), item.settings.contains(QStringLiteral("proxy"))},
            {QStringLiteral("missing"), !item.path.isEmpty() && !QFileInfo::exists(item.path)},
            {QStringLiteral("used"), used.contains(item.id)},
            {QStringLiteral("in"), item.in},
            {QStringLiteral("out"), item.out},
            {QStringLiteral("poster"), item.settings.contains(QStringLiteral("poster"))
                                           ? item.settings.value(QStringLiteral("poster")).toDouble() : -1.0}});
    }
    return list;
}

QVariantList Editor::sets() const
{
    QVariantList list;
    for (const auto &set : render::builtin_sets()) {
        const QString id = QString::fromStdString(set.id);
        const QString picture = set.cameras.empty()
                                    ? QString()
                                    : QStringLiteral(":/virtual-sets/%1-%2.jpg").arg(id, QString::fromStdString(set.cameras.front().id));
        list.append(QVariantMap{{QStringLiteral("id"), id},
                                {QStringLiteral("name"), QString::fromStdString(set.name)},
                                {QStringLiteral("cameras"), int(set.cameras.size())},
                                {QStringLiteral("places"), int(set.places.size())},
                                {QStringLiteral("picture"), QFile::exists(picture) ? QStringLiteral("qrc") + picture : QString()}});
    }
    return list;
}

QStringList Editor::importFilters() const
{
    return {tr("Media and graphics (%1)").arg((media_patterns() + QStringList{QStringLiteral("*.fxmt"), QStringLiteral("*.fxmp"), QStringLiteral("*.fxmproj")}).join(QLatin1Char(' '))),
            tr("All files (*)")};
}

/* ---- putting things in ---- */

void Editor::addItem(Project &project, MediaItem &item)
{
    if (item.id.isEmpty())
        item.id = new_uuid();
    project.media.append(item);
}

void Editor::addSequence(Project &project, Sequence sequence)
{
    MediaItem item;
    item.kind = MediaKind::Sequence;
    item.name = sequence.name;
    item.sequence = sequence.id;
    item.video = item.audio = true;
    item.width = sequence.width;
    item.height = sequence.height;
    item.fps = sequence.rate.fps();
    project.sequences.append(std::move(sequence));
    addItem(project, item);
}

void Editor::importFiles(const QList<QUrl> &files, const QString &bin) { importWith(files, bin, {}); }

void Editor::importTo(const QList<QUrl> &files, qint64 track, qint64 frame, bool insert)
{
    importWith(files, {}, [this, track, frame, insert](const QStringList &media) { putMedia(media, track, frame, insert); });
}

void Editor::importWith(const QList<QUrl> &files, const QString &bin, std::function<void(const QStringList &)> then)
{
    QStringList paths;
    QMap<QString, QString> bins; /* a folder becomes one */
    for (const QUrl &url : files) {
        const QString path = url.isLocalFile() ? url.toLocalFile() : url.toString();
        const QFileInfo info(path);
        if (info.isDir()) {
            const QString name = bin.isEmpty() ? info.fileName() : bin + QLatin1Char('/') + info.fileName();
            QDirIterator it(path, media_patterns() + QStringList{QStringLiteral("*.fxmt"), QStringLiteral("*.fxmp"), QStringLiteral("*.fxmproj")}, QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString file = it.next();
                paths << file;
                bins[file] = name;
            }
        } else if (info.suffix().compare(QLatin1String(kProjectSuffix), Qt::CaseInsensitive) == 0) {
            openPath(path);
            return;
        } else if (info.exists()) {
            paths << path;
            bins[path] = bin;
        }
    }
    /* One file is in a project once. */
    QStringList known;
    paths.removeIf([&](const QString &path) {
        for (const MediaItem &item : std::as_const(m_project.media))
            if (item.path.compare(QFileInfo(path).absoluteFilePath(), Qt::CaseInsensitive) == 0) {
                known << item.id;
                return true;
            }
        return false;
    });
    paths.sort(Qt::CaseInsensitive);
    if (paths.isEmpty()) {
        if (then && !known.isEmpty())
            then(known);
        return;
    }
    work(tr("Importing…"), [this, paths, bins, known, then, motion = m_motion](Task &task) -> Finish {
        QList<MediaItem> items;
        QStringList problems;
        for (int i = 0; i < paths.size() && !task.stop; ++i) {
            task.step(i + 1, paths.size(), QFileInfo(paths[i]).fileName());
            MediaItem item;
            QString error;
            const QString suffix = QFileInfo(paths[i]).suffix().toLower();
            bool ok;
            if (suffix == QLatin1String("fxmt") || suffix == QLatin1String("fxmp") || suffix == QLatin1String("fxmproj")) {
                item.path = QFileInfo(paths[i]).absoluteFilePath();
                ok = motion->describe(item, &error);
            } else {
                ok = probe_media(paths[i], item, &error);
            }
            if (ok) {
                item.bin = bins.value(paths[i]);
                items.append(item);
            } else {
                problems << QFileInfo(paths[i]).fileName() + QStringLiteral(": ") + error;
            }
            task.progress = double(i + 1) / double(paths.size());
        }
        return [this, items, problems, known, then]() mutable {
            if (!items.isEmpty())
                change(tr("Import"), [&](Project &project, Sequence &) {
                    for (MediaItem &item : items) {
                        if (!item.bin.isEmpty() && !project.bins.contains(item.bin))
                            project.bins.append(item.bin);
                        addItem(project, item);
                    }
                });
            for (const MediaItem &item : std::as_const(items))
                if (item.audio && item.kind == MediaKind::File)
                    m_sounds->get(item.path);
            if (then) {
                for (const MediaItem &item : std::as_const(items))
                    known << item.id;
                then(known);
            }
            if (!problems.isEmpty())
                complain(problems.mid(0, 4).join(QLatin1Char('\n')));
        };
    });
}

void Editor::addBin(const QString &name)
{
    change(tr("New folder"), [&](Project &project, Sequence &) {
        QString made = name;
        for (int i = 2; project.bins.contains(made); ++i)
            made = QStringLiteral("%1 %2").arg(name).arg(i);
        project.bins.append(made);
    });
}

void Editor::renameBin(const QString &bin, const QString &name)
{
    if (name.trimmed().isEmpty() || m_project.bins.contains(name))
        return;
    change(tr("Rename"), [&](Project &project, Sequence &) {
        const auto renamed = [&](const QString &b) {
            return b == bin ? name : b.startsWith(bin + QLatin1Char('/')) ? name + b.mid(bin.size()) : b;
        };
        for (QString &b : project.bins)
            b = renamed(b);
        for (MediaItem &item : project.media)
            item.bin = renamed(item.bin);
    });
}

void Editor::removeBin(const QString &bin)
{
    /* What was in it stays in the project. */
    change(tr("Remove a folder"), [&](Project &project, Sequence &) {
        const auto in = [&](const QString &b) { return b == bin || b.startsWith(bin + QLatin1Char('/')); };
        project.bins.removeIf(in);
        for (MediaItem &item : project.media)
            if (in(item.bin))
                item.bin.clear();
    });
}

void Editor::moveToBin(const QStringList &media, const QString &bin)
{
    change(tr("Move to a folder"), [&](Project &project, Sequence &) {
        for (const QString &id : media)
            if (MediaItem *item = project.item(id))
                item->bin = bin;
    });
}

void Editor::renameMedia(const QString &media, const QString &name)
{
    if (name.trimmed().isEmpty())
        return;
    change(tr("Rename"), [&](Project &project, Sequence &) {
        if (MediaItem *item = project.item(media)) {
            item->name = name;
            if (Sequence *s = project.sequence(item->sequence))
                s->name = name;
        }
    });
}

void Editor::labelMedia(const QStringList &media, const QString &label)
{
    change(tr("Label"), [&](Project &project, Sequence &) {
        for (const QString &id : media)
            if (MediaItem *item = project.item(id))
                item->label = label;
    });
}

int Editor::uses(const QStringList &media) const
{
    int count = 0;
    for (const Sequence &s : m_project.sequences)
        for (const Track &track : s.tracks)
            for (const Clip &clip : track.clips)
                count += media.contains(clip.media);
    for (const MediaItem &item : m_project.media)
        for (const Angle &angle : item.angles)
            count += media.contains(angle.media);
    return count;
}

void Editor::removeMedia(const QStringList &media, bool evenIfUsed)
{
    if (!evenIfUsed && uses(media))
        return;
    change(tr("Remove from the project"), [&](Project &project, Sequence &) {
        QStringList sequences;
        for (const MediaItem &item : std::as_const(project.media))
            if (media.contains(item.id) && !item.sequence.isEmpty())
                sequences << item.sequence;
        /* One sequence stays. */
        if (sequences.size() >= project.sequences.size())
            sequences.removeAll(project.current);
        for (Sequence &s : project.sequences) {
            for (Track &track : s.tracks)
                track.clips.removeIf([&](const Clip &clip) { return media.contains(clip.media); });
            edit::settle(s);
        }
        project.sequences.removeIf([&](const Sequence &s) { return sequences.contains(s.id); });
        if (!project.active())
            project.current = project.sequences.first().id;
        project.media.removeIf([&](const MediaItem &item) {
            return media.contains(item.id) && (item.sequence.isEmpty() || sequences.contains(item.sequence));
        });
    });
}

void Editor::relink(const QString &media, const QUrl &file)
{
    const QString path = file.toLocalFile();
    const MediaItem *old = std::as_const(m_project).item(media);
    if (!old || path.isEmpty())
        return;
    /* The others that are missing are looked for beside it. */
    const QDir folder = QFileInfo(path).absoluteDir();
    QMap<QString, QString> found{{media, path}};
    for (const MediaItem &item : std::as_const(m_project.media))
        if (item.id != media && !item.path.isEmpty() && !QFileInfo::exists(item.path) &&
            folder.exists(QFileInfo(item.path).fileName()))
            found[item.id] = folder.filePath(QFileInfo(item.path).fileName());
    work(tr("Importing…"), [this, found, motion = m_motion, items = m_project.media](Task &) -> Finish {
        QMap<QString, MediaItem> fresh;
        QString error;
        for (const MediaItem &item : items) {
            if (!found.contains(item.id))
                continue;
            MediaItem now = item;
            now.path = QFileInfo(found.value(item.id)).absoluteFilePath();
            if (item.kind == MediaKind::Title ? motion->describe(now, &error) : probe_media(now.path, now, &error))
                fresh[item.id] = now;
        }
        return [this, fresh, error] {
            change(tr("Find a file"), [&](Project &project, Sequence &) {
                for (MediaItem &item : project.media)
                    if (fresh.contains(item.id))
                        item = fresh.value(item.id);
            });
            if (fresh.isEmpty())
                complain(error);
        };
    });
}

void Editor::reveal(const QString &media) const
{
    if (const MediaItem *item = m_project.item(media); item && !item->path.isEmpty())
        QProcess::startDetached(QStringLiteral("explorer.exe"),
                                {QStringLiteral("/select,") + QDir::toNativeSeparators(item->path)});
}

QString Editor::addMade(const QString &kind, const QString &color)
{
    MediaItem item;
    item.kind = media_kind_from_id(kind);
    item.video = true;
    if (item.kind == MediaKind::Color) {
        item.name = tr("Colour");
        item.settings[QStringLiteral("color")] = color.isEmpty() ? QStringLiteral("#1f3a68") : color;
    } else {
        item.name = item.kind == MediaKind::Bars ? tr("Bars") : tr("Adjustment layer");
    }
    item.id = new_uuid();
    change(tr("New item"), [&](Project &project, Sequence &) { addItem(project, item); });
    emit showMedia(item.id);
    return item.id;
}

void Editor::setMediaColor(const QString &media, const QString &color)
{
    change(tr("Colour"), [&](Project &project, Sequence &) {
        if (MediaItem *item = project.item(media))
            item->settings[QStringLiteral("color")] = color;
    }, QStringLiteral("media colour ") + media);
}

QString Editor::addSet(const QString &set)
{
    for (const auto &info : render::builtin_sets()) {
        if (info.id != set.toStdString())
            continue;
        MediaItem item;
        item.kind = MediaKind::VirtualSet;
        item.name = QString::fromStdString(info.name);
        item.video = true;
        item.id = new_uuid();
        item.settings[QStringLiteral("set")] = set;
        change(tr("Add a virtual set"), [&](Project &project, Sequence &) { addItem(project, item); });
        emit showMedia(item.id);
        return item.id;
    }
    return {};
}

/* ---- Flux Motion's ---- */

void Editor::loadTemplates()
{
    if (m_templatesLoading)
        return;
    m_templatesLoading = true;
    m_motionProblem.clear();
    emit templatesChanged();
    work({}, [this](Task &) -> Finish {
        QVariantList templates, titles;
        QString problem;
        {
            MotionServer store(true);
            const QJsonObject answer = store.ask({{"command", "templates"}});
            if (!answer.value("ok").toBool())
                problem = answer.value("error").toString();
            for (const QJsonValue &entry : answer.value("entries").toArray()) {
                const QJsonObject t = entry.toObject();
                templates.append(QVariantMap{{QStringLiteral("path"), t.value("path").toString()},
                                             {QStringLiteral("name"), t.value("title").toString()},
                                             {QStringLiteral("description"), t.value("description").toString()},
                                             {QStringLiteral("series"), t.value("series").toString()},
                                             {QStringLiteral("type"), t.value("type").toString()},
                                             {QStringLiteral("windows"), t.value("sceneWindows").toInt()},
                                             {QStringLiteral("picture"), QUrl::fromLocalFile(t.value("picture").toString()).toString()}});
            }
            if (problem.isEmpty())
                for (const QJsonValue &entry : store.ask({{"command", "titles"}}).value("titles").toArray()) {
                    const QJsonObject t = entry.toObject();
                    titles.append(QVariantMap{{QStringLiteral("id"), t.value("title").toString()},
                                              {QStringLiteral("name"), t.value("name").toString()},
                                              {QStringLiteral("cameras"), t.value("cameras").toArray().size()}});
                }
        }
        return [this, templates, titles, problem] {
            m_templates = templates;
            m_titlesList = titles;
            m_motionProblem = problem;
            m_templatesLoading = false;
            emit templatesChanged();
        };
    });
}

QString Editor::graphicsFolder()
{
    if (m_path.isEmpty())
        return Workspace::dataRootPath() + QStringLiteral("/graphics");
    const QFileInfo file(m_path);
    return file.absolutePath() + QLatin1Char('/') + file.completeBaseName() + QLatin1Char(' ') + tr("graphics");
}

void Editor::put(const QString &media, const QString &then)
{
    if (then == QLatin1String("source"))
        openSource(media);
    else if (then == QLatin1String("timeline"))
        putMedia({media}, 0, m_position, false);
    else
        emit showMedia(media);
}

/* A name that is not taken, in a folder that is there. */
static QString freeFile(const QString &folder, const QString &name, const QString &suffix)
{
    static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|]"));
    QString clean = name.trimmed();
    clean.replace(bad, QStringLiteral("_"));
    QDir().mkpath(folder);
    QString to = QStringLiteral("%1/%2.%3").arg(folder, clean, suffix);
    for (int i = 2; QFileInfo::exists(to); ++i)
        to = QStringLiteral("%1/%2 %3.%4").arg(folder, clean).arg(i).arg(suffix);
    return to;
}

/* A copy of the graphic goes beside the project, so that the project has all
 * it needs and an edit of the copy changes nothing else. */
void Editor::bringTitle(const QString &from, const QString &name, const QString &then, const QString &store)
{
    const QString folder = graphicsFolder();
    work(tr("Bringing the graphic…"), [this, from, name, then, store, folder, motion = m_motion](Task &) -> Finish {
        const QString suffix = store.isEmpty() ? QFileInfo(from).suffix() : QStringLiteral("fxmt");
        const QString to = freeFile(folder, name, suffix);
        QString error;
        bool ok = false;
        if (store.isEmpty()) {
            ok = QFile::copy(from, to);
            if (!ok)
                error = tr("The graphic could not be copied to %1").arg(folder);
            QFile::setPermissions(to, QFile::permissions(to) | QFile::WriteOwner);
        } else {
            MotionServer motionStore(true);
            const QJsonObject answer = motionStore.ask({{"command", "export"}, {"title", store}, {"out", to}});
            ok = answer.value("ok").toBool();
            error = answer.value("error").toString();
        }
        MediaItem item;
        item.path = to;
        item.name = name;
        ok = ok && motion->describe(item, &error);
        return [this, ok, item, then, error]() mutable {
            if (!ok) {
                complain(error);
                return;
            }
            item.id = new_uuid();
            change(tr("Add a graphic"), [&](Project &project, Sequence &) { addItem(project, item); });
            put(item.id, then);
        };
    });
}

void Editor::addTemplate(const QString &path, const QString &name, const QString &then) { bringTitle(path, name, then, {}); }
void Editor::addMotionTitle(const QString &id, const QString &name, const QString &then) { bringTitle({}, name, then, id); }

void Editor::editTitle(const QString &media)
{
    const MediaItem *item = std::as_const(m_project).item(media);
    if (!item || item->kind != MediaKind::Title)
        return;
    const QFileInfo file(item->path);
    if (file.suffix().compare(QLatin1String("fxmproj"), Qt::CaseInsensitive) == 0) {
        openInMotion(item->path);
        return;
    }
    /* Flux Motion saves only its projects where they are; a title it would
     * save under another name, and nothing would change here. So the graphic
     * becomes a project, beside the others. */
    const QString to = freeFile(graphicsFolder(), file.completeBaseName(), QStringLiteral("fxmproj"));
    if (!QFile::copy(item->path, to)) {
        complain(tr("The graphic could not be copied to %1").arg(QFileInfo(to).absolutePath()));
        return;
    }
    QFile::setPermissions(to, QFile::permissions(to) | QFile::WriteOwner);
    change(tr("Edit in Flux Motion"), [&](Project &project, Sequence &) {
        for (MediaItem &one : project.media)
            if (one.id == media)
                one.path = to;
    });
    openInMotion(to);
}

void Editor::openInMotion(const QString &path)
{
    const QFileInfo renderer(MotionServer::rendererPath());
    const QString program = renderer.absolutePath() + QStringLiteral("/Flux Motion.exe");
    if (!(QFileInfo(program).isFile() && QProcess::startDetached(program, {QDir::toNativeSeparators(path)}, renderer.absolutePath())) &&
        !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
        complain(tr("Flux Motion is not installed."));
}

/* What Flux Motion begins with: a text in the middle. */
static QByteArray blank_title()
{
    QFile file(QStringLiteral(":/new-graphic.json"));
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

/* As a file of its own among the project's graphics; empty when it is not. */
QString Editor::writeTitle(const QString &name, const QByteArray &title)
{
    const QString path = freeFile(graphicsFolder(), name, QStringLiteral("fxmproj"));
    QSaveFile file(path);
    if (!title.isEmpty() && file.open(QIODevice::WriteOnly) && file.write(title) == title.size() && file.commit())
        return path;
    complain(tr("The graphic could not be saved in %1").arg(QFileInfo(path).absolutePath()));
    return {};
}

/* Text clips become graphics of Flux Motion that look the same; the pieces of
 * one that was cut stay one graphic. clip 0: the chosen ones. */
void Editor::textToMotion(qint64 clip)
{
    struct Made {
        QString text;
        TextLook look;
        MediaItem item;
    };
    const Sequence &s = *active();
    QList<Made> all;
    QHash<qint64, qsizetype> which;
    for (const Track &track : s.tracks)
        for (const Clip &c : track.clips) {
            const MediaItem *item = std::as_const(m_project).item(c.media);
            if (track.locked || !item || item->kind != MediaKind::Text || (clip ? c.id != clip : !m_selection.contains(c.id)))
                continue;
            Made one{c.settings.value(QStringLiteral("text")), {}, {}};
            for (const char *name : kTextLook)
                if (const QString key = QLatin1String(name); c.settings.contains(key))
                    one.look.insert(key, c.settings.value(key));
            if (one.text.trimmed().isEmpty())
                continue;
            qsizetype at = 0;
            while (at < all.size() && !(all[at].text == one.text && all[at].look == one.look))
                ++at;
            if (at == all.size()) {
                one.item.name = c.name.isEmpty() ? one.text.simplified().left(40).trimmed() : c.name;
                all.append(one);
            }
            which.insert(c.id, at);
        }
    for (Made &one : all) {
        one.item.path = writeTitle(one.item.name, text_title(blank_title(), one.item.name, one.text, one.look, s.width, s.height, s.rate.fps()));
        if (one.item.path.isEmpty())
            return;
    }
    if (all.isEmpty()) {
        complain(tr("Choose a text clip with words in it."));
        return;
    }
    work(tr("Making the graphic…"), [this, all, which, sequence = s.id, motion = m_motion](Task &) mutable -> Finish {
        QString error;
        for (Made &one : all)
            if (!motion->describe(one.item, &error))
                return [this, error] { complain(error); };
        return [this, all, which, sequence]() mutable {
            change(tr("Text to Flux Motion"), [&](Project &project, Sequence &) {
                Sequence *s = project.sequence(sequence);
                if (!s)
                    return;
                for (Made &one : all)
                    addItem(project, one.item);
                for (auto it = which.cbegin(); it != which.cend(); ++it) {
                    Clip *c = s->clip(it.key());
                    const MediaItem *was = c ? std::as_const(project).item(c->media) : nullptr;
                    if (!was || was->kind != MediaKind::Text)
                        continue;
                    c->media = all[it.value()].item.id;
                    c->name.clear();
                    c->settings.remove(QStringLiteral("text"));
                    for (const char *name : kTextLook)
                        c->settings.remove(QLatin1String(name));
                }
            });
            if (all.size() == 1)
                openInMotion(all.first().item.path);
            else
                inform(tr("%n graphic(s) made.", nullptr, int(all.size())));
        };
    });
}

void Editor::newGraphic(const QString &name, const QString &bin)
{
    const Sequence &s = *active();
    const QString path = writeTitle(name, new_title(blank_title(), name, s.width, s.height, s.rate.fps()));
    if (path.isEmpty())
        return;
    openInMotion(path);
    work(tr("New graphic…"), [this, path, name, bin, motion = m_motion](Task &) -> Finish {
        MediaItem item;
        item.path = path;
        item.name = name;
        QString error;
        const bool ok = motion->describe(item, &error);
        return [this, ok, item, bin, error]() mutable {
            if (!ok) {
                complain(error);
                return;
            }
            item.id = new_uuid();
            item.bin = bin;
            change(tr("New graphic"), [&](Project &project, Sequence &) { addItem(project, item); });
            emit showMedia(item.id);
        };
    });
}

/* Away from the interface: a graphic can be large. */
void Editor::readParts(const QStringList &files)
{
    if (files.isEmpty())
        return;
    for (const QString &file : files)
        if (!m_titleParts.contains(file))
            m_titleParts.insert(file, {});
    work({}, [this, files](Task &task) -> Finish {
        QHash<QString, TitleParts> read;
        for (const QString &file : files)
            if (!task.stop)
                read.insert(file, title_parts(file));
        return [this, read] {
            m_titleParts.insert(read);
            emit drawn();
        };
    });
}

void Editor::watchTitles()
{
    QStringList files;
    for (const MediaItem &item : std::as_const(m_project.media))
        if (item.kind == MediaKind::Title && QFileInfo::exists(item.path))
            files << item.path;
    QStringList fresh = files;
    fresh.removeIf([this](const QString &file) { return m_titleParts.contains(file); });
    fresh.removeDuplicates();
    readParts(fresh);
    for (auto it = m_movedGraphics.cbegin(); it != m_movedGraphics.cend(); ++it)
        if (QFileInfo::exists(it.key()) && files.contains(it.value()))
            files << it.key();
    const QStringList watched = m_watcher.files();
    if (files == watched)
        return;
    if (!watched.isEmpty())
        m_watcher.removePaths(watched);
    if (!files.isEmpty())
        m_watcher.addPaths(files);
}

/* ---- sequences ---- */

void Editor::newSequence(const QString &name, int width, int height, double fps, int video, int audio)
{
    change(tr("New sequence"), [&](Project &project, Sequence &) {
        Sequence s = edit::make_sequence(project, name.trimmed().isEmpty() ? tr("Sequence %1").arg(project.sequences.size() + 1) : name,
                                         std::clamp(width, 16, 8192) & ~1, std::clamp(height, 16, 8192) & ~1, Rate::of(fps),
                                         std::clamp(video, 1, 32), std::clamp(audio, 0, 32));
        const QString id = s.id;
        addSequence(project, std::move(s));
        project.current = id;
    });
    seek(0);
}

void Editor::newSequenceFrom(const QStringList &media)
{
    const MediaItem *item = nullptr;
    for (const QString &id : media)
        if (const MediaItem *i = std::as_const(m_project).item(id); i && (!item || (!item->video && i->video)))
            item = i;
    if (!item)
        return;
    const Sequence *now = active();
    const QString name = QFileInfo(item->name).completeBaseName();
    const bool sized = item->width > 0 && item->height > 0;
    newSequence(name, sized ? item->width : now->width, sized ? item->height : now->height,
                item->fps > 0 ? item->fps : now->rate.fps(), 3, 3);
    putMedia(media, 0, 0, false);
}

void Editor::openSequence(const QString &id)
{
    if (id == m_project.current || !std::as_const(m_project).sequence(id))
        return;
    /* A press that became a double click may have begun one. */
    if (m_dragging)
        endDrag(false);
    m_player->pause();
    m_places[m_project.current] = m_position;
    const Project before = m_project;
    m_project.current = id;
    m_selection.clear();
    m_transition = 0;
    m_merge.clear();
    changed(before);
    emit selectionChanged();
    seek(std::min(m_places.value(id), active()->length()));
}

const MediaItem *Editor::multicamOf(const QString &sequence) const
{
    for (const MediaItem &item : m_project.media)
        if (item.kind == MediaKind::Multicam && !sequence.isEmpty() && item.sequence == sequence)
            return &item;
    return nullptr;
}

void Editor::openMulticam(const QString &media)
{
    const MediaItem *item = std::as_const(m_project).item(media);
    if (!item || item->kind != MediaKind::Multicam)
        return;
    /* On the same moment, when the playhead is on such a clip. */
    const Sequence *s = active();
    double seconds = -1;
    for (const Track &track : s->tracks)
        if (const Clip *clip = track.clipAt(m_position); clip && clip->media == media)
            seconds = clip->mediaTime(double(m_position), s->rate);
    if (item->sequence.isEmpty())
        change(tr("Open the multicam clip"), [&](Project &project, Sequence &) { open_multicam(project, media); });
    const QString id = std::as_const(m_project).item(media)->sequence;
    if (id == m_project.current)
        return;
    if (!multicamOf(m_project.current))
        m_before = m_project.current;
    openSequence(id);
    if (seconds >= 0)
        seek(std::min(active()->rate.framesFloor(seconds + 1e-6), active()->length()));
}

void Editor::closeMulticam()
{
    if (!multicamOf(m_project.current))
        return;
    QString to = std::as_const(m_project).sequence(m_before) ? m_before : QString();
    for (const Sequence &s : std::as_const(m_project.sequences))
        if (to.isEmpty() && !multicamOf(s.id))
            to = s.id;
    if (to.isEmpty())
        inform(tr("There is no other sequence to go back to."));
    else
        openSequence(to);
}

void Editor::setSequence(const QString &name, int width, int height, double fps)
{
    change(tr("Sequence settings"), [&](Project &project, Sequence &s) {
        s.name = name;
        s.width = std::clamp(width, 16, 8192) & ~1;
        s.height = std::clamp(height, 16, 8192) & ~1;
        const Rate rate = Rate::of(fps);
        if (!(rate == s.rate)) {
            /* Everything stays where it was in time. */
            const Rate old = s.rate;
            const auto to = [&](qint64 frame) { return frame < 0 ? frame : rate.frames(old.seconds(frame)); };
            for (Track &track : s.tracks) {
                for (Clip &clip : track.clips) {
                    const qint64 end = to(clip.end());
                    clip.start = to(clip.start);
                    clip.length = std::max<qint64>(1, end - clip.start);
                }
                for (Transition &x : track.transitions) {
                    x.at = to(x.at);
                    x.before = x.before ? std::max<qint64>(1, to(x.before)) : 0;
                    x.after = x.after ? std::max<qint64>(1, to(x.after)) : 0;
                }
            }
            for (Marker &marker : s.markers) {
                marker.frame = to(marker.frame);
                marker.length = to(marker.length);
            }
            s.in = to(s.in);
            s.out = to(s.out);
            s.rate = rate;
            edit::settle(s);
        }
        for (MediaItem &item : project.media)
            if (item.sequence == s.id) {
                item.name = name;
                item.width = s.width;
                item.height = s.height;
                item.fps = s.rate.fps();
            }
    });
    seek(std::min(m_position, active()->length()));
}

/* ---- tracks ---- */

void Editor::addTrack(bool video)
{
    change(tr("Add a track"), [&](Project &project, Sequence &s) { edit::add_track(project, s, video); });
}

void Editor::removeTrack(qint64 id)
{
    change(tr("Remove a track"), [&](Project &, Sequence &s) {
        const Track *track = std::as_const(s).track(id);
        if (!track || s.rows(track->video).size() < 2)
            return;
        s.tracks.removeIf([&](const Track &t) { return t.id == id; });
        edit::name_tracks(s);
    });
}

void Editor::setTrack(qint64 id, const QString &what, const QVariant &value, bool live)
{
    change(tr("Track settings"), [&](Project &, Sequence &s) {
        Track *t = s.track(id);
        if (!t)
            return;
        const bool on = value.toBool();
        if (what == QLatin1String("name") && !value.toString().trimmed().isEmpty())
            t->name = value.toString().trimmed();
        else if (what == QLatin1String("locked"))
            t->locked = on;
        else if (what == QLatin1String("hidden"))
            t->hidden = on;
        else if (what == QLatin1String("mute"))
            t->mute = on;
        else if (what == QLatin1String("solo"))
            t->solo = on;
        else if (what == QLatin1String("sync"))
            t->sync = on;
        else if (what == QLatin1String("target"))
            t->target = on;
        else if (what == QLatin1String("volume"))
            t->volume = value.toDouble();
        else if (what == QLatin1String("pan"))
            t->pan = value.toDouble();
        else if (what == QLatin1String("height"))
            t->height = value.toInt();
    }, QStringLiteral("track %1 %2").arg(id).arg(what));
    if (!live)
        endMerge();
}

void Editor::setMasterVolume(double db, bool live)
{
    change(tr("Master volume"), [&](Project &, Sequence &s) { s.volume = db; }, QStringLiteral("master"));
    if (!live)
        endMerge();
}

QVariantList Editor::trackEffects(qint64 track) const
{
    QVariantList list;
    const Sequence *s = active();
    const Track *t = s ? s->track(track) : nullptr;
    if (!s || (track && !t))
        return list;
    for (const Effect &effect : track ? t->effects : s->effects) {
        const QVariantMap kind = effectKind(effect.kind);
        QVariantMap values;
        for (auto it = effect.params.begin(); it != effect.params.end(); ++it)
            values[it.key()] = it->value;
        list.append(QVariantMap{{QStringLiteral("id"), effect.id},
                                {QStringLiteral("label"), kind.isEmpty() ? effect.kind : kind.value(QStringLiteral("label")).toString()},
                                {QStringLiteral("enabled"), effect.enabled},
                                {QStringLiteral("params"), kind.value(QStringLiteral("params"))},
                                {QStringLiteral("values"), values}});
    }
    return list;
}

void Editor::trackEffect(qint64 track, const QString &what, qint64 id, const QVariant &value, const QString &key, bool live)
{
    change(tr("Track effects"), [&](Project &project, Sequence &s) {
        Track *t = track ? s.track(track) : nullptr;
        if (track && !t)
            return;
        QList<Effect> &effects = t ? t->effects : s.effects;
        if (what == QLatin1String("add")) {
            const QVariantMap kind = effectKind(value.toString());
            Effect effect;
            effect.id = project.newId();
            effect.kind = value.toString();
            const QVariantMap text = kind.value(QStringLiteral("text")).toMap();
            for (auto it = text.begin(); it != text.end(); ++it)
                effect.text[it.key()] = it.value().toString();
            for (const QVariant &p : kind.value(QStringLiteral("params")).toList())
                if (p.toMap().value(QStringLiteral("type")) != QLatin1String("vsteditor"))
                    effect.params[p.toMap().value(QStringLiteral("key")).toString()] = Param(p.toMap().value(QStringLiteral("value")).toDouble());
            effects.append(effect);
            return;
        }
        for (int i = 0; i < effects.size(); ++i) {
            if (std::as_const(effects)[i].id != id)
                continue;
            if (what == QLatin1String("remove"))
                effects.removeAt(i);
            else if (what == QLatin1String("toggle"))
                effects[i].enabled = !effects[i].enabled;
            else if (what == QLatin1String("set"))
                effects[i].params[key] = Param(value.toDouble());
            else if (what == QLatin1String("up") && i > 0)
                effects.move(i, i - 1);
            else if (what == QLatin1String("down") && i + 1 < effects.size())
                effects.move(i, i + 1);
            return;
        }
    }, what == QLatin1String("set") ? QStringLiteral("track effect %1 %2").arg(id).arg(key) : QString());
    if (!live)
        endMerge();
}

/* ---- playing ---- */

bool Editor::playing() const { return m_player->playing() && m_player->playingMonitor() == Player::Program; }
bool Editor::sourcePlaying() const { return m_player->playing() && m_player->playingMonitor() == Player::Source; }
double Editor::speed() const { return m_player->playing() ? m_player->speed() : 0; }
QString Editor::positionText() const { return active() ? timecode(m_position, active()->rate) : QString(); }
QString Editor::timecodeOf(qint64 frame) const { return active() ? timecode(frame, active()->rate) : QString(); }

void Editor::tick()
{
    /* As often as the eye follows a number. */
    if (m_task && (!m_taskShown.isValid() || m_taskShown.elapsed() >= 100)) {
        m_taskShown.start();
        emit taskChanged();
    }
    const Sequence *s = active();
    const qint64 now = s ? s->rate.framesFloor(m_player->position(Player::Program) + 1e-6) : 0;
    if (now != m_position) {
        m_position = now;
        emit positionChanged();
        updateMulticam();
        if (!m_keyed.isEmpty())
            updateValues();
    }
    const double source = m_player->position(Player::Source);
    if (source != m_sourceTime) {
        m_sourceTime = source;
        emit sourceTimeChanged();
    }
    if (!m_player->playing() && !m_task)
        m_ticker.stop();
}

void Editor::seek(qint64 frame, bool sound)
{
    const Sequence *s = active();
    if (!s)
        return;
    frame = std::max<qint64>(0, frame);
    m_player->seek(Player::Program, s->rate.seconds(frame));
    if (sound)
        m_player->blip(Player::Program, s->rate.seconds(frame));
    if (frame != m_position) {
        m_position = frame;
        m_merge.clear();
        emit positionChanged();
        updateValues();
        updateMulticam();
    }
}

void Editor::step(int frames)
{
    if (playing())
        stop();
    seek(m_position + frames, true);
}

void Editor::stop()
{
    m_player->pause();
    tick();
    emit playingChanged();
}

void Editor::togglePlay()
{
    if (playing()) {
        stop();
        if (m_return)
            seek(qint64(m_goal));
        m_return = false;
        return;
    }
    const Sequence *s = active();
    if (!s || s->length() < 1)
        return;
    if (m_player->playing())
        m_player->pause();
    if (m_position >= s->length() - 1)
        seek(m_loop && s->in >= 0 ? s->in : 0);
    const qint64 in = m_loop && s->in >= 0 ? s->in : 0, out = m_loop && s->out > in ? s->out : s->length();
    m_return = false;
    m_player->play(Player::Program, 1, s->rate.seconds(in), s->rate.seconds(out), m_loop);
    m_ticker.start();
    emit playingChanged();
}

void Editor::shuttle(int direction)
{
    if (direction == 0) {
        stop();
        return;
    }
    const Sequence *s = active();
    if (!s || s->length() < 1)
        return;
    double speed = direction;
    if (playing()) {
        const double now = m_player->speed();
        speed = now * direction > 0 ? std::clamp(now * 2, -32.0, 32.0) : direction;
    }
    m_player->play(Player::Program, speed, 0, s->rate.seconds(s->length()), false);
    m_ticker.start();
    emit playingChanged();
}

void Editor::playAround()
{
    const Sequence *s = active();
    if (!s)
        return;
    const qint64 around = s->rate.frames(2), from = std::max<qint64>(0, m_position - around);
    m_goal = double(m_position);
    seek(from);
    m_player->play(Player::Program, 1, s->rate.seconds(from), s->rate.seconds(std::min(s->length(), qint64(m_goal) + around)), false);
    m_return = true;
    m_ticker.start();
    emit playingChanged();
}

void Editor::playInOut()
{
    const Sequence *s = active();
    if (!s)
        return;
    const qint64 in = std::max<qint64>(0, s->in), out = s->out > in ? s->out : s->length();
    seek(in);
    m_player->play(Player::Program, 1, s->rate.seconds(in), s->rate.seconds(out), m_loop);
    m_ticker.start();
    emit playingChanged();
}

void Editor::goEdit(int direction)
{
    const Sequence *s = active();
    if (!s)
        return;
    qint64 best = -1;
    bool any = false;
    for (const Track &track : s->tracks)
        any = any || track.target;
    for (const Track &track : s->tracks) {
        if (any && !track.target)
            continue;
        for (const Clip &clip : track.clips)
            for (const qint64 edge : {clip.start, clip.end()})
                if (direction > 0 ? edge > m_position && (best < 0 || edge < best) : edge < m_position && edge > best)
                    best = edge;
    }
    if (best >= 0)
        seek(best);
    else if (direction < 0)
        seek(0);
}

void Editor::goMarker(int direction)
{
    qint64 best = -1;
    for (const Marker &marker : active()->markers)
        if (direction > 0 ? marker.frame > m_position && (best < 0 || marker.frame < best)
                          : marker.frame < m_position && marker.frame > best)
            best = marker.frame;
    if (best >= 0)
        seek(best);
}

void Editor::goStart() { seek(0); }
void Editor::goEnd() { seek(active()->length()); }

bool Editor::goTo(const QString &text)
{
    const qint64 frame = parse_timecode(text, active()->rate, m_position);
    if (frame < 0)
        return false;
    seek(frame);
    return true;
}

void Editor::mark(const QString &what)
{
    qint64 from = m_position, to = m_position + 1;
    if (what == QLatin1String("clip")) {
        from = edit::kEndless;
        to = 0;
        for (const Track &track : active()->tracks)
            for (const Clip &clip : track.clips)
                if (m_selection.contains(clip.id) ||
                    (m_selection.isEmpty() && track.target && clip.start <= m_position && clip.end() > m_position)) {
                    from = std::min(from, clip.start);
                    to = std::max(to, clip.end());
                }
        if (to <= from)
            return;
    }
    change(tr("In and out"), [&](Project &, Sequence &s) {
        if (what == QLatin1String("clear")) {
            s.in = s.out = -1;
            return;
        }
        if (what == QLatin1String("clearIn") || what == QLatin1String("clearOut")) {
            (what == QLatin1String("clearIn") ? s.in : s.out) = -1;
            return;
        }
        if (what != QLatin1String("out")) {
            s.in = from;
            if (s.out >= 0 && s.out <= s.in)
                s.out = -1;
        }
        if (what != QLatin1String("in")) {
            s.out = to;
            if (s.in >= s.out)
                s.in = -1;
        }
    });
}

void Editor::addMarker()
{
    const qint64 at = m_position;
    change(tr("Add a marker"), [&](Project &project, Sequence &s) {
        for (const Marker &marker : std::as_const(s.markers))
            if (marker.frame == at)
                return;
        Marker marker;
        marker.id = project.newId();
        marker.frame = at;
        s.markers.append(marker);
        std::sort(s.markers.begin(), s.markers.end(), [](const Marker &a, const Marker &b) { return a.frame < b.frame; });
    });
}

void Editor::setMarker(qint64 id, const QString &name, const QString &comment, const QString &color)
{
    change(tr("Marker"), [&](Project &, Sequence &s) {
        for (Marker &marker : s.markers)
            if (marker.id == id) {
                marker.name = name;
                marker.comment = comment;
                marker.color = color;
            }
    });
}

void Editor::removeMarker(qint64 id)
{
    change(tr("Remove a marker"), [&](Project &, Sequence &s) {
        s.markers.removeIf([&](const Marker &marker) { return !id || marker.id == id; });
    });
}

QVariantList Editor::markers() const
{
    QVariantList list;
    if (const Sequence *s = active())
        for (const Marker &marker : s->markers)
            list.append(QVariantMap{{QStringLiteral("id"), marker.id},
                                    {QStringLiteral("frame"), marker.frame},
                                    {QStringLiteral("time"), timecode(marker.frame, s->rate)},
                                    {QStringLiteral("name"), marker.name},
                                    {QStringLiteral("comment"), marker.comment},
                                    {QStringLiteral("color"), marker.color}});
    return list;
}

QVariantMap Editor::meters()
{
    const auto db = [](float v) { return v > 1e-5f ? 20.0 * std::log10(double(v)) : -100.0; };
    QVariantMap out;
    for (const auto &[track, peak] : m_player->peaks())
        out[QString::number(track)] = QVariantList{db(peak.left), db(peak.right)};
    return out;
}

void Editor::updatePreview()
{
    const Sequence *s = active();
    if (!s)
        return;
    m_player->setSize(Player::Program, std::max(16, s->width / m_quality), std::max(16, s->height / m_quality));
}

void Editor::setPreviewQuality(int divisor)
{
    divisor = std::clamp(divisor, 1, 8);
    if (divisor == m_quality)
        return;
    m_quality = divisor;
    updatePreview();
    emit previewQualityChanged();
}

QVariantList Editor::audioDevices(const QString &engine) const
{
    if (engine == QLatin1String("asio")) {
        QVariantList drivers;
        for (const auto &device : broadcaster::media::list_asio_devices())
            drivers.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(device.id)},
                                       {QStringLiteral("label"), QString::fromStdString(device.name)}});
        return drivers;
    }
    QVariantList list{QVariantMap{{QStringLiteral("id"), QString()}, {QStringLiteral("label"), tr("Windows' default")}}};
    for (const auto &device : broadcaster::media::list_audio_devices(true))
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(device.id)},
                                {QStringLiteral("label"), QString::fromStdString(device.name)}});
    return list;
}

QVariantList Editor::microphones() const
{
    QVariantList list{QVariantMap{{QStringLiteral("id"), QString()}, {QStringLiteral("label"), tr("Windows' default")}}};
    for (const auto &device : broadcaster::media::list_audio_devices(false))
        list.append(QVariantMap{{QStringLiteral("id"), QString::fromStdString(device.id)},
                                {QStringLiteral("label"), QString::fromStdString(device.name)}});
    return list;
}

void Editor::setAudioDevice(const QString &id)
{
    const bool asio = AppSettings::instance()->value(QStringLiteral("audioEngine")).toString() == QLatin1String("asio");
    AppSettings::instance()->setValue(asio ? QStringLiteral("asioDevice") : QStringLiteral("audioDevice"), id);
    if (asio)
        AppSettings::instance()->setValue(QStringLiteral("asioOutput"), 0);
    applyAudio();
}

void Editor::setAudioEngine(const QString &engine)
{
    AppSettings *settings = AppSettings::instance();
    settings->setValue(QStringLiteral("audioEngine"), engine);
    if (engine == QLatin1String("asio") && settings->value(QStringLiteral("asioDevice")).toString().isEmpty())
        if (const auto drivers = broadcaster::media::list_asio_devices(); !drivers.empty())
            settings->setValue(QStringLiteral("asioDevice"), QString::fromStdString(drivers.front().id));
    applyAudio();
}

void Editor::setAudioOutput(int channel)
{
    AppSettings::instance()->setValue(QStringLiteral("asioOutput"), channel);
    applyAudio();
}

void Editor::applyAudio()
{
    const AppSettings *settings = AppSettings::instance();
    const QString engine = settings->value(QStringLiteral("audioEngine")).toString();
    AudioOut::Choice choice;
    if (engine == QLatin1String("asio")) {
        choice.engine = AudioOut::Engine::Asio;
        choice.id = settings->value(QStringLiteral("asioDevice")).toString();
        choice.channel = settings->value(QStringLiteral("asioOutput")).toInt();
    } else {
        choice.engine = engine == QLatin1String("exclusive") ? AudioOut::Engine::Exclusive : AudioOut::Engine::Shared;
        choice.id = settings->value(QStringLiteral("audioDevice")).toString();
    }
    m_player->speakers().setDevice(choice);
}

QVariantMap Editor::audioState() const
{
    const AudioOut::State state = m_player->speakers().state();
    return {{QStringLiteral("open"), state.open},
            {QStringLiteral("problem"), state.problem},
            {QStringLiteral("buffer"), state.buffer},
            {QStringLiteral("latency"), state.latency * 1000},
            {QStringLiteral("outputs"), state.outputs}};
}

void Editor::setCacheFolder(const QString &folder)
{
    AppSettings *settings = AppSettings::instance();
    settings->setValue(QStringLiteral("cacheFolder"), folder);
    const QString now = Workspace::cachePath();
    if (now == m_cacheFolder)
        return;
    /* What the sounds in use are in goes at the next start. */
    QStringList left = settings->value(QStringLiteral("cacheFoldersLeft")).toStringList();
    if (!left.contains(m_cacheFolder))
        left.append(m_cacheFolder);
    settings->setValue(QStringLiteral("cacheFoldersLeft"), left);
    m_cacheFolder = now;
    m_sounds->setFolder(now);
}

QVariantMap Editor::cacheSizes() const
{
    const auto sum = [](const QString &folder, const QString &names) {
        double bytes = 0;
        for (const QFileInfo &file : QDir(folder).entryInfoList({names}, QDir::Files))
            bytes += double(file.size());
        return bytes;
    };
    const double sound = sum(m_cacheFolder, QStringLiteral("*.fvsnd*")), pictures = sum(m_cacheFolder, QStringLiteral("thumb-*.jpg")),
                 graphics = sum(m_cacheFolder, QStringLiteral("title-*.wav*"));
    return {{QStringLiteral("sound"), sound},
            {QStringLiteral("pictures"), pictures},
            {QStringLiteral("graphics"), graphics},
            {QStringLiteral("all"), sound + pictures + graphics},
            {QStringLiteral("proxies"), sum(proxyFolder(), QStringLiteral("*.mov*"))}};
}

void Editor::openCacheFolder() const { QDesktopServices::openUrl(QUrl::fromLocalFile(m_cacheFolder)); }

int Editor::cacheLimit() const
{
    const QVariant limit = AppSettings::instance()->value(QStringLiteral("cacheLimit"));
    return limit.isValid() ? std::max(0, limit.toInt()) : 20;
}

void Editor::setCacheLimit(int gigabytes)
{
    AppSettings::instance()->setValue(QStringLiteral("cacheLimit"), gigabytes);
    m_sounds->setLimit(qint64(gigabytes) << 30);
}

void Editor::saveFrame(const QUrl &file)
{
    const Sequence *s = active();
    Shot shot;
    shot.project = m_project;
    shot.id = s->id;
    shot.frame = m_position;
    shot.width = s->width;
    shot.height = s->height;
    const QString path = file.toLocalFile();
    m_player->still(shot, [this, path](QImage image) {
        const bool ok = image.convertToFormat(QImage::Format_RGB888).save(path);
        QMetaObject::invokeMethod(this, [this, ok, path] {
            if (ok)
                inform(tr("Saved %1").arg(QDir::toNativeSeparators(path)));
            else
                complain(tr("The picture could not be saved."));
        }, Qt::QueuedConnection);
    }, true);
}

/* ---- the source monitor ---- */

QVariantMap Editor::source() const
{
    const MediaItem *item = m_project.item(m_source);
    if (!item)
        return {};
    const double duration = m_project.durationOf(*item);
    return {{QStringLiteral("id"), item->id},
            {QStringLiteral("name"), item->name},
            {QStringLiteral("kind"), QLatin1String(media_kind_id(item->kind))},
            {QStringLiteral("video"), item->video},
            {QStringLiteral("audio"), item->audio},
            {QStringLiteral("seconds"), duration > 0 ? duration : 5.0},
            {QStringLiteral("still"), duration <= 0},
            {QStringLiteral("aspect"), item->width > 0 && item->height > 0 ? double(item->width) / item->height
                                                                         : double(active()->width) / active()->height},
            {QStringLiteral("in"), item->in},
            {QStringLiteral("out"), item->out}};
}

QString Editor::sourceText() const
{
    const MediaItem *item = m_project.item(m_source);
    if (!item)
        return {};
    const Rate rate = item->fps > 0 ? Rate::of(item->fps) : active()->rate;
    return timecode(rate.framesFloor(m_sourceTime + 1e-6), rate);
}

static Rate source_rate(const MediaItem &item, const Sequence &s) { return item.fps > 0 ? Rate::of(item.fps) : s.rate; }

qint64 Editor::sourceFrame() const
{
    const MediaItem *item = m_project.item(m_source);
    return item ? source_rate(*item, *active()).framesFloor(m_sourceTime + 1e-6) : 0;
}

void Editor::seekSourceFrame(qint64 frame, bool sound)
{
    if (const MediaItem *item = std::as_const(m_project).item(m_source))
        seekSource(source_rate(*item, *active()).seconds(frame), sound);
}

bool Editor::goToSource(const QString &text)
{
    const MediaItem *item = std::as_const(m_project).item(m_source);
    const qint64 frame = item ? parse_timecode(text, source_rate(*item, *active()), sourceFrame()) : -1;
    if (frame < 0)
        return false;
    seekSourceFrame(frame, true);
    return true;
}

void Editor::openSource(const QString &media)
{
    const MediaItem *item = std::as_const(m_project).item(media);
    if (!item)
        return;
    if (item->kind == MediaKind::Sequence) {
        openSequence(item->sequence);
        return;
    }
    if (sourcePlaying())
        stop();
    m_source = media;
    const bool sized = item->width > 0 && item->height > 0;
    const double scale = sized ? std::min(1.0, 1280.0 / std::max(item->width, item->height)) : 1;
    m_player->setSize(Player::Source, sized ? int(item->width * scale) : active()->width / 2,
                      sized ? int(item->height * scale) : active()->height / 2);
    m_player->setSource(media);
    m_player->seek(Player::Source, std::max(0.0, item->in));
    m_sourceTime = std::max(0.0, item->in);
    if (item->audio && item->kind == MediaKind::File)
        m_sounds->get(item->path);
    emit sourceChanged();
    emit sourceTimeChanged();
    emit showSource();
}

void Editor::seekSource(double seconds, bool sound)
{
    const MediaItem *item = std::as_const(m_project).item(m_source);
    if (!item)
        return;
    const double duration = m_project.durationOf(*item);
    seconds = std::clamp(seconds, 0.0, duration > 0 ? duration : 5.0);
    m_player->seek(Player::Source, seconds);
    if (sound)
        m_player->blip(Player::Source, seconds);
    m_sourceTime = seconds;
    emit sourceTimeChanged();
}

void Editor::stepSource(int frames)
{
    const MediaItem *item = std::as_const(m_project).item(m_source);
    if (!item)
        return;
    if (sourcePlaying())
        stop();
    const Rate rate = item->fps > 0 ? Rate::of(item->fps) : active()->rate;
    seekSource(rate.seconds(rate.framesFloor(m_sourceTime + 1e-6) + frames), true);
}

void Editor::markSource(const QString &what)
{
    markMedia(m_source, what, m_sourceTime);
}

void Editor::setPoster(const QString &media, double seconds)
{
    change(tr("Picture in the project"), [&](Project &project, Sequence &) {
        if (MediaItem *item = project.item(media)) {
            if (seconds < 0)
                item->settings.remove(QStringLiteral("poster"));
            else
                item->settings.insert(QStringLiteral("poster"), QString::number(seconds, 'f', 3));
        }
    });
}

void Editor::markMedia(const QString &media, const QString &what, double seconds)
{
    const MediaItem *of = std::as_const(m_project).item(media);
    if (!of)
        return;
    const double frame = of->fps > 0 ? 1.0 / of->fps : active()->rate.seconds(1);
    change(tr("In and out"), [&](Project &project, Sequence &) {
        MediaItem *item = project.item(media);
        if (what == QLatin1String("clear")) {
            item->in = item->out = -1;
        } else if (what == QLatin1String("clearIn")) {
            item->in = -1;
        } else if (what == QLatin1String("clearOut")) {
            item->out = -1;
        } else if (what == QLatin1String("in")) {
            item->in = seconds;
            if (item->out >= 0 && item->out <= item->in)
                item->out = -1;
        } else {
            item->out = seconds + frame;
            if (item->in >= item->out)
                item->in = -1;
        }
    });
}

void Editor::toggleSource()
{
    if (sourcePlaying()) {
        stop();
        return;
    }
    const MediaItem *item = std::as_const(m_project).item(m_source);
    if (!item)
        return;
    const double duration = m_project.durationOf(*item), end = duration > 0 ? duration : 5;
    if (m_player->playing())
        stop();
    if (m_sourceTime >= end - 0.05)
        seekSource(0);
    m_player->play(Player::Source, 1, 0, end, false);
    m_ticker.start();
    emit playingChanged();
}

/* ---- small pictures ---- */

QImage Editor::scrub(const QString &media, double seconds, int height)
{
    const QString key = QStringLiteral("%1 %2 %3 %4").arg(media).arg(qRound64(seconds * 10)).arg(height).arg(QString());
    if (const auto found = m_thumbnails.constFind(key); found != m_thumbnails.constEnd())
        return *found;
    if (!m_scrubbing.isEmpty()) {
        m_scrub = Scrub{media, seconds, height};
        return {};
    }
    m_scrubbing = key;
    m_scrub.reset();
    const QImage image = thumbnail(media, seconds, height, true);
    if (!image.isNull() || !m_thumbnailsAsked.contains(key))
        m_scrubbing.clear();
    return image;
}

QImage Editor::thumbnail(const QString &media, double seconds, int height, bool soon)
{
    const MediaItem *item = std::as_const(m_project).item(media);
    if (!item || !item->video || item->kind == MediaKind::Adjustment)
        return {};
    /* A graphic is empty at its start: the middle of it. */
    if (item->kind == MediaKind::Title)
        seconds = item->settings.value(QStringLiteral("length")).toDouble() / 2;
    const QString key = QStringLiteral("%1 %2 %3 %4").arg(media).arg(qRound64(seconds * 10)).arg(height)
                            .arg(item->settings.value(QStringLiteral("color")));
    if (const auto found = m_thumbnails.constFind(key); found != m_thumbnails.constEnd())
        return *found;
    if (m_thumbnailsAsked.contains(key))
        return {};
    const qint64 serial = ++m_thumbnailSerial;
    m_thumbnailsAsked.insert(key, serial);
    const bool sized = item->width > 0 && item->height > 0;
    const double aspect = sized ? double(item->width) / item->height : double(active()->width) / active()->height;
    Shot shot;
    shot.what = Shot::What::Media;
    shot.project = m_project;
    shot.id = media;
    shot.seconds = seconds;
    shot.height = height;
    shot.width = std::clamp(int(std::lround(height * aspect)), 8, height * 4);
    QPointer<Editor> self(this);
    const auto came = [self, key, serial](QImage image) {
        QMetaObject::invokeMethod(qApp, [self, key, serial, image] {
            if (!self)
                return;
            if (self->m_thumbnailBytes > (qint64(256) << 20)) {
                self->m_thumbnails.clear();
                self->m_thumbnailsAsked.clear();
                self->m_thumbnailBytes = 0;
            }
            /* Asked again since then: that one is of how it is now. */
            if (self->m_thumbnailsAsked.value(key) == serial) {
                self->m_thumbnails.insert(key, image);
                self->m_thumbnailBytes += image.sizeInBytes();
            }
            if (key == self->m_scrubbing) {
                self->m_scrubbing.clear();
                if (const auto next = std::exchange(self->m_scrub, std::nullopt))
                    self->scrub(next->media, next->seconds, next->height);
            }
            emit self->drawn();
        }, Qt::QueuedConnection);
    };
    if (item->kind != MediaKind::File) {
        m_player->still(shot, came, soon);
        return {};
    }
    /* A video's is on the disk once it has been drawn. */
    QMap<QString, QString> looks = item->settings;
    for (const char *other : {"proxy", "channels", "poster"})
        looks.remove(QLatin1String(other));
    QThreadPool::globalInstance()->start([self, came, shot = std::move(shot), key, serial, soon, looks, path = item->path,
                                          folder = m_cacheFolder]() mutable {
        const QFileInfo info(path);
        QByteArray of;
        QDataStream name(&of, QIODevice::WriteOnly);
        name << info.absoluteFilePath() << info.size() << info.lastModified() << looks << qRound64(shot.seconds * 10) << shot.width << shot.height;
        const QString file = AudioCache::pictureFile(folder, of);
        if (const QImage kept(file); !kept.isNull()) {
            came(kept);
            return;
        }
        QMetaObject::invokeMethod(qApp, [self, came, shot = std::move(shot), key, serial, soon, file] {
            if (!self || self->m_thumbnailsAsked.value(key) != serial)
                return;
            self->m_player->still(shot, [came, file](QImage image) {
                came(image);
                if (image.isNull())
                    return;
                QThreadPool::globalInstance()->start([image, file] {
                    if (image.hasAlphaChannel()) { /* what is seen through is not for a JPEG */
                        const QImage all = image.convertToFormat(QImage::Format_ARGB32);
                        for (int y = 0; y < all.height(); ++y)
                            for (int x = 0; x < all.width(); ++x)
                                if (qAlpha(all.pixel(x, y)) != 255)
                                    return;
                    }
                    QSaveFile out(file);
                    if (out.open(QIODevice::WriteOnly) && image.convertToFormat(QImage::Format_RGB888).save(&out, "JPG", 88))
                        out.commit();
                });
            }, soon);
        }, Qt::QueuedConnection);
    });
    return {};
}

} // namespace flux::vision
