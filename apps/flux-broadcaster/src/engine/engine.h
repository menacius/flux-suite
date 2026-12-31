#pragma once

/* The broadcaster engine: owns the GPU, the sources and the render thread.
 *
 * The render thread produces one program frame (and one preview frame in
 * studio mode) per canvas tick into a ring of textures. The interface runs
 * on the same D3D12 device but its own queue; the two synchronise on the GPU:
 *   - the interface's queue waits for the frame fence of the slot it shows;
 *   - after submitting a frame that read slots, the interface signals the
 *     interface fence, and the engine's queue waits for it before writing
 *     those slots again;
 *   - a slot the interface has started reading but not yet submitted is
 *     never chosen for writing. */

#include "compositor-pipelines.h"
#include "compositor.h"
#include "sources/virtual-set-source.h"
#include "d3d12/d3d11-bridge.h"
#include "d3d12/d3d12-context.h"
#include "late-frame-log.h"
#include "media/video-frame-sink.h"
#include "motion/motion-link.h"
#include "render-graph.h"
#include "scene.h"
#include "sources/source.h"

#include "flux-render/renderer.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <condition_variable>
#include <thread>
#include <vector>

namespace flux::broadcaster::engine {

struct EngineStats {
    double fps = 0;            /* frames produced per second */
    double cpuFrameMs = 0;     /* render-thread time to build and submit a frame */
    /* GPU time of a frame, from timestamps: ours and, included in it, the
     * Graphics renderer's (another process, on the same GPU). */
    double gpuFrameMs = 0;
    double gpuGraphicsMs = 0;
    /* Shaders compiled for the first time, ours and the Graphics renderer's:
     * done, of how many; of 0 when none are. */
    std::uint32_t shadersDone = 0;
    std::uint32_t shadersTotal = 0;
    std::uint32_t passes = 0;  /* passes declared */
    std::uint32_t executedPasses = 0;
    std::uint64_t frames = 0;
    std::uint64_t lateFrames = 0; /* ticks the render thread missed */
    std::size_t pooledTextures = 0;
    /* Since start, for FLUX_BROADCASTER_ENGINE_STATS. */
    double gpuFrameMsTotal = 0; /* ours alone */
    double gpuFrameMsMax = 0;
};

enum class EngineOutput { Program, Preview };

/* A projector's picture: the program, the preview or one scene of a canvas,
 * composited on its own at its own size and rate. */
struct ProjectorSpec {
    enum class Kind { Program, Preview, Scene };
    Kind kind = Kind::Program;
    SceneId scene = 0;
    CanvasId canvas = kMainCanvas;
    /* The canvas is fitted into this box; 0 x 0: the canvas's own size. */
    std::uint32_t width = 0, height = 0;
    double fps = 0; /* 0: every tick */
};

class Engine {
public:
    static constexpr int kOutputSlots = 4;

    Engine();
    ~Engine();

    D3D12Context &context() { return *m_context; }

    void start();
    void stop();

    /* Seconds on the media clock (transitions and timestamps use it). */
    double clock() const;

    /* Encoders that receive every frame of their feed as NV12. Returns once
     * the render thread no longer uses sinks that were removed, so the
     * caller may destroy them. */
    void setVideoSinks(std::vector<std::shared_ptr<media::VideoFrameSink>> sinks);

    /* The natural size of a feed: the canvas's, or the source's (0 x 0 while
     * a source has no picture yet). */
    std::pair<std::uint32_t, std::uint32_t> feedSize(const media::VideoFeed &feed) const;

    /* Sources. createSource returns 0 and sets error on failure. */
    SourceId createSource(SourceKind kind, const SourceSettings &settings, std::string &error,
                          SourceId id = 0);
    void destroySource(SourceId id);
    /* An id for a source kept without an engine source (stopped): `id` if
     * free, else a new one; later sources get other ids. */
    SourceId reserveSourceId(SourceId id);
    std::string sourceStatus(SourceId id) const;
    /* "ok", "warn" or "bad", and the message when it is not ok. */
    SourceHealth sourceHealth(SourceId id) const;
    std::shared_ptr<Source> source(SourceId id) const;
    /* How many sources are still starting (Source::starting). */
    int startingSources() const;
    /* Extra delay for a live source (camera), seconds; see Source. */
    /* Changed settings of a media source that play on where the file is
     * (not its path, buffer or anything else). False: not a media source. */
    bool updateMediaSettings(SourceId id, const SourceSettings &settings);
    /* A camera's colours, flip, delay and closing, likewise. */
    bool updateCameraSettings(SourceId id, const SourceSettings &settings);
    void setSourceSyncOffset(SourceId id, double seconds);
    /* A virtual set's camera and pictures changed; the set stays loaded. */
    void configureVirtualSet(SourceId id, const SourceSettings &settings,
                             const render::CameraClock &clock = {});

