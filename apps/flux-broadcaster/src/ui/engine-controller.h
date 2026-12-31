#pragma once

/* The interface's view of the engine: scenes, layers, sources, transitions
 * and statistics, as QML properties and calls.
 *
 * It owns the editable scene collection, saves it as JSON, and hands the
 * engine an immutable snapshot after every change. */

#include "engine/engine.h"
#include "engine/projector-timers.h"
#include "engine/transition-table.h"
#include "engine/media/audio-filters.h"
#include "engine/media/audio-mixer.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <functional>
#include <optional>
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

/* A show or hide transition as the interface and the saved files write it:
 * {kind, direction, ms}. */
QVariantMap itemTransitionMap(const flux::broadcaster::engine::ItemTransition &item);
flux::broadcaster::engine::ItemTransition item_transition_from_json(const QJsonObject &object);
/* Audio filters as the scene collection and the profile keep them; kinds
 * nobody knows are left out. */
QJsonArray audio_filters_to_json(const std::vector<flux::broadcaster::media::AudioFilterSpec> &filters);
std::vector<flux::broadcaster::media::AudioFilterSpec> audio_filters_from_json(const QJsonArray &array);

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
    /* The chosen layers (indices); selectedLayer is the one of them that the
     * Properties show. */
    Q_PROPERTY(QVariantList selection READ selection NOTIFY selectionChanged)
    /* The edited scene's groups: [{group, name, visible, locked, expanded,
     * filterCount}]. */
    Q_PROPERTY(QVariantList layerGroups READ layerGroups NOTIFY layersChanged)
    Q_PROPERTY(bool canPaste READ canPaste NOTIFY selectionChanged)
    Q_PROPERTY(bool canPasteTransform READ canPasteTransform NOTIFY selectionChanged)
    Q_PROPERTY(bool canPasteFilters READ canPasteFilters NOTIFY selectionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool studioMode READ studioMode WRITE setStudioMode NOTIFY studioModeChanged)
    /* The Graphics dock's "Uncue before scene transition": off, no source's
     * own setting applies. Kept in the collection. */
    Q_PROPERTY(bool uncueEnabled READ uncueEnabled WRITE setUncueEnabled NOTIFY uncueEnabledChanged)
    Q_PROPERTY(int transitionMs READ transitionMs WRITE setTransitionMs NOTIFY transitionChanged)
    Q_PROPERTY(bool transitioning READ transitioning NOTIFY transitionChanged)
    /* The Scene Transitions, as OBS's: [{id, name, kind, kindLabel, fixed
     * (Cut and Fade), hasDuration, settings}], the one in use, the kinds that
     * can be added [{id, label}] and the luma wipe's patterns. */
    Q_PROPERTY(QVariantList transitions READ transitions NOTIFY transitionsChanged)
    Q_PROPERTY(int currentTransition READ currentTransition WRITE setCurrentTransition NOTIFY transitionChanged)
    Q_PROPERTY(QVariantList transitionKinds READ transitionKinds CONSTANT)
    Q_PROPERTY(QVariantList wipePatterns READ wipePatterns CONSTANT)
    /* The transition table (engine/transition-table.h): the rules [{source
     * (0: scenes, else the one whose cameras they are), from, to (a scene's
     * or a camera's id, "": any), transition, ms}]. Off: only the scenes' own
     * overrides (from any scene) hold. */
    Q_PROPERTY(QVariantList transitionTable READ transitionTable NOTIFY transitionTableChanged)
    Q_PROPERTY(bool transitionTableEnabled READ transitionTableEnabled WRITE setTransitionTableEnabled NOTIFY transitionTableChanged)
    /* What the next take of the preview runs, as transitionBetween() gives it. */
    Q_PROPERTY(QVariantMap nextTransition READ nextTransition NOTIFY nextTransitionChanged)
    /* [{id, transition, ms, black (fade to black), label}] */
    Q_PROPERTY(QVariantList quickTransitions READ quickTransitions NOTIFY transitionsChanged)
    Q_PROPERTY(double tbar READ tbar NOTIFY transitionChanged)
    Q_PROPERTY(bool fadedToBlack READ fadedToBlack NOTIFY transitionChanged)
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
    /* The cameras of the virtual sets (Virtual Set sources and graphics placed
     * in 3D): [{source, sourceName, camera, name, length (seconds of its move, 0:
     * it stands still), selected (the source shows it), inProgram, inPreview,
     * mode ("" at rest or on the graphic's timeline, "once", "loop",
     * "bounce"), reverse, speed (%), auto (starts as it comes into the
     * program), playing, started, ended, backwards, adjusted, fields {id:
     * value}}]. Where a move is now: cameraPosition(). */
    Q_PROPERTY(QVariantList cameras READ cameras NOTIFY camerasChanged)
    /* The Graphics dock: every title in the Flux Motion store [{id, name,
     * width, height, thumbnail, rows, columns, cells, kinds, sources (ids of
     * the title sources showing it), inCollection, inProgram, active, ending,
     * pending, remaining, row (the cue row last taken), source (the one cues
     * go to, or -1)}]. */
    Q_PROPERTY(QVariantList graphics READ graphics NOTIFY titleCuesChanged)
    /* The downstream keyer, top first: [{key, group (0: none), kind
     * "scene"|"graphic", name, source, enabled (its switch), on (on the
     * program)}]; keyGroups, top first: [{group, name, on, scenes (ids)}]. */
    Q_PROPERTY(QVariantList keys READ keys NOTIFY keysChanged)
    Q_PROPERTY(QVariantList keyGroups READ keyGroups NOTIFY keysChanged)
    /* The keyer's Transitions layer: how many of its rows (keys without a
     * group, then groups) are above it. What is above is drawn over the scene
     * transitions; what is below is part of what they go between. */
    Q_PROPERTY(int transitionsLayer READ transitionsLayer NOTIFY keysChanged)
    /* Hotkeys of scenes, sources, keys and graphics: id -> [combination],
     * kept with the collection (qml/HotkeyActions.qml). */
    Q_PROPERTY(QVariantMap collectionHotkeys READ collectionHotkeys NOTIFY collectionHotkeysChanged)
    Q_PROPERTY(int keyFadeMs READ keyFadeMs WRITE setKeyFadeMs NOTIFY keysChanged)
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
    /* The scope the collection's titles are kept under (title-store.h). */
    const QString &titleScope() const { return m_titleScope; }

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
    QVariantList transitions() const;
    int currentTransition() const { return m_currentTransition; }
    void setCurrentTransition(int id);
    QVariantList transitionKinds() const;
    QVariantList wipePatterns() const;
    QVariantList quickTransitions() const;
    double tbar() const;
    bool fadedToBlack() const { return m_black; }
    /* A new one is chosen at once; its id (0: no such kind). */
    Q_INVOKABLE int addTransition(const QString &kind, const QString &name);
    Q_INVOKABLE void removeTransition(int id);
    Q_INVOKABLE void renameTransition(int id, const QString &name);
    /* color, colorPoint (%), direction, swipeIn, pattern, softness (%),
     * invert; all but a cut: audioFade (fade_out_in, crossfade, fade_cut,
     * cut_fade); a stinger: path, point, pointType (ms, frame), audioInMs
     * and audioOutMs (from its start and before its end; 0: by the point),
     * monitor (off, only, both), volumeDb. */
    Q_INVOKABLE void setTransitionSetting(int id, const QString &key, const QVariant &value);
    /* Back to the kind's own values (a stinger keeps its video). */
    Q_INVOKABLE void resetTransitionSettings(int id);
    /* A luma wipe pattern's index, as the shader and the preview draw it. */
    Q_INVOKABLE int wipePatternIndex(const QString &id) const;
    Q_INVOKABLE void addQuickTransition(int transition, int ms);
    Q_INVOKABLE void removeQuickTransition(int id);
    /* A quick transition's button: the transition it uses (any of the list),
     * its duration, or fade to black. */
    Q_INVOKABLE void setQuickTransition(int id, int transition, int ms, bool black);
    Q_INVOKABLE void quickTransition(int id);
    /* The program to black and back; ms below 0: the transition's time. */
    Q_INVOKABLE void fadeToBlack(int ms = -1);
    /* The T-bar: 0..1 of the way while it is held; let go at an end, the
     * transition is done or undone. */
    Q_INVOKABLE void setTbar(double value);
    Q_INVOKABLE void releaseTbar();
    /* What transitions to this scene, instead of the one in use; transition
     * 0: no override. */
    Q_INVOKABLE QVariantMap sceneTransition(int sceneIndex) const;
    Q_INVOKABLE void setSceneTransition(int sceneIndex, int transition, int ms);
    QVariantList transitionTable() const;
    bool transitionTableEnabled() const { return m_transitionTable.enabled; }
    void setTransitionTableEnabled(bool on);
    /* The same rule for every cell [{from, to}]; transition 0: none. */
    Q_INVOKABLE void setTransitionRules(int source, const QVariantList &cells, int transition, int ms);
    /* What runs {transition, name, ms, hasDuration, rule (false: the one in
     * use)} from one scene or camera to another, and at the next take of the
     * preview. */
    Q_INVOKABLE QVariantMap transitionBetween(int source, const QString &from, const QString &to) const;
    QVariantMap nextTransition() const;
    int transitionByName(const QString &name) const;
    static QString transitionKindLabel(flux::broadcaster::engine::TransitionKind kind);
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
    /* The program or the preview ("preview") as a PNG in `folder`; empty:
     * Pictures/Flux Broadcaster. screenshotSaved or lastError follows. */
    Q_INVOKABLE void takeScreenshot(const QString &which, const QString &folder = {});
    Q_INVOKABLE QString screenshotFolder(const QString &chosen = {}) const;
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

    /* Virtual set cameras (engine-controller-cameras.cpp). camera "" is the one
     * the source shows. */
    QVariantList cameras() const { return m_cameras; }
    Q_INVOKABLE QVariantMap cameraState(int source, const QString &camera) const;
    Q_INVOKABLE double cameraPosition(int source, const QString &camera) const;
    /* What an operator adjusts: [{id, label, unit, decimals, from, to, base, step}]. */
    Q_INVOKABLE QVariantList cameraFields() const;
    /* play (on from where it is held), forward, reverse, turn (around, where it
     * is), restart, pause, toggle, end, reset, seek (to value seconds). */
    Q_INVOKABLE bool cameraControl(int source, const QString &camera, const QString &action, double value = 0);
    /* An adjustment field, or mode, reverse, speed, auto. */
    Q_INVOKABLE bool setCameraSetting(int source, const QString &camera, const QString &field, const QVariant &value);
    Q_INVOKABLE bool adjustCamera(int source, const QString &camera, const QString &field, double by);
    Q_INVOKABLE void resetCameraAdjust(int source, const QString &camera);
    /* The source's own camera, wherever it is shown without another. In studio
     * mode it goes into the preview, and to the program with the next take, as
     * a scene does; target "program": straight there, "preview": only there. */
    Q_INVOKABLE bool selectCamera(int source, const QString &camera, const QString &target = {});
    /* A scene together with the camera of a set in it: into the preview in
     * studio mode, else to the program with its transition, while the scene
     * that leaves keeps its camera. False when the scene does not show the
     * set, or the set has no such camera. Targets as selectCamera's. */
    bool showSceneCamera(int index, int source, const QString &camera, const QString &target = {});
    /* The camera of one layer of the edited scene, or of a source in a scene;
     * "" is the source's. */
    Q_INVOKABLE void setLayerCamera(int index, const QString &camera);
    Q_INVOKABLE bool setSceneCamera(int scene, int source, const QString &camera);
    QVariantList graphics() const { return m_graphics; }

    /* Scenes */
    Q_INVOKABLE void addScene();
    /* Undo and redo of the scene collection's edits: scenes, layers, groups
     * and sources (not the downstream keyer, the sound levels, or which scene
     * is on the program). */
    bool canUndo() const { return !m_history.empty(); }
    bool canRedo() const { return !m_redoHistory.empty(); }
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    /* Scenes and sources share their names, as in OBS: a name in use is
     * refused (false, and lastError says so). */
    Q_INVOKABLE bool renameScene(int index, const QString &name);
    Q_INVOKABLE void setSceneHidden(int index, bool hidden);
    Q_INVOKABLE void setSceneColor(int index, const QString &color);
    Q_INVOKABLE void removeScene(int index);
    /* Studio mode: puts the scene in preview. Otherwise: cuts to it. */
    Q_INVOKABLE void activateScene(int index);
    Q_INVOKABLE void activateSceneById(int scene);
    QVariantMap collectionHotkeys() const { return m_hotkeys; }
    Q_INVOKABLE void setCollectionHotkey(const QString &id, const QStringList &keys);
    Q_INVOKABLE void resetCollectionHotkey(const QString &id);
    /* {scenes: [{id, name, items: [{source, name}]}], media: [{source, name, slideshow,
     * files: [a playlist's file names]}]} */
    Q_INVOKABLE QVariantMap hotkeyTargets() const;
    /* Every item of the source in the scene, on every canvas. */
    Q_INVOKABLE void setSceneItemVisible(int scene, int source, bool visible);
    /* For Scene Automations. once: the show or hide transition of this change
     * only (null: each layer's own). */
    void setSceneItem(int scene, int source, bool visible,
                      const flux::broadcaster::engine::ItemTransition *once);
    /* 1 shown, 0 hidden, -1 not in the scene. */
    int sceneItemState(int scene, int source) const;
    QVariantList sourceList() const; /* [{source, name, kind}] */
    /* On the program (with the keyer), or in the preview scene. */
    bool sourceShown(int source, bool preview) const;
    /* The scene to the program with a transition (0: the usual one) over ms
     * (0: the usual time). */
    void programScene(int scene, int transition, int ms);
    void logAutomation(const QString &text) const { logEvent(QStringLiteral("automation\t") + text); }
    Q_INVOKABLE void cut();
    /* The chosen transition, over transitionMs; nothing while one runs. */
    Q_INVOKABLE void transition();
    /* With another than the usual (0), or for another time (-1). */
    void transitionWith(int transition, int ms);

    /* Sources: kind is test_pattern, color, display, window, camera, image.
     * For display/window/camera, targets(kind) lists what can be chosen. */
    Q_INVOKABLE QVariantList targets(const QString &kind) const;
    /* Devices for Settings → Devices, each { id, name (the user's, or
     * empty), deviceName (the system's), connected }: kind "camera" (id: the
     * symbolic link), "audio_input" (WASAPI and ASIO), "audio_output"; or
     * "missing", names given to devices not connected now. */
    Q_INVOKABLE QVariantList devices(const QString &kind) const;
    /* The user's name for a device, kept in settings.json (deviceNames);
     * empty: the system's name again. Sources of the device still called by
     * the old name take the new one. */
    Q_INVOKABLE void setDeviceName(const QString &id, const QString &name);
    /* The new source's id, 0 when it could not be made. A scene is one source
     * however many scenes show it: adding it again adds the same one. */
    Q_INVOKABLE int addSource(const QString &kind, const QString &target, const QString &label,
                               const QString &name = {}, bool visible = true);
    /* "Add existing": the sources the scenes have that can go into the edited
     * one, newest first: [{source, name, kind (id), icon, title (a graphic's),
     * video, scenes (names), here (already in the edited scene)}]; and one
     * more layer of one. The layer shows the same source, not a copy. */
    Q_INVOKABLE QVariantList existingSources() const;
    Q_INVOKABLE void addExistingSource(int source, bool visible);
    /* The name itself when nothing else has it, else "name 2", "name 3"... */
    Q_INVOKABLE QString freeSourceName(const QString &wanted) const { return uniqueSourceName(wanted, 0); }
    int transitionsLayer() const;
    Q_INVOKABLE void moveTransitionsLayer(int delta);
    QVariantList keys() const;
    int keyFadeMs() const { return m_keyFadeMs; }
    void setKeyFadeMs(int ms);
    QVariantList keyGroups() const;
    Q_INVOKABLE void addKeyScene(int scene, int group = 0);
    Q_INVOKABLE void addKeyGraphic(const QString &titleId, int group = 0);
    Q_INVOKABLE void removeKey(int key);
    /* By delta places among the keys of its group (-1: one up). */
    Q_INVOKABLE void moveKey(int key, int delta);
    Q_INVOKABLE void setKeyOn(int key, bool on);
    /* How a key comes and goes: kind "none" (a cut), "fade", "slide" or
     * "swipe"; ms 0: the keyer's time. */
    Q_INVOKABLE void setKeyTransition(int key, const QString &kind, const QString &direction, int ms);
    /* Groups: switched as one, by hand or with the scenes assigned to them. */
    Q_INVOKABLE int addKeyGroup();
    Q_INVOKABLE void renameKeyGroup(int group, const QString &name);
    Q_INVOKABLE void removeKeyGroup(int group);
    Q_INVOKABLE void moveKeyGroup(int group, int delta);
    Q_INVOKABLE void setKeyGroupOn(int group, bool on);
    Q_INVOKABLE void setKeyGroupExpanded(int group, bool expanded);
    Q_INVOKABLE void setKeyGroupScene(int group, int scene, bool assigned);
    /* The keyer's list as dragged, top first: {key}, {group} (a header; the
     * keys after it are in it) and {transitions}. Keys before any header are
     * on their own. Refused when a group would hold the same picture twice. */
    Q_INVOKABLE void arrangeKeys(const QVariantList &rows);
    Q_INVOKABLE void addImage(const QUrl &file);
    /* A media file, or a URL (srt://, rtmp://, rtsp://, udp://, http(s)). */
    Q_INVOKABLE void addMedia(const QUrl &file);
    /* Files dropped on a dock: "sources" takes pictures, video and sound, "graphics" takes .fxm/.fxmt. */
    Q_INVOKABLE bool acceptsFiles(const QList<QUrl> &files, const QString &dock) const;
    Q_INVOKABLE void dropFiles(const QList<QUrl> &files, const QString &dock);
    /* Media sources: action play, pause, restart or seek (value: seconds
     * from the start); a playlist's next, previous or item (value: the
     * index); state {position, duration, paused, ended, live,
     * waiting (ready, until the program starts it), preloaded (0..1 of the
     * file in memory, -1: not kept there), index and count (a playlist's)}. */
    Q_INVOKABLE void mediaControl(int source, const QString &action, double value = 0);
    /* A source looked at in a list: a file waiting for the program plays
     * meanwhile, and then waits at its start again. */
    Q_INVOKABLE void lookAtSource(int source, bool on);
    /* A file opened on its own, to choose a section of it: not in any scene,
     * not in the mixer, whatever the program does. The id works with
     * SourcePreviewItem, mediaState and mediaControl (hold: stand on the
     * picture at `value`; play, pause); 0: it could not open. */
    Q_INVOKABLE int openMediaPreview(const QString &path, bool hardware = true);
    Q_INVOKABLE void closeMediaPreview(int source);
    /* Its sound on the main monitoring device, or silent. */
    Q_INVOKABLE void hearMediaPreview(int source, bool on);
    /* A camera's modes {modes: [{width, height, fps, format}], mode: the one
     * it is open in, canvasFps}; no modes before it has opened. */
    Q_INVOKABLE QVariantMap cameraModes(int source) const;
    /* The driver's own window: "video", or "crossbar". */
    Q_INVOKABLE void openCameraDialog(int source, const QString &dialog);
    Q_INVOKABLE QVariantMap mediaState(int source) const;
    /* The media and slideshow sources a scene shows, the ones in its nested
     * scenes too. 0: the program's scene; -1: the preview's (Studio Mode). */
    Q_INVOKABLE QVariantList sceneMedia(int scene) const;
    /* In the program now, by itself or inside a scene. */
    Q_INVOKABLE bool sourceOnAir(int source) const;
    /* A media file's {known, opened, duration, video, audio}, for a list of
     * files: read in the background the first time (known: false until then;
     * mediaFileRead tells when it is there), and again when asked to. */
    Q_INVOKABLE QVariantMap mediaFile(const QString &path, bool again = false);
    /* The media sources of the project, the ones on air first: {source, name, icon, onAir}. */
    Q_INVOKABLE QVariantList mediaSources() const;

    /* Browser sources: action refresh, or window (the page in a window with
     * the same cookies, to sign in). */
    Q_INVOKABLE void browserControl(int source, const QString &action);
    /* What is done in the Interact window, to a browser source's page. type:
     * press, release, move, wheel (x, y in the page's pixels; button,
     * buttons, modifiers as Qt has them; clicks; dx, dy), or keyDown, keyUp
     * (key, text, modifiers). */
    Q_INVOKABLE void browserInput(int source, const QVariantMap &event);
    /* Where a WHIP input is published to, one URL for each network. */
    Q_INVOKABLE QStringList whipUrls(int source) const;
    Q_INVOKABLE void copyText(const QString &text) const;

    /* Layers of the edited scene */
    Q_INVOKABLE void selectLayer(int index);
    QVariantList selection() const;
    Q_INVOKABLE void toggleSelected(int index);
    Q_INVOKABLE void selectTo(int index);
    Q_INVOKABLE void selectGroup(int group);
    Q_INVOKABLE void removeSelected();
    /* up, down, top, bottom */
    Q_INVOKABLE void orderSelected(const QString &action);
    Q_INVOKABLE void dragLayer(int from, int to, int group);
    /* A group dragged as one: before the layer at `to` (the list's size: to
     * the end), never inside another group. */
    Q_INVOKABLE void dragGroup(int group, int to);
    QVariantList layerGroups() const;
    Q_INVOKABLE void groupSelected();
    Q_INVOKABLE void ungroup(int group);
    Q_INVOKABLE void removeGroup(int group);
    Q_INVOKABLE void renameGroup(int group, const QString &name);
    /* visible, locked, expanded */
    Q_INVOKABLE void setGroupFlag(int group, const QString &key, bool value);
    bool canPaste() const { return !m_clipboard.empty(); }
    bool canPasteTransform() const { return m_copiedTransform.has_value(); }
    bool canPasteFilters() const { return m_copiedFilters.has_value(); }
    Q_INVOKABLE void copySelected();
    Q_INVOKABLE void pasteLayers(bool reference);
    Q_INVOKABLE void copyTransform();
    Q_INVOKABLE void pasteTransform();
    Q_INVOKABLE void copyFilters();
    Q_INVOKABLE void pasteFilters();

    /* Files the collection names that are not where it says: {path, name,
     * usedBy}. Media, images, slideshows, local pages, filters' files and
     * stingers (not what is inside a graphic). */
    Q_INVOKABLE QVariantList missingFiles() const;
    /* Puts `file` wherever `path` is named, and takes with it the other
     * missing files that lie in the same folder; how many were found. */
    Q_INVOKABLE int replaceMissingFile(const QString &path, const QUrl &file);
    /* Looks for every missing file by its name, under a folder. */
    Q_INVOKABLE int findMissingFiles(const QUrl &folder);
    /* Takes the collection's mentions of `path` away (no file is touched):
     * the source, filter or stinger stays, without it; a playlist and a
     * slideshow lose the entry. */
    Q_INVOKABLE void removeMissingFile(const QString &path);
    Q_INVOKABLE void removeAllMissingFiles();
    Q_INVOKABLE void transformSelected(const QString &action);
    Q_INVOKABLE void setSelectedColor(const QString &color);
    /* Blending modes (ids of scene.h kLayerBlendIds): of the chosen layers, or
     * of one source's layer in the edited scene (the chosen one, else its
     * first; "" when the scene has none). */
    Q_INVOKABLE void setSelectedBlend(const QString &blend);
    Q_INVOKABLE QString sourceBlend(int source) const;
    Q_INVOKABLE void setSourceBlend(int source, const QString &blend);
    Q_INVOKABLE void setItemTransition(bool show, const QString &kind, const QString &direction, int ms);
    /* How the chosen layers stand in their bounding box (ids of scene.h
     * kLayerBoundsIds); the box starts as the rectangle they have. */
    Q_INVOKABLE void setSelectedBounds(const QString &bounds);
    /* The preview: what can be seen of the edited scene, top first, in canvas
     * pixels: [{index, x, y, width, height, rotation, locked, selected,
     * bounds (the rectangle is a bounding box), aspect (the picture's own,
     * cropped), flipH, flipV, cropLeft.. (source pixels), scaleX, scaleY
     * (canvas pixels for each)}].
     * The edits below go to the engine only, until finishEdit(). */
    Q_INVOKABLE QVariantList layerRects() const;
    Q_INVOKABLE void moveSelectedBy(double dx, double dy);
    Q_INVOKABLE void setLayerRect(int index, double x, double y, double width, double height, bool flipH, bool flipV);
    Q_INVOKABLE void setLayerRotation(int index, double degrees);
    /* The edges cut inwards by canvas pixels, from where `start` (an entry of
     * layerRects) had them. */
    Q_INVOKABLE void cropLayerFrom(const QVariantMap &start, double left, double top, double right, double bottom);
    /* Chosen together, the last one the main one. */
    Q_INVOKABLE void selectLayers(const QVariantList &indices);
    Q_INVOKABLE void finishEdit();
    Q_INVOKABLE void duplicateScene(int index);
    Q_INVOKABLE void moveScene(int index, int delta);
    /* Dragged in the list: the scene at `from` goes before the one at `to`
     * (the number of scenes: to the end). */
    Q_INVOKABLE void dragScene(int from, int to);
    Q_INVOKABLE void setLayerVisible(int index, bool visible);
    Q_INVOKABLE void setLayerLocked(int index, bool locked);
    /* x, y, width, height, rotation, opacity (0..100), cropLeft, cropTop,
     * cropRight, cropBottom, boundsAlign (0..8), boundsCrop (0, 1). */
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
    Q_INVOKABLE bool renameSource(int source, const QString &name);
    /* Stops a source (its device is released; its layers stay, empty) or
     * starts it again. Kept in the collection. */
    Q_INVOKABLE void setSourceRunning(int source, bool running);
    /* Closes and opens the source again. */
    Q_INVOKABLE void restartSource(int source);
    /* Draws every scene thumbnail again now. */
    Q_INVOKABLE void refreshThumbnails();

    /* Filters. target: "video:<source id>", "audio:<source id>" or
     * "scene:<scene index>" or "group:<scene index>:<group>" (the filters of
     * a folder of the Sources list) or "audio:master" (the profile's). Each filter: {kind, name, enabled, values {key:
     * number}, file}. setFilters replaces the whole list. filterKinds("video"
     * | "audio"): [{kind, label, params: [{key, label, type (number, color,
     * file), min, max, step, value (default), unit}]}]. live: a slider
     * being dragged; the engine shows it at once, and the change is kept (an
     * undo step, saved, told to the other views) by the call without live
     * that ends the drag. */
    Q_INVOKABLE QVariantList filters(const QString &target) const;
    Q_INVOKABLE void setFilters(const QString &target, const QVariantList &filters, bool live = false);
    Q_INVOKABLE QVariantList filterKinds(const QString &type) const;
    /* Why a custom shader filter's file does not run (empty: it does). */
    Q_INVOKABLE QString shaderError(const QString &file) const;
    /* A plugin video filter with regions, the index-th of target: {running,
     * status, picture (an image:// URL), regions: [{id, obscured, x, y,
     * width, height}]}. */
    Q_INVOKABLE QVariantMap filterState(const QString &target, int index) const;
    Q_INVOKABLE void pickFilterRegion(const QString &target, int index, int region);
    /* The scene at index: {id, name, filterCount}. */
    Q_INVOKABLE QVariantMap sceneInfo(int index) const;

    /* Plugins found at start-up: [{name (the DLL's), title, icon, version,
     * author, description, path, loaded, enabled (the user's choice), restart
     * (that choice waits for one), settingsKey, error, offers}], and their
     * recent log lines. */
    Q_INVOKABLE QVariantList plugins() const;
    /* From the next start: a plugin that is off is not loaded at all. */
    Q_INVOKABLE void setPluginEnabled(const QString &name, bool enabled);
    /* The plugins that offer sources: [{plugin, title, icon}]. What each
     * offers: targets("plugin:" + plugin). */
    Q_PROPERTY(QVariantList pluginSourceKinds READ pluginSourceKinds CONSTANT)
    QVariantList pluginSourceKinds() const;
    Q_INVOKABLE QString pluginLog() const;
    /* Plugin windows: [{plugin, id, title}]; the plugins load before the
     * interface, so the list does not change. */
    /* The plugins' docks: [{plugin, id, title, icon, url, key, settingsKey}],
     * and the object a dock's QML talks to. */
    Q_PROPERTY(QVariantList pluginDocks READ pluginDocks CONSTANT)
    QVariantList pluginDocks() const;
    /* The badges the plugins put on their docks: key -> [badge, alternate]
     * (FluxBadge values). */
    Q_PROPERTY(QVariantMap pluginDockBadges READ pluginDockBadges NOTIFY pluginDockBadgesChanged)
    QVariantMap pluginDockBadges() const { return m_pluginDockBadges; }
    void setPluginDockBadge(const QString &key, int badge, int alternate);
    Q_INVOKABLE QObject *pluginDockBackend(const QString &plugin, const QString &id) const;
    /* Plugin pages of Settings: [{plugin, id, title, icon, url ("" without QML of its own)}], and one page's fields. */
    /* The plugins' own commands for hotkeys: [{plugin, id, group, label, keys,
     * holds}]. */
    Q_PROPERTY(QVariantList pluginHotkeys READ pluginHotkeys CONSTANT)
    QVariantList pluginHotkeys() const;
    Q_INVOKABLE void runPluginHotkey(const QString &plugin, const QString &id, bool pressed);
    Q_PROPERTY(QVariantList pluginSettingsPages READ pluginSettingsPages CONSTANT)
    QVariantList pluginSettingsPages() const;
    /* A page's own QML (url) gets this as `backend`. */
    Q_INVOKABLE QObject *pluginSettingsBackend(const QString &plugin, const QString &id) const;
    /* The icon it goes by. */
    QString pluginIcon(const QString &plugin) const;
    /* What the plugins may run: HotkeyActions keeps it up to date and acts on
     * pluginActionRequested. [{id, group, label, state, holds, enabled}] */
    Q_INVOKABLE void setPluginActions(const QVariantList &actions) { m_pluginActions = actions; }
    Q_INVOKABLE QVariantList pluginSettings(const QString &plugin, const QString &id) const;
    Q_INVOKABLE void setPluginSetting(const QString &plugin, const QString &id, const QString &key,
                                      const QString &value);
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
    /* The teleprompter's text in this collection ({title, script, position}).
     * `save` schedules the collection to be written. */
    QJsonObject prompterText() const { return m_prompterText; }
    /* The Scene Switcher's macros, kept with the collection (scene-switcher.h). */
    QJsonObject switcherData() const { return m_switcher; }
    /* The profile's part of the setup: canvas size and frame rate, studio
     * mode, swapping scenes, uncue before a transition. Saved with the
     * profile (workspace.h); a profile that has none yet takes what is set. */
    void saveProfileSettings() const;
    void reloadProfileSettings();
    void setSwitcherData(const QJsonObject &data);
    int programSceneId() const { return int(m_program); }
    int previewSceneId() const { return int(m_preview); }
    void setPrompterText(const QJsonObject &text, bool save);
    /* The media sources marked for the projector timers (setting "projectorTimer"). */
    std::vector<flux::broadcaster::timers::MediaSource> timedSources() const;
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
        QString monitorOn; /* monitoring device ids, "mon1,mon2"; empty: the first */
        double offsetMs = 0;
        std::uint32_t tracks = flux::broadcaster::media::kAllAudioTracks;
        bool mono = false;
        double pan = 0; /* -100 (left) to 100 (right) */
        bool mixerHidden = false; /* kept out of the mixer; heard all the same */
        std::vector<flux::broadcaster::media::AudioFilterSpec> filters;
    };
    std::vector<AudioSourceInfo> audioSources() const;
    /* What a VST3 filter's plugin keeps (by the filter's _uid). */
    void setAudioFilterState(flux::broadcaster::engine::SourceId id, std::uint64_t uid, const std::string &state);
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
    Q_INVOKABLE void cueTitleRow(int source, int row, bool reload = false);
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
    Q_INVOKABLE bool cueGraphic(const QString &id, int row, bool reload = false);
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
    /* Shows an error where the engine's own are shown. */
    Q_INVOKABLE void reportError(const QString &text) { setError(text); }
    Q_INVOKABLE int graphicsCall(const QString &command, const QVariantList &args = {});

