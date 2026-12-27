#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QThread>
#include <obs.h>
#include <obs-module.h>
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <atomic>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <vector>
#include <algorithm>
#include <numeric>
#include "title-rich-text.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace {
constexpr uint32_t width = 256, height = 144;
void require(bool value, const char *message)
{
    if (!value) throw std::runtime_error(message);
}
struct Stats {
    long long compositions, reused, captures, mattes;
};
Stats stats(obs_source_t *source)
{
    calldata_t p;
    calldata_init(&p);
    const bool ok = proc_handler_call(obs_source_get_proc_handler(source),
                                     "flux_motion_get_render_diagnostics", &p);
    Stats result{calldata_int(&p, "compositions"), calldata_int(&p, "reused_frames"),
                 calldata_int(&p, "scene_captures"), calldata_int(&p, "matte_rasters")};
    calldata_free(&p);
    require(ok, "render diagnostics unavailable");
    return result;
}
QJsonObject scalar(double value)
{
    return {{"static_value", value}, {"keyframes", QJsonArray{}}};
}
QJsonObject text_style_title(const QString &id, bool override_manual,
                            bool automatic, bool reference_rule = false,
                            bool regex = false)
{
    const QString first = QString::fromUtf8(u8"\u0391\u03a1\u03a7\u0397\n");
    const QString text = first + QString::fromUtf8(u8"\u039a\u0395\u0399\u039c\u0395\u039d\u039f \U0001F642");
    const int start = first.toUtf8().size(), length = text.toUtf8().size();
    constexpr int mask = RichTextCharFontSize | RichTextCharFillColor;
    const QJsonObject blue{{"font_family", "Arial"}, {"font_size", 20},
        {"fill", QJsonObject{{"type", 0}, {"color", 4281558783.0}}}};
    const QJsonObject red{{"font_family", "Arial"}, {"font_size", 36},
        {"fill", QJsonObject{{"type", 0}, {"color", 4294901760.0}}}};
    QJsonArray ranges{QJsonObject{{"start", 0},
        {"length", reference_rule ? start : length}, {"mask", mask}, {"format", blue}}};
    if (reference_rule)
        ranges.append(QJsonObject{{"start", start}, {"length", length-start},
            {"mask", mask}, {"format", red}});
    const QJsonObject rule{{"rule_id", "second-line"}, {"enabled", true},
        {"style_preset_id", "missing-integration-preset"},
        {"condition_type", regex ? "regex" : "range_markers"},
        {"regex_pattern", QString::fromUtf8(u8"\u039a[^\r\n]+")},
        {"regex_capture_group", 0}, {"start_condition", "paragraph_start"},
        {"start_offset", 1}, {"end_condition", "paragraph_end"}, {"end_offset", 0},
        {"match_mode", "first_match"}, {"allow_multiple_cases", false},
        {"override_manual_formatting", override_manual},
        {"cached_mask", mask}, {"cached_format", red}};
    const QJsonObject rich{{"version", 2}, {"plain_text", text},
        {"default_format", blue}, {"ranges", ranges},
        {"auto_style_enabled", automatic}, {"auto_style_rules", QJsonArray{rule}}};
    const QJsonObject layer{{"id", "text"}, {"name", "Unicode text"}, {"type", 0},
        {"visible", true}, {"in_time", 0.0}, {"out_time", 10.0},
        {"font_family", "Arial"}, {"font_size", 20}, {"font_size_prop", scalar(20)},
        {"text_content", text}, {"rich_text", rich},
        {"rect_width", 246.0}, {"rect_height", 134.0}, {"origin_x", 0.0}, {"origin_y", 0.0},
        {"size", QJsonObject{{"static_value", QJsonObject{{"x",246.0},{"y",134.0}}}, {"keyframes",QJsonArray{}}}},
        {"position", QJsonObject{{"static_value", QJsonObject{{"x",5.0},{"y",5.0}}}, {"keyframes",QJsonArray{}}}}};
    return {{"id", id}, {"name", id}, {"schema_version", 6},
        {"width", int(width)}, {"height", int(height)}, {"duration", 10.0},
        {"pause_time", 1.0}, {"playback_mode", 2}, {"frame_rate", 25.0},
        {"bg_color", 0}, {"layers", QJsonArray{layer}}};
}
QString write_project(const QString &directory)
{
    QJsonArray titles;
    for (const QString &id : {QStringLiteral("plain"), QStringLiteral("masks"),
                              QStringLiteral("backdrop")}) {
        QJsonArray layers;
        for (int i = 0; i < (id == "plain" ? 1 : 3); ++i) {
            QJsonObject layer{{"id", QString("mask-%1").arg(i)}, {"type", 3},
                {"name", "Rectangle"}, {"visible", true}, {"in_time", 0.0},
                {"out_time", 10.0}, {"use_as_scene_mask", id != "plain"},
                {"rect_width", 64.0}, {"rect_height", 80.0},
                {"fill_color", 4294901760.0}, {"fill_color_a", scalar(255)},
                {"fill_color_r", scalar(255)}, {"fill_color_g", scalar(0)},
                {"fill_color_b", scalar(0)}, {"origin_x", 0.5}, {"origin_y", 0.5},
                {"position", QJsonObject{{"static_value", QJsonObject{
                    {"x", 48.0 + 80.0 * i}, {"y", 72.0}}}, {"keyframes", QJsonArray{}}}}};
            if (id == "backdrop") layer["blend_mode"] = 1;
            layers.append(layer);
        }
        titles.append(QJsonObject{{"id", id}, {"name", id}, {"schema_version", 6},
            {"width", int(width)}, {"height", int(height)}, {"duration", 10.0},
            {"pause_time", 1.0}, {"playback_mode", 2}, {"cue_end_behavior", 0},
            {"frame_rate", 25.0}, {"bg_color", 0}, {"layers", layers}});
    }
    titles.append(text_style_title("manual-reference", false, false));
    titles.append(text_style_title("rule-reference", false, false, true));
    titles.append(text_style_title("manual-priority", false, true));
    titles.append(text_style_title("rule-priority", true, true));
    titles.append(text_style_title("regex-priority", true, true, false, true));
    const QString path = directory + "/frames.fxmproj";
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), "cannot write test project");
    file.write(QJsonDocument(QJsonObject{{"version", 1}, {"titles", titles}}).toJson());
    return path;
}
void pump(QApplication &app, int milliseconds)
{
    for (int i = 0; i < milliseconds / 10; ++i) {
        app.processEvents();
        QThread::msleep(10);
    }
}
struct RenderJob {
    obs_source_t *source = nullptr;
    std::atomic<bool> pending{false};
    std::atomic<bool> done{false};
    bool different_backgrounds = false;
    Stats first{}, second{};
    QImage images[2];
    std::string error;
};
void render_views(void *opaque, uint32_t, uint32_t)
{
    auto &job = *static_cast<RenderJob *>(opaque);
    if (!job.pending.exchange(false)) return;
    try {
        for (int view = 0; view < 2; ++view) {
            gs_texrender_t *target = gs_texrender_create(GS_BGRA, GS_ZS_NONE);
            gs_viewport_push(); gs_projection_push(); gs_blend_state_push(); gs_matrix_push();
            require(target && gs_texrender_begin(target, width, height), "view target failed");
            gs_matrix_identity();
            gs_ortho(0, float(width), 0, float(height), -100, 100);
            gs_enable_depth_test(false); gs_enable_color(true, true, true, true);
            vec4 clear;
            const float background = job.different_backgrounds ? float(view) : 0.0f;
            vec4_set(&clear, background, background, background,
                     job.different_backgrounds ? 1.0f : 0.0f);
            gs_clear(GS_CLEAR_COLOR, &clear, 1, 0);
            obs_source_video_render(job.source);
            gs_texrender_end(target);
            gs_stagesurf_t *stage = gs_stagesurface_create(width, height, GS_BGRA);
            gs_stage_texture(stage, gs_texrender_get_texture(target));
            uint8_t *pixels = nullptr; uint32_t stride = 0;
            require(gs_stagesurface_map(stage, &pixels, &stride), "readback failed");
            job.images[view] = QImage(pixels, width, height, stride,
                                      QImage::Format_ARGB32_Premultiplied).copy();
            gs_stagesurface_unmap(stage); gs_stagesurface_destroy(stage);
            gs_texrender_destroy(target);
            gs_matrix_pop(); gs_blend_state_pop(); gs_projection_pop(); gs_viewport_pop();
            (view == 0 ? job.first : job.second) = stats(job.source);
        }
    } catch (const std::exception &e) { job.error = e.what(); }
    job.done.store(true, std::memory_order_release);
}
void capture_views(QApplication &app, RenderJob &job, obs_source_t *source, bool backdrop = false)
{
    job.source = source; job.different_backgrounds = backdrop; job.error.clear();
    job.done.store(false); job.pending.store(true);
    for (int i = 0; i < 500 && !job.done.load(std::memory_order_acquire); ++i) pump(app, 10);
    require(job.done.load(), "render callback timed out");
    require(job.error.empty(), job.error.c_str());
}
void run_views(QApplication &app, RenderJob &job, obs_source_t *source, bool backdrop = false)
{
    capture_views(app, job, source, backdrop);
    const auto pixel = job.images[0].pixelColor(48, 72);
    require(pixel.alpha() > 0, "test source did not render visible pixels");
    if (backdrop) {
        require(job.second.compositions == job.first.compositions + 1,
                "backdrop-dependent frame was incorrectly reused");
        require(job.second.reused == job.first.reused, "backdrop reused final frame");
        require(job.images[0].pixelColor(48, 72) != job.images[1].pixelColor(48, 72),
                "different backdrops produced the same multiplied pixel");
    } else {
        require(job.second.compositions == job.first.compositions,
                "second view recomposed the same video frame");
        require(job.second.reused == job.first.reused + 1, "second view was not reused");
        require(job.images[0] == job.images[1], "views differ within the same frame");
    }
    require(job.second.captures == job.first.captures, "second view recaptured mask scenes");
}
obs_source_t *make_source(const QString &project, const char *id, const char *name,
                          bool move_with_mask = true)
{
    obs_data_t *settings = obs_data_create();
    obs_data_set_string(settings, "project_path", project.toUtf8().constData());
    obs_data_set_string(settings, "title_id", id);
    for (int i = 0; i < 3; ++i) {
        const QByteArray prefix = "scene_mask_" + (QByteArray("mask-") + QByteArray::number(i))
            .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) + "_";
        obs_data_set_string(settings, (prefix + "scene").constData(), "Live input");
        obs_data_set_bool(settings, (prefix + "move_with_mask").constData(), move_with_mask || i != 2);
    }
    auto *source = obs_source_create("flux_motion_source", name, settings, nullptr);
    obs_data_release(settings);
    require(source, "cannot create Flux source");
    obs_source_inc_showing(source); obs_source_inc_active(source);
    obs_source_media_restart(source);
    return source;
}
void remove_source(obs_source_t *source)
{
    obs_source_dec_active(source); obs_source_dec_showing(source);
    obs_source_remove(source); obs_source_release(source);
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("Flux frame reuse test");
    if (argc != 4 && argc != 6) return 77;
    const bool benchmark = argc == 6;
#ifdef _WIN32
    const std::wstring plugin_bin = QFileInfo(QString::fromUtf8(argv[1])).absolutePath().toStdWString();
    const std::wstring obs_bin = (QString::fromUtf8(argv[3]) + "/bin/64bit").toStdWString();
    AddDllDirectory(plugin_bin.c_str());
    AddDllDirectory(obs_bin.c_str());
#endif
    QTemporaryDir config;
    const QByteArray config_path = config.path().toUtf8();
    if (!obs_startup("en-US", config_path.constData(), nullptr)) return 77;
    const QString obs_root = QString::fromUtf8(argv[3]);
    const QByteArray data_path = (obs_root + "/data/libobs").toUtf8();
    obs_add_data_path(data_path.constData());
    obs_audio_info audio{}; audio.samples_per_sec = 48000; audio.speakers = SPEAKERS_STEREO;
    obs_reset_audio(&audio);
    obs_video_info video{};
    const QByteArray graphics = (obs_root + "/bin/64bit/libobs-d3d11.dll").toUtf8();
    video.graphics_module = graphics.constData(); video.fps_num = 25; video.fps_den = 1;
    video.base_width = video.output_width = benchmark ? 1920 : width;
    video.base_height = video.output_height = benchmark ? 1080 : height;
    video.output_format = VIDEO_FORMAT_NV12; video.colorspace = VIDEO_CS_709;
    video.range = VIDEO_RANGE_PARTIAL; video.scale_type = OBS_SCALE_BICUBIC;
    const QString cwd = QDir::currentPath(); QDir::setCurrent(QString::fromUtf8(data_path));
    const int reset = obs_reset_video(&video); QDir::setCurrent(cwd);
    if (reset != OBS_VIDEO_SUCCESS) { obs_shutdown(); return 77; }
    int result = 0;
    RenderJob job;
    bool callback_registered = false;
    std::vector<obs_source_t *> graphics_sources;
    obs_scene_t *input = nullptr;
    obs_source_t *fill = nullptr;
    try {
        obs_module_t *module = nullptr;
        require(obs_open_module(&module, argv[1], argv[2]) == MODULE_SUCCESS &&
                obs_init_module(module), "cannot load Flux plugin");
        if (benchmark) {
            auto *source = make_source(QString::fromUtf8(argv[4]), argv[5], "JnS performance test");
            obs_set_output_source(0, source);
            pump(app, 4000);
            const uint32_t first_frames = obs_get_total_frames(), first_skipped = obs_get_lagged_frames();
            std::vector<double> costs;
            for (int i=0; i<30; ++i) {
                pump(app, 200);
                costs.push_back(double(obs_get_average_frame_time_ns())/1000000.0);
            }
            const double mean = std::accumulate(costs.begin(),costs.end(),0.0)/costs.size();
            std::sort(costs.begin(),costs.end());
            std::printf("PERFORMANCE mean_frame_ms=%.4f median_ms=%.4f p95_ms=%.4f fps=%.3f frames=%u skipped=%u\n",
                mean, costs[costs.size()/2], costs[size_t(costs.size()*.95)],
                obs_get_active_fps(), obs_get_total_frames()-first_frames, obs_get_lagged_frames()-first_skipped);
            obs_set_output_source(0,nullptr); remove_source(source);
            obs_wait_for_destroy_queue(); obs_shutdown();
            return 0;
        }
        obs_source_info solid{}; solid.id = "frame_reuse_live_input";
        solid.type = OBS_SOURCE_TYPE_INPUT;
        solid.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
        solid.get_name = [](void *) { return "Live input"; };
        solid.create = [](obs_data_t *, obs_source_t *s) -> void * { return s; };
        solid.destroy = [](void *) {};
        solid.get_width = [](void *) { return width; };
        solid.get_height = [](void *) { return height; };
        solid.video_render = [](void *, gs_effect_t *) {
            auto *effect = obs_get_base_effect(OBS_EFFECT_SOLID);
            const float red = 0.1f + float((obs_get_video_frame_time() / 40000000) % 13) / 16.0f;
            vec4 color; vec4_set(&color, red, 0.5f, 0.8f, 1.0f);
            gs_effect_set_vec4(gs_effect_get_param_by_name(effect, "color"), &color);
            while (gs_effect_loop(effect, "Solid")) gs_draw_sprite(nullptr, 0, width, height);
        };
        obs_register_source(&solid);
        input = obs_scene_create("Live input");
        fill = obs_source_create("frame_reuse_live_input", "Live color", nullptr, nullptr);
        obs_scene_add(input, fill);
        const QString project = write_project(config.path());
        obs_add_main_render_callback(render_views, &job);
        callback_registered = true;
        for (const char *id : {"plain", "masks", "backdrop"}) {
            auto *source = make_source(project, id, id);
            graphics_sources.push_back(source);
            obs_set_output_source(0, source);
            pump(app, 1600); obs_source_media_play_pause(source, true); pump(app, 200);
            run_views(app, job, source, std::string(id) == "backdrop");
            if (std::string(id) == "masks") {
                const Stats before = stats(source);
                const QImage held = job.images[0];
                bool changed = false;
                for (int i = 0; i < 6; ++i) {
                    pump(app, 50); run_views(app, job, source);
                    changed = changed || held != job.images[0];
                }
                const Stats after = stats(source);
                require(after.captures > before.captures, "held title froze live mask content");
                require(after.mattes == before.mattes, "static mattes rerasterized between frames");
                require(changed, "live input pixels did not advance while title was held");
                auto *duplicate = make_source(project, "masks", "Independent duplicate", false);
                graphics_sources.push_back(duplicate);
                obs_set_output_source(0, duplicate);
                pump(app, 1000);
                run_views(app, job, duplicate);
                obs_source_media_stop(duplicate); pump(app, 100);
                obs_set_output_source(0, source);
                run_views(app, job, source);
                remove_source(duplicate);
                graphics_sources.pop_back();
                const QByteArray prefix = "scene_mask_" + QByteArray("mask-0").toBase64(
                    QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
                const auto place = [&](bool within_bounds, double x) {
                    auto *settings = obs_source_get_settings(source);
                    obs_data_set_bool(settings, "scene_masks_clip_to_bounds", within_bounds);
                    obs_data_set_double(settings, (prefix + "_zoom_percent").constData(), 100.0);
                    obs_data_set_double(settings, (prefix + "_x").constData(), x);
                    obs_source_update(source, settings);
                    obs_data_release(settings);
                    pump(app, 100); run_views(app, job, source);
                    settings = obs_source_get_settings(source);
                    const double stored = obs_data_get_double(settings, (prefix + "_x").constData());
                    obs_data_release(settings);
                    return stored;
                };
                /* Scenes stay within their masks unless the user says otherwise:
                 * the scene is enlarged to cover the mask, and moves only as far
                 * as it still does. */
                auto *defaults = obs_source_get_settings(source);
                const bool bounded = obs_data_get_bool(defaults, "scene_masks_clip_to_bounds");
                obs_data_release(defaults);
                require(bounded, "scenes are not kept within their masks by default");
                const double stored = place(true, 500.0);
                require(stored > 0.0 && stored < 500.0, "mask position was not limited to its bounds");
                require(job.images[0].pixelColor(20, 72).alpha() > 0 &&
                        job.images[0].pixelColor(76, 72).alpha() > 0,
                        "a scene kept within bounds left part of its mask empty");
                place(false, 0.0);
                require(job.images[0].pixelColor(20, 72).alpha() > 0,
                        "an unmoved scene does not reach the edge of its mask");
                place(false, 20.0);
                require(job.images[0].pixelColor(20, 72).alpha() == 0,
                        "mask position update was not displayed");
            }
            std::printf("PASS %s: compositions=%lld reused=%lld captures=%lld mattes=%lld\n",
                id, job.second.compositions, job.second.reused, job.second.captures, job.second.mattes);
            obs_set_output_source(0, nullptr);
            remove_source(source);
            graphics_sources.pop_back();
        }
        QImage manual_reference, rule_reference;
        for (const char *id : {"manual-reference", "rule-reference", "manual-priority", "rule-priority", "regex-priority"}) {
            auto *source = make_source(project, id, id);
            graphics_sources.push_back(source);
            obs_set_output_source(0,source);
            pump(app,700); obs_source_media_play_pause(source,true); pump(app,100);
            bool visible = false;
            for (int attempt=0; attempt<100 && !visible; ++attempt) {
                capture_views(app,job,source);
                for (int y=0; y<job.images[0].height() && !visible; ++y)
                    for (int x=0; x<job.images[0].width(); ++x)
                        if (job.images[0].pixelColor(x,y).alpha()>0) {visible=true; break;}
                if (!visible) pump(app,20);
            }
            require(visible,"text source did not publish visible glyphs");
            const QImage image=job.images[0];
            if (std::string(id)=="manual-reference") manual_reference=image;
            else if (std::string(id)=="rule-reference") {
                rule_reference=image;
                require(rule_reference != manual_reference,"text reference styles must visibly differ");
            } else {
                const QImage reference = std::string(id)=="manual-priority" ? manual_reference : rule_reference;
                if (image != reference) {
                    image.save(QString("style-%1-actual.png").arg(id));
                    reference.save(QString("style-%1-reference.png").arg(id));
                    throw std::runtime_error(std::string("plugin text styling differs from reference: ")+id);
                }
            }
            std::printf("PASS %s: Unicode glyphs, font size, color and rule priority\n",id);
            obs_set_output_source(0,nullptr); remove_source(source); graphics_sources.pop_back();
        }
        obs_remove_main_render_callback(render_views, &job);
        callback_registered = false;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what()); result = 1;
    }
    if (callback_registered) obs_remove_main_render_callback(render_views, &job);
    obs_set_output_source(0, nullptr);
    for (auto *source : graphics_sources) remove_source(source);
    obs_wait_for_destroy_queue();
    if (input) { obs_source_remove(obs_scene_get_source(input)); obs_scene_release(input); }
    if (fill) { obs_source_remove(fill); obs_source_release(fill); }
    obs_wait_for_destroy_queue(); obs_shutdown();
    return result;
}