    /* Flux Motion: the title server link (started on first use), its titles
     * (waits for the server), and live control of a title source. */
    std::shared_ptr<MotionLink> motion();
    /* The Graphics renderer's process (the caller closes it), null while
     * none runs; does not start one. */
    void *rendererProcess();
    /* Titles come from this Flux Motion project scope (the scene
     * collection's). Call with no title sources open; a change restarts the
     * title server when it is next used. */
    void setTitleScope(const std::string &scope);
    void setMotionRayTracing(bool on);
    /* DLSS Ray Reconstruction for Virtual Set sources and graphics. */
    void setRayReconstruction(bool on);
    /* Both draw fewer pixels and upscale them (flux-render's Settings). */
    void setUpscaling(flux::render::Upscaler upscaler, flux::render::UpscaleQuality quality);
    /* Passes a frame of a graphics set whose picture is not finished, 1 to 4. */
    void setRayPasses(int passes);
    std::vector<MotionTitle> motionTitles(std::string *error);
    /* MotionLink::storeChanges() of a running link; 0 before one starts. */
    std::uint64_t motionStoreChanges();
    /* MotionLink::takeRowUpdates() of a running link. */
    std::vector<MotionTitle> motionRowUpdates();
    /* Render thread: which sources are in the program and the preview at this
     * frame, for their sound (Source::presence) and for media that starts
     * with the program (Source::setOnAir). */
    void updateOnAir(const RenderState &state, double time);
    bool cueTitle(SourceId id, bool on, int row = -1, bool reload = false);
    /* A title source's settings (camera, Scene Masks) as JSON. */
    void setTitleOptions(SourceId id, const std::string &json);
    /* Scenes the Flux Motion titles show in their Scene Masks, each with the
     * title sources that do: the render thread composites them on the main
     * canvas into textures shared with the title server, under the name
     * sceneFeedName(id). */
    void setSceneFeeds(std::map<SceneId, std::vector<SourceId>> feeds);
    static std::string sceneFeedName(SceneId id);
    /* The tick grid as {origin in QPC nanoseconds, fps}; fps 0 before the
     * render thread starts. */
    std::pair<std::int64_t, std::uint32_t> tickGrid() const;
    std::pair<std::uint32_t, std::uint32_t> sourceSize(SourceId id) const;

    /* The scenes to render from the next frame on. */
    void setState(std::shared_ptr<const RenderState> state);
    Canvas canvas() const; /* the main canvas */

    /* Newest finished frame, for the interface. generation changes when the
     * ring is recreated (canvas size change). */
    struct OutputFrame {
        ID3D12Resource *texture = nullptr;
        int slot = -1;
        std::uint32_t width = 0, height = 0;
        std::uint64_t generation = 0;
        std::uint64_t serial = 0;
        std::uint64_t fenceValue = 0; /* frame fence value when the slot is complete */
    };
    OutputFrame latest(EngineOutput output, int projector = 0) const;
    ID3D12Resource *outputTexture(EngineOutput output, int slot, int projector = 0) const;

    /* Projectors, by an id above 0. While one is set, the render thread
     * draws its picture; latest() with its id returns it. */
    void setProjector(int id, const ProjectorSpec &spec);
    void removeProjector(int id);

    /* Interface side (render thread). beginInterfaceRead() before recording
     * a read of slot; after the interface has submitted its frame, call
     * completeInterfaceReads() with the queue it was submitted on. Each
     * window has its own render thread: the monitors (projector 0) and each
     * projector complete only their own reads. */
    void beginInterfaceRead(int slot, int projector = 0);
    void completeInterfaceReads(int projector, ID3D12CommandQueue *queue);

    EngineStats stats() const;

