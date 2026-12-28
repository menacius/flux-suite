namespace {
/* GPU timing of render passes (FXM_GPU_PROFILE=1). Uses libobs GPU timestamp
 * queries, read back a few frames late so it never stalls the pipeline. */
class GpuProfiler {
public:
    static bool enabled()
    {
        static const bool value = qEnvironmentVariableIsSet("FXM_GPU_PROFILE");
        return value;
    }
    static GpuProfiler &instance()
    {
        static GpuProfiler profiler;
        return profiler;
    }
    void frame_begin()
    {
        if (depth_++ > 0)
            return;
        Slot &slot = slots_[cursor_];
        collect(slot);
        if (!slot.range)
            slot.range = gs_timer_range_create();
        if (slot.range) {
            gs_timer_range_begin(slot.range);
            slot.open = true;
        }
    }
    void frame_end()
    {
        if (--depth_ > 0)
            return;
        Slot &slot = slots_[cursor_];
        if (slot.open && slot.range)
            gs_timer_range_end(slot.range);
        slot.open = false;
        slot.pending = true;
        cursor_ = (cursor_ + 1) % kSlots;
    }
    void begin(const char *label)
    {
        Slot &slot = slots_[cursor_];
        if (!slot.open)
            return;
        gs_timer_t *timer = nullptr;
        if (!pool_.empty()) {
            timer = pool_.back();
            pool_.pop_back();
        } else {
            timer = gs_timer_create();
        }
        if (!timer)
            return;
        gs_timer_begin(timer);
        slot.entries.push_back({timer, label});
        open_.push_back(timer);
    }
    void end()
    {
        if (open_.empty())
            return;
        gs_timer_end(open_.back());
        open_.pop_back();
    }

private:
    struct Entry {
        gs_timer_t *timer;
        const char *label;
    };
    struct Slot {
        gs_timer_range_t *range = nullptr;
        std::vector<Entry> entries;
        bool open = false;
        bool pending = false;
    };
    static constexpr int kSlots = 4;
    void collect(Slot &slot)
    {
        if (!slot.pending)
            return;
        bool disjoint = false;
        uint64_t frequency = 0;
        if (!gs_timer_range_get_data(slot.range, &disjoint, &frequency))
            return;
        slot.pending = false;
        if (!disjoint && frequency) {
            std::map<std::string, double> frame_totals;
            for (const Entry &entry : slot.entries) {
                uint64_t ticks = 0;
                if (gs_timer_get_data(entry.timer, &ticks)) {
                    const double ms =
                        static_cast<double>(ticks) * 1000.0 / frequency;
                    totals_[entry.label] += ms;
                    frame_totals[entry.label] += ms;
                }
            }
            const auto total = frame_totals.find("draw-total");
            if (total != frame_totals.end() && total->second > 12.0) {
                QStringList parts;
                for (const auto &item : frame_totals) {
                    if (item.second > 0.8 && item.first.rfind("L:", 0) != 0)
                        parts << QStringLiteral("%1=%2ms").arg(
                            QString::fromUtf8(item.first.c_str()))
                            .arg(item.second, 0, 'f', 1);
                }
                FXM_LOG_WARNING("Performance",
                    QStringLiteral("GPUSPIKE ") + parts.join(QStringLiteral(" ")));
            }
            if (++frames_ >= 120) {
                QStringList parts;
                std::vector<std::pair<std::string, double>> sorted(
                    totals_.begin(), totals_.end());
                std::sort(sorted.begin(), sorted.end(),
                          [](const auto &a, const auto &b) {
                    return a.second > b.second;
                });
                if (sorted.size() > 40)
                    sorted.resize(40);
                for (const auto &item : sorted)
                    parts << QStringLiteral("%1=%2ms").arg(
                        QString::fromUtf8(item.first.c_str()))
                        .arg(item.second / frames_, 0, 'f', 2);
                FXM_LOG_WARNING("Performance",
                    QStringLiteral("GPUPROF ") + parts.join(QStringLiteral(" ")));
                totals_.clear();
                frames_ = 0;
            }
        }
        for (const Entry &entry : slot.entries)
            pool_.push_back(entry.timer);
        slot.entries.clear();
    }
    Slot slots_[kSlots];
    int cursor_ = 0;
    int depth_ = 0;
    int frames_ = 0;
    std::vector<gs_timer_t *> pool_;
    std::vector<gs_timer_t *> open_;
    std::map<std::string, double> totals_;
};

class GpuProfFrame {
public:
    GpuProfFrame() : active_(GpuProfiler::enabled())
    {
        if (active_)
            GpuProfiler::instance().frame_begin();
    }
    ~GpuProfFrame()
    {
        if (active_)
            GpuProfiler::instance().frame_end();
    }
private:
    bool active_;
};

class GpuProfScope {
public:
    explicit GpuProfScope(const char *label)
        : active_(GpuProfiler::enabled())
    {
        if (active_)
            GpuProfiler::instance().begin(label);
    }
    explicit GpuProfScope(const std::string &label)
        : active_(GpuProfiler::enabled())
    {
        if (active_) {
            static std::set<std::string> interned;
            GpuProfiler::instance().begin(interned.insert(label).first->c_str());
        }
    }
    ~GpuProfScope()
    {
        if (active_)
            GpuProfiler::instance().end();
    }
private:
    bool active_;
};
}
#define FXM_GPU_SCOPE_N(n, label) GpuProfScope fxm_gpu_scope_##n(label)

namespace {
constexpr double kPi = 3.141592653589793238462643383279502884;
constexpr double kCubicCircle = 0.5522847498307933984;
constexpr uint32_t kMaxSourceDimension = 16384;

enum class GpuReadbackContract { Immediate, FinalFrameOnly };
static thread_local GpuReadbackContract g_gpu_readback_contract = GpuReadbackContract::Immediate;

class ScopedGpuReadbackContract {
public:
    explicit ScopedGpuReadbackContract(GpuReadbackContract contract)
        : previous_(g_gpu_readback_contract)
    {
        g_gpu_readback_contract = contract;
    }
    ~ScopedGpuReadbackContract() { g_gpu_readback_contract = previous_; }

private:
    GpuReadbackContract previous_;
};

static bool final_frame_readback_only()
{
    return g_gpu_readback_contract == GpuReadbackContract::FinalFrameOnly;
}

static uint32_t clamped_source_dimension(int value)
{
    return static_cast<uint32_t>(std::clamp(value, 1, static_cast<int>(kMaxSourceDimension)));
}

static bool image_path_is_svg(const QString &path)
{
    return path.endsWith(QStringLiteral(".svg"), Qt::CaseInsensitive) ||
           path.endsWith(QStringLiteral(".svgz"), Qt::CaseInsensitive);
}

static QSize image_intrinsic_size(const QString &path)
{
    return fxm::image_intrinsic_size_for_path(path.toStdString());
}

static void unpremultiply_bgra_for_obs(uint8_t *pixels, size_t pixel_count)
{
    if (!pixels) return;

    for (size_t i = 0; i < pixel_count; ++i) {
        uint8_t *px = pixels + i * 4;
        const uint8_t alpha = px[3];
        if (alpha == 0) {
            px[0] = 0;
            px[1] = 0;
            px[2] = 0;
            continue;
        }
        if (alpha == 255) continue;

        const uint32_t half_alpha = alpha / 2u;
        px[0] = static_cast<uint8_t>(std::min(255u,
            (static_cast<uint32_t>(px[0]) * 255u + half_alpha) / alpha));
        px[1] = static_cast<uint8_t>(std::min(255u,
            (static_cast<uint32_t>(px[1]) * 255u + half_alpha) / alpha));
        px[2] = static_cast<uint8_t>(std::min(255u,
            (static_cast<uint32_t>(px[2]) * 255u + half_alpha) / alpha));
    }
}

struct CachedLayerImage {
    QImage image;
    qint64 last_modified_msecs = 0;
    qint64 file_size = -1;
    uint64_t last_used = 0;
};

static cairo_filter_t cairo_filter_for_image_scale_filter(ImageScaleFilter filter)
{
    switch (filter) {
    case ImageScaleFilter::Disable:
        return CAIRO_FILTER_NEAREST;
    case ImageScaleFilter::Bilinear:
        return CAIRO_FILTER_BILINEAR;
    case ImageScaleFilter::Bicubic:
    case ImageScaleFilter::Lanczos:
        return CAIRO_FILTER_BEST;
    case ImageScaleFilter::Area:
        return CAIRO_FILTER_GOOD;
    default:
        return CAIRO_FILTER_BILINEAR;
    }
}


struct CairoSurfaceDeleter {
    void operator()(cairo_surface_t *surface) const
    {
        if (surface) cairo_surface_destroy(surface);
    }
};

struct CairoContextDeleter {
    void operator()(cairo_t *context) const
    {
        if (context) cairo_destroy(context);
    }
};

using CairoSurfacePtr = std::unique_ptr<cairo_surface_t, CairoSurfaceDeleter>;
using CairoContextPtr = std::unique_ptr<cairo_t, CairoContextDeleter>;

static CairoSurfacePtr make_image_surface_for_qimage(QImage &image)
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
        return nullptr;
    CairoSurfacePtr surface(cairo_image_surface_create_for_data(
        image.bits(), CAIRO_FORMAT_ARGB32, image.width(), image.height(), image.bytesPerLine()));
    return cairo_surface_status(surface.get()) == CAIRO_STATUS_SUCCESS ? std::move(surface) : CairoSurfacePtr();
}

static CairoSurfacePtr make_image_surface_for_const_qimage(const QImage &image)
{
    if (image.isNull() || image.width() <= 0 || image.height() <= 0)
        return nullptr;
    CairoSurfacePtr surface(cairo_image_surface_create_for_data(
        const_cast<uchar *>(image.constBits()), CAIRO_FORMAT_ARGB32,
        image.width(), image.height(), image.bytesPerLine()));
    return cairo_surface_status(surface.get()) == CAIRO_STATUS_SUCCESS ? std::move(surface) : CairoSurfacePtr();
}

static CairoContextPtr make_cairo_context(cairo_surface_t *surface)
{
    if (!surface) return nullptr;
    CairoContextPtr cr(cairo_create(surface));
    return cairo_status(cr.get()) == CAIRO_STATUS_SUCCESS ? std::move(cr) : CairoContextPtr();
}

static QImage load_cached_layer_image(const QString &path, const QSize &fallback_size = QSize())
{
    QFileInfo info(path);
    const qint64 modified = info.exists() ? info.lastModified().toMSecsSinceEpoch() : 0;
    const qint64 size_on_disk = info.exists() ? info.size() : -1;
    const bool is_svg = image_path_is_svg(path);
    QSize decode_size;
    if (is_svg && fallback_size.isValid() && !fallback_size.isEmpty()) {
        /* Bucket one uniform SVG scale, not width and height independently.
         * Independent rounding changed the SVG aspect ratio and made Qt center
         * the viewBox inside the raster, producing an apparent bounding-box
         * offset. The GPU maps this aspect-correct raster to the exact logical
         * image-box dimensions. */
        QSvgRenderer size_renderer(path);
        QSize intrinsic = size_renderer.isValid() ? size_renderer.defaultSize() : QSize();
        if ((!intrinsic.isValid() || intrinsic.isEmpty()) && size_renderer.isValid())
            intrinsic = size_renderer.viewBox().size();
        if (!intrinsic.isValid() || intrinsic.isEmpty())
            intrinsic = QSize(256, 256);

        constexpr int kSvgRasterBucket = 64;
        const double requested_scale = std::max(
            static_cast<double>(fallback_size.width()) / std::max(1, intrinsic.width()),
            static_cast<double>(fallback_size.height()) / std::max(1, intrinsic.height()));
        const int intrinsic_long = std::max(intrinsic.width(), intrinsic.height());
        const int requested_long = std::max(1, static_cast<int>(std::ceil(
            intrinsic_long * std::max(0.001, requested_scale))));
        const int bucketed_long = std::clamp(
            ((requested_long + kSvgRasterBucket - 1) / kSvgRasterBucket) *
                kSvgRasterBucket,
            1, 4096);
        const double bucket_scale = static_cast<double>(bucketed_long) /
                                    std::max(1, intrinsic_long);
        decode_size = QSize(
            std::clamp(static_cast<int>(std::ceil(intrinsic.width() * bucket_scale)), 1, 4096),
            std::clamp(static_cast<int>(std::ceil(intrinsic.height() * bucket_scale)), 1, 4096));
    }
    /* Bitmap images are decoded once at source resolution. Repeated scaled
     * QImageReader decodes during canvas resize were one of the largest image
     * manipulation stalls; the cached source is reused by the layer rasterizer
     * and then remains GPU-resident for transforms/compositing. */
    const QString cache_key = is_svg
        ? QStringLiteral("%1|svg|%2x%3").arg(path).arg(decode_size.width()).arg(decode_size.height())
        : QStringLiteral("%1|bitmap-source").arg(path);

    static std::mutex cache_mutex;
    static std::unordered_map<std::string, CachedLayerImage> cache;
    static uint64_t cache_tick = 0;
    static qsizetype cache_bytes = 0;
    constexpr std::size_t kMaxLayerImageCacheEntries = 128;
    constexpr qsizetype kMaxLayerImageCacheBytes = 256ll * 1024ll * 1024ll;

    const std::string key = cache_key.toStdString();
    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        auto it = cache.find(key);
        if (it != cache.end() && it->second.last_modified_msecs == modified &&
            it->second.file_size == size_on_disk) {
            it->second.last_used = ++cache_tick;
            return it->second.image;
        }
    }

    QImage loaded;
    if (is_svg) {
        QSvgRenderer renderer(path);
        if (!renderer.isValid()) return QImage();

        QSize svg_size = decode_size.isValid() && !decode_size.isEmpty()
            ? decode_size
            : renderer.defaultSize();
        if (!svg_size.isValid() || svg_size.isEmpty())
            svg_size = renderer.viewBox().size();
        if (!svg_size.isValid() || svg_size.isEmpty())
            svg_size = QSize(256, 256);

        loaded = QImage(svg_size, QImage::Format_ARGB32_Premultiplied);
        loaded.fill(Qt::transparent);
        QPainter painter(&loaded);
        renderer.render(&painter, QRectF(0.0, 0.0, loaded.width(), loaded.height()));
    } else {
        QImageReader reader(path);
        reader.setAutoTransform(true);
        loaded = reader.read();
    }

    if (loaded.isNull()) return QImage();
    if (loaded.format() != QImage::Format_ARGB32_Premultiplied)
        loaded = loaded.convertToFormat(QImage::Format_ARGB32_Premultiplied);

    {
        std::lock_guard<std::mutex> lock(cache_mutex);
        if (auto existing = cache.find(key); existing != cache.end()) {
            cache_bytes -= std::min(cache_bytes,
                                    std::max<qsizetype>(0, existing->second.image.sizeInBytes()));
            cache.erase(existing);
        }
        cache.emplace(key, CachedLayerImage{loaded, modified, size_on_disk,
                                            ++cache_tick});
        cache_bytes += std::max<qsizetype>(0, loaded.sizeInBytes());
        while ((cache.size() > kMaxLayerImageCacheEntries ||
                cache_bytes > kMaxLayerImageCacheBytes) && cache.size() > 1) {
            auto oldest = cache.end();
            for (auto it = cache.begin(); it != cache.end(); ++it) {
                if (it->first == key)
                    continue;
                if (oldest == cache.end() ||
                    it->second.last_used < oldest->second.last_used)
                    oldest = it;
            }
            if (oldest == cache.end())
                break;
            cache_bytes -= std::min(cache_bytes,
                                    std::max<qsizetype>(0, oldest->second.image.sizeInBytes()));
            cache.erase(oldest);
        }
    }
    return loaded;
}
}

