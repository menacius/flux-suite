/*
 * title-source.h
 *
 * OBS source type "flux_motion_source".
 * Renders a Title through the unified GPU compositor used by OBS live output,
 * the editor preview and final cache readback.
 */

#pragma once
#include <limits>

#include <obs-module.h>
#include <string>
#include <cstdint>
#include <cstddef>
#include <memory>
#include <QImage>
#include <QRect>

#include "title-preview-renderer.h"

struct Title;

QImage render_title_gpu_frame_readback(const Title &title, double time,
                                       uint64_t model_revision = 0);
QImage render_title_to_image_obs(const Title &title, double time,
                                 uint64_t model_revision = 0);
QImage render_title_to_image_scaled(const Title &title, double time,
                                    double scale, bool editor_draft = false);
/* The box a layer's effects are placed in, as canvas coordinates 0..1. */
bool title_layer_effect_space(const Title &title, const std::string &layer_id,
                              double time, QPointF *origin, QPointF *axis_x,
                              QPointF *axis_y);
QImage render_title_region_to_image(const Title &title, double time,
                                    const QRect &region,
                                    uint64_t model_revision = 0);
QImage render_title_cache_to_image(const Title &title, double time,
                                   uint64_t model_revision = 0);
QImage render_title_cache_region_to_image(const Title &title, double time,
                                          const QRect &region,
                                          uint64_t model_revision = 0);
QImage render_title_over_cached_frame(const Title &title, double time,
                                      const QImage &cached_prefix,
                                      uint64_t model_revision = 0);

/* Runtime transport state shared by program sources and the private cue
 * preview source. PreviewReady is deliberately distinct from Paused: it means
 * the selected deterministic frame and its resources have been prepared, but
 * the program cue state machine has not been entered. */
enum class TitlePlaybackState : uint8_t {
    Idle = 0,
    PreviewReady,
    Queued,
    Playing,
    Paused,
    Stopped,
};

/* Registers the source type with OBS. Call once from obs_module_load(). */
void title_source_register();
struct TitleSourceCueStatus {
    bool supported = false;
    bool active = false;
    bool ending = false;
    bool pending = false;
    double remaining_seconds = 0.0;
    /* The title changed after the row on air was cued: cueing it again
     * reloads it with the changes. */
    bool changes = false;
};
// Commands are queued and consumed by the source video tick, never the caller.
bool title_source_cue(obs_source_t *source, int row = -1);

/* Writes cue row `row` into the exposed layers of `title`, exactly as the
 * source does when it takes a cue (bindings, variables, images, charts and
 * the responsive layout afterwards). Used by the cue hotkeys. */
void title_source_apply_cue_row(const std::shared_ptr<Title> &title, int row);
bool title_source_uncue(obs_source_t *source);
/* `source` goes to where `other`, a source of the same title, is in its cue,
 * and plays on with it; nothing is cued. Graphics thread, between ticks. */
bool title_source_join(obs_source_t *source, obs_source_t *other);
TitleSourceCueStatus title_source_cue_status(obs_source_t *source);
/* The source means to show a picture and has not drawn its first one yet. */
bool title_source_is_preparing(obs_source_t *source);
/* Virtual sets are drawn with the ray tracer (the host's choice, or without
 * one the user's preference; FLUX_MOTION_RAYTRACE=0 turns it off). */
void title_source_set_ray_tracing(bool on);
/* The ray tracer's noise is left to DLSS Ray Reconstruction where it runs: the
 * host's choice, or without one the user's preference. */
void title_source_set_ray_reconstruction(bool on);
bool title_source_ray_reconstruction_installed();
/* Likewise for its size: 0 drawn in full, 1 upscaled by DLSS, 2 by FSR; quality
 * 0 (full size) to 4 (a third of it). */
void title_source_set_upscaling(int upscaler, int quality);
bool title_source_upscaler_installed(int upscaler);
/* How many passes a program's ray traced set gets each frame until its picture
 * is finished (1 to 4; 2 without a host's choice). More of them: less noise in
 * a moving camera's picture, more GPU. Ray Reconstruction and the upscalers
 * always take one. */