    /* Scene thumbnails: while on, the render thread draws one scene of the
     * viewed canvas every few frames, in turn, at most kThumbnailSize on the
     * long side, and reads it back. thumbnailSerial() changes whenever one
     * arrives; sceneThumbnail() copies the newest of a scene (RGBA, sRGB,
     * opaque). */
    static constexpr std::uint32_t kThumbnailSize = 320;
    struct SceneThumbnail {
        std::uint32_t width = 0, height = 0;
        std::vector<std::uint8_t> rgba;
        std::uint64_t serial = 0;
    };
    /* The next program or preview frame as the monitor shows it, at the viewed
     * canvas's size (RGBA, sRGB). `done` is called on the render thread. */
    void takeScreenshot(EngineOutput output, std::function<void(SceneThumbnail &&)> done);
    void setSceneThumbnails(bool on);
    std::uint64_t thumbnailSerial() const { return m_thumbSerial.load(); }
    bool sceneThumbnail(SceneId id, SceneThumbnail &out) const;
    std::map<SceneId, std::uint64_t> thumbnailSerials() const;
    /* Each scene is drawn again at most every `seconds` (0: whenever its
     * turn comes, a few times a second; negative: once, and not again).
     * refreshThumbnails() draws every scene again now. */
    void setThumbnailInterval(double seconds);
    void refreshThumbnails();

    /* Source previews (Properties, a source's settings): each source listed
     * is drawn alone, whole, at most kSourcePreviewSize on the long side
     * (less while many are asked for), kSourcePreviewsAFrame of them every
     * frame in turn, and read back like the thumbnails: one or two play at
     * the canvas's own rate. sourcePreviewSerial() changes whenever one
     * arrives, and the listener is told, on the engine's thread. */
    static constexpr std::uint32_t kSourcePreviewSize = 720;
    static constexpr std::uint32_t kManySourcePreviewsSize = 480;
    static constexpr int kSourcePreviewsAFrame = 2;
    void setSourcePreviewListener(std::function<void()> listener);
    void setSourcePreviews(std::vector<SourceId> ids);
    std::uint64_t sourcePreviewSerial() const { return m_previewSerial.load(); }
    bool sourcePreview(SourceId id, SceneThumbnail &out) const;

private:
    void run();
    void renderFrame(const RenderState &state, double time);
    void addConversionPass(RenderGraph &graph, RGHandle feed, RGHandle target, media::VideoColor color,
                           std::uint32_t width, std::uint32_t height);
    void addMonitorPass(RenderGraph &graph, RGHandle canvas, RGHandle monitor, bool keepAlpha = false,
                        bool sceneFeed = false);
    /* An opaque canvas picture at a smaller size: a new canvas texture. */
    RGHandle addScalePass(RenderGraph &graph, RGHandle picture, std::uint32_t width, std::uint32_t height);
    /* A canvas composited once a frame at its own size (toneMapHdr, keys),
     * for an output of width x height to scale from; invalid where it does
     * not pay (renderFrame), and the output composites it at its size. */
    using CanvasPicture = std::function<RGHandle(CanvasId canvas, bool toneMapHdr, bool keys, std::uint32_t width,
                                                 std::uint32_t height)>;
    void addSceneFeedPasses(RenderGraph &graph, SourceFrameContext &frame, const RenderState &state,
                            const Compositor::SourceLookup &lookup);
    void ensureOutputs(const Canvas &canvas);
    void collectThumbnails(const RenderState &state);
    struct ThumbSlot;
    ThumbSlot *addThumbnailPass(RenderGraph &graph, SourceFrameContext &frame, const RenderState &state,
                                CanvasId view, const Compositor::SourceLookup &lookup);
    std::vector<ThumbSlot *> addSourcePreviewPasses(RenderGraph &graph, SourceFrameContext &frame,
                                                    const std::map<SourceId, std::shared_ptr<Source>> &sources,
                                                    const Compositor::SourceLookup &lookup);
    bool ensureReadback(ThumbSlot &slot, std::uint32_t width, std::uint32_t height, const wchar_t *name);
    void copyToReadback(ID3D12GraphicsCommandList *list, const ThumbSlot &slot);
    bool readBack(ThumbSlot &slot, SceneThumbnail &out);
    D3D11Bridge &bridge();