// Forward declaration must live in the same (global) scope as the definition below.
// Keeping it inside the anonymous namespace creates a second overload on MSVC.
static void box_blur_pixels(std::vector<uint8_t> &pixels, int w, int h, int radius);
static void clear_extension_image_textures();

/* ══════════════════════════════════════════════════════════════════
 *  Source private data
 * ══════════════════════════════════════════════════════════════════ */
static std::atomic<uint64_t> g_source_frontend_presentation_generation {1};
static std::atomic<bool> g_source_scene_collection_transition {false};
static std::atomic<bool> g_source_frontend_shutting_down {false};
void title_source_invalidate_all_presentations()
{
    g_source_frontend_presentation_generation.fetch_add(
        1, std::memory_order_acq_rel);
}

void title_source_begin_scene_collection_transition()
{
    g_source_scene_collection_transition.store(true,
                                               std::memory_order_release);
    title_source_invalidate_all_presentations();
}

void title_source_begin_shutdown()
{
    g_source_frontend_shutting_down.store(true, std::memory_order_release);
    g_source_scene_collection_transition.store(true, std::memory_order_release);
    title_source_invalidate_all_presentations();
}

void title_source_end_scene_collection_transition()
{
    /* Invalidate while output is still blocked. Once transition=false becomes
     * visible, every source is already generation-stale and video_render will
     * remain transparent until its next tick rebuilds the new collection. */
    title_source_invalidate_all_presentations();
    g_source_scene_collection_transition.store(false,
                                                std::memory_order_release);
}

struct SourceCacheWakeState {
    std::mutex mutex;
    std::string title_id;
    std::unordered_set<int> ready_frames;
};

static void bind_source_cache_wake_title(
    const std::shared_ptr<SourceCacheWakeState> &state,
    const std::string &title_id)
{
    if (!state)
        return;
    std::lock_guard<std::mutex> lock(state->mutex);
    state->title_id = title_id;
    state->ready_frames.clear();
}

static bool take_source_cache_wake_frame(
    const std::shared_ptr<SourceCacheWakeState> &state,
    const std::string &title_id, int frame)
{
    if (!state)
        return false;
    std::lock_guard<std::mutex> lock(state->mutex);
    if (state->title_id != title_id)
        return false;
    const auto it = state->ready_frames.find(frame);
    if (it == state->ready_frames.end())
        return false;
    state->ready_frames.erase(it);
    return true;
}

struct SourceVideoFrameIdentity {
    uint64_t frame_time = 0;
    uint64_t tick = 0;
    uint64_t model = 0;
    uint64_t inputs = 0;
    uint64_t presentation = 0;
    double playhead = 0.0;
    bool mask_cue_valid = false;

    bool operator==(const SourceVideoFrameIdentity &other) const
    {
        return frame_time != 0 && frame_time == other.frame_time &&
            tick == other.tick && model == other.model &&
            inputs == other.inputs && presentation == other.presentation &&
            playhead == other.playhead && mask_cue_valid == other.mask_cue_valid;
    }
};

/* A camera the host plays: PROP_CAMERA_PLAYS. */
struct SourceCameraPlay {
    std::string id;
    flux::render::CameraClock clock; /* on the video clock, in seconds */
    double begin = 0.0;              /* title time where its move starts */
    flux::render::CameraAdjust adjust;
};

static std::vector<SourceCameraPlay> read_source_camera_plays(obs_data_t *settings)
{
    std::vector<SourceCameraPlay> plays;
    obs_data_array_t *array = obs_data_get_array(settings, PROP_CAMERA_PLAYS);
    if (!array)
        return plays;
    for (size_t i = 0; i < obs_data_array_count(array); ++i) {
        obs_data_t *item = obs_data_array_item(array, i);
        const auto number = [item](const char *key, double fallback = 0.0) {
            return obs_data_has_user_value(item, key) ? obs_data_get_double(item, key) : fallback;
        };
        SourceCameraPlay play;
        play.id = obs_data_get_string(item, "id");
        play.clock.set = obs_data_get_bool(item, "timed");
        play.clock.mode = static_cast<flux::render::CameraClock::Mode>(
            std::clamp(static_cast<int>(number("mode")), 0, 2));
        play.clock.start = number("start");
        play.clock.from = number("from");
        play.clock.rate = number("rate");
        play.clock.length = number("length");
        play.begin = number("begin");
        play.adjust = {float(number("right")), float(number("up")), float(number("forward")),
                       float(number("pan")), float(number("tilt")), float(number("zoom", 1.0)),
                       float(number("blur", 1.0)), float(number("focus"))};
        if (!play.id.empty())
            plays.push_back(std::move(play));
        obs_data_release(item);
    }
    obs_data_array_release(array);
    return plays;
}

static std::vector<fxm::transform3d::CameraPlayback> source_camera_playback(
    const std::vector<SourceCameraPlay> &plays, double now)
{
    constexpr float kMetre = 200.0f; /* title units per metre, as the set templates */
    std::vector<fxm::transform3d::CameraPlayback> cameras;
    cameras.reserve(plays.size());
    for (const SourceCameraPlay &play : plays)
        cameras.push_back({play.id, play.clock.set, play.begin + play.clock.position(now),
                           play.adjust.right * kMetre, play.adjust.up * kMetre, play.adjust.forward * kMetre,
                           play.adjust.pan, play.adjust.tilt, play.adjust.zoom, play.adjust.blur,
                           play.adjust.focus * kMetre});
    return cameras;
}

struct TitleSourceData {
    obs_source_t *source  = nullptr;
    std::unique_ptr<fxm::audio::SourceAudioRuntime> audio_runtime;

    /* Settings */
    std::string project_path;
    std::string title_id;
    std::mutex project_mutex;
    std::vector<std::shared_ptr<Title>> project_titles;
    qint64 project_modified_msecs = -1;
    std::chrono::steady_clock::time_point last_project_reload_check;
    uint64_t project_revision = 0;
    std::atomic<bool> output_visible {true};
    std::atomic<bool> shown_on_display {false};
    std::atomic<bool> host_draws {true}; /* title_source_set_drawn() */
    std::atomic<int> external_cue_command {0}; // -1 uncue, -2 cue last, row+1 cue row
    std::atomic<bool> external_command_in_flight {false};
    std::atomic<bool> external_cue_active {false};
    std::atomic<bool> external_cue_ending {false};
    std::atomic<double> external_cue_remaining {0.0};
    std::shared_ptr<Title> local_cue_control;
    uint64_t local_cue_authored_revision = 0;
    uint64_t local_cue_model_revision = 0;
    bool        manual_uncue = false;
    double      manual_uncue_floor = -1.0; /* Terminal uncue may never rewind below its starting playhead. */
    /* Where the moving part of a persistence handover ends; -1 = none. */
    double      cue_outro_end = -1.0;
    double      cue_intro_end = -1.0;
    bool        auto_advance = false;  /* future: playlist mode */
    bool        cue_first_row_when_active = false;
    bool        editor_audio_preview = false; /* private monitor-only source; never mutates program cue state */
    bool        editor_transport_controlled = false; /* real editor preview follows the editor playhead/direction exactly */
    bool        editor_playback_reverse = false;
    std::atomic<double> editor_transport_time {0.0};
    std::atomic<double> editor_audio_speed {1.0};
    std::atomic<bool> editor_transport_reverse {false};
    std::mutex editor_title_mutex;
    std::shared_ptr<Title> editor_title_snapshot;
    bool        source_audio_active_known = false;
    bool        source_audio_active = false;
    bool        audio_transport_running = false;
    uint64_t    seen_audio_membership_revision =
        std::numeric_limits<uint64_t>::max();

    enum class CuePhase { FreeRun, IntroLoop, OutroThenIntro, OutroOnly };

    /* Playback state */
    std::atomic<TitlePlaybackState> playback_state {TitlePlaybackState::Idle};
    std::atomic<bool> preview_ready {false};
    double      playhead     = 0.0;    /* seconds */
    bool        playing      = true;
    bool        playback_reverse = false;
    uint64_t    seen_cue_revision = 0;
    CuePhase    cue_phase    = CuePhase::FreeRun;
    int         active_cue_row = -1;
    int         cue_timer_row = -1;
    double      cue_timer_elapsed_seconds = 0.0;
    std::chrono::steady_clock::time_point cue_timer_started_at;
    std::chrono::steady_clock::time_point last_tick;
    std::chrono::steady_clock::time_point last_clock_refresh;
    bool        first_tick   = true;
    bool        waiting_for_cue = true;
    /* OBS constructs collection sources before the collection-specific title
     * store has necessarily finished loading. Defer title-dependent startup
     * state instead of treating that transient miss as a real empty binding. */
    bool        initial_title_state_pending = false;
    bool        activation_cue_pending = false;
    fxm::asset_runtime::PresentationState asset_presentation;
    bool        force_cue_state_sync = false; /* title switch/startup may race an already-issued cue */
    bool        first_frame_pending = true;   /* source is not clean until video_render draws once */
    uint32_t    consecutive_draw_failures = 0;
    uint64_t    diagnostic_tick_serial = 0;
    uint64_t    diagnostic_render_serial = 0;
    uint64_t    diagnostic_successful_render_serial = 0;
    uint64_t    diagnostic_skipped_render_count = 0;
    double      diagnostic_previous_tick_playhead = 0.0;
    bool        diagnostic_previous_tick_playing = false;
    bool        diagnostic_last_render_succeeded = false;
    bool        diagnostic_last_render_was_skipped = false;
    std::chrono::steady_clock::time_point diagnostic_last_render_time;
    std::chrono::steady_clock::time_point diagnostic_last_flicker_warning;
    std::chrono::steady_clock::time_point last_cue_cache_check;
    std::string cue_cache_check_title_id;
    uint64_t    cue_cache_check_revision = std::numeric_limits<uint64_t>::max();
    int         cue_cache_check_row = -1;
    bool        cue_cache_check_ready = false;

    /* Unified GPU-only render graph shared by live/editor/cache. */
    TitleGpuRenderSession *gpu_render_session = nullptr;

    /* Shared by every view of this source, never by title ID: duplicates can
     * have independent cues and mask bindings. Graphics-thread-owned stamps
     * expire on the next OBS video tick even when the title is held. */
    std::atomic<uint64_t> render_input_revision {1};
    SourceVideoFrameIdentity presented_frame_identity;
    SourceVideoFrameIdentity scene_mask_capture_identity;
    std::unordered_map<std::string, SourceVideoFrameIdentity>
        legacy_scene_capture_identities;
    bool presented_frame_ready = false;
    bool seen_backdrop_isolated = false;
    bool presented_frame_is_legacy = false;
    bool scene_mask_capture_ready = false;
    SourceVideoFrameIdentity scene_surface_identity;
    bool scene_surfaces_ready = false;
    gs_texrender_t *source_frame_texrender = nullptr;
    std::atomic<uint64_t> diagnostic_composition_count {0};
    std::atomic<uint64_t> diagnostic_frame_reuse_count {0};
    std::atomic<uint64_t> diagnostic_scene_capture_count {0};

    /* Scene-mask GPU resources. */
    std::mutex    texture_mutex;
    std::unordered_map<std::string, gs_texrender_t *>
        scene_mask_scene_texrenders;
    /* The scenes on surfaces, whole, by name. */
    std::unordered_map<std::string, gs_texrender_t *> scene_surface_texrenders;
    gs_texrender_t *scene_mask_matted_texrender = nullptr;
    gs_effect_t  *scene_mask_effect = nullptr;
    /* Logical source canvas used by the scene-mask GPU pass. */
    uint32_t      tex_w      = 0;
    uint32_t      tex_h      = 0;
    uint64_t      cache_hash_revision = std::numeric_limits<uint64_t>::max();
    QString       cached_content_hash;
    QString       visual_identity_hash;
    uint64_t      visual_model_revision = 1;
    std::atomic<uint64_t> requested_presentation_generation {1};
    std::atomic<uint64_t> applied_presentation_generation {0};
    std::atomic<uint64_t> applied_frontend_presentation_generation {0};
    bool          title_missing = false;
    std::shared_ptr<SourceCacheWakeState> cache_wake_state;
    QMetaObject::Connection cache_frame_ready_connection;

