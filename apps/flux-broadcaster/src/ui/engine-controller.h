#pragma once

/* The interface's view of the engine: scenes, layers, sources, transitions
 * and statistics, as QML properties and calls.
 *
 * It owns the editable scene collection, saves it as JSON, and hands the
 * engine an immutable snapshot after every change. */

#include "engine/engine.h"
#include "engine/media/audio-filters.h"
#include "engine/media/audio-mixer.h"

#include <QObject>
#include <functional>
#include <set>
#include <QHash>
#include <QQuickImageProvider>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
#include <QQuickWindow>
class QJSEngine;

class EngineController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(QVariantList scenes READ scenes NOTIFY scenesChanged)
    Q_PROPERTY(int programIndex READ programIndex NOTIFY scenesChanged)
    Q_PROPERTY(int previewIndex READ previewIndex NOTIFY scenesChanged)
    /* The scene whose layers are listed and edited: preview in studio mode,
     * program otherwise. */
    Q_PROPERTY(int editIndex READ editIndex NOTIFY scenesChanged)
    Q_PROPERTY(QVariantList layers READ layers NOTIFY layersChanged)
    Q_PROPERTY(int selectedLayer READ selectedLayer WRITE selectLayer NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap layer READ layer NOTIFY selectionChanged)
    Q_PROPERTY(bool studioMode READ studioMode WRITE setStudioMode NOTIFY studioModeChanged)
    /* The Graphics dock's "Uncue before scene transition": off, no source's
     * own setting applies. Kept in the collection. */
    Q_PROPERTY(bool uncueEnabled READ uncueEnabled WRITE setUncueEnabled NOTIFY uncueEnabledChanged)
    Q_PROPERTY(int transitionMs READ transitionMs WRITE setTransitionMs NOTIFY transitionChanged)
    Q_PROPERTY(bool transitioning READ transitioning NOTIFY transitionChanged)
    /* What the transition button does: fade (a crossfade), fade_black, wipe
     * or slide; transitionKinds: [{id, label}]. */
    Q_PROPERTY(QString transitionKind READ transitionKind WRITE setTransitionKind NOTIFY transitionChanged)
    Q_PROPERTY(QVariantList transitionKinds READ transitionKinds CONSTANT)
    /* Studio mode: after a cut or transition the scene that left the program
     * goes to the preview. Off: the preview keeps its scene. */
    Q_PROPERTY(bool swapScenes READ swapScenes WRITE setSwapScenes NOTIFY transitionChanged)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY statsChanged)
    /* The canvas the monitors show and the Sources list edits. */
    Q_PROPERTY(QString canvasLabel READ canvasLabel NOTIFY canvasesChanged)
    Q_PROPERTY(double canvasAspect READ canvasAspect NOTIFY canvasesChanged)
    /* [{id, name, label, width, height}], the main canvas first (id 0). */
    Q_PROPERTY(QVariantList canvases READ canvases NOTIFY canvasesChanged)
    /* The main canvas: {width, height, fps}. Part of the scene collection. */
    Q_PROPERTY(QVariantMap video READ video NOTIFY canvasesChanged)
    Q_PROPERTY(int viewCanvasIndex READ viewCanvasIndex NOTIFY canvasesChanged)
    /* The edited scene on the viewed canvas: "main" (the main canvas), "own"
     * (a layout of its own) or "follows" (the main layout, scaled). */
    Q_PROPERTY(QString layout READ layout NOTIFY layersChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    /* Flux Motion: titles in its project store [{id, label, width, height}],
     * and how fetching them went: "" (done), "loading" or an error. */
    Q_PROPERTY(QVariantList motionTitles READ motionTitles NOTIFY motionTitlesChanged)
    Q_PROPERTY(QString motionState READ motionState NOTIFY motionTitlesChanged)
    /* FLUX_BROADCASTER_TEST_GRAPHICS (tests): a Graphics dock window to open
     * once the titles are listed (data, mapping, variables, templates, live,
     * preview), for the first title or the one named after a colon. */
    Q_PROPERTY(QString testGraphics READ testGraphics CONSTANT)
    /* Every title source: [{source, name, status, active, ending, pending,
     * remaining, inProgram}], for the cues dock. */
    Q_PROPERTY(QVariantList titleCues READ titleCues NOTIFY titleCuesChanged)
    /* Each title source's own options, for the Cameras & Masks dock and its
     * settings window: [{source, name, title (id), inProgram, inPreview,
     * running, supported (the renderer knows them), camera ("" follows the
     * timeline), cameras [{id, name}] (two or more), cueOnActive,
     * uncueBeforeTransition, clipMasks, masks [{id, name, scene (0: none),
     * x, y, zoom, move, box, anchor}], scenes [{id, name}] (those a mask of
     * it can show)}]. */
    Q_PROPERTY(QVariantList titleSetups READ titleSetups NOTIFY titleSetupsChanged)
    /* The Graphics dock: every title in the Flux Motion store [{id, name,
     * width, height, thumbnail, rows, columns, cells, kinds, sources (ids of
     * the title sources showing it), inCollection, inProgram, active, ending,
     * pending, remaining, row (the cue row last taken), source (the one cues
     * go to, or -1)}]. */
    Q_PROPERTY(QVariantList graphics READ graphics NOTIFY titleCuesChanged)
    /* Scene thumbnails: on while a view shows them. thumbnails maps a scene
     * id (string) to the serial of its newest picture, served as
     * image://scenes/<id>?<serial>. */
    Q_PROPERTY(bool sceneThumbnails READ sceneThumbnails WRITE setSceneThumbnails NOTIFY thumbnailsChanged)
    Q_PROPERTY(QVariantMap thumbnails READ thumbnails NOTIFY thumbnailsChanged)

public:
    /* The engine must outlive the controller; main() creates both. */
    static void setEngine(flux::broadcaster::engine::Engine *engine);
    static flux::broadcaster::engine::Engine *engine();
    static EngineController *create(QQmlEngine *, QJSEngine *);
    static EngineController *instance();

    QVariantList scenes() const;
    bool sceneThumbnails() const { return m_sceneThumbnails; }
    void setSceneThumbnails(bool on);
    QVariantMap thumbnails() const { return m_thumbnails; }
    int programIndex() const { return indexOf(m_program); }
    int previewIndex() const { return indexOf(m_preview); }
    int editIndex() const { return indexOf(editSceneId()); }
    QVariantList layers() const;
    int selectedLayer() const { return m_selectedLayer; }
    QVariantMap layer() const;
    bool studioMode() const { return m_studioMode; }
    bool uncueEnabled() const { return m_uncueEnabled; }
    void setUncueEnabled(bool enabled);
    void setStudioMode(bool on);
    int transitionMs() const { return m_transitionMs; }
    void setTransitionMs(int ms);
    bool transitioning() const { return m_transitionActive; }
    QString transitionKind() const;
    void setTransitionKind(const QString &kind);
    QVariantList transitionKinds() const;
    bool swapScenes() const { return m_swapScenes; }
    void setSwapScenes(bool on);
    QVariantMap stats() const { return m_stats; }
    QString canvasLabel() const;
    double canvasAspect() const;
    QVariantList canvases() const;
    QVariantMap video() const;
    /* Sets the main canvas; "" when done, else why not (outputs running,
     * out of range). */
    /* Projectors (ProjectorWindow.qml). adoptWindow() before a window is
     * first shown: it draws on the engine's device. kind: "program",
     * "preview" or "scene"; width x height 0 x 0 and fps 0 follow the canvas. */
    Q_INVOKABLE void adoptWindow(QQuickWindow *window);
    Q_INVOKABLE void setProjector(int id, const QString &kind, int sceneId, int canvas, int width, int height, int fps);
    Q_INVOKABLE void removeProjector(int id);
    /* The canvas the monitors show. */
    Q_INVOKABLE double canvasAspectOf(int canvas) const;
    Q_INVOKABLE int viewCanvasId() const { return int(m_viewCanvas); }

    Q_INVOKABLE QString setVideo(int width, int height, int fps);
    int viewCanvasIndex() const;
    QString layout() const;
    QString lastError() const { return m_lastError; }
    QVariantList motionTitles() const { return m_motionTitles; }
    QString motionState() const { return m_motionState; }
    QString testGraphics() const { return qEnvironmentVariable("FLUX_BROADCASTER_TEST_GRAPHICS"); }
    QVariantList titleCues() const { return m_titleCues; }
    QVariantList titleSetups() const { return m_titleSetups; }
    /* key: camera, cueOnActive, uncueBeforeTransition, clipMasks, or
     * mask.<layer id>.{scene, x, y, zoom, move, box, anchor}. */
    Q_INVOKABLE void setTitleOption(int source, const QString &key, const QString &value);
    QVariantList graphics() const { return m_graphics; }

    /* Scenes */
    Q_INVOKABLE void addScene();
    Q_INVOKABLE void renameScene(int index, const QString &name);
    Q_INVOKABLE void removeScene(int index);
    /* Studio mode: puts the scene in preview. Otherwise: cuts to it. */
    Q_INVOKABLE void activateScene(int index);
    Q_INVOKABLE void cut();
    /* The chosen transition, over transitionMs; nothing while one runs. */
    Q_INVOKABLE void transition();

    /* Sources: kind is test_pattern, color, display, window, camera, image.
     * For display/window/camera, targets(kind) lists what can be chosen. */
    Q_INVOKABLE QVariantList targets(const QString &kind) const;
    Q_INVOKABLE void addSource(const QString &kind, const QString &target, const QString &label);
    Q_INVOKABLE void addImage(const QUrl &file);
    /* A media file, or a URL (srt://, rtmp://, rtsp://, udp://, http(s)). */
    Q_INVOKABLE void addMedia(const QUrl &file);
    /* Media sources: action play, pause, restart or seek (value: seconds
     * from the start); state {position, duration, paused, ended, live,
     * waiting (ready, until the program starts it), preloaded (0..1 of the
     * file in memory, -1: not kept there)}. */
    Q_INVOKABLE void mediaControl(int source, const QString &action, double value = 0);
    Q_INVOKABLE QVariantMap mediaState(int source) const;

    /* Browser sources: action refresh, or window (the page in a window with
     * the same cookies, to sign in). */
    Q_INVOKABLE void browserControl(int source, const QString &action);
    /* Where a WHIP input is published to, one URL for each network. */
    Q_INVOKABLE QStringList whipUrls(int source) const;
    Q_INVOKABLE void copyText(const QString &text) const;

    /* Layers of the edited scene */
    Q_INVOKABLE void selectLayer(int index);
    Q_INVOKABLE void removeLayer(int index);
    Q_INVOKABLE void moveLayer(int index, int delta);
    Q_INVOKABLE void setLayerVisible(int index, bool visible);
    Q_INVOKABLE void setLayerLocked(int index, bool locked);
    /* x, y, width, height, rotation, opacity (0..100), cropLeft, cropTop,
     * cropRight, cropBottom. */
    Q_INVOKABLE void setLayerProperty(const QString &key, double value);
    Q_INVOKABLE void fitLayer();
    /* Delay of the selected layer's source (cameras), milliseconds, to line
     * it up with other cameras and the audio. Saved with the source. */
    Q_INVOKABLE void setSyncOffset(double milliseconds);

    /* A source's own settings, for its settings window: {source, name, kind
     * (label), kindId, icon, device (display, window or camera: one can be
     * chosen, stopped and started), running, status, settings {key: text}}.
     * Empty for an unknown source. */
    Q_INVOKABLE QVariantMap sourceInfo(int source) const;
    /* Changes settings (text values) and opens the source again with them. */
    Q_INVOKABLE void setSourceSettings(int source, const QVariantMap &changes);
    Q_INVOKABLE void renameSource(int source, const QString &name);
    /* Stops a source (its device is released; its layers stay, empty) or
     * starts it again. Kept in the collection. */
    Q_INVOKABLE void setSourceRunning(int source, bool running);
    /* Closes and opens the source again. */
    Q_INVOKABLE void restartSource(int source);
    /* Draws every scene thumbnail again now. */
    Q_INVOKABLE void refreshThumbnails();

    /* Filters. target: "video:<source id>", "audio:<source id>" or
     * "scene:<scene index>". Each filter: {kind, name, enabled, values {key:
     * number}, file}. setFilters replaces the whole list. filterKinds("video"
     * | "audio"): [{kind, label, params: [{key, label, type (number, color,
     * file), min, max, step, value (default), unit}]}]. */
    Q_INVOKABLE QVariantList filters(const QString &target) const;
    Q_INVOKABLE void setFilters(const QString &target, const QVariantList &filters);
    Q_INVOKABLE QVariantList filterKinds(const QString &type) const;
    /* The scene at index: {id, name, filterCount}. */
    Q_INVOKABLE QVariantMap sceneInfo(int index) const;

    /* Plugins found at start-up: [{name, path, loaded, error, offers}], and
     * their recent log lines. */
    Q_INVOKABLE QVariantList plugins() const;
    Q_INVOKABLE QString pluginLog() const;
    /* The data folder's plugins folder, made if missing, in Explorer. */
    Q_INVOKABLE void openPluginsFolder() const;

    /* For the remote API (RemoteServer), on the main canvas. */
    /* A scene's layers, top first: [{id, source, name, kind, visible, locked}]. */
    QVariantList sceneLayers(int sceneIndex) const;
    /* key: "visible" or "locked"; false when the scene or layer is not there. */
    bool setSceneLayer(int sceneIndex, qint64 layerId, const QString &key, bool value);
    /* Puts a scene on program straight away (a cut), studio mode or not. */
    void setProgramScene(int index);
    /* Studio mode: the scene to edit and take next. False outside it. */
    bool setPreviewScene(int index);
    /* A new empty scene at the end, not switched to; its index, or -1 when
     * the name is taken or empty. */
    int createScene(const QString &name);
    /* Every source of the collection: [{source, name, kind (id), kindLabel, audio}]. */
    QVariantList allSources() const;

    /* Audio. Global audio sources are in every scene (OBS's desktop audio
     * and mic/aux): [{source, name, kind, device, status}]. kind is
     * audio_input or audio_output; device "" is the default. */
    Q_PROPERTY(QVariantList globalAudio READ globalAudio NOTIFY audioSourcesChanged)
    QVariantList globalAudio() const;
    Q_INVOKABLE void addGlobalAudio(const QString &kind, const QString &device, const QString &name);
    Q_INVOKABLE void removeGlobalAudio(int source);

    /* Every source with sound, for the mixer (OutputController). */
    struct AudioSourceInfo {
        flux::broadcaster::engine::SourceId id = 0;
        QString name;
        QString kind;   /* source kind id */
        QString icon;
        QString device; /* audio device sources: the endpoint ("" default) */
        bool global = false;
        bool inProgram = false; /* a visible layer of the program scene */
        bool inPreview = false; /* of the preview scene, in studio mode */
        std::shared_ptr<flux::broadcaster::media::AudioInput> input;
        std::shared_ptr<flux::broadcaster::media::AudioPresence> presence;
        double volumeDb = 0;
        bool muted = false;
        QString monitor; /* off, only, both */
        double offsetMs = 0;
        std::uint32_t tracks = flux::broadcaster::media::kAllAudioTracks;
        bool mono = false;
        double pan = 0; /* -100 (left) to 100 (right) */
        std::vector<flux::broadcaster::media::AudioFilterSpec> filters;
    };
    std::vector<AudioSourceInfo> audioSources() const;
    /* The mixer's settings of a source (volumeDb, muted, monitor,
     * audioOffsetMs), kept in the collection; does not reopen it. */
    void setSourceAudio(flux::broadcaster::engine::SourceId id, const QString &key, const QString &value);
    /* Moves an old profile's audio channel into the collection as a global
     * audio source, unless one for that device is there already. */
    void adoptGlobalAudio(const QString &kind, const QString &device, const QString &name, double volumeDb,
                          bool muted, const QString &monitor);

    /* Canvases. addCanvas("vertical") adds a 1080x1920 canvas. */
    Q_INVOKABLE void addCanvas(const QString &preset);
    Q_INVOKABLE void removeCanvas(int index);
    Q_INVOKABLE void viewCanvas(int index);
    /* On a further canvas: give the edited scene a layout of its own,
     * starting from the main layout as it shows there; or go back to it. */
    Q_INVOKABLE void customizeLayout();
    Q_INVOKABLE void followMainLayout();

    /* What an output can carry: canvases, and each source on its own (ISO).
     * [{id: "canvas:0" | "source:<id>", label}] */
    Q_INVOKABLE QVariantList feedChoices() const;
    QString feedLabel(const QString &feed) const;

    /* Flux Motion. refreshMotionTitles() starts the title server if needed
     * and fills motionTitles when it answers. cueTitle takes the title's
     * current cue to program, cueTitleRow one of its cue rows; uncueTitle
     * plays its out. editTitle opens the
     * source's title in the Flux Motion editor. */
    Q_INVOKABLE void refreshMotionTitles();
    Q_INVOKABLE bool hasTitleSources() const;
    Q_INVOKABLE void cueTitle(int source);
    Q_INVOKABLE void cueTitleRow(int source, int row);
    Q_INVOKABLE void uncueTitle(int source);
    Q_INVOKABLE void editTitle(int source);

    /* Scene collections (Workspace): writes the collection now, or drops
     * everything and loads the collection Workspace now names. */
    void saveNow();
    void reloadCollection();

    /* The Graphics dock, by Flux Motion title id: the Flux Motion dock's
     * operations on the title store. Store edits answer through
     * graphicsDone(action, ok, result): result is the new title's id for
     * new, duplicate and import, the new row for row-add and row-move. */
    Q_INVOKABLE void newGraphic(const QString &name);
    Q_INVOKABLE void duplicateGraphic(const QString &id);
    Q_INVOKABLE void renameGraphic(const QString &id, const QString &name);
    /* removeSources: also takes the title sources showing it out of the collection. */
    Q_INVOKABLE void deleteGraphic(const QString &id, bool removeSources);
    Q_INVOKABLE void importGraphic(const QUrl &file);
    Q_INVOKABLE void exportGraphic(const QString &id, const QUrl &file);
    Q_INVOKABLE void editGraphic(const QString &id);
    /* Adds a title source for it to the edited scene. */
    Q_INVOKABLE void addGraphicToScene(const QString &id);
    /* Cues (row -1: its current cue, or the last row taken) or uncues the
     * title through one of its sources, the one in the program first. */
    Q_INVOKABLE bool cueGraphic(const QString &id, int row);
    Q_INVOKABLE void uncueGraphic(const QString &id);
    /* Cue rows: add after a row (a copy of it; -1 adds an empty row at the
     * end), delete, move by -1/+1, set one value. */
    Q_INVOKABLE void addCueRow(const QString &id, int after);
    Q_INVOKABLE void deleteCueRow(const QString &id, int row);
    Q_INVOKABLE void moveCueRow(const QString &id, int row, int delta);
    Q_INVOKABLE void setCueCell(const QString &id, int row, int column, const QString &value);
    /* The Flux Motion dock's live text data files (JSON: {"rows": [[...]]}). */
    Q_INVOKABLE void importCueRows(const QString &id, const QUrl &file, bool append);
    Q_INVOKABLE void exportCueRows(const QString &id, const QUrl &file);
    /* The Graphics dock's windows (data sources, table mapping, variables,
     * template library, persistence, cue preview): a title server command
     * (protocol 3). Maps and lists go as JSON; the answer comes through
     * graphicsReply(token, ok, result), result decoded from JSON when it is. */
    Q_INVOKABLE int graphicsCall(const QString &command, const QVariantList &args = {});

signals:
    void scenesChanged();
    void layersChanged();
    void selectionChanged();
    void studioModeChanged();
    void uncueEnabledChanged();
    void transitionChanged();
    void statsChanged();
    void lastErrorChanged();
    void canvasesChanged();
    void motionTitlesChanged();
    void titleSourceAdded();
    void titleCuesChanged();
    void titleSetupsChanged();
    void thumbnailsChanged();
    void graphicsDone(const QString &action, bool ok, const QString &result);
    void graphicsReply(int token, bool ok, const QVariant &result);
    /* Sources with sound came or went, moved in or out of the program, or
     * their mixer settings or audio filters changed. */
    void audioSourcesChanged();
    void filtersChanged(const QString &target);

private:
    explicit EngineController(QObject *parent = nullptr);
    int m_graphicsToken = 0;

    struct SourceRecord {
        flux::broadcaster::engine::SourceId id = 0;
        flux::broadcaster::engine::SourceKind kind{};
        flux::broadcaster::engine::SourceSettings settings;
        QString name;
        std::vector<flux::broadcaster::engine::VideoFilter> filters;
        std::vector<flux::broadcaster::media::AudioFilterSpec> audioFilters;
    };

    flux::broadcaster::engine::SceneId editSceneId() const { return m_studioMode ? m_preview : m_program; }
    flux::broadcaster::engine::Scene *findScene(flux::broadcaster::engine::SceneId id);
    const flux::broadcaster::engine::Scene *findScene(flux::broadcaster::engine::SceneId id) const;
    int indexOf(flux::broadcaster::engine::SceneId id) const;
    const SourceRecord *findSource(flux::broadcaster::engine::SourceId id) const;
    flux::broadcaster::engine::Layer *selected();
    /* Layers of the edited scene on the viewed canvas; null where the
     * canvas follows the main layout (nothing to edit there). */
    std::vector<flux::broadcaster::engine::Layer> *editLayers();
    const std::vector<flux::broadcaster::engine::Layer> &shownLayers() const;
    flux::broadcaster::engine::Canvas viewSize() const;
    bool sourceUsed(flux::broadcaster::engine::SourceId source) const;
    SourceRecord *findSourceRecord(flux::broadcaster::engine::SourceId id);
    QString statusOf(flux::broadcaster::engine::SourceId id) const;
    /* Closes the engine's source and opens it again with its record's
     * settings after delayMs (a camera needs the old one gone first). */
    void reopenSource(flux::broadcaster::engine::SourceId id, int delayMs);
    void applyThumbnailInterval();

    flux::broadcaster::engine::SourceId createSource(flux::broadcaster::engine::SourceKind kind,
                                                     const flux::broadcaster::engine::SourceSettings &settings,
                                                     const QString &name,
                                                     flux::broadcaster::engine::SourceId id = 0);
    void addLayer(flux::broadcaster::engine::SourceId source);
    void transitionTo(flux::broadcaster::engine::SceneId scene, bool animate);
    /* Ends a running transition (its time is up, or something else takes
     * over), and puts the scene that left in the preview if they swap. */
    /* sync: false when the program changes again right away. */
    void finishTransition(bool sync = true);
    void setError(const QString &error);
    /* Live log: cues and program scene changes, one line each with the wall
     * clock and the engine clock, in logs/live-<date>.log. */
    void logEvent(const QString &event) const;
    void updateTitleCues();
    void updateTitleSetups();
    /* The source's options as the title server takes them. */
    void applyTitleOptions(flux::broadcaster::engine::SourceId id);
    /* Tells the engine which scenes the titles' masks show, and cues the
     * titles that came into the program and ask for it. */
    void syncTitleSources();
    /* The visible layers' sources of a scene, on any canvas. */
    std::set<flux::broadcaster::engine::SourceId> sceneSources(flux::broadcaster::engine::SceneId id) const;
    /* Titles leaving the program that ask to play out first: uncues them and
     * runs again() once they have, returning true. */
    bool deferForUncue(flux::broadcaster::engine::SceneId next, std::function<void()> again);
    /* Sends a store edit to the title server off this thread; then() runs
     * here after the answer. */
    void motionRequest(const QStringList &fields, std::function<void(bool, const QString &)> then = {});
    /* The title source cues of title id go to: one in the program first. */
    int graphicSource(const QString &id) const;
    QVariantMap motionTitle(const QString &id) const;

    /* Pushes a snapshot to the engine and schedules a save. */
    void commit(bool layersToo = true);
    void pollStats();

    void load();
    void save() const;
    void createDefaultCollection();
    QString collectionPath() const;

    std::vector<flux::broadcaster::engine::Scene> m_scenes;
    std::vector<SourceRecord> m_sources;
    flux::broadcaster::engine::SceneId m_program = 0;
    flux::broadcaster::engine::SceneId m_preview = 0;
    flux::broadcaster::engine::SceneId m_nextSceneId = 1;
    flux::broadcaster::engine::LayerId m_nextLayerId = 1;
    flux::broadcaster::engine::Canvas m_canvas;
    std::vector<flux::broadcaster::engine::CanvasInfo> m_canvases;
    flux::broadcaster::engine::CanvasId m_viewCanvas = flux::broadcaster::engine::kMainCanvas;
    flux::broadcaster::engine::CanvasId m_nextCanvasId = 1;
    bool m_studioMode = true;
    bool m_uncueEnabled = true;
    int m_transitionMs = 300;
    bool m_transitionActive = false;
    flux::broadcaster::engine::ActiveTransition m_transition;
    flux::broadcaster::engine::TransitionKind m_transitionKind = flux::broadcaster::engine::TransitionKind::Fade;
    bool m_swapScenes = true;
    /* The scene to preview once the running transition is over; 0: none. */
    flux::broadcaster::engine::SceneId m_previewAfter = 0;
    int m_selectedLayer = -1;

    QVariantMap m_stats;
    QStringList m_lastStatuses;
    QString m_lastError;
    QVariantList m_motionTitles;
    QString m_motionState;
    std::uint64_t m_motionStoreChanges = 0;
    bool m_motionRefreshAgain = false;
    QVariantList m_titleCues;
    QVariantList m_titleSetups;
    std::set<flux::broadcaster::engine::SourceId> m_programTitles;
    QTimer m_uncueTimer;
    std::function<void()> m_uncueThen;
    std::vector<flux::broadcaster::engine::SourceId> m_uncueWaiting;
    int m_uncuePolls = 0;
    QVariantList m_graphics;
    QHash<int, int> m_cuedRows; // source -> the cue row last taken from the dock
    bool m_sceneThumbnails = false;
    QVariantMap m_thumbnails;
    std::uint64_t m_thumbnailSerial = 0;
    QTimer m_thumbnailTimer;
    QTimer m_statsTimer;
    QTimer m_saveTimer;
    QTimer m_transitionTimer;
};

/* image://scenes/<scene id>?<serial>: the engine's newest thumbnail of a
 * scene (the serial only makes the URL change). */
class SceneThumbnailProvider : public QQuickImageProvider {
public:
    SceneThumbnailProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
