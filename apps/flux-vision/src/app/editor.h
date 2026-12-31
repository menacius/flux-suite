#pragma once

/* The project being edited, for the windows: what QML shows of it and the
 * commands they give. Every change goes through change(), which keeps what was
 * there for undo and tells the player.
 *
 * A value of the chosen clip has a key:
 *   p:<name>            a clip's parameter ("p:opacity"), with keyframes
 *   e:<effect>:<name>   an effect's parameter, with keyframes
 *   t:<effect>:<name>   an effect's text ("file")
 *   s:<name>            a clip's setting (text)
 *   c:<name>            the clip itself: speed, reverse, enabled, name, angle
 *   x:<name>            the chosen transition: a value, or kind, length, align */

#include "player.h"

#include "core/audio/audio-cache.h"
#include "core/model/edit.h"
#include "core/model/multicam.h"
#include "core/montage/montage.h"
#include "core/motion/motion-server.h"

#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

namespace flux::vision {

class Editor : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    /* The project. */
    Q_PROPERTY(QString projectName READ projectName NOTIFY fileChanged)
    Q_PROPERTY(QString projectPath READ projectPath NOTIFY fileChanged)
    Q_PROPERTY(bool modified READ modified NOTIFY fileChanged)
    Q_PROPERTY(QStringList recent READ recent NOTIFY recentChanged)
    Q_PROPERTY(QString undoText READ undoText NOTIFY historyChanged)
    Q_PROPERTY(QString redoText READ redoText NOTIFY historyChanged)
    Q_PROPERTY(QVariantList media READ media NOTIFY mediaChanged)
    Q_PROPERTY(QStringList bins READ bins NOTIFY mediaChanged)
    /* The sequence that is open: { id, name, width, height, fps, length, in, out, volume }. */
    Q_PROPERTY(QVariantMap sequence READ sequence NOTIFY sequenceChanged)
    Q_PROPERTY(QVariantList sequences READ sequences NOTIFY mediaChanged)
    Q_PROPERTY(QVariantList tracks READ tracks NOTIFY sequenceChanged)

    /* The program. */
    Q_PROPERTY(qint64 position READ position NOTIFY positionChanged)
    Q_PROPERTY(QString positionText READ positionText NOTIFY positionChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(double speed READ speed NOTIFY playingChanged)
    Q_PROPERTY(bool loop MEMBER m_loop NOTIFY playingChanged)
    Q_PROPERTY(int dropped READ dropped NOTIFY positionChanged)
    Q_PROPERTY(QStringList problems READ problems NOTIFY problemsChanged)

    /* The source monitor. */
    Q_PROPERTY(QVariantMap source READ source NOTIFY sourceChanged)
    Q_PROPERTY(double sourceTime READ sourceTime NOTIFY sourceTimeChanged)
    Q_PROPERTY(QString sourceText READ sourceText NOTIFY sourceTimeChanged)
    Q_PROPERTY(bool sourcePlaying READ sourcePlaying NOTIFY playingChanged)

    /* Chosen in the timeline. */
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap clip READ clip NOTIFY clipChanged)
    Q_PROPERTY(QVariantList form READ form NOTIFY formChanged)
    Q_PROPERTY(QVariantMap values READ values NOTIFY valuesChanged)
    /* { key: 1 animated, 2 and with a key here }. */
    Q_PROPERTY(QVariantMap keyed READ keyed NOTIFY valuesChanged)

    /* How the timeline is worked on. */
    Q_PROPERTY(QString tool READ tool WRITE setTool NOTIFY toolChanged)
    Q_PROPERTY(bool snapping MEMBER m_snapping NOTIFY toolChanged)
    Q_PROPERTY(bool linking MEMBER m_linking NOTIFY toolChanged)

    /* What there is to use. */
    Q_PROPERTY(QVariantList videoEffects READ videoEffects NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList audioEffects READ audioEffects NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList transitions READ transitions NOTIFY catalogChanged)
    Q_PROPERTY(QVariantList templates READ templates NOTIFY templatesChanged)
    Q_PROPERTY(QVariantList motionTitles READ motionTitles NOTIFY templatesChanged)
    Q_PROPERTY(bool templatesLoading READ templatesLoading NOTIFY templatesChanged)
    Q_PROPERTY(QString motionProblem READ motionProblem NOTIFY templatesChanged)
    Q_PROPERTY(QVariantList sets READ sets CONSTANT)
    Q_PROPERTY(QVariantList plugins READ plugins NOTIFY catalogChanged)