    /* Dirty flag – avoid re-uploading unchanged frames */
    bool dirty = true;
    uint64_t seen_store_revision = 0;
    uint64_t seen_external_data_revision = 0;

    struct CachedEffectLayer {
        std::string key;
        QImage image;
        QPointF origin;
        uint64_t last_used = 0;
    };
    std::unordered_map<std::string, CachedEffectLayer> effect_layer_cache;
    uint64_t effect_layer_cache_tick = 0;

    struct SceneMaskConfig {
        std::string layer_id;
        /* Not empty: `layer_id` names a surface of this layer
         * (fxm::object3d::scene_surfaces), not a scene mask. */
        std::string surface_layer_id;
        std::string scene_name;
        double zoom = 1.0;
        double x = 0.0;
        double y = 0.0;
        bool move_with_mask = true;
        ImageBoxMode box_mode = ImageBoxMode::FitImageToBox;
        bool keep_within_bounds = false;
        double anchor_x = 0.5;
        double anchor_y = 0.5;
    };
    std::vector<SceneMaskConfig> scene_masks;
    /* Camera chosen in the source properties, dock or hotkeys (raw setting)
     * and the validated id currently pushed to the GPU session. */
    std::string camera_override_setting;
    std::string applied_camera_override;
    /* PROP_TITLE_FORMAT, fixed when the source is made. The views are the
     * document's portrait design with the cue rows put in it; the mutex
     * guards the snapshot, which drawing and size queries share. */
    bool portrait = false;
    std::shared_ptr<Title> portrait_view;
    const Title *portrait_view_of = nullptr;
    uint64_t portrait_view_revision = 0;
    uint64_t portrait_view_cue_revision = 0;
    std::mutex portrait_mutex;
    std::shared_ptr<Title> portrait_snapshot;
    std::shared_ptr<Title> portrait_snapshot_of;
    uint64_t portrait_snapshot_revision = 0;
    /* Cameras played by the host, and where each is in this frame. */
    std::vector<SourceCameraPlay> camera_plays;
    std::vector<fxm::transform3d::CameraPlayback> camera_playback;

    struct ActiveSceneMaskScene {
        std::string name;
        obs_source_t *source = nullptr;
        bool active_ref = false;
    };
    bool scene_mask_foreground_active = false;
    std::vector<ActiveSceneMaskScene> active_scene_mask_scenes;
    bool scene_mask_poster = false;
    std::shared_ptr<Title> retained_cued_title;
    uint64_t retained_cued_title_generation = 0;
    TitleProgramSnapshot program_state;
    uint64_t seen_on_air_sequence = 0;
    std::shared_ptr<Title> program_render_title;
    std::atomic<bool> pending_program_changes {false};
    uint64_t program_title_generation = 0;
    uint64_t program_identity_cue_revision = std::numeric_limits<uint64_t>::max();
    int program_identity_cue_row = -2;
    uint64_t program_identity_revision = std::numeric_limits<uint64_t>::max();
    std::string program_authored_identity;
    const Title *program_authored_instance = nullptr;
    bool program_render_dirty = false;
    uint64_t analyzed_visual_revision = 0;
    bool has_clock_layer = false;
    bool has_ticker_layer = false;
    bool has_independent_asset_layer = false;
    bool has_timeline_animation = false;
    /* False when playing cannot change a single pixel of the artwork. */
    bool has_time_variant_picture = true;
};

static std::shared_ptr<Title> editor_title_snapshot_for_source(
    TitleSourceData *data);

static bool reload_source_project(TitleSourceData *data, bool force,
                                  std::string *error = nullptr)
{
    if (!data)
        return false;
    if (error) error->clear();
    if (data->project_path.empty()) {
        std::lock_guard<std::mutex> lock(data->project_mutex);
        data->project_titles.clear();
        data->project_modified_msecs = -1;
        return true;
    }
    const QFileInfo info(QString::fromStdString(data->project_path));
    const qint64 modified = info.exists()
        ? info.lastModified().toMSecsSinceEpoch() : -1;
    if (!force && modified == data->project_modified_msecs)
        return true;
    TitleProject project;
    std::string load_error;
    if (!TitleDataStore::instance().read_project(
            data->project_path, &project, &load_error)) {
        if (error) *error = load_error;
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(data->project_mutex);
        if (!force) {
            for (auto &incoming : project.titles) {
                const auto existing = std::find_if(
                    data->project_titles.begin(), data->project_titles.end(),
                    [&](const auto &title) {
                        return title && incoming && title->id == incoming->id;
                    });
                if (existing != data->project_titles.end())
                    copy_title_cue_runtime_state(*incoming, **existing);
            }
            if (!data->waiting_for_cue) {
                const auto selected = std::find_if(
                    data->project_titles.begin(), data->project_titles.end(),
                    [&](const auto &title) {
                        return title && title->id == data->title_id;
                    });
                const bool still_authored = std::any_of(
                    project.titles.begin(), project.titles.end(),
                    [&](const auto &title) {
                        return title && title->id == data->title_id;
                    });
                if (!still_authored && selected != data->project_titles.end())
                    project.titles.push_back(*selected);
            }
        }
        data->project_titles = std::move(project.titles);
        data->project_modified_msecs = modified;
        ++data->project_revision;
        const bool selected_exists = std::any_of(
            data->project_titles.begin(), data->project_titles.end(),
            [&](const std::shared_ptr<Title> &title) {
                return title && title->id == data->title_id;
            });
        if (!selected_exists && !data->project_titles.empty()) {
            const auto fallback = std::find_if(
                data->project_titles.begin(), data->project_titles.end(),
                [](const std::shared_ptr<Title> &title) {
                    return title && !title->is_asset;
                });
            const auto selected = fallback != data->project_titles.end()
                ? *fallback : data->project_titles.front();
            data->title_id = selected ? selected->id : std::string();
        }
    }
    bind_source_cache_wake_title(data->cache_wake_state, data->title_id);
    data->seen_store_revision = std::numeric_limits<uint64_t>::max();
    data->dirty = true;
    data->first_frame_pending = true;
    return true;
}

static std::shared_ptr<Title> source_project_title(
    TitleSourceData *data, bool mutable_title = false)
{
    if (!data || data->project_path.empty())
        return nullptr;
    std::lock_guard<std::mutex> lock(data->project_mutex);
    for (const auto &title : data->project_titles) {
        if (title && title->id == data->title_id) {
            return mutable_title
                ? title
                : std::make_shared<Title>(clone_title_snapshot(*title));
        }
    }
    return nullptr;
}

static std::shared_ptr<Title> project_portrait_title(const Title &full);
static std::shared_ptr<Title> source_portrait_snapshot(TitleSourceData *data,
                                                       const std::shared_ptr<Title> &document);
static std::shared_ptr<Title> source_portrait_view(TitleSourceData *data,
                                                   const std::shared_ptr<Title> &document);
static std::shared_ptr<Title> source_document_snapshot(TitleSourceData *data);
static std::shared_ptr<Title> source_document_mutable(TitleSourceData *data);

/* The title the source draws and plays: the document, or for a portrait
 * source of a title with a portrait design, that design. */
static std::shared_ptr<Title> source_title_snapshot(TitleSourceData *data)
{
    auto title = source_document_snapshot(data);
    return data && data->portrait ? source_portrait_snapshot(data, title) : title;
}

static std::shared_ptr<Title> source_title_mutable(TitleSourceData *data)
{
    auto title = source_document_mutable(data);
    return data && data->portrait ? source_portrait_view(data, title) : title;
}

static std::shared_ptr<Title> source_document_snapshot(TitleSourceData *data)
{
    if (!data) return nullptr;
    if (data->scene_mask_foreground_active &&
        data->program_title_generation ==
            g_source_frontend_presentation_generation.load(std::memory_order_acquire)) {
        auto program = std::atomic_load(&data->program_render_title);
        if (program && program->id == data->title_id)
            return program;
    }
    if (data->editor_transport_controlled)
        return editor_title_snapshot_for_source(data);
    if (!data->project_path.empty())
        return source_project_title(data, false);
    auto title = TitleDataStore::instance().get_title_snapshot(data->title_id);
    if (!title && !data->waiting_for_cue && data->retained_cued_title &&
        data->retained_cued_title->id == data->title_id &&
        data->retained_cued_title_generation ==
            g_source_frontend_presentation_generation.load(std::memory_order_acquire))
        return clone_title_snapshot(data->retained_cued_title);
    return title;
}

static std::shared_ptr<Title> source_document_mutable(TitleSourceData *data)
{
    if (!data) return nullptr;
    if (data->editor_transport_controlled)
        return clone_title_snapshot(editor_title_snapshot_for_source(data));
    if (!data->project_path.empty())
        return source_project_title(data, true);
    auto title = TitleDataStore::instance().get_title(data->title_id);
    const uint64_t generation =
        g_source_frontend_presentation_generation.load(std::memory_order_acquire);
    if (title) {
        data->retained_cued_title = title;
        data->retained_cued_title_generation = generation;
    } else if (!data->waiting_for_cue && data->retained_cued_title &&
               data->retained_cued_title->id == data->title_id &&
               data->retained_cued_title_generation == generation) {
        // Removing a library entry must not cut a title already on air.
        title = data->retained_cued_title;
    }
    return title;
}

static uint64_t source_model_revision(const TitleSourceData *data)
{
    const uint64_t store = TitleDataStore::instance().revision();
    return data && !data->project_path.empty()
        ? store ^ (data->project_revision * 0x9E3779B185EBCA87ULL)
        : store;
}

static void apply_live_text_row(const std::shared_ptr<Title> &title, int row,
                                const std::vector<std::string> *only_variables = nullptr);

static void resolve_runtime_title_layout(Title &title);

static std::shared_ptr<Title> project_portrait_title(const Title &full)
{
    if (!fxm::title_format::has_portrait(full))
        return nullptr;
    auto view = std::make_shared<Title>(clone_title_snapshot(full));
    fxm::title_format::project_portrait(*view);
    /* The rows' cells are in the landscape design's column order; the
     * portrait design may leave columns out, so they are matched by id. */
    std::vector<std::string> order = full.live_text_column_order;
    if (order.empty()) {
        Title landscape = full;
        fxm::title_format::make_canonical(landscape);
        const auto columns = exposed_text_layers(landscape);
        for (std::size_t col = 0; col < columns.size(); ++col)
            order.push_back(fxm::live_text::cue_column_id(columns, col));
    }
    view->live_text_column_order = order;
    const auto exposed = exposed_text_layers(view);
    if (!view->cue_persistent_text_columns.empty()) {
        std::vector<bool> held(exposed.size(), false);
        for (std::size_t col = 0; col < exposed.size(); ++col) {
            const auto found = std::find(order.begin(), order.end(),
                                         fxm::live_text::cue_column_id(exposed, col));
            const auto at = static_cast<std::size_t>(found - order.begin());
            if (found != order.end() && at < view->cue_persistent_text_columns.size())
                held[col] = view->cue_persistent_text_columns[at];
        }
        view->cue_persistent_text_columns = std::move(held);
    }
    fxm::live_text::normalize_live_text_rows(view, exposed);
    if (view->current_cue_row >= 0 &&
        view->current_cue_row < static_cast<int>(view->live_text_rows.size()))
        apply_live_text_row(view, view->current_cue_row);
    else
        resolve_runtime_title_layout(*view);
    return view;
}

static std::shared_ptr<Title> source_portrait_snapshot(TitleSourceData *data,
                                                       const std::shared_ptr<Title> &document)
{
    if (!document || !fxm::title_format::has_portrait(*document))
        return document;
    const uint64_t revision = source_model_revision(data);
    std::lock_guard<std::mutex> lock(data->portrait_mutex);
    if (data->portrait_snapshot_of != document || data->portrait_snapshot_revision != revision) {
        data->portrait_snapshot = project_portrait_title(*document);
        data->portrait_snapshot_of = document;
        data->portrait_snapshot_revision = revision;
    }
    return data->portrait_snapshot;
}

/* The portrait counterpart of the document the video tick plays. It is made
 * again when the document or its cue changes, and stays the same object while
 * the document does, as an editor save is what makes a new one. What the tick
 * writes into it stays there: the landscape source of the title, which runs
 * the same cue in step, is the one that writes the document. */
static std::shared_ptr<Title> source_portrait_view(TitleSourceData *data,
                                                   const std::shared_ptr<Title> &document)
{
    if (!document || !fxm::title_format::has_portrait(*document))
        return document;
    const uint64_t revision = source_model_revision(data);
    const bool same_document = data->portrait_view && data->portrait_view_of == document.get() &&
        data->portrait_view->id == document->id;
    if (same_document && data->portrait_view_revision == revision &&
        data->portrait_view_cue_revision == document->cue_revision)
        return data->portrait_view;
    auto view = project_portrait_title(*document);
    if (same_document)
        *data->portrait_view = std::move(*view);
    else
        data->portrait_view = std::move(view);
    data->portrait_view_of = document.get();
    data->portrait_view_revision = revision;
    data->portrait_view_cue_revision = document->cue_revision;
    return data->portrait_view;
}

/* Applies on-air variable requests to the document on program. Only the cells
 * showing a requested variable are replaced; other pending edits stay held. */
static bool apply_on_air_variable_requests(TitleSourceData *data)
{
    const auto &requests = fxm::variables::OnAirRequests::instance();
    if (requests.sequence() == data->seen_on_air_sequence)
        return false;
    const auto program = data->program_state.title;
    if (!program) {
        data->seen_on_air_sequence = requests.sequence();
        return false;
    }
    const auto names = requests.take(program->id, &data->seen_on_air_sequence);
    if (names.empty() || data->waiting_for_cue || program->current_cue_row < 0)
        return false;
    apply_live_text_row(program, program->current_cue_row, &names);
    data->program_identity_revision = std::numeric_limits<uint64_t>::max();
    data->program_render_dirty = true;
    data->dirty = true;
    return true;
}