signals:
    void screenshotSaved(const QString &path);
    void historyChanged();
    /* Another collection was opened: its teleprompter text. */
    void prompterTextLoaded();
    void switcherLoaded();
    void collectionHotkeysChanged();
    /* A plugin asks for its page of Settings ("plugin:<name>/<id>"). */
    void pluginSettingsRequested(const QString &key);
    /* A plugin runs one of the hotkey actions. */
    void pluginActionRequested(const QString &id, bool pressed);
    void pluginDockBadgesChanged();
    void scenesChanged();
    void sceneRenamed(const QString &from, const QString &to);
    void layersChanged();
    void selectionChanged();
    void studioModeChanged();
    void uncueEnabledChanged();
    void keysChanged();
    void transitionChanged();
    void transitionsChanged();
    void transitionTableChanged();
    void nextTransitionChanged();
    void statsChanged();
    void lastErrorChanged();
    void canvasesChanged();
    void motionTitlesChanged();
    void titleSourceAdded();
    void titleCuesChanged();
    void titleSetupsChanged();
    void camerasChanged();
    void thumbnailsChanged();
    void graphicsDone(const QString &action, bool ok, const QString &result);
    void graphicsReply(int token, bool ok, const QVariant &result);
    /* Sources with sound came or went, moved in or out of the program, or
     * their mixer settings or audio filters changed. */
    void audioSourcesChanged();
    void filtersChanged(const QString &target);
    void mediaFileRead(const QString &path);
    /* A media source's playlist is another. */
    void mediaListsChanged();

