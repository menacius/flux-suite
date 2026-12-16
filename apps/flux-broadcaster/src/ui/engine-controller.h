#pragma once

/* The interface's view of the engine: scenes, layers, sources, transitions
 * and statistics, as QML properties and calls.
 *
 * It owns the editable scene collection, saves it as JSON, and hands the
 * engine an immutable snapshot after every change. */

#include "engine/engine.h"

#include <QObject>
#include <QHash>
#include <QQuickImageProvider>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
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
    Q_PROPERTY(int transitionMs READ transitionMs WRITE setTransitionMs NOTIFY transitionChanged)
    Q_PROPERTY(bool transitioning READ transitioning NOTIFY transitionChanged)
    Q_PROPERTY(QVariantMap stats READ stats NOTIFY statsChanged)
    /* The canvas the monitors show and the Sources list edits. */
    Q_PROPERTY(QString canvasLabel READ canvasLabel NOTIFY canvasesChanged)
    Q_PROPERTY(double canvasAspect READ canvasAspect NOTIFY canvasesChanged)
    /* [{id, name, label, width, height}], the main canvas first (id 0). */
    Q_PROPERTY(QVariantList canvases READ canvases NOTIFY canvasesChanged)
    Q_PROPERTY(int viewCanvasIndex READ viewCanvasIndex NOTIFY canvasesChanged)
    /* The edited scene on the viewed canvas: "main" (the main canvas), "own"
     * (a layout of its own) or "follows" (the main layout, scaled). */
    Q_PROPERTY(QString layout READ layout NOTIFY layersChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)
    /* Flux Motion: titles in its project store [{id, label, width, height}],
     * and how fetching them went: "" (done), "loading" or an error. */
    Q_PROPERTY(QVariantList motionTitles READ motionTitles NOTIFY motionTitlesChanged)
    Q_PROPERTY(QString motionState READ motionState NOTIFY motionTitlesChanged)
    /* Every title source: [{source, name, status, active, ending, pending,
     * remaining, inProgram}], for the cues dock. */
    Q_PROPERTY(QVariantList titleCues READ titleCues NOTIFY titleCuesChanged)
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
    void setStudioMode(bool on);
    int transitionMs() const { return m_transitionMs; }
    void setTransitionMs(int ms);
    bool transitioning() const { return m_transitionActive; }
    QVariantMap stats() const { return m_stats; }
    QString canvasLabel() const;
    double canvasAspect() const;
    QVariantList canvases() const;
    int viewCanvasIndex() const;
    QString layout() const;
    QString lastError() const { return m_lastError; }
    QVariantList motionTitles() const { return m_motionTitles; }
    QString motionState() const { return m_motionState; }
    QVariantList titleCues() const { return m_titleCues; }

    /* Scenes */
    Q_INVOKABLE void addScene();
    Q_INVOKABLE void renameScene(int index, const QString &name);
    Q_INVOKABLE void removeScene(int index);
    /* Studio mode: puts the scene in preview. Otherwise: cuts to it. */
    Q_INVOKABLE void activateScene(int index);
    Q_INVOKABLE void cut();
    Q_INVOKABLE void fade();

    /* Sources: kind is test_pattern, color, display, window, camera, image.
     * For display/window/camera, targets(kind) lists what can be chosen. */
    Q_INVOKABLE QVariantList targets(const QString &kind) const;
    Q_INVOKABLE void addSource(const QString &kind, const QString &target, const QString &label);
    Q_INVOKABLE void addImage(const QUrl &file);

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

signals:
    void scenesChanged();
    void layersChanged();
    void selectionChanged();
    void studioModeChanged();
    void transitionChanged();
    void statsChanged();
    void lastErrorChanged();
    void canvasesChanged();
    void motionTitlesChanged();
    void titleSourceAdded();
    void titleCuesChanged();
    void thumbnailsChanged();

private:
    explicit EngineController(QObject *parent = nullptr);

    struct SourceRecord {
        flux::broadcaster::engine::SourceId id = 0;
        flux::broadcaster::engine::SourceKind kind{};
        flux::broadcaster::engine::SourceSettings settings;
        QString name;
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

    flux::broadcaster::engine::SourceId createSource(flux::broadcaster::engine::SourceKind kind,
                                                     const flux::broadcaster::engine::SourceSettings &settings,
                                                     const QString &name,
                                                     flux::broadcaster::engine::SourceId id = 0);
    void addLayer(flux::broadcaster::engine::SourceId source);
    void transitionTo(flux::broadcaster::engine::SceneId scene, bool animate);
    void setError(const QString &error);
    /* Live log: cues and program scene changes, one line each with the wall
     * clock and the engine clock, in logs/live-<date>.log. */
    void logEvent(const QString &event) const;
    void updateTitleCues();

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
    int m_transitionMs = 300;
    bool m_transitionActive = false;
    flux::broadcaster::engine::ActiveTransition m_transition;
    int m_selectedLayer = -1;

    QVariantMap m_stats;
    QStringList m_lastStatuses;
    QString m_lastError;
    QVariantList m_motionTitles;
    QString m_motionState;
    std::uint64_t m_motionStoreChanges = 0;
    QVariantList m_titleCues;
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