void title_source_set_ray_passes(int passes);
/* The process only feeds a live program: no draw may take long. */
void title_source_set_live_host();
/* Whether the host draws the source at all. One it does not only keeps its
 * place in the cue; it prepares its picture again when it is drawn. */
void title_source_set_drawn(obs_source_t *source, bool drawn);
/* A live host draws the views of a graphic ahead of time, in sessions of its
 * own, and gives one to a source as it needs it. All on the graphics thread.
 *
 * `source` draws in `session` from now on, and its own comes back there; false,
 * and nothing changes, when the source shows something already and is not
 * `leaving` (about to be released). */
struct TitleGpuRenderSession;
bool title_source_exchange_session(obs_source_t *source, TitleGpuRenderSession *&session, bool leaving = false);
/* What keeps a virtual set off the ray tracer: one layer that it cannot draw
 * leaves the whole set to the rasterizer, which looks different and takes the
 * GPU many times as long. */
struct RayTracingObstacle {
    enum class Reason {
        None = 0,
        Mask,         /* the layer has a matte */
        Effect,       /* or an effect */
        Transparency, /* it is partly transparent, or fades */
        Tilted,       /* a scene mask or text that does not stand upright */
        Kind,         /* a kind of layer the ray tracer does not have */
        TooMany,      /* scene masks, texts and live screens: no layer */
        Shape         /* shapes that change every frame: no layer */
    };
    Reason reason = Reason::None;
    std::string layer_id;
    std::string layer_name;
    explicit operator bool() const { return reason != Reason::None; }
    bool operator==(const RayTracingObstacle &other) const
    {
        return reason == other.reason && layer_id == other.layer_id && layer_name == other.layer_name;
    }
};
/* Of the last picture drawn; none for a title without a set, and with ray
 * tracing turned off. False when the source is busy: ask again. Graphics
 * thread. */
bool title_source_ray_tracing_obstacle(obs_source_t *source, RayTracingObstacle &obstacle);
/* Its set is still loaded: what it draws is without it. */
bool title_source_is_loading(obs_source_t *source);
struct TitleSessionProgress {
    bool loading = false;  /* its set is still loaded beside the drawing */
    bool ready = false;    /* everything it draws with is there */
    bool finished = false; /* and more frames add nothing to the picture */
};
TitleSessionProgress title_gpu_render_session_progress(TitleGpuRenderSession *session);
/* What Windows lets this process have of the card's memory and what it has, in
 * bytes; looked at once a second. */
struct TitleVideoMemory {
    std::int64_t budget = std::numeric_limits<std::int64_t>::max();
    std::int64_t used = 0;
};
TitleVideoMemory title_source_video_memory();
bool title_source_has_pending_program_changes(const std::string &title_id, int row = -1);
using SceneMaskControlsOpener = void (*)(obs_source_t *source,
                                         const char *layer_id);
/* Optional host UI hook used by the OBS plugin to expose richer scene-mask
 * controls without coupling the shared source implementation to Qt widgets. */
void title_source_set_scene_mask_controls_opener(
    SceneMaskControlsOpener opener);
/* Operator camera selection for OBS sources. A graphic with more than one
 * camera can be viewed through any of its own cameras (Asset Layer cameras
 * are internal and excluded). An empty or unknown id follows the title's
 * authored camera and camera switches. */
int title_source_selectable_camera_count(const Title &title);
bool title_source_camera_is_selectable(const Title &title,
                                       const std::string &camera_id);
std::string title_source_effective_camera_override(
    const Title &title, const std::string &requested_camera_id);
void release_title_gpu_render_resources();
/* Invalidates every live source presentation at a frontend lifecycle boundary
 * (most importantly scene-collection cleanup/change).  The next video tick
 * rebuilds each source from its current title; video_render refuses to sample
 * a texture from the previous generation in the meantime. */
void title_source_invalidate_all_presentations();
void title_source_begin_scene_collection_transition();
void title_source_begin_shutdown();
void title_source_end_scene_collection_transition();
/* Updates the private editor monitor source without routing every playback
 * frame through obs_data/source_update. Safe to call from the Qt/UI thread;
 * the source video/audio path consumes the atomic snapshot. */