    std::unique_ptr<D3D12Context> m_context;
    std::unique_ptr<CompositorPipelines> m_pipelines;
    std::unique_ptr<TexturePool> m_pool;
    /* Before the sources: title sources keep using it until they are gone. */
    std::shared_ptr<MotionLink> m_motion;
    std::wstring m_titleScope;                /* with m_motionMutex held */
    bool m_motionRayTracing = true;           /* likewise */
    bool m_rayReconstruction = false;         /* likewise */
    std::pair<int, int> m_upscaling{0, 1};    /* likewise: upscaler, quality */
    int m_rayPasses = 2;                      /* likewise */
    std::weak_ptr<MotionLink> m_feedLink;     /* render thread: who has the mask scenes */
    mutable std::mutex m_motionMutex;
    std::unique_ptr<D3D11Bridge> m_bridge;
    std::mutex m_bridgeMutex;
    Compositor m_compositor;

    std::thread m_thread;
    std::atomic<bool> m_running{false};
    long long m_tickFrequency = 1;
    /* The tick grid, for helpers that keep in phase with it (the title
     * server): tick k falls at origin + k * frequency / fps, in QPC ticks. */
    std::atomic<long long> m_gridOrigin{0};
    std::atomic<std::uint32_t> m_gridFps{0};

    std::mutex m_sinkMutex;
    std::vector<std::shared_ptr<media::VideoFrameSink>> m_sinks;

    mutable std::mutex m_sourceMutex;
    std::map<SourceId, std::shared_ptr<Source>> m_sources;
    std::vector<std::shared_ptr<Source>> m_pendingDestroy;
    std::vector<std::pair<std::shared_ptr<Source>, std::uint64_t>> m_graveyard; /* render thread */
    SourceId m_nextSourceId = 1;
    /* Sources whose frames the GPU has finished, destroyed on a thread of
     * their own: a destructor waits for the source's threads (a camera's
     * reader, an NDI receive of up to 100 ms, a decoder), longer than a
     * frame lasts. */
    void reap();
    /* Render thread: where the last frame's time went, for the log line
     * of a late frame. */
    struct LateNote {
        double onAirMs = 0, waitMs = 0, buildMs = 0, sourcesMs = 0, submitMs = 0;
        Compositor::SlowestSource slowest;
    } m_lateNote;
    LateFrameLog m_lateLog;
    std::mutex m_reaperMutex;
    std::condition_variable m_reaperWake;
    std::vector<std::shared_ptr<Source>> m_reaperQueue;
    bool m_reaperStop = false;
    std::thread m_reaper;

    mutable std::mutex m_stateMutex;
    std::shared_ptr<const RenderState> m_state;

    /* Output ring; written by the render thread, read by the interface. */
    struct Ring {
        std::array<ComPtr<ID3D12Resource>, kOutputSlots> textures;
    };
    std::array<Ring, 2> m_rings;
    std::uint32_t m_ringWidth = 0, m_ringHeight = 0;
    std::atomic<std::uint64_t> m_generation{0};
    std::atomic<int> m_latestSlot{-1};
    struct SlotState {
        std::uint64_t producedValue = 0;  /* engine frame fence */
        std::uint64_t interfaceValue = 0; /* interface fence after its last read */
        bool interfacePending = false;    /* read recorded, not yet submitted */
    };
    std::array<SlotState, kOutputSlots> m_slotStates{};
    ComPtr<ID3D12Fence> m_interfaceFence;
    std::uint64_t m_interfaceValue = 0;
    std::atomic<std::uint64_t> m_serial{0};
    mutable std::mutex m_ringMutex;
    /* Textures replaced (a new size), kept until the engine's frame and the
     * interface's reads (on its own queue) that may use them are done. */
    struct RetiredOutput {
        ComPtr<ID3D12Resource> texture;
        std::uint64_t frame = 0;     /* engine frame fence value */
        std::uint64_t interfaceReads = 0; /* interface fence value */
    };
    std::vector<RetiredOutput> m_retiredOutputs;
    /* With m_ringMutex held. The slot to draw next: after the newest, not the
     * newest itself, and one the interface has finished reading; -1 when
     * there is none. The engine never waits for the interface: a window that
     * is slow to say it has read misses pictures, the outputs none. */
    int freeSlotLocked(const std::array<SlotState, kOutputSlots> &states, int latest) const;
    /* With m_ringMutex held: a line for the log when a window's pictures were
     * held back long enough to be seen. */
    void noteHeldLocked(double &since, int slot, double time, int projector);
    double m_monitorHeldSince = 0; /* render thread */
    /* With m_ringMutex held: the interface fence value after which no read
     * begun so far is still running. */
    std::uint64_t interfaceReadsDoneLocked() const;