    /* The multicam clip under the playhead: { media, angle, angles: [{name}], columns }, or empty. */
    Q_PROPERTY(QVariantMap multicam READ multicam NOTIFY multicamChanged)
    Q_PROPERTY(bool multicamView READ multicamView WRITE setMulticamView NOTIFY multicamChanged)

    /* Work going on: { title, progress (0..1, below 0: not known) }, or empty. */
    Q_PROPERTY(QVariantMap task READ task NOTIFY taskChanged)
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY historyChanged)
    Q_PROPERTY(int previewQuality READ previewQuality WRITE setPreviewQuality NOTIFY previewQualityChanged)

public:
    using Change = std::function<void(Project &, Sequence &)>;

    explicit Editor(std::shared_ptr<broadcaster::engine::D3D12Context> context);
    ~Editor() override;
    static Editor *instance() { return s_instance; }
    static Editor *create(QQmlEngine *, QJSEngine *);

    Player &player() { return *m_player; }
    AudioCache &sounds() { return *m_sounds; }
    const Project &project() const { return m_project; }
    const Sequence *active() const { return std::as_const(m_project).active(); }
    const edit::Ids &selection() const { return m_selection; }
    qint64 selectedTransition() const { return m_transition; }

    /* ---- changes ---- */

    /* merge: changes of the same one after the other are one step of undo. */
    void change(const QString &name, const Change &what, const QString &merge = {});
    /* The next change is a step of its own. */
    void endMerge() { m_merge.clear(); }
    /* What is shown while something is dragged: each drag() starts from how
     * things were at beginDrag(). */
    void beginDrag(const QString &name);
    void drag(const Change &what);
    void endDrag(bool keep);
    bool dragging() const { return m_dragging; }
    const Project &dragBase() const { return m_dragBase; }

    void select(const edit::Ids &clips, bool add = false);
    void selectTransition(qint64 id);
    /* With the clips they are linked to, when that is on. */
    edit::Ids together(const edit::Ids &clips) const;

    /* A small picture of a media item; asked for when it is not there yet. */
    QImage thumbnail(const QString &media, double seconds, int height);
    void complain(const QString &text) { emit message(text, true); }
    void inform(const QString &text) { emit message(text, false); }

    /* ---- for QML ---- */

    QString projectName() const;
    QString projectPath() const { return m_path; }
    bool modified() const { return m_modified; }
    QStringList recent() const;
    QString undoText() const { return m_undo.isEmpty() ? QString() : m_undo.last().name; }
    QString redoText() const { return m_redo.isEmpty() ? QString() : m_redo.last().name; }
    QVariantList media() const;
    QStringList bins() const { return m_project.bins; }
    QVariantMap sequence() const;
    QVariantList sequences() const;
    QVariantList tracks() const;
    qint64 position() const { return m_position; }
    QString positionText() const;
    bool playing() const;
    double speed() const;
    int dropped() const { return m_player->dropped(); }
    QStringList problems() const { return m_problems; }
    QVariantMap source() const;
    double sourceTime() const { return m_sourceTime; }
    QString sourceText() const;
    bool sourcePlaying() const;
    int selectedCount() const { return int(m_selection.size()); }
    QVariantMap clip() const;
    QVariantList form() const { return m_form; }
    QVariantMap values() const { return m_values; }
    QVariantMap keyed() const { return m_keyed; }
    QString tool() const { return m_tool; }
    void setTool(const QString &tool);
    bool snapping() const { return m_snapping; }
    QVariantList videoEffects() const { return m_videoEffects; }
    QVariantList audioEffects() const { return m_audioEffects; }
    QVariantList transitions() const;
    QVariantList templates() const { return m_templates; }
    QVariantList motionTitles() const { return m_titlesList; }
    bool templatesLoading() const { return m_templatesLoading; }
    QString motionProblem() const { return m_motionProblem; }
    QVariantList sets() const;
    QVariantList plugins() const;
    QVariantMap multicam() const;
    bool multicamView() const { return m_multicamView; }
    void setMulticamView(bool on);
    QVariantMap task() const;
    bool canPaste() const { return !m_clipboard.isEmpty(); }
    int previewQuality() const { return m_quality; }
    void setPreviewQuality(int divisor);

    /* The project's file. */
    Q_INVOKABLE void newProject();
    Q_INVOKABLE bool open(const QUrl &file);
    Q_INVOKABLE bool openPath(const QString &path);
    Q_INVOKABLE bool save();
    Q_INVOKABLE bool saveAs(const QUrl &file);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    /* A project that was not saved when the program last ended, or empty. */
    Q_INVOKABLE QString recovered() const;
    Q_INVOKABLE void openRecovered();
    Q_INVOKABLE void dropRecovered();

    /* Media. */
    Q_INVOKABLE void importFiles(const QList<QUrl> &files, const QString &bin = {});
    /* And into the timeline, when they are read. */
    Q_INVOKABLE void importTo(const QList<QUrl> &files, qint64 track, qint64 frame, bool insert);
    Q_INVOKABLE QStringList importFilters() const;
    Q_INVOKABLE void addBin(const QString &name);
    Q_INVOKABLE void renameBin(const QString &bin, const QString &name);
    Q_INVOKABLE void removeBin(const QString &bin);
    Q_INVOKABLE void moveToBin(const QStringList &media, const QString &bin);
    Q_INVOKABLE void renameMedia(const QString &media, const QString &name);
    Q_INVOKABLE void labelMedia(const QStringList &media, const QString &label);
    Q_INVOKABLE void removeMedia(const QStringList &media, bool evenIfUsed);
    Q_INVOKABLE int uses(const QStringList &media) const;
    Q_INVOKABLE void relink(const QString &media, const QUrl &file);
    Q_INVOKABLE void reveal(const QString &media) const;
    /* kind: "color", "bars", "adjustment". */
    Q_INVOKABLE QString addMade(const QString &kind, const QString &color = {});
    Q_INVOKABLE void setMediaColor(const QString &media, const QString &color);
    Q_INVOKABLE QString addSet(const QString &set);
    Q_INVOKABLE void loadTemplates();
    /* then: "", "source", "timeline". */
    Q_INVOKABLE void addTemplate(const QString &path, const QString &name, const QString &then = {});
    Q_INVOKABLE void addMotionTitle(const QString &id, const QString &name, const QString &then = {});
    /* The graphic's file in Flux Motion. */
    Q_INVOKABLE void editTitle(const QString &media);

    /* Sequences. */
    Q_INVOKABLE void newSequence(const QString &name, int width, int height, double fps, int video, int audio);
    Q_INVOKABLE void newSequenceFrom(const QStringList &media);
    Q_INVOKABLE void openSequence(const QString &id);
    /* The timeline of a multicam clip, its cameras as tracks; and back to
     * where it was opened from. */
    Q_INVOKABLE void openMulticam(const QString &media);
    Q_INVOKABLE void closeMulticam();
    Q_INVOKABLE void setSequence(const QString &name, int width, int height, double fps);
    Q_INVOKABLE void addTrack(bool video);
    Q_INVOKABLE void removeTrack(qint64 track);
    Q_INVOKABLE void setTrack(qint64 track, const QString &what, const QVariant &value, bool live = false);
    Q_INVOKABLE void setMasterVolume(double db, bool live);
    /* What was changed live is a step of undo of its own. */
    Q_INVOKABLE void endStep() { endMerge(); }
    /* Of an audio track, or the master (0). what: add, remove, toggle, set, up, down. */
    Q_INVOKABLE void trackEffect(qint64 track, const QString &what, qint64 effect, const QVariant &value = {},
                                 const QString &key = {}, bool live = false);
    Q_INVOKABLE QVariantList trackEffects(qint64 track) const;

    /* Playing. */
    Q_INVOKABLE void seek(qint64 frame, bool sound = false);
    Q_INVOKABLE void step(int frames);
    Q_INVOKABLE void togglePlay();
    Q_INVOKABLE void shuttle(int direction); /* J K L: -1, 0, 1 */
    Q_INVOKABLE void playAround();
    Q_INVOKABLE void playInOut();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void goEdit(int direction);
    Q_INVOKABLE void goMarker(int direction);
    Q_INVOKABLE void goStart();
    Q_INVOKABLE void goEnd();
    Q_INVOKABLE bool goTo(const QString &timecode);
    Q_INVOKABLE void mark(const QString &what); /* in, out, clip, clear */
    Q_INVOKABLE void addMarker();
    Q_INVOKABLE void setMarker(qint64 marker, const QString &name, const QString &comment, const QString &color);
    Q_INVOKABLE void removeMarker(qint64 marker);
    Q_INVOKABLE QVariantList markers() const;
    Q_INVOKABLE QString timecodeOf(qint64 frame) const;
    /* { master: [l, r], tracks: { id: [l, r] } } in dB. */
    Q_INVOKABLE QVariantMap meters();
    Q_INVOKABLE void saveFrame(const QUrl &file);
    /* Where the sound is heard: [{ id, label }], the first one Windows' own. */
    Q_INVOKABLE QVariantList audioDevices() const;
    Q_INVOKABLE void setAudioDevice(const QString &id);

    /* The source monitor. */
    Q_INVOKABLE void openSource(const QString &media);
    Q_INVOKABLE void seekSource(double seconds, bool sound = false);
    Q_INVOKABLE void stepSource(int frames);
    Q_INVOKABLE void markSource(const QString &what);
    Q_INVOKABLE void toggleSource();
    Q_INVOKABLE void putSource(bool insert);

    /* Cutting. */
    Q_INVOKABLE void putMedia(const QStringList &media, qint64 track, qint64 frame, bool insert);
    Q_INVOKABLE void razorHere(bool everywhere);
    Q_INVOKABLE void removeSelected(bool ripple);
    Q_INVOKABLE void lift(bool extract);
    Q_INVOKABLE void trimHere(bool start, bool ripple);
    Q_INVOKABLE void nudge(int frames);
    Q_INVOKABLE void selectAll(const QString &what = {}); /* "", none, forward */
    Q_INVOKABLE void copy(bool cut);
    Q_INVOKABLE void paste(bool insert);
    Q_INVOKABLE void pasteAttributes();
    Q_INVOKABLE void link(bool on);
    Q_INVOKABLE void toggleEnabled();
    Q_INVOKABLE void nest(const QString &name);
    Q_INVOKABLE void setSpeed(double percent, bool reverse, bool keepPitch, bool ripple);
    Q_INVOKABLE void replaceWithSource();
    Q_INVOKABLE void freezeHere();
    Q_INVOKABLE void addTransition(const QString &kind, bool audio);
    Q_INVOKABLE void fitToFrame(bool fill);
    Q_INVOKABLE void labelSelected(const QString &label);
    Q_INVOKABLE void showInProject();

    /* The chosen clip's values. */
    Q_INVOKABLE void setValue(const QString &key, const QVariant &value, bool live = false);
    Q_INVOKABLE void setPair(const QString &key, double value, const QString &other, double otherValue, bool live);
    Q_INVOKABLE void resetValue(const QString &key);
    Q_INVOKABLE void animate(const QString &key, bool on);
    Q_INVOKABLE void toggleKey(const QString &key);
    Q_INVOKABLE void goKey(const QString &key, int direction);
    Q_INVOKABLE void moveKey(const QString &key, double from, double to, bool live);
    Q_INVOKABLE void removeKey(const QString &key, double at);
    Q_INVOKABLE void setEase(const QString &key, double at, const QString &ease);
    /* [{ at, value, ease }]: at from 0 to 1 along the clip. */
    Q_INVOKABLE QVariantList keysOf(const QString &key) const;
    Q_INVOKABLE void addEffect(const QString &kind, bool audio);
    Q_INVOKABLE void removeEffect(qint64 effect);
    Q_INVOKABLE void toggleEffect(qint64 effect);
    Q_INVOKABLE void moveEffect(qint64 effect, int by);
    Q_INVOKABLE QString shaderError(const QString &file) const;
    /* Where the chosen clip is in the program picture: { x, y, width, height,
     * rotation } in the sequence's pixels, or empty. */
    Q_INVOKABLE QVariantMap frameOf() const;

    /* Several cameras and automatic editing. */
    Q_INVOKABLE void makeMulticam(const QStringList &media, const QString &how, const QString &name, bool sequence);
    Q_INVOKABLE void syncSelected();
    Q_INVOKABLE void switchAngle(int angle, bool cut = false);
    /* What the automatic edit works on: { kind, cameras: [{id, name}], tracks: [{id, name}], length } or { problem }. */
    Q_INVOKABLE QVariantMap autoCamerasInfo() const;
    Q_INVOKABLE void autoCameras(const QVariantMap &options);
    Q_INVOKABLE void flatten();
    Q_INVOKABLE void removeSilence(const QVariantMap &options);
    Q_INVOKABLE void autoMontage(const QStringList &media, const QString &music, const QVariantMap &options);
    Q_INVOKABLE void markBeats();
    Q_INVOKABLE void cancelTask();

    /* Finished pictures: Flux Encoder. */
    Q_INVOKABLE void exportSequence();
    Q_INVOKABLE void openPluginsFolder() const;