void title_source_set_editor_transport(obs_source_t *source, double time,
                                       bool reverse,
                                       double audio_speed = 1.0);
/* Supplies the private editor monitor source with the current in-memory
 * editor title. This avoids waiting for Save/Live Edit before newly added
 * audio/video layers become audible in the editor preview. */
void title_source_set_editor_title_snapshot(obs_source_t *source,
                                            const std::shared_ptr<Title> &title);
bool title_source_get_audio_levels(obs_source_t *source, float *left,
                                   float *right,
                                   uint64_t *last_update_ns = nullptr);

/* Private-source preview API. These calls never mutate TitleDataStore cue
 * state, never increment cue_revision and never route the snapshot to Program.
 * The source must have been created with editor_transport_controlled=true. */
bool enterPreview(obs_source_t *source, const std::shared_ptr<Title> &title,
                  double preview_time);
void leavePreview(obs_source_t *source);
bool isPreviewReady(obs_source_t *source);

/* Per-consumer render contract. Title coordinates remain in authored logical
 * space; output_width/output_height select the physical render target, while
 * sample_duration_seconds defines temporal sampling (motion blur, video and
 * time-varying raster caches). Zero dimensions retain the title's authored
 * resolution for backwards-compatible callers. */
struct TitleGpuRenderRequest {
    uint32_t output_width = 0;
    uint32_t output_height = 0;
    double sample_duration_seconds = 1.0 / 60.0;
};

struct TitleGpuShaderCompileStatus {
    bool active = false;
    bool queued = false;
    int progress_percent = 100;
    uint32_t completed_jobs = 0;
    uint32_t total_jobs = 0;
    std::string label;
};

/* Development Version 307 correlated render diagnostics. This snapshot is
 * read-only and intentionally contains only scalar/session counters so the
 * editor can log GPU state without exposing render-thread-owned textures. */
struct TitleGpuRenderDiagnostics {
    bool valid = false;
    double session_time = 0.0;
    double last_published_time = 0.0;
    uint64_t update_serial = 0;
    uint64_t render_serial = 0;
    uint64_t publish_serial = 0;
    uint64_t presentation_generation = 0;
    uint64_t model_revision = 0;
    uint64_t published_model_revision = 0;
    bool frame_dirty = false;
    bool last_draw_deferred = false;
    bool state_transaction_pending = false;
    bool has_published_frame = false;
    bool force_compatibility_raster_rebuild = false;
    bool use_submitted_final = false;
    bool use_gpu_cached_final = false;
    bool use_base_frame = false;
    std::size_t raster_count = 0;
    std::size_t pending_raster_count = 0;
    std::size_t gpu_text_raster_count = 0;
    std::size_t gpu_primitive_raster_count = 0;
    std::size_t extrusion_layer_count = 0;
    std::size_t visible_light_layer_count = 0;
    std::size_t hardware_depth_run_count = 0;
    std::size_t hardware_depth_layer_count = 0;
    std::size_t extrusion_pass_count = 0;
    uint32_t requested_output_width = 0;
    uint32_t requested_output_height = 0;
    uint32_t render_target_width = 0;
    uint32_t render_target_height = 0;
    double preview_quality_scale = 1.0;
    bool editor_draft = false;
};

/* Phase 14 asynchronous final-frame readback ticket. The GPU render and the
 * staging copy are submitted together; CPU mapping is deliberately deferred so
 * later GPU frames can execute while an older staging surface completes. */
struct TitleGpuReadbackTicket {
    TitleGpuRenderSession *session = nullptr;
    uint64_t serial = 0;
    QRect region;
    uint32_t canvas_width = 0;
    uint32_t canvas_height = 0;

    bool valid() const { return session != nullptr && serial != 0; }
};

TitleGpuRenderSession *title_gpu_render_session_create();
void title_gpu_render_session_destroy(TitleGpuRenderSession *session);
void title_gpu_render_session_invalidate_presentation(
    TitleGpuRenderSession *session, bool discard_model = true);