    /* Guarded by m_ringMutex. */
    struct Projector {
        ProjectorSpec spec;
        Ring ring;
        std::array<SlotState, kOutputSlots> states{};
        std::uint32_t width = 0, height = 0;
        std::uint64_t generation = 0;
        int latest = -1;
        double nextDue = 0; /* render thread */
        double heldSince = 0;
    };
    std::map<int, std::shared_ptr<Projector>> m_projectors;
    std::vector<std::shared_ptr<Projector>> m_removedProjectors;
    std::uint64_t m_projectorGeneration = 0;
    struct ProjectorDraw {
        std::shared_ptr<Projector> projector;
        ProjectorSpec spec;
        ID3D12Resource *texture = nullptr;
        std::uint32_t width = 0, height = 0;
        int slot = 0;
    };
    std::vector<ProjectorDraw> dueProjectors(const RenderState &state, double time);
    void addProjectorPasses(RenderGraph &graph, SourceFrameContext &frame, const RenderState &state, CanvasId view,
                            const Compositor::Targets &targets, const Compositor::SourceLookup &lookup,
                            const CanvasPicture &canvasPicture, const std::vector<ProjectorDraw> &draws);

    /* Scene feeds: the wanted ones, and the render thread's textures. */
    std::mutex m_feedMutex;
    std::map<SceneId, std::vector<SourceId>> m_feedUsers;
    struct SceneFeedRing {
        std::array<ComPtr<ID3D12Resource>, 3> textures;
        ComPtr<ID3D12Fence> ready;
        std::uint32_t width = 0, height = 0;
        std::uint64_t serial = 0; /* pictures drawn; the last is in texture serial % 3 */
    };
    std::map<SceneId, SceneFeedRing> m_feedRings;

    mutable std::mutex m_statsMutex;
    EngineStats m_stats;

    /* Thumbnails: the render thread owns the slots. */
    struct ThumbSlot {
        ComPtr<ID3D12Resource> texture;  /* kSdrFormat, rests in COPY_SOURCE */
        ComPtr<ID3D12Resource> readback; /* rowPitch x height */
        std::uint32_t width = 0, height = 0, rowPitch = 0;
        SceneId scene = 0;
        SourceId source = 0; /* source previews */
        std::uint64_t fence = 0; /* in flight until the frame fence reaches it */
        bool pending = false;
    };
    std::array<ThumbSlot, 3> m_thumbSlots;
    /* Screenshots, the program's and the preview's: asked for (m_shotMutex),
     * then in flight (the render thread's). */
    struct Shot {
        ThumbSlot slot;
        std::vector<std::function<void(SceneThumbnail &&)>> done;
    };
    std::array<Shot, 2> m_shots;
    std::mutex m_shotMutex;
    std::array<std::vector<std::function<void(SceneThumbnail &&)>>, 2> m_shotsWanted;
    void collectScreenshots();
    std::vector<const ThumbSlot *> addScreenshotPasses(RenderGraph &graph, const Compositor::Targets &targets);
    std::atomic<bool> m_thumbsOn{false};
    std::uint64_t m_thumbFrame = 0;
    std::size_t m_thumbNext = 0;
    mutable std::mutex m_thumbMutex;
    std::map<SceneId, SceneThumbnail> m_thumbs;
    std::atomic<std::uint64_t> m_thumbSerial{0};
    std::atomic<double> m_thumbInterval{0.0};
    std::atomic<bool> m_thumbRefresh{false};
    std::map<SceneId, double> m_thumbDrawn; /* render thread: when each was last drawn */

    std::array<ThumbSlot, 8> m_previewSlots;
    std::function<void()> m_previewListener; /* with m_previewMutex held */
    std::size_t m_previewNext = 0;
    mutable std::mutex m_previewMutex;
    std::vector<SourceId> m_previewIds;
    std::map<SourceId, SceneThumbnail> m_previews;
    std::atomic<std::uint64_t> m_previewSerial{0};
};

} // namespace flux::broadcaster::engine