static std::string program_cue_identity(const std::shared_ptr<Title> &title,
                                        int row, const std::string &row_id)
{
    ProfileScope("FXM cue identity");
    if (!title) return {};
    if (!row_id.empty()) {
        const auto it = std::find(title->live_text_row_ids.begin(), title->live_text_row_ids.end(), row_id);
        if (it == title->live_text_row_ids.end()) return "missing-cue-row:" + row_id;
        row = static_cast<int>(it - title->live_text_row_ids.begin());
    }
    auto cue = clone_title_snapshot(title);
    if (row >= 0 && row < static_cast<int>(cue->live_text_rows.size()))
        apply_live_text_row(cue, row);
    // Transport/persistence phases are not authored cue edits.
    cue->current_cue_row = 0;
    cue->cue_background_persistence = false;
    cue->cue_text_persistence = false;
    cue->cue_persistence_transition = false;
    cue->cue_persistent_text_columns.clear();
    return CacheManager::instance().contentHashForTitle(*cue).toStdString();
}

static std::shared_ptr<Title> source_program_playback_title(
    TitleSourceData *data, const std::shared_ptr<Title> &authored)
{
    ProfileScope("FXM program snapshot");
    if (!authored || data->editor_transport_controlled ||
        !data->scene_mask_foreground_active)
        return authored;
    const uint64_t generation =
        g_source_frontend_presentation_generation.load(std::memory_order_acquire);
    if (generation != data->program_title_generation) {
        data->program_state = {};
        data->program_title_generation = generation;
        data->program_identity_revision = std::numeric_limits<uint64_t>::max();
    }
    const bool variables_applied = apply_on_air_variable_requests(data);
    const uint64_t revision = source_model_revision(data);
    const int cue_row = authored->current_cue_row;
    std::string cue_id;
    if (cue_row >= 0 && cue_row < static_cast<int>(authored->live_text_row_ids.size()))
        cue_id = authored->live_text_row_ids[cue_row];
    const bool runtime_changed = data->program_state.title &&
        !title_cue_runtime_equal(*data->program_state.title, *authored);
    const bool identity_changed = runtime_changed || !data->program_state.title ||
        revision != data->program_identity_revision ||
        authored->cue_revision != data->program_identity_cue_revision ||
        cue_row != data->program_identity_cue_row;
    if (identity_changed) {
        data->program_authored_identity = program_cue_identity(authored, cue_row, cue_id);
        data->program_identity_revision = revision;
        data->program_identity_cue_revision = authored->cue_revision;
        data->program_identity_cue_row = cue_row;
    }
    // Provider refreshes change applied text on the same authoring instance;
    // an editor save publishes a new instance. Keep external data live without
    // treating its changing values as a new authored document.
    if (data->program_authored_instance == authored.get() && authored->external_data_enabled &&
        data->program_state.title && !data->program_state.pending_changes &&
        data->program_state.command_revision == authored->cue_revision)
        data->program_state.authored_identity = data->program_authored_identity;
    data->program_authored_instance = authored.get();
    const bool captured = data->program_state.update(
        authored, data->program_authored_identity, !data->waiting_for_cue);
    if (captured && data->program_state.title->current_cue_row >= 0 &&
        (data->program_state.title->pending_cue_row >= 0 ||
         data->program_state.captured_after_outro)) {
        /* Handoffs advance the source-local snapshot, while authored layers
         * can still contain the first cued row. Materialize the current row:
         * before an outro, or when the cue after an outro starts with the
         * version captured just now. */
        apply_live_text_row(data->program_state.title,
                            data->program_state.title->current_cue_row);
    }
    // A fresh capture already has the authored cue identity: normalizing the
    // row for its outro does not change it. Only compare a retained snapshot.
    if (!captured && (identity_changed || runtime_changed)) {
        data->program_state.authored_identity =
            program_cue_identity(data->program_state.title, cue_row, cue_id);
        data->program_state.pending_changes = data->program_authored_identity !=
            data->program_state.authored_identity;
    }
    data->program_render_dirty |= captured || runtime_changed || variables_applied;
    data->pending_program_changes.store(data->program_state.pending_changes,
                                        std::memory_order_release);
    return data->program_state.title;
}

/* Tells the other users of the store that the source moved its title's cue on.
 * A portrait source writes to its own view only and tells nobody: the
 * landscape source of the title runs the same cue on the document. */
static void source_touch_runtime(const TitleSourceData *data)
{
    if (!data || !data->portrait)
        TitleDataStore::instance().touch_runtime_change();
}

struct SourceProgramRuntimeCommit {
    TitleSourceData *data;
    std::shared_ptr<Title> authored;
    std::shared_ptr<Title> playback;
    uint64_t command_revision;

    ~SourceProgramRuntimeCommit()
    {
        if (!authored || !playback || authored == playback)
            return;
        // A command arriving during this tick belongs to the next tick.
        const bool runtime_changed = authored->cue_revision == command_revision &&
            !title_cue_runtime_equal(*authored, *playback);
        if (runtime_changed) {
            copy_title_cue_runtime_state(*authored, *playback);
            source_touch_runtime(data);
        }
        if (runtime_changed || data->program_render_dirty) {
            std::atomic_store(&data->program_render_title, clone_title_snapshot(playback));
            data->program_render_dirty = false;
        }
    }
};

static std::mutex g_title_source_instances_mutex;
static std::unordered_map<obs_source_t *, TitleSourceData *>
    g_title_source_instances;

static void register_title_source_instance(TitleSourceData *data)
{
    if (!data || !data->source)
        return;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    g_title_source_instances[data->source] = data;
}

bool title_source_has_pending_program_changes(const std::string &title_id, int row)
{
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    for (const auto &[source, data] : g_title_source_instances) {
        const auto program = data ? std::atomic_load(&data->program_render_title) : nullptr;
        if (program && program->id == title_id &&
            (row < 0 || program->current_cue_row == row) &&
            obs_source_active(source) &&
            data->external_cue_active.load(std::memory_order_acquire) &&
            data->output_visible.load(std::memory_order_acquire) &&
            data->pending_program_changes.load(std::memory_order_acquire))
            return true;
    }
    return false;
}

static void unregister_title_source_instance(TitleSourceData *data)
{
    if (!data || !data->source)
        return;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(data->source);
    if (it != g_title_source_instances.end() && it->second == data)
        g_title_source_instances.erase(it);
}

void title_source_set_editor_transport(obs_source_t *source, double time,
                                       bool reverse, double audio_speed)
{
    if (!source)
        return;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(source);
    if (it == g_title_source_instances.end() || !it->second ||
        !it->second->editor_transport_controlled)
        return;
    it->second->editor_transport_time.store(std::max(0.0, time),
                                            std::memory_order_release);
    it->second->editor_audio_speed.store(
        std::clamp(audio_speed, 0.02, 4.0), std::memory_order_release);
    it->second->editor_transport_reverse.store(reverse,
                                               std::memory_order_release);
}

void title_source_set_editor_title_snapshot(obs_source_t *source,
                                            const std::shared_ptr<Title> &title)
{
    if (!source)
        return;
    TitleSourceData *data = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
        const auto it = g_title_source_instances.find(source);
        if (it == g_title_source_instances.end() || !it->second ||
            !it->second->editor_transport_controlled)
            return;
        data = it->second;
    }
    auto snapshot = clone_title_snapshot(title);
    std::lock_guard<std::mutex> title_lock(data->editor_title_mutex);
    data->editor_title_snapshot = std::move(snapshot);
    data->source_audio_active_known = false;
    data->seen_audio_membership_revision = std::numeric_limits<uint64_t>::max();
    data->dirty = true;
}

bool enterPreview(obs_source_t *source, const std::shared_ptr<Title> &title,
                  double preview_time)
{
    if (!source || !title)
        return false;

    TitleSourceData *data = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
        const auto it = g_title_source_instances.find(source);
        if (it == g_title_source_instances.end() || !it->second ||
            !it->second->editor_transport_controlled)
            return false;
        data = it->second;
    }

    const double frozen_time = std::clamp(preview_time, 0.0,
                                          std::max(0.0, title->duration));
    auto snapshot = clone_title_snapshot(title);
    {
        std::lock_guard<std::mutex> title_lock(data->editor_title_mutex);
        data->editor_title_snapshot = std::move(snapshot);
    }
    data->editor_transport_time.store(frozen_time, std::memory_order_release);
    data->editor_transport_reverse.store(false, std::memory_order_release);
    data->editor_audio_speed.store(1.0, std::memory_order_release);
    data->playhead = frozen_time;
    data->playing = false;
    data->waiting_for_cue = false;
    data->preview_ready.store(true, std::memory_order_release);
    data->playback_state.store(TitlePlaybackState::PreviewReady,
                               std::memory_order_release);
    data->source_audio_active_known = false;
    data->seen_audio_membership_revision =
        std::numeric_limits<uint64_t>::max();
    data->dirty = true;
    data->first_frame_pending = true;
    return true;
}

void leavePreview(obs_source_t *source)
{
    if (!source)
        return;

    TitleSourceData *data = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
        const auto it = g_title_source_instances.find(source);
        if (it == g_title_source_instances.end() || !it->second ||
            !it->second->editor_transport_controlled)
            return;
        data = it->second;
    }

    {
        std::lock_guard<std::mutex> title_lock(data->editor_title_mutex);
        data->editor_title_snapshot.reset();
    }
    data->preview_ready.store(false, std::memory_order_release);
    data->playing = false;
    data->waiting_for_cue = true;
    data->playback_state.store(TitlePlaybackState::Idle,
                               std::memory_order_release);
    data->dirty = true;
    if (data->audio_runtime)
        data->audio_runtime->stop(false);
}

bool isPreviewReady(obs_source_t *source)
{
    if (!source)
        return false;
    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(source);
    return it != g_title_source_instances.end() && it->second &&
        it->second->preview_ready.load(std::memory_order_acquire) &&
        it->second->playback_state.load(std::memory_order_acquire) ==
            TitlePlaybackState::PreviewReady;
}

bool title_source_get_audio_levels(obs_source_t *source, float *left,
                                   float *right, uint64_t *last_update_ns)
{
    if (left)
        *left = 0.0f;
    if (right)
        *right = 0.0f;
    if (last_update_ns)
        *last_update_ns = 0;
    if (!source)
        return false;

    std::lock_guard<std::mutex> lock(g_title_source_instances_mutex);
    const auto it = g_title_source_instances.find(source);
    if (it == g_title_source_instances.end() || !it->second ||
        !it->second->audio_runtime)
        return false;
    it->second->audio_runtime->current_levels(left, right, last_update_ns);
    return true;
}

static std::shared_ptr<Title> editor_title_snapshot_for_source(TitleSourceData *data)
{
    if (!data || !data->editor_transport_controlled)
        return nullptr;
    std::lock_guard<std::mutex> title_lock(data->editor_title_mutex);
    return data->editor_title_snapshot;
}

static std::shared_ptr<Title> source_dimension_title_for_source(
    TitleSourceData *data)
{
    if (!data)
        return nullptr;
    return source_title_snapshot(data);
}

static bool title_has_audio_track(const std::shared_ptr<Title> &title)
{
    if (!title)
        return false;
    return std::any_of(title->layers.cbegin(), title->layers.cend(),
                       [](const std::shared_ptr<Layer> &layer) {
                           return layer && layer->type == LayerType::Audio;
                       });
}

static void sync_source_audio_active(TitleSourceData *data,
                                     const std::shared_ptr<Title> &title,
                                     const char *reason)
{
    if (!data || !data->source)
        return;

    const bool active = title_has_audio_track(title);
    if (data->source_audio_active_known &&
        data->source_audio_active == active)
        return;

    data->source_audio_active_known = true;
    data->source_audio_active = active;
    obs_source_set_audio_active(data->source, active);
    if (!active && data->audio_runtime)
        data->audio_runtime->stop(false);

    FXM_LOG_INFO(
        "Audio",
        QStringLiteral("[mixer-visibility] title=%1 active=%2 reason=%3")
            .arg(QString::fromStdString(data->title_id))
            .arg(active ? 1 : 0)
            .arg(QString::fromUtf8(reason ? reason : "unspecified")));
}

static void sync_editor_transport_override(TitleSourceData *data)
{
    if (!data || !data->editor_transport_controlled)
        return;
    data->playhead = data->editor_transport_time.load(
        std::memory_order_acquire);
    data->editor_playback_reverse = data->editor_transport_reverse.load(
        std::memory_order_acquire);
}

static void clear_live_cue_runtime_for_source(
    TitleSourceData *data, const std::string &title_id)
{
    if (!data || title_id.empty())
        return;

    clear_live_cue_runtime_state(
        title_id, reinterpret_cast<uintptr_t>(data));
}