void title_gpu_render_session_update(TitleGpuRenderSession *session, const Title &title,
                                     double time, uint64_t model_revision,
                                     bool transform_only_update = false);
void title_gpu_render_session_set_preview_quality(TitleGpuRenderSession *session,
                                                   double scale, bool editor_draft);
/* Suspends Motion Blur while the editor canvas drags a layer or a handle. */
void title_gpu_render_session_set_editor_manipulation(
    TitleGpuRenderSession *session, bool manipulating);
void title_gpu_render_session_set_render_request(
    TitleGpuRenderSession *session, const TitleGpuRenderRequest &request);
void title_gpu_render_session_set_realtime_output(
    TitleGpuRenderSession *session, bool realtime_output);
bool title_gpu_render_session_is_realtime_output(
    const TitleGpuRenderSession *session);
void title_gpu_render_session_set_editor_video_decode_client(
    TitleGpuRenderSession *session, bool editor_client);
void title_gpu_render_session_set_transition_input_preview(
    TitleGpuRenderSession *session, bool enabled);
void title_gpu_render_session_set_scene_mask_placeholder_preview(
    TitleGpuRenderSession *session, bool enabled);
/* Renders every layer of the session's title through `camera_id` (the same
 * runtime override the editor's 3D views use). Empty restores the authored
 * camera. The session's private title copy is changed; the store is not. */
void title_gpu_render_session_set_camera_override(
    TitleGpuRenderSession *session, const std::string &camera_id);
/* The camera moved by itself (ScopedCameraPlayback): the next draw composites
 * again, with the same layer artwork. */
void title_gpu_render_session_camera_moved(TitleGpuRenderSession *session);
/* Pictures for the scene masks and live screens of the session's title, drawn
 * by whoever renders it frame by frame (Flux Vision): `id` is a mask layer's,
 * or a scene surface's (fxm::object3d::scene_surfaces). Call it after each
 * update, with the graphics context, and keep the textures until the frame is
 * drawn. False when a mask is not ready yet: update and call again. */
struct TitleSceneInput {
    std::string id;
    gs_texture_t *texture = nullptr;
};
bool title_gpu_render_session_set_scene_inputs(
    TitleGpuRenderSession *session, const Title &title, double time,
    uint64_t model_revision, const std::vector<TitleSceneInput> &inputs);
void title_gpu_render_session_update_range(TitleGpuRenderSession *session,
                                           const Title &title, double time,
                                           uint64_t model_revision,
                                           std::size_t first_layer,
                                           std::size_t last_layer,
                                           bool transform_only_update = false);
bool title_gpu_render_session_submit_final_frame(TitleGpuRenderSession *session,
                                                 const Title &title,
                                                 const QImage &image,
                                                 uint64_t model_revision);
bool title_gpu_render_session_submit_cached_prefix(
    TitleGpuRenderSession *session, const Title &title, const QImage &cached_prefix,
    double time, std::size_t first_dynamic_layer, uint64_t model_revision);
bool title_gpu_render_session_draw(TitleGpuRenderSession *session,
                                   uint32_t output_width, uint32_t output_height);
bool title_gpu_render_session_draw_transition_inputs(
    TitleGpuRenderSession *session, gs_texture_t *scene_a, gs_texture_t *scene_b,
    uint32_t input_width, uint32_t input_height,
    uint32_t output_width, uint32_t output_height);
/* Destination-aware presentation used by AE-style layer modes. The canvas
 * variant samples a rectangle from an already available background texture;
 * the OBS variant snapshots the current scene render target before the source
 * is drawn. Both execute the layer stack against that real destination. */
bool title_gpu_render_session_draw_over_background_rect(
    TitleGpuRenderSession *session, gs_texture_t *background,
    uint32_t background_width, uint32_t background_height,
    float background_x, float background_y, float background_width_px,
    float background_height_px, uint32_t output_width,
    uint32_t output_height,
    bool isolate_editor_background_from_effects = false);
bool title_gpu_render_session_draw_over_current_target(
    TitleGpuRenderSession *session, uint32_t output_width,
    uint32_t output_height);
