#pragma once

#include <QColor>
#include <QString>

class QObject;

namespace TitlePreferences {

enum class TimelineColorRole {
    TextLayer,
    ClockLayer,
    TickerLayer,
    ObjectLayer,
    ImageLayer,
    VideoLayer,
    AudioLayer,
    EmptyLayer,
    AdjustmentLayer,
    ColorSolidLayer,
    CameraLayer,
    LightLayer,
    GroupLayer,
    Current,
    Pause,
    Loop
};

enum class CanvasHelperColorRole {
    Guides,
    ActiveGuide,
    RulerMouseIndicator,
    HoverBoundingBox,
    SelectionBoundingBox,
    TextBoundingBox,
    SnapLines,
    CanvasSnapLines,
    ObjectSnapLines,
    CanvasBorder,
    ActionSafe,
    GraphicsSafe
};

bool autosave_enabled();
void set_autosave_enabled(bool enabled);
int autosave_interval_minutes();
void set_autosave_interval_minutes(int minutes);
QString preview_audio_device_id();
void set_preview_audio_device_id(const QString &device_id);
bool cache_enabled();
void set_cache_enabled(bool enabled);
int cache_ram_limit_mb();
void set_cache_ram_limit_mb(int megabytes);
int shadow_map_size_px();
void set_shadow_map_size_px(int pixels);
/* 3D antialiasing: supersampling factor per axis, 1 (off) to 4. */
int depth_supersample_factor();
void set_depth_supersample_factor(int factor);
/* 3D mesh simplification: 0 off (full grid), 1 balanced (default; joins
 * pieces with the same surface, the shape is unchanged), 2 strong (also a
 * coarser grid near corners and curves). Read often: cached for a second. */
int mesh_simplification_level();
void set_mesh_simplification_level(int level);
/* Screen-space ambient occlusion of 3D layers. */
bool ambient_occlusion_enabled();
void set_ambient_occlusion_enabled(bool enabled);
int ambient_occlusion_intensity_percent(); /* 0..200 */
void set_ambient_occlusion_intensity_percent(int percent);
int ambient_occlusion_radius_px(); /* 4..400 scene pixels */
void set_ambient_occlusion_radius_px(int pixels);

/* Real-time reflections of 3D layers; each technique is optional. */
bool planar_reflections_enabled();
void set_planar_reflections_enabled(bool enabled);
bool screen_space_reflections_enabled();
void set_screen_space_reflections_enabled(bool enabled);
/* Virtual sets are drawn with the ray tracer, where the graphics card can. */
bool ray_tracing_enabled();
void set_ray_tracing_enabled(bool enabled);
/* Ray traced virtual sets leave their noise to DLSS Ray Reconstruction where
 * it runs; Flux Broadcaster has its own setting for its graphics. */
bool ray_reconstruction_enabled();
void set_ray_reconstruction_enabled(bool enabled);
/* They are drawn smaller and upscaled, likewise: 0 not, 1 DLSS, 2 FSR. */
int ray_upscaler();
void set_ray_upscaler(int upscaler);
int ray_upscale_quality(); /* 0 full size, 1 quality .. 4 ultra performance */
void set_ray_upscale_quality(int quality);
QString cache_disk_location();
void set_cache_disk_location(const QString &path);
bool clear_cache_on_exit();
void set_clear_cache_on_exit(bool enabled);
bool logging_enabled();
void set_logging_enabled(bool enabled);
int logging_level();
void set_logging_level(int level);
bool logging_mirror_to_obs();
void set_logging_mirror_to_obs(bool enabled);
bool cache_playback_logging_enabled();
void set_cache_playback_logging_enabled(bool enabled);
QString logging_directory();
void set_logging_directory(const QString &path);
bool logging_category_enabled(const QString &category, bool default_enabled = true);
void set_logging_category_enabled(const QString &category, bool enabled);
// Compatibility aliases retained for older callers/settings migration.
QString logging_file_path();
void set_logging_file_path(const QString &path);
bool gpu_available();
void set_gpu_available(bool available, const char *reason = nullptr);
const char *gpu_unavailable_reason();
QColor timeline_color(TimelineColorRole role);
void set_timeline_color(TimelineColorRole role, const QColor &color);
QColor default_timeline_color(TimelineColorRole role);
QColor scene_mask_color();
void set_scene_mask_color(const QColor &color);
QColor default_scene_mask_color();
QColor canvas_helper_color(CanvasHelperColorRole role);
void set_canvas_helper_color(CanvasHelperColorRole role, const QColor &color);
QColor default_canvas_helper_color(CanvasHelperColorRole role);
void notify_changed(QObject *sender = nullptr);

}