signals:
    void fileChanged();
    void recentChanged();
    void historyChanged();
    void mediaChanged();
    void sequenceChanged();
    void positionChanged();
    void playingChanged();
    void problemsChanged();
    void sourceChanged();
    void sourceTimeChanged();
    void selectionChanged();
    void clipChanged();
    void formChanged();
    void valuesChanged();
    void toolChanged();
    void catalogChanged();
    void templatesChanged();
    void multicamChanged();
    void taskChanged();
    void previewQualityChanged();
    /* A small picture or a sound of the timeline is there. */
    void drawn();
    void message(const QString &text, bool problem);
    void showMedia(const QString &media);
    void showSource();
    void askedToSave();

private:
    struct State {
        Project project;
        edit::Ids selection;
        QString name;
    };
    struct Task {
        QString title;
        std::atomic<double> progress{-1};
        std::atomic<bool> stop{false};
    };
    using Finish = std::function<void()>;

    void setProject(Project project, const QString &path, bool modified);
    void changed(const Project &before);
    void updateForm();
    void updateValues();
    void updateMulticam();
    /* The multicam clip a sequence is the timeline of. */
    const MediaItem *multicamOf(const QString &sequence) const;
    void updatePreview();
    void tick();
    void touch();
    void autosave();
    QString recoveryPath() const;
    void loadCatalog();
    void watchTitles();
    void addRecent(const QString &path);
    /* Work away from the interface: what it returns runs on the interface's
     * thread, unless it was stopped. */
    void work(const QString &title, std::function<Finish(Task &)> job);
    void importWith(const QList<QUrl> &files, const QString &bin, std::function<void(const QStringList &media)> then);
    QString graphicsFolder();
    void bringTitle(const QString &from, const QString &name, const QString &then, const QString &store);
    void put(const QString &media, const QString &then);
    void addItem(Project &project, MediaItem &item);
    void addSequence(Project &project, Sequence sequence);
    QList<edit::Placed> placedFor(Project &project, Sequence &sequence, const MediaItem &item, qint64 track,
                                  qint64 frame, double from, double to, bool video, bool audio);
    qint64 trackFor(Project &project, Sequence &sequence, bool video, qint64 wanted) const;
    /* The clip the forms are about: the topmost video one, else an audio one. */
    const Clip *primary(const Track **track = nullptr) const;
    const Transition *chosenTransition(const Track **track = nullptr) const;
    Param *paramAt(Clip &clip, const QString &key, double fallback) const;
    double defaultOf(const QString &key) const;
    double clipTime(const Clip &clip) const;
    QVariantMap effectKind(const QString &kind) const;
    /* The sound of a part of the sequence, from chosen tracks (all: empty), as
     * levels; away from the interface. */
    static std::vector<float> trackLevels(const Project &project, const QString &sequence, const edit::Ids &tracks,
                                          qint64 from, qint64 to, const std::shared_ptr<AudioCache> &sounds,
                                          const AudioMix::TitleSound &titles, std::vector<float> *samples, Task &task);
    static Beats beatsOf(const Project &project, const QString &sequence, const QString &mic, qint64 from, qint64 to,
                         const std::shared_ptr<AudioCache> &sounds, Task &task);

    static Editor *s_instance;

    std::shared_ptr<AudioCache> m_sounds;
    std::shared_ptr<MotionServer> m_motion;
    std::shared_ptr<TitleSounds> m_titleSounds;
    std::unique_ptr<Player> m_player;
    AudioMix::TitleSound m_titleSound;

    Project m_project;
    QString m_path;
    bool m_modified = false;
    QList<State> m_undo, m_redo;
    QString m_merge;
    bool m_dragging = false;
    Project m_dragBase;
    edit::Ids m_dragSelection;
    QString m_dragName;

    edit::Ids m_selection;
    qint64 m_transition = 0;
    qint64 m_position = 0;
    double m_goal = 0; /* where a playing part returns to */
    bool m_return = false;
    bool m_loop = false;
    QStringList m_problems;
    QString m_source;
    double m_sourceTime = 0;
    QString m_tool = QStringLiteral("select");
    bool m_snapping = true, m_linking = true;
    int m_quality = 1;
    bool m_multicamView = false;
    QMap<QString, qint64> m_places; /* where the playhead was, by sequence */
    QString m_before;               /* the sequence a multicam clip was opened from */
    QVariantMap m_multicamNow;

    QVariantList m_form;
    QVariantMap m_values, m_keyed;
    QHash<QString, double> m_defaults;
    QVariantList m_videoEffects, m_audioEffects, m_templates, m_titlesList, m_plugins;
    bool m_templatesLoading = false;
    QString m_motionProblem;

    struct Copied {
        edit::Placed placed;
        bool video = true;
        int row = 0; /* from the lowest one copied */
        qint64 at = 0;
    };
    QList<Copied> m_clipboard;

    QHash<QString, QImage> m_thumbnails;
    QSet<QString> m_thumbnailsAsked;

    std::shared_ptr<Task> m_task;
    std::vector<std::pair<std::shared_ptr<Task>, std::thread>> m_work;

    QFileSystemWatcher m_watcher;
    QTimer m_ticker, m_autosave;
};

} // namespace flux::vision