std::string title_gpu_render_session_last_error(TitleGpuRenderSession *session);
/* True while the last picture should be drawn again to gain samples. */
bool title_gpu_render_session_refining(TitleGpuRenderSession *session);
bool title_gpu_render_session_ray_tracing_obstacle(TitleGpuRenderSession *session, RayTracingObstacle &obstacle);
bool title_gpu_render_session_last_draw_deferred(
    TitleGpuRenderSession *session);
bool title_gpu_render_session_shader_compile_status(
    TitleGpuRenderSession *session, TitleGpuShaderCompileStatus &status);
bool title_gpu_render_session_get_diagnostics(
    TitleGpuRenderSession *session, TitleGpuRenderDiagnostics &diagnostics);
QImage title_gpu_render_session_readback(TitleGpuRenderSession *session);

/* Submit/resolve a final-frame-only triple-buffered readback. The readback is
 * mapped once, then the completed sparse payload is published into the tiled
 * GPU RAM cache. region may be a dirty-tile union; empty means full canvas. */
bool render_title_gpu_cache_submit_readback(
    const Title &title, double time, uint64_t model_revision,
    const std::string &cache_key, const QRect &region,
    TitleGpuReadbackTicket &ticket);
bool title_gpu_render_session_resolve_readback(
    const TitleGpuReadbackTicket &ticket, QImage &image);
void title_gpu_render_session_discard_readback(
    const TitleGpuReadbackTicket &ticket);
void title_gpu_render_session_cancel_readback(
    const TitleGpuReadbackTicket &ticket);

/* Process-wide sparse GPU-resident RAM cache. Frames reference shared 128x128
 * textures; transparent tiles are omitted and identical tiles are deduplicated.
 * The token is CacheFrameKey::toString(). Source/editor playback submits it
 * directly without reconstructing a full CPU frame. */
bool title_gpu_frame_cache_contains(const std::string &cache_key);
bool title_gpu_frame_cache_alias(
    const std::string &cache_key,
    const std::string &canonical_cache_key);
bool title_gpu_frame_cache_store_image(
    const std::string &cache_key, const QImage &sparse_image,
    uint32_t canvas_width, uint32_t canvas_height);
void title_gpu_frame_cache_remove(const std::string &cache_key);
void title_gpu_frame_cache_remove_title(const std::string &title_id);
void title_gpu_frame_cache_clear();
void title_gpu_frame_cache_set_budget(uint64_t bytes);
uint64_t title_gpu_frame_cache_bytes_used();
bool title_gpu_render_session_submit_gpu_cached_frame(
    TitleGpuRenderSession *session, const Title &title,
    const std::string &cache_key, uint64_t model_revision);
bool title_gpu_render_session_submit_gpu_cached_prefix(
    TitleGpuRenderSession *session, const Title &title,
    const std::string &cache_key, double time,
    std::size_t first_dynamic_layer, uint64_t model_revision);

/* Source settings keys */
#define PROP_TITLE_ID      "title_id"
#define PROP_PROJECT_PATH  "project_path"
#define PROP_AUTO_ADVANCE  "auto_advance"
#define PROP_CUE_FIRST_ROW_WHEN_ACTIVE "cue_first_row_when_active"
#define PROP_UNCUE_BEFORE_SCENE_TRANSITION "uncue_before_scene_transition"
#define PROP_SCENE_MASKS_GROUP "scene_masks"
#define PROP_SCENE_MASK_PREFIX "scene_mask_"
#define PROP_SCENE_MASK_CLIP_TO_BOUNDS "scene_masks_clip_to_bounds"
#define PROP_CAMERA_OVERRIDE "camera_override"
/* "portrait": the source draws the title's portrait design. It follows the
 * cues of a source of the same title that draws the landscape one. */
#define PROP_TITLE_FORMAT "title_format"
/* Cameras the host plays and adjusts: an array of {id, timed, mode (0 once,
 * 1 loop, 2 bounce), start (seconds of the video clock), from, rate, length,
 * begin (title time of the move's start), right, up, forward, pan, tilt, zoom,
 * blur, focus}; see flux-render/camera-motion.h. Lengths in metres. */
#define PROP_CAMERA_PLAYS "camera_plays"