static void publish_live_cue_runtime(
    TitleSourceData *data, const std::shared_ptr<Title> &title)
{
    if (!data || !title)
        return;

    const bool source_running = data->scene_mask_foreground_active &&
        data->shown_on_display.load(std::memory_order_acquire);
    const int row = title->current_cue_row;
    if (!source_running || row < 0) {
        data->cue_timer_row = -1;
        data->cue_timer_elapsed_seconds = 0.0;
        clear_live_cue_runtime_for_source(data, title->id);
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (data->cue_timer_row != row) {
        data->cue_timer_row = row;
        data->cue_timer_started_at = now;
        data->cue_timer_elapsed_seconds = 0.0;
    } else {
        data->cue_timer_elapsed_seconds = std::max(
            0.0, std::chrono::duration<double>(
                     now - data->cue_timer_started_at).count());
    }

    publish_live_cue_runtime_state(
        title->id, reinterpret_cast<uintptr_t>(data), row,
        std::clamp(data->playhead, 0.0, std::max(0.0, title->duration)),
        data->cue_timer_elapsed_seconds,
        QDateTime::currentMSecsSinceEpoch());
}

static void release_active_scene_mask_scenes(TitleSourceData *data);

static bool source_presentation_generation_is_current(
    const TitleSourceData *data)
{
    if (!data)
        return false;
    return data->applied_presentation_generation.load(
               std::memory_order_acquire) ==
               data->requested_presentation_generation.load(
                   std::memory_order_acquire) &&
           data->applied_frontend_presentation_generation.load(
               std::memory_order_acquire) ==
               g_source_frontend_presentation_generation.load(
                   std::memory_order_acquire);
}

static uint64_t request_source_presentation_reset(TitleSourceData *data,
                                                  const char *reason)
{
    if (!data)
        return 0;
    const uint64_t generation =
        data->requested_presentation_generation.fetch_add(
            1, std::memory_order_acq_rel) + 1;
    if (TitlePreferences::cache_playback_logging_enabled()) {
        FXM_LOG_INFO(
            "CachePlayback",
            QStringLiteral("consumer=source action=request-presentation-reset title=%1 generation=%2 reason=%3")
                .arg(QString::fromStdString(data->title_id))
                .arg(generation)
                .arg(QString::fromUtf8(reason ? reason : "unspecified")));
    }
    return generation;
}

/* The Broadcaster's title server: title_source_set_live_host(). */
static std::atomic<bool> g_live_host{false};

/* `same_title`: only whether it shows changed. A live host then keeps the
 * layers' rasters, which their content names, so that a cue's first frame does
 * not make them all again. */
static void apply_source_presentation_reset(TitleSourceData *data,
                                            const char *reason,
                                            bool same_title = false)
{
    if (!data || !data->gpu_render_session)
        return;
    const uint64_t requested_generation =
        data->requested_presentation_generation.load(
            std::memory_order_acquire);
    const uint64_t frontend_generation =
        g_source_frontend_presentation_generation.load(
            std::memory_order_acquire);

    title_gpu_render_session_invalidate_presentation(
        data->gpu_render_session,
        !same_title || !g_live_host.load(std::memory_order_relaxed));
    /* Scene source references are collection-scoped even when their names are
     * identical. Release them at the same generation boundary; otherwise the
     * name-only configuration comparison can retain and render an outgoing
     * collection's scene through a mask after the switch. */
    if (data->applied_frontend_presentation_generation.load(
            std::memory_order_acquire) != frontend_generation)
        release_active_scene_mask_scenes(data);
    data->applied_presentation_generation.store(
        requested_generation, std::memory_order_release);
    data->applied_frontend_presentation_generation.store(
        frontend_generation, std::memory_order_release);
    data->dirty = true;
    data->first_frame_pending = true;
    data->consecutive_draw_failures = 0;
    data->cache_hash_revision = std::numeric_limits<uint64_t>::max();
    data->cached_content_hash.clear();

    if (TitlePreferences::cache_playback_logging_enabled()) {
        FXM_LOG_INFO(
            "CachePlayback",
            QStringLiteral("consumer=source action=apply-presentation-reset title=%1 generation=%2 frontendGeneration=%3 reason=%4")
                .arg(QString::fromStdString(data->title_id))
                .arg(requested_generation)
                .arg(frontend_generation)
                .arg(QString::fromUtf8(reason ? reason : "unspecified")));
    }
}

static void set_source_output_visible(TitleSourceData *data, bool visible,
                                      const char *reason)
{
    if (!data || data->output_visible.load(std::memory_order_acquire) == visible)
        return;
    data->output_visible.store(visible, std::memory_order_release);
    request_source_presentation_reset(data, reason);
    /* This helper is called from video_tick. Apply immediately so a transition
     * from hidden to visible cannot draw the previously hidden poster frame on
     * the display callback that follows the same tick. */
    apply_source_presentation_reset(data, reason, true);
}


static bool effect_has_animation(const LayerEffect &effect)
{
    /* Keep source scheduling/cache invalidation aligned with the canonical
     * effect-runtime contract. This automatically includes new procedural
     * effects and newly added animated parameters instead of maintaining a
     * second hard-coded list that can silently omit them. */
    return effect_is_time_variant(effect);
}

static bool layer_has_effect_animation(const Layer &layer)
{
    return std::any_of(layer.effects.begin(), layer.effects.end(), effect_has_animation);
}

static bool animated_property_changes_during_interval(
    const AnimatedProperty &property, double start_time, double end_time,
    double epsilon = 1e-6)
{
    if (!property.is_animated())
        return false;
    const double lo = std::min(start_time, end_time);
    const double hi = std::max(start_time, end_time);
    if (hi - lo <= 1e-9)
        return false;

    const std::array<double, 5> probes = {
        lo, lo + (hi - lo) * 0.25, (lo + hi) * 0.5,
        lo + (hi - lo) * 0.75, hi};
    const double first = property.evaluate(probes.front());
    for (std::size_t i = 1; i < probes.size(); ++i) {
        if (std::abs(property.evaluate(probes[i]) - first) > epsilon)
            return true;
    }
    return false;
}

static bool animated_vec2_property_changes_during_interval(
    const AnimatedVec2Property &property, double start_time, double end_time,
    double epsilon = 1e-6)
{
    if (!property.is_animated())
        return false;
    const double lo = std::min(start_time, end_time);
    const double hi = std::max(start_time, end_time);
    if (hi - lo <= 1e-9)
        return false;

    const std::array<double, 5> probes = {
        lo, lo + (hi - lo) * 0.25, (lo + hi) * 0.5,
        lo + (hi - lo) * 0.75, hi};
    const Vec2Value first = property.evaluate(probes.front());
    for (std::size_t i = 1; i < probes.size(); ++i) {
        const Vec2Value value = property.evaluate(probes[i]);
        if (std::abs(value.x - first.x) > epsilon ||
            std::abs(value.y - first.y) > epsilon ||
            std::abs(value.z - first.z) > epsilon)
            return true;
    }
    return false;
}

static bool effect_animation_changes_during_interval(
    const LayerEffect &effect, double start_time, double end_time)
{
    /* Procedural/extension effects can advance from their own clock without a
     * native keyframe. Treat the generic animated flag as a temporal dependency
     * for every effect type, not only the original noise/damage subset. This is
     * deliberately conservative so future procedural effects are automatically
     * sampled below Motion Blur instead of being frozen at the displayed frame. */
    if (effect.effect_animated)
        return true;

    const AnimatedProperty *properties[] = {
        &effect.enabled_prop, &effect.brightness_prop, &effect.contrast_prop,
        &effect.saturation_prop, &effect.opacity_prop, &effect.size_prop,
        &effect.distance_prop, &effect.angle_prop, &effect.spread_prop,
        &effect.falloff_prop, &effect.amount_prop, &effect.scale_prop,
        &effect.softness_prop, &effect.roundness_prop, &effect.speed_prop,
        &effect.center_x_prop, &effect.center_y_prop, &effect.complexity_prop,
        &effect.evolution_prop, &effect.stroke_width_prop,
        &effect.stroke_opacity_prop, &effect.trim_start_prop,
        &effect.trim_end_prop, &effect.trim_offset_prop,
        &effect.stroke_offset_prop, &effect.padding_left_prop,
        &effect.padding_right_prop, &effect.padding_top_prop,
        &effect.padding_bottom_prop, &effect.corner_radius_tl_prop,
        &effect.corner_radius_tr_prop, &effect.corner_radius_br_prop,
        &effect.corner_radius_bl_prop, &effect.gradient_start_pos_prop,
        &effect.gradient_end_pos_prop, &effect.gradient_start_opacity_prop,
        &effect.gradient_end_opacity_prop, &effect.gradient_angle_prop,
        &effect.gradient_center_x_prop, &effect.gradient_center_y_prop,
        &effect.gradient_scale_prop, &effect.gradient_focal_x_prop,
        &effect.gradient_focal_y_prop, &effect.gradient_opacity_prop,
        &effect.gradient_start_color_a, &effect.gradient_start_color_r,
        &effect.gradient_start_color_g, &effect.gradient_start_color_b,
        &effect.gradient_end_color_a, &effect.gradient_end_color_r,
        &effect.gradient_end_color_g, &effect.gradient_end_color_b,
        &effect.color_a, &effect.color_r, &effect.color_g, &effect.color_b,
        &effect.stroke_color_a, &effect.stroke_color_r,
        &effect.stroke_color_g, &effect.stroke_color_b,
        &effect.secondary_color_a, &effect.secondary_color_r,
        &effect.secondary_color_g, &effect.secondary_color_b};
    for (const AnimatedProperty *property : properties) {
        if (property && animated_property_changes_during_interval(
                *property, start_time, end_time))
            return true;
    }

    /* Extension graphs may own time/keyframe state outside the native scalar
     * fields. Keep them conservative until an extension declares a stronger
     * static-time contract. */
    return !effect.extension_keyframes_json.empty() &&
           effect.extension_keyframes_json != "{}";
}

static bool layer_non_transform_animation_changes_during_interval(
    const Layer &layer, double start_local_time, double end_local_time)
{
    /* Procedural selectors and ordinary authored text animators can change
     * continuously without a compact scalar signature. Transition-managed
     * animators are removed by the Motion Blur probe outside their active
     * window, so retaining this conservative check does not revive the dormant
     * transition regression fixed in Development Version 288. */
    if (text_animator_stack_is_time_dependent(layer.text_animators))
        return true;
    for (const LayerEffect &effect : layer.effects) {
        if (effect_animation_changes_during_interval(
                effect, start_local_time, end_local_time))
            return true;
    }

    if (animated_vec2_property_changes_during_interval(
            layer.size, start_local_time, end_local_time) ||
        animated_vec2_property_changes_during_interval(
            layer.image_size, start_local_time, end_local_time) ||
        animated_vec2_property_changes_during_interval(
            layer.origin_prop, start_local_time, end_local_time))
        return true;

    const AnimatedProperty *properties[] = {
        &layer.paragraph_indent_left_prop,
        &layer.paragraph_indent_right_prop,
        &layer.paragraph_indent_first_line_prop,
        &layer.font_size_prop, &layer.char_scale_x_prop,
        &layer.char_scale_y_prop, &layer.char_tracking_prop,
        &layer.baseline_shift_prop, &layer.paragraph_space_before_prop,
        &layer.paragraph_space_after_prop,
        &layer.text_color_a, &layer.text_color_r,
        &layer.text_color_g, &layer.text_color_b,
        &layer.fill_color_a, &layer.fill_color_r,
        &layer.fill_color_g, &layer.fill_color_b,
        &layer.stroke_color_a, &layer.stroke_color_r,
        &layer.stroke_color_g, &layer.stroke_color_b,
        &layer.stroke_offset_prop,
        &layer.stroke_width_prop,
        &layer.background_enabled_prop,
        &layer.background_opacity_prop,
        &layer.background_padding_x_prop,
        &layer.background_padding_y_prop,
        &layer.background_padding_left_prop,
        &layer.background_padding_right_prop,
        &layer.background_padding_top_prop,
        &layer.background_padding_bottom_prop,
        &layer.background_corner_radius_prop,
        &layer.background_corner_radius_tl_prop,
        &layer.background_corner_radius_tr_prop,
        &layer.background_corner_radius_br_prop,
        &layer.background_corner_radius_bl_prop,
        &layer.background_stroke_width_prop,
        &layer.background_stroke_opacity_prop,
        &layer.background_color_a, &layer.background_color_r,
        &layer.background_color_g, &layer.background_color_b,
        &layer.background_stroke_color_a,
        &layer.background_stroke_color_r,
        &layer.background_stroke_color_g,
        &layer.background_stroke_color_b,
        &layer.shadow_enabled_prop, &layer.shadow_opacity_prop,
        &layer.shadow_distance_prop, &layer.shadow_angle_prop,
        &layer.shadow_blur_prop, &layer.shadow_spread_prop,
        &layer.shadow_color_a, &layer.shadow_color_r,
        &layer.shadow_color_g, &layer.shadow_color_b};
    const AnimatedProperty *chart_properties[] = {
        &layer.chart_animation_progress, &layer.chart_reveal_progress,
        &layer.chart_value_transition, &layer.chart_label_opacity,
        &layer.chart_element_opacity, &layer.chart_font_size,
        &layer.chart_line_thickness, &layer.chart_bar_width,
        &layer.chart_bar_spacing, &layer.chart_corner_radius,
        &layer.chart_padding, &layer.chart_margin_left,
        &layer.chart_margin_top, &layer.chart_margin_right,
        &layer.chart_margin_bottom};
    for (const AnimatedProperty *property : properties) {
        if (property && animated_property_changes_during_interval(
                *property, start_local_time, end_local_time))
            return true;
    }
    if (layer.type == LayerType::Chart) {
        if (layer_has_chart_transition(layer.transitions))
            return true;
        if (layer.chart_animation_style != ChartAnimationStyle::None &&
            start_local_time <
                layer.chart_animation_delay + layer.chart_animation_duration + 0.05 &&
            end_local_time >= layer.chart_animation_delay)
            return true;
        for (const AnimatedProperty *property : chart_properties) {
            if (animated_property_changes_during_interval(
                    *property, start_local_time, end_local_time))
                return true;
        }
    }
    return false;
}

static bool layer_has_animation(const Layer &layer)
{
    const bool has_transition_animation = std::any_of(
        layer.transitions.begin(), layer.transitions.end(),
        [](const LayerTransition &transition) {
            return transition.enabled && transition.duration > 0.000001;
        });
    return has_transition_animation ||
           layer_has_effect_animation(layer) ||
           layer.position.is_animated() ||
           layer.position_z.is_animated() ||
           layer.scale.is_animated() ||
           layer.scale_z.is_animated() ||
           layer.rotation.is_animated() ||
           layer.rotation_x.is_animated() ||
           layer.rotation_y.is_animated() ||
           layer.anchor_z.is_animated() ||
           layer.orientation_x.is_animated() ||
           layer.orientation_y.is_animated() ||
           layer.orientation_z.is_animated() ||
           layer.camera_assignment.is_animated() ||
           layer.opacity.is_animated() ||
           layer.material_specular.is_animated() ||
           layer.material_metallic.is_animated() ||
           layer.material_roughness.is_animated() ||
           layer.material_alpha.is_animated() ||
           layer.material_ior.is_animated() ||
           layer.material_emissive_color_a.is_animated() ||
           layer.material_emissive_color_r.is_animated() ||
           layer.material_emissive_color_g.is_animated() ||
           layer.material_emissive_color_b.is_animated() ||
           layer.material_emissive_intensity.is_animated() ||
           layer.size.is_animated() ||
           layer.origin_prop.is_animated() ||
           layer.paragraph_indent_left_prop.is_animated() ||
           layer.paragraph_indent_right_prop.is_animated() ||
           layer.paragraph_indent_first_line_prop.is_animated() ||
           layer.font_size_prop.is_animated() ||
           layer.char_scale_x_prop.is_animated() ||
           layer.char_scale_y_prop.is_animated() ||
           layer.char_tracking_prop.is_animated() ||
           layer.baseline_shift_prop.is_animated() ||
           layer.paragraph_space_before_prop.is_animated() ||
           layer.paragraph_space_after_prop.is_animated() ||
           layer.text_color_a.is_animated() ||
           layer.text_color_r.is_animated() ||
           layer.text_color_g.is_animated() ||
           layer.text_color_b.is_animated() ||
           layer.fill_color_a.is_animated() ||
           layer.fill_color_r.is_animated() ||
           layer.fill_color_g.is_animated() ||
           layer.fill_color_b.is_animated() ||
           layer.stroke_color_a.is_animated() ||
           layer.stroke_color_r.is_animated() ||
           layer.stroke_color_g.is_animated() ||
           layer.stroke_color_b.is_animated() ||
           layer.stroke_offset_prop.is_animated() ||
           layer.stroke_width_prop.is_animated();
}

static bool include_property_bounds(const Layer &layer, const AnimatedProperty &prop,
                                    double &first_time, double &last_time)
{
    if (prop.keyframes.empty()) return false;
    first_time = std::min(first_time, layer.in_time + prop.keyframes.front().time);
    last_time = std::max(last_time, layer.in_time + prop.keyframes.back().time);
    return true;
}

static bool include_property_bounds(const Layer &layer, const AnimatedVec2Property &prop,
                                    double &first_time, double &last_time)
{
    if (prop.keyframes.empty()) return false;
    first_time = std::min(first_time, layer.in_time + prop.keyframes.front().time);
    last_time = std::max(last_time, layer.in_time + prop.keyframes.back().time);
    return true;
}

static bool include_effect_property_bounds(const Layer &layer, const LayerEffect &effect,
                                           double &first_time, double &last_time)
{
    bool has_bounds = false;
    has_bounds |= include_property_bounds(layer, effect.enabled_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.opacity_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.size_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.distance_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.angle_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.spread_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.falloff_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.stroke_width_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.stroke_opacity_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.trim_start_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.trim_end_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.trim_offset_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.padding_left_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.padding_right_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.padding_top_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.padding_bottom_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.corner_radius_tl_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.corner_radius_tr_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.corner_radius_br_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.corner_radius_bl_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.color_a, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.color_r, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.color_g, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.color_b, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.stroke_color_a, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.stroke_color_r, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.stroke_color_g, first_time, last_time);
    has_bounds |= include_property_bounds(layer, effect.stroke_color_b, first_time, last_time);
    return has_bounds;
}

static bool layer_animation_keyframe_bounds(const Layer &layer, double &first_time, double &last_time)
{
    bool has_bounds = false;
    has_bounds |= include_property_bounds(layer, layer.position, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.scale, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.rotation, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.opacity, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_specular, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_metallic, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_roughness, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_alpha, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_ior, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_emissive_color_a, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_emissive_color_r, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_emissive_color_g, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_emissive_color_b, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.material_emissive_intensity, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.stroke_offset_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.stroke_width_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.size, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.origin_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.paragraph_indent_left_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.paragraph_indent_right_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.paragraph_indent_first_line_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.font_size_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.char_scale_x_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.char_scale_y_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.char_tracking_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.baseline_shift_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.paragraph_space_before_prop, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.paragraph_space_after_prop, first_time, last_time);
    for (const LayerEffect &effect : layer.effects)
        has_bounds |= include_effect_property_bounds(layer, effect, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.text_color_a, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.text_color_r, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.text_color_g, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.text_color_b, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.fill_color_a, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.fill_color_r, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.fill_color_g, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.fill_color_b, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.stroke_color_a, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.stroke_color_r, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.stroke_color_g, first_time, last_time);
    has_bounds |= include_property_bounds(layer, layer.stroke_color_b, first_time, last_time);
    return has_bounds;
}

static bool title_has_clock_layer(const std::shared_ptr<Title> &title)
{
    if (!title) return false;
    return std::any_of(title->layers.begin(), title->layers.end(),
                       [](const std::shared_ptr<Layer> &layer) {
                           return layer && layer->type == LayerType::Clock;
                       });
}

static bool title_has_ticker_layer(const std::shared_ptr<Title> &title)
{
    if (!title) return false;
    return std::any_of(title->layers.begin(), title->layers.end(),
                       [](const std::shared_ptr<Layer> &layer) {
                           return layer && layer->type == LayerType::Ticker;
                       });
}

static bool title_has_independent_asset_layer(const std::shared_ptr<Title> &title)
{
    return title && fxm::asset_runtime::title_has_independent_playback(*title);
}

static bool title_has_animation(const std::shared_ptr<Title> &title)
{
    if (!title) return false;
    if (fxm::transform3d::title_camera_has_animation(*title) ||
        std::any_of(title->lights.begin(), title->lights.end(),
                    [](const TitleLight &light) {
                        return title_light_has_authored_keyframes(light);
                    }))
        return true;
    const double duration = std::max(0.0, title->duration);
    return std::any_of(title->layers.begin(), title->layers.end(),
                       [duration](const std::shared_ptr<Layer> &layer) {
                           if (!layer)
                               return false;
                           /* Visibility windows are timeline animation too. A
                            * clock-only title can otherwise be classified as
                            * static and freeze at frame zero, preventing both
                            * transition presets and in/out timing from running
                            * during cue and uncue. */
                           const bool timed_visibility =
                               layer->in_time > 0.000001 ||
                               layer->out_time < duration - 0.000001;
                           return timed_visibility || layer_has_animation(*layer);
                       });
}


static std::vector<std::shared_ptr<Layer>> scene_mask_layers(const std::shared_ptr<Title> &title)
{
    std::vector<std::shared_ptr<Layer>> masks;
    if (!title) return masks;
    for (const auto &layer : title->layers) {
        if (layer && layer->use_as_scene_mask && layer_type_can_be_scene_mask(layer->type))
            masks.push_back(layer);
    }
    return masks;
}

static std::vector<const Layer *> scene_mask_layers(const Title &title)
{
    std::vector<const Layer *> masks;
    for (const auto &layer : title.layers) {
        if (layer && layer->use_as_scene_mask && layer_type_can_be_scene_mask(layer->type))
            masks.push_back(layer.get());
    }
    return masks;
}

/* What a scene can be chosen for: the scene masks and the surfaces that show a
 * scene. */
struct SceneTarget {
    std::string id;
    const Layer *layer = nullptr;
    bool surface = false;
    std::string name; /* for the user */
};

static std::vector<SceneTarget> scene_targets(const Title &title)
{
    std::vector<SceneTarget> targets;
    for (const Layer *layer : scene_mask_layers(title))
        targets.push_back({layer->id, layer, false, layer->name});
    for (const auto &layer : title.layers)
        if (layer && layer_has_scene_surface(*layer))
            for (const fxm::object3d::SceneSurface &surface : fxm::object3d::scene_surfaces(*layer))
                targets.push_back({surface.id, layer.get(), true, surface.name});
    return targets;
}

static std::string scene_mask_key(const std::string &layer_id, const char *suffix)
{
    QByteArray encoded = QByteArray(layer_id.c_str(), (int)layer_id.size()).toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    return std::string(PROP_SCENE_MASK_PREFIX) + encoded.constData() + "_" + suffix;
}

static double eval_box_width(const Layer &layer, double t);
static double eval_box_height(const Layer &layer, double t);

/* Keep the authored mask box fully covered by the transformed OBS scene. This
 * is deliberately a transform constraint (not a render-time crop): scene
 * edges may remain outside the mask but can never move inside it and expose an
 * empty strip. Properties, the source control dialog and the dock therefore
 * converge on the same persisted position/zoom values. */
static bool constrain_scene_mask_config_to_box(
    TitleSourceData::SceneMaskConfig &cfg,
    double box_width, double box_height,
    double scene_width, double scene_height)
{
    if (!cfg.keep_within_bounds || box_width <= 0.0 || box_height <= 0.0 ||
        scene_width <= 0.0 || scene_height <= 0.0)
        return false;

    const fxm::ImageDisplaySize fitted = fxm::calculate_image_display_size(
        cfg.box_mode, true, box_width, box_height, scene_width, scene_height);
    if (fitted.width <= 0.0 || fitted.height <= 0.0)
        return false;

    const double previous_zoom = cfg.zoom;
    const double previous_x = cfg.x;
    const double previous_y = cfg.y;
    const double minimum_zoom = std::clamp(
        std::max(box_width / fitted.width, box_height / fitted.height),
        0.01, 8.0);
    cfg.zoom = std::clamp(cfg.zoom, minimum_zoom, 8.0);

    const double display_width = fitted.width * cfg.zoom;
    const double display_height = fitted.height * cfg.zoom;
    const double anchored_x = (box_width - display_width) * cfg.anchor_x;
    const double anchored_y = (box_height - display_height) * cfg.anchor_y;
    const double minimum_x = box_width - display_width - anchored_x;
    const double maximum_x = -anchored_x;
    const double minimum_y = box_height - display_height - anchored_y;
    const double maximum_y = -anchored_y;
    cfg.x = std::clamp(cfg.x, std::min(minimum_x, maximum_x),
                       std::max(minimum_x, maximum_x));
    cfg.y = std::clamp(cfg.y, std::min(minimum_y, maximum_y),
                       std::max(minimum_y, maximum_y));
    return std::abs(cfg.zoom - previous_zoom) > 0.000001 ||
           std::abs(cfg.x - previous_x) > 0.000001 ||
           std::abs(cfg.y - previous_y) > 0.000001;
}

static void set_scene_mask_property_defaults(
    obs_data_t *settings, const std::string &title_id,
    const std::shared_ptr<Title> &resolved_title = nullptr)
{
    if (!settings)
        return;

    auto title = resolved_title
        ? resolved_title
        : TitleDataStore::instance().get_title_snapshot(title_id);
    if (title) {
        for (const SceneTarget &target : scene_targets(*title)) {
            obs_data_set_default_double(settings, scene_mask_key(target.id, "zoom_percent").c_str(), 100.0);
            obs_data_set_default_double(settings, scene_mask_key(target.id, "x").c_str(), 0.0);
            obs_data_set_default_double(settings, scene_mask_key(target.id, "y").c_str(), 0.0);
            obs_data_set_default_bool(settings, scene_mask_key(target.id, "smooth_motion").c_str(), false);
            obs_data_set_default_int(settings, scene_mask_key(target.id, "smoothness").c_str(), 35);
            obs_data_set_default_bool(settings, scene_mask_key(target.id, "move_with_mask").c_str(), true);
            obs_data_set_default_int(settings, scene_mask_key(target.id, "box_mode").c_str(),
                                     (long long)ImageBoxMode::FitImageToBox);
            obs_data_set_default_int(settings, scene_mask_key(target.id, "box_anchor").c_str(), 4);
        }
    }
}

static void refresh_scene_mask_configs(TitleSourceData *data, obs_data_t *settings,
                                      const std::shared_ptr<Title> &resolved_title = nullptr)
{
    if (!data || !settings)
        return;

    data->scene_masks.clear();
    data->render_input_revision.fetch_add(1, std::memory_order_relaxed);
    auto title = resolved_title ? resolved_title : source_title_snapshot(data);
    set_scene_mask_property_defaults(settings, data->title_id, title);
    const bool clip_all_masks =
        obs_data_get_bool(settings, PROP_SCENE_MASK_CLIP_TO_BOUNDS);
    if (title) {
        for (const SceneTarget &target : scene_targets(*title)) {
            const Layer *layer = target.layer;
            TitleSourceData::SceneMaskConfig cfg;
            cfg.layer_id = target.id;
            if (target.surface)
                cfg.surface_layer_id = layer->id;
            const std::string scene_key = scene_mask_key(target.id, "scene");
            const std::string zoom_key = scene_mask_key(target.id, "zoom_percent");
            const std::string x_key = scene_mask_key(target.id, "x");
            const std::string y_key = scene_mask_key(target.id, "y");
            const std::string move_with_mask_key = scene_mask_key(target.id, "move_with_mask");
            const std::string box_mode_key = scene_mask_key(target.id, "box_mode");
            const std::string anchor_key = scene_mask_key(target.id, "box_anchor");
            cfg.scene_name = obs_data_get_string(settings, scene_key.c_str());
            const double zoom_percent = obs_data_get_double(settings, zoom_key.c_str());
            cfg.zoom = std::clamp(zoom_percent > 0.0 ? zoom_percent : 100.0, 1.0, 800.0) / 100.0;
            cfg.x = obs_data_get_double(settings, x_key.c_str());
            cfg.y = obs_data_get_double(settings, y_key.c_str());
            cfg.move_with_mask = obs_data_get_bool(settings, move_with_mask_key.c_str());
            const int stored_box_mode =
                (int)obs_data_get_int(settings, box_mode_key.c_str());
            switch ((ImageBoxMode)stored_box_mode) {
            case ImageBoxMode::FitImageToBox:
            case ImageBoxMode::FillHorizontal:
            case ImageBoxMode::FillVertical:
            case ImageBoxMode::StretchToFill:
            case ImageBoxMode::FitToLongSide:
            case ImageBoxMode::FitToShortSide:
                cfg.box_mode = (ImageBoxMode)stored_box_mode;
                break;
            default:
                cfg.box_mode = ImageBoxMode::FitImageToBox;
                break;
            }
            cfg.keep_within_bounds = clip_all_masks;
            const int anchor =
                std::clamp((int)obs_data_get_int(settings, anchor_key.c_str()),
                           0, 8);
            cfg.anchor_x = (double)(anchor % 3) * 0.5;
            cfg.anchor_y = (double)(anchor / 3) * 0.5;
            /* The size of a surface is known when it is drawn. */
            if (cfg.keep_within_bounds && !target.surface && !cfg.scene_name.empty()) {
                obs_source_t *scene = obs_get_source_by_name(
                    cfg.scene_name.c_str());
                if (scene) {
                    const double box_width = eval_box_width(*layer, 0.0);
                    const double box_height = eval_box_height(*layer, 0.0);
                    const double scene_width =
                        static_cast<double>(obs_source_get_width(scene));
                    const double scene_height =
                        static_cast<double>(obs_source_get_height(scene));
                    obs_source_release(scene);
                    if (constrain_scene_mask_config_to_box(
                            cfg, box_width, box_height,
                            scene_width, scene_height)) {
                        obs_data_set_double(settings, zoom_key.c_str(),
                                            cfg.zoom * 100.0);
                        obs_data_set_double(settings, x_key.c_str(), cfg.x);
                        obs_data_set_double(settings, y_key.c_str(), cfg.y);
                    }
                }
            }
            data->scene_masks.push_back(std::move(cfg));
        }
    }
    FXM_LOG_DEBUG("Masks", QStringLiteral(
        "Refreshed scene-mask configuration title=%1 masks=%2")
        .arg(QString::fromStdString(data->title_id))
        .arg(static_cast<int>(data->scene_masks.size())));
}

static void release_active_scene_mask_scenes(TitleSourceData *data)
{
    if (!data)
        return;

    data->render_input_revision.fetch_add(1, std::memory_order_relaxed);

    for (auto &active : data->active_scene_mask_scenes) {
        if (active.source) {
            /* Manual scene rendering must mirror OBS scene-item lifecycle.
             * active keeps media/ticks alive; showing allows the scene and its
             * child sources to participate in video rendering. */
            /* During frontend teardown OBS may already be dismantling the
             * nested scene graph. Calling dec_showing/dec_active at that point
             * can synchronously re-enter partially destroyed child sources.
             * Runtime deactivation remains fully balanced; process shutdown
             * only drops our strong reference and lets OBS finish teardown. */
            if (!g_source_frontend_shutting_down.load(std::memory_order_acquire)) {
                obs_source_dec_showing(active.source);
                if (active.active_ref)
                    obs_source_dec_active(active.source);
            }
            obs_source_release(active.source);
            active.source = nullptr;
        }
    }
    data->active_scene_mask_scenes.clear();
}

static bool title_has_valid_scene_mask_cue(const TitleSourceData *data, const Title &title)
{
    if (data && data->scene_mask_poster)
        return true;
    if (!data || data->waiting_for_cue)
        return false;

    /* A source with no exposed rows still has a normal dock cue lifecycle.
     * waiting_for_cue is the authoritative state for it; row identities only
     * refine the check for titles that actually expose live-text rows. */
    if (exposed_text_layers(title).empty())
        return true;

    const int row_count = static_cast<int>(title.live_text_rows.size());
    if (row_count <= 0)
        return false;

    auto valid_row = [row_count](int row) {
        return row >= 0 && row < row_count;
    };

    return valid_row(title.current_cue_row) ||
           valid_row(title.pending_cue_row) ||
           valid_row(data->active_cue_row);
}

static bool scene_mask_active_scenes_match_configs(const TitleSourceData *data)
{
    if (!data)
        return false;

    std::unordered_set<std::string> configured_names;
    for (const auto &cfg : data->scene_masks) {
        if (!cfg.scene_name.empty())
            configured_names.insert(cfg.scene_name);
    }

    if (configured_names.size() != data->active_scene_mask_scenes.size())
        return false;

    const bool requires_active_ref = data->scene_mask_foreground_active;
    for (const auto &active : data->active_scene_mask_scenes) {
        if (!active.source || active.active_ref != requires_active_ref ||
            configured_names.find(active.name) == configured_names.end())
            return false;
    }

    return true;
}

static void activate_scene_mask_scenes(TitleSourceData *data)
{
    /* OBS Studio's Preview makes a source "showing" without making it active
     * on Program.  Scene-mask contents still have to be acquired and rendered
     * there, so display visibility—not Program activation—is the eligibility
     * condition for the nested scene references. */
    if (!data ||
        !data->shown_on_display.load(std::memory_order_acquire))
        return;

    release_active_scene_mask_scenes(data);

    std::unordered_set<std::string> activated_names;
    for (const auto &cfg : data->scene_masks) {
        if (cfg.scene_name.empty() || !activated_names.insert(cfg.scene_name).second)
            continue;

        obs_source_t *scene = obs_get_source_by_name(cfg.scene_name.c_str());
        if (!scene)
            continue;

        /* Preview needs the scene's current frame, but must not make media
         * sources active: doing so starts/restarts video playback before the
         * operator takes the source to Program. Program activation supplies
         * the active reference so each nested media source's own playback and
         * restart settings remain authoritative. */
        const bool active_ref = data->scene_mask_foreground_active;
        if (active_ref)
            obs_source_inc_active(scene);
        obs_source_inc_showing(scene);
        data->active_scene_mask_scenes.push_back(
            {cfg.scene_name, scene, active_ref});
    }
}

static void sync_scene_mask_scenes_for_cue(TitleSourceData *data, const std::shared_ptr<Title> &title)
{
    if (!data)
        return;

    const bool should_activate =
        data->shown_on_display.load(std::memory_order_acquire) &&
        data->output_visible.load(std::memory_order_acquire) &&
        title && title_has_valid_scene_mask_cue(data, *title);

    if (!should_activate) {
        if (!data->active_scene_mask_scenes.empty())
            release_active_scene_mask_scenes(data);
        return;
    }

    if (!scene_mask_active_scenes_match_configs(data))
        activate_scene_mask_scenes(data);
}


static int live_text_playlist_row_count(const Title &title)
{
    return exposed_text_layers(title).empty()
        ? 1
        : static_cast<int>(title.live_text_rows.size());
}

static double cue_persistence_hold_time(const Title &title)
{
    if (title.playback_mode == 1)
        return std::clamp(title.loop_end, title.loop_start, title.duration);
    if (title.playback_mode == 2)
        return std::clamp(title.pause_time, 0.0, title.duration);
    return std::clamp(title.duration, 0.0, title.duration);
}

static void clear_cue_persistence_transition(const std::shared_ptr<Title> &title)
{
    if (!title || !title->cue_persistence_transition) return;
    title->cue_persistence_transition = false;
    title->cue_persistent_text_columns.clear();
    TitleDataStore::instance().touch_runtime_change();
}

static int exposed_text_layer_index(const std::vector<std::shared_ptr<Layer>> &exposed, const std::shared_ptr<Layer> &layer)
{
    for (int i = 0; i < (int)exposed.size(); ++i) {
        if (exposed[i] == layer)
            return i;
    }
    return -1;
}



static void replace_layer_text_preserving_rich_rules(
    const std::shared_ptr<Layer> &layer, const std::string &text,
    const Title *title = nullptr, int cue_row = -1)
{
    if (!layer)
        return;
    layer->text_content = text;
    if (layer->rich_text.empty())
        layer->rich_text = rich_text_document_from_layer_defaults(*layer);
    else if (layer->rich_text.version < 2 || layer->rich_text.blocks.empty())
        rich_text_document_ensure_canonical(*layer);

    RichTextCharFormat insertion_format = rich_text_effective_typing_format(layer->rich_text);
    if (title && cue_row >= 0) {
        if (layer->expose_fill_color) {
            insertion_format.fill.type = 0;
            insertion_format.fill.color = live_text_cue_effective_color(*title, *layer, cue_row, false);
        }
        if (layer->expose_stroke_color) {
            insertion_format.stroke.enabled = layer->outline_enabled || layer->stroke_width > 0.0f;
            insertion_format.stroke.width = layer->stroke_width;
            insertion_format.stroke.opacity = layer->outline_opacity;
            insertion_format.stroke.fill.type = 0;
            insertion_format.stroke.fill.color = live_text_cue_effective_color(*title, *layer, cue_row, true);
        }
    }
    rich_text_document_replace_text_canonical(
        layer->rich_text, text, insertion_format,
        layer->rich_text.has_typing_format
            ? layer->rich_text.typing_format_mask : 0);
}

static void apply_live_cue_layer_value(
    Title &title, const std::shared_ptr<Layer> &layer, int cue_row,
    const std::string &value, const fxm::live_text::CueSlot &slot = {})
{
    if (!layer)
        return;
    layer->live_cue_hidden_if_empty = layer->exposed_hide_if_empty && value.empty();
    apply_live_text_cue_style_to_layer(title, *layer, cue_row);
    if (layer->type == LayerType::Image) {
        fxm::apply_exposed_image_cue_value(*layer, value);
        return;
    }
    if (layer->type == LayerType::Chart) {
        if (slot.valid())
            fxm::live_text::apply_chart_cue_slot(*layer, slot, value);
        else
            fxm::live_text::apply_chart_cue_value(*layer, value);
        return;
    }
    if (!layer->expose_text)
        return;
    replace_layer_text_preserving_rich_rules(layer, value, &title, cue_row);
}

static void resolve_runtime_title_layout(Title &title);

static void apply_live_text_row(const std::shared_ptr<Title> &title, int row,
                                const std::vector<std::string> *only_variables)
{
    if (!title || row < 0 || row >= (int)title->live_text_rows.size())
        return;
    struct LayoutAfterCue {
        Title &title;
        ~LayoutAfterCue() { resolve_runtime_title_layout(title); }
    } layout_after_cue {*title};

    auto exposed = exposed_text_layers(title);
    for (int col = 0; col < (int)exposed.size(); ++col) {
        const auto &target = exposed[col];
        if (!target)
            continue;
        const int value_row = target->exposed_single_value ? 0 : row;
        if (value_row < 0 || value_row >= (int)title->live_text_rows.size() ||
            col >= (int)title->live_text_rows[value_row].size())
            continue;
        if (only_variables &&
            !fxm::variables::references_any(
                effective_live_text_cue_value(*title, value_row, *target,
                                              title->live_text_rows[value_row][col]),
                *only_variables))
            continue;

        /* Cue-to-cue changes in Loop/Pause are committed by the source after
         * the outgoing segment. Resolve the exact same external cell binding
         * used by immediate Play Once cues; the authored table cell is often
         * intentionally empty for source-managed rows. */
        apply_live_text_runtime_binding(*title, value_row, *target);
        bool using_live_value = false;
        bool using_fallback_value = false;
        const std::string authored_value = title->live_text_rows[value_row][col];
        std::vector<fxm::variables::Span> variable_spans;
        const std::string cue_value = render_live_text_cue_value(
            *title, value_row, *target, authored_value,
            &using_live_value, &using_fallback_value, &variable_spans);

        ExternalDataLog::write_lazy(
            ExternalDataLogLevel::Debug, "CueApply", [&]() {
                const std::string row_id = live_text_row_id(*title, value_row);
                const LiveTextCueCellState state = live_text_cue_cell_state(
                    *title, row_id, target->id);
                std::ostringstream stream;
                stream << "source apply title=" << ExternalDataLog::sanitize(title->id, 160)
                       << " requestedRow=" << row
                       << " valueRow=" << value_row
                       << " rowId=" << ExternalDataLog::sanitize(row_id, 240)
                       << " column=" << col
                       << " layer=" << ExternalDataLog::sanitize(target->id, 160)
                       << " playbackMode=" << title->playback_mode
                       << " cellState=" << static_cast<int>(state)
                       << " live=" << (using_live_value ? 1 : 0)
                       << " fallback=" << (using_fallback_value ? 1 : 0)
                       << " authoredEmpty=" << (authored_value.empty() ? 1 : 0)
                       << " resolved=" << ExternalDataLog::value_summary(
                              ExternalDataValue::string(cue_value));
                return stream.str();
            });
        apply_live_cue_layer_value(*title, target, row, cue_value,
                                   fxm::live_text::cue_slot_at(exposed, col));
        /* Title-variable token positions for position-based auto-style rules;
         * set after the text replace, which clears them. */
        if (target->type == LayerType::Text && target->expose_text)
            target->rich_text.variable_spans = std::move(variable_spans);
    }
}

void title_source_apply_cue_row(const std::shared_ptr<Title> &title, int row)
{
    apply_live_text_row(title, row);
}

/* ══════════════════════════════════════════════════════════════════
 *  Helper: ARGB uint32 → r,g,b,a doubles (0..1)
 * ══════════════════════════════════════════════════════════════════ */
static void unpack_color(uint32_t c,
                          double &r, double &g, double &b, double &a)
{
    a = ((c >> 24) & 0xFF) / 255.0;
    r = ((c >> 16) & 0xFF) / 255.0;
    g = ((c >>  8) & 0xFF) / 255.0;
    b = ((c >>  0) & 0xFF) / 255.0;
}


static double eval_text_font_size(const Layer &layer, double t);
static double eval_char_tracking(const Layer &layer, double t);
static double eval_char_scale_x(const Layer &layer, double t);
static double eval_char_scale_y(const Layer &layer, double t);
static double eval_baseline_shift(const Layer &layer, double t);
static double eval_paragraph_space_before(const Layer &layer, double t);
static double eval_paragraph_space_after(const Layer &layer, double t);

static QFont font_for_layer(const Layer &layer, double t = 0.0);
static QString display_text_for_style(const Layer &layer);
static QString overflow_layout_text(const QString &text, const Layer &layer);
static RichTextDocument rich_text_model_for_source_time(const Layer &layer,
                                                        double local_time);

static bool is_text_box_auto_size_layer(const Layer &layer)
{
    return layer.type == LayerType::Text || layer.type == LayerType::Clock;
}

static ImmutableTextLayout source_text_layout_for_metrics(const Layer &layer,
                                                           double local_time,
                                                           double width,
                                                           double height,
                                                           int overflow_mode)
{
    RichTextDocument model = rich_text_model_for_source_time(layer, local_time);
    if (overflow_mode == 2) {
        const QString fitted = overflow_layout_text(
            QString::fromStdString(model.plain_text), layer);
        const RichTextCharFormat insertion_format =
            rich_text_effective_typing_format(model);
        rich_text_document_replace_text_canonical(
            model, fitted.toUtf8().toStdString(), insertion_format,
            model.has_typing_format ? model.typing_format_mask : 0);
    }
    TextLayoutRequest request;
    request.document = std::move(model);
    request.max_width = static_cast<float>(std::max(0.0, width));
    request.max_height = static_cast<float>(std::max(0.0, height));
    request.device_scale = 1.0f;
    request.minimum_horizontal_fit =
        std::clamp(layer.text_fit_min_scale, 0.05f, 1.0f);
    request.overflow_mode = overflow_mode;
    return cached_text_layout(request);
}

static double natural_text_width(const Layer &layer, double local_time = 0.0)
{
    if (!is_text_box_auto_size_layer(layer)) return 1.0;
    const ImmutableTextLayout layout =
        source_text_layout_for_metrics(layer, local_time, 0.0, 0.0, 1);
    return layout && layout->valid
               ? std::ceil(std::max(1.0f, layout->natural_width))
               : 1.0;
}

static double natural_text_height(const Layer &layer, double width,
                                  double local_time = 0.0)
{
    if (!is_text_box_auto_size_layer(layer)) return 1.0;
    const ImmutableTextLayout layout = source_text_layout_for_metrics(
        layer, local_time, width, 0.0, layer.text_overflow_mode);
    return layout && layout->valid
               ? std::ceil(std::max(1.0f, layout->natural_height))
               : 1.0;
}

/* Cue rows and external data replace text inside
 * the OBS source without an editor. Re-resolve responsive layout with the
 * renderer's own text metrics so backgrounds, stacks and tables follow the
 * live content exactly as they do while authoring. */
static fxm::layout::Measurer source_layout_measurer()
{
    fxm::layout::Measurer measurer;
    measurer.measure_text = [](const Layer &layer, double max_width,
                               double local_time, double &width,
                               double &height) {
        if (!is_text_box_auto_size_layer(layer))
            return false;
        const double natural = natural_text_width(layer, local_time);
        width = max_width > 0.0 ? std::min(natural, max_width) : natural;
        height = natural_text_height(layer, width, local_time);
        return true;
    };
    measurer.is_text_empty = [](const Layer &layer) {
        return display_text_for_style(layer).trimmed().isEmpty();
    };
    return measurer;
}

static void resolve_runtime_title_layout(Title &title)
{
    if (!fxm::layout::title_uses_layout(title))
        return;
    fxm::layout::apply_title_layout(title, source_layout_measurer());
}

#include "layer-evaluation/box-size.inc"


static const Layer *find_layer_by_id(const Title &title, const std::string &id)
{
    if (id.empty()) return nullptr;
    for (const auto &candidate : title.layers) {
        if (candidate && candidate->id == id)
            return candidate.get();
    }
    return nullptr;
}

static double layer_asset_resolved_time_impl(
    const Title &title, const Layer &layer, double title_time,
    std::unordered_set<std::string> &visiting)
{
    if (layer.asset_owner_id.empty() ||
        !visiting.insert(layer.asset_owner_id).second)
        return title_time;

    const Layer *asset = find_layer_by_id(title, layer.asset_owner_id);
    if (!asset || asset->type != LayerType::Asset) {
        visiting.erase(layer.asset_owner_id);
        return title_time;
    }

    const double owner_time = layer_asset_resolved_time_impl(
        title, *asset, title_time, visiting);
    const double resolved = fxm::asset_runtime::resolve_local_time(
        title.id, *asset, owner_time - asset->in_time);

    visiting.erase(layer.asset_owner_id);
    return resolved;
}

static double layer_asset_resolved_time(const Title &title, const Layer &layer,
                                        double title_time)
{
    std::unordered_set<std::string> visiting;
    return layer_asset_resolved_time_impl(title, layer, title_time, visiting);
}

/* Keep one root-title clock at every compositor boundary. Asset descendants
 * resolve that clock into their owning Asset Layer's local timeline here;
 * ordinary layers keep the root clock (or the cue-persistence hold clock). */
static bool gpu_layer_uses_cue_persistence(const Title &title,
                                           const Layer &layer)
{
    const bool persistence = title.cue_background_persistence &&
        title.cue_persistence_transition && title.current_cue_row >= 0 &&
        !title.live_text_rows.empty() && !layer.ignore_persistence;
    if (!persistence)
        return false;

    const auto exposed = exposed_text_layers(title);
    int exposed_index = -1;
    for (std::size_t i = 0; i < exposed.size(); ++i) {
        if (exposed[i] && (exposed[i].get() == &layer ||
            (!layer.id.empty() && exposed[i]->id == layer.id))) {
            exposed_index = static_cast<int>(i);
            break;
        }
    }
    const bool persistent_text = exposed_index >= 0 && title.cue_text_persistence &&
        exposed_index < (int)title.cue_persistent_text_columns.size() &&
        title.cue_persistent_text_columns[exposed_index];
    return exposed_index < 0 || persistent_text;
}

static fxm::cue_motion::Window gpu_cue_persistence_motion(const Title &title,
                                                          double from, double to)
{
    auto window = cue_persistence_motion_window(
        title,
        [&title](const Layer &layer) {
            return gpu_layer_uses_cue_persistence(title, layer);
        },
        from, to);
    /* The camera follows the title clock even while layers are held. */
    if (fxm::transform3d::title_camera_has_animation(title))
        window.include_all();
    return window;
}

static double gpu_layer_render_time(const Title &title, const Layer &layer,
                                    double title_time)
{
    const double root_time = gpu_layer_uses_cue_persistence(title, layer)
        ? cue_persistence_hold_time(title)
        : title_time;
    return !layer.asset_owner_id.empty()
        ? layer_asset_resolved_time(title, layer, root_time)
        : root_time;
}

/* Keyframes and transitions are one visual state. A persistent layer must use
 * the same frozen title clock for both; allowing the transition clock to keep
 * advancing retriggered or changed the layer during manual uncue/row changes. */
static double gpu_layer_transition_time(const Title &title, const Layer &layer,
                                        double title_time)
{
    /* Keep transition sampling explicit at this compositor boundary: the
     * frozen root clock must be resolved through an Asset owner exactly like
     * its raster and transform clock. */
    const double root_time = gpu_layer_uses_cue_persistence(title, layer)
        ? cue_persistence_hold_time(title)
        : title_time;
    return !layer.asset_owner_id.empty()
        ? layer_asset_resolved_time(title, layer, root_time)
        : root_time;
}

static bool gpu_layer_chain_visible(const Title &title, const Layer &layer,
                                    double title_time, int depth = 0)
{
    const double layer_time = gpu_layer_render_time(title, layer, title_time);
    if (depth > 64 || !layer.visible || layer.live_cue_hidden_if_empty ||
        layer_time < layer.in_time || layer_time > layer.out_time)
        return false;
    if (layer.parent_id.empty())
        return true;
    const Layer *parent = find_layer_by_id(title, layer.parent_id);
    return parent ? gpu_layer_chain_visible(
                        title, *parent, title_time, depth + 1)
                  : true;
}

/* The compositor owner is intentionally excluded, matching the legacy Group
 * behavior while allowing each nested Asset/Group ancestor to use its own
 * resolved timeline. */
static bool gpu_layer_visible_in_group_compositor(
    const Title &title, const Layer &layer, double title_time,
    const std::string &compositor_group_id, int depth = 0)
{
    const double layer_time = gpu_layer_render_time(title, layer, title_time);
    if (depth > 64 || !layer.visible || layer.live_cue_hidden_if_empty ||
        layer_time < layer.in_time || layer_time > layer.out_time)
        return false;
    if (layer.parent_id.empty() || layer.parent_id == compositor_group_id)
        return true;
    const Layer *parent = find_layer_by_id(title, layer.parent_id);
    return parent ? gpu_layer_visible_in_group_compositor(
                        title, *parent, title_time, compositor_group_id,
                        depth + 1)
                  : true;
}

static bool gpu_layer_chain_active_as_matte(const Title &title,
                                             const Layer &layer,
                                             double title_time,
                                             int depth = 0)
{
    const double layer_time = gpu_layer_render_time(title, layer, title_time);
    if (depth > 64 ||
        layer.matte_visibility_mode == MatteVisibilityMode::HiddenInactive ||
        layer.live_cue_hidden_if_empty ||
        layer_time < layer.in_time || layer_time > layer.out_time)
        return false;
    if (layer.parent_id.empty())
        return true;
    const Layer *parent = find_layer_by_id(title, layer.parent_id);
    return parent ? gpu_layer_chain_visible(
                        title, *parent, title_time, depth + 1)
                  : true;
}

static bool layer_chain_visible(const Title &title, const Layer &layer, double title_time, int depth = 0)
{
    if (depth > 64 || !layer.visible || layer.live_cue_hidden_if_empty ||
        title_time < layer.in_time || title_time > layer.out_time)
        return false;
    if (layer.parent_id.empty())
        return true;
    const Layer *parent = find_layer_by_id(title, layer.parent_id);
    return parent ? layer_chain_visible(title, *parent, title_time, depth + 1) : true;
}

/* Visibility inside an off-screen group compositor. The owning group itself is
 * deliberately not tested: a Group used as a track-matte source is hidden from
 * normal composition, but its children must still render into the matte texture.
 * Intermediate nested parents remain subject to their own visibility/timing. */
static bool layer_visible_in_group_compositor(
    const Title &title, const Layer &layer, double title_time,
    const std::string &compositor_group_id, int depth = 0)
{
    if (depth > 64 || !layer.visible || layer.live_cue_hidden_if_empty ||
        title_time < layer.in_time || title_time > layer.out_time)
        return false;
    if (layer.parent_id.empty() || layer.parent_id == compositor_group_id)
        return true;
    const Layer *parent = find_layer_by_id(title, layer.parent_id);
    return parent ? layer_visible_in_group_compositor(
                        title, *parent, title_time, compositor_group_id, depth + 1)
                  : true;
}

static bool layer_is_track_matte_source(const Title &title, const Layer &layer)
{
    if (layer.id.empty())
        return false;
    for (const auto &candidate : title.layers) {
        if (!candidate || candidate.get() == &layer)
            continue;
        if (candidate->mask_mode != MaskMode::None && candidate->mask_source_id == layer.id)
            return true;
    }
    return false;
}

static bool layer_is_clipping_matte_source(const Title &title, const Layer &layer)
{
    if (layer.id.empty())
        return false;
    for (const auto &candidate : title.layers) {
        if (!candidate || candidate.get() == &layer ||
            candidate->mask_source_id != layer.id)
            continue;
        if (mask_mode_is_clipping(candidate->mask_mode))
            return true;
    }
    return false;
}

static bool layer_chain_active_as_matte(const Title &title, const Layer &layer,
                                        double title_time, int depth = 0)
{
    if (depth > 64 ||
        layer.matte_visibility_mode == MatteVisibilityMode::HiddenInactive ||
        layer.live_cue_hidden_if_empty ||
        title_time < layer.in_time || title_time > layer.out_time)
        return false;
    if (layer.parent_id.empty())
        return true;
    const Layer *parent = find_layer_by_id(title, layer.parent_id);
    return parent ? layer_chain_visible(title, *parent, title_time, depth + 1) : true;
}

static bool layer_should_render_as_visible_content(const Title &title, const Layer &layer)
{
    /* Light and Empty layers are scene controls, not artwork. Letting one reach a GPU
     * layer target reports a successful no-op and exposes whatever texture the
     * reusable target held previously—typically an untransformed 3D raster in
     * the canvas centre immediately after a light is added. */
    if (layer.type == LayerType::Light)
        return false;
    if (layer.type == LayerType::Empty)
        return false;
    /*
     * After Effects-style track mattes: a layer selected as another layer's
     * mask is not composited as normal visible artwork, but it is still
     * rendered into a cached GPU matte texture by the Phase 13 mask graph.
     */
    /* Scene-mask layers are matte controls, not ordinary visible artwork.
     * Their editor hatch is painted by CanvasPreview while the selected OBS
     * scene is composited through the auxiliary scene-mask pass. */
    if (layer.use_as_scene_mask)
        return false;
    if (!layer_is_track_matte_source(title, layer))
        return true;
    /* Clipping matte sources are handled by the compositor immediately before
     * the first linked clipping target. They stay out of the ordinary stack
     * so ordering cannot cover the clipped result. The compositor publishes
     * their artwork only for VisibleAndMatte; MatteOnly still supplies alpha
     * to the clipping target without appearing in the frame. */
    if (layer_is_clipping_matte_source(title, layer))
        return false;
    return layer.matte_visibility_mode == MatteVisibilityMode::VisibleAndMatte;
}

static QTransform layer_world_transform_qt(const Title &title, const Layer &layer,
                                           double title_time, int depth = 0);

static void apply_layer_world_transform(cairo_t *cr, const Title &title, const Layer &layer,
                                        double title_time, int /*depth*/ = 0)
{
    const QTransform transform = layer_world_transform_qt(title, layer, title_time);
    cairo_matrix_t matrix;
    cairo_matrix_init(&matrix, transform.m11(), transform.m12(),
                      transform.m21(), transform.m22(),
                      transform.dx(), transform.dy());
    cairo_transform(cr, &matrix);
}