private:
    /* The settings of the built-in effects (engine/video-effects.h). */
    QVariantList blurParams() const;
    QVariantList sdfEffectParams() const;
    QVariantList shapeMaskParams() const;
    QVariantList colorGradeParams() const;
    QVariantList transformParams() const;
    QVariantList sharpenParams() const;
    QVariantList styleParams(const QString &kind) const;
    QVariantList dynamicMaskParams() const;
    QVariantList customShaderParams() const;
    QVariantList nvidiaFilterKinds() const;
    QVariantList nvidiaVideoFilterKinds() const;

    QVariantMap m_pluginDockBadges;
    QVariantList m_pluginActions;
    friend class PluginBridge;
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

    /* The key in m_views of a graphic's 9:16 view. */
    static QString tallViewKey(flux::broadcaster::engine::SourceId source) { return QStringLiteral("tall:%1").arg(source); }

    /* A virtual set seen from one of its cameras, as the input of a panel
     * graphic's window ("view:<source>:<camera>"): a hidden copy of the set's
     * source in a hidden scene, neither listed nor saved. */
    struct CameraView {
        SourceRecord record; /* the copy */
        flux::broadcaster::engine::Scene scene;
        bool window = false; /* a graphic's window shows it */
    };
    std::map<QString, CameraView> m_views;
    /* A window's "scene" value: a scene's id, or a camera view's. */
    flux::broadcaster::engine::SceneId maskScene(const QString &value) const;
    /* The scenes a source shows inside itself (a graphic's windows, the
     * pictures standing in a virtual set). */
    std::vector<flux::broadcaster::engine::SceneId> inputScenes(const SourceRecord &record) const;
    bool isVirtualSet(const SourceRecord &record) const;
    /* A source's icon and kind as shown: a graphic that is a virtual set goes
     * as one. */
    QString iconOf(const SourceRecord &record) const;
    QString labelOf(const SourceRecord &record) const;
    void syncCameraViews();
    void closeCameraViews();

    /* A camera of a source, wherever it is shown. */
    using CameraRef = std::pair<flux::broadcaster::engine::SourceId, std::string>;
    struct CameraInfo {
        std::string id;
        QString name;
        double begin = 0;  /* title time where its move starts */
        double length = 0; /* of its move, seconds; 0: it stands still */
    };
    std::vector<CameraInfo> sourceCameras(const SourceRecord &record) const;
    /* The one the source itself shows; "" while a graphic's timeline switches. */
    std::string sourceCamera(const SourceRecord &record) const;
    /* The same for another value of its "camera" setting. */
    std::string resolveCamera(const SourceRecord &record, const std::string &chosen) const;
    /* The one a layer shows: its own, else the source's. */
    std::string layerCamera(const SourceRecord &record, const flux::broadcaster::engine::Layer &layer) const;
    /* Where a scene has its choice of a source's camera: 0, the source (a
     * layer without a camera of its own shows it); else the id of the layer
     * with its own. Nothing when the scene does not show the source. */
    std::optional<std::uint64_t> cameraPlace(flux::broadcaster::engine::SceneId scene,
                                             flux::broadcaster::engine::SourceId source) const;
    /* The layers a scene shows, also in its scene sources, until one is it. */
    bool anyLayer(flux::broadcaster::engine::SceneId scene,
                  const std::function<bool(const flux::broadcaster::engine::Layer &)> &is) const;
    const flux::broadcaster::engine::Layer *layerById(std::uint64_t id) const;
    /* The camera at a place, as the "camera" setting ("": the timeline's). */
    std::string placeCamera(const SourceRecord &record, std::uint64_t place) const;
    void setPlaceCamera(SourceRecord &record, std::uint64_t place, const std::string &camera);
    /* What the program shows of a source, and what the next take brings. */
    std::string airCamera(const SourceRecord &record) const;
    std::string nextCamera(const SourceRecord &record) const;
    /* Cameras chosen for sources, as their "camera" setting, and for which
     * place: the source (0) or a layer with a camera of its own. */
    struct CameraPick {
        std::string camera;
        std::uint64_t layer = 0;
    };
    using CameraChoice = std::map<flux::broadcaster::engine::SourceId, CameraPick>;
    static const CameraPick *pickFor(const CameraChoice &choice, const flux::broadcaster::engine::Layer &layer);
    /* Studio mode: what the preview shows instead of the ones the sources are
     * on; what it shows after the running transition; and what the scene that
     * leaves the program keeps meanwhile. */
    void takeSceneCamera(flux::broadcaster::engine::SceneId scene, flux::broadcaster::engine::SourceId source,
                         const std::string &camera);
    CameraChoice m_previewCameras, m_previewCamerasAfter, m_leavingCameras;
    /* What a source's own picture is of, where that is not the camera it is
     * on: a take leaves both pictures as they are, on the cameras they had. */
    std::map<flux::broadcaster::engine::SourceId, std::string> m_drawnCameras;
    std::string drawnCamera(const SourceRecord &record) const;
    SourceRecord drawnRecord(const SourceRecord &record) const;
    /* The source or the view with a camera's picture; 0: none is open. */
    flux::broadcaster::engine::SourceId cameraSource(const SourceRecord &record, const std::string &camera) const;
    void showCamera(flux::broadcaster::engine::SourceId source, std::uint64_t place, const std::string &camera);
    void setShownCamera(SourceRecord &record, const std::string &camera);
    void takePreviewCameras();
    void settleCameras();
    void returnCameras();
    void pruneCameras();
    bool cameraWaits(const SourceRecord &record, const std::string &chosen) const;
    bool previewCamerasLoading() const;
    flux::broadcaster::engine::SceneId cameraScene(flux::broadcaster::engine::RenderState &state,
                                                   flux::broadcaster::engine::SceneId id, const CameraChoice &choice,
                                                   int slot, std::set<flux::broadcaster::engine::SceneId> &open) const;
    QTimer m_previewCameraTimer;
    /* The source a camera view is a view of; any other source itself. */
    flux::broadcaster::engine::SourceId baseSource(flux::broadcaster::engine::SourceId id) const;
    /* The view a layer with a camera of its own shows, 0 without. */
    flux::broadcaster::engine::SourceId layerView(const flux::broadcaster::engine::Layer &layer) const;
    std::map<QString, flux::broadcaster::engine::SourceId> layerViews() const;
    std::set<CameraRef> sceneCameras(flux::broadcaster::engine::SceneId id, const CameraChoice &choice = {}) const;
    std::set<CameraRef> programCameras() const;
    flux::render::CameraClock cameraClock(const SourceRecord &record, const CameraInfo &camera) const;
    QJsonArray cameraPlays(const SourceRecord &record) const;
    void configureSet(const SourceRecord &record);
    void applyCameras(flux::broadcaster::engine::SourceId id);
    void reanchorCamera(const SourceRecord &record, const std::string &camera, const std::string &field);
    void cueViews(flux::broadcaster::engine::SourceId id, bool on, int row = -1, bool reload = false);
    void whenViewReady(const QString &target, flux::broadcaster::engine::SourceId source, const std::string &camera,
                       std::function<void()> change);
    void syncCameras();
    void updateCameras();
    QVariantMap cameraMap(const SourceRecord &record, const CameraInfo &camera) const;
    /* Cameras that were started, by their clocks; a held one keeps its way. */
    std::map<CameraRef, flux::render::CameraClock> m_cameraRuns;
    std::set<CameraRef> m_cameraBackwards;
    std::set<CameraRef> m_programCameras;
    std::map<QString, flux::broadcaster::engine::SourceId> m_comingViews; /* about to be shown */
    std::map<QString, int> m_viewTickets;
    QVariantList m_cameras;
    QTimer m_cameraTimer;
    bool m_syncingCameras = false;
    void applyTitleOptions(const SourceRecord &record);

    flux::broadcaster::engine::SceneId editSceneId() const { return m_studioMode ? m_preview : m_program; }
    flux::broadcaster::engine::Scene *findScene(flux::broadcaster::engine::SceneId id);
    const flux::broadcaster::engine::Scene *findScene(flux::broadcaster::engine::SceneId id) const;
    int indexOf(flux::broadcaster::engine::SceneId id) const;
    const SourceRecord *findSource(flux::broadcaster::engine::SourceId id) const;
    flux::broadcaster::engine::Layer *selected();
    /* The edited scene's layer of a source: the chosen one, else the first. */
    flux::broadcaster::engine::Layer *layerOfSource(int source);
    /* Layers of the edited scene on the viewed canvas; null where the
     * canvas follows the main layout (nothing to edit there). */
    std::vector<flux::broadcaster::engine::Layer> *editLayers();
    const std::vector<flux::broadcaster::engine::Layer> &shownLayers() const;
    flux::broadcaster::engine::Canvas viewSize() const;
    bool sourceUsed(flux::broadcaster::engine::SourceId source) const;
    SourceRecord *findSourceRecord(flux::broadcaster::engine::SourceId id);
    QString statusOf(flux::broadcaster::engine::SourceId id) const;
    /* "ok", "warn" or "bad": how the source delivers (a capture card giving
     * fewer pictures than its mode, a stream dropping them). */
    QString healthOf(flux::broadcaster::engine::SourceId id) const;
    /* Closes the engine's source and opens it again with its record's
     * settings after delayMs (a camera needs the old one gone first). */
    void reopenSource(flux::broadcaster::engine::SourceId id, int delayMs);
    void applyThumbnailInterval();
    /* settings.json's deviceNames to the engine. */
    void applyDeviceNames();

    flux::broadcaster::engine::SourceId createSource(flux::broadcaster::engine::SourceKind kind,
                                                     const flux::broadcaster::engine::SourceSettings &settings,
                                                     const QString &name,
                                                     flux::broadcaster::engine::SourceId id = 0);
    void addLayer(flux::broadcaster::engine::SourceId source, bool visible = true);
    /* forced: a transition's id, instead of the scene's override or the one in
     * use; manual: held by the T-bar. */
    void transitionTo(flux::broadcaster::engine::SceneId scene, bool animate, int forced = 0, int forcedMs = -1,
                      bool manual = false);
    bool buildTransition(flux::broadcaster::engine::SceneId scene, int forced, int forcedMs,
                         flux::broadcaster::engine::ActiveTransition &out, int &ms) const;
    /* The engine's snapshot, without saving. */
    void pushState();

    struct TransitionRecord {
        int id = 0;
        flux::broadcaster::engine::TransitionKind kind{};
        QString name;
        QVariantMap settings;
        flux::broadcaster::engine::SourceId media = 0; /* a stinger's video */
    };
    struct QuickTransition {
        int id = 0;
        int transition = 0;
        int ms = 300;
        bool black = false;
    };
    std::vector<TransitionRecord> m_transitions;
    std::vector<QuickTransition> m_quick;
    /* With rules of scenes and sources that are gone too, for an undo; they
     * are neither listed nor saved. */
    flux::broadcaster::engine::TransitionTable m_transitionTable;
    bool transitionRuleHolds(const flux::broadcaster::engine::TransitionTable::Key &key) const;
    QVariantMap transitionMap(const flux::broadcaster::engine::TransitionRule *rule) const;
    int m_nextTransitionId = 3;
    int m_nextQuickId = 1;
    int m_currentTransition = 2;
    bool m_black = false;
    float m_blackFrom = 0, m_blackTo = 0;
    double m_blackStart = 0, m_blackSeconds = 0;
    const TransitionRecord *findTransition(int id) const;
    QString uniqueTransitionName(const QString &wanted, int except) const;
    void resetTransitions();
    void openStinger(TransitionRecord &record);
    std::vector<flux::broadcaster::engine::SourceId> stingerSources() const;
    void addStingerAudio(std::vector<AudioSourceInfo> &list) const;
    void hideStingerAudio(flux::broadcaster::engine::SourceId id, bool hidden);
    void saveTransitions(QJsonObject &root) const;
    void loadTransitions(const QJsonObject &root,
                         const std::map<flux::broadcaster::engine::SourceId, flux::broadcaster::engine::SourceId> &remap);

    struct ClipboardLayer {
        flux::broadcaster::engine::Layer layer;
        SourceRecord source;
    };
    std::vector<ClipboardLayer> m_clipboard;
    /* The groups copied whole (every layer of them in m_clipboard): pasted
     * as groups again, in whatever scene. */
    std::vector<flux::broadcaster::engine::LayerGroup> m_clipboardGroups;
    std::optional<flux::broadcaster::engine::LayerTransform> m_copiedTransform;
    std::optional<std::pair<std::vector<flux::broadcaster::engine::VideoFilter>,
                            std::vector<flux::broadcaster::media::AudioFilterSpec>>>
        m_copiedFilters;
    std::set<flux::broadcaster::engine::LayerId> m_selection;
    std::vector<int> selectedIndices() const;
    void setSelection(const std::vector<int> &indices, int primary);
    std::set<flux::broadcaster::engine::SourceId> m_lookedAt; /* started by lookAtSource */
    bool isLocked(const flux::broadcaster::engine::Layer &layer) const;
    void applyVisibility(flux::broadcaster::engine::Scene &scene);
    /* Settings → General "unloadHiddenSources": a source none of whose layers
     * is visible (in any scene, on any canvas) is closed, its settings kept,
     * and opened again as soon as one is shown. Titles, scenes, sound-only
     * sources and what the keyer or a stinger uses stay open. */
    void applyUnloadHidden();
    void releaseSource(flux::broadcaster::engine::SourceId source);
    /* `except` and `scene` are the source and scene being named. */
    bool sourceNameTaken(const QString &name, flux::broadcaster::engine::SourceId except,
                         flux::broadcaster::engine::SceneId scene = 0) const;
    QString uniqueSourceName(const QString &wanted, flux::broadcaster::engine::SourceId except,
                             flux::broadcaster::engine::SceneId scene = 0) const;
    SourceRecord *sourceOfScene(flux::broadcaster::engine::SceneId scene);
    bool sceneHolds(flux::broadcaster::engine::SceneId outer, flux::broadcaster::engine::SceneId inner) const;
    flux::broadcaster::engine::LayerTransform placedTransform(const flux::broadcaster::engine::Layer &layer) const;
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
    flux::broadcaster::engine::SceneId shownScene(flux::broadcaster::engine::SourceId source) const;
    /* Titles leaving the program that ask to play out first: uncues them and
     * runs again() once they have, returning true. */
    bool deferForUncue(flux::broadcaster::engine::SceneId next, std::function<void()> again);
    /* A change to a scene with a source still loading (a virtual set) waits
     * for it, up to a few seconds: the same contract as deferForUncue. */
    bool deferForLoading(flux::broadcaster::engine::SceneId next, std::function<void()> again);
    bool deferChange(flux::broadcaster::engine::SceneId next, std::function<void()> again)
    {
        return deferForLoading(next, again) || deferForUncue(next, std::move(again));
    }
    bool sceneLoading(flux::broadcaster::engine::SceneId id) const;
    /* After a collection opens: its program and preview stay black until
     * their sources have loaded. */
    void holdLoadingScenes();
    /* Sends a store edit to the title server off this thread; then() runs
     * here after the answer. */
    void motionRequest(const QStringList &fields, std::function<void(bool, const QString &)> then = {});
    /* The title source cues of title id go to: one in the program first. */
    int graphicSource(const QString &id) const;
    QVariantMap motionTitle(const QString &id) const;

    /* Pushes a snapshot to the engine and schedules a save. */
    void commit(bool layersToo = true);
    /* Each file of the collection -> who names it. */
    std::map<QString, QStringList> fileReferences() const;
    void replaceFiles(const std::map<QString, QString> &found); /* to "": removed */
    QJsonObject contentJson(bool forHistory) const;
    /* The edit history (see undo()): called after every change. */
    struct HistoryState {
        std::vector<flux::broadcaster::engine::Scene> scenes;
        std::vector<SourceRecord> sources;
        QByteArray key; /* contentJson(true), to tell whether anything changed */
    };
    void captureUndo();
    void resetHistory();
    void restoreHistory(const HistoryState &state);
    void touched(); /* a change that is saved later */
    std::vector<HistoryState> m_history, m_redoHistory;
    HistoryState m_historyNow;
    bool m_historyReady = false;
    bool m_restoring = false;
    qint64 m_lastChange = 0;
    void pollStats();

    void load();
    void save() const;
    void createDefaultCollection();
    /* The profile's canvas and modes into the members, as a collection opens. */
    void loadProfileVideo(const QJsonObject &video);
    /* The collection's own Flux Motion store (title-store.h); adoptShared:
     * it starts as a copy of the one all collections used to share. */
    void useTitleScope(const QString &scope, bool adoptShared);
    QStringList editorArguments(const QString &titleId) const;
    QString m_titleScope;
    QJsonObject m_prompterText;
    QJsonObject m_switcher;
    int m_motionListing = 0; /* bumps when the collection changes */
    QString collectionPath() const;

    std::vector<flux::broadcaster::engine::Scene> m_scenes;
    std::vector<SourceRecord> m_sources;
    struct KeyRecord {
        flux::broadcaster::engine::DownstreamKey key;
        int id = 0;
        int group = 0;       /* 0: none */
        bool enabled = false; /* its switch */
        bool on = false;     /* on the program: its switch and its group's */
        int generation = 0;  /* a later switch drops a waiting fade-out */
    };
    struct KeyGroup {
        int id = 0;
        QString name;
        bool on = false;
        bool expanded = true; /* its keys are listed */
        std::set<flux::broadcaster::engine::SceneId> scenes;
    };
    std::vector<KeyRecord> m_keys; /* bottom first within a group */
    QVariantMap m_hotkeys;
    /* Saved hotkeys with this session's source ids; those of scenes and
     * sources that are gone are dropped. */
    void loadHotkeys(const QJsonObject &saved, const std::map<flux::broadcaster::engine::SourceId,
                                                             flux::broadcaster::engine::SourceId> &remap);
    QJsonObject saveHotkeys() const;
    std::vector<KeyGroup> m_keyGroups; /* top first */
    int m_nextKeyId = 1;
    int m_nextKeyGroupId = 1;
    int m_keyFadeMs = 300;
    /* The sources of the program scene and of the keys that are on. */
    std::set<flux::broadcaster::engine::SourceId> programSources() const;
    std::set<flux::broadcaster::engine::SourceId> keyedSources() const;
    std::vector<flux::broadcaster::engine::DownstreamKey> renderKeys() const;
    const flux::broadcaster::engine::LayerGroup *groupByTarget(const QString &target) const;
    QString filterOwner(const QString &target) const;
    KeyRecord *findKey(int id);
    KeyGroup *findKeyGroup(int id);
    void syncKeys();
    void applyGroupScenes(flux::broadcaster::engine::SceneId from, flux::broadcaster::engine::SceneId to);
    void releaseKeySource(flux::broadcaster::engine::SourceId source);
    void fadeKey(KeyRecord &record, float to, bool instant = false);
    void fadeKeyWhenPlayedOut(int key, int generation, int polls);
    /* Keys of a scene or a source that is going away. */
    void dropKeys(flux::broadcaster::engine::SceneId scene, flux::broadcaster::engine::SourceId source);
    void loadKeys(const QJsonArray &saved, const QJsonArray &groups,
                  const std::map<flux::broadcaster::engine::SourceId, flux::broadcaster::engine::SourceId> &remap);
    QJsonArray saveKeys() const;
    QJsonArray saveKeyGroups() const;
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
    int m_transitionsAt = 0; /* see transitionsLayer */
    int keyUnit(int key) const;
    bool m_transitionActive = false;
    flux::broadcaster::engine::ActiveTransition m_transition;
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
    QTimer m_loadingTimer, m_holdTimer;
    bool m_loadingRetry = false;
    std::set<flux::broadcaster::engine::SceneId> m_held;
    QVariantList m_graphics;
    QHash<int, int> m_cuedRows; // source -> the cue row last taken from the dock
    bool m_sceneThumbnails = false;
    QVariantMap m_thumbnails;
    std::uint64_t m_thumbnailSerial = 0;
    QTimer m_thumbnailTimer;
    QTimer m_statsTimer;
    QTimer m_saveTimer;
    /* Closed by applyUnloadHidden(), to open again when shown. */
    std::set<flux::broadcaster::engine::SourceId> m_unloaded;
    QTimer m_unloadTimer; /* again once a hide transition is over */
    QTimer m_transitionTimer;
};

/* image://filters/<owner>/<uid>?<serial>: the picture a plugin filter was last
 * given. */
class FilterPictureProvider : public QQuickImageProvider {
public:
    FilterPictureProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};

/* image://scenes/<scene id>?<serial>: the engine's newest thumbnail of a
 * scene (the serial only makes the URL change). */
class SceneThumbnailProvider : public QQuickImageProvider {
public:
    SceneThumbnailProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
