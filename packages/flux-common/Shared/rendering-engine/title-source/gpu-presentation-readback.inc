struct GpuEffectLayerSpace {
    QRectF bounds_uv{0.0, 0.0, 1.0, 1.0};
    QPointF origin_uv{0.0, 0.0};
    QPointF axis_x_uv{1.0, 0.0};
    QPointF axis_y_uv{0.0, 1.0};
    QPointF pixel_size{1.0, 1.0};
};

static GpuEffectLayerSpace gpu_effect_layer_space(
    const TitleGpuRenderSession *session, const Layer &layer,
    const TitleGpuRenderSession::LayerRaster *entry,
    uint32_t texture_width, uint32_t texture_height)
{
    GpuEffectLayerSpace space;
    if (texture_width == 0 || texture_height == 0)
        return space;

    if (entry && entry->logical_width > 0.0 && entry->logical_height > 0.0 &&
        entry->layer_box_rect.isValid()) {
        const QRectF rect(entry->layer_box_rect.x() / entry->logical_width,
                          entry->layer_box_rect.y() / entry->logical_height,
                          entry->layer_box_rect.width() / entry->logical_width,
                          entry->layer_box_rect.height() / entry->logical_height);
        space.bounds_uv = rect;
        space.origin_uv = rect.topLeft();
        space.axis_x_uv = QPointF(rect.width(), 0.0);
        space.axis_y_uv = QPointF(0.0, rect.height());
        space.pixel_size = QPointF(
            std::max(1.0, std::abs(rect.width()) * texture_width),
            std::max(1.0, std::abs(rect.height()) * texture_height));
        return space;
    }

    if (!session || !session->has_title)
        return space;

    const double resolved_time = gpu_layer_render_time(
        session->title, layer, session->time);
    const double local_time = std::max(0.0, resolved_time - layer.in_time);
    const double box_width = std::max(0.0001, eval_box_width(layer, local_time));
    const double box_height = std::max(0.0001, eval_box_height(layer, local_time));
    const QPointF local_origin(-eval_origin_x(layer, local_time) * box_width,
                               -eval_origin_y(layer, local_time) * box_height);
    const QTransform world = layer_world_transform_qt(
        session->title, layer, session->time);
    const double frame_scale_x = gpu_session_render_scale_x(session);
    const double frame_scale_y = gpu_session_render_scale_y(session);
    auto to_uv = [&](const QPointF &canvas_point) {
        return QPointF(canvas_point.x() * frame_scale_x / texture_width,
                       canvas_point.y() * frame_scale_y / texture_height);
    };
    const QPointF origin = to_uv(world.map(local_origin));
    const QPointF x_end = to_uv(world.map(local_origin + QPointF(box_width, 0.0)));
    const QPointF y_end = to_uv(world.map(local_origin + QPointF(0.0, box_height)));
    const QPointF axis_x = x_end - origin;
    const QPointF axis_y = y_end - origin;
    const QPointF opposite = origin + axis_x + axis_y;
    const double min_x = std::min({origin.x(), x_end.x(), y_end.x(), opposite.x()});
    const double min_y = std::min({origin.y(), x_end.y(), y_end.y(), opposite.y()});
    const double max_x = std::max({origin.x(), x_end.x(), y_end.x(), opposite.x()});
    const double max_y = std::max({origin.y(), x_end.y(), y_end.y(), opposite.y()});
    space.bounds_uv = QRectF(min_x, min_y,
                             std::max(0.000001, max_x - min_x),
                             std::max(0.000001, max_y - min_y));
    space.origin_uv = origin;
    space.axis_x_uv = axis_x;
    space.axis_y_uv = axis_y;
    space.pixel_size = QPointF(
        std::max(1.0, std::hypot(axis_x.x() * texture_width,
                                 axis_x.y() * texture_height)),
        std::max(1.0, std::hypot(axis_y.x() * texture_width,
                                 axis_y.y() * texture_height)));
    return space;
}

static QRectF gpu_effect_layer_uv_rect(
    const TitleGpuRenderSession *session, const Layer &layer,
    const TitleGpuRenderSession::LayerRaster *entry,
    uint32_t texture_width, uint32_t texture_height)
{
    return gpu_effect_layer_space(session, layer, entry,
                                  texture_width, texture_height).bounds_uv;
}

bool title_layer_effect_space(const Title &title, const std::string &layer_id,
                              double time, QPointF *origin, QPointF *axis_x,
                              QPointF *axis_y)
{
    for (const auto &layer : title.layers) {
        if (!layer || layer->id != layer_id || title.width <= 0 || title.height <= 0)
            continue;
        const double local_time = std::max(
            0.0, gpu_layer_render_time(title, *layer, time) - layer->in_time);
        const double width = std::max(0.0001, eval_box_width(*layer, local_time));
        const double height = std::max(0.0001, eval_box_height(*layer, local_time));
        const QPointF corner(-eval_origin_x(*layer, local_time) * width,
                             -eval_origin_y(*layer, local_time) * height);
        const QTransform world = layer_world_transform_qt(title, *layer, time);
        const auto normalised = [&title](const QPointF &point) {
            return QPointF(point.x() / title.width, point.y() / title.height);
        };
        *origin = normalised(world.map(corner));
        *axis_x = normalised(world.map(corner + QPointF(width, 0.0))) - *origin;
        *axis_y = normalised(world.map(corner + QPointF(0.0, height))) - *origin;
        return true;
    }
    return false;
}

static void set_gpu_layer_space_params(
    gs_effect_t *effect, const TitleGpuRenderSession *session,
    const Layer &layer, const TitleGpuRenderSession::LayerRaster *entry,
    uint32_t texture_width, uint32_t texture_height)
{
    if (!effect || texture_width == 0 || texture_height == 0)
        return;
    const GpuEffectLayerSpace space = gpu_effect_layer_space(
        session, layer, entry, texture_width, texture_height);
    set_effect_vec4_param(effect, "layerUvRect",
                          static_cast<float>(space.bounds_uv.x()),
                          static_cast<float>(space.bounds_uv.y()),
                          static_cast<float>(std::max(space.bounds_uv.width(), 0.000001)),
                          static_cast<float>(std::max(space.bounds_uv.height(), 0.000001)));
    set_effect_vec2_param(effect, "layerUvOrigin",
                          static_cast<float>(space.origin_uv.x()),
                          static_cast<float>(space.origin_uv.y()));
    set_effect_vec2_param(effect, "layerUvAxisX",
                          static_cast<float>(space.axis_x_uv.x()),
                          static_cast<float>(space.axis_x_uv.y()));
    set_effect_vec2_param(effect, "layerUvAxisY",
                          static_cast<float>(space.axis_y_uv.x()),
                          static_cast<float>(space.axis_y_uv.y()));
    set_effect_vec2_param(effect, "layerPixelSize",
                          static_cast<float>(space.pixel_size.x()),
                          static_cast<float>(space.pixel_size.y()));
}

static void set_gpu_background_geometry_params(
    gs_effect_t *effect, const TitleGpuRenderSession *session,
    const ResolvedLayerEffect &resolved, const Layer &layer,
    double title_time, const TitleGpuRenderSession::LayerRaster *entry,
    uint32_t texture_width, uint32_t texture_height)
{
    if (!effect || texture_width == 0 || texture_height == 0)
        return;
    const GpuEffectLayerSpace space = gpu_effect_layer_space(
        session, layer, entry, texture_width, texture_height);
    const double resolved_time = session
        ? gpu_layer_render_time(session->title, layer, session->time)
        : title_time;
    const double local_time = std::max(0.0, resolved_time - layer.in_time);
    const double base_width = entry && entry->base_box_width > 0.0001
        ? entry->base_box_width
        : std::max(0.0001, eval_box_width(layer, local_time));
    const double base_height = entry && entry->base_box_height > 0.0001
        ? entry->base_box_height
        : std::max(0.0001, eval_box_height(layer, local_time));
    const double pixel_width = std::max(1.0, space.pixel_size.x());
    const double pixel_height = std::max(1.0, space.pixel_size.y());
    const double scale_x = pixel_width / base_width;
    const double scale_y = pixel_height / base_height;

    /* Geometry is expressed relative to the layer box rather than the backing
     * surface. That keeps Background Color attached to translated/rotated
     * layers and groups and prevents a later shadow/glow pass from turning the
     * background into a full-canvas rectangle. */
    const double x = -resolved.effect_padding_left * scale_x;
    const double y = -resolved.effect_padding_top * scale_y;
    const double w = std::max(0.0, pixel_width +
        resolved.effect_padding_left * scale_x +
        resolved.effect_padding_right * scale_x);
    const double h = std::max(0.0, pixel_height +
        resolved.effect_padding_top * scale_y +
        resolved.effect_padding_bottom * scale_y);
    set_effect_vec4_param(effect, "backgroundRect",
        static_cast<float>(x), static_cast<float>(y),
        static_cast<float>(w), static_cast<float>(h));
    set_effect_vec2_param(effect, "textureSize",
                          static_cast<float>(pixel_width),
                          static_cast<float>(pixel_height));
    const float geometry_scale = static_cast<float>(
        std::max(0.0001, std::min(std::abs(scale_x), std::abs(scale_y))));
    set_effect_vec4_param(effect, "cornerRadii",
                          resolved.effect_corner_radius_tl * geometry_scale,
                          resolved.effect_corner_radius_tr * geometry_scale,
                          resolved.effect_corner_radius_br * geometry_scale,
                          resolved.effect_corner_radius_bl * geometry_scale);
    set_effect_int_param(effect, "fillType", resolved.effect_fill_type);
    set_effect_int_param(effect, "gradientType", resolved.effect_gradient_type);
    set_effect_int_param(effect, "gradientSpread", resolved.effect_gradient_spread);
    set_effect_color_param(effect, "gradientStartColor", resolved.effect_gradient_start_color);
    set_effect_color_param(effect, "gradientEndColor", resolved.effect_gradient_end_color);
    set_effect_float_param(effect, "gradientStartPos", resolved.effect_gradient_start_pos);
    set_effect_float_param(effect, "gradientEndPos", resolved.effect_gradient_end_pos);
    set_effect_float_param(effect, "gradientStartOpacity", resolved.effect_gradient_start_opacity);
    set_effect_float_param(effect, "gradientEndOpacity", resolved.effect_gradient_end_opacity);
    set_effect_float_param(effect, "gradientOpacity", resolved.effect_gradient_opacity);
    set_effect_float_param(effect, "gradientAngle", resolved.effect_gradient_angle);
    set_effect_vec2_param(effect, "gradientCenter", resolved.effect_gradient_center_x,
                          resolved.effect_gradient_center_y);
    set_effect_vec2_param(effect, "gradientFocal", resolved.effect_gradient_focal_x,
                          resolved.effect_gradient_focal_y);
    set_effect_float_param(effect, "gradientScale", resolved.effect_gradient_scale);
    /* Uniforms persist on the shared shader, so every slot is written. */
    constexpr int kMaxExtraStops = 8;
    const std::vector<GradientStop> *stops = resolved.source
        ? &resolved.source->effect_gradient_stops : nullptr;
    const int stop_count = stops
        ? std::min<int>(kMaxExtraStops, static_cast<int>(stops->size())) : 0;
    set_effect_int_param(effect, "gradientStopCount", stop_count);
    float positions[kMaxExtraStops] = {};
    for (int i = 0; i < kMaxExtraStops; ++i) {
        uint32_t argb = 0;
        if (i < stop_count) {
            const GradientStop &stop = (*stops)[static_cast<size_t>(i)];
            argb = argb_with_multiplied_alpha(stop.color, stop.opacity);
            positions[i] = std::clamp(stop.position, 0.0f, 1.0f);
        }
        const std::string name = "gradientStopColor" + std::to_string(i);
        set_effect_color_param(effect, name.c_str(), argb);
    }
    set_effect_vec4_param(effect, "gradientStopPosA",
                          positions[0], positions[1], positions[2], positions[3]);
    set_effect_vec4_param(effect, "gradientStopPosB",
                          positions[4], positions[5], positions[6], positions[7]);
    set_effect_color_param(effect, "strokeColor", resolved.effect_stroke_color);
    set_effect_float_param(effect, "strokeWidth",
                           resolved.effect_stroke_width * geometry_scale);
    set_effect_float_param(effect, "strokeOpacity", resolved.effect_stroke_opacity);

    /* Stroke gradient; every slot is written because uniforms persist. */
    const EffectStrokeGradient fallback_gradient;
    const bool stroke_gradient = resolved.source &&
                                 resolved.source->effect_stroke_fill_type == 1;
    const EffectStrokeGradient &sg = resolved.source
        ? resolved.source->effect_stroke_gradient : fallback_gradient;
    set_effect_int_param(effect, "strokeFillType", stroke_gradient ? 1 : 0);
    set_effect_int_param(effect, "strokeGradientType", sg.effect_gradient_type);
    set_effect_int_param(effect, "strokeGradientSpread", sg.effect_gradient_spread);
    set_effect_color_param(effect, "strokeGradientStartColor", sg.effect_gradient_start_color);
    set_effect_color_param(effect, "strokeGradientEndColor", sg.effect_gradient_end_color);
    set_effect_float_param(effect, "strokeGradientStartPos", sg.effect_gradient_start_pos);
    set_effect_float_param(effect, "strokeGradientEndPos", sg.effect_gradient_end_pos);
    set_effect_float_param(effect, "strokeGradientStartOpacity", sg.effect_gradient_start_opacity);
    set_effect_float_param(effect, "strokeGradientEndOpacity", sg.effect_gradient_end_opacity);
    set_effect_float_param(effect, "strokeGradientOpacity", sg.effect_gradient_opacity);
    set_effect_float_param(effect, "strokeGradientAngle", sg.effect_gradient_angle);
    set_effect_vec2_param(effect, "strokeGradientCenter", sg.effect_gradient_center_x,
                          sg.effect_gradient_center_y);
    set_effect_vec2_param(effect, "strokeGradientFocal", sg.effect_gradient_focal_x,
                          sg.effect_gradient_focal_y);
    set_effect_float_param(effect, "strokeGradientScale", sg.effect_gradient_scale);
    const int stroke_stop_count = std::min<int>(kMaxExtraStops, static_cast<int>(sg.effect_gradient_stops.size()));
    set_effect_int_param(effect, "strokeGradientStopCount", stroke_stop_count);
    float stroke_positions[kMaxExtraStops] = {};
    for (int i = 0; i < kMaxExtraStops; ++i) {
        uint32_t argb = 0;
        if (i < stroke_stop_count) {
            const GradientStop &stop = sg.effect_gradient_stops[static_cast<size_t>(i)];
            argb = argb_with_multiplied_alpha(stop.color, stop.opacity);
            stroke_positions[i] = std::clamp(stop.position, 0.0f, 1.0f);
        }
        const std::string name = "strokeGradientStopColor" + std::to_string(i);
        set_effect_color_param(effect, name.c_str(), argb);
    }
    set_effect_vec4_param(effect, "strokeGradientStopPosA",
                          stroke_positions[0], stroke_positions[1], stroke_positions[2], stroke_positions[3]);
    set_effect_vec4_param(effect, "strokeGradientStopPosB",
                          stroke_positions[4], stroke_positions[5], stroke_positions[6], stroke_positions[7]);
}

enum class GpuMaskGraphPurpose {
    MatteArtwork,
    ClippingShape,
    EffectSource,
};

static gs_texture_t *render_gpu_mask_graph_texture(
    TitleGpuRenderSession *session, const Title &title, const Layer &layer,
    double title_time, const std::string &raster_id,
    const std::string &compositor_group_id,
    GpuMaskGraphPurpose purpose = GpuMaskGraphPurpose::MatteArtwork);

static bool gpu_effect_is_provable_noop(const ResolvedLayerEffect &effect)
{
    /* Called only for built-in semantics. Custom extension shaders own their
     * parameter interpretation and are excluded by append_resolved_effect(). */
    constexpr float kEpsilon = 0.0001f;
    const auto color_alpha = [](std::uint32_t argb) {
        return static_cast<float>((argb >> 24) & 0xFFu) / 255.0f;
    };
    if (!effect.enabled)
        return true;
    /* An unchanged copy still changes the layer once it is blended back. */
    if (effect.blend_mode != EffectBlendMode::Normal &&
        (effect.type == LayerEffectType::BrightnessContrast ||
         effect.type == LayerEffectType::Saturation))
        return false;

    switch (effect.type) {
    case LayerEffectType::BackgroundColor:
        return effect.effect_opacity <= kEpsilon &&
               (effect.effect_stroke_width <= kEpsilon ||
                effect.effect_stroke_opacity <= kEpsilon ||
                (color_alpha(effect.effect_stroke_color) <= kEpsilon &&
                 !(effect.source && effect.source->effect_stroke_fill_type == 1)));
    case LayerEffectType::Outline:
        /* The current Outline shader intentionally clamps zero width to a
         * one-pixel sample radius, so width==0 is not an identity state. */
        return effect.effect_opacity <= kEpsilon ||
               color_alpha(effect.effect_color) <= kEpsilon;
    case LayerEffectType::DropShadow:
    case LayerEffectType::LongShadow:
    case LayerEffectType::Glow:
    case LayerEffectType::InnerGlow:
    case LayerEffectType::InnerShadow:
    case LayerEffectType::Bloom:
    case LayerEffectType::Halation:
    case LayerEffectType::ColorOverlay:
        return effect.effect_opacity <= kEpsilon ||
               color_alpha(effect.effect_color) <= kEpsilon;
    case LayerEffectType::Glare:
        /* Glare uses the RGB tint but not effectColor.a. Its true identity
         * controls are opacity, amount and intensity/falloff. */
        return effect.effect_opacity <= kEpsilon ||
               std::abs(effect.effect_amount) <= kEpsilon ||
               effect.effect_falloff <= kEpsilon;
    case LayerEffectType::Blur:
        return effect.effect_opacity <= kEpsilon ||
               effect.effect_size <= 0.01f;
    case LayerEffectType::BrightnessContrast:
        return std::abs(effect.brightness) <= kEpsilon &&
               std::abs(effect.contrast - 1.0f) <= kEpsilon;
    case LayerEffectType::Saturation:
        return std::abs(effect.saturation - 1.0f) <= kEpsilon;
    case LayerEffectType::Sharpen:
    case LayerEffectType::UnsharpMask:
    case LayerEffectType::Clarity:
    case LayerEffectType::BilateralSharpen:
    case LayerEffectType::Noise:
    case LayerEffectType::Grain:
    case LayerEffectType::RoughenEdges:
    case LayerEffectType::LensFlare:
    case LayerEffectType::Vignette:
    case LayerEffectType::ChromaticAberration:
    case LayerEffectType::Ripple:
    case LayerEffectType::WaveWarp:
    case LayerEffectType::Scanlines:
        return std::abs(effect.effect_amount) <= kEpsilon ||
               effect.effect_opacity <= kEpsilon;
    case LayerEffectType::DirectionalBlur:
    case LayerEffectType::RadialBlur:
        return effect.effect_size <= kEpsilon ||
               effect.effect_opacity <= kEpsilon;
    case LayerEffectType::ZoomBlur:
        /* The existing nine-tap kernel sums to 0.92 at zero radius. Preserve
         * that authored result instead of treating zero radius as identity. */
        return effect.effect_opacity <= kEpsilon;
    case LayerEffectType::DisplacementMap:
        return std::abs(effect.effect_amount) <= kEpsilon &&
               std::abs(effect.effect_distance) <= kEpsilon;
    case LayerEffectType::LightWrap:
        return effect.effect_amount <= kEpsilon ||
               effect.effect_opacity <= kEpsilon;
    default:
        return false;
    }
}

/* Four-colour gradient keeps its mode among its own parameters. */
static bool uses_effect_blend_mode(LayerEffectType type)
{
    return type != LayerEffectType::FourColorGradient &&
           effect_blend_support(type) != EffectBlendSupport::None;
}

/* ── Lens flare sources and occlusion ───────────────────────────────── */

static bool gpu_flare_occluder_type(LayerType type)
{
    return type != LayerType::Light && type != LayerType::Audio &&
           type != LayerType::Adjustment && type != LayerType::Empty &&
           type != LayerType::TransitionInput;
}

static bool hardware_depth_candidate_for_gpu_session(
    const TitleGpuRenderSession *session, const Title &title,
    const Layer &layer, double title_time);

/* A flare that objects can hide is drawn over the whole frame: the object
 * covers the light, never the lens artefacts, and only dims them. */
static bool gpu_flare_on_top(const LayerEffect &effect)
{
    if (effect.type != LayerEffectType::LensFlare)
        return false;
    const fxm::flare::SourceLink link = fxm::flare::effect_source(effect);
    return link.occlusion &&
           (link.layer_order || link.mode != fxm::flare::SourceMode::Manual);
}

static int gpu_flare_stack_index(const Title &title, const std::string &id)
{
    for (std::size_t i = 0; i < title.layers.size(); ++i)
        if (title.layers[i] && title.layers[i]->id == id)
            return static_cast<int>(i);
    return -1;
}

/* Whether a flare's output changes with other layers, the camera or the
 * lights, so the layer's effect output cannot be cached by its own state. */
static bool gpu_flare_depends_on_scene(const Title &title, const Layer &carrier,
                                       const LayerEffect &effect)
{
    if (effect.type != LayerEffectType::LensFlare)
        return false;
    const fxm::flare::SourceLink link = fxm::flare::effect_source(effect);
    /* Drawn over the frame: the overlay is recorded each time the stack runs. */
    if (link.mode != fxm::flare::SourceMode::Manual || gpu_flare_on_top(effect))
        return true;
    if (!link.occlusion || !link.layer_order)
        return false;
    /* A flare on the layer: only layers stacked above it can cover it. */
    const int carrier_index = gpu_flare_stack_index(title, carrier.id);
    for (std::size_t i = static_cast<std::size_t>(std::max(0, carrier_index + 1));
         i < title.layers.size(); ++i)
        if (title.layers[i] && gpu_flare_occluder_type(title.layers[i]->type))
            return true;
    return false;
}

static void record_gpu_flare_overlay(TitleGpuRenderSession *session, const Layer &carrier,
                                     const ResolvedLayerEffect &resolved)
{
    if (!session || !session->has_title || !resolved.source)
        return;
    const Title &title = session->title;
    const double scene_time = session->time;
    const double layer_time = std::max(
        0.0, gpu_layer_render_time(title, carrier, scene_time) - carrier.in_time);
    const double box_width = std::max(0.0001, eval_box_width(carrier, layer_time));
    const double box_height = std::max(0.0001, eval_box_height(carrier, layer_time));
    const QPointF box_origin(-eval_origin_x(carrier, layer_time) * box_width,
                             -eval_origin_y(carrier, layer_time) * box_height);
    const QTransform world = layer_world_transform_qt(title, carrier, scene_time);
    TitleGpuRenderSession::FlareOverlay overlay;
    overlay.layer_id = carrier.id;
    overlay.effect = resolved.source;
    overlay.light = world.map(box_origin + QPointF(resolved.effect_center_x * box_width,
                                                   resolved.effect_center_y * box_height));
    overlay.middle = world.map(box_origin + QPointF(box_width * 0.5, box_height * 0.5));
    const QRectF on_canvas = world.mapRect(QRectF(box_origin, QSizeF(box_width, box_height)));
    overlay.frame_width = std::max(1.0, std::max(on_canvas.width(),
                                                 on_canvas.height() * 16.0 / 9.0));
    overlay.rotation = std::atan2(world.m12(), world.m11());
    for (TitleGpuRenderSession::FlareOverlay &existing : session->flare_overlays) {
        if (existing.layer_id == overlay.layer_id && existing.effect == overlay.effect) {
            existing = overlay;
            return;
        }
    }
    session->flare_overlays.push_back(overlay);
}

/* Places the sources of a flare and measures how much of each one the layers
 * in front of it cover. Layers in 3D are in front when they cross the line
 * from the camera to the light before the light; other layers when they are
 * stacked above the light (scene lights) or above the flare's own layer. The
 * coverage is the silhouette of each such layer over the emitter's disc, so
 * a light slides behind an edge smoothly and semi-transparent layers dim it
 * partly. The result stays on the GPU: one texel of the visibility strip per
 * source, read by every object of that source's flare. */
/* Where a flare's lights are on the canvas and the radius of each one's hot
 * core: the small saturated disc at the light, which is what an object in
 * front covers. The rest of the flare is lens light and only dims with it. */
static void place_gpu_flare_sources(const TitleGpuRenderSession *session, const Layer &carrier,
                                    const LayerEffect &config,
                                    const ResolvedLayerEffect &resolved,
                                    std::vector<fxm::flare::SceneSource> &sources)
{
    sources.clear();
    if (!session || !session->has_title)
        return;
    const Title &title = session->title;
    if (title.width <= 0 || title.height <= 0)
        return;
    namespace t3 = fxm::transform3d;
    const fxm::flare::SourceLink link = fxm::flare::effect_source(config);
    const double scene_time = session->time;
    const int carrier_index = gpu_flare_stack_index(title, carrier.id);
    const double effect_scale = std::max(0.05f, resolved.effect_scale);

    if (link.mode == fxm::flare::SourceMode::Manual) {
        const double layer_time = std::max(
            0.0, gpu_layer_render_time(title, carrier, scene_time) - carrier.in_time);
        const double box_width = std::max(0.0001, eval_box_width(carrier, layer_time));
        const double box_height = std::max(0.0001, eval_box_height(carrier, layer_time));
        const QPointF box_origin(-eval_origin_x(carrier, layer_time) * box_width,
                                 -eval_origin_y(carrier, layer_time) * box_height);
        fxm::flare::SceneSource source;
        source.canvas = layer_world_transform_qt(title, carrier, scene_time).map(
            box_origin + QPointF(resolved.effect_center_x * box_width,
                                 resolved.effect_center_y * box_height));
        source.radius = std::max(2.0, title.width * 0.006 * effect_scale);
        source.layer_index = carrier_index;
        sources.push_back(source);
    } else {
        const QVector3D point(static_cast<float>(resolved.effect_center_x * title.width),
                              static_cast<float>(resolved.effect_center_y * title.height),
                              resolved.effect_distance);
        sources = fxm::flare::scene_sources(
            title, scene_time, link, point, [&title, scene_time](const Layer &light_layer) {
                return gpu_layer_chain_visible(title, light_layer, scene_time);
            });
        if (sources.size() > 16)
            sources.resize(16);
        for (fxm::flare::SceneSource &source : sources) {
            if (source.layer_index < 0)
                source.layer_index = carrier_index;
            if (link.mode == fxm::flare::SourceMode::Point3D)
                source.radius *= effect_scale;
        }
    }
    /* The hot core on the canvas: the frame width the flare is drawn with
     * (the carrier's picture), the effect scale and the light's size. */
    {
        const double layer_time = std::max(
            0.0, gpu_layer_render_time(title, carrier, scene_time) - carrier.in_time);
        const double box_width = std::max(0.0001, eval_box_width(carrier, layer_time));
        const double box_height = std::max(0.0001, eval_box_height(carrier, layer_time));
        const QRectF box(-eval_origin_x(carrier, layer_time) * box_width,
                         -eval_origin_y(carrier, layer_time) * box_height,
                         box_width, box_height);
        const QRectF on_canvas =
            layer_world_transform_qt(title, carrier, scene_time).mapRect(box);
        const double frame_width = std::max(
            1.0, std::max(on_canvas.width(), on_canvas.height() * 16.0 / 9.0));
        const fxm::flare::Definition definition = fxm::flare::effect_definition(config);
        const double core = fxm::flare::glow_core_radius(definition) * frame_width * effect_scale;
        const double glow = fxm::flare::background_glow_extent(definition) * frame_width * effect_scale;
        for (fxm::flare::SceneSource &source : sources) {
            const bool manual = link.mode == fxm::flare::SourceMode::Manual;
            const double light_scale = manual
                ? 1.0 : std::max(0.05, source.depth_scale * source.size);
            source.radius = std::max(1.5, core * light_scale);
            /* The background glow keeps its size; only distance scales it. */
            source.glow_radius = glow * (manual ? 1.0 : std::max(0.05, source.depth_scale));
        }
    }
}

/* The target pixels the frame's flares will read from the scene depth: the
 * hot cores of every flare 3D objects can occlude, with room for a light
 * that moves before the next depth is drawn. Empty when there is none. */
static QRect gpu_flare_depth_region(const TitleGpuRenderSession *session)
{
    QRect region;
    if (!session || !session->has_title || session->title.width <= 0 ||
        session->title.height <= 0)
        return region;
    const Title &title = session->title;
    const double sx = static_cast<double>(session->width) / title.width;
    const double sy = static_cast<double>(session->height) / title.height;
    std::vector<fxm::flare::SceneSource> sources;
    for (const auto &layer : title.layers) {
        if (!layer)
            continue;
        const double local_time = std::max(
            0.0, gpu_layer_render_time(title, *layer, session->time) - layer->in_time);
        for (const LayerEffect &effect : layer->effects) {
            if (effect.type != LayerEffectType::LensFlare ||
                !eval_effect_enabled(effect, local_time))
                continue;
            const fxm::flare::SourceLink link = fxm::flare::effect_source(effect);
            if (!link.occlusion || link.mode == fxm::flare::SourceMode::Manual)
                continue;
            place_gpu_flare_sources(session, *layer, effect,
                                    resolve_gpu_layer_effect(effect, local_time), sources);
            for (const fxm::flare::SceneSource &source : sources) {
                if (!source.spatial)
                    continue;
                /* The background glow reads the depth wherever it reaches. */
                const double r = std::max(source.radius * 2.0,
                                          link.background_glow ? source.glow_radius : 0.0) + 8.0;
                region |= QRectF((source.canvas.x() - r) * sx, (source.canvas.y() - r) * sy,
                                 2.0 * r * sx, 2.0 * r * sy).toAlignedRect();
            }
        }
    }
    return region.intersected(QRect(0, 0, static_cast<int>(session->width),
                                    static_cast<int>(session->height)));
}

static void prepare_gpu_flare_sources(TitleGpuRenderSession *session, const Layer &carrier,
                                      const LayerEffect &config,
                                      const ResolvedLayerEffect &resolved, gs_effect_t *effect,
                                      double title_time,
                                      std::vector<fxm::flare::SceneSource> &sources,
                                      std::vector<int> &visibility_slots)
{
    visibility_slots.clear();
    if (session)
        session->flare_coverage_ready = false;
    place_gpu_flare_sources(session, carrier, config, resolved, sources);
    visibility_slots.assign(sources.size(), -1);
    const fxm::flare::SourceLink link = fxm::flare::effect_source(config);
    if (!session || !link.occlusion || !effect || sources.empty())
        return;
    /* Background glow: drawn over the frame with the rest of the flare, but
     * hidden pixel by pixel wherever something stands in front of the light,
     * so it glows around the objects as if behind them. */
    bool split = session->flare_overlay_active && link.background_glow;
    if (split) {
        split = false;
        for (const fxm::flare::SceneSource &source : sources)
            split = split || source.glow_radius > 0.0;
    }
    const Title &title = session->title;
    namespace t3 = fxm::transform3d;
    const double scene_time = session->time;
    const int carrier_index = gpu_flare_stack_index(title, carrier.id);

    QVector3D eye(static_cast<float>(title.width) * 0.5f,
                  static_cast<float>(title.height) * 0.5f, -1000.0f);
    t3::CameraRenderState camera;
    const bool have_camera = t3::camera_render_state(title, scene_time, camera);
    if (have_camera) {
        bool invertible = false;
        const QMatrix4x4 inverse = camera.view.inverted(&invertible);
        if (invertible)
            eye = inverse.map(QVector3D());
    }
    std::unordered_set<std::string> carrier_ancestors;
    for (const Layer *parent = find_layer_by_id(title, carrier.parent_id);
         parent && carrier_ancestors.insert(parent->id).second;
         parent = find_layer_by_id(title, parent->parent_id)) {}

    /* Each occluder multiplies one texel of the strip. Blending cannot do
     * the multiply reliably here, so the shader reads the previous strip from
     * a copy and writes previous * uncovered. */
    const auto ensure_strip = [](gs_texrender_t *&target) {
        if (!target)
            target = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        return target != nullptr;
    };
    /* mask: a silhouette (alpha), or with light_depth > 0 the scene's view
     * depth, where nearer than the light means covered. */
    const auto write_slot = [&](int slot, gs_texture_t *mask, const QPointF &centre,
                                double radius, double light_depth = 0.0) {
        if (!ensure_strip(session->flare_visibility) ||
            !ensure_strip(session->flare_visibility_copy))
            return false;
        gs_texture_t *previous = nullptr;
        if (mask) {
            gs_texture_t *strip = gs_texrender_get_texture(session->flare_visibility);
            if (!strip)
                return false;
            gs_texrender_reset(session->flare_visibility_copy);
            if (!gs_texrender_begin(session->flare_visibility_copy,
                                    fxm::flare::kVisibilitySlots, 1))
                return false;
            gs_texrender_end(session->flare_visibility_copy);
            previous = gs_texrender_get_texture(session->flare_visibility_copy);
            if (!previous)
                return false;
            gs_copy_texture(previous, strip);
        }
        gs_texrender_reset(session->flare_visibility);
        if (!gs_texrender_begin(session->flare_visibility, fxm::flare::kVisibilitySlots, 1))
            return false;
        gs_ortho(0.0f, static_cast<float>(fxm::flare::kVisibilitySlots), 0.0f, 1.0f, -100.0f, 100.0f);
        gs_blend_state_push();
        const gs_cull_mode previous_cull = gs_get_cull_mode();
        gs_set_cull_mode(GS_NEITHER);
        gs_enable_depth_test(false);
        gs_enable_blending(false);
        gs_enable_color(true, true, true, true);
        if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "image"))
            gs_effect_set_texture(p, mask);
        if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "visibilityImage"))
            gs_effect_set_texture(p, previous);
        set_effect_float_param(effect, "visibilityU",
                               (static_cast<float>(slot) + 0.5f) / fxm::flare::kVisibilitySlots);
        set_effect_float_param(effect, "occlusionInit", mask ? 0.0f : 1.0f);
        set_effect_float_param(effect, "occlusionDepth", static_cast<float>(light_depth));
        set_effect_vec2_param(effect, "occlusionCenter",
                              static_cast<float>(centre.x() / title.width),
                              static_cast<float>(centre.y() / title.height));
        set_effect_vec2_param(effect, "occlusionRadius",
                              static_cast<float>(radius / title.width),
                              static_cast<float>(radius / title.height));
        gs_matrix_push();
        gs_matrix_identity();
        gs_matrix_translate3f(static_cast<float>(slot), 0.0f, 0.0f);
        while (gs_effect_loop(effect, "Occlude"))
            gs_draw_sprite(nullptr, 0, 1, 1);
        gs_matrix_pop();
        gs_set_cull_mode(previous_cull);
        gs_blend_state_pop();
        gs_texrender_end(session->flare_visibility);
        return true;
    };

    /* Adds one cover (a silhouette, or the scene depth nearer than the light)
     * to the frame's coverage. */
    bool coverage_begun = false;
    const auto add_coverage = [&](gs_texture_t *mask, double light_depth) {
        if (!session->flare_coverage)
            session->flare_coverage = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
        if (!session->flare_coverage)
            return false;
        gs_texrender_reset(session->flare_coverage);
        if (!gs_texrender_begin(session->flare_coverage, session->width, session->height))
            return false;
        gs_ortho(0.0f, static_cast<float>(session->width), 0.0f,
                 static_cast<float>(session->height), -100.0f, 100.0f);
        gs_blend_state_push();
        const gs_cull_mode previous_cull = gs_get_cull_mode();
        gs_set_cull_mode(GS_NEITHER);
        gs_enable_depth_test(false);
        gs_enable_color(true, true, true, true);
        if (!coverage_begun) {
            vec4 clear;
            vec4_zero(&clear);
            gs_clear(GS_CLEAR_COLOR, &clear, 1.0f, 0);
            coverage_begun = true;
        }
        if (mask) {
            gs_enable_blending(true);
            gs_blend_function(GS_BLEND_ONE, GS_BLEND_ONE);
            if (gs_eparam_t *p = gs_effect_get_param_by_name(effect, "image"))
                gs_effect_set_texture(p, mask);
            set_effect_float_param(effect, "occlusionDepth", static_cast<float>(light_depth));
            while (gs_effect_loop(effect, "Coverage"))
                gs_draw_sprite(nullptr, 0, session->width, session->height);
        }
        gs_set_cull_mode(previous_cull);
        gs_blend_state_pop();
        gs_texrender_end(session->flare_coverage);
        return true;
    };
    if (split)
        session->flare_coverage_ready = add_coverage(nullptr, 0.0);
    std::unordered_set<std::string> covered_by;

    for (std::size_t s = 0; s < sources.size(); ++s) {
        const fxm::flare::SceneSource &source = sources[s];
        const QRectF disc(source.canvas - QPointF(source.radius, source.radius),
                          QSizeF(source.radius * 2.0, source.radius * 2.0));
        const double reach = split ? std::max(source.radius, source.glow_radius) : source.radius;
        const QRectF glow_disc(source.canvas - QPointF(reach, reach), QSizeF(reach * 2.0, reach * 2.0));
        QVector3D towards;
        if (source.spatial) {
            towards = source.world - eye;
            if (towards.lengthSquared() > 0.000001f)
                towards.normalize();
        }
        /* 3D layers drawn by the 3D pass occlude through its depth, pixel by
         * pixel, by their real outline and z. */
        gs_texture_t *scene_depth = nullptr;
        double light_depth = 0.0;
        if (source.spatial && have_camera && session->flare_scene_depth_valid &&
            session->flare_scene_depth_revision == session->model_revision &&
            session->flare_scene_depth) {
            const QVector4D clip = camera.projection_matrix * camera.view *
                                   QVector4D(source.world, 1.0f);
            light_depth = camera.projection == CameraProjection::Orthographic
                ? camera.near_clip + (camera.far_clip - camera.near_clip) *
                      std::clamp(clip.w() != 0.0f ? clip.z() / clip.w() : 0.0f, 0.0f, 1.0f)
                : std::abs(clip.w());
            if (std::isfinite(light_depth) && light_depth > 0.0)
                scene_depth = gs_texrender_get_texture(session->flare_scene_depth);
        }
        std::vector<const Layer *> occluders;
        std::vector<bool> over_core;
        for (std::size_t j = 0; j < title.layers.size() && occluders.size() < 8; ++j) {
            const Layer *candidate = title.layers[j].get();
            if (!candidate || candidate->id == carrier.id ||
                !gpu_flare_occluder_type(candidate->type) ||
                carrier_ancestors.count(candidate->id) ||
                !gpu_layer_chain_visible(title, *candidate, scene_time))
                continue;
            /* Children are drawn, and so tested, by their group. */
            if (const Layer *parent = find_layer_by_id(title, candidate->parent_id);
                parent && layer_type_is_container(parent->type))
                continue;
            bool in_front = false;
            if (scene_depth &&
                hardware_depth_candidate_for_gpu_session(session, title, *candidate, scene_time))
                continue;   /* already in the scene depth */
            if (source.spatial && t3::layer_or_ancestor_uses_3d(title, *candidate)) {
                const QMatrix4x4 world = t3::layer_world_matrix(title, *candidate, scene_time);
                const QVector3D on_plane = world.map(QVector3D());
                QVector3D normal = world.mapVector(QVector3D(0.0f, 0.0f, 1.0f));
                if (normal.lengthSquared() <= 0.000001f)
                    continue;
                normal.normalize();
                const double facing = QVector3D::dotProduct(normal, towards);
                if (std::abs(facing) < 0.00001)
                    continue;
                const double along = QVector3D::dotProduct(normal, on_plane - eye) / facing;
                in_front = along > 0.1 && along < source.distance - 0.5;
            } else if (link.layer_order) {
                in_front = static_cast<int>(j) > source.layer_index;
            }
            if (!in_front)
                continue;
            const double layer_time = std::max(
                0.0, gpu_layer_render_time(title, *candidate, scene_time) - candidate->in_time);
            const double w = std::max(0.0001, eval_box_width(*candidate, layer_time));
            const double h = std::max(0.0001, eval_box_height(*candidate, layer_time));
            QRectF bounds;
            bool hits_core = true;
            if (t3::projected_local_bounds(
                    title, *candidate, scene_time,
                    QRectF(-eval_origin_x(*candidate, layer_time) * w,
                           -eval_origin_y(*candidate, layer_time) * h, w, h),
                    bounds)) {
                const QRectF padded = bounds.adjusted(-bounds.width() * 0.25, -bounds.height() * 0.25,
                                                      bounds.width() * 0.25, bounds.height() * 0.25);
                if (!padded.intersects(glow_disc))
                    continue;
                hits_core = padded.intersects(disc);
            }
            occluders.push_back(candidate);
            over_core.push_back(hits_core);
        }
        if (split && session->flare_coverage_ready) {
            if (scene_depth)
                add_coverage(scene_depth, light_depth);
            for (const Layer *occluder : occluders) {
                if (!covered_by.insert(occluder->id).second)
                    continue;
                const std::string visit_key = carrier.id + "->flare->" + occluder->id;
                if (!session->source_effect_visiting.insert(visit_key).second)
                    continue;
                gs_texture_t *mask = render_gpu_mask_graph_texture(
                    session, title, *occluder, title_time, gpu_session_layer_id(*occluder),
                    occluder->parent_id, GpuMaskGraphPurpose::EffectSource);
                session->source_effect_visiting.erase(visit_key);
                if (mask)
                    add_coverage(mask, 0.0);
            }
        }
        {
            std::vector<const Layer *> core_occluders;
            for (std::size_t k = 0; k < occluders.size(); ++k)
                if (over_core[k])
                    core_occluders.push_back(occluders[k]);
            occluders.swap(core_occluders);
        }
        if (occluders.empty() && !scene_depth)
            continue;
        const int slot = session->flare_visibility_next++ % fxm::flare::kVisibilitySlots;
        if (!write_slot(slot, nullptr, source.canvas, source.radius))
            continue;
        if (scene_depth)
            write_slot(slot, scene_depth, source.canvas, source.radius, light_depth);
        for (const Layer *occluder : occluders) {
            const std::string visit_key = carrier.id + "->flare->" + occluder->id;
            if (!session->source_effect_visiting.insert(visit_key).second)
                continue;
            gs_texture_t *mask = render_gpu_mask_graph_texture(
                session, title, *occluder, title_time, gpu_session_layer_id(*occluder),
                occluder->parent_id, GpuMaskGraphPurpose::EffectSource);
            session->source_effect_visiting.erase(visit_key);
            if (mask)
                write_slot(slot, mask, source.canvas, source.radius);
        }
        visibility_slots[s] = slot;
    }
}

static gs_texture_t *apply_gpu_layer_effect_stack(TitleGpuRenderSession *session,
                                                   const Layer &layer,
                                                   double title_time,
                                                   gs_texture_t *input,
                                                   uint32_t width,
                                                   uint32_t height,
                                                   TitleGpuRenderSession::LayerRaster *cache_entry = nullptr,
                                                   bool adjustment_only = false,
                                                   gs_texture_t *composition_background = nullptr,
                                                   bool input_is_composition = false,
                                                   int execution_space_filter = -1)
{
    if (!session || !input)
        return input;
    const double local_time = std::max(0.0, title_time - layer.in_time);
    struct vec4 clear;
    vec4_zero(&clear);

    /* Effect-cache preflight: The old order resolved
     * every animated property and entered the shader registry before checking an
     * already valid static effect output. That CPU work
     * occurred on every OBS draw even though no GPU pass was required. Determine
     * cache eligibility from the authored stack first and return the resident
     * output before any shader/extension work. */
    const LayerTransitionVisualState transition = evaluate_layer_general_transitions(
        layer.transitions, layer.in_time, layer.out_time, title_time);
    const bool transition_blur_selected = !session->flare_overlay_active &&
        (execution_space_filter < 0 ||
         execution_space_filter == static_cast<int>(LayerEffectSpace::LayerSpace)) &&
        transition.active && transition.blur > 0.01;
    bool has_selected_effect = transition_blur_selected;
    bool has_source_dependency = false;
    for (const LayerEffect &effect_config : layer.effects) {
        if (!eval_effect_enabled(effect_config, local_time) ||
            effect_config.type == LayerEffectType::MotionBlur ||
            effect_config.type == LayerEffectType::TrimPaths ||
            (execution_space_filter >= 0 &&
             static_cast<int>(effect_execution_space(effect_config)) !=
                 execution_space_filter) ||
            (adjustment_only && !effect_config.affect_layers_behind) ||
            (!adjustment_only && effect_config.affect_layers_behind))
            continue;
        has_selected_effect = true;
        /* A flare that follows the camera or the lights changes with them,
         * not with the layer's own parameters. */
        has_source_dependency = has_source_dependency ||
            effect_config.type == LayerEffectType::LightWrap ||
            effect_config.type == LayerEffectType::DisplacementMap ||
            gpu_flare_depends_on_scene(session->title, layer, effect_config);
    }
    const bool can_cache = has_selected_effect && cache_entry &&
                           input == cache_entry->texture &&
                           !cache_entry->key.empty() &&
                           !has_source_dependency;
    /* Serializing the layer on every draw cost more than the cached draw. */
    if (can_cache && cache_entry->effect_fingerprint.empty())
        cache_entry->effect_fingerprint = layer_render_fingerprint(layer);
    const std::string desired_cache_key = can_cache
        ? cache_entry->key +
              "|gpu-effects-v26-3d-lighting-materials-shadows-v27-per-light-source-size-shadows-v28-point-shadow-atlas-complete-3d-interactions-v29-matrix-exact-rgb24-point-shadows-v30-float32-receiver-plane-point-shadows-v31-shared-point-cube-projection-v32-distance-stable-point-shadows-v33-pcss-contact-hardening-v34-shadow-runtime-recovery-v35-stable-multiscale-poisson-shadows-v36-restored-3d-shadow-visibility-v37-signed-point-shadow-clip-depth-v38-realtime-receiver-matched-point-pcf-v39-compile-safe-receiver-matched-point-pcf-v40-async-shader-compile-progress-v41-d3d-planar-shadow-clip-v42-effect-cache-preflight-noop-elision-v43-conservative-text-shadow-alpha-min-source-size-v44-explicit-planar-basis-text-footprint-v45-close-point-text-shadow-projection-grid-v46-flux-flare-v47-natural-flare-scene-lights|" +
              effect_layer_cache_key(nullptr, session->title, layer, title_time,
                                     static_cast<int>(width), static_cast<int>(height),
                                     false, false,
                                     &cache_entry->effect_fingerprint)
        : std::string();
    if (can_cache && cache_entry->effect_cache &&
        cache_entry->effect_cache_key == desired_cache_key) {
        if (gs_texture_t *cached = gs_texrender_get_texture(cache_entry->effect_cache)) {
            cache_entry->effect_cache_last_used = ++session->effect_cache_tick;
            fxm::perf::add(fxm::perf::Counter::EffectOutputCacheHits);
            return cached;
        }
    }
    if (can_cache)
        fxm::perf::add(fxm::perf::Counter::EffectOutputCacheMisses);

    /* Keep pass state local to this invocation. Effect-stack rendering can be
     * nested (groups, mattes, scene masks and adjustment layers) and can also
     * be reached by separate frontend/source paths. Session-owned scratch was
     * therefore not re-entrant: a nested render could clear or replace shader
     * handles still in use by its caller. ResolvedLayerEffect is lightweight,
     * so a reserved local vector preserves the allocation win without sharing
     * mutable pass lifetime across renders. */
    struct GpuEffectPass {
        ResolvedLayerEffect resolved;
        gs_effect_t *shader = nullptr;
        gs_texture_t *source_texture = nullptr;
        bool source_is_composition = false;
        /* Lens flare: its sources and their texels in the visibility strip. */
        std::vector<fxm::flare::SceneSource> flare_sources;
        std::vector<int> flare_slots;
    };
    constexpr std::size_t kInlineEffectPasses = 16;
    std::array<GpuEffectPass, kInlineEffectPasses> inline_passes{};
    std::vector<GpuEffectPass> overflow_passes;
    std::size_t pass_count = 0;
    /* Set while a shader is still compiling: such output must not be cached. */
    bool incomplete = false;
    auto append_pass = [&](const GpuEffectPass &pass) {
        if (pass_count < kInlineEffectPasses)
            inline_passes[pass_count] = pass;
        else
            overflow_passes.push_back(pass);
        ++pass_count;
    };
    auto pass_at = [&](std::size_t index) -> GpuEffectPass & {
        return index < kInlineEffectPasses
            ? inline_passes[index]
            : overflow_passes[index - kInlineEffectPasses];
    };

    auto append_resolved_effect = [&](const ResolvedLayerEffect &resolved) {
        const std::string *extension_id = resolved.source
            ? &resolved.source->extension_id : nullptr;
        LayerEffectType registered_builtin_type{};
        const bool has_extension_id = extension_id && !extension_id->empty();
        const bool is_registered_builtin = has_extension_id &&
            FxmEffectExtensionCatalog::builtInTypeForId(
                QString::fromStdString(*extension_id), &registered_builtin_type);
        const bool uses_builtin_semantics = !has_extension_id || is_registered_builtin;

        /* Do not allocate targets, enter the registry or bind dozens of uniforms
         * for built-in states that are mathematically identical to the input.
         * Custom extension semantics and ambiguous identities continue through
         * the normal stack. Reuse the extension classification already required
         * for shader selection, avoiding an additional catalog lookup. */
        if (uses_builtin_semantics && gpu_effect_is_provable_noop(resolved)) {
            fxm::perf::add(fxm::perf::Counter::EffectNoOpPassesSkipped);
            return;
        }
        /* Every effect whose visual construction depends on blurring uses the
         * same general separable-Gaussian shader.  Only the final composite
         * technique differs (shadow/glow/inner/bloom/blur). */
        LayerEffectType shader_type = resolved.type;
        switch (resolved.type) {
        case LayerEffectType::DropShadow:
        case LayerEffectType::Glow:
        case LayerEffectType::InnerGlow:
        case LayerEffectType::InnerShadow:
        case LayerEffectType::Blur:
        case LayerEffectType::Bloom:
            shader_type = LayerEffectType::Blur;
            break;
        default:
            break;
        }
        gs_effect_t *effect = uses_builtin_semantics
            ? session_registry_effect_or_queue(
                  session, shader_type, session_effect_compile_label(shader_type))
            : session_registry_effect_or_queue(
                  session, *extension_id, extension_id->c_str());
        if (!effect) {
            /* GPU-only means there is no CPU compositor fallback. Keep the
             * layer visible if an optional shader asset is unavailable and
             * expose the error through the GPU status instead of dropping the
             * complete layer from editor/live output. */
            session->last_error = session->effect_registry->last_error();
            incomplete = true;
            return;
        }
        gs_texture_t *source_texture = nullptr;
        bool source_is_composition = false;
        const bool source_aware = resolved.type == LayerEffectType::LightWrap ||
                                  resolved.type == LayerEffectType::DisplacementMap;
        if (source_aware && resolved.source) {
            const LayerEffect &source_config = *resolved.source;
            if (resolved.type == LayerEffectType::LightWrap &&
                source_config.effect_source_mode == 0) {
                source_texture = composition_background;
                source_is_composition = true;
            } else if (!source_config.effect_source_layer_id.empty() &&
                       source_config.effect_source_layer_id != layer.id) {
                const std::string visit_key = layer.id + "->" +
                    source_config.effect_source_layer_id;
                if (session->source_effect_visiting.insert(visit_key).second) {
                    const Layer *source_layer = find_layer_by_id(
                        session->title, source_config.effect_source_layer_id);
                    if (source_layer) {
                        const bool composition_mapping =
                            resolved.type == LayerEffectType::LightWrap ||
                            source_config.effect_mapping_space == 1;
                        if (composition_mapping) {
                            source_texture = render_gpu_mask_graph_texture(
                                session, session->title, *source_layer,
                                title_time, gpu_session_layer_id(*source_layer),
                                source_layer->parent_id,
                                GpuMaskGraphPurpose::EffectSource);
                            source_is_composition = true;
                        } else {
                            auto source_raster = session->layers.find(
                                gpu_session_layer_id(*source_layer));
                            if (source_raster != session->layers.end())
                                source_texture = source_raster->second.texture;
                        }
                    }
                    session->source_effect_visiting.erase(visit_key);
                }
            }
        }
        GpuEffectPass pass{resolved, effect, source_texture, source_is_composition, {}, {}};
        /* Occluders are rendered here, before any pass holds an effect target. */
        if (resolved.type == LayerEffectType::LensFlare && resolved.source && effect)
            prepare_gpu_flare_sources(session, layer, *resolved.source, resolved, effect,
                                      title_time, pass.flare_sources, pass.flare_slots);
        append_pass(pass);
    };

    for (const LayerEffect &effect_config : layer.effects) {
        if (!eval_effect_enabled(effect_config, local_time) ||
            effect_config.type == LayerEffectType::MotionBlur ||
            effect_config.type == LayerEffectType::TrimPaths ||
            (execution_space_filter >= 0 &&
             static_cast<int>(effect_execution_space(effect_config)) !=
                 execution_space_filter) ||
            (adjustment_only && !effect_config.affect_layers_behind) ||
            (!adjustment_only && effect_config.affect_layers_behind))
            continue;
        /* The overlay pass draws one flare only; the layer's other effects
         * are already in the frame. */
        if (session->flare_overlay_active &&
            &effect_config != session->flare_overlay_active->effect)
            continue;
        ResolvedLayerEffect resolved = resolve_gpu_layer_effect(effect_config, local_time);
        if (!session->flare_overlay_active && !adjustment_only &&
            gpu_flare_on_top(effect_config)) {
            record_gpu_flare_overlay(session, layer, resolved);
            continue;
        }
        const float physical_scale = static_cast<float>(
            gpu_session_raster_scale(session));
        if (std::abs(physical_scale - 1.0f) > 0.0001f) {
            /* Effect distances are authored in logical title pixels. Convert
             * them to physical target pixels for both reduced previews and
             * supersampled/high-resolution output without changing topology. */
            switch (resolved.type) {
            case LayerEffectType::DropShadow:
            case LayerEffectType::InnerShadow:
            case LayerEffectType::Glare:
            case LayerEffectType::Emboss:
                resolved.effect_distance *= physical_scale;
                resolved.effect_size *= physical_scale;
                break;
            case LayerEffectType::ChromaticAberration:
            case LayerEffectType::Ripple:
            case LayerEffectType::WaveWarp:
                resolved.effect_amount *= physical_scale;
                break;
            case LayerEffectType::DisplacementMap:
                resolved.effect_amount *= physical_scale;
                resolved.effect_distance *= physical_scale;
                break;
            case LayerEffectType::Scanlines:
                resolved.effect_scale *= physical_scale;
                break;
            case LayerEffectType::LightWrap:
                resolved.effect_size *= physical_scale;
                resolved.effect_spread *= physical_scale;
                break;
            case LayerEffectType::Blur:
            case LayerEffectType::Glow:
            case LayerEffectType::InnerGlow:
            case LayerEffectType::Bloom:
            case LayerEffectType::Halation:
            case LayerEffectType::Outline:
            case LayerEffectType::Pixelate:
            case LayerEffectType::EdgeDetect:
            case LayerEffectType::MatteChoker:
            case LayerEffectType::DirectionalBlur:
            case LayerEffectType::ZoomBlur:
            case LayerEffectType::RadialBlur:
            case LayerEffectType::Sharpen:
            case LayerEffectType::UnsharpMask:
            case LayerEffectType::HighPass:
            case LayerEffectType::Clarity:
            case LayerEffectType::BilateralSharpen:
                resolved.effect_size *= physical_scale;
                break;
            case LayerEffectType::LongShadow:
                resolved.effect_distance *= physical_scale;
                resolved.effect_size *= physical_scale;
                break;
            default:
                break;
            }
        }
        append_resolved_effect(resolved);
    }

    if (transition_blur_selected) {
        ResolvedLayerEffect transition_blur =
            make_resolved_layer_effect(LayerEffectType::Blur);
        transition_blur.enabled = true;
        transition_blur.effect_size = static_cast<float>(transition.blur);
        transition_blur.effect_opacity = 1.0f;
        transition_blur.effect_blur_type = static_cast<int>(ShadowBlurType::StackFast);
        append_resolved_effect(transition_blur);
    }

    if (pass_count == 0) {
        fxm::perf::add(fxm::perf::Counter::EffectEmptyStackFastPaths);
        if (cache_entry && cache_entry->effect_cache) {
            gs_texrender_destroy(cache_entry->effect_cache);
            cache_entry->effect_cache = nullptr;
            cache_entry->effect_cache_key.clear();
            cache_entry->effect_cache_last_used = 0;
        }
        return input;
    }

    if (can_cache && !cache_entry->effect_cache)
        cache_entry->effect_cache = gs_texrender_create(session->color_format, GS_ZS_NONE);
    if (can_cache)
        cache_entry->effect_cache_key.clear();

    gs_texture_t *current = input;
    bool use_a = true;
    for (std::size_t index = 0; index < pass_count; ++index) {
        const bool last = index + 1 == pass_count;
        GpuEffectPass &pass = pass_at(index);
        ResolvedLayerEffect &resolved = pass.resolved;
        gs_effect_t *pass_effect = pass.shader;
        if (!pass_effect) {
            session->last_error = "Effect shader became unavailable during the render pass.";
            return current;
        }
        fxm::perf::ScopedTimer effect_timer(fxm::perf::Counter::EffectPassNanoseconds);
        fxm::perf::add(fxm::perf::Counter::EffectPasses);
        gs_texture_t *blurred = nullptr;
        gs_texture_t *long_shadow = nullptr;
        gs_texture_t *streak = nullptr;
        fxm::flare::Definition flare_stack;
        fxm::flare::Frame flare_frame;
        if (resolved.type == LayerEffectType::LensFlare && resolved.source) {
            /* The objects are summed first; this pass then composites them. */
            flare_stack = fxm::flare::effect_definition(*resolved.source);
            fxm::flare::apply_lens(flare_stack, fxm::flare::effect_lens(*resolved.source));
            const GpuEffectLayerSpace space = gpu_effect_layer_space(
                session, layer, cache_entry, width, height);
            const auto to_pixels = [&](double x, double y) {
                const QPointF uv = space.origin_uv + space.axis_x_uv * x +
                                   space.axis_y_uv * y;
                return QPointF(uv.x() * width, uv.y() * height);
            };
            flare_frame.width = width;
            flare_frame.height = height;
            flare_frame.light = to_pixels(resolved.effect_center_x,
                                          resolved.effect_center_y);
            flare_frame.middle = to_pixels(0.5, 0.5);
            flare_frame.light_in_frame = QPointF(resolved.effect_center_x,
                                                 resolved.effect_center_y);
            flare_frame.frame_width = std::max(
                space.pixel_size.x(), space.pixel_size.y() * 16.0 / 9.0);
            flare_frame.rotation =
                std::atan2(space.axis_x_uv.y() * height,
                           space.axis_x_uv.x() * width) +
                fxm::flare::effect_rotation(*resolved.source, resolved.effect_angle) *
                    kPi / 180.0;
            flare_frame.brightness = std::max(0.0f, resolved.effect_amount);
            flare_frame.scale = std::max(0.0f, resolved.effect_scale);
            flare_frame.tint = fxm::flare::effect_tint(*resolved.source,
                                                       resolved.effect_color);
            flare_frame.time = local_time;
            flare_frame.frame_aspect = space.pixel_size.y() / std::max(1.0, space.pixel_size.x());
            /* Over the finished frame: the input is the canvas itself, and the
             * flare keeps the size and angle its layer gives it. */
            const TitleGpuRenderSession::FlareOverlay *overlay = session->flare_overlay_active;
            const double canvas_x = session->has_title && session->title.width > 0
                ? static_cast<double>(width) / session->title.width : 1.0;
            const double canvas_y = session->has_title && session->title.height > 0
                ? static_cast<double>(height) / session->title.height : 1.0;
            const auto canvas_to_frame = [&](const QPointF &canvas) {
                return QPointF(canvas.x() * canvas_x, canvas.y() * canvas_y);
            };
            if (overlay) {
                flare_frame.light = canvas_to_frame(overlay->light);
                flare_frame.middle = canvas_to_frame(overlay->middle);
                flare_frame.frame_width = overlay->frame_width * canvas_x;
                flare_frame.rotation = overlay->rotation +
                    fxm::flare::effect_rotation(*resolved.source, resolved.effect_angle) *
                        kPi / 180.0;
                flare_frame.frame_aspect = static_cast<double>(height) / std::max<uint32_t>(1, width);
            }
            std::vector<fxm::flare::Frame> flare_frames{flare_frame};
            const fxm::flare::SourceLink flare_link =
                fxm::flare::effect_source(*resolved.source);
            if (flare_link.mode == fxm::flare::SourceMode::Manual) {
                if (!pass.flare_slots.empty())
                    flare_frames.front().visibility_slot = pass.flare_slots.front();
            } else if (session->has_title && session->title.width > 0 &&
                       session->title.height > 0) {
                /* 3D and scene-light flares: the light is projected through the
                 * active camera and the lens centre is the middle of the
                 * picture, both mapped back into this layer's surface. */
                const Title &title = session->title;
                const double layer_time = std::max(
                    0.0, gpu_layer_render_time(title, layer, session->time) - layer.in_time);
                const double box_width = std::max(0.0001, eval_box_width(layer, layer_time));
                const double box_height = std::max(0.0001, eval_box_height(layer, layer_time));
                const QPointF box_origin(-eval_origin_x(layer, layer_time) * box_width,
                                         -eval_origin_y(layer, layer_time) * box_height);
                bool invertible = false;
                const QTransform canvas_to_local =
                    layer_world_transform_qt(title, layer, session->time).inverted(&invertible);
                if (overlay)
                    invertible = true;
                const auto canvas_pixels = [&](const QPointF &canvas) {
                    if (overlay)
                        return canvas_to_frame(canvas);
                    const QPointF local = canvas_to_local.map(canvas);
                    return to_pixels((local.x() - box_origin.x()) / box_width,
                                     (local.y() - box_origin.y()) / box_height);
                };
                flare_frames.clear();
                for (std::size_t s = 0; invertible && s < pass.flare_sources.size(); ++s) {
                    const fxm::flare::SceneSource &source = pass.flare_sources[s];
                    fxm::flare::Frame each = flare_frame;
                    each.light = canvas_pixels(source.canvas);
                    each.middle = canvas_pixels(QPointF(title.width * 0.5, title.height * 0.5));
                    each.light_in_frame = QPointF(source.canvas.x() / title.width,
                                                  source.canvas.y() / title.height);
                    each.frame_aspect = static_cast<double>(title.height) / title.width;
                    each.brightness *= source.intensity * source.visibility;
                    /* Distance scales everything on the light; the light's
                     * own size scales only the hot core. */
                    each.source_scale = source.depth_scale;
                    each.core_scale = source.size;
                    each.visibility_slot = s < pass.flare_slots.size() ? pass.flare_slots[s] : -1;
                    if (flare_link.mode == fxm::flare::SourceMode::SceneLights &&
                        flare_link.light_color)
                        each.tint = QColor::fromRgbF(
                            each.tint.redF() * source.color.redF(),
                            each.tint.greenF() * source.color.greenF(),
                            each.tint.blueF() * source.color.blueF());
                    flare_frames.push_back(each);
                }
                /* No light in view: the pass still runs and adds nothing. */
                if (flare_frames.empty()) {
                    flare_frames.push_back(flare_frame);
                    flare_frames.back().brightness = 0.0;
                }
            }
            if (!session->flare_renderer)
                session->flare_renderer = std::make_unique<fxm::flare::Renderer>();
            session->flare_renderer->set_visibility(
                session->flare_visibility ? gs_texrender_get_texture(session->flare_visibility)
                                          : nullptr);
            session->flare_renderer->set_coverage(
                session->flare_overlay_active && session->flare_coverage_ready &&
                        session->flare_coverage
                    ? gs_texrender_get_texture(session->flare_coverage)
                    : nullptr);
            if (!session->flare_renderer->accumulate(pass_effect, flare_stack,
                                                     flare_frames)) {
                session->last_error = "Could not render the lens flare objects.";
                continue;
            }
        }
        if (effect_uses_separable_gaussian(resolved.type)) {
            const int prefilter_mode =
                (resolved.type == LayerEffectType::Bloom ||
                 resolved.type == LayerEffectType::Halation ||
                 resolved.type == LayerEffectType::Glare) ? 1 : 0;
            blurred = render_separable_gaussian(
                session, current, width, height,
                effect_gaussian_radius(resolved), prefilter_mode,
                std::clamp(resolved.effect_spread, 0.0f, 1.0f));
            if (resolved.type == LayerEffectType::Glare)
                streak = render_glare_streak(
                    session, pass_effect, resolved, blurred, width, height);
        } else if (resolved.type == LayerEffectType::LongShadow) {
            long_shadow = render_long_shadow_mask(
                session, pass_effect, resolved, current, width, height);
            if (resolved.effect_size > 0.01f) {
                long_shadow = render_separable_gaussian(
                    session, long_shadow, width, height,
                    resolved.effect_size, 0, 0.0f);
            }
        }
        gs_texrender_t *output = last && can_cache && cache_entry->effect_cache
            ? cache_entry->effect_cache
            : (use_a ? session->effect_a : session->effect_b);
        /* A filter with a compositing mode renders aside, then blends with its
         * own input into the regular output. */
        const bool wants_blend =
            resolved.blend_mode != EffectBlendMode::Normal &&
            effect_blend_support(resolved.type) == EffectBlendSupport::Mix;
        const bool blend_with_input = wants_blend &&
            ensure_session_shader_effect(
                session, session->effect_mode_mix, "effect-mode-mix",
                "Effect compositing mode",
                gpu_blend_shader_source(kGpuEffectModeMixEffect),
                "obs-fxm-effect-mode-mix.effect", &session->effect_mode_mix);
        incomplete = incomplete || (wants_blend && !blend_with_input);
        gs_texrender_t *target = blend_with_input
            ? session->effect_mode_scratch : output;
        if (!target || !begin_gpu_target(target, width, height, clear)) {
            session->last_error = "Could not allocate an effect render target.";
            return current;
        }
        if (gs_eparam_t *image = fxm_effect_param(pass_effect, "image"))
            gs_effect_set_texture(image, current);
        /* Outside/inside hard-alpha clipping must always use the untouched
         * artwork silhouette, not the output of an earlier effect pass. This is
         * especially important for groups, whose first effect can expand alpha
         * over the complete child composite. */
        if (gs_eparam_t *hard_mask =
                fxm_effect_param(pass_effect, "hardMask"))
            gs_effect_set_texture(hard_mask, input);
        if (blurred) {
            if (gs_eparam_t *blurred_image =
                    fxm_effect_param(pass_effect, "blurredImage"))
                gs_effect_set_texture(blurred_image, blurred);
        }
        if (streak) {
            if (gs_eparam_t *streak_image =
                    fxm_effect_param(pass_effect, "streakImage"))
                gs_effect_set_texture(streak_image, streak);
        }
        if (long_shadow) {
            if (gs_eparam_t *shadow_image =
                    fxm_effect_param(pass_effect, "shadowImage"))
                gs_effect_set_texture(shadow_image, long_shadow);
        }
        if (pass.source_texture) {
            if (gs_eparam_t *source_image =
                    fxm_effect_param(pass_effect, "sourceImage"))
                gs_effect_set_texture(source_image, pass.source_texture);
            const uint32_t source_width = std::max(
                1u, gs_texture_get_width(pass.source_texture));
            const uint32_t source_height = std::max(
                1u, gs_texture_get_height(pass.source_texture));
            set_effect_vec2_param(pass_effect, "sourceTexelSize",
                                  1.0f / source_width, 1.0f / source_height);
        }
        set_effect_int_param(pass_effect, "sourceEnabled",
                             pass.source_texture ? 1 : 0);
        set_effect_int_param(pass_effect, "sourceIsComposition",
                             pass.source_is_composition ? 1 : 0);
        set_effect_int_param(pass_effect, "xChannel", resolved.effect_x_channel);
        set_effect_int_param(pass_effect, "yChannel", resolved.effect_y_channel);
        set_effect_int_param(pass_effect, "wrapMode", resolved.effect_wrap_mode);
        set_effect_int_param(pass_effect, "mappingSpace", resolved.effect_mapping_space);
        set_effect_int_param(pass_effect, "alphaAware", resolved.effect_alpha_aware ? 1 : 0);
        set_effect_int_param(pass_effect, "inputIsComposition",
                             input_is_composition ? 1 : 0);
        set_gpu_surface_effect_params(pass_effect, resolved,
                                      (int)width, (int)height, local_time);
        set_gpu_layer_space_params(pass_effect, session, layer, cache_entry,
                                   width, height);
        /* Extension parameters use a name-based ABI: scalar JSON values map to
         * same-named shader uniforms. Compound graphs are flattened to
         * element<N>_<property> uniforms, keeping native plugins optional. */
        if (resolved.source && !resolved.source->extension_id.empty()) {
            const LayerEffect &extension_source = *resolved.source;
            const QJsonDocument extDoc = QJsonDocument::fromJson(
                QByteArray::fromStdString(extension_source.extension_parameters_json));
            if (extDoc.isObject()) {
                auto &extensionCatalog = FxmEffectExtensionCatalog::instance();
                if (extensionCatalog.effects().empty())
                    extensionCatalog.reload();
                const auto *extensionDefinition = extensionCatalog.find(
                    QString::fromStdString(extension_source.extension_id));
                const QJsonObject parameterSchema = extensionDefinition
                    ? extensionDefinition->parameterSchema : QJsonObject{};
                auto setUniform = [&](const QString &name, const QJsonValue &value) {
                    gs_eparam_t *param = fxm_effect_param(pass_effect, name.toUtf8().constData());
                    if (!param) return;
                    const QString declaredType = parameterSchema.value(name).toObject()
                        .value(QStringLiteral("type")).toString();
                    if (value.isBool()) gs_effect_set_bool(param, value.toBool());
                    else if (value.isDouble()) {
                        if (declaredType == QStringLiteral("int") ||
                            declaredType == QStringLiteral("enum"))
                            gs_effect_set_int(param, value.toInt());
                        else
                            gs_effect_set_float(param, static_cast<float>(value.toDouble()));
                    } else if (value.isString()) {
                        const QColor color(value.toString());
                        if (color.isValid()) {
                            vec4 v; vec4_set(&v, color.redF(), color.greenF(), color.blueF(), color.alphaF());
                            gs_effect_set_vec4(param, &v);
                        }
                    } else if (value.isArray()) {
                        const QJsonArray a = value.toArray();
                        if (a.size() == 2) {
                            vec2 v;
                            vec2_set(&v, static_cast<float>(a.at(0).toDouble()),
                                         static_cast<float>(a.at(1).toDouble()));
                            gs_effect_set_vec2(param, &v);
                        } else if (a.size() == 3) {
                            vec3 v;
                            vec3_set(&v, static_cast<float>(a.at(0).toDouble()),
                                         static_cast<float>(a.at(1).toDouble()),
                                         static_cast<float>(a.at(2).toDouble()));
                            gs_effect_set_vec3(param, &v);
                        } else if (a.size() == 4) {
                            vec4 v;
                            vec4_set(&v, static_cast<float>(a.at(0).toDouble()),
                                         static_cast<float>(a.at(1).toDouble()),
                                         static_cast<float>(a.at(2).toDouble()),
                                         static_cast<float>(a.at(3).toDouble()));
                            gs_effect_set_vec4(param, &v);
                        }
                    }
                };
                QJsonObject object = extDoc.object();
                /* Evaluate host-owned extension animation tracks before binding
                 * uniforms. Tracks are keyed by JSON paths such as
                 * "intensity" or "elements.0.opacity". */
                const QJsonDocument tracksDoc = QJsonDocument::fromJson(
                    QByteArray::fromStdString(extension_source.extension_keyframes_json));
                auto interpolateValue = [](const QJsonValue &a, const QJsonValue &b, double t) -> QJsonValue {
                    if (a.isDouble() && b.isDouble())
                        return a.toDouble() + (b.toDouble() - a.toDouble()) * t;
                    if (a.isArray() && b.isArray()) {
                        const QJsonArray aa = a.toArray(), bb = b.toArray();
                        QJsonArray out;
                        const qsizetype n = std::min(aa.size(), bb.size());
                        for (qsizetype i = 0; i < n; ++i)
                            out.append(aa.at(i).toDouble() + (bb.at(i).toDouble() - aa.at(i).toDouble()) * t);
                        return out;
                    }
                    return t < 1.0 ? a : b;
                };
                auto setPath = [](QJsonObject &root, const QString &path, const QJsonValue &value) {
                    const QStringList parts = path.split(QLatin1Char('.'), Qt::SkipEmptyParts);
                    if (parts.size() == 1) { root.insert(parts.front(), value); return; }
                    if (parts.size() == 3 && parts.at(0) == QStringLiteral("elements")) {
                        bool ok = false; const int index = parts.at(1).toInt(&ok);
                        QJsonArray elements = root.value(QStringLiteral("elements")).toArray();
                        if (ok && index >= 0 && index < elements.size()) {
                            QJsonObject element = elements.at(index).toObject();
                            element.insert(parts.at(2), value);
                            elements.replace(index, element);
                            root.insert(QStringLiteral("elements"), elements);
                        }
                    }
                };
                if (tracksDoc.isObject()) {
                    const QJsonObject tracks = tracksDoc.object();
                    for (auto trackIt = tracks.begin(); trackIt != tracks.end(); ++trackIt) {
                        const QJsonArray keys = trackIt.value().toArray();
                        if (keys.isEmpty()) continue;
                        QJsonObject left = keys.first().toObject(), right = keys.last().toObject();
                        for (int k = 0; k < keys.size(); ++k) {
                            const QJsonObject key = keys.at(k).toObject();
                            const double kt = key.value(QStringLiteral("time")).toDouble();
                            if (kt <= local_time) left = key;
                            if (kt >= local_time) { right = key; break; }
                        }
                        const double lt0 = left.value(QStringLiteral("time")).toDouble();
                        const double rt0 = right.value(QStringLiteral("time")).toDouble();
                        const double linear_mix = rt0 > lt0
                            ? (local_time - lt0) / (rt0 - lt0) : 0.0;
                        const double mix = fxm::effects::animation::eased_mix(linear_mix, left);
                        setPath(object, trackIt.key(), interpolateValue(left.value(QStringLiteral("value")), right.value(QStringLiteral("value")), mix));
                    }
                }
                if (extensionDefinition) {
                    const QJsonArray assets = extensionDefinition->assetIndex.value(QStringLiteral("items")).toArray();
                    for (const QJsonValue &assetValue : assets) {
                        const QJsonObject asset = assetValue.toObject();
                        const QString uniformName = asset.value(QStringLiteral("uniform")).toString();
                        const QString relativeFile = asset.value(QStringLiteral("file")).toString();
                        if (uniformName.isEmpty() || relativeFile.isEmpty()) continue;
                        gs_eparam_t *textureParam = fxm_effect_param(pass_effect, uniformName.toUtf8().constData());
                        if (!textureParam) continue;
                        const QString assetPath = QFileInfo(relativeFile).isAbsolute()
                            ? relativeFile : QDir(extensionDefinition->basePath).filePath(relativeFile);
                        if (gs_texture_t *assetTexture = extension_image_texture(assetPath))
                            gs_effect_set_texture(textureParam, assetTexture);
                    }
                }
                for (auto it = object.begin(); it != object.end(); ++it) {
                    if (it.key() == QStringLiteral("elements") && it.value().isArray()) {
                        const QJsonArray elements = it.value().toArray();
                        if (gs_eparam_t *count = fxm_effect_param(pass_effect, "elementCount"))
                            gs_effect_set_int(count, std::min<int>(static_cast<int>(elements.size()), 16));
                        for (int ei = 0; ei < elements.size() && ei < 16; ++ei) {
                            const QJsonObject element = elements.at(ei).toObject();
                            for (auto ep = element.begin(); ep != element.end(); ++ep)
                                setUniform(QStringLiteral("element%1_%2").arg(ei).arg(ep.key()), ep.value());
                        }
                    } else if (it.key() != QStringLiteral("blendMode") || !uses_effect_blend_mode(resolved.type))
                        setUniform(it.key(), it.value());
                }
            }
        }
        if (resolved.type == LayerEffectType::BackgroundColor)
            set_gpu_background_geometry_params(pass_effect, session,
                                               resolved, layer, title_time,
                                               cache_entry, width, height);
        if (resolved.type == LayerEffectType::LensFlare && session->flare_renderer)
            session->flare_renderer->bind_composite(pass_effect, flare_stack,
                                                    flare_frame);
        gs_enable_blending(false);
        const char *technique = gpu_effect_primary_technique(resolved, blurred != nullptr);
        int executed_passes = 0;
        while (gs_effect_loop(pass_effect, technique)) {
            ++executed_passes;
            gs_draw_sprite(current, 0, width, height);
        }
        if (resolved.type == LayerEffectType::LensFlare) {
            if (!session->lens_flare_pass_logged) {
                FXM_LOG_INFO("Effects", QStringLiteral(
                    "Lens flare GPU pass active passes=%1 size=%2x%3 objects=%4 amount=%5 opacity=%6")
                    .arg(executed_passes).arg(width).arg(height)
                    .arg(static_cast<int>(flare_stack.objects.size()))
                    .arg(resolved.effect_amount)
                    .arg(resolved.effect_opacity));
                session->lens_flare_pass_logged = true;
            }
            if (executed_passes == 0) {
                session->last_error = "Lens flare effect compiled but Draw technique executed no passes.";
                FXM_LOG_WARNING("Effects", QStringLiteral(
                    "Lens flare Draw technique executed no passes"));
            }
        }
        if (executed_passes == 0) {
            const EffectDescriptor *descriptor = effect_descriptor(resolved.type);
            const std::string effect_name = descriptor && descriptor->stable_id
                ? descriptor->stable_id
                : std::to_string(static_cast<int>(resolved.type));
            session->last_error_storage =
                std::string("Effect technique executed no passes: ") + effect_name;
            session->last_error = session->last_error_storage.c_str();
            FXM_LOG_WARNING("Effects", QStringLiteral("Effect technique %1 executed no passes for %2")
                .arg(QString::fromUtf8(technique), QString::fromStdString(effect_name)));
            gs_texrender_end(target);
            continue;
        }
        gs_texrender_end(target);
        if (blend_with_input) {
            gs_texture_t *effected = gs_texrender_get_texture(target);
            gs_eparam_t *original_param = fxm_effect_param(session->effect_mode_mix, "originalImage");
            gs_eparam_t *effected_param = fxm_effect_param(session->effect_mode_mix, "effectedImage");
            gs_eparam_t *mode_param = fxm_effect_param(session->effect_mode_mix, "blendMode");
            if (!effected || !original_param || !effected_param || !mode_param ||
                !begin_gpu_target(output, width, height, clear)) {
                session->last_error = "Could not apply the effect compositing mode.";
                return current;
            }
            gs_effect_set_texture(original_param, current);
            gs_effect_set_texture(effected_param, effected);
            gs_effect_set_int(mode_param, static_cast<int>(resolved.blend_mode));
            gs_enable_blending(false);
            while (gs_effect_loop(session->effect_mode_mix, "Draw"))
                gs_draw_sprite(current, 0, width, height);
            gs_texrender_end(output);
        }
        current = gs_texrender_get_texture(output);
        if (!current)
            return input;
        if (!(last && can_cache))
            use_a = !use_a;
    }

    if (can_cache && !incomplete && cache_entry->effect_cache &&
        current == gs_texrender_get_texture(cache_entry->effect_cache)) {
        cache_entry->effect_cache_key = desired_cache_key;
        cache_entry->effect_cache_last_used = ++session->effect_cache_tick;
    }
    return current;
}

static quint64 gpu_transition_matte_budget(
    const TitleGpuRenderSession *session)
{
    constexpr quint64 kRealtimeBudget = 64ull * 1024ull * 1024ull;
    constexpr quint64 kOfflineBudget = 128ull * 1024ull * 1024ull;
    return session && session->realtime_output.load(std::memory_order_relaxed)
        ? kRealtimeBudget : kOfflineBudget;
}

static void prune_gpu_transition_matte_cache(
    TitleGpuRenderSession *session, const std::string &protected_key)
{
    constexpr std::size_t kMaximumEntries = 8;
    if (!session)
        return;
    quint64 bytes = 0;
    for (const auto &cached : session->transition_matte_textures)
        bytes += cached.second.bytes;
    const quint64 budget = gpu_transition_matte_budget(session);
    std::size_t evicted = 0;
    while ((bytes > budget ||
            session->transition_matte_textures.size() > kMaximumEntries) &&
           !session->transition_matte_textures.empty()) {
        auto victim = session->transition_matte_textures.end();
        for (auto it = session->transition_matte_textures.begin();
             it != session->transition_matte_textures.end(); ++it) {
            if (it->first == protected_key)
                continue;
            if (victim == session->transition_matte_textures.end() ||
                it->second.last_used < victim->second.last_used)
                victim = it;
        }
        if (victim == session->transition_matte_textures.end())
            break;
        bytes -= std::min(bytes, victim->second.bytes);
        session->transition_matte_textures.erase(victim);
        ++evicted;
    }
    session->transition_matte_cache_bytes = bytes;
    if (evicted > 0) {
        FXM_LOG_DEBUG("GpuMemory", QStringLiteral(
            "cache=transition-matte action=evict entries=%1 remaining=%2 bytes=%3 budget=%4")
            .arg(static_cast<qulonglong>(evicted))
            .arg(static_cast<qulonglong>(
                session->transition_matte_textures.size()))
            .arg(static_cast<qulonglong>(bytes))
            .arg(static_cast<qulonglong>(budget)));
    }
}

static gs_texture_t *gpu_transition_matte_texture(
    TitleGpuRenderSession *session, const std::string &path_value)
{
    if (!session || path_value.empty())
        return nullptr;
    const QString path = QString::fromStdString(path_value);
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile() || !info.isReadable())
        return nullptr;
    const std::string key = info.absoluteFilePath().toStdString();
    auto &entry = session->transition_matte_textures[key];
    const qint64 modified = info.lastModified().toMSecsSinceEpoch();
    const qint64 size = info.size();
    if (entry.texture && entry.modified_msecs == modified &&
        entry.file_size == size) {
        entry.last_used = ++session->transition_matte_cache_tick;
        prune_gpu_transition_matte_cache(session, key);
        return entry.texture;
    }

    if (entry.texture) {
        entry.texture_resource.reset();
        entry.texture = nullptr;
        entry.bytes = 0;
    }
    QImage upload = load_cached_layer_image(info.absoluteFilePath());
    if (upload.isNull()) {
        session->transition_matte_textures.erase(key);
        return nullptr;
    }
    if (upload.format() != QImage::Format_ARGB32_Premultiplied)
        upload = upload.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    upload.detach();
    unpremultiply_bgra_for_obs(upload.bits(),
        static_cast<size_t>(upload.width()) * static_cast<size_t>(upload.height()));
    const fxm::rendering::TextureDescriptor descriptor {
        {
            static_cast<uint32_t>(upload.width()),
            static_cast<uint32_t>(upload.height()),
        },
        fxm::rendering::TextureFormat::BGRA8,
        fxm::rendering::TextureUsage::Immutable,
    };
    const fxm::rendering::TextureUpload texture_upload {
        upload.constBits(),
        static_cast<std::size_t>(upload.sizeInBytes()),
        static_cast<uint32_t>(upload.bytesPerLine()),
    };
    entry.texture_resource =
        g_obs_render_backend.create_texture(descriptor, &texture_upload, nullptr);
    entry.texture = fxm::obs_plugin::native_texture(
        entry.texture_resource.get());
    if (!entry.texture) {
        session->transition_matte_textures.erase(key);
        return nullptr;
    }
    entry.modified_msecs = modified;
    entry.file_size = size;
    entry.width = static_cast<uint32_t>(upload.width());
    entry.height = static_cast<uint32_t>(upload.height());
    entry.bytes = static_cast<quint64>(entry.width) *
                  static_cast<quint64>(entry.height) * 4ull;
    entry.last_used = ++session->transition_matte_cache_tick;
    prune_gpu_transition_matte_cache(session, key);
    return entry.texture;
}

static void set_gpu_transition_effect_params(
    TitleGpuRenderSession *session, gs_effect_t *effect,
    const LayerTransitionVisualState &transition)
{
    if (!effect)
        return;
    set_effect_float_param(effect, "wipeProgress", static_cast<float>(transition.wipe));
    set_effect_float_param(effect, "wipeSoftness", static_cast<float>(transition.wipe_softness));
    set_effect_int_param(effect, "wipeDirection",
        transition.active && transition.wipe < 0.999999
            ? static_cast<int>(transition.wipe_direction) : 0);
    set_effect_int_param(effect, "transitionType",
        transition.active ? static_cast<int>(transition.type) : 0);
    set_effect_int_param(effect, "blocksColumns", std::max(1, transition.blocks_columns));
    set_effect_int_param(effect, "blocksRows", std::max(1, transition.blocks_rows));
    set_effect_float_param(effect, "randomSeed", static_cast<float>(transition.random_seed));
    set_effect_int_param(effect, "imageChannel", std::clamp(transition.image_channel, 0, 4));
    set_effect_int_param(effect, "transitionInvert", transition.invert ? 1 : 0);
    set_effect_int_param(effect, "transitionClockwise", transition.clockwise ? 1 : 0);
    set_effect_vec2_param(effect, "transitionCenter",
        static_cast<float>(transition.center_x), static_cast<float>(transition.center_y));
    set_effect_float_param(effect, "transitionRotation", static_cast<float>(transition.rotation));
    set_effect_float_param(effect, "transitionAspect", static_cast<float>(transition.aspect));
    set_effect_int_param(effect, "transitionProfile", transition.profile);

    gs_texture_t *matte = transition.type == LayerTransitionType::ImageWipe
        ? gpu_transition_matte_texture(session, transition.image_path) : nullptr;
    set_effect_int_param(effect, "transitionMatteEnabled", matte ? 1 : 0);
    if (matte) {
        if (gs_eparam_t *param = fxm_effect_param(effect, "transitionMatte"))
            gs_effect_set_texture(param, matte);
    }
}

static gs_texture_t *apply_gpu_mask(TitleGpuRenderSession *session,
                                    gs_texture_t *layer_texture,
                                    gs_texture_t *mask_texture,
                                    MaskMode mode);

static gs_texture_t *apply_gpu_track_matte_texture(
    TitleGpuRenderSession *session, const Title &title,
    gs_texture_t *target_texture, const Layer &mask_layer,
    double title_time, const std::string &raster_id,
    const std::string &compositor_group_id, MaskMode mode);

static gs_texture_t *render_gpu_adjustment_coverage(
    TitleGpuRenderSession *session, const Title &title, const Layer &layer,
    double title_time)
{
    const double resolved_time = gpu_layer_render_time(title, layer, title_time);
    if (!session || !session->adjustment_coverage_target)
        return nullptr;
    if (!session->adjustment_coverage_effect &&
        !ensure_session_shader_effect(
            session, session->adjustment_coverage_effect,
            "core:adjustment-coverage", "Adjustment coverage",
            kGpuAdjustmentCoverageEffect,
            "obs-fxm-adjustment-coverage.effect",
            &session->adjustment_coverage_effect))
        return nullptr;
    struct vec4 clear; vec4_zero(&clear);
    if (!begin_gpu_target(session->adjustment_coverage_target,
                          session->width, session->height, clear))
        return nullptr;
    const double lt = std::max(0.0, resolved_time - layer.in_time);
    const double w = std::max(0.0001, eval_box_width(layer, lt));
    const double h = std::max(0.0001, eval_box_height(layer, lt));
    gs_enable_blending(false);
    gs_matrix_push();
    gs_matrix_identity();
    gs_matrix_scale3f(
        static_cast<float>(gpu_session_render_scale_x(session)),
        static_cast<float>(gpu_session_render_scale_y(session)), 1.0f);
    apply_layer_world_transform_gs(title, layer, title_time, 0);
    gs_matrix_translate3f(static_cast<float>(-eval_origin_x(layer, lt) * w),
                          static_cast<float>(-eval_origin_y(layer, lt) * h), 0.0f);
    while (gs_effect_loop(session->adjustment_coverage_effect, "Draw"))
        gs_draw_sprite(nullptr, 0, static_cast<uint32_t>(std::ceil(w)),
                       static_cast<uint32_t>(std::ceil(h)));
    gs_matrix_pop();
    gs_texrender_end(session->adjustment_coverage_target);
    gs_texture_t *coverage = fxm::obs_plugin::native_texture(
        session->adjustment_coverage_target_resource->texture());
    if (!coverage)
        return nullptr;
    if (layer.mask_mode != MaskMode::None && !layer.mask_source_id.empty()) {
        const Layer *mask_layer = find_layer_by_id(title, layer.mask_source_id);
        if (mask_layer && gpu_layer_chain_active_as_matte(title, *mask_layer, title_time)) {
            coverage = apply_gpu_track_matte_texture(
                session, title, coverage, *mask_layer, title_time,
                std::string(), layer.parent_id, layer.mask_mode);
            if (!coverage)
                return nullptr;
        } else if (!mask_mode_is_inverted(layer.mask_mode)) {
            return nullptr;
        }
    }
    return coverage;
}

static gs_texture_t *mix_gpu_adjustment_layer(
    TitleGpuRenderSession *session, const Title &title, const Layer &layer,
    double title_time, gs_texture_t *original, gs_texture_t *effected,
    gs_texture_t *coverage, gs_texrender_t *target,
    bool bounded_backdrop = false, double opacity_override = -1.0)
{
    const double resolved_time = gpu_layer_render_time(title, layer, title_time);
    if (!session || !original || !effected || !coverage || !target)
        return original;
    if (!session->adjustment_mix_effect &&
        !ensure_session_shader_effect(
            session, session->adjustment_mix_effect, "core:adjustment-mix",
            "Adjustment mix", gpu_blend_shader_source(kGpuAdjustmentMixEffect),
            "obs-fxm-adjustment-mix.effect",
            &session->adjustment_mix_effect))
        return original;
    struct vec4 clear;
    vec4_zero(&clear);
    if (!begin_gpu_target(target, session->width, session->height, clear))
        return original;
    gs_effect_t *effect = session->adjustment_mix_effect;
    if (gs_eparam_t *param = fxm_effect_param(effect, "originalImage"))
        gs_effect_set_texture(param, original);
    if (gs_eparam_t *param = fxm_effect_param(effect, "effectedImage"))
        gs_effect_set_texture(param, effected);
    if (gs_eparam_t *param = fxm_effect_param(effect, "coverageImage"))
        gs_effect_set_texture(param, coverage);
    /* A bounded backdrop effect is a replacement of the pixels behind the
     * artwork, not another semi-transparent copy of them.  Layer opacity and
     * blend mode belong exclusively to the later artwork composite. */
    const double resolved_opacity = opacity_override >= 0.0
        ? opacity_override
        : gpu_layer_chain_opacity(title, layer, title_time);
    const float amount = bounded_backdrop
        ? 1.0f
        : static_cast<float>(std::clamp(resolved_opacity, 0.0, 1.0));
    set_effect_float_param(effect, "amount", amount);
    set_effect_int_param(effect, "blendMode", static_cast<int>(
        bounded_backdrop ? EffectBlendMode::Normal : layer.blend_mode));
    bool invert_coverage = false;
    for (const LayerEffect &candidate : layer.effects) {
        if (candidate.enabled && candidate.affect_layers_behind && candidate.affect_layers_behind_invert) {
            invert_coverage = true;
            break;
        }
    }
    set_effect_int_param(effect, "coverageInvert", invert_coverage ? 1 : 0);
    const LayerTransitionVisualState transition = evaluate_layer_general_transitions(
        layer.transitions, layer.in_time, layer.out_time,
        gpu_layer_transition_time(title, layer, title_time));
    set_gpu_transition_effect_params(session, effect, transition);
    gs_enable_blending(false);
    while (gs_effect_loop(effect, "Draw"))
        gs_draw_sprite(original, 0, session->width, session->height);
    gs_texrender_end(target);
    gs_texture_t *result = gs_texrender_get_texture(target);
    return result ? result : original;
}

static Vec2Value render_quad_value(const AnimatedVec2Property &prop, float x, float y, double local_time)
{
    if (prop.is_animated() || prop.static_value.x != 0.0 || prop.static_value.y != 0.0)
        return prop.evaluate(local_time);
    return {x, y};
}

static bool layer_has_free_transform_quad(const Layer &layer, double local_time)
{
    const Vec2Value values[] = {
        render_quad_value(layer.transform_quad_tl, layer.transform_quad_tl_x, layer.transform_quad_tl_y, local_time),
        render_quad_value(layer.transform_quad_tr, layer.transform_quad_tr_x, layer.transform_quad_tr_y, local_time),
        render_quad_value(layer.transform_quad_br, layer.transform_quad_br_x, layer.transform_quad_br_y, local_time),
        render_quad_value(layer.transform_quad_bl, layer.transform_quad_bl_x, layer.transform_quad_bl_y, local_time)};
    for (const auto &value : values)
        if (std::abs(value.x) > 0.00001 || std::abs(value.y) > 0.00001) return true;
    return false;
}

static gs_vertbuffer_t *create_free_transform_grid(
    const Layer &layer, uint32_t texture_width, uint32_t texture_height,
    double logical_width, double logical_height, const QPointF &origin,
    double base_box_width, double base_box_height, double raster_sx,
    double raster_sy, double origin_x, double origin_y, double local_time)
{
    /* A coarse fixed grid makes glyph edges visibly kink at cell boundaries,
     * especially when a text layer is compressed into a strong perspective
     * trapezoid.  Use an adaptive grid so each cell covers roughly 20-24
     * source pixels, while keeping the mesh bounded for realtime playback. */
    const int divisions = std::clamp(
        static_cast<int>(std::ceil(std::max(texture_width, texture_height) / 22.0)),
        24, 96);
    const int quads = divisions * divisions;
    gs_vb_data *data = gs_vbdata_create();
    if (!data) return nullptr;
    data->num = static_cast<size_t>(quads * 6);
    data->points = static_cast<vec3 *>(bzalloc(sizeof(vec3) * data->num));
    data->num_tex = 1;
    data->tvarray = static_cast<gs_tvertarray *>(bzalloc(sizeof(gs_tvertarray)));
    if (!data->points || !data->tvarray) { gs_vbdata_destroy(data); return nullptr; }
    data->tvarray[0].width = 2;
    data->tvarray[0].array = bzalloc(sizeof(vec2) * data->num);
    if (!data->tvarray[0].array) { gs_vbdata_destroy(data); return nullptr; }
    auto *uvs = static_cast<vec2 *>(data->tvarray[0].array);

    const Vec2Value qtl = render_quad_value(
        layer.transform_quad_tl, layer.transform_quad_tl_x,
        layer.transform_quad_tl_y, local_time);
    const Vec2Value qtr = render_quad_value(
        layer.transform_quad_tr, layer.transform_quad_tr_x,
        layer.transform_quad_tr_y, local_time);
    const Vec2Value qbr = render_quad_value(
        layer.transform_quad_br, layer.transform_quad_br_x,
        layer.transform_quad_br_y, local_time);
    const Vec2Value qbl = render_quad_value(
        layer.transform_quad_bl, layer.transform_quad_bl_x,
        layer.transform_quad_bl_y, local_time);

    /* Map the unit square to the distorted layer quad with one projective
     * transform.  Bilinear corner-offset interpolation bends horizontal text
     * rows and makes neighboring mesh cells disagree visually.  A homography
     * preserves straight lines, which is the expected behavior for perspective
     * and free-distort transforms. */
    const double x0 = qtl.x;
    const double y0 = qtl.y;
    const double x1 = 1.0 + qtr.x;
    const double y1 = qtr.y;
    const double x2 = 1.0 + qbr.x;
    const double y2 = 1.0 + qbr.y;
    const double x3 = qbl.x;
    const double y3 = 1.0 + qbl.y;

    const double dx1 = x1 - x2;
    const double dx2 = x3 - x2;
    const double dy1 = y1 - y2;
    const double dy2 = y3 - y2;
    const double sxq = x0 - x1 + x2 - x3;
    const double syq = y0 - y1 + y2 - y3;
    const double det = dx1 * dy2 - dx2 * dy1;

    double g = 0.0;
    double h = 0.0;
    if (std::abs(det) > 1.0e-10) {
        g = (sxq * dy2 - dx2 * syq) / det;
        h = (dx1 * syq - sxq * dy1) / det;
    }
    const double a = x1 - x0 + g * x1;
    const double b = x3 - x0 + h * x3;
    const double c = x0;
    const double d = y1 - y0 + g * y1;
    const double e = y3 - y0 + h * y3;
    const double f = y0;

    size_t out = 0;
    auto vertex = [&](double u, double v) {
        const double logical_x = origin.x() + u * logical_width;
        const double logical_y = origin.y() + v * logical_height;
        const double nx = (logical_x + origin_x * base_box_width) /
            std::max(0.0001, base_box_width);
        const double ny = (logical_y + origin_y * base_box_height) /
            std::max(0.0001, base_box_height);

        double denom = g * nx + h * ny + 1.0;
        if (std::abs(denom) < 1.0e-8)
            denom = std::copysign(1.0e-8, denom == 0.0 ? 1.0 : denom);
        const double warped_x = (a * nx + b * ny + c) / denom;
        const double warped_y = (d * nx + e * ny + f) / denom;
        const double dx = (warped_x - nx) * base_box_width /
            std::max(0.000001, raster_sx);
        const double dy = (warped_y - ny) * base_box_height /
            std::max(0.000001, raster_sy);

        vec3_set(&data->points[out],
                 static_cast<float>(u * texture_width + dx),
                 static_cast<float>(v * texture_height + dy), 0.0f);
        vec2_set(&uvs[out], static_cast<float>(u), static_cast<float>(v));
        ++out;
    };
    for (int y = 0; y < divisions; ++y) {
        for (int x = 0; x < divisions; ++x) {
            const double u0 = static_cast<double>(x) / divisions;
            const double v0 = static_cast<double>(y) / divisions;
            const double u1 = static_cast<double>(x + 1) / divisions;
            const double v1 = static_cast<double>(y + 1) / divisions;
            vertex(u0,v0); vertex(u1,v0); vertex(u1,v1);
            vertex(u0,v0); vertex(u1,v1); vertex(u0,v1);
        }
    }
    return gs_vertexbuffer_create(data, 0);
}

static struct matrix4 qmatrix4x4_to_gs(const QMatrix4x4 &source)
{
    struct matrix4 result;
    vec4_set(&result.x, source(0, 0), source(1, 0),
             source(2, 0), source(3, 0));
    vec4_set(&result.y, source(0, 1), source(1, 1),
             source(2, 1), source(3, 1));
    vec4_set(&result.z, source(0, 2), source(1, 2),
             source(2, 2), source(3, 2));
    vec4_set(&result.t, source(0, 3), source(1, 3),
             source(2, 3), source(3, 3));
    return result;
}

static QMatrix4x4 gpu_canvas_camera_model_view(
    const QMatrix4x4 &qt_model_view)
{
    /* Qt projects into Y-up NDC and project_point() explicitly converts that
     * result to the canvas' Y-down coordinates. libobs' gs_perspective/ortho
     * already owns the top-to-bottom viewport convention, so feeding it the
     * unadjusted Qt camera mirrors world translation on Y. Convert only the
     * camera-space Y basis at this API boundary; authored positions, parent
     * matrices, keyframes and editor hit-testing remain consistently Y-down. */
    QMatrix4x4 qt_to_gs_camera;
    qt_to_gs_camera.setToIdentity();
    qt_to_gs_camera.scale(1.0f, -1.0f, 1.0f);
    return qt_to_gs_camera * qt_model_view;
}

static struct matrix4 gpu_qtransform_to_gs_matrix(
    const QTransform &transform)
{
    struct matrix4 result;
    matrix4_identity(&result);
    vec4_set(&result.x,
             static_cast<float>(transform.m11()),
             static_cast<float>(transform.m12()),
             0.0f, static_cast<float>(transform.m13()));
    vec4_set(&result.y,
             static_cast<float>(transform.m21()),
             static_cast<float>(transform.m22()),
             0.0f, static_cast<float>(transform.m23()));
    vec4_set(&result.t,
             static_cast<float>(transform.dx()),
             static_cast<float>(transform.dy()),
             0.0f, static_cast<float>(transform.m33()));
    return result;
}

/* The 3D transform math resolves Asset-local time itself, so it takes the
 * title clock: the cue-persistence hold clock when that applies. Passing
 * gpu_layer_render_time() there would resolve Asset time twice. */
static double gpu_layer_transform_time(const Title &title, const Layer &layer,
                                       double title_time)
{
    return gpu_layer_uses_cue_persistence(title, layer)
        ? cue_persistence_hold_time(title)
        : title_time;
}

/* Loads (or reuses) the GPU textures of an Environment light's map. Returns
 * false while there is no usable map. Needs the graphics context. */
static bool ensure_gpu_environment_map(TitleGpuRenderSession *session,
                                       const std::string &path)
{
    auto &map = session->environment_map;
    const QString file_path = QString::fromUtf8(path.c_str());
    /* Stat the file at most once a second; every lit layer asks per frame. */
    static thread_local qint64 last_check_ms = 0;
    static thread_local std::string last_path;
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    if (!map.key.empty() && path == last_path &&
        now_ms - last_check_ms < 1000)
        return map.radiance && map.irradiance;
    last_check_ms = now_ms;
    last_path = path;
    const QFileInfo info(file_path);
    const std::string key = path + '|' +
        std::to_string(info.lastModified().toMSecsSinceEpoch()) + '|' +
        std::to_string(info.size());
    if (key == map.key)
        return map.radiance && map.irradiance;

    if (map.radiance) gs_texture_destroy(map.radiance);
    if (map.irradiance) gs_texture_destroy(map.irradiance);
    map = {};
    map.key = key;

    QElapsedTimer timer;
    timer.start();
    QString error;
    const auto image = fxm::environment::load_environment_image(
        file_path, &error);
    if (!image || image->radiance.empty()) {
        FXM_LOG_WARNING("Lighting", QStringLiteral(
            "stage=environment-map-load result=failed path=%1 reason=%2")
            .arg(file_path, error));
        return false;
    }
    std::vector<const uint8_t *> levels;
    levels.reserve(image->radiance.size());
    for (const auto &level : image->radiance)
        levels.push_back(reinterpret_cast<const uint8_t *>(
            level.texels.data()));
    const uint8_t *irradiance_data = reinterpret_cast<const uint8_t *>(
        image->irradiance.texels.data());
    map.radiance = gs_texture_create(
        static_cast<uint32_t>(image->radiance.front().width),
        static_cast<uint32_t>(image->radiance.front().height), GS_RGBA16F,
        static_cast<uint32_t>(levels.size()), levels.data(), 0);
    map.irradiance = gs_texture_create(
        static_cast<uint32_t>(image->irradiance.width),
        static_cast<uint32_t>(image->irradiance.height), GS_RGBA16F, 1,
        &irradiance_data, 0);
    if (!map.radiance || !map.irradiance) {
        if (map.radiance) gs_texture_destroy(map.radiance);
        if (map.irradiance) gs_texture_destroy(map.irradiance);
        map.radiance = nullptr;
        map.irradiance = nullptr;
        FXM_LOG_WARNING("Lighting", QStringLiteral(
            "stage=environment-map-load result=texture-create-failed path=%1")
            .arg(file_path));
        return false;
    }
    map.max_lod = static_cast<float>(levels.size() - 1);
    map.irradiance_texels = image->irradiance.texels;
    map.irradiance_width = image->irradiance.width;
    map.irradiance_height = image->irradiance.height;
    FXM_LOG_INFO("Lighting", QStringLiteral(
        "stage=environment-map-load result=ok path=%1 size=%2x%3 mips=%4 ms=%5")
        .arg(file_path).arg(image->radiance.front().width)
        .arg(image->radiance.front().height).arg(levels.size())
        .arg(timer.elapsed()));
    return true;
}

/* The title's lights at a time, evaluated once per draw. */
static const std::array<TitleGpuRenderSession::LightSlot, 4> &gpu_light_slots(
    TitleGpuRenderSession *session, const Title &title, double title_time)
{
    auto &cache = session->light_slots;
    auto &light_slots = cache.lights;
    if (cache.render_serial != 0 &&
        cache.render_serial == session->diagnostics_render_serial &&
        cache.title == &title && cache.title_time == title_time)
        return light_slots;
    light_slots = {};
    std::size_t slot_count = 0;
    auto append_light = [&](const TitleLight &light, const QVector3D &across) {
        if (!light.enabled || slot_count >= light_slots.size())
            return;
        TitleGpuRenderSession::LightSlot &slot = light_slots[slot_count++];
        if (title_light_has_profile(light)) {
            slot.profile = light.ies;
            slot.profile_across = across;
            const std::size_t index = slot_count - 1;
            if (session->ies_profiles[index] != light.ies) {
                /* 16 x 64 samples, two of 12 bits in a number. */
                const std::vector<float> grid = light.ies->grid(16, 64);
                for (std::size_t i = 0; i < 512; ++i)
                    session->ies_table[index * 512 + i] =
                        std::round(std::clamp(grid[i * 2], 0.0f, 1.0f) * 4095.0f) * 4096.0f +
                        std::round(std::clamp(grid[i * 2 + 1], 0.0f, 1.0f) * 4095.0f);
                session->ies_profiles[index] = light.ies;
            }
        }
        slot.type = light.type;
        slot.falloff = light.falloff;
        const Vec3Value position_value = evaluated_light_position(light, title_time);
        const Vec3Value target_value = evaluated_light_target(light, title_time);
        slot.position = QVector3D(static_cast<float>(position_value.x),
                                  static_cast<float>(position_value.y),
                                  static_cast<float>(position_value.z));
        const QVector3D target(static_cast<float>(target_value.x),
                               static_cast<float>(target_value.y),
                               static_cast<float>(target_value.z));
        slot.direction = target - slot.position;
        if (slot.direction.lengthSquared() <= 0.000001f)
            slot.direction = QVector3D(0.0f, 0.0f, 1.0f);
        else
            slot.direction.normalize();
        const uint32_t color = evaluated_light_color(light, title_time);
        const float alpha = static_cast<float>((color >> 24) & 0xFFu) / 255.0f;
        slot.color = QVector3D(
            static_cast<float>((color >> 16) & 0xFFu) / 255.0f,
            static_cast<float>((color >> 8) & 0xFFu) / 255.0f,
            static_cast<float>(color & 0xFFu) / 255.0f);
        slot.intensity = static_cast<float>(std::max(
            0.0, light.intensity.evaluate(title_time) / 100.0)) * alpha;
        slot.source_size = static_cast<float>(std::clamp(
            light.source_size.evaluate(title_time), 0.1, 100000.0));
        /* Falloff start is no longer authored independently. It tracks the
         * emitter Source Size so the lit core and soft source representation
         * stay coherent. */
        slot.falloff_start = slot.source_size;
        slot.falloff_distance = static_cast<float>(std::max(
            0.0001, light.falloff_distance.evaluate(title_time)));
        const double outer_half = std::clamp(
            light.cone_angle.evaluate(title_time), 0.1, 179.0) *
            0.5 * 3.14159265358979323846 / 180.0;
        const double feather = std::clamp(
            light.cone_feather.evaluate(title_time) / 100.0, 0.0, 1.0);
        const double inner_half = outer_half * (1.0 - feather);
        slot.cone_outer_cos = static_cast<float>(std::cos(outer_half));
        slot.cone_inner_cos = static_cast<float>(std::cos(inner_half));
        slot.enabled = slot.intensity > 0.000001f;
    };

    std::size_t authored_light_count = 0;
    for (const auto &light_layer : title.layers) {
        if (!light_layer || light_layer->type != LayerType::Light ||
            !gpu_layer_chain_visible(title, *light_layer, title_time))
            continue;
        TitleLight evaluated = light_layer->light;
        evaluated.id = light_layer->id; evaluated.name = light_layer->name;
        const QMatrix4x4 world = fxm::transform3d::layer_world_matrix(title, *light_layer, title_time);
        const QVector3D across = title_light_has_profile(evaluated)
            ? fxm::transform3d::light_profile_across(evaluated, world, title_time) : QVector3D();
        const QVector3D world_position = world.map(QVector3D(static_cast<float>(evaluated.position.evaluate(title_time).x), static_cast<float>(evaluated.position.evaluate(title_time).y), static_cast<float>(evaluated.position.evaluate(title_time).z)));
        const Vec3Value local_target = evaluated.target.evaluate(title_time);
        const QVector3D world_target = world.map(QVector3D(static_cast<float>(local_target.x), static_cast<float>(local_target.y), static_cast<float>(local_target.z)));
        evaluated.position.static_value = {world_position.x(), world_position.y(), world_position.z()};
        evaluated.position.keyframes.clear();
        evaluated.target.static_value = {world_target.x(), world_target.y(), world_target.z()};
        evaluated.target.keyframes.clear();
        append_light(evaluated, across); ++authored_light_count;
    }
    for (const TitleLight &light : title.lights) { append_light(light, fxm::transform3d::light_profile_across(light, QMatrix4x4(), title_time)); ++authored_light_count; }
    if (authored_light_count == 0 && !title.environment_enabled &&
        title.default_light_enabled &&
        slot_count < light_slots.size()) {
        TitleGpuRenderSession::LightSlot &slot = light_slots[slot_count++];
        slot.type = TitleLightType::Parallel;
        slot.falloff = TitleLightFalloff::None;
        slot.position = QVector3D(static_cast<float>(title.width) * 0.5f,
                                  static_cast<float>(title.height) * 0.5f,
                                  -1000.0f);
        /* From the upper left, so a surface facing the camera keeps its
         * colour without a mirror highlight washing it out. The intensity
         * makes up for the angle. */
        slot.direction = QVector3D(0.35f, 0.45f, 0.82f).normalized();
        slot.color = QVector3D(1.0f, 1.0f, 1.0f);
        slot.intensity = 1.0f / slot.direction.z();
        slot.enabled = true;
    }
    cache.render_serial = session->diagnostics_render_serial;
    cache.title = &title;
    cache.title_time = title_time;
    return light_slots;
}

static bool set_gpu_layer_lighting_params(
    TitleGpuRenderSession *session, gs_effect_t *effect,
    gs_texture_t *fallback_texture, const Title &title, const Layer &layer,
    double title_time, double local_time, const QPointF &origin,
    double logical_width, double logical_height, double sx, double sy,
    double local_z_offset, double transform_time,
    const fxm::object3d::ModelMaterial *model_material = nullptr)
{
    if (!session || !effect || !fallback_texture)
        return false;
    /* A model's own material replaces the layer's material values; the
     * layer still decides lighting and shadows. */
    const fxm::object3d::ModelMaterial *mm = model_material;
    const double specular_value = mm
        ? (mm->has_specular ? mm->specular : 0.5)
        : layer.material_specular.evaluate(local_time);
    const double metallic_value = mm
        ? (mm->has_metallic ? mm->metallic : 0.0)
        : layer.material_metallic.evaluate(local_time);
    const double roughness_value = mm
        ? (mm->has_roughness ? mm->roughness : 0.5)
        : layer.material_roughness.evaluate(local_time);
    const double emission_value = mm
        ? (mm->has_emission || !mm->emission_map.empty()
               ? (mm->emission_strength_edited ? mm->emission_strength : 1.0) : 0.0)
        : layer.material_emissive_intensity.evaluate(local_time);
    double ior_scale = material_ior_reflectance_scale(layer, local_time);
    if (mm) {
        const double ior = mm->has_ior ? std::clamp(mm->ior, 1.0, 4.0) : 1.5;
        ior_scale = ((ior - 1.0) / (ior + 1.0)) * ((ior - 1.0) / (ior + 1.0)) / 0.04;
    }
    const uint32_t emissive = mm
        ? (mm->has_emission ? mm->emission_color : 0xFFFFFFFFu)
        : evaluated_material_emissive_color(layer, local_time);
    const double normal_strength = mm ? mm->normal_strength
                                      : layer.material_normal_strength;

    auto param = [effect](const char *name) {
        return fxm_effect_param(effect, name);
    };
    gs_eparam_t *lighting_enabled = param("lightingEnabled");
    gs_eparam_t *plane_origin = param("planeOrigin");
    gs_eparam_t *plane_axis_u = param("planeAxisU");
    gs_eparam_t *plane_axis_v = param("planeAxisV");
    gs_eparam_t *world_normal = param("worldNormal");
    gs_eparam_t *camera_world_position = param("cameraWorldPosition");
    gs_eparam_t *material_primary = param("materialPrimary");
    gs_eparam_t *material_pbr = param("materialPbr");
    gs_eparam_t *material_emissive = param("materialEmissive");
    gs_eparam_t *environment_uniform = param("environmentUniform");
    gs_eparam_t *environment_radiance = param("environmentRadiance");
    gs_eparam_t *material_atlas = param("materialAtlas");
    gs_eparam_t *material_atlas_info = param("materialAtlasInfo");
    gs_eparam_t *material_map_flags = param("materialMapFlags");
    gs_eparam_t *material_map_flags2 = param("materialMapFlags2");
    gs_eparam_t *material_map_transform = param("materialMapTransform");
    gs_eparam_t *environment_map_enabled = param("environmentMapEnabled");
    gs_eparam_t *environment_map_params = param("environmentMapParams");
    gs_eparam_t *environment_map_tint = param("environmentMapTint");
    if (!environment_radiance || !material_atlas || !material_atlas_info ||
        !material_map_flags || !material_map_flags2 ||
        !material_map_transform || !environment_map_enabled || !environment_map_params ||
        !environment_map_tint)
        return false;
    if (!lighting_enabled || !plane_origin || !plane_axis_u || !plane_axis_v ||
        !world_normal || !camera_world_position || !material_primary ||
        !material_pbr || !material_emissive || !environment_uniform)
        return false;

    const bool enabled = title.lighting_enabled &&
        layer.material_accepts_lights &&
        fxm::transform3d::layer_supports_3d(layer) &&
        fxm::transform3d::layer_or_ancestor_uses_3d(title, layer);
    gs_effect_set_int(lighting_enabled, enabled ? 1 : 0);
    /* Shadeless 3D layers still show their diffuse map. */
    const bool shadeless = !layer.material_accepts_lights &&
        fxm::transform3d::layer_supports_3d(layer) &&
        fxm::transform3d::layer_or_ancestor_uses_3d(title, layer);

    const QMatrix4x4 world = fxm::transform3d::layer_world_matrix(
        title, layer, transform_time);
    const float local_x0 = static_cast<float>(sx * origin.x());
    const float local_y0 = static_cast<float>(sy * origin.y());
    const float local_x1 = local_x0 + static_cast<float>(sx * logical_width);
    const float local_y1 = local_y0 + static_cast<float>(sy * logical_height);
    const float local_z = static_cast<float>(local_z_offset);
    const QVector3D p00 = world.map(QVector3D(local_x0, local_y0, local_z));
    const QVector3D p10 = world.map(QVector3D(local_x1, local_y0, local_z));
    const QVector3D p01 = world.map(QVector3D(local_x0, local_y1, local_z));
    const fxm::transform3d::EvaluatedTransform evaluated =
        fxm::transform3d::evaluate(title, layer, transform_time);

    auto set_vec3 = [](gs_eparam_t *destination, const QVector3D &value) {
        struct vec3 v;
        vec3_set(&v, value.x(), value.y(), value.z());
        gs_effect_set_vec3(destination, &v);
    };
    auto set_vec4 = [](gs_eparam_t *destination, float x, float y,
                       float z, float w) {
        struct vec4 v;
        vec4_set(&v, x, y, z, w);
        gs_effect_set_vec4(destination, &v);
    };
    set_vec3(plane_origin, p00);
    set_vec3(plane_axis_u, p10 - p00);
    set_vec3(plane_axis_v, p01 - p00);
    set_vec3(world_normal, evaluated.world_normal);
    set_vec3(camera_world_position, session->mirror_active
        ? session->mirror_matrix.map(evaluated.camera_position)
        : evaluated.camera_position);
    if (gs_eparam_t *clip_plane = param("mirrorClip"))
        set_vec4(clip_plane, session->mirror_clip.x(),
                 session->mirror_clip.y(), session->mirror_clip.z(),
                 session->mirror_clip.w());

    set_vec4(material_primary,
             static_cast<float>(std::clamp(specular_value, 0.0, 1.0)),
             shadeless ? 1.0f : 0.0f,
             static_cast<float>(ior_scale),
             0.0f);
    set_vec4(material_pbr,
             static_cast<float>(std::clamp(metallic_value, 0.0, 1.0)),
             static_cast<float>(std::clamp(roughness_value, 0.02, 1.0)),
             0.0f,
             static_cast<float>(std::clamp(emission_value, 0.0, 16.0)));
    set_vec4(material_emissive,
             static_cast<float>((emissive >> 16) & 0xFFu) / 255.0f,
             static_cast<float>((emissive >> 8) & 0xFFu) / 255.0f,
             static_cast<float>(emissive & 0xFFu) / 255.0f,
             static_cast<float>((emissive >> 24) & 0xFFu) / 255.0f);
    const auto &light_slots = gpu_light_slots(session, title, title_time);

    {
        /* A loadable map lights the scene; without one the environment adds
         * a uniform colour. Neither takes a light slot. */
        const auto &map = session->environment_map;
        const bool map_ready = title.environment_enabled &&
            !title.environment_path.empty() &&
            ensure_gpu_environment_map(session, title.environment_path) &&
            map.radiance && map.irradiance;
        const std::array<float, 3> radiance =
            title_environment_radiance(title);
        const QVector3D environment(radiance[0], radiance[1], radiance[2]);
        set_vec3(environment_uniform, map_ready ? QVector3D() : environment);
        gs_effect_set_texture(environment_radiance,
            map_ready ? map.radiance : fallback_texture);
        /* A 3D Object shows its diffuse map with scene lighting off too. */
        const TitleGpuRenderSession::MaterialAtlasGpu *atlas =
            enabled || shadeless || layer.type == LayerType::Object3D
                    ? (mm ? ensure_gpu_material_atlas(session, *mm, map_ready)
                          : ensure_gpu_material_atlas(session, layer, map_ready))
                    : nullptr;
        gs_effect_set_texture(material_atlas,
            atlas ? atlas->texture
                  : map_ready ? map.irradiance : fallback_texture);
        set_vec4(material_atlas_info, atlas ? atlas->tile_size : 1.0f,
                 atlas ? atlas->max_lod : 0.0f, atlas ? 1.0f : 0.0f, 0.0f);
        /* Atlas order: diffuse, specular, roughness, metallic, normal. */
        auto has = [atlas](std::size_t index) {
            return atlas && atlas->present[index] ? 1.0f : 0.0f;
        };
        set_vec4(material_map_flags, has(0), has(1), has(2), has(3));
        set_vec4(material_map_flags2, has(4), has(5),
                 static_cast<float>(std::clamp(normal_strength, 0.0, 4.0)),
                 has(6));
        const double box_width =
            std::max(0.0001, eval_box_width(layer, local_time));
        const double box_height =
            std::max(0.0001, eval_box_height(layer, local_time));
        set_vec4(material_map_transform,
            static_cast<float>((sx * origin.x() +
                eval_origin_x(layer, local_time) * box_width) / box_width),
            static_cast<float>((sy * origin.y() +
                eval_origin_y(layer, local_time) * box_height) / box_height),
            static_cast<float>(sx * logical_width / box_width),
            static_cast<float>(sy * logical_height / box_height));
        /* Only the mesh effects declare this. */
        if (gs_eparam_t *box_size = param("materialBoxSize")) {
            struct vec2 value;
            vec2_set(&value, static_cast<float>(box_width),
                     static_cast<float>(box_height));
            gs_effect_set_vec2(box_size, &value);
        }
        /* Only the shadowed effects keep this. */
        if (gs_eparam_t *self_shadow = param("selfShadowId"))
            gs_effect_set_float(self_shadow, layer.material_self_shadow
                ? 0.0f : gpu_shadow_caster_id(title, layer));
        gs_effect_set_int(environment_map_enabled, map_ready ? 1 : 0);
        set_vec4(environment_map_params,
                 static_cast<float>(title.environment_rotation / 360.0),
                 map_ready ? map.max_lod : 0.0f, 0.0f, 0.0f);
        set_vec3(environment_map_tint, map_ready ? environment : QVector3D());
    }

    /* Only on Direct3D: libobs takes no arrays on OpenGL. */
    if (gs_eparam_t *ies_table = param("iesTable"))
        gs_effect_set_val(ies_table, session->ies_table.data(),
                          sizeof(session->ies_table));

    for (std::size_t index = 0; index < light_slots.size(); ++index) {
        const std::string suffix = std::to_string(index);
        gs_eparam_t *position_type = param(
            (std::string("lightPositionType") + suffix).c_str());
        gs_eparam_t *direction_intensity = param(
            (std::string("lightDirectionIntensity") + suffix).c_str());
        gs_eparam_t *color_enabled = param(
            (std::string("lightColorEnabled") + suffix).c_str());
        gs_eparam_t *light_params = param(
            (std::string("lightParams") + suffix).c_str());
        gs_eparam_t *source_size = param(
            (std::string("lightSourceSize") + suffix).c_str());
        gs_eparam_t *falloff = param(
            (std::string("lightFalloff") + suffix).c_str());
        gs_eparam_t *shadow_map = param(
            (std::string("shadowMap") + suffix).c_str());
        gs_eparam_t *shadow_enabled = param(
            (std::string("shadowEnabled") + suffix).c_str());
        gs_eparam_t *shadow_kind = param(
            (std::string("shadowKind") + suffix).c_str());
        gs_eparam_t *shadow_view_projection = param(
            (std::string("shadowViewProj") + suffix).c_str());
        gs_eparam_t *shadow_light_position = param(
            (std::string("shadowLightPosition") + suffix).c_str());
        gs_eparam_t *shadow_basis_right_center_x = param(
            (std::string("shadowBasisRightCenterX") + suffix).c_str());
        gs_eparam_t *shadow_basis_up_center_y = param(
            (std::string("shadowBasisUpCenterY") + suffix).c_str());
        gs_eparam_t *shadow_basis_forward = param(
            (std::string("shadowBasisForward") + suffix).c_str());
        gs_eparam_t *shadow_near = param(
            (std::string("shadowNear") + suffix).c_str());
        gs_eparam_t *shadow_far = param(
            (std::string("shadowFar") + suffix).c_str());
        gs_eparam_t *shadow_projection_span = param(
            (std::string("shadowProjectionSpan") + suffix).c_str());
        gs_eparam_t *shadow_darkness = param(
            (std::string("shadowDarkness") + suffix).c_str());
        gs_eparam_t *shadow_bias = param(
            (std::string("shadowBias") + suffix).c_str());
        gs_eparam_t *shadow_softness = param(
            (std::string("shadowSoftness") + suffix).c_str());
        gs_eparam_t *shadow_texel_size = param(
            (std::string("shadowTexelSize") + suffix).c_str());
        if (!position_type || !direction_intensity || !color_enabled ||
            !light_params || !source_size || !falloff || !shadow_map ||
            !shadow_enabled || !shadow_kind || !shadow_view_projection ||
            !shadow_light_position || !shadow_basis_right_center_x ||
            !shadow_basis_up_center_y || !shadow_basis_forward ||
            !shadow_near || !shadow_far || !shadow_projection_span ||
            !shadow_darkness || !shadow_bias ||
            !shadow_softness || !shadow_texel_size)
            return false;
        const TitleGpuRenderSession::LightSlot &slot = light_slots[index];
        set_vec4(position_type, slot.position.x(), slot.position.y(),
                 slot.position.z(), static_cast<float>(slot.type));
        set_vec4(direction_intensity, slot.direction.x(), slot.direction.y(),
                 slot.direction.z(), slot.intensity);
        set_vec4(color_enabled, slot.color.x(), slot.color.y(), slot.color.z(),
                 slot.enabled ? 1.0f : 0.0f);
        set_vec4(light_params, slot.falloff_start, slot.falloff_distance,
                 slot.cone_outer_cos, slot.cone_inner_cos);
        gs_eparam_t *ies_across = param((std::string("iesAcross") + suffix).c_str());
        gs_eparam_t *ies_span = param((std::string("iesSpan") + suffix).c_str());
        if (ies_across && ies_span) {
            set_vec4(ies_across, slot.profile_across.x(), slot.profile_across.y(),
                     slot.profile_across.z(), slot.profile ? 1.0f : 0.0f);
            set_vec4(ies_span, slot.profile ? slot.profile->low : 0.0f,
                     slot.profile ? slot.profile->high : 0.0f, 0.0f, 0.0f);
        }
        gs_effect_set_float(source_size, slot.source_size);
        gs_effect_set_int(falloff, static_cast<int>(slot.falloff));

        gs_texrender_t *shadow_target = session->shadow_targets[index];
        gs_texture_t *shadow_texture = shadow_target
            ? gs_texrender_get_texture(shadow_target) : nullptr;
        const bool receives_shadow = enabled &&
            layer.dimension_mode == LayerDimensionMode::ThreeD &&
            layer.material_accepts_shadows &&
            session->shadow_map_kind[index] != 0 &&
            session->shadow_map_valid[index] && shadow_texture;
        if (!session->shadow_receiver_binding_logged[index] &&
            layer.dimension_mode == LayerDimensionMode::ThreeD &&
            session->shadow_map_valid[index]) {
            session->shadow_receiver_binding_logged[index] = true;
            FXM_LOG_INFO("Shadows", QStringLiteral(
                "stage=receiver-bind slot=%1 result=%2 layer=%3 acceptsLights=%4 acceptsShadows=%5 mapValid=%6 texture=%7 kind=%8 darkness=%9 bias=%10 softness=%11 sourceSize=%12 light=(%13,%14,%15) plane=(%16,%17,%18)")
                .arg(static_cast<qulonglong>(index))
                .arg(receives_shadow ? QStringLiteral("enabled")
                                     : QStringLiteral("disabled"))
                .arg(QString::fromStdString(layer.name))
                .arg(layer.material_accepts_lights ? 1 : 0)
                .arg(layer.material_accepts_shadows ? 1 : 0)
                .arg(session->shadow_map_valid[index] ? 1 : 0)
                .arg(shadow_texture ? 1 : 0)
                .arg(session->shadow_map_kind[index])
                .arg(session->shadow_darkness[index], 0, 'f', 4)
                .arg(session->shadow_bias[index], 0, 'f', 7)
                .arg(session->shadow_softness[index], 0, 'f', 4)
                .arg(slot.source_size, 0, 'f', 4)
                .arg(session->shadow_light_positions[index].x(), 0, 'f', 3)
                .arg(session->shadow_light_positions[index].y(), 0, 'f', 3)
                .arg(session->shadow_light_positions[index].z(), 0, 'f', 3)
                .arg(p00.x(), 0, 'f', 3)
                .arg(p00.y(), 0, 'f', 3)
                .arg(p00.z(), 0, 'f', 3));
        }
        gs_effect_set_texture(shadow_map,
            receives_shadow ? shadow_texture : fallback_texture);
        gs_effect_set_int(shadow_enabled, receives_shadow ? 1 : 0);
        gs_effect_set_int(shadow_kind,
            receives_shadow ? session->shadow_map_kind[index] : 0);
        const struct matrix4 shadow_matrix = qmatrix4x4_to_gs(
            session->shadow_view_projections[index]);
        gs_effect_set_matrix4(shadow_view_projection, &shadow_matrix);
        set_vec3(shadow_light_position,
                 session->shadow_light_positions[index]);
        set_vec4(shadow_basis_right_center_x,
                 session->shadow_light_rights[index].x(),
                 session->shadow_light_rights[index].y(),
                 session->shadow_light_rights[index].z(),
                 session->shadow_projection_center_x[index]);
        set_vec4(shadow_basis_up_center_y,
                 session->shadow_light_ups[index].x(),
                 session->shadow_light_ups[index].y(),
                 session->shadow_light_ups[index].z(),
                 session->shadow_projection_center_y[index]);
        set_vec3(shadow_basis_forward,
                 session->shadow_light_forwards[index]);
        gs_effect_set_float(shadow_near,
            session->shadow_near_plane[index]);
        gs_effect_set_float(shadow_far,
            session->shadow_far_plane[index]);
        struct vec2 shadow_projection;
        vec2_set(&shadow_projection,
            session->shadow_projection_span_x[index],
            session->shadow_projection_span_y[index]);
        gs_effect_set_vec2(shadow_projection_span, &shadow_projection);
        gs_effect_set_float(shadow_darkness,
            session->shadow_darkness[index]);
        gs_effect_set_float(shadow_bias, session->shadow_bias[index]);
        gs_effect_set_float(shadow_softness,
            session->shadow_softness[index]);
        struct vec2 shadow_texel;
        vec2_set(&shadow_texel,
            1.0f / static_cast<float>(std::max(
                1u, session->shadow_map_width[index])),
            1.0f / static_cast<float>(std::max(
                1u, session->shadow_map_height[index])));
        gs_effect_set_vec2(shadow_texel_size, &shadow_texel);
    }
    return true;
}

static void release_gpu_extrusion_mesh(GpuExtrusionBuffers &mesh,
                                       std::string &key)
{
    if (!mesh.borrowed) {
        if (mesh.vertices)
            gs_vertexbuffer_destroy(mesh.vertices);
        if (mesh.indices)
            gs_indexbuffer_destroy(mesh.indices);
        if (mesh.ao_atlas)
            gs_texture_destroy(mesh.ao_atlas);
    }
    mesh = {};
    key.clear();
}

/* Outline of the solid in layer-local units, including any stroke that grows
 * the shape outwards. */
static QPainterPath gpu_extrusion_outline(const Layer &layer, double local_time,
                                          const QPainterPath &fill)
{
    const double width = eval_outline_width(layer, local_time);
    const int alignment = eval_outline_alignment(layer, local_time);
    if (width <= 0.0 || alignment == 2)
        return fill;
    QPainterPathStroker stroker;
    stroker.setWidth(alignment == 0 ? width * 2.0 : width);
    stroker.setJoinStyle(Qt::MiterJoin);
    return fill.united(stroker.createStroke(fill));
}

/* With `atlas`, every triangle gets its own three vertices so each can carry
 * the atlas position of its tile as a second UV set; without it that set is
 * unused but still present, because the mesh effect always reads it. */
static GpuExtrusionBuffers create_gpu_extrusion_mesh(
    const fxm::extrusion::IndexedMesh &mesh, const QRectF &raster_rect,
    const BakedAmbientOcclusion *atlas = nullptr,
    const fxm::extrusion::IndexedMesh *layout_mesh = nullptr)
{
    const std::vector<fxm::extrusion::SideVertex> &source_vertices = mesh.vertices;
    if (source_vertices.empty() || mesh.indices.empty())
        return {};
    fxm::baked_ao::Layout ao_layout;
    if (atlas)
        ao_layout = fxm::baked_ao::build_layout(
            layout_mesh ? *layout_mesh : mesh, atlas->radius);
    const bool baked = atlas && atlas->valid() && ao_layout.valid() &&
        ao_layout.width == atlas->width && ao_layout.height == atlas->height &&
        mesh.indices.size() % 3 == 0;
    const std::size_t vertex_count =
        baked ? mesh.indices.size() : source_vertices.size();
    gs_vb_data *data = gs_vbdata_create();
    if (!data)
        return {};
    data->num = vertex_count;
    data->points = static_cast<vec3 *>(bzalloc(sizeof(vec3) * data->num));
    data->normals = static_cast<vec3 *>(bzalloc(sizeof(vec3) * data->num));
    data->num_tex = 2;
    data->tvarray = static_cast<gs_tvertarray *>(
        bzalloc(sizeof(gs_tvertarray) * 2));
    for (int set = 0; set < 2; ++set) {
        data->tvarray[set].width = 2;
        data->tvarray[set].array = bzalloc(sizeof(vec2) * data->num);
    }
    auto *uvs = static_cast<vec2 *>(data->tvarray[0].array);
    auto *ao_uvs = static_cast<vec2 *>(data->tvarray[1].array);
    for (std::size_t i = 0; i < vertex_count; ++i) {
        const fxm::extrusion::SideVertex &v =
            baked ? source_vertices[mesh.indices[i]] : source_vertices[i];
        vec3_set(&data->points[i], v.x, v.y, v.z);
        vec3_set(&data->normals[i], v.normal_x, v.normal_y, v.normal_z);
        vec2_set(&uvs[i],
            static_cast<float>((v.sample_x - raster_rect.x()) /
                               raster_rect.width()),
            static_cast<float>((v.sample_y - raster_rect.y()) /
                               raster_rect.height()));
        if (baked) {
            float u = 0.0f, w = 0.0f;
            fxm::baked_ao::corner_uv(ao_layout, i / 3,
                                     static_cast<int>(i % 3), u, w);
            vec2_set(&ao_uvs[i], u, w);
        }
    }
    /* Both buffers take ownership of their data. */
    GpuExtrusionBuffers buffers;
    buffers.vertices = gs_vertexbuffer_create(data, 0);
    if (!buffers.vertices) {
        gs_vbdata_destroy(data);
        return {};
    }
    std::vector<std::uint32_t> sequential;
    if (baked) {
        sequential.resize(vertex_count);
        for (std::size_t i = 0; i < sequential.size(); ++i)
            sequential[i] = static_cast<std::uint32_t>(i);
    }
    const std::vector<std::uint32_t> &index_source =
        baked ? sequential : mesh.indices;
    if (baked) {
        const std::uint8_t *texels = atlas->texels.data();
        buffers.ao_atlas = gs_texture_create(
            static_cast<uint32_t>(atlas->width),
            static_cast<uint32_t>(atlas->height), GS_R8, 1, &texels, 0);
    }
    const std::size_t bytes = index_source.size() * sizeof(std::uint32_t);
    void *indices = bmemdup(index_source.data(), bytes);
    buffers.indices = gs_indexbuffer_create(
        GS_UNSIGNED_LONG, indices, index_source.size(), 0);
    if (!buffers.indices) {
        gs_vertexbuffer_destroy(buffers.vertices);
        if (buffers.ao_atlas)
            gs_texture_destroy(buffers.ao_atlas);
        return {};
    }
    return buffers;
}

/* Authored bevel of a solid, in the same units as the extrusion depth. */
static fxm::extrusion::BevelProfile gpu_extrusion_bevel(
    const Layer &layer, double local_time)
{
    fxm::extrusion::BevelProfile bevel;
    bevel.height = layer.geometry_bevel_enabled
        ? std::clamp(layer.geometry_bevel_depth.evaluate(local_time), 0.0, 100000.0)
        : 0.0;
    bevel.width = bevel.height * std::clamp(
        layer.geometry_bevel_width_percent, 10.0, 400.0) / 100.0;
    bevel.curvature = std::clamp(
        layer.geometry_bevel_curvature, -100.0, 100.0) / 100.0;
    bevel.segments = std::clamp(layer.geometry_bevel_segments, 1, 16);
    bevel.front = layer.geometry_bevel_front;
    bevel.back = layer.geometry_bevel_back;
    bevel.chisel = layer.geometry_bevel_chisel;
    if (layer.geometry_bevel_custom && !bevel.chisel) {
        bevel.curve = fxm::bevel_curve::sanitized(layer.geometry_bevel_curve);
        bevel.curvature = 0.0;
        bevel.sample_straight = layer.geometry_bevel_sample_straight;
        bevel.sample_even = layer.geometry_bevel_sample_even;
    }
    bevel.shade = std::clamp(layer.material_shade_type, 0, 2);
    bevel.facet_angle = std::clamp(layer.geometry_facet_angle, 5.0, 90.0) *
        3.14159265358979323846 / 180.0;
    if (layer.type == LayerType::Chart && !bevel.active()) {
        /* The faces of a chart's solids come from the mesh, because its flat
         * artwork (grid, axes, labels) sits elsewhere. An invisible chamfer
         * makes the mesh carry both caps. */
        bevel.height = 0.02;
        bevel.width = 0.02;
        bevel.curvature = 0.0;
        bevel.segments = 1;
        bevel.front = true;
        bevel.back = true;
        bevel.chisel = false;
        bevel.curve.clear();
    }
    /* One level for every solid, so the bevel looks the same whether it
     * moves or not. */
    bevel.simplify = TitlePreferences::mesh_simplification_level();
    return bevel;
}

/* A glyph's outline with its outward stroke, as its walls are built. */
static QPainterPath gpu_glyph_solid_outline(const QPainterPath &path,
                                            double stroke_pen)
{
    QPainterPath result = path.simplified();
    if (stroke_pen > 0.0) {
        QPainterPathStroker stroker;
        stroker.setWidth(stroke_pen);
        stroker.setJoinStyle(Qt::RoundJoin);
        result = result.united(stroker.createStroke(result));
    }
    return result;
}

/* Walls of one glyph; any thread. 1 unit inside the outline: thin strokes
 * are only a few pixels wide. */
static fxm::extrusion::IndexedMesh gpu_glyph_walls(
    const QPainterPath &solid, double depth,
    const fxm::extrusion::BevelProfile &bevel)
{
    constexpr double kSampleInset = 1.0;
    return fxm::extrusion::index_mesh(
        fxm::extrusion::build_side_walls(solid, depth, kSampleInset, bevel));
}

/* The glyph_wall_cache key of a whole glyph, its path relative to its own
 * corner. */
static std::string gpu_glyph_wall_key(const QPainterPath &relative,
                                      double depth,
                                      const fxm::extrusion::BevelProfile &bevel,
                                      double stroke_pen)
{
    std::ostringstream key_stream;
    key_stream << std::fixed << std::setprecision(3) << depth << '|'
               << bevel.key() << '|' << stroke_pen;
    for (int i = 0; i < relative.elementCount(); ++i) {
        const QPainterPath::Element element = relative.elementAt(i);
        key_stream << '|' << static_cast<int>(element.type) << ','
                   << element.x << ',' << element.y;
    }
    return key_stream.str();
}

/* Glyph walls a clock prebuild finished off the graphics thread join the
 * cache. Graphics thread. */
static void gpu_adopt_prebuilt_glyph_walls(TitleGpuRenderSession *session)
{
    std::vector<std::pair<std::string, fxm::extrusion::IndexedMesh>> ready;
    {
        std::lock_guard lock(session->prebuilt_glyph_walls->mutex);
        ready.swap(session->prebuilt_glyph_walls->ready);
    }
    for (auto &[key, walls] : ready)
        session->glyph_wall_cache.emplace(key, std::move(walls));
}

/* Walls of one captured text raster. Whole glyphs are cached relative to their
 * own corner; only glyphs cut by the text box are rebuilt. */
static fxm::extrusion::IndexedMesh gpu_text_extrusion_walls(
    TitleGpuRenderSession *session, const SolidTextOutline &outline,
    const QRectF &raster_rect, double depth,
    const fxm::extrusion::BevelProfile &bevel)
{

    /* The face shows only what is inside both the text box and the raster, so
     * the walls end there too. One unit allows for antialiased edges. */
    const QRectF visible = outline.clip.intersected(
        raster_rect.adjusted(-1.0, -1.0, 1.0, 1.0));
    fxm::extrusion::IndexedMesh walls;
    if (visible.isEmpty())
        return walls;
    /* Whole glyphs not seen before and glyphs cut by the box are built on
     * all cores; the rest comes from the cache. */
    struct Placed {
        QPainterPath path; /* empty when the cache already has it */
        double stroke_pen = 0.0;
        QPointF corner;
        std::string key;  /* empty for a cut glyph */
        fxm::extrusion::IndexedMesh built;
        bool cut = false;
    };
    /* Roughly 100 MB; a keyframed bevel would otherwise keep every frame of
     * every glyph. */
    constexpr std::size_t kCachedVertices = 2000000;
    std::size_t cached = 0;
    for (const auto &entry : session->glyph_wall_cache)
        cached += entry.second.vertices.size();
    if (cached > kCachedVertices || session->glyph_wall_cache.size() > 2048) {
        session->glyph_wall_cache.clear();
        /* What was built ahead went with it: build it again. */
        session->clock_glyph_prebuild_step.clear();
        session->clock_glyph_prebuild_queued.clear();
    }
    gpu_adopt_prebuilt_glyph_walls(session);

    std::vector<Placed> placed;
    std::vector<std::size_t> jobs;
    std::unordered_set<std::string> queued;
    for (const SolidTextGlyph &glyph : outline.glyphs) {
        const double reach = glyph.stroke_pen * 0.5;
        const QRectF bounds = glyph.path.controlPointRect().adjusted(
            -reach, -reach, reach, reach);
        if (!bounds.intersects(visible))
            continue;
        Placed item;
        item.stroke_pen = glyph.stroke_pen;
        item.cut = !visible.contains(bounds);
        if (item.cut) {
            item.path = glyph.path;
            jobs.push_back(placed.size());
        } else {
            item.corner = bounds.topLeft();
            const QPainterPath relative = glyph.path.translated(-item.corner);
            item.key = gpu_glyph_wall_key(relative, depth, bevel,
                                          glyph.stroke_pen);
            if (!session->glyph_wall_cache.count(item.key) &&
                queued.insert(item.key).second) {
                item.path = relative;
                jobs.push_back(placed.size());
            }
        }
        placed.push_back(std::move(item));
    }

    std::atomic<std::size_t> next {0};
    auto work = [&]() {
        for (std::size_t job = next++; job < jobs.size(); job = next++) {
            Placed &item = placed[jobs[job]];
            QPainterPath solid = gpu_glyph_solid_outline(item.path,
                                                         item.stroke_pen);
            if (item.cut) {
                QPainterPath clip;
                clip.addRect(visible);
                solid = solid.intersected(clip);
            }
            item.built = gpu_glyph_walls(solid, depth, bevel);
        }
    };
    {
        const std::size_t workers = std::min<std::size_t>(
            jobs.size(), std::max(1u, std::thread::hardware_concurrency()));
        std::vector<std::thread> helpers;
        for (std::size_t i = 1; i < workers; ++i)
            helpers.emplace_back(work);
        work();
        for (std::thread &helper : helpers)
            helper.join();
    }
    for (const std::size_t index : jobs) {
        Placed &item = placed[index];
        if (!item.cut)
            session->glyph_wall_cache.emplace(item.key, std::move(item.built));
    }

    std::vector<const fxm::extrusion::IndexedMesh *> parts;
    std::size_t vertex_total = 0, index_total = 0;
    for (const Placed &item : placed) {
        parts.push_back(item.cut ? &item.built
                                 : &session->glyph_wall_cache[item.key]);
        vertex_total += parts.back()->vertices.size();
        index_total += parts.back()->indices.size();
    }
    walls.vertices.reserve(vertex_total);
    walls.indices.reserve(index_total);
    for (std::size_t i = 0; i < placed.size(); ++i) {
        /* Cached glyphs sit relative to their own corner; cut ones do not. */
        const QPointF corner = placed[i].cut ? QPointF() : placed[i].corner;
        const float dx = static_cast<float>(corner.x());
        const float dy = static_cast<float>(corner.y());
        const auto base = static_cast<std::uint32_t>(walls.vertices.size());
        for (fxm::extrusion::SideVertex vertex : parts[i]->vertices) {
            vertex.x += dx;
            vertex.y += dy;
            vertex.sample_x += dx;
            vertex.sample_y += dy;
            walls.vertices.push_back(vertex);
        }
        for (const std::uint32_t index : parts[i]->indices)
            walls.indices.push_back(base + index);
    }
    return walls;
}

/* A Clock shows digits it has not shown before as time goes on, and each new
 * glyph's walls took tens of milliseconds the moment it first appeared (a
 * picture late on air, mostly at the first second changes after a cue).
 * Starting with the first walls a Clock builds, lay it out once per frame at
 * ten other times (hh:mm:ss = kk:kk:kk for k = 0..9, so every digit appears)
 * on the graphics thread, and build the walls of its glyphs not cached yet
 * off it; gpu_text_extrusion_walls() adopts them. Laying out is a fraction
 * of a millisecond; nothing waits for the walls. */
static void prebuild_clock_glyph_walls(
    TitleGpuRenderSession *session, const Layer &layer,
    const QRectF &raster_rect, double depth,
    const fxm::extrusion::BevelProfile &bevel, double local_time)
{
    constexpr int kTimes = 10;
    std::ostringstream solid_key;
    solid_key << layer.id << '|' << std::fixed << std::setprecision(3)
              << depth << '|' << bevel.key();
    int &step = session->clock_glyph_prebuild_step[solid_key.str()];
    if (step >= kTimes)
        return;
    const int k = step++;
    const QDateTime when(QDate::currentDate(), QTime(k, k, k));
    const QDateTime *const previous = t_clock_time_override;
    t_clock_time_override = &when;
    MotionBaseRaster laid_out;
    try {
        laid_out = render_gpu_layer_base_raster(session->title, layer,
                                                local_time + layer.in_time);
    } catch (...) {
        t_clock_time_override = previous;
        return;
    }
    t_clock_time_override = previous;
    if (!laid_out.solid_text)
        return;

    const SolidTextOutline &outline = *laid_out.solid_text;
    const QRectF visible = outline.clip.intersected(
        raster_rect.adjusted(-1.0, -1.0, 1.0, 1.0));
    struct Job {
        std::string key;
        QPainterPath path;
        double stroke_pen = 0.0;
    };
    std::vector<Job> jobs;
    for (const SolidTextGlyph &glyph : outline.glyphs) {
        const double reach = glyph.stroke_pen * 0.5;
        const QRectF bounds = glyph.path.controlPointRect().adjusted(
            -reach, -reach, reach, reach);
        /* Only whole glyphs are cached. */
        if (visible.isEmpty() || !visible.contains(bounds))
            continue;
        const QPainterPath relative = glyph.path.translated(-bounds.topLeft());
        std::string key = gpu_glyph_wall_key(relative, depth, bevel,
                                             glyph.stroke_pen);
        if (session->glyph_wall_cache.count(key) ||
            !session->clock_glyph_prebuild_queued.insert(key).second)
            continue;
        jobs.push_back({std::move(key), relative, glyph.stroke_pen});
    }
    if (jobs.empty())
        return;
    std::thread([jobs = std::move(jobs), depth, bevel,
                 ready = session->prebuilt_glyph_walls]() mutable {
        for (Job &job : jobs) {
            fxm::extrusion::IndexedMesh walls = gpu_glyph_walls(
                gpu_glyph_solid_outline(job.path, job.stroke_pen), depth,
                bevel);
            std::lock_guard lock(ready->mutex);
            ready->ready.emplace_back(std::move(job.key), std::move(walls));
        }
    }).detach();
}

/* ---- Prebuilt chart solids (see ChartMeshPrebuild) ---- */

/* A prebuilt frame is used only within this distance of the drawn time; a
 * tenth of a millisecond moves a growing bar by well under a pixel. */
constexpr double kChartMeshTimeTolerance = 1.0e-4;
/* Frames are planned this far ahead of the drawn time. */
constexpr double kChartMeshHorizon = 4.0;
/* Memory held by prebuilt frames: CPU copies per chart, GPU copies per
 * session. Past the GPU budget a frame is still prebuilt but uploaded when
 * drawn. */
constexpr std::size_t kChartMeshCpuBudget = 384u * 1024u * 1024u;
constexpr std::size_t kChartMeshGpuBudget = 256u * 1024u * 1024u;
constexpr std::size_t kChartMeshMaxFrames = 2400;
/* A chart not drawn for this long gives its frames back. */
constexpr std::chrono::seconds kChartMeshIdle {30};

static std::int64_t chart_mesh_quantum(double time)
{
    return static_cast<std::int64_t>(std::llround(time / kChartMeshTimeTolerance));
}

/* Times at which the chart's solid changes shape on its own: chart
 * transitions and the built-in intro, in layer-local seconds. */
static std::vector<std::pair<double, double>> chart_motion_windows(
    const Layer &layer)
{
    std::vector<std::pair<double, double>> windows;
    if (layer.type != LayerType::Chart)
        return windows;
    const double length = std::max(0.0, layer.out_time - layer.in_time);
    for (const LayerTransition &t : layer.transitions) {
        if (!t.enabled || !layer_transition_type_is_chart(t.type))
            continue;
        const double duration =
            std::clamp(t.duration, 1e-3, std::max(1e-3, length));
        if (t.edge == LayerTransitionEdge::In)
            windows.emplace_back(0.0, duration);
        else
            windows.emplace_back(std::max(0.0, length - duration), length);
    }
    if (layer.chart_animation_style != ChartAnimationStyle::None) {
        const double start = std::max(0.0, layer.chart_animation_delay);
        windows.emplace_back(
            start, start + std::max(0.05, layer.chart_animation_duration));
    }
    return windows;
}

/* The solid of a chart at one time: the same steps as the chart branch of
 * ensure_gpu_extrusion_mesh(), with the live data taken as settled (it is
 * only used while no data transition runs). Safe on any thread. */
static std::shared_ptr<const fxm::extrusion::IndexedMesh>
build_chart_solid_mesh(const Layer &layer, double local_time, int simplify,
                       double &depth)
{
    fxm::chart::ScopedDeterministicDataResolution settled;
    depth = layer.geometry_extrusion_depth.evaluate(local_time);
    if (!(depth > 0.0))
        return nullptr;
    fxm::extrusion::BevelProfile bevel = gpu_extrusion_bevel(layer, local_time);
    bevel.simplify = simplify;
    const double front_z =
        fxm::transform3d::layer_extrusion_front_z(layer, depth);
    const double box_width =
        std::max(0.0001, eval_box_width(layer, local_time));
    const double box_height =
        std::max(0.0001, eval_box_height(layer, local_time));
    const QPainterPath fill =
        fxm::chart::solid_outline(
            layer, QRectF(0.0, 0.0, box_width, box_height), local_time)
            .translated(-eval_origin_x(layer, local_time) * box_width,
                        -eval_origin_y(layer, local_time) * box_height);
    auto mesh = std::make_shared<fxm::extrusion::IndexedMesh>(
        fxm::extrusion::index_mesh(
            fxm::extrusion::build_side_walls(fill, depth, 1.5, bevel)));
    for (fxm::extrusion::SideVertex &vertex : mesh->vertices)
        vertex.z += static_cast<float>(front_z);
    return mesh;
}

static std::size_t chart_mesh_cpu_bytes(const fxm::extrusion::IndexedMesh &mesh)
{
    return mesh.vertices.size() * sizeof(fxm::extrusion::SideVertex) +
           mesh.indices.size() * sizeof(std::uint32_t);
}

static std::size_t chart_mesh_gpu_size(const fxm::extrusion::IndexedMesh &mesh)
{
    /* Position, normal (vec3 are 16 bytes) and one vec2 per vertex. */
    return mesh.vertices.size() * 40u +
           mesh.indices.size() * sizeof(std::uint32_t);
}

static void chart_mesh_worker(std::shared_ptr<ChartMeshWorkerPool> pool)
{
    for (;;) {
        ChartMeshJob job;
        {
            std::unique_lock<std::mutex> lock(pool->mutex);
            pool->wake.wait(lock, [&] { return pool->stop || !pool->jobs.empty(); });
            if (pool->stop)
                return;
            job = std::move(pool->jobs.front());
            pool->jobs.pop_front();
        }
        const std::shared_ptr<ChartMeshPrebuild> target = job.target.lock();
        if (!target)
            continue;
        auto finish = [&]() {
            std::lock_guard<std::mutex> lock(target->mutex);
            target->pending.erase(job.quantum);
        };
        /* Cancelled, or playback has already passed this frame. */
        if (target->cancelled.load() ||
            job.time < target->latest_time.load() - kChartMeshTimeTolerance) {
            finish();
            continue;
        }
        double depth = 0.0;
        std::shared_ptr<const fxm::extrusion::IndexedMesh> mesh;
        try {
            mesh = build_chart_solid_mesh(*target->layer, job.time,
                                          target->simplify, depth);
        } catch (...) {
            mesh = nullptr;
        }
        std::lock_guard<std::mutex> lock(target->mutex);
        target->pending.erase(job.quantum);
        if (!mesh || target->cancelled.load())
            continue;
        ChartMeshFrame frame;
        frame.time = job.time;
        frame.depth = depth;
        frame.bytes = chart_mesh_cpu_bytes(*mesh);
        frame.mesh = std::move(mesh);
        target->bytes += frame.bytes;
        target->frames.emplace(job.quantum, std::move(frame));
    }
}

static void stop_chart_mesh_workers(TitleGpuRenderSession *session)
{
    const std::shared_ptr<ChartMeshWorkerPool> pool = session->chart_mesh_pool;
    if (!pool)
        return;
    {
        std::lock_guard<std::mutex> lock(pool->mutex);
        pool->stop = true;
        pool->jobs.clear();
    }
    pool->wake.notify_all();
    for (std::thread &thread : pool->threads)
        if (thread.joinable())
            thread.join();
    pool->threads.clear();
}

static void release_chart_mesh_prebuild(TitleGpuRenderSession *session,
                                        ChartMeshPrebuild &prebuild)
{
    prebuild.cancelled.store(true);
    std::lock_guard<std::mutex> lock(prebuild.mutex);
    for (auto &entry : prebuild.frames) {
        ChartMeshFrame &frame = entry.second;
        if (frame.gpu) {
            std::string unused;
            release_gpu_extrusion_mesh(frame.gpu, unused);
            session->chart_mesh_gpu_bytes -=
                std::min(session->chart_mesh_gpu_bytes, frame.gpu_bytes);
            frame.gpu_bytes = 0;
        }
    }
    prebuild.frames.clear();
    prebuild.pending.clear();
    prebuild.bytes = 0;
}

/* Graphics thread, at session teardown. */
static void release_chart_mesh_prebuilds(TitleGpuRenderSession *session)
{
    for (auto &entry : session->chart_mesh_prebuilds)
        release_chart_mesh_prebuild(session, *entry.second);
    session->chart_mesh_prebuilds.clear();
    session->chart_mesh_gpu_bytes = 0;
}

static void queue_chart_mesh_jobs(TitleGpuRenderSession *session,
                                  std::vector<ChartMeshJob> jobs)
{
    if (jobs.empty())
        return;
    if (!session->chart_mesh_pool) {
        auto pool = std::make_shared<ChartMeshWorkerPool>();
        /* Leave cores to OBS and the encoder. */
        const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
        const unsigned count = std::clamp(cores / 2u, 1u, 6u);
        for (unsigned i = 0; i < count; ++i)
            pool->threads.emplace_back(chart_mesh_worker, pool);
        session->chart_mesh_pool = pool;
    }
    {
        std::lock_guard<std::mutex> lock(session->chart_mesh_pool->mutex);
        for (ChartMeshJob &job : jobs)
            session->chart_mesh_pool->jobs.push_back(std::move(job));
    }
    session->chart_mesh_pool->wake.notify_all();
}

/* Gives back the frames of charts that have not been drawn for a while. */
static void trim_chart_mesh_prebuilds(TitleGpuRenderSession *session,
                                      std::chrono::steady_clock::time_point now)
{
    for (auto it = session->chart_mesh_prebuilds.begin();
         it != session->chart_mesh_prebuilds.end();) {
        if (now - it->second->last_used > kChartMeshIdle) {
            release_chart_mesh_prebuild(session, *it->second);
            it = session->chart_mesh_prebuilds.erase(it);
        } else {
            ++it;
        }
    }
}

/* Draws a chart's solid from a prebuilt frame when one matches this time, and
 * plans the coming frames. Returns true when raster.extrusion_mesh now holds
 * the frame; false leaves the frame to be built on the spot. */
static bool use_prebuilt_chart_mesh(
    TitleGpuRenderSession *session, TitleGpuRenderSession::LayerRaster &raster,
    const Layer &layer, double local_time, double depth,
    const QRectF &raster_rect)
{
    if (layer.type != LayerType::Chart || layer.id.empty() ||
        raster.content_fingerprint.empty())
        return false;
    const std::vector<std::pair<double, double>> windows =
        chart_motion_windows(layer);
    if (windows.empty())
        return false;
    /* Live data in the middle of a value transition follows the wall clock,
     * not the layer time. */
    if (fxm::chart::transition_active(layer))
        return false;

    const auto now = std::chrono::steady_clock::now();
    trim_chart_mesh_prebuilds(session, now);

    const int simplify = TitlePreferences::mesh_simplification_level();
    std::ostringstream identity_stream;
    identity_stream << raster.content_fingerprint << "|s" << simplify;
    const std::string identity = identity_stream.str();
    std::shared_ptr<ChartMeshPrebuild> &slot =
        session->chart_mesh_prebuilds[layer.id];
    if (!slot || slot->identity != identity) {
        if (slot) {
            /* Nothing may keep drawing the old frames. */
            if (raster.extrusion_mesh.borrowed)
                release_gpu_extrusion_mesh(raster.extrusion_mesh,
                                           raster.extrusion_mesh_key);
            release_chart_mesh_prebuild(session, *slot);
        }
        slot = std::make_shared<ChartMeshPrebuild>();
        slot->identity = identity;
        slot->simplify = simplify;
        slot->layer = std::make_shared<const Layer>(layer);
    }
    const std::shared_ptr<ChartMeshPrebuild> prebuild = slot;
    prebuild->last_used = now;

    /* The playback cadence: the step between the last two drawn times, or
     * the output frame duration until there is one. */
    if (prebuild->last_time >= 0.0) {
        const double delta = local_time - prebuild->last_time;
        if (delta > 0.001 && delta < 0.1)
            prebuild->step = delta;
    }
    const bool moved = std::abs(local_time - prebuild->last_time) >
        kChartMeshTimeTolerance * 0.5;
    prebuild->last_time = local_time;
    prebuild->latest_time.store(local_time);
    const double step = prebuild->step > 0.0 ? prebuild->step
                                             : obs_output_sample_duration();

    auto in_window = [&](double time) {
        for (const auto &window : windows)
            if (time >= window.first - step && time <= window.second + step)
                return true;
        return false;
    };

    /* Plan the frames ahead on this cadence. */
    if (moved) {
        std::vector<ChartMeshJob> jobs;
        double last_end = 0.0;
        for (const auto &window : windows)
            last_end = std::max(last_end, window.second + step);
        const double horizon =
            std::min(local_time + kChartMeshHorizon, last_end);
        {
        std::lock_guard<std::mutex> lock(prebuild->mutex);
        for (int j = 1; prebuild->frames.size() + prebuild->pending.size() <
                            kChartMeshMaxFrames &&
                        prebuild->bytes < kChartMeshCpuBudget;
             ++j) {
            const double time = local_time + step * j;
            if (time > horizon)
                break;
            if (!in_window(time))
                continue;
            const std::int64_t quantum = chart_mesh_quantum(time);
            bool known = prebuild->pending.count(quantum) > 0;
            for (std::int64_t q = quantum - 1; !known && q <= quantum + 1; ++q) {
                const auto found = prebuild->frames.find(q);
                known = found != prebuild->frames.end() &&
                    std::abs(found->second.time - time) <= kChartMeshTimeTolerance;
            }
            if (known)
                continue;
            prebuild->pending.insert(quantum);
            jobs.push_back({prebuild, time, quantum});
        }
        }
        queue_chart_mesh_jobs(session, std::move(jobs));
    }

    /* A frame for this very time? */
    std::lock_guard<std::mutex> lock(prebuild->mutex);
    const std::int64_t quantum = chart_mesh_quantum(local_time);
    ChartMeshFrame *frame = nullptr;
    for (std::int64_t q = quantum - 1; !frame && q <= quantum + 1; ++q) {
        const auto found = prebuild->frames.find(q);
        if (found != prebuild->frames.end() &&
            std::abs(found->second.time - local_time) <= kChartMeshTimeTolerance &&
            std::abs(found->second.depth - depth) <= 1.0e-9)
            frame = &found->second;
    }
    if (!frame || !frame->mesh)
        return false;

    std::ostringstream key_stream;
    key_stream << "prebuilt|" << identity << '|' << quantum << '|'
               << std::setprecision(9) << raster_rect.x() << '|'
               << raster_rect.y() << '|' << raster_rect.width() << '|'
               << raster_rect.height();
    const std::string key = key_stream.str();
    if (raster.extrusion_mesh && raster.extrusion_mesh_key == key)
        return true;

    release_gpu_extrusion_mesh(raster.extrusion_mesh, raster.extrusion_mesh_key);
    /* A frame's own buffers are never replaced while the chart's frames stay
     * valid, since another pass may still hold them this frame. A raster of
     * another size gets an upload of its own. */
    if (frame->gpu && frame->gpu_rect != raster_rect) {
        GpuExtrusionBuffers buffers =
            create_gpu_extrusion_mesh(*frame->mesh, raster_rect);
        if (!buffers)
            return false;
        raster.extrusion_mesh = buffers;
        raster.extrusion_mesh_key = key;
        return true;
    }
    if (!frame->gpu) {
        const std::size_t size = chart_mesh_gpu_size(*frame->mesh);
        GpuExtrusionBuffers buffers =
            create_gpu_extrusion_mesh(*frame->mesh, raster_rect);
        if (!buffers)
            return false;
        if (session->chart_mesh_gpu_bytes + size <= kChartMeshGpuBudget) {
            /* Kept with the frame, so replaying costs nothing. */
            frame->gpu = buffers;
            frame->gpu_rect = raster_rect;
            frame->gpu_bytes = size;
            session->chart_mesh_gpu_bytes += size;
        } else {
            /* Over budget: this upload belongs to the raster alone. */
            raster.extrusion_mesh = buffers;
            raster.extrusion_mesh_key = key;
            return true;
        }
    }
    raster.extrusion_mesh = frame->gpu;
    raster.extrusion_mesh.borrowed = true;
    raster.extrusion_mesh_key = key;
    return true;
}

/* Keeps a frame built on the spot, so a replay of the same times reuses it. */
static void remember_chart_mesh(TitleGpuRenderSession *session,
                                const Layer &layer, double local_time,
                                double depth,
                                const fxm::extrusion::IndexedMesh &walls)
{
    if (layer.type != LayerType::Chart || layer.id.empty())
        return;
    const auto found = session->chart_mesh_prebuilds.find(layer.id);
    if (found == session->chart_mesh_prebuilds.end() || !found->second)
        return;
    ChartMeshPrebuild &prebuild = *found->second;
    bool inside = false;
    for (const auto &window : chart_motion_windows(layer))
        inside = inside || (local_time >= window.first && local_time <= window.second);
    if (!inside)
        return;
    std::lock_guard<std::mutex> lock(prebuild.mutex);
    const std::int64_t quantum = chart_mesh_quantum(local_time);
    if (prebuild.frames.count(quantum) ||
        prebuild.frames.size() >= kChartMeshMaxFrames ||
        prebuild.bytes >= kChartMeshCpuBudget)
        return;
    ChartMeshFrame frame;
    frame.time = local_time;
    frame.depth = depth;
    auto copy = std::make_shared<fxm::extrusion::IndexedMesh>(walls);
    frame.bytes = chart_mesh_cpu_bytes(*copy);
    frame.mesh = std::move(copy);
    prebuild.bytes += frame.bytes;
    prebuild.frames.emplace(quantum, std::move(frame));
}

/* The mesh of a 3D Object layer. The unit mesh is uploaded once; the layer box
 * and the Z size only move uniforms, so resizing rebuilds nothing. */
static bool ensure_gpu_object3d_mesh(
    TitleGpuRenderSession::LayerRaster &raster, const Layer &layer,
    const QRectF &raster_rect, double depth, double local_time)
{
    std::string unit_key;
    const std::shared_ptr<const fxm::object3d::Mesh> unit =
        fxm::object3d::layer_unit_mesh(layer, &unit_key);
    if (!unit || unit->indices.empty())
        return false;
    const double box_width = std::max(0.0001, eval_box_width(layer, local_time));
    const double box_height = std::max(0.0001, eval_box_height(layer, local_time));
    const double left = -eval_origin_x(layer, local_time) * box_width;
    const double top = -eval_origin_y(layer, local_time) * box_height;
    /* A Custom model keeps its own depth; only Scale sizes it. */
    const double size_z = std::max(0.0001, fxm::object3d::layer_mesh_depth(
        layer, box_width, box_height, depth));
    const double front_z =
        fxm::transform3d::layer_extrusion_front_z(layer, size_z);
    raster.mesh_placement.offset = QVector3D(
        static_cast<float>(left + box_width * 0.5),
        static_cast<float>(top + box_height * 0.5),
        static_cast<float>(front_z + size_z * 0.5));
    raster.mesh_placement.scale = QVector3D(
        static_cast<float>(box_width), static_cast<float>(box_height),
        static_cast<float>(size_z));
    raster.mesh_placement.parts = unit->parts;
    /* The UVs pick the fill out of the box part of the raster. */
    raster.mesh_placement.uv = QVector4D(
        static_cast<float>((left - raster_rect.x()) / raster_rect.width()),
        static_cast<float>((top - raster_rect.y()) / raster_rect.height()),
        static_cast<float>(box_width / raster_rect.width()),
        static_cast<float>(box_height / raster_rect.height()));

    std::string key = "object3d|" + unit_key;
    const bool has_atlas = layer.baked_ambient_occlusion &&
        layer.baked_ambient_occlusion->valid();
    if (has_atlas)
        key += "|ao" + layer.baked_ambient_occlusion->signature + "|" +
               std::to_string(static_cast<long long>(std::lround(box_width * 8))) +
               "x" + std::to_string(static_cast<long long>(std::lround(box_height * 8))) +
               "x" + std::to_string(static_cast<long long>(std::lround(size_z * 8)));
    double ao_radius_px = 0.0;
    const bool bake_now = fxm::baked_ao::bake_requested(layer.id, &ao_radius_px);
    if (raster.extrusion_mesh && raster.extrusion_mesh_key == key && !bake_now)
        return true;
    release_gpu_extrusion_mesh(raster.extrusion_mesh, raster.extrusion_mesh_key);
    fxm::extrusion::IndexedMesh mesh;
    mesh.vertices.reserve(unit->vertices.size());
    for (const fxm::object3d::Vertex &v : unit->vertices) {
        fxm::extrusion::SideVertex out;
        out.x = v.x;
        out.y = v.y;
        out.z = v.z;
        out.normal_x = v.nx;
        out.normal_y = v.ny;
        out.normal_z = v.nz;
        out.sample_x = v.u;
        out.sample_y = v.v;
        mesh.vertices.push_back(out);
    }
    mesh.indices = unit->indices;
    /* The occlusion is traced on the mesh as it stands in the layer, the
     * unit mesh scaled by the box and the Z size and moved by the placement. */
    fxm::extrusion::IndexedMesh placed;
    std::shared_ptr<const BakedAmbientOcclusion> atlas;
    if (bake_now || has_atlas) {
        placed = mesh;
        for (fxm::extrusion::SideVertex &vertex : placed.vertices) {
            vertex.x = static_cast<float>(
                raster.mesh_placement.offset.x() +
                vertex.x * raster.mesh_placement.scale.x());
            vertex.y = static_cast<float>(
                raster.mesh_placement.offset.y() +
                vertex.y * raster.mesh_placement.scale.y());
            vertex.z = static_cast<float>(
                raster.mesh_placement.offset.z() +
                vertex.z * raster.mesh_placement.scale.z());
        }
        if (bake_now) {
            std::shared_ptr<const BakedAmbientOcclusion> baked;
            if (!fxm::baked_ao::layer_geometry_is_animated(layer))
                baked = fxm::baked_ao::bake(
                    placed, fxm::baked_ao::radius_for(size_z, ao_radius_px));
            fxm::baked_ao::store_result(layer.id, std::move(baked));
        }
        atlas = fxm::baked_ao::matching_atlas(layer, placed);
        if (!atlas && has_atlas)
            fxm::baked_ao::mark_stale(layer.id);
    }
    raster.extrusion_mesh = create_gpu_extrusion_mesh(
        mesh, QRectF(0.0, 0.0, 1.0, 1.0), atlas.get(), &placed);
    if (!raster.extrusion_mesh)
        return false;
    raster.extrusion_mesh_key = key;
    return true;
}

/* Builds or refreshes the wall mesh of a solid layer. The shadow pass and the
 * colour pass share it. Returns false when the layer has no walls. */
static bool ensure_gpu_extrusion_mesh(
    TitleGpuRenderSession *session,
    TitleGpuRenderSession::LayerRaster &raster, const Layer &layer,
    const QPointF &origin, double logical_width, double logical_height,
    double sx, double sy, double depth, double local_time)
{
    QElapsedTimer fxm_prof_total; fxm_prof_total.start();
    const QRectF raster_rect(sx * origin.x(), sy * origin.y(),
                             std::max(0.0001, sx * logical_width),
                             std::max(0.0001, sy * logical_height));
    raster.mesh_placement = GpuMeshPlacement{};
    if (layer.type == LayerType::Object3D)
        return ensure_gpu_object3d_mesh(raster, layer, raster_rect, depth,
                                        local_time);
    const bool is_shape = layer.type == LayerType::Shape;
    const bool is_chart = layer.type == LayerType::Chart;
    if (!is_shape && !is_chart && !raster.solid_text)
        return false;
    if (is_chart) {
        const bool prebuilt = use_prebuilt_chart_mesh(
            session, raster, layer, local_time, depth, raster_rect);
        /* TEMPORARY profiling (Dev 520-522): prebuilt hits per second. */
        static std::atomic<int> fxm_prof_hits {0}, fxm_prof_misses {0};
        static std::atomic<long long> fxm_prof_window {0};
        (prebuilt ? fxm_prof_hits : fxm_prof_misses)++;
        const long long fxm_prof_now = QDateTime::currentMSecsSinceEpoch();
        long long fxm_prof_start = fxm_prof_window.load();
        if (fxm_prof_start == 0)
            fxm_prof_window.compare_exchange_strong(fxm_prof_start, fxm_prof_now);
        else if (fxm_prof_now - fxm_prof_start >= 1000 &&
                 fxm_prof_window.compare_exchange_strong(fxm_prof_start, fxm_prof_now)) {
            QFile f(QDir::temp().filePath("fxm-mesh-profile.txt"));
            if (f.open(QIODevice::Append | QIODevice::Text)) {
                QTextStream o(&f);
                o << "chart solids last second: prebuilt " << fxm_prof_hits.exchange(0)
                  << ", built on the spot " << fxm_prof_misses.exchange(0)
                  << ", prebuilt GPU MB " << (session->chart_mesh_gpu_bytes >> 20)
                  << Qt::endl;
            }
        }
        if (prebuilt)
            return true;
    }

    const fxm::extrusion::BevelProfile bevel =
        gpu_extrusion_bevel(layer, local_time);
    QPainterPath fill;
    std::ostringstream key_stream;
    const double front_z =
        fxm::transform3d::layer_extrusion_front_z(layer, depth);
    key_stream << std::setprecision(9) << depth << '|' << front_z << '|'
               << bevel.key() << '|'
               << raster_rect.x() << '|' << raster_rect.y() << '|'
               << raster_rect.width() << '|' << raster_rect.height() << '|';
    if (is_shape || is_chart) {
        const double box_width =
            std::max(0.0001, eval_box_width(layer, local_time));
        const double box_height =
            std::max(0.0001, eval_box_height(layer, local_time));
        /* A chart's solid is whatever its bars, slices, areas and lines fill
         * at this moment. */
        const bool outline_cached = is_chart &&
            raster.chart_outline_time == local_time &&
            raster.chart_outline_revision == session->model_revision &&
            raster.chart_outline_box == QSizeF(box_width, box_height) &&
            !raster.chart_outline_key.empty();
        if (outline_cached) {
            fill = raster.chart_outline;
            key_stream << raster.chart_outline_key;
        } else {
            fill = (is_chart
                        ? fxm::chart::solid_outline(
                              layer, QRectF(0.0, 0.0, box_width, box_height),
                              local_time)
                        : painter_layer_shape_path(layer, box_width, box_height))
                       .translated(
                           -eval_origin_x(layer, local_time) * box_width,
                           -eval_origin_y(layer, local_time) * box_height);
            std::ostringstream shape_key;
            shape_key << std::setprecision(9)
                      << (is_chart ? 0.0 : eval_outline_width(layer, local_time))
                      << '|'
                      << (is_chart ? 2 : eval_outline_alignment(layer, local_time));
            for (int i = 0; i < fill.elementCount(); ++i) {
                const QPainterPath::Element element = fill.elementAt(i);
                shape_key << '|' << static_cast<int>(element.type) << ','
                          << element.x << ',' << element.y;
            }
            key_stream << shape_key.str();
            if (is_chart) {
                raster.chart_outline = fill;
                raster.chart_outline_time = local_time;
                raster.chart_outline_revision = session->model_revision;
                raster.chart_outline_box = QSizeF(box_width, box_height);
                raster.chart_outline_key = shape_key.str();
            }
        }
    } else {
        key_stream << "text|" << raster.solid_text->content;
        if (layer.type == LayerType::Clock)
            prebuild_clock_glyph_walls(session, layer, raster_rect, depth,
                                       bevel, local_time);
    }
    if (layer.baked_ambient_occlusion && layer.baked_ambient_occlusion->valid())
        key_stream << "|ao" << layer.baked_ambient_occlusion->signature;
    const std::string key = key_stream.str();
    const double fxm_prof_prep = fxm_prof_total.nsecsElapsed() / 1e6;
    /* A save asked for this layer's occlusion: build the mesh once more and
     * bake it, even when the cached mesh is current. */
    double ao_radius_px = 0.0;
    const bool bake_now = !is_chart &&
        fxm::baked_ao::bake_requested(layer.id, &ao_radius_px);
    if (!raster.extrusion_mesh || raster.extrusion_mesh_key != key || bake_now) {
        QElapsedTimer fxm_prof_build; fxm_prof_build.start();
        release_gpu_extrusion_mesh(raster.extrusion_mesh,
                                   raster.extrusion_mesh_key);
        /* A shape samples 1.5 units inside its outline to clear the
         * antialiased fringe. */
        fxm::extrusion::IndexedMesh walls = (is_shape || is_chart)
            ? fxm::extrusion::index_mesh(fxm::extrusion::build_side_walls(
                  is_chart ? fill
                           : gpu_extrusion_outline(layer, local_time, fill),
                  depth, 1.5, bevel))
            : gpu_text_extrusion_walls(session, *raster.solid_text,
                                       raster_rect, depth, bevel);
        for (fxm::extrusion::SideVertex &vertex : walls.vertices)
            vertex.z += static_cast<float>(front_z);
        if (is_chart)
            remember_chart_mesh(session, layer, local_time, depth, walls);
        const double fxm_prof_walls = fxm_prof_build.nsecsElapsed() / 1e6;
        if (bake_now) {
            std::shared_ptr<const BakedAmbientOcclusion> baked;
            if (!fxm::baked_ao::layer_geometry_is_animated(layer))
                baked = fxm::baked_ao::bake(
                    walls, fxm::baked_ao::radius_for(depth, ao_radius_px));
            fxm::baked_ao::store_result(layer.id, std::move(baked));
        }
        const std::shared_ptr<const BakedAmbientOcclusion> atlas =
            is_chart ? nullptr : fxm::baked_ao::matching_atlas(layer, walls);
        if (!atlas && layer.baked_ambient_occlusion && !is_chart)
            fxm::baked_ao::mark_stale(layer.id);
        raster.extrusion_mesh =
            create_gpu_extrusion_mesh(walls, raster_rect, atlas.get());
        {
            QFile f(QDir::temp().filePath("fxm-mesh-profile.txt"));
            if (f.open(QIODevice::Append | QIODevice::Text)) {
                QTextStream o(&f);
                o << "prep " << fxm_prof_prep << " ms, walls+index " << fxm_prof_walls
                  << " ms, upload " << (fxm_prof_build.nsecsElapsed() / 1e6 - fxm_prof_walls)
                  << " ms, verts " << walls.vertices.size() << " idx " << walls.indices.size()
                  << " seg " << bevel.segments << Qt::endl;
            }
        }
        if (!raster.extrusion_mesh)
            return false;
        raster.extrusion_mesh_key = key;
    }

    return true;
}

/* A layer samples shadow maps when a slot is valid for this frame. Matches
 * set_gpu_layer_lighting_params(). */
static bool gpu_layer_receives_shadow_map(
    const TitleGpuRenderSession *session, const Layer &layer, bool lit)
{
    if (!lit || layer.dimension_mode != LayerDimensionMode::ThreeD ||
        !layer.material_accepts_shadows)
        return false;
    for (std::size_t index = 0; index < session->shadow_targets.size();
         ++index) {
        if (session->shadow_map_valid[index] &&
            session->shadow_map_kind[index] != 0)
            return true;
    }
    return false;
}

/* How a scene lies on a surface of this size, in units of the title: 0..1 of
 * the surface shows `span` of the scene, moved by `shift` (flux::render::Card).
 * With the scene masks' layout, in source-registration.inc. */
static void scene_surface_fit(const TitleGpuRenderSession::SceneSurfacePicture &picture, double width, double height,
                              float &span_x, float &span_y, float &shift_x, float &shift_y);

/* What the editor shows on a surface, as on a scene mask: an opaque picture
 * with its name. Null on failure. */
static gs_texture_t *surface_placeholder(TitleGpuRenderSession *session, const fxm::object3d::SceneSurface &surface,
                                         double width, double height)
{
    const double larger = std::max({width, height, 1.0});
    const int w = std::max(16, int(std::lround(width / larger * 1280.0)));
    const int h = std::max(16, int(std::lround(height / larger * 1280.0)));
    const std::string key = surface.name + '|' + std::to_string(w) + 'x' + std::to_string(h) + '|' +
                            std::to_string(scene_mask_placeholder_color());
    TitleGpuRenderSession::SurfacePlaceholder &made = session->surface_placeholders[surface.id];
    if (made.texture && made.key == key)
        return made.texture;
    gs_texture_destroy(made.texture);
    made = {};
    QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    cairo_surface_t *target = cairo_image_surface_create_for_data(image.bits(), CAIRO_FORMAT_ARGB32, w, h,
                                                                  int(image.bytesPerLine()));
    cairo_t *cr = cairo_create(target);
    Layer named;
    named.name = surface.name;
    paint_scene_mask_placeholder_art(cr, named, 0.0, 0.0, w, h, true);
    cairo_destroy(cr);
    cairo_surface_destroy(target);
    const uint8_t *data = image.constBits();
    made.texture = gs_texture_create(uint32_t(w), uint32_t(h), GS_BGRA, 1, &data, 0);
    made.key = key;
    return made.texture;
}

/* Width and height of a surface laid flat, in title units: how long 0..1 of
 * its uv is, as Flux Render measures it (GpuScene::surfaceSize). */
static QSizeF gpu_surface_size(TitleGpuRenderSession *session, const std::string &id, const Layer &layer,
                               const fxm::object3d::MeshPart *part, const QVector3D &scale)
{
    std::string key;
    const std::shared_ptr<const fxm::object3d::Mesh> mesh = fxm::object3d::layer_unit_mesh(layer, &key);
    if (!mesh)
        return {};
    TitleGpuRenderSession::SurfaceBox &box = session->surface_boxes[id];
    if (box.mesh == key && box.scale == scale)
        return box.size;
    const std::size_t first = part ? part->first_index : 0;
    const std::size_t end = std::min(mesh->indices.size(), first + (part ? part->index_count : mesh->indices.size()));
    double across = 0.0, down = 0.0, share = 0.0;
    for (std::size_t i = first; i + 2 < end; i += 3) {
        const auto &a = mesh->vertices[mesh->indices[i]], &b = mesh->vertices[mesh->indices[i + 1]],
                   &c = mesh->vertices[mesh->indices[i + 2]];
        const double u1 = b.u - a.u, v1 = b.v - a.v, u2 = c.u - a.u, v2 = c.v - a.v;
        const double area = u1 * v2 - u2 * v1;
        if (std::abs(area) < 1e-12 || a.u < -0.5)
            continue;
        const QVector3D e1 = QVector3D(float(b.x - a.x), float(b.y - a.y), float(b.z - a.z)) * scale;
        const QVector3D e2 = QVector3D(float(c.x - a.x), float(c.y - a.y), float(c.z - a.z)) * scale;
        across += std::abs(area) * ((e1 * float(v2) - e2 * float(v1)) / float(area)).length();
        down += std::abs(area) * ((e2 * float(u1) - e1 * float(u2)) / float(area)).length();
        share += std::abs(area);
    }
    box = {key, scale, share > 0.0 ? QSizeF(across / share, down / share) : QSizeF()};
    return box.size;
}

/* The scene on a surface, for the pass that lays it on. */
struct GpuSurfacePicture {
    gs_texture_t *texture = nullptr; /* null: dark */
    float span_x = 1.0f, span_y = 1.0f, shift_x = 0.0f, shift_y = 0.0f;
};

/* Returns false while the effect is still compiling. */
static bool draw_gpu_extrusion_walls(
    TitleGpuRenderSession *session,
    TitleGpuRenderSession::LayerRaster &raster, const Title &title,
    const Layer &layer, gs_texture_t *texture, const QPointF &origin,
    double logical_width, double logical_height, double sx, double sy,
    double depth, double title_time, double local_time, double transform_time,
    float weight, const LayerTransitionVisualState &transition,
    gs_texture_t *projected_mask, MaskMode projected_mask_mode,
    const struct matrix4 &model_view)
{
    const bool shadowed = gpu_layer_receives_shadow_map(
        session, layer,
        title.lighting_enabled && layer.material_accepts_lights);
    gs_effect_t *&effect_slot = shadowed
        ? session->shadowed_extrusion_effect : session->extrusion_effect;
    if (!effect_slot &&
        !ensure_session_shader_effect(
            session, effect_slot,
            shadowed ? "core:shadowed-extrusion-mesh" : "core:extrusion-mesh",
            shadowed ? "GPU shadowed extrusion" : "GPU extrusion",
            gpu_extrusion_mesh_effect_source(shadowed),
            shadowed ? "obs-fxm-gpu-shadowed-extrusion-mesh.effect"
                     : "obs-fxm-gpu-extrusion-mesh.effect",
            &effect_slot))
        return false;
    gs_effect_t *effect = effect_slot;
    if (!ensure_gpu_extrusion_mesh(
            session, raster, layer, origin, logical_width, logical_height, sx,
            sy, depth, local_time))
        return true;

    /* A model with its own materials is drawn one material at a time. */
    const bool model_materials =
        fxm::object3d::layer_uses_model_materials(layer);
    fxm::object3d::ModelInfo model_info;
    if (model_materials)
        model_info = fxm::object3d::read_layer_model_info(layer);
    static const fxm::object3d::ModelMaterial kPlainMaterial;
    auto draw_part = [&](const fxm::object3d::ModelMaterial *material,
                         std::uint32_t first_index, std::uint32_t index_count,
                         bool whole, const GpuSurfacePicture *live = nullptr) -> bool {
    gs_eparam_t *image = fxm_effect_param(effect, "image");
    gs_eparam_t *weight_param = fxm_effect_param(effect, "weight");
    gs_eparam_t *mask = fxm_effect_param(effect, "postProjectionMask");
    gs_eparam_t *mask_enabled =
        fxm_effect_param(effect, "postProjectionMaskEnabled");
    gs_eparam_t *mask_mode =
        fxm_effect_param(effect, "postProjectionMaskMode");
    const std::array<const char *, 7> basis_names {
        "meshOrigin", "meshAxisX", "meshAxisY", "meshAxisZ",
        "meshNormalX", "meshNormalY", "meshNormalZ"};
    std::array<gs_eparam_t *, 7> basis_params {};
    for (std::size_t i = 0; i < basis_names.size(); ++i) {
        basis_params[i] = fxm_effect_param(effect, basis_names[i]);
        if (!basis_params[i])
            return false;
    }
    if (!image || !weight_param || !mask || !mask_enabled || !mask_mode ||
        !set_gpu_layer_lighting_params(
            session, effect, texture, title, layer, title_time, local_time,
            origin, logical_width, logical_height, sx, sy, 0.0,
            transform_time,
            model_materials ? (material ? material : &kPlainMaterial) : nullptr))
        return false;
    const bool use_mask =
        projected_mask && projected_mask_mode != MaskMode::None;
    gs_eparam_t *raster_size = fxm_effect_param(effect, "meshRasterSize");
    gs_eparam_t *unfold = fxm_effect_param(effect, "meshUnfold");
    if (!raster_size || !unfold)
        return false;
    /* Extrusion walls unfold the face artwork and maps outwards; a 3D
     * Object's UVs already say where everything goes. */
    gs_effect_set_float(unfold,
                        layer.type == LayerType::Object3D ? 0.0f : 1.0f);
    struct vec2 raster_value;
    vec2_set(&raster_value,
             static_cast<float>(std::max(0.0001, sx * logical_width)),
             static_cast<float>(std::max(0.0001, sy * logical_height)));
    gs_effect_set_vec2(raster_size, &raster_value);
    gs_eparam_t *mesh_scale = fxm_effect_param(effect, "meshScale");
    gs_eparam_t *mesh_offset = fxm_effect_param(effect, "meshOffset");
    gs_eparam_t *mesh_uv = fxm_effect_param(effect, "meshUvTransform");
    if (!mesh_scale || !mesh_offset || !mesh_uv)
        return false;
    {
        const GpuMeshPlacement &placement = raster.mesh_placement;
        struct vec3 value;
        vec3_set(&value, placement.scale.x(), placement.scale.y(),
                 placement.scale.z());
        gs_effect_set_vec3(mesh_scale, &value);
        vec3_set(&value, placement.offset.x(), placement.offset.y(),
                 placement.offset.z());
        gs_effect_set_vec3(mesh_offset, &value);
        struct vec4 uv_value;
        vec4_set(&uv_value, placement.uv.x(), placement.uv.y(),
                 placement.uv.z(), placement.uv.w());
        gs_effect_set_vec4(mesh_uv, &uv_value);
    }
    {
        const bool has_ao = raster.extrusion_mesh.ao_atlas != nullptr;
        if (gs_eparam_t *ao_atlas = fxm_effect_param(effect, "aoAtlas"))
            gs_effect_set_texture(ao_atlas, raster.extrusion_mesh.ao_atlas);
        if (gs_eparam_t *ao_amount = fxm_effect_param(effect, "aoAmount"))
            gs_effect_set_float(ao_amount, has_ao ? 1.0f : 0.0f);
    }
    gs_effect_set_texture(image, texture);
    gs_effect_set_float(weight_param,
        weight * static_cast<float>(material && material->has_alpha
                                        ? std::clamp(material->alpha, 0.0, 1.0)
                                        : 1.0));
    if (gs_eparam_t *tint = fxm_effect_param(effect, "meshTint")) {
        /* A texture shows as it is, but for a colour chosen in Flux;
         * without one the material colour. */
        float r = 1.0f, g = 1.0f, b = 1.0f;
        if (material && material->has_diffuse_color &&
            (material->diffuse_map.empty() || material->diffuse_edited)) {
            r = static_cast<float>((material->diffuse_color >> 16) & 0xFFu) / 255.0f;
            g = static_cast<float>((material->diffuse_color >> 8) & 0xFFu) / 255.0f;
            b = static_cast<float>(material->diffuse_color & 0xFFu) / 255.0f;
        }
        struct vec4 value;
        vec4_set(&value, r, g, b, 1.0f);
        gs_effect_set_vec4(tint, &value);
    }
    if (gs_eparam_t *replace = fxm_effect_param(effect, "meshTintReplace"))
        gs_effect_set_float(replace, model_materials ? 1.0f : 0.0f);
    gs_effect_set_texture(mask, use_mask ? projected_mask : texture);
    gs_effect_set_int(mask_enabled, use_mask ? 1 : 0);
    gs_effect_set_int(mask_mode, static_cast<int>(projected_mask_mode));
    set_gpu_transition_effect_params(session, effect, transition);
    set_gpu_depth_output_param(session, effect);
    const QMatrix4x4 world = fxm::transform3d::layer_world_matrix(
        title, layer, transform_time);
    /* Normals follow the inverse transpose, so non-uniform scale stays
     * perpendicular to the wall. */
    const QMatrix4x4 normal_world = world.inverted().transposed();
    const std::array<QVector3D, 7> basis {
        world.map(QVector3D(0.0f, 0.0f, 0.0f)),
        world.mapVector(QVector3D(1.0f, 0.0f, 0.0f)),
        world.mapVector(QVector3D(0.0f, 1.0f, 0.0f)),
        world.mapVector(QVector3D(0.0f, 0.0f, 1.0f)),
        normal_world.mapVector(QVector3D(1.0f, 0.0f, 0.0f)),
        normal_world.mapVector(QVector3D(0.0f, 1.0f, 0.0f)),
        normal_world.mapVector(QVector3D(0.0f, 0.0f, 1.0f))};
    for (std::size_t i = 0; i < basis.size(); ++i) {
        struct vec3 value;
        vec3_set(&value, basis[i].x(), basis[i].y(), basis[i].z());
        gs_effect_set_vec3(basis_params[i], &value);
    }

    if (live) {
        gs_eparam_t *placed = fxm_effect_param(effect, "surfacePicture");
        gs_eparam_t *dark = fxm_effect_param(effect, "surfaceDark");
        gs_eparam_t *texels = fxm_effect_param(effect, "surfaceTexels");
        if (!placed || !dark || !texels)
            return false;
        struct vec4 place;
        vec4_set(&place, live->span_x, live->span_y, live->shift_x, live->shift_y);
        gs_effect_set_vec4(placed, &place);
        gs_effect_set_float(dark, live->texture ? 0.0f : 1.0f);
        struct vec2 size;
        vec2_set(&size, live->texture ? float(gs_texture_get_width(live->texture)) : 1.0f,
                 live->texture ? float(gs_texture_get_height(live->texture)) : 1.0f);
        gs_effect_set_vec2(texels, &size);
        if (live->texture)
            gs_effect_set_texture(image, live->texture);
    }

    gs_matrix_push();
    gs_matrix_set(&model_view);
    while (gs_effect_loop(effect, live ? "Surface" : "Mesh")) {
        if (whole)
            raster.extrusion_mesh.draw();
        else
            raster.extrusion_mesh.draw_range(first_index, index_count);
    }
    gs_matrix_pop();
    return true;
    };
    const std::vector<fxm::object3d::MeshPart> &parts = raster.mesh_placement.parts;
    /* The surfaces that show a scene. Not in the passes that write depth. */
    std::vector<fxm::object3d::SceneSurface> surfaces;
    using SurfaceDraw = TitleGpuRenderSession::SurfaceDraw;
    const bool scene_only = session->surface_draw == SurfaceDraw::SceneOnly;
    const bool as_depth = session->depth_output[0] >= 0.5f;
    if (layer_has_scene_surface(layer) && (scene_only || !as_depth) &&
        session->surface_draw != SurfaceDraw::WithoutScene &&
        (!session->scene_surfaces.empty() || session->scene_mask_placeholder_preview_enabled))
        surfaces = fxm::object3d::scene_surfaces(layer);
    const auto draw_surface = [&](const fxm::object3d::ModelMaterial *material,
                                  const fxm::object3d::MeshPart *part) -> bool {
        for (const fxm::object3d::SceneSurface &surface : surfaces) {
            if (surface.material != (material ? material->material_name : std::string()))
                continue;
            const auto shown = session->scene_surfaces.find(surface.id);
            const bool chosen = shown != session->scene_surfaces.end();
            if (!chosen && (scene_only || !session->scene_mask_placeholder_preview_enabled))
                return true;
            GpuSurfacePicture live;
            if (as_depth)
                return draw_part(material, part ? part->first_index : 0, part ? part->index_count : 0, !part, &live);
            const QMatrix4x4 world = fxm::transform3d::layer_world_matrix(title, layer, transform_time);
            const QVector3D &unit = raster.mesh_placement.scale;
            const QSizeF size = gpu_surface_size(
                session, surface.id, layer, part,
                QVector3D(world.mapVector(QVector3D(unit.x(), 0.0f, 0.0f)).length(),
                          world.mapVector(QVector3D(0.0f, unit.y(), 0.0f)).length(),
                          world.mapVector(QVector3D(0.0f, 0.0f, unit.z())).length()));
            if (size.isEmpty())
                return true;
            live.texture = chosen ? shown->second.texture
                                  : surface_placeholder(session, surface, size.width(), size.height());
            if (chosen && live.texture)
                scene_surface_fit(shown->second, size.width(), size.height(), live.span_x, live.span_y,
                                  live.shift_x, live.shift_y);
            return draw_part(material, part ? part->first_index : 0, part ? part->index_count : 0, !part, &live);
        }
        return true;
    };
    if (!model_materials || parts.empty())
        return (scene_only || draw_part(nullptr, 0, 0, true)) && draw_surface(nullptr, nullptr);
    for (const fxm::object3d::MeshPart &part : parts) {
        const fxm::object3d::ModelMaterial *material =
            part.material >= 0 &&
                    part.material < static_cast<int>(model_info.materials.size())
                ? &model_info.materials[static_cast<std::size_t>(part.material)]
                : nullptr;
        if ((!scene_only && !draw_part(material, part.first_index, part.index_count, false)) ||
            !draw_surface(material, &part))
            return false;
    }
    return true;
}

static bool draw_gpu_layer_texture(TitleGpuRenderSession *session,
                                   TitleGpuRenderSession::LayerRaster *raster_entry,
                                   const Title &title,
                                   const Layer &layer,
                                   gs_texture_t *texture,
                                   const QPointF &origin,
                                   uint32_t texture_width,
                                   uint32_t texture_height,
                                   double logical_width,
                                   double logical_height,
                                   const QRectF &image_clip_rect,
                                   double base_box_width,
                                   double base_box_height,
                                   double title_time,
                                   float weight,
                                   bool hardware_depth = false,
                                   gs_texture_t *post_projection_mask = nullptr,
                                   MaskMode post_projection_mask_mode = MaskMode::None,
                                   double back_cap_depth = 0.0)
{
    const double resolved_time = gpu_layer_render_time(title, layer, title_time);
    if (!session || !texture || weight <= 0.0f)
        return false;
    /* Real extrusion: first a complete draw of the back face and the walls,
     * then this call draws the front face. libobs clears effect parameters
     * after each pass, so the two faces cannot share one parameter setup. It
     * needs the native depth pass. */
    const double face_local_time =
        std::max(0.0, resolved_time - layer.in_time);
    const bool solid = hardware_depth && raster_entry &&
        !layer_has_free_transform_quad(layer, face_local_time) &&
        fxm::transform3d::layer_has_extrusion(
            title, layer,
            gpu_layer_transform_time(title, layer, title_time)) &&
        (layer.type == LayerType::Shape || layer.type == LayerType::Chart ||
         layer.type == LayerType::Object3D || raster_entry->solid_text);
    /* A 3D Object is only its mesh; its raster is the fill the UVs sample,
     * never a flat face. */
    if (layer.type == LayerType::Object3D && !solid)
        return true;
    /* A chart's solids get both faces from the mesh. The flat artwork (grid,
     * axes, labels, legend) is drawn once, on the plane the extrusion
     * direction names: behind the front bevel for Backwards, the layer plane
     * for Center, and the back face for Forwards. Solids stand in front of it
     * where they overlap. */
    const bool chart_solid = solid && layer.type == LayerType::Chart;
    double chart_plane = 0.0;
    if (chart_solid) {
        constexpr double kClear = 0.05; /* keeps the plane off a cap */
        const fxm::extrusion::BevelProfile bevel =
            gpu_extrusion_bevel(layer, face_local_time);
        if (layer.geometry_extrusion_direction == 0)
            chart_plane = std::max(kClear, bevel.front ? bevel.height : 0.0);
        else if (layer.geometry_extrusion_direction == 2)
            chart_plane = kClear;
    }
    /* Local Z of the face drawn by this call. */
    const double face_z = chart_solid
        ? chart_plane
        : solid
        ? fxm::transform3d::layer_extrusion_front_z(
              layer, layer.geometry_extrusion_depth.evaluate(face_local_time)) +
              std::max(0.0, back_cap_depth)
        : std::max(0.0, back_cap_depth);
    if (solid && back_cap_depth <= 0.0 &&
        !draw_gpu_layer_texture(
            session, raster_entry, title, layer, texture, origin,
            texture_width, texture_height, logical_width, logical_height,
            image_clip_rect, base_box_width, base_box_height, title_time,
            weight, hardware_depth, post_projection_mask,
            post_projection_mask_mode,
            layer.geometry_extrusion_depth.evaluate(face_local_time)))
        return false;
    /* The material effect: lit layers, and shadeless ones with a diffuse
     * map to show. */
    const bool lighting_enabled =
        (layer.material_accepts_lights
             ? title.lighting_enabled
             : !layer.material_diffuse_map.empty()) &&
        fxm::transform3d::layer_supports_3d(layer) &&
        fxm::transform3d::layer_or_ancestor_uses_3d(title, layer);
    /* Slots and shadow validity match set_gpu_layer_lighting_params(). */
    const bool receives_shadow_map = gpu_layer_receives_shadow_map(
        session, layer, lighting_enabled && layer.material_accepts_lights);
    gs_effect_t *&effect_slot = receives_shadow_map
        ? session->shadowed_lit_copy_effect
        : (lighting_enabled ? session->lit_copy_effect : session->copy_effect);
    const char *effect_id = receives_shadow_map
        ? "core:shadowed-lit-layer-copy"
        : (lighting_enabled ? "core:lit-layer-copy" : "core:layer-copy");
    const char *effect_label = receives_shadow_map
        ? "GPU shadowed layer copy"
        : (lighting_enabled ? "GPU lit layer copy" : "GPU layer copy");
    const char *effect_source = lighting_enabled
        ? gpu_lit_layer_copy_effect_source(receives_shadow_map)
        : kGpuLayerCopyEffect;
    const char *effect_file = receives_shadow_map
        ? "obs-fxm-gpu-shadowed-lit-layer-copy.effect"
        : (lighting_enabled ? "obs-fxm-gpu-lit-layer-copy.effect"
                            : "obs-fxm-gpu-layer-copy.effect");
    if (!effect_slot &&
        !ensure_session_shader_effect(
            session, effect_slot, effect_id, effect_label, effect_source,
            effect_file, &effect_slot))
        return false;
    gs_effect_t *layer_effect = effect_slot;
    gs_eparam_t *image = fxm_effect_param(layer_effect, "image");
    gs_eparam_t *weight_param = fxm_effect_param(layer_effect, "weight");
    gs_eparam_t *clip_enabled = fxm_effect_param(layer_effect, "imageClipEnabled");
    gs_eparam_t *clip_rect = fxm_effect_param(layer_effect, "imageClipRect");
    gs_eparam_t *corner_radii = fxm_effect_param(layer_effect, "imageCornerRadii");
    gs_eparam_t *logical_size = fxm_effect_param(layer_effect, "imageLogicalSize");
    gs_eparam_t *source_texel_size = fxm_effect_param(layer_effect, "sourceTexelSize");
    gs_eparam_t *image_scale_filter = fxm_effect_param(layer_effect, "imageScaleFilter");
    gs_eparam_t *projected_mask = fxm_effect_param(
        layer_effect, "postProjectionMask");
    gs_eparam_t *projected_mask_enabled = fxm_effect_param(
        layer_effect, "postProjectionMaskEnabled");
    gs_eparam_t *projected_mask_mode_param = fxm_effect_param(
        layer_effect, "postProjectionMaskMode");
    if (!image || !weight_param || !clip_enabled || !clip_rect ||
        !corner_radii || !logical_size || !source_texel_size ||
        !image_scale_filter || !projected_mask ||
        !projected_mask_enabled || !projected_mask_mode_param)
        return false;
    gs_effect_set_texture(image, texture);
    gs_effect_set_float(weight_param, weight);
    struct vec2 source_texel_value;
    vec2_set(&source_texel_value,
             1.0f / static_cast<float>(std::max(1u, texture_width)),
             1.0f / static_cast<float>(std::max(1u, texture_height)));
    gs_effect_set_vec2(source_texel_size, &source_texel_value);
    gs_effect_set_int(image_scale_filter, layer_type_is_image_like(layer.type)
        ? static_cast<int>(layer.scale_filter)
        : static_cast<int>(ImageScaleFilter::Bilinear));
    const bool use_projected_mask = post_projection_mask &&
        post_projection_mask_mode != MaskMode::None;
    gs_effect_set_texture(projected_mask, use_projected_mask
        ? post_projection_mask : texture);
    gs_effect_set_int(projected_mask_enabled, use_projected_mask ? 1 : 0);
    gs_effect_set_int(projected_mask_mode_param,
                      static_cast<int>(post_projection_mask_mode));
    const LayerTransitionVisualState transition = evaluate_layer_general_transitions(
        layer.transitions, layer.in_time, layer.out_time,
        gpu_layer_transition_time(title, layer, title_time));
    set_gpu_transition_effect_params(session, layer_effect, transition);
    set_gpu_depth_output_param(session, layer_effect);
    const bool gpu_image_clip =
        (layer_type_is_image_like(layer.type) ||
         layer.type == LayerType::TransitionInput) &&
        image_clip_rect.isValid() && !image_clip_rect.isEmpty() &&
        (layer.image_crop_when_outside_box ||
         layer.corner_radius_tl > 0.01f || layer.corner_radius_tr > 0.01f ||
         layer.corner_radius_br > 0.01f || layer.corner_radius_bl > 0.01f);
    gs_effect_set_int(clip_enabled, gpu_image_clip ? 1 : 0);
    struct vec4 clip_value;
    vec4_set(&clip_value,
             static_cast<float>(image_clip_rect.x()),
             static_cast<float>(image_clip_rect.y()),
             static_cast<float>(image_clip_rect.width()),
             static_cast<float>(image_clip_rect.height()));
    gs_effect_set_vec4(clip_rect, &clip_value);
    struct vec4 radii_value;
    vec4_set(&radii_value, layer.corner_radius_tl, layer.corner_radius_tr,
             layer.corner_radius_br, layer.corner_radius_bl);
    gs_effect_set_vec4(corner_radii, &radii_value);
    struct vec2 logical_value;
    vec2_set(&logical_value, static_cast<float>(std::max(0.0001, logical_width)),
             static_cast<float>(std::max(0.0001, logical_height)));
    gs_effect_set_vec2(logical_size, &logical_value);
    const double local_time = std::max(0.0, resolved_time - layer.in_time);
    const double current_box_width = std::max(
        0.0001, eval_box_width(layer, local_time));
    const double current_box_height = std::max(
        0.0001, eval_box_height(layer, local_time));
    const double sx = current_box_width / std::max(0.0001, base_box_width);
    const double sy = current_box_height / std::max(0.0001, base_box_height);
    const double raster_sx = logical_width > 0.0
        ? logical_width / std::max(1.0, static_cast<double>(texture_width))
        : 1.0;
    const double raster_sy = logical_height > 0.0
        ? logical_height / std::max(1.0, static_cast<double>(texture_height))
        : 1.0;

    const double transform_time =
        gpu_layer_transform_time(title, layer, title_time);
    if (lighting_enabled && !set_gpu_layer_lighting_params(
            session, layer_effect, texture, title, layer, title_time,
            local_time, origin, logical_width, logical_height, sx, sy,
            face_z, transform_time))
        return false;

    /* The bounding-box overlay already projects the real local rectangle.
     * The fallback artwork path previously projected a unit square and then
     * extrapolated that homography to texture coordinates. With an off-centre
     * anchor those coordinates can be hundreds or thousands of units from the
     * fitted square, so conversion to the float OBS matrix produced visible
     * scale pulsation while moving. Fit the homography to the actual raster
     * rectangle instead, making content and overlays use the same geometry. */
    const bool projected_3d = !hardware_depth &&
        fxm::transform3d::layer_supports_3d(layer) &&
        fxm::transform3d::layer_or_ancestor_uses_3d(title, layer);
    bool exact_projected_raster = false;
    QTransform texture_to_canvas;
    QPolygonF texture_quad;
    if (projected_3d && texture_width > 0 && texture_height > 0) {
        const double local_x0 = sx * origin.x();
        const double local_y0 = sy * origin.y();
        const double local_x1 = local_x0 + sx * logical_width;
        const double local_y1 = local_y0 + sy * logical_height;
        texture_quad << QPointF(0.0, 0.0)
                     << QPointF(static_cast<double>(texture_width), 0.0)
                     << QPointF(static_cast<double>(texture_width),
                                static_cast<double>(texture_height))
                     << QPointF(0.0, static_cast<double>(texture_height));
        QPolygonF local_quad;
        local_quad << QPointF(local_x0, local_y0)
                   << QPointF(local_x1, local_y0)
                   << QPointF(local_x1, local_y1)
                   << QPointF(local_x0, local_y1);
        exact_projected_raster =
            fxm::transform3d::projected_local_quad_transform(
                title, layer, transform_time, texture_quad, local_quad,
                texture_to_canvas);
        const double frame_scale_x = gpu_session_render_scale_x(session);
        const double frame_scale_y = gpu_session_render_scale_y(session);
        if (exact_projected_raster &&
            (std::abs(frame_scale_x - 1.0) > 0.000001 ||
             std::abs(frame_scale_y - 1.0) > 0.000001)) {
            QPolygonF scaled_canvas_quad;
            scaled_canvas_quad.reserve(4);
            for (const QPointF &source_point : texture_quad) {
                const QPointF canvas_point =
                    texture_to_canvas.map(source_point);
                scaled_canvas_quad << QPointF(
                    canvas_point.x() * frame_scale_x,
                    canvas_point.y() * frame_scale_y);
            }
            exact_projected_raster = QTransform::quadToQuad(
                texture_quad, scaled_canvas_quad, texture_to_canvas);
        }
    }

    bool projection_pushed = false;
    struct matrix4 camera_model_view;
    matrix4_identity(&camera_model_view);
    gs_matrix_push();
    if (hardware_depth) {
        fxm::transform3d::CameraRenderState camera_state;
        const std::string render_camera_id =
            fxm::transform3d::resolved_layer_camera_id(
                title, layer, transform_time);
        if (!fxm::transform3d::camera_render_state(
                title, transform_time, camera_state, render_camera_id)) {
            gs_matrix_pop();
            return false;
        }
        gs_projection_push();
        projection_pushed = true;
        if (camera_state.projection == CameraProjection::Orthographic) {
            gs_ortho(-camera_state.ortho_half_width,
                     camera_state.ortho_half_width,
                     -camera_state.ortho_half_height,
                     camera_state.ortho_half_height,
                     camera_state.near_clip, camera_state.far_clip);
        } else {
            gs_perspective(camera_state.vertical_fov, camera_state.aspect,
                           camera_state.near_clip, camera_state.far_clip);
        }
        const QMatrix4x4 model_view = gpu_canvas_camera_model_view(
            camera_state.view *
            (session->mirror_active ? session->mirror_matrix : QMatrix4x4()) *
            fxm::transform3d::layer_world_matrix(
                title, layer, transform_time));
        camera_model_view = qmatrix4x4_to_gs(model_view);
        gs_matrix_set(&camera_model_view);
    } else if (exact_projected_raster) {
        const struct matrix4 projected =
            gpu_qtransform_to_gs_matrix(texture_to_canvas);
        gs_matrix_set(&projected);
    } else {
        gs_matrix_identity();
        gs_matrix_scale3f(
            static_cast<float>(gpu_session_render_scale_x(session)),
            static_cast<float>(gpu_session_render_scale_y(session)), 1.0f);
        apply_layer_world_transform_gs(title, layer, transform_time, 0);
    }

    if (!exact_projected_raster) {
        /* The source texture can have a different pixel resolution from its
         * logical image-box size (native bitmap pixels or bucketed SVG pixels).
         * Fold that ratio into the local scale and express the translation back
         * in texture units so the logical origin is not scaled twice. */
        gs_matrix_scale3f(static_cast<float>(sx * raster_sx),
                          static_cast<float>(sy * raster_sy), 1.0f);
        gs_matrix_translate3f(
            static_cast<float>(origin.x() /
                               std::max(0.000001, raster_sx)),
            static_cast<float>(origin.y() /
                               std::max(0.000001, raster_sy)),
            0.0f);
    }
    gs_vertbuffer_t *transform_grid = nullptr;
    if (layer_has_free_transform_quad(layer, local_time)) {
        const Vec2Value qtl = render_quad_value(layer.transform_quad_tl, layer.transform_quad_tl_x, layer.transform_quad_tl_y, local_time);
        const Vec2Value qtr = render_quad_value(layer.transform_quad_tr, layer.transform_quad_tr_x, layer.transform_quad_tr_y, local_time);
        const Vec2Value qbr = render_quad_value(layer.transform_quad_br, layer.transform_quad_br_x, layer.transform_quad_br_y, local_time);
        const Vec2Value qbl = render_quad_value(layer.transform_quad_bl, layer.transform_quad_bl_x, layer.transform_quad_bl_y, local_time);
        auto q = [](double v) { return std::llround(v * 1000000.0); };
        std::ostringstream key_stream;
        key_stream << texture_width << 'x' << texture_height << '|'
                   << q(logical_width) << '|' << q(logical_height) << '|'
                   << q(origin.x()) << '|' << q(origin.y()) << '|'
                   << q(base_box_width) << '|' << q(base_box_height) << '|'
                   << q(raster_sx) << '|' << q(raster_sy) << '|'
                   << q(eval_origin_x(layer, local_time)) << '|'
                   << q(eval_origin_y(layer, local_time)) << '|'
                   << q(qtl.x) << '|' << q(qtl.y) << '|'
                   << q(qtr.x) << '|' << q(qtr.y) << '|'
                   << q(qbr.x) << '|' << q(qbr.y) << '|'
                   << q(qbl.x) << '|' << q(qbl.y);
        const std::string grid_key = key_stream.str();
        if (raster_entry) {
            if (!raster_entry->transform_grid || raster_entry->transform_grid_key != grid_key) {
                if (raster_entry->transform_grid)
                    gs_vertexbuffer_destroy(raster_entry->transform_grid);
                raster_entry->transform_grid = create_free_transform_grid(
                    layer, texture_width, texture_height, logical_width, logical_height,
                    origin, base_box_width, base_box_height, raster_sx, raster_sy,
                    eval_origin_x(layer, local_time), eval_origin_y(layer, local_time), local_time);
                raster_entry->transform_grid_key = raster_entry->transform_grid ? grid_key : std::string();
            }
            transform_grid = raster_entry->transform_grid;
        } else {
            transform_grid = create_free_transform_grid(
                layer, texture_width, texture_height, logical_width, logical_height,
                origin, base_box_width, base_box_height, raster_sx, raster_sy,
                eval_origin_x(layer, local_time), eval_origin_y(layer, local_time), local_time);
        }
    }
    auto draw_geometry_pass = [&]() {
        while (gs_effect_loop(layer_effect, hardware_depth ? "DepthDraw" : "Draw")) {
            if (transform_grid) {
                gs_load_vertexbuffer(transform_grid); gs_draw(GS_TRIS, 0, 0); gs_load_vertexbuffer(nullptr);
            } else {
                gs_draw_sprite(texture, 0, texture_width, texture_height);
            }
        }
    };
    /* Legacy slice extrusion is deliberately inert.
     * Preserve the old code below only as a short-lived migration reference;
     * no production draw can enter it. */
    constexpr bool legacy_slice_extrusion_production_enabled = false;
    const bool extrudable = legacy_slice_extrusion_production_enabled &&
        hardware_depth && layer.geometry_extrusion_enabled &&
        (layer.type == LayerType::Text || layer.type == LayerType::Clock ||
         layer.type == LayerType::Ticker || layer.type == LayerType::Shape);
    const double extrusion_depth = extrudable ? std::max(0.0, layer.geometry_extrusion_depth.evaluate(local_time)) : 0.0;
    const double bevel_depth = extrudable ? std::min(extrusion_depth * 0.5, std::max(0.0, layer.geometry_bevel_depth.evaluate(local_time))) : 0.0;
    if (extrusion_depth > 0.001) {
        ++session->diagnostics_extrusion_pass_count;
        FXM_LOG_TRACE("RenderDiagnostics", QStringLiteral(
            "stage=extrusion-pass-begin session=%1 render=%2 layer=%3 type=%4 titleTime=%5 localTime=%6 hardwareDepth=%7 depth=%8 bevel=%9 authoredSegments=%10 bevelSegments=%11 texture=%12x%13 logical=%14x%15 origin=%16,%17")
            .arg(reinterpret_cast<quintptr>(session), 0, 16)
            .arg(session->diagnostics_render_serial)
            .arg(QString::fromStdString(layer.id))
            .arg(static_cast<int>(layer.type))
            .arg(title_time, 0, 'f', 9)
            .arg(local_time, 0, 'f', 9)
            .arg(hardware_depth ? 1 : 0)
            .arg(extrusion_depth, 0, 'f', 4)
            .arg(bevel_depth, 0, 'f', 4)
            .arg(layer.geometry_extrusion_segments)
            .arg(layer.geometry_bevel_segments)
            .arg(texture_width)
            .arg(texture_height)
            .arg(logical_width, 0, 'f', 3)
            .arg(logical_height, 0, 'f', 3)
            .arg(origin.x(), 0, 'f', 3)
            .arg(origin.y(), 0, 'f', 3));
        /* Preserve the authored minimum while adding enough shells for smooth
         * depth motion.  The cap keeps realtime broadcast scenes bounded. */
        const int authored_body_segments =
            std::clamp(layer.geometry_extrusion_segments, 1, 64);
        const int adaptive_body_segments = std::clamp(
            static_cast<int>(std::ceil(extrusion_depth / 6.0)), 1, 64);
        const int body_segments =
            std::max(authored_body_segments, adaptive_body_segments);
        const int bevel_segments = std::clamp(layer.geometry_bevel_segments, 1, 16);
        const int total_segments = body_segments +
            (bevel_depth > 0.001 ? bevel_segments * 2 : 0);
        FXM_LOG_TRACE("RenderDiagnostics", QStringLiteral(
            "stage=extrusion-pass-geometry session=%1 render=%2 layer=%3 bodySegments=%4 adaptiveSegments=%5 totalSegments=%6 frontBevel=%7 backBevel=%8")
            .arg(reinterpret_cast<quintptr>(session), 0, 16)
            .arg(session->diagnostics_render_serial)
            .arg(QString::fromStdString(layer.id))
            .arg(body_segments)
            .arg(adaptive_body_segments)
            .arg(total_segments)
            .arg(layer.geometry_bevel_front ? 1 : 0)
            .arg(layer.geometry_bevel_back ? 1 : 0));
        for (int slice = total_segments; slice >= 1; --slice) {
            const double t = static_cast<double>(slice) / total_segments;
            const double z = -extrusion_depth * t;
            double inset = 0.0;
            if (bevel_depth > 0.001) {
                const double distance_from_front = -z;
                const double distance_from_back = extrusion_depth + z;
                if (layer.geometry_bevel_front && distance_from_front < bevel_depth) inset = std::max(inset, 1.0 - distance_from_front / bevel_depth);
                if (layer.geometry_bevel_back && distance_from_back < bevel_depth) inset = std::max(inset, 1.0 - distance_from_back / bevel_depth);
            }
            const double bevel_scale = std::max(0.01, 1.0 - inset * std::min(0.45, bevel_depth / std::max(1.0, std::min(logical_width, logical_height))));
            gs_matrix_push();
            gs_matrix_translate3f(static_cast<float>(texture_width * 0.5), static_cast<float>(texture_height * 0.5), static_cast<float>(z));
            gs_matrix_scale3f(static_cast<float>(bevel_scale), static_cast<float>(bevel_scale), 1.0f);
            gs_matrix_translate3f(static_cast<float>(-texture_width * 0.5), static_cast<float>(-texture_height * 0.5), 0.0f);
            /* Lighting and shadow lookup use the actual shell plane instead of
             * reusing the front-face world position for every depth slice. */
            if (lighting_enabled)
                set_gpu_layer_lighting_params(
                    session, layer_effect, texture, title, layer, title_time,
                    local_time, origin, logical_width, logical_height, sx, sy, z,
                    transform_time);
            draw_geometry_pass();
            gs_matrix_pop();
        }
    }
    if (lighting_enabled)
        set_gpu_layer_lighting_params(
            session, layer_effect, texture, title, layer, title_time,
            local_time, origin, logical_width, logical_height, sx, sy,
            face_z, transform_time);
    /* A front bevel needs an inset front face. Drawing the original full-size
     * face after the shells covers the entire bevel ring and makes the option
     * appear to do nothing. Keep the outer body silhouette at full size while
     * shrinking only the face, matching the front-to-body bevel profile. */
    const double front_face_scale =
        extrudable && layer.geometry_bevel_front && bevel_depth > 0.001
            ? std::max(0.01, 1.0 - std::min(
                  0.45, bevel_depth / std::max(
                            1.0, std::min(logical_width, logical_height))))
            : 1.0;
    /* Walls go first so the antialiased rim of each face blends over them
     * instead of leaving a seam in the depth buffer. */
    const bool walls_drawn = back_cap_depth <= 0.0 || !raster_entry ||
        draw_gpu_extrusion_walls(
            session, *raster_entry, title, layer, texture, origin,
            logical_width, logical_height, sx, sy, back_cap_depth, title_time,
            local_time, transform_time, weight, transition,
            post_projection_mask, post_projection_mask_mode,
            camera_model_view);
    if (face_z != 0.0)
        gs_matrix_translate3f(0.0f, 0.0f, static_cast<float>(face_z));
    /* A face of a solid seen from behind is hidden. Drawing it anyway lets its
     * antialiased rim bleed along the silhouette. */
    bool face_hidden = (chart_solid && back_cap_depth > 0.0) ||
        layer.type == LayerType::Object3D;
    if (!face_hidden && hardware_depth &&
        fxm::transform3d::layer_has_extrusion(title, layer, transform_time)) {
        bool invertible = false;
        const QMatrix4x4 to_local = fxm::transform3d::layer_world_matrix(
            title, layer, transform_time).inverted(&invertible);
        if (invertible) {
            const double camera_z = to_local.map(
                fxm::transform3d::evaluate(title, layer, transform_time)
                    .camera_position).z();
            face_hidden = back_cap_depth > 0.0 ? camera_z <= face_z
                                               : camera_z >= face_z;
        }
    }
    /* A bevelled side carries its own inset cap inside the wall mesh, so the
     * full-size raster face would only cover the bevel. */
    if (!face_hidden && hardware_depth && raster_entry &&
        raster_entry->extrusion_mesh &&
        fxm::transform3d::layer_has_extrusion(title, layer, transform_time)) {
        const fxm::extrusion::BevelProfile bevel =
            gpu_extrusion_bevel(layer, local_time);
        if (bevel.active() && (back_cap_depth > 0.0 ? bevel.back : bevel.front) &&
            (layer.type != LayerType::Chart || back_cap_depth > 0.0))
            face_hidden = true;
    }
    if (face_hidden) {
        /* The walls and the opposite face cover this view. */
    } else if (front_face_scale < 0.999999) {
        gs_matrix_push();
        gs_matrix_translate3f(static_cast<float>(texture_width * 0.5),
                              static_cast<float>(texture_height * 0.5), 0.0f);
        gs_matrix_scale3f(static_cast<float>(front_face_scale),
                          static_cast<float>(front_face_scale), 1.0f);
        gs_matrix_translate3f(static_cast<float>(-texture_width * 0.5),
                              static_cast<float>(-texture_height * 0.5), 0.0f);
        draw_geometry_pass();
        gs_matrix_pop();
    } else {
        draw_geometry_pass();
    }
    if (extrusion_depth > 0.001) {
        FXM_LOG_TRACE("RenderDiagnostics", QStringLiteral(
            "stage=extrusion-pass-end session=%1 render=%2 layer=%3 frontScale=%4 extrusionPasses=%5")
            .arg(reinterpret_cast<quintptr>(session), 0, 16)
            .arg(session->diagnostics_render_serial)
            .arg(QString::fromStdString(layer.id))
            .arg(front_face_scale, 0, 'f', 6)
            .arg(session->diagnostics_extrusion_pass_count));
    }
    if (transform_grid && !raster_entry) gs_vertexbuffer_destroy(transform_grid);
    gs_matrix_pop();
    if (projection_pushed)
        gs_projection_pop();
    return walls_drawn;
}

static bool copy_full_canvas_gpu_texture(TitleGpuRenderSession *session,
                                         gs_texture_t *texture,
                                         gs_texrender_t *target);

static bool append_gpu_temporal_sample(
    TitleGpuRenderSession *session, gs_texture_t *sample,
    float sample_weight, gs_texrender_t *target)
{
    if (!session || !sample || !target || sample_weight <= 0.0f)
        return false;
    if (!session->motion_composite_effect &&
        !ensure_session_shader_effect(
            session, session->motion_composite_effect, "core:temporal-composite",
            "GPU temporal composite", kGpuTemporalCompositeEffect,
            "obs-fxm-gpu-temporal-composite.effect",
            &session->motion_composite_effect))
        return false;
    gs_effect_t *effect = session->motion_composite_effect;
    gs_eparam_t *sample_param = fxm_effect_param(effect, "sampleImage");
    gs_eparam_t *weight_param = fxm_effect_param(effect, "sampleWeight");
    if (!sample_param || !weight_param)
        return false;

    /* The target is cleared once before the shutter loop. Reset only re-arms
     * the existing texrender for another begin/end cycle; at unchanged
     * dimensions it preserves the texture contents. Do not clear here: each
     * weighted premultiplied sample must be added in place. This removes the
     * previous read-previous/write-next full-canvas ping-pong pass. */
    gs_texrender_reset(target);
    if (!gs_texrender_begin(target, session->width, session->height))
        return false;
    gs_enable_color(true, true, true, true);
    gs_enable_depth_test(false);
    gs_depth_function(GS_LEQUAL);
    gs_set_cull_mode(GS_NEITHER);
    gs_ortho(0.0f, static_cast<float>(session->width), 0.0f,
             static_cast<float>(session->height), -100.0f, 100.0f);
    gs_effect_set_texture(sample_param, sample);
    gs_effect_set_float(weight_param, sample_weight);
    gs_blend_state_push();
    gs_enable_blending(true);
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_ONE);
    gs_matrix_push();
    gs_matrix_identity();
    while (gs_effect_loop(effect, "Accumulate"))
        gs_draw_sprite(sample, 0, session->width, session->height);
    gs_matrix_pop();
    gs_blend_state_pop();
    gs_texrender_end(target);
    return true;
}

static bool resolve_gpu_motion_blur(
    TitleGpuRenderSession *session, gs_texture_t *exposure,
    gs_texture_t *current_frame, float effect_mix, gs_texrender_t *target)
{
    if (!session || !exposure || !current_frame || !target)
        return false;
    if (!session->motion_composite_effect &&
        !ensure_session_shader_effect(
            session, session->motion_composite_effect, "core:temporal-composite",
            "GPU temporal composite", kGpuTemporalCompositeEffect,
            "obs-fxm-gpu-temporal-composite.effect",
            &session->motion_composite_effect))
        return false;
    gs_effect_t *effect = session->motion_composite_effect;
    gs_eparam_t *trail_param = fxm_effect_param(effect, "accumulatedImage");
    gs_eparam_t *sharp_param = fxm_effect_param(effect, "sampleImage");
    gs_eparam_t *opacity_param = fxm_effect_param(effect, "sampleWeight");
    gs_eparam_t *has_param = fxm_effect_param(effect, "hasAccumulated");
    if (!trail_param || !sharp_param || !opacity_param || !has_param)
        return false;

    struct vec4 clear;
    vec4_zero(&clear);
    if (!begin_gpu_target(target, session->width, session->height, clear))
        return false;
    gs_effect_set_texture(trail_param, exposure);
    gs_effect_set_texture(sharp_param, current_frame);
    gs_effect_set_float(opacity_param, std::clamp(effect_mix, 0.0f, 1.0f));
    gs_effect_set_int(has_param, 1);
    gs_blend_state_push();
    gs_enable_blending(false);
    gs_matrix_push();
    gs_matrix_identity();
    while (gs_effect_loop(effect, "Resolve"))
        gs_draw_sprite(current_frame, 0, session->width, session->height);
    gs_matrix_pop();
    gs_blend_state_pop();
    gs_texrender_end(target);
    return true;
}

static gs_texture_t *apply_gpu_adjustment_motion_blur(
    TitleGpuRenderSession *session, const Layer &layer, double title_time,
    gs_texture_t *composition)
{
    if (!session || !composition)
        return composition;
    const LayerEffect *config = layer_motion_blur_effect(layer);
    if (!config)
        return composition;
    const double local_time = std::max(0.0, title_time - layer.in_time);
    const ResolvedLayerEffect motion = resolve_gpu_layer_effect(*config, local_time);
    if (!motion.enabled || motion.effect_opacity <= 0.0f ||
        motion.effect_size <= 0.0f)
        return composition;

    auto &history = session->adjustment_motion_history[layer.id];
    auto clear_history = [&]() {
        for (gs_texrender_t *target : history.frames) {
            if (target)
                gs_texrender_destroy(target);
        }
        history = {};
    };
    const double frame_seconds = std::max(1.0 / 240.0,
                                          source_frame_duration());
    if (history.model_revision != session->model_revision ||
        (history.last_time >= 0.0 &&
         (title_time + 1e-6 < history.last_time ||
          title_time - history.last_time > std::max(0.25, frame_seconds * 4.0))))
        clear_history();
    history.model_revision = session->model_revision;

    const double shutter_seconds = frame_seconds *
        std::clamp(static_cast<double>(motion.effect_size), 0.0, 720.0) /
        360.0;
    const double history_span = std::max(
        frame_seconds, shutter_seconds * (motion.effect_centered ? 0.5 : 1.0));
    std::vector<gs_texture_t *> samples;
    samples.reserve(history.frames.size() + 1);
    samples.push_back(composition);
    for (std::size_t i = 0; i < history.frames.size(); ++i) {
        if (!history.frames[i] || i >= history.times.size())
            continue;
        const double age = title_time - history.times[i];
        if (age > 1e-6 && age <= history_span + frame_seconds * 0.55) {
            if (gs_texture_t *texture = gs_texrender_get_texture(history.frames[i]))
                samples.push_back(texture);
        }
    }

    gs_texture_t *result = composition;
    if (samples.size() > 1) {
        struct vec4 clear;
        vec4_zero(&clear);
        bool ok = begin_gpu_target(session->motion_accum_target,
                                   session->width, session->height, clear);
        if (ok) {
            gs_texrender_end(session->motion_accum_target);
            const float weight = 1.0f / static_cast<float>(samples.size());
            for (gs_texture_t *sample : samples) {
                if (!append_gpu_temporal_sample(
                        session, sample, weight,
                        session->motion_accum_target)) {
                    ok = false;
                    break;
                }
            }
        }
        gs_texture_t *exposure = ok
            ? gs_texrender_get_texture(session->motion_accum_target) : nullptr;
        if (exposure && resolve_gpu_motion_blur(
                session, exposure, composition,
                std::clamp(motion.effect_opacity, 0.0f, 1.0f),
                session->motion_sample_target))
            result = gs_texrender_get_texture(session->motion_sample_target);
    }

    if (history.last_time < 0.0 || title_time > history.last_time + 1e-6) {
        const int history_cap = std::clamp(
            motion.effect_samples, 2,
            title_gpu_render_session_is_realtime_output(session) ? 6 : 12);
        std::size_t slot = history.frames.size();
        if (slot < static_cast<std::size_t>(history_cap)) {
            history.frames.push_back(gs_texrender_create(session->color_format, GS_ZS_NONE));
            history.times.push_back(-1.0);
        } else {
            slot = history.next % history.frames.size();
        }
        if (slot < history.frames.size() && history.frames[slot] &&
            copy_full_canvas_gpu_texture(
                session, composition, history.frames[slot])) {
            history.times[slot] = title_time;
            history.next = (slot + 1) % history.frames.size();
            history.last_time = title_time;
        }
    }
    return result;
}

static int gpu_motion_blur_realtime_sample_cap(
    const TitleGpuRenderSession *session, bool complete_temporal_pipeline,
    bool requires_cpu_raster = false)
{
    if (!session || !title_gpu_render_session_is_realtime_output(session))
        return 64;

    const uint64_t pixels = static_cast<uint64_t>(
        std::max(1u, session->width)) * static_cast<uint64_t>(
        std::max(1u, session->height));
    if (complete_temporal_pipeline) {
        /* CPU geometry generation/upload (animated Trim Paths, text geometry)
         * remains the genuinely expensive source path. GPU-only effect sampling
         * such as animated Noise/Grain is allowed a higher temporal density so
         * the effect itself participates in the exposure instead of appearing
         * frozen or posterized. */
        if (requires_cpu_raster)
            return pixels >= 3000000ull ? 2 : 3;
        if (pixels >= 7000000ull)
            return 6;
        if (pixels >= 3000000ull)
            return 8;
        return 12;
    }
    /* Resident-texture transform sampling is only a draw call per exposure
     * sample. Do not apply the old full-pipeline 2-6 sample budget here. */
    if (pixels >= 7000000ull)
        return 32;
    if (pixels >= 3000000ull)
        return 48;
    return 64;
}

static double gpu_motion_blur_temporal_raster_scale(
    const TitleGpuRenderSession *session)
{
    if (!session)
        return 1.0;
    const double physical_scale = gpu_session_raster_scale(session);
    if (session->editor_draft)
        return physical_scale;
    if (!title_gpu_render_session_is_realtime_output(session))
        return physical_scale;

    /* The sharp current frame remains full resolution. Only historical trail
     * samples use this reduced source raster, which is visually tolerant of the
     * reduction and removes the source-only CPU raster/upload spike. */
    const uint64_t pixels = static_cast<uint64_t>(
        std::max(1u, session->width)) * static_cast<uint64_t>(
        std::max(1u, session->height));
    if (pixels >= 7000000ull)
        return physical_scale * 0.375;
    if (pixels >= 1900000ull)
        return physical_scale * 0.5;
    return physical_scale * 0.625;
}

/* Everything both Motion Blur integrators (the per-layer compositor and the
 * 3D depth compositor) need to know about one layer's shutter interval. */
struct GpuLayerMotionPlan {
    bool active = false;
    ResolvedLayerEffect motion;
    Layer temporal_layer;
    double start = 0.0;
    double end = 0.0;
    double travel = 0.0;
    bool active_text_transition = false;
    bool active_general_blur = false;
    bool temporal_source_change = false;
    bool requires_full_temporal_pipeline = false;
    bool temporal_base_raster = false;
};

static GpuLayerMotionPlan plan_gpu_layer_motion(
    const Title &title, const Layer &layer, double title_time,
    bool apply_pixel_effects)
{
    GpuLayerMotionPlan plan;
    const LayerEffect *config = layer_motion_blur_effect(layer);
    if (!config || gpu_layer_uses_cue_persistence(title, layer))
        return plan;
    const double resolved_time = gpu_layer_render_time(title, layer, title_time);
    plan.motion = resolve_gpu_layer_effect(
        *config, std::max(0.0, resolved_time - layer.in_time));
    const ResolvedLayerEffect &motion = plan.motion;
    if (motion.effect_opacity <= 0.0f || motion.effect_size <= 0.0f)
        return plan;
    plan.active = true;

    plan.temporal_layer = layer_without_motion_blur_effects(layer);
    Layer &temporal_layer = plan.temporal_layer;
    const bool text_like = temporal_layer.type == LayerType::Text ||
                           temporal_layer.type == LayerType::Clock ||
                           temporal_layer.type == LayerType::Ticker;
    const bool has_text_transition_descriptor = std::any_of(
        temporal_layer.transitions.begin(), temporal_layer.transitions.end(),
        [](const LayerTransition &transition) {
            return layer_transition_type_is_text(transition.type);
        });

    const double frame_seconds = std::max(1.0 / 240.0,
                                          source_frame_duration());
    const double shutter_seconds = frame_seconds *
        std::clamp(static_cast<double>(motion.effect_size), 0.0, 720.0) /
        360.0;
    const double start = std::clamp(
        title_time + shutter_seconds *
            (motion.effect_centered ? -0.5 : -1.0),
        0.0, std::max(0.0, title.duration));
    const double end = std::clamp(
        title_time + shutter_seconds *
            (motion.effect_centered ? 0.5 : 0.0),
        0.0, std::max(0.0, title.duration));
    const double travel = layer_shutter_travel_pixels(
        title, temporal_layer, start, end);

    const bool active_text_transition = text_like &&
        has_text_transition_descriptor &&
        layer_has_text_transition_during_shutter(
            title, temporal_layer, start, end);
    const bool active_general_blur =
        layer_has_general_blur_during_shutter(
            title, temporal_layer, start, end);
    const bool active_screen_space_effect =
        layer_has_screen_space_effect_during_shutter(
            title, temporal_layer, start, end);

    /* Transition-managed text animators remain in the saved/runtime stack
     * even outside their entrance/exit window. Exclude them from the motion
     * probe unless the shutter actually overlaps that window, otherwise one
     * dormant transition makes Motion Blur rerender the complete text/effect
     * pipeline for the entire title. */
    Layer temporal_probe = temporal_layer;
    if (!active_text_transition) {
        temporal_probe.text_animators.animators.erase(
            std::remove_if(
                temporal_probe.text_animators.animators.begin(),
                temporal_probe.text_animators.animators.end(),
                [](const TextAnimator &animator) {
                    return animator.transition_managed;
                }),
            temporal_probe.text_animators.animators.end());
    }
    /* Box-size animation is drawn by draw_gpu_layer_texture at each
     * shutter time. A proportional outline can travel with that texture;
     * a fixed-width outline still needs a new raster per sample. */
    const bool plain_rect =
        (temporal_probe.type == LayerType::SolidRect ||
         temporal_probe.type == LayerType::ColorSolid ||
         (temporal_probe.type == LayerType::Shape &&
          temporal_probe.shape_type == ShapeType::Rectangle)) &&
        temporal_probe.fill_type == 1;
    if ((layer_type_is_image_like(temporal_probe.type) || plain_rect) &&
        (!temporal_probe.outline_enabled ||
         temporal_probe.scale_stroke_with_shape) &&
        !temporal_probe.image_crop_when_outside_box &&
        temporal_probe.corner_radius_tl <= 0.0f &&
        temporal_probe.corner_radius_tr <= 0.0f &&
        temporal_probe.corner_radius_br <= 0.0f &&
        temporal_probe.corner_radius_bl <= 0.0f &&
        temporal_probe.effects.empty()) {
        temporal_probe.size.keyframes.clear();
    }
    const double temporal_resolved_start = gpu_layer_render_time(
        title, temporal_probe, start);
    const double temporal_resolved_end = gpu_layer_render_time(
        title, temporal_probe, end);
    const double temporal_local_start = std::max(
        0.0, temporal_resolved_start - temporal_probe.in_time);
    const double temporal_local_end = std::max(
        0.0, temporal_resolved_end - temporal_probe.in_time);
    const bool temporal_source_change =
        layer_non_transform_animation_changes_during_interval(
            temporal_probe, temporal_local_start, temporal_local_end) ||
        active_text_transition || active_general_blur ||
        temporal_layer.type == LayerType::Ticker ||
        temporal_layer.type == LayerType::TransitionInput;
    const bool requires_full_temporal_pipeline =
        temporal_source_change ||
        (apply_pixel_effects && active_screen_space_effect);

    plan.start = start;
    plan.end = end;
    plan.travel = travel;
    plan.active_text_transition = active_text_transition;
    plan.active_general_blur = active_general_blur;
    plan.temporal_source_change = temporal_source_change;
    plan.requires_full_temporal_pipeline = requires_full_temporal_pipeline;
    if (!requires_full_temporal_pipeline)
        return plan;
    if (active_text_transition) {
        temporal_layer.text_animators =
            resolved_text_transition_animator_stack(
                temporal_layer.transitions, temporal_layer.text_animators,
                temporal_layer.in_time, temporal_layer.out_time);
    }
    /* Only source/geometry properties require a fresh base raster at each
     * shutter time. Ordinary pixel effects are removed from this probe because
     * the sample render resolves them on the GPU after the source raster. Trim
     * Paths is retained because it changes stroke geometry before
     * rasterization. */
    Layer raster_probe = temporal_layer;
    raster_probe.effects.erase(
        std::remove_if(
            raster_probe.effects.begin(), raster_probe.effects.end(),
            [](const LayerEffect &effect) {
                return effect.type != LayerEffectType::TrimPaths;
            }),
        raster_probe.effects.end());
    plan.temporal_base_raster =
        layer_non_transform_animation_changes_during_interval(
            raster_probe, temporal_local_start, temporal_local_end) ||
        temporal_layer.type == LayerType::Ticker;
    return plan;
}

static void release_gpu_temporal_raster(
    TitleGpuRenderSession *session,
    TitleGpuRenderSession::LayerRaster &entry)
{
    if (entry.text_layer)
        release_gpu_text_layer(session, entry);
    for (gs_texrender_t *&primitive_target : entry.primitive_targets) {
        if (primitive_target)
            gs_texrender_destroy(primitive_target);
        primitive_target = nullptr;
    }
    if (entry.texture)
        gs_texture_destroy(entry.texture);
    if (entry.effect_cache)
        gs_texrender_destroy(entry.effect_cache);
    if (entry.transform_grid)
        gs_vertexbuffer_destroy(entry.transform_grid);
    release_gpu_extrusion_mesh(entry.extrusion_mesh, entry.extrusion_mesh_key);
    entry.texture = nullptr;
    entry.effect_cache = nullptr;
    entry.transform_grid = nullptr;
}

/* Layer styles measure distances, widths and blur radii in session pixels. A
 * reduced-resolution sample raster would therefore draw every style larger in
 * the trail than on the static layer. */
static bool gpu_layer_has_pixel_styles(const Layer &layer, double local_time)
{
    return std::any_of(
        layer.effects.begin(), layer.effects.end(),
        [local_time](const LayerEffect &effect) {
            return effect.type != LayerEffectType::MotionBlur &&
                   effect.type != LayerEffectType::TrimPaths &&
                   eval_effect_enabled(effect, local_time);
        });
}

enum class GpuTemporalRaster { Ready, Empty, Failed };

static GpuTemporalRaster build_gpu_temporal_raster(
    TitleGpuRenderSession *session, const Title &title,
    const Layer &temporal_layer, double sample_time, bool active_general_blur,
    TitleGpuRenderSession::LayerRaster &entry, std::string &error_message)
{
    error_message.clear();
    const double sample_resolved_time = gpu_layer_render_time(
        title, temporal_layer, sample_time);
    const double sample_local_time = std::max(
        0.0, sample_resolved_time - temporal_layer.in_time);
    /* An extruded solid keeps full resolution too: its walls are built from
     * this raster and must meet the same face as on a static frame. */
    const double raster_scale =
        active_general_blur || temporal_layer.geometry_extrusion_enabled ||
                gpu_layer_has_pixel_styles(temporal_layer, sample_local_time)
            ? gpu_session_raster_scale(session)
            : gpu_motion_blur_temporal_raster_scale(session);

    MotionBaseRaster raster;
    try {
        raster = render_gpu_layer_base_raster(
            title, temporal_layer, sample_resolved_time, raster_scale,
            session->scene_mask_placeholder_preview_enabled,
            session->video_decode_client);
    } catch (const std::exception &error) {
        error_message = error.what();
    } catch (...) {
        error_message = "unknown temporal raster exception";
    }
    if (!error_message.empty()) {
        FXM_LOG_ERROR("GpuPipeline", QStringLiteral(
            "stage=temporal-sample-exception title=%1 layer=%2 sampleTime=%3 error=%4 fallback=current-transition-frame")
            .arg(QString::fromStdString(title.id))
            .arg(QString::fromStdString(temporal_layer.id))
            .arg(sample_time, 0, 'f', 9)
            .arg(QString::fromStdString(error_message)));
        return GpuTemporalRaster::Failed;
    }
    if (raster.image.isNull())
        return GpuTemporalRaster::Empty;

    entry.pending_image = raster.image;
    entry.origin = raster.origin;
    entry.logical_width = raster.logical_width > 0.0
        ? raster.logical_width : raster.image.width();
    entry.logical_height = raster.logical_height > 0.0
        ? raster.logical_height : raster.image.height();
    entry.base_box_width = std::max(
        0.0001, eval_box_width(temporal_layer, sample_local_time));
    entry.base_box_height = std::max(
        0.0001, eval_box_height(temporal_layer, sample_local_time));
    entry.layer_box_rect = raster.layer_box_rect;
    entry.image_clip_rect = raster.image_clip_rect;
    entry.solid_text = raster.solid_text;
    entry.gpu_text = false;
    entry.gpu_primitive = false;
    entry.pending_upload = true;
    return upload_gpu_layer_raster(session, entry)
        ? GpuTemporalRaster::Ready : GpuTemporalRaster::Failed;
}

/* Ordinary artwork effects execute on the transform-neutral, padded layer
 * raster. This preserves effect order and layer-space coordinates; the final
 * raster is transformed only after the whole stack has been evaluated. */

/* Reduced-resolution editor previews need proportionally fewer exposures:
 * both the travel in target pixels and the authored minimum shrink with it. */
static double gpu_motion_sampling_scale(const TitleGpuRenderSession *session)
{
    return session && session->editor_draft
        ? std::clamp(gpu_session_raster_scale(session), 0.25, 1.0)
        : 1.0;
}

static int gpu_motion_sampling_count(const TitleGpuRenderSession *session,
                                     int configured_samples,
                                     double travel_pixels,
                                     double samples_per_pixel, int sample_cap)
{
    const double scale = gpu_motion_sampling_scale(session);
    return motion_blur_quality_sample_count(
        std::max(2, static_cast<int>(std::lround(configured_samples * scale))),
        travel_pixels * scale, samples_per_pixel, sample_cap);
}

/* Real-time vector motion blur for flat layers whose pixels stay fixed while
 * they translate, rotate, scale or turn in perspective at an even rate. The
 * layer is drawn once, every pixel's motion vector follows from the pose
 * change, and the shutter is integrated along it in a few full-quality passes
 * instead of one draw per sample. Returns false, leaving the caller to draw every sample, whenever the
 * motion or the layer does not meet that contract. On success `exposure`
 * holds the same premultiplied time average the per-sample loop produces. */
template <typename SampleVisible>
static bool integrate_gpu_transform_motion(
    TitleGpuRenderSession *session, TitleGpuRenderSession::LayerRaster &entry,
    const Title &title, const Layer &layer, gs_texture_t *texture,
    const QPointF &origin, uint32_t texture_width, uint32_t texture_height,
    double logical_width, double logical_height, const QRectF &clip_rect,
    double base_box_width, double base_box_height, double start, double end,
    int requested_samples, float opacity, const SampleVisible &sample_visible,
    gs_texrender_t *exposure)
{
    if (!session || !texture || !exposure || requested_samples < 12 ||
        opacity <= 0.0f)
        return false;
    const bool projected =
        fxm::transform3d::layer_supports_3d(layer) &&
        fxm::transform3d::layer_or_ancestor_uses_3d(title, layer);
    /* Lighting depends on where each sample sits, which one drawing of the
     * layer cannot represent. */
    if (projected && (layer.material_accepts_lights
                          ? title.lighting_enabled
                          : !layer.material_diffuse_map.empty()))
        return false;

    const flux::rendering::MotionBlurIntegrationPlan integration =
        flux::rendering::makeMotionBlurIntegrationPlan(requested_samples);
    const int count = integration.sampleCount;
    auto time_at = [&](int index) {
        return start + (end - start) *
            ((static_cast<double>(index) + 0.5) / static_cast<double>(count));
    };

    const double first_local = std::max(
        0.0, gpu_layer_render_time(title, layer, time_at(0)) - layer.in_time);
    const double box_width = std::max(0.0001, eval_box_width(layer, first_local));
    const double box_height =
        std::max(0.0001, eval_box_height(layer, first_local));
    for (int i = 0; i < count; ++i) {
        const double time = time_at(i);
        const double local = std::max(
            0.0, gpu_layer_render_time(title, layer, time) - layer.in_time);
        if (!sample_visible(time) ||
            layer_has_free_transform_quad(layer, local) ||
            std::abs(eval_box_width(layer, local) - box_width) > 0.001 ||
            std::abs(eval_box_height(layer, local) - box_height) > 0.001 ||
            evaluate_layer_general_transitions(
                layer.transitions, layer.in_time, layer.out_time,
                gpu_layer_transition_time(title, layer, time)).active)
            return false;
    }

    const double scale_x = gpu_session_render_scale_x(session);
    const double scale_y = gpu_session_render_scale_y(session);
    const double sx = box_width / std::max(0.0001, base_box_width);
    const double sy = box_height / std::max(0.0001, base_box_height);
    const QRectF local_rect(origin.x() * sx, origin.y() * sy,
                            logical_width * sx, logical_height * sy);
    const std::array<QPointF, 4> corners = {
        local_rect.topLeft(), local_rect.topRight(),
        local_rect.bottomRight(), local_rect.bottomLeft()};

    /* Local layer space to target pixels at one shutter sample. */
    bool poses_ok = true;
    auto pose_at = [&](int index) {
        const double time =
            gpu_layer_transform_time(title, layer, time_at(index));
        QTransform pose;
        if (projected) {
            const QPolygonF local_quad(
                {corners[0], corners[1], corners[2], corners[3]});
            poses_ok = fxm::transform3d::projected_local_quad_transform(
                           title, layer, time, local_quad, local_quad, pose) &&
                       poses_ok;
        } else {
            pose = layer_world_transform_qt(title, layer, time);
        }
        return pose * QTransform::fromScale(scale_x, scale_y);
    };
    const QTransform first_pose = pose_at(0);
    bool invertible = false;
    const QTransform first_inverse = first_pose.inverted(&invertible);
    if (!poses_ok || !invertible)
        return false;

    /* One sample step of the motion, as a map between target pixels. */
    const QTransform last_pose = pose_at(count - 1);
    const bool pure_translation =
        first_pose.isAffine() && last_pose.isAffine() &&
        std::abs(last_pose.m11() - first_pose.m11()) < 1e-7 &&
        std::abs(last_pose.m12() - first_pose.m12()) < 1e-7 &&
        std::abs(last_pose.m21() - first_pose.m21()) < 1e-7 &&
        std::abs(last_pose.m22() - first_pose.m22()) < 1e-7;
    QTransform step;
    if (pure_translation) {
        step = QTransform::fromTranslate(
            (last_pose.dx() - first_pose.dx()) / (count - 1),
            (last_pose.dy() - first_pose.dy()) / (count - 1));
    } else {
        const QTransform middle = pose_at(count / 2);
        const QTransform middle_inverse = middle.inverted(&invertible);
        if (!invertible)
            return false;
        step = middle_inverse * pose_at(count / 2 + 1);
    }

    std::array<QPointF, 4> first_points;
    for (std::size_t c = 0; c < corners.size(); ++c)
        first_points[c] = first_pose.map(corners[c]);
    std::vector<std::array<QPointF, 4>> predicted(
        static_cast<std::size_t>(count));
    predicted[0] = first_points;
    double reach = 0.0;
    double min_x = std::numeric_limits<double>::max(), min_y = min_x;
    double max_x = std::numeric_limits<double>::lowest(), max_y = max_x;
    for (int i = 0; i < count; ++i) {
        for (std::size_t c = 0; c < corners.size(); ++c) {
            if (i > 0)
                predicted[i][c] = step.map(predicted[i - 1][c]);
            const QPointF &p = predicted[i][c];
            if (!std::isfinite(p.x()) || !std::isfinite(p.y()))
                return false;
            min_x = std::min(min_x, p.x());
            max_x = std::max(max_x, p.x());
            min_y = std::min(min_y, p.y());
            max_y = std::max(max_y, p.y());
            reach = std::max(reach, std::hypot(p.x() - first_points[c].x(),
                                               p.y() - first_points[c].y()));
        }
    }
    if (!poses_ok)
        return false;
    /* Curved paths and strong easing inside one shutter fall back. */
    const double tolerance = std::max(1.0, reach * 0.04);
    for (const int i : {count / 4, count / 2, 3 * count / 4, count - 1}) {
        const QTransform actual = pose_at(i);
        for (std::size_t c = 0; c < corners.size(); ++c) {
            const QPointF p = actual.map(corners[c]);
            if (!poses_ok || std::hypot(p.x() - predicted[i][c].x(),
                                        p.y() - predicted[i][c].y()) > tolerance)
                return false;
        }
    }

    /* Content outside the canvas still smears into it, up to the reach. */
    const double canvas_width = session->width;
    const double canvas_height = session->height;
    const double margin = std::ceil(reach) + 2.0;
    min_x = std::floor(std::max(min_x - 2.0, -margin));
    min_y = std::floor(std::max(min_y - 2.0, -margin));
    max_x = std::ceil(std::min(max_x + 2.0, canvas_width + margin));
    max_y = std::ceil(std::min(max_y + 2.0, canvas_height + margin));
    const double region_width = max_x - min_x;
    const double region_height = max_y - min_y;
    if (region_width < 1.0 || region_height < 1.0 ||
        region_width > 8192.0 || region_height > 8192.0 ||
        region_width * region_height > canvas_width * canvas_height * 4.0)
        return false;

    /* A small object crossing a long distance is cheaper to draw per sample.
     * The constant stands for the CPU cost of each avoided draw. */
    const QRectF first_bounds = QPolygonF(
        {first_points[0], first_points[1], first_points[2], first_points[3]})
        .boundingRect().intersected(QRectF(0.0, 0.0, canvas_width,
                                           canvas_height));
    const double loop_cost = count *
        (first_bounds.width() * first_bounds.height() + 20000.0);
    const double integral_cost = 2.0 * integration.passes.size() *
        region_width * region_height;
    if (integral_cost > loop_cost)
        return false;

    if (!session->motion_integrate_effect) {
        /* Until the shader is ready the per-sample loop draws a correct frame,
         * so a pending compile must not hold back presentation. */
        const bool deferred = session->last_draw_deferred;
        const char *error = session->last_error;
        if (!ensure_session_shader_effect(
                session, session->motion_integrate_effect,
                "core:motion-integrate", "GPU motion blur",
                kGpuMotionIntegrateEffect, "obs-fxm-gpu-motion-integrate.effect",
                &session->motion_integrate_effect)) {
            session->last_draw_deferred = deferred;
            session->last_error = error;
            return false;
        }
    }
    gs_effect_t *effect = session->motion_integrate_effect;
    gs_eparam_t *image = fxm_effect_param(effect, "image");
    gs_eparam_t *uv_limit = fxm_effect_param(effect, "uvLimit");
    gs_eparam_t *tap_count = fxm_effect_param(effect, "tapCount");
    const std::array<gs_eparam_t *, 3> row_x = {
        fxm_effect_param(effect, "rowX1"), fxm_effect_param(effect, "rowX2"),
        fxm_effect_param(effect, "rowX3")};
    const std::array<gs_eparam_t *, 3> row_y = {
        fxm_effect_param(effect, "rowY1"), fxm_effect_param(effect, "rowY2"),
        fxm_effect_param(effect, "rowY3")};
    const std::array<gs_eparam_t *, 3> row_w = {
        fxm_effect_param(effect, "rowW1"), fxm_effect_param(effect, "rowW2"),
        fxm_effect_param(effect, "rowW3")};
    if (!image || !uv_limit || !tap_count || !row_x[0] || !row_x[1] ||
        !row_x[2] || !row_y[0] || !row_y[1] || !row_y[2] || !row_w[0] ||
        !row_w[1] || !row_w[2])
        return false;

    const uint32_t width = static_cast<uint32_t>(region_width);
    const uint32_t height = static_cast<uint32_t>(region_height);
    const uint32_t wanted_width = (width + 255u) & ~255u;
    const uint32_t wanted_height = (height + 255u) & ~255u;
    if (width > session->motion_integrate_width ||
        height > session->motion_integrate_height ||
        static_cast<uint64_t>(session->motion_integrate_width) *
                session->motion_integrate_height >
            static_cast<uint64_t>(wanted_width) * wanted_height * 4u) {
        session->motion_integrate_width = wanted_width;
        session->motion_integrate_height = wanted_height;
    }
    const uint32_t alloc_width = session->motion_integrate_width;
    const uint32_t alloc_height = session->motion_integrate_height;
    for (gs_texrender_t *&integrate_target : session->motion_integrate_targets) {
        if (!integrate_target)
            integrate_target = fxm_create_motion_blur_accumulation_target();
        if (!integrate_target)
            return false;
    }

    struct vec4 clear;
    vec4_zero(&clear);
    gs_texrender_t *source = session->motion_integrate_targets[0];
    gs_texrender_t *destination = session->motion_integrate_targets[1];
    if (!begin_gpu_target(source, alloc_width, alloc_height, clear))
        return false;
    gs_ortho(static_cast<float>(min_x),
             static_cast<float>(min_x + alloc_width),
             static_cast<float>(min_y),
             static_cast<float>(min_y + alloc_height), -100.0f, 100.0f);
    gs_blend_state_push();
    gs_enable_blending(true);
    gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
    const bool drawn = draw_gpu_layer_texture(
        session, &entry, title, layer, texture, origin, texture_width,
        texture_height, logical_width, logical_height, clip_rect,
        base_box_width, base_box_height, time_at(0), opacity);
    gs_blend_state_pop();
    gs_texrender_end(source);
    if (!drawn)
        return false;

    const QTransform step_inverse = step.inverted(&invertible);
    if (!invertible)
        return false;
    const QTransform uv_to_canvas =
        QTransform::fromScale(alloc_width, alloc_height) *
        QTransform::fromTranslate(min_x, min_y);
    const QTransform canvas_to_uv =
        QTransform::fromTranslate(-min_x, -min_y) *
        QTransform::fromScale(1.0 / alloc_width, 1.0 / alloc_height);
    struct vec2 limit;
    vec2_set(&limit, static_cast<float>(width) / alloc_width,
             static_cast<float>(height) / alloc_height);

    for (const flux::rendering::MotionBlurIntegrationPass &pass :
         integration.passes) {
        QTransform stride_inverse;
        for (int i = 0; i < pass.stride; ++i)
            stride_inverse = stride_inverse * step_inverse;
        gs_texture_t *input = gs_texrender_get_texture(source);
        if (!input ||
            !begin_gpu_target(destination, alloc_width, alloc_height, clear))
            return false;
        gs_effect_set_texture(image, input);
        gs_effect_set_vec2(uv_limit, &limit);
        gs_effect_set_int(tap_count, pass.taps);
        QTransform tap_inverse;
        for (std::size_t tap = 0; tap < row_x.size(); ++tap) {
            tap_inverse = tap_inverse * stride_inverse;
            const QTransform m = uv_to_canvas * tap_inverse * canvas_to_uv;
            struct vec3 x_row, y_row, w_row;
            vec3_set(&x_row, static_cast<float>(m.m11()),
                     static_cast<float>(m.m21()), static_cast<float>(m.m31()));
            vec3_set(&y_row, static_cast<float>(m.m12()),
                     static_cast<float>(m.m22()), static_cast<float>(m.m32()));
            vec3_set(&w_row, static_cast<float>(m.m13()),
                     static_cast<float>(m.m23()), static_cast<float>(m.m33()));
            gs_effect_set_vec3(row_x[tap], &x_row);
            gs_effect_set_vec3(row_y[tap], &y_row);
            gs_effect_set_vec3(row_w[tap], &w_row);
        }
        gs_blend_state_push();
        gs_enable_blending(false);
        gs_matrix_push();
        gs_matrix_identity();
        while (gs_effect_loop(effect, "Draw"))
            gs_draw_sprite_subregion(input, 0, 0, 0, width, height);
        gs_matrix_pop();
        gs_blend_state_pop();
        gs_texrender_end(destination);
        std::swap(source, destination);
    }

    /* Copy the integrated region back to its place on the canvas. */
    gs_texture_t *result = gs_texrender_get_texture(source);
    if (!result ||
        !begin_gpu_target(exposure, session->width, session->height, clear))
        return false;
    gs_effect_set_texture(image, result);
    gs_effect_set_vec2(uv_limit, &limit);
    gs_effect_set_int(tap_count, 1);
    gs_blend_state_push();
    gs_enable_blending(false);
    gs_matrix_push();
    gs_matrix_identity();
    gs_matrix_translate3f(static_cast<float>(min_x), static_cast<float>(min_y),
                          0.0f);
    while (gs_effect_loop(effect, "Draw"))
        gs_draw_sprite_subregion(result, 0, 0, 0, width, height);
    gs_matrix_pop();
    gs_blend_state_pop();
    gs_texrender_end(exposure);
    return true;
}

static bool render_gpu_layer_to_target(TitleGpuRenderSession *session,
                                       const Title &title,
                                       const Layer &layer,
                                       double title_time,
                                       gs_texrender_t *target,
                                       bool apply_pixel_effects = true,
                                       const std::string &raster_id = std::string(),
                                       double opacity_override = -1.0,
                                       const std::string &visibility_group_id = std::string(),
                                       bool ignore_visibility = false,
                                       gs_texture_t *composition_background = nullptr,
                                       TitleGpuRenderSession::LayerRaster *raster_override = nullptr)
{
    /* Light and Empty controls never produce a foreground texture. Return failure instead of
     * a successful no-op so direct callers cannot consume stale reusable
     * layer-target storage if visibility filtering is ever bypassed. */
    if (layer.type == LayerType::Light) return false;
    if (layer.type == LayerType::Empty) return false;
    if (layer.type == LayerType::TransitionInput &&
        (title.graphic_type != TitleGraphicType::Stinger ||
         title.stinger_switch_mode != StingerSwitchMode::ManualSceneAnimation))
        return false;
    const double resolved_time = gpu_layer_render_time(title, layer, title_time);

    const std::string resolved_raster_id = raster_id.empty()
        ? gpu_session_layer_id(layer) : raster_id;
    TitleGpuRenderSession::LayerRaster *entry_ptr = raster_override;
    if (!entry_ptr) {
        entry_ptr = raster_id.empty()
            ? gpu_session_layer_raster(session, layer)
            : nullptr;
        if (!entry_ptr) {
            auto found = session->layers.find(resolved_raster_id);
            if (found == session->layers.end())
                return false;
            entry_ptr = &found->second;
        }
    }
    auto &entry = *entry_ptr;
    const bool transition_input = layer.type == LayerType::TransitionInput &&
        layer.transition_input_slot >= 0 && layer.transition_input_slot <= 1 &&
        session->transition_input_textures[layer.transition_input_slot];
    if (layer.type == LayerType::TransitionInput && !transition_input &&
        !session->transition_input_preview_enabled)
        return false;

    bool use_transform_motion_fast_path = false;
    double motion_shutter_start = title_time;
    double motion_shutter_end = title_time;
    int motion_transform_samples = 0;
    float motion_trail_opacity = 0.0f;

    const LayerEffect *motion_config = layer_motion_blur_effect(layer);
    const bool persistence_motion_bypass = motion_config &&
        gpu_layer_uses_cue_persistence(title, layer);
    const ResolvedLayerEffect motion = motion_config
        ? resolve_gpu_layer_effect(*motion_config,
                                   std::max(0.0, resolved_time - layer.in_time))
        : ResolvedLayerEffect{};
    if (persistence_motion_bypass && motion.effect_opacity > 0.0f &&
        motion.effect_size > 0.0f) {
        /* Background Persistence freezes this layer's complete visual clock.
         * A frozen layer has no shutter travel, so temporal accumulation is
         * both semantically wrong and unsafe: it repeatedly clears/reuses the
         * shared Motion Blur targets for samples that must be identical. The
         * incoming/non-persistent cue layers still execute Motion Blur. */
        FXM_LOG_TRACE("RenderDiagnostics", QStringLiteral(
            "stage=motion-blur-persistence-bypass title=%1 layer=%2 time=%3 resolvedTime=%4 asset=%5")
            .arg(QString::fromStdString(title.id))
            .arg(QString::fromStdString(layer.id))
            .arg(title_time, 0, 'f', 9)
            .arg(resolved_time, 0, 'f', 9)
            .arg(layer.asset_owner_id.empty() ? 0 : 1));
    }
    if (!persistence_motion_bypass && motion_config &&
        !session->editor_manipulation &&
        motion.effect_opacity > 0.0f &&
        motion.effect_size > 0.0f) {
        GpuLayerMotionPlan plan = plan_gpu_layer_motion(
            title, layer, title_time, apply_pixel_effects);
        Layer &temporal_layer = plan.temporal_layer;
        const double start = plan.start;
        const double end = plan.end;
        const double travel = plan.travel;
        const bool active_text_transition = plan.active_text_transition;
        const bool active_general_blur = plan.active_general_blur;
        const bool temporal_base_raster = plan.temporal_base_raster;
        const bool requires_full_temporal_pipeline =
            plan.requires_full_temporal_pipeline;
        const bool projected_motion =
            fxm::transform3d::layer_or_ancestor_uses_3d(title, temporal_layer);
        const bool image_or_video_motion =
            layer_type_is_image_like(temporal_layer.type);
        const double blur_mix = std::clamp(
            static_cast<double>(motion.effect_opacity), 0.0, 1.0);

        /* Development Version 288 performance audit:
         *
         * The dev286/287 implementation recursively rendered the complete layer
         * and every effect once per shutter sample, then issued another full-HD/
         * UHD ping-pong composite for every sample. A configured transition was
         * enough to select that path even while it was inactive. On ordinary
         * transform motion this multiplied OBS render cost by 14-96.
         *
         * Static visual content now takes the transform-only path below: the
         * already effected local texture is reused, while transform, parent,
         * camera, wipe and general transition parameters are still evaluated at
         * each shutter time. Full temporal rendering remains for animated Trim
         * Paths, active text transitions, animated source/effect geometry,
         * ticker content, active transition blur and screen-space effects. */
        /* Re-rasterizing a layer for every shutter sample is CPU work that can
         * take the whole frame. Live output spends at most this much on it;
         * layers past the budget get the GPU transform blur of their current
         * raster instead. Export and prerender are not limited. */
        constexpr double kMotionRasterBudgetMs = 6.0;
        const bool budgeted_raster = requires_full_temporal_pipeline &&
            temporal_base_raster && session->motion_temporal_depth == 0 &&
            entry.texture && title_gpu_render_session_is_realtime_output(session);
        int affordable_samples = 64;
        if (budgeted_raster) {
            const auto learnt =
                session->motion_sample_cost_ms.find(resolved_raster_id);
            const double cost = learnt != session->motion_sample_cost_ms.end()
                ? std::max(0.05, learnt->second) : 1.0;
            affordable_samples = static_cast<int>(std::clamp(
                (kMotionRasterBudgetMs - session->motion_budget_spent_ms) / cost,
                0.0, 64.0));
        }
        if (!requires_full_temporal_pipeline || affordable_samples < 2) {
            if (travel < 0.01) {
                return render_gpu_layer_to_target(
                    session, title, temporal_layer, title_time, target,
                    apply_pixel_effects, resolved_raster_id, opacity_override,
                    visibility_group_id, ignore_visibility,
                    composition_background, raster_override);
            }

            /* Match the dense pre-regression GPU sampler. The large source
             * slowdown fixed in dev288 came from recursively rebuilding the full
             * layer/effect pipeline per sample, not from these resident-texture
             * transform draws. Restore distance-adaptive density here while the
             * expensive temporal branch below keeps its separate budget. */
            int sample_cap = projected_motion
                ? (image_or_video_motion ? 64 : 48)
                : (image_or_video_motion ? 64 : 40);
            sample_cap = std::min(
                sample_cap,
                gpu_motion_blur_realtime_sample_cap(session, false, false));
            sample_cap = std::max(2, sample_cap);
            const double density = image_or_video_motion ? 1.50 : 1.00;

            use_transform_motion_fast_path = true;
            motion_shutter_start = start;
            motion_shutter_end = end;
            motion_transform_samples = gpu_motion_sampling_count(
                session, motion.effect_samples, travel, density, sample_cap);
            motion_trail_opacity = static_cast<float>(blur_mix);
        } else {
            /* A complete sampled layer can include several effect passes. When
             * temporal_base_raster is true it additionally performs CPU geometry
             * rasterization and a GPU upload per sample. Give that path its own
             * stricter source budget instead of treating all temporal work as
             * equivalent. */
            int sample_cap = temporal_base_raster
                ? (projected_motion ? 8 : 6)
                : (projected_motion
                    ? (image_or_video_motion ? 20 : 16)
                    : (image_or_video_motion ? 16 : 12));
            if (temporal_base_raster && image_or_video_motion)
                sample_cap += 2;
            sample_cap = std::min(
                sample_cap,
                gpu_motion_blur_realtime_sample_cap(
                    session, true, temporal_base_raster));
            if (session->editor_draft)
                sample_cap = std::min(sample_cap, temporal_base_raster ? 4 : 6);
            sample_cap = std::max(2, sample_cap);
            const double density = temporal_base_raster
                ? (projected_motion ? 0.18 : 0.12)
                : (projected_motion ? 0.42 : 0.30);
            const int samples = std::min(affordable_samples,
                gpu_motion_sampling_count(
                    session, motion.effect_samples, travel, density,
                    sample_cap));
            const auto raster_started = std::chrono::steady_clock::now();

            gs_texrender_t *local_motion_sample_target = nullptr;
            gs_texrender_t *local_motion_accum_target = nullptr;
            const bool nested_temporal_pass = session->motion_temporal_depth > 0;
            if (nested_temporal_pass) {
                local_motion_sample_target = fxm_create_motion_blur_sample_target(session->color_format);
                local_motion_accum_target = fxm_create_motion_blur_accumulation_target();
                if (!local_motion_sample_target ||
                    !local_motion_accum_target) {
                    if (local_motion_sample_target)
                        gs_texrender_destroy(local_motion_sample_target);
                    if (local_motion_accum_target)
                        gs_texrender_destroy(local_motion_accum_target);
                    session->last_error =
                        "Could not allocate nested Motion Blur render targets.";
                    return false;
                }
            }
            gs_texrender_t *motion_sample_target = nested_temporal_pass
                ? local_motion_sample_target : session->motion_sample_target;
            gs_texrender_t *motion_accum_target = nested_temporal_pass
                ? local_motion_accum_target : session->motion_accum_target;
            ++session->motion_temporal_depth;

            TitleGpuRenderSession::LayerRaster temporal_entry;
            bool temporal_resources_released = false;
            auto release_temporal_resources = [&]() noexcept {
                if (temporal_resources_released)
                    return;
                release_gpu_temporal_raster(session, temporal_entry);
                if (session->motion_temporal_depth > 0)
                    --session->motion_temporal_depth;
                if (local_motion_sample_target)
                    gs_texrender_destroy(local_motion_sample_target);
                if (local_motion_accum_target)
                    gs_texrender_destroy(local_motion_accum_target);
                local_motion_sample_target = nullptr;
                local_motion_accum_target = nullptr;
                temporal_resources_released = true;
            };
            auto temporal_resource_deleter = [&](void *) noexcept {
                release_temporal_resources();
            };
            std::unique_ptr<void, decltype(temporal_resource_deleter)>
                temporal_resource_guard(
                    static_cast<void *>(&temporal_entry), temporal_resource_deleter);

            struct vec4 accumulation_clear;
            vec4_zero(&accumulation_clear);
            bool accumulation_ok = begin_gpu_target(
                motion_accum_target, session->width, session->height,
                accumulation_clear);
            bool temporal_sample_exception = false;
            std::string temporal_sample_exception_message;
            if (accumulation_ok)
                gs_texrender_end(motion_accum_target);
            int accumulated_samples = 0;
            auto accumulate_texture = [&](gs_texture_t *sample_texture,
                                          float sample_weight) -> bool {
                if (!sample_texture || sample_weight <= 0.0f)
                    return false;
                if (!append_gpu_temporal_sample(
                        session, sample_texture, sample_weight,
                        motion_accum_target))
                    return false;
                ++accumulated_samples;
                return true;
            };
            auto render_temporal_sample = [&](double sample_time) -> bool {
                /* This frame waits for a shader and is drawn again: its other
                 * exposures would be rasterised for nothing. */
                if (session->last_draw_deferred && session->last_error &&
                    std::strncmp(session->last_error, "Shader compile pending:", 23) == 0)
                    return false;
                TitleGpuRenderSession::LayerRaster *sample_entry =
                    raster_override;
                if (temporal_base_raster) {
                    switch (build_gpu_temporal_raster(
                        session, title, temporal_layer, sample_time,
                        active_general_blur, temporal_entry,
                        temporal_sample_exception_message)) {
                    case GpuTemporalRaster::Empty:
                        /* Empty Trim Paths/text-transition samples are real
                         * transparent exposure samples, not render failures. */
                        return copy_full_canvas_gpu_texture(
                            session, nullptr, motion_sample_target);
                    case GpuTemporalRaster::Failed:
                        temporal_sample_exception =
                            !temporal_sample_exception_message.empty();
                        return false;
                    case GpuTemporalRaster::Ready:
                        break;
                    }
                    sample_entry = &temporal_entry;
                }

                try {
                    return render_gpu_layer_to_target(
                        session, title, temporal_layer, sample_time,
                        motion_sample_target, apply_pixel_effects,
                        resolved_raster_id, opacity_override,
                        visibility_group_id, ignore_visibility,
                        composition_background, sample_entry);
                } catch (const std::exception &error) {
                    temporal_sample_exception = true;
                    temporal_sample_exception_message = error.what();
                    FXM_LOG_ERROR("GpuPipeline", QStringLiteral(
                        "stage=temporal-sample-render-exception title=%1 layer=%2 sampleTime=%3 error=%4 fallback=current-transition-frame")
                        .arg(QString::fromStdString(title.id))
                        .arg(QString::fromStdString(layer.id))
                        .arg(sample_time, 0, 'f', 9)
                        .arg(QString::fromUtf8(error.what())));
                    return false;
                } catch (...) {
                    temporal_sample_exception = true;
                    temporal_sample_exception_message =
                        "unknown temporal sample render exception";
                    FXM_LOG_ERROR("GpuPipeline", QStringLiteral(
                        "stage=temporal-sample-render-exception title=%1 layer=%2 sampleTime=%3 error=unknown fallback=current-transition-frame")
                        .arg(QString::fromStdString(title.id))
                        .arg(QString::fromStdString(layer.id))
                        .arg(sample_time, 0, 'f', 9));
                    return false;
                }
            };
            auto render_and_accumulate = [&](double sample_time,
                                             float sample_weight) -> bool {
                if (!render_temporal_sample(sample_time))
                    return false;
                return accumulate_texture(
                    gs_texrender_get_texture(motion_sample_target),
                    sample_weight);
            };

            /* Integrate a normalized shutter exposure plus the max-alpha
             * envelope of the same samples. Development Version 296 resolves
             * temporal color against that envelope; the current frame is only
             * rendered for an authored partial dry/wet mix. */
            const float sample_weight =
                1.0f / static_cast<float>(samples);
            for (int i = 0; accumulation_ok && i < samples; ++i) {
                const double f = (static_cast<double>(i) + 0.5) /
                                 static_cast<double>(samples);
                const double sample_time = start + (end - start) * f;
                if (!render_and_accumulate(sample_time, sample_weight)) {
                    accumulation_ok = false;
                    break;
                }
            }

            if (accumulation_ok && accumulated_samples > 0) {
                gs_texture_t *exposure_texture =
                    gs_texrender_get_texture(motion_accum_target);
                gs_texture_t *current_texture = exposure_texture;
                if (blur_mix < 0.9999) {
                    accumulation_ok = render_temporal_sample(title_time);
                    if (accumulation_ok)
                        current_texture =
                            gs_texrender_get_texture(motion_sample_target);
                }
                if (accumulation_ok) {
                    accumulation_ok = resolve_gpu_motion_blur(
                        session, exposure_texture, current_texture,
                        static_cast<float>(blur_mix), target);
                }
            }
            release_temporal_resources();
            if (budgeted_raster) {
                const double elapsed_ms =
                    std::chrono::duration<double, std::milli>(
                        std::chrono::steady_clock::now() - raster_started)
                        .count();
                session->motion_budget_spent_ms += elapsed_ms;
                double &cost = session->motion_sample_cost_ms
                    .try_emplace(resolved_raster_id, elapsed_ms / samples)
                    .first->second;
                cost += (elapsed_ms / samples - cost) * 0.1;
            }
            if (!accumulation_ok) {
                /* A transition sample may fail because its dynamic text raster
                 * throws, a first-use temporal shader is still compiling, or a
                 * nested target cannot be acquired. Motion Blur is optional;
                 * the authored transition is not. Re-render the displayed frame
                 * through the normal stack with Motion Blur removed instead of
                 * letting an exception escape into Qt/OBS or dropping the layer. */
                FXM_LOG_WARNING("GpuPipeline", QStringLiteral(
                    "stage=temporal-fallback title=%1 layer=%2 time=%3 activeTextTransition=%4 exception=%5 reason=%6")
                    .arg(QString::fromStdString(title.id))
                    .arg(QString::fromStdString(layer.id))
                    .arg(title_time, 0, 'f', 9)
                    .arg(active_text_transition ? 1 : 0)
                    .arg(temporal_sample_exception ? 1 : 0)
                    .arg(temporal_sample_exception_message.empty()
                        ? QStringLiteral("temporal-pass-unavailable")
                        : QString::fromStdString(
                              temporal_sample_exception_message)));
                return render_gpu_layer_to_target(
                    session, title, temporal_layer, title_time, target,
                    apply_pixel_effects, resolved_raster_id, opacity_override,
                    visibility_group_id, ignore_visibility,
                    composition_background, raster_override);
            }
            return true;
        }
    }

    /* A time-sampled geometry/text source may be transparent at the displayed
     * frame while still contributing visible shutter samples. Defer the normal
     * missing-raster rejection until after Motion Blur has had that chance. */
    if (!transition_input && !entry.texture)
        return false;

    gs_texture_t *source_texture = transition_input
        ? session->transition_input_textures[layer.transition_input_slot]
        : entry.texture;
    const uint32_t source_width = transition_input
        ? std::max(1u, session->transition_input_width) : entry.width;
    const uint32_t source_height = transition_input
        ? std::max(1u, session->transition_input_height) : entry.height;

    QPointF draw_origin = entry.origin;
    double draw_logical_width = entry.logical_width;
    double draw_logical_height = entry.logical_height;
    QRectF draw_clip_rect = entry.image_clip_rect;
    double draw_base_box_width = entry.base_box_width;
    double draw_base_box_height = entry.base_box_height;
    if (transition_input) {
        /* Scene inputs are rectangular shape surfaces. Map the complete OBS
         * scene texture directly into the authored layer box instead of using
         * dimensions cropped from the editor placeholder raster. */
        const double local_time = std::max(0.0, resolved_time - layer.in_time);
        draw_base_box_width = std::max(0.0001, eval_box_width(layer, local_time));
        draw_base_box_height = std::max(0.0001, eval_box_height(layer, local_time));
        draw_logical_width = draw_base_box_width;
        draw_logical_height = draw_base_box_height;
        draw_origin = QPointF(
            -eval_origin_x(layer, local_time) * draw_base_box_width,
            -eval_origin_y(layer, local_time) * draw_base_box_height);
        draw_clip_rect = QRectF();
        entry.base_box_width = draw_base_box_width;
        entry.base_box_height = draw_base_box_height;
        entry.logical_width = draw_logical_width;
        entry.logical_height = draw_logical_height;
        entry.origin = draw_origin;
        entry.layer_box_rect = QRectF(0.0, 0.0, draw_logical_width,
                                      draw_logical_height);
        entry.image_clip_rect = QRectF();
    }
    /* Scene A/B pixels change every transition frame. input != entry.texture
     * disables the ordinary effect cache, while passing the entry preserves
     * the same local shape geometry used by masks and effects. */
    gs_texture_t *local_texture = apply_pixel_effects
        ? apply_gpu_layer_effect_stack(
              session, layer, resolved_time, source_texture, source_width,
              source_height, &entry, false, composition_background, false,
              static_cast<int>(LayerEffectSpace::LayerSpace))
        : source_texture;
    if (!local_texture)
        return false;

    const bool compositor_visible = visibility_group_id.empty()
        ? gpu_layer_chain_visible(title, layer, title_time)
        : gpu_layer_visible_in_group_compositor(title, layer, title_time,
                                                visibility_group_id);
    const double current_opacity = (ignore_visibility || compositor_visible)
        ? (opacity_override >= 0.0
            ? std::clamp(opacity_override, 0.0, 1.0)
            : std::clamp(gpu_layer_chain_opacity(title, layer, title_time),
                         0.0, 1.0))
        : 0.0;

    if (use_transform_motion_fast_path && current_opacity > 0.0 &&
        motion_transform_samples >= 2) {
        /* The fast path uses the same normalized exposure as the complete
         * effect/transition path. At full strength no current-frame color is
         * rendered; partial effect opacity alone creates a conventional
         * premultiplied dry/wet mix. */
        gs_texrender_t *local_motion_sample_target = nullptr;
        gs_texrender_t *local_motion_accum_target = nullptr;
        const bool nested_temporal_pass = session->motion_temporal_depth > 0;
        if (nested_temporal_pass) {
            local_motion_sample_target = fxm_create_motion_blur_sample_target(session->color_format);
            local_motion_accum_target = fxm_create_motion_blur_accumulation_target();
            if (!local_motion_sample_target || !local_motion_accum_target) {
                if (local_motion_sample_target)
                    gs_texrender_destroy(local_motion_sample_target);
                if (local_motion_accum_target)
                    gs_texrender_destroy(local_motion_accum_target);
                session->last_error =
                    "Could not allocate nested fast Motion Blur render targets.";
                return false;
            }
        }
        gs_texrender_t *motion_sample_target = nested_temporal_pass
            ? local_motion_sample_target : session->motion_sample_target;
        gs_texrender_t *motion_accum_target = nested_temporal_pass
            ? local_motion_accum_target : session->motion_accum_target;
        ++session->motion_temporal_depth;

        struct vec4 motion_clear;
        vec4_zero(&motion_clear);
        auto shutter_sample_visible = [&](double sample_time) {
            return ignore_visibility ||
                (visibility_group_id.empty()
                    ? gpu_layer_chain_visible(title, layer, sample_time)
                    : gpu_layer_visible_in_group_compositor(
                          title, layer, sample_time, visibility_group_id));
        };
        const bool integrated = integrate_gpu_transform_motion(
            session, entry, title, layer, local_texture, draw_origin,
            source_width, source_height, draw_logical_width,
            draw_logical_height, draw_clip_rect, draw_base_box_width,
            draw_base_box_height, motion_shutter_start, motion_shutter_end,
            motion_transform_samples, static_cast<float>(current_opacity),
            shutter_sample_visible, motion_accum_target);
        bool motion_ok = integrated || begin_gpu_target(
            motion_accum_target, session->width, session->height, motion_clear);
        if (motion_ok && !integrated) {
            gs_blend_state_push();
            gs_enable_blending(true);
            gs_blend_function(GS_BLEND_ONE, GS_BLEND_ONE);
            gs_blend_op(GS_BLEND_OP_ADD);
            const float sample_weight = static_cast<float>(
                current_opacity / static_cast<double>(motion_transform_samples));
            for (int i = 0; i < motion_transform_samples; ++i) {
                const double f = (static_cast<double>(i) + 0.5) /
                                 static_cast<double>(motion_transform_samples);
                const double sample_time = motion_shutter_start +
                    (motion_shutter_end - motion_shutter_start) * f;
                if (!shutter_sample_visible(sample_time))
                    continue;
                draw_gpu_layer_texture(
                    session, &entry, title, layer, local_texture,
                    draw_origin, source_width, source_height,
                    draw_logical_width, draw_logical_height,
                    draw_clip_rect, draw_base_box_width,
                    draw_base_box_height, sample_time, sample_weight);
            }
            gs_blend_state_pop();
            gs_texrender_end(motion_accum_target);
        }

        gs_texture_t *exposure_texture = motion_ok
            ? gs_texrender_get_texture(motion_accum_target) : nullptr;
        gs_texture_t *current_texture = exposure_texture;
        if (motion_ok && motion_trail_opacity < 0.9999f) {
            motion_ok = begin_gpu_target(
                motion_sample_target, session->width, session->height,
                motion_clear);
            if (motion_ok) {
                gs_enable_blending(true);
                gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
                draw_gpu_layer_texture(
                    session, &entry, title, layer, local_texture,
                    draw_origin, source_width, source_height,
                    draw_logical_width, draw_logical_height,
                    draw_clip_rect, draw_base_box_width,
                    draw_base_box_height, title_time,
                    static_cast<float>(current_opacity));
                gs_texrender_end(motion_sample_target);
                current_texture =
                    gs_texrender_get_texture(motion_sample_target);
            }
        }
        if (motion_ok) {
            motion_ok = resolve_gpu_motion_blur(
                session, exposure_texture, current_texture,
                motion_trail_opacity, target);
        }

        --session->motion_temporal_depth;
        if (local_motion_sample_target)
            gs_texrender_destroy(local_motion_sample_target);
        if (local_motion_accum_target)
            gs_texrender_destroy(local_motion_accum_target);
        return motion_ok;
    }

    struct vec4 clear;
    vec4_zero(&clear);
    if (!begin_gpu_target(target, session->width, session->height, clear))
        return false;
    if (current_opacity > 0.0) {
        gs_enable_blending(true);
        gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
        draw_gpu_layer_texture(session, &entry, title, layer, local_texture,
                               draw_origin, source_width, source_height,
                               draw_logical_width, draw_logical_height,
                               draw_clip_rect, draw_base_box_width,
                               draw_base_box_height, title_time,
                               static_cast<float>(current_opacity));
    }
    gs_texrender_end(target);

    /* Screen-space effects consume the already transformed full-canvas layer.
     * Motion Blur recursively executes this complete normal path for every
     * shutter sample, therefore these effects are inside (below) Motion Blur
     * instead of being applied once to the already blurred result. */
    if (apply_pixel_effects) {
        gs_texture_t *projected = gs_texrender_get_texture(target);
        gs_texture_t *screen_effected = apply_gpu_layer_effect_stack(
            session, layer, resolved_time, projected, session->width,
            session->height, nullptr, false, composition_background, true,
            static_cast<int>(LayerEffectSpace::ScreenSpace));
        if (!screen_effected)
            return false;
        if (screen_effected != projected &&
            !copy_full_canvas_gpu_texture(session, screen_effected, target))
            return false;
    }
    return true;
}

static bool copy_full_canvas_gpu_texture(TitleGpuRenderSession *session,
                                         gs_texture_t *texture,
                                         gs_texrender_t *target);

static gs_texture_t *apply_gpu_mask(TitleGpuRenderSession *session,
                                    gs_texture_t *layer_texture,
                                    gs_texture_t *mask_texture,
                                    MaskMode mode)
{
    if (!session || !layer_texture || !mask_texture || mode == MaskMode::None)
        return layer_texture;

    /* Never sample a texture while rendering back into the texrender that owns
     * it. Group composition can legitimately leave its complete foreground in
     * masked_target when a child has its own matte. Applying the group target
     * matte directly would then create a GPU read/write feedback loop and the
     * group would appear unmasked or empty depending on the backend. Snapshot
     * any aliased input into an independent full-canvas texture first. */
    gs_texrender_t *layer_snapshot = nullptr;
    gs_texrender_t *mask_snapshot = nullptr;
    gs_texture_t *masked_storage = session->masked_target_resource
        ? fxm::obs_plugin::native_texture(
              session->masked_target_resource->texture())
        : nullptr;
    if (masked_storage && layer_texture == masked_storage) {
        layer_snapshot = gs_texrender_create(session->color_format, GS_ZS_NONE);
        if (!layer_snapshot ||
            !copy_full_canvas_gpu_texture(session, layer_texture, layer_snapshot)) {
            if (layer_snapshot)
                gs_texrender_destroy(layer_snapshot);
            return nullptr;
        }
        layer_texture = gs_texrender_get_texture(layer_snapshot);
    }
    if (masked_storage && mask_texture == masked_storage) {
        mask_snapshot = gs_texrender_create(session->color_format, GS_ZS_NONE);
        if (!mask_snapshot ||
            !copy_full_canvas_gpu_texture(session, mask_texture, mask_snapshot)) {
            if (layer_snapshot)
                gs_texrender_destroy(layer_snapshot);
            if (mask_snapshot)
                gs_texrender_destroy(mask_snapshot);
            return nullptr;
        }
        mask_texture = gs_texrender_get_texture(mask_snapshot);
    }

    if (!session->mask_effect &&
        !ensure_session_shader_effect(
            session, session->mask_effect, "core:mask", "GPU mask",
            kGpuMaskEffect, "obs-fxm-gpu-mask.effect",
            &session->mask_effect)) {
        if (layer_snapshot) gs_texrender_destroy(layer_snapshot);
        if (mask_snapshot) gs_texrender_destroy(mask_snapshot);
        return nullptr;
    }
    struct vec4 clear;
    vec4_zero(&clear);
    if (!begin_gpu_target(session->masked_target, session->width, session->height, clear)) {
        if (layer_snapshot) gs_texrender_destroy(layer_snapshot);
        if (mask_snapshot) gs_texrender_destroy(mask_snapshot);
        return nullptr;
    }
    gs_eparam_t *image = fxm_effect_param(session->mask_effect, "image");
    gs_eparam_t *mask = fxm_effect_param(session->mask_effect, "maskImage");
    gs_eparam_t *mask_mode = fxm_effect_param(session->mask_effect, "maskMode");
    if (!image || !mask || !mask_mode) {
        gs_texrender_end(session->masked_target);
        if (layer_snapshot) gs_texrender_destroy(layer_snapshot);
        if (mask_snapshot) gs_texrender_destroy(mask_snapshot);
        return nullptr;
    }
    gs_effect_set_texture(image, layer_texture);
    gs_effect_set_texture(mask, mask_texture);
    gs_effect_set_int(mask_mode, (int)mode);
    gs_enable_blending(false);
    /* Full-canvas mask composition must never inherit the model matrix left by
     * the OBS source, editor presentation, or a preceding transformed layer.
     * The mask shader samples both full-canvas textures in normalized UV space;
     * applying an inherited translate/scale/rotation moves the fullscreen quad
     * away from the target and makes otherwise valid layer masks appear empty. */
    gs_matrix_push();
    gs_matrix_identity();
    while (gs_effect_loop(session->mask_effect, "Draw"))
        gs_draw_sprite(layer_texture, 0, session->width, session->height);
    gs_matrix_pop();
    gs_texrender_end(session->masked_target);
    gs_texture_t *result = fxm::obs_plugin::native_texture(
        session->masked_target_resource->texture());
    if (layer_snapshot) gs_texrender_destroy(layer_snapshot);
    if (mask_snapshot) gs_texrender_destroy(mask_snapshot);
    return result;
}

static bool copy_full_canvas_gpu_texture(TitleGpuRenderSession *session,
                                         gs_texture_t *texture,
                                         gs_texrender_t *target)
{
    if (!session || !target)
        return false;
    struct vec4 clear;
    vec4_zero(&clear);
    if (!begin_gpu_target(target, session->width, session->height, clear))
        return false;
    if (texture) {
        gs_eparam_t *image = session->blit_effect
            ? fxm_effect_param(session->blit_effect, "image")
            : nullptr;
        if (!session->blit_effect || !image) {
            gs_texrender_end(target);
            return false;
        }
        gs_effect_set_texture(image, texture);
        gs_enable_blending(false);
        /* Publishing a retained matte is also a full-canvas pass. Keep it
         * transform-neutral for the same reason as apply_gpu_mask(). */
        gs_matrix_push();
        gs_matrix_identity();
        while (gs_effect_loop(session->blit_effect, "Draw"))
            gs_draw_sprite(texture, 0, session->width, session->height);
        gs_matrix_pop();
    }
    gs_texrender_end(target);
    return true;
}

static bool replace_full_canvas_gpu_texture(TitleGpuRenderSession *session,
                                            gs_texture_t *texture,
                                            gs_texrender_t *target)
{
    if (!session || !texture || !target ||
        gs_texture_get_width(texture) != session->width ||
        gs_texture_get_height(texture) != session->height)
        return false;
    /* A resource copy cannot convert: draw a floating-point frame into the
     * 8-bit surface instead. */
    if (gs_texture_get_color_format(texture) == GS_RGBA16F)
        return copy_full_canvas_gpu_texture(session, texture, target);

    /* Publication is not a composition pass. Allocate and canonically clear
     * the inactive presentation target, then replace its complete resource.
     * This cannot inherit a projection/model matrix from a preceding 3D draw,
     * and a transparent frame overwrites every pixel of the older frame. */
    struct vec4 clear;
    vec4_zero(&clear);
    if (!begin_gpu_target(target, session->width, session->height, clear))
        return false;
    gs_texrender_end(target);

    gs_texture_t *destination = gs_texrender_get_texture(target);
    if (!destination || destination == texture ||
        gs_texture_get_width(destination) != session->width ||
        gs_texture_get_height(destination) != session->height ||
        gs_texture_get_color_format(destination) !=
            gs_texture_get_color_format(texture))
        return false;
    gs_copy_texture(destination, texture);
    return true;
}


enum class ExternalBackgroundMapping {
    Rectangle = 0,
    CurrentTransform = 1,
};

static bool ensure_external_background_snapshot(
    TitleGpuRenderSession *session, uint32_t width, uint32_t height,
    enum gs_color_format format)
{
    if (!session || width == 0 || height == 0 || format == GS_UNKNOWN)
        return false;
    const bool recreate = !session->external_background_snapshot ||
        session->external_background_snapshot_width != width ||
        session->external_background_snapshot_height != height ||
        session->external_background_snapshot_format != format;
    if (!recreate)
        return true;
    session->external_background_snapshot_resource.reset();
    session->external_background_snapshot = nullptr;
    fxm::rendering::TextureDescriptor descriptor;
    descriptor.extent = {width, height};
    descriptor.usage = fxm::rendering::TextureUsage::Immutable;
    session->external_background_snapshot_resource =
        g_obs_render_backend.create_texture_with_native_format(
            descriptor, format, nullptr, nullptr);
    session->external_background_snapshot =
        fxm::obs_plugin::native_texture(
            session->external_background_snapshot_resource.get());
    if (!session->external_background_snapshot) {
        session->external_background_snapshot_resource.reset();
        session->external_background_snapshot_width = 0;
        session->external_background_snapshot_height = 0;
        session->external_background_snapshot_format = GS_UNKNOWN;
        return false;
    }
    session->external_background_snapshot_width = width;
    session->external_background_snapshot_height = height;
    session->external_background_snapshot_format = format;
    return true;
}

static gs_texture_t *render_external_background_local_locked(
    TitleGpuRenderSession *session, gs_texture_t *background,
    uint32_t background_width, uint32_t background_height,
    ExternalBackgroundMapping mapping, const struct matrix4 *local_to_background,
    float rect_x, float rect_y, float rect_width, float rect_height,
    uint32_t logical_width, uint32_t logical_height)
{
    if (!session || !background || background_width == 0 ||
        background_height == 0 || session->width == 0 || session->height == 0)
        return nullptr;
    const fxm::rendering::Extent2D target_extent = {
        session->width, session->height};
    if (session->external_background_local &&
        (session->external_background_local->descriptor().extent.width !=
             target_extent.width ||
         session->external_background_local->descriptor().extent.height !=
             target_extent.height)) {
        session->external_background_local.reset();
    }
    if (!session->external_background_local) {
        fxm::rendering::RenderTargetDescriptor descriptor;
        descriptor.extent = target_extent;
        descriptor.color_format = fxm::rendering::TextureFormat::RGBA8;
        descriptor.depth_stencil = false;
        session->external_background_local =
            g_obs_render_backend.create_render_target(descriptor, nullptr);
    }
    if (!session->external_background_effect)
        (void)ensure_session_shader_effect(
            session, session->external_background_effect,
            "core:external-background", "External background",
            kGpuExternalBackgroundEffect,
            "obs-fxm-external-background.effect",
            &session->external_background_effect);
    if (!session->external_background_local ||
        !session->external_background_effect)
        return nullptr;

    struct vec4 clear;
    vec4_zero(&clear);
    fxm::rendering::FrameDescriptor frame;
    frame.output_extent = target_extent;
    if (!g_obs_render_backend.begin_frame(
            *session->external_background_local, frame, nullptr))
        return nullptr;
    gs_enable_color(true, true, true, true);
    gs_enable_depth_test(false);
    gs_depth_function(GS_LEQUAL);
    gs_set_cull_mode(GS_NEITHER);
    gs_enable_blending(false);
    gs_ortho(0.0f, static_cast<float>(session->width), 0.0f,
             static_cast<float>(session->height), -100.0f, 100.0f);
    gs_clear(GS_CLEAR_COLOR, &clear, 1.0f, 0);

    gs_effect_t *effect = session->external_background_effect;
    gs_eparam_t *background_param =
        fxm_effect_param(effect, "background");
    gs_eparam_t *matrix_param =
        fxm_effect_param(effect, "localToBackground");
    gs_eparam_t *background_size_param =
        fxm_effect_param(effect, "backgroundSize");
    gs_eparam_t *logical_size_param =
        fxm_effect_param(effect, "logicalSize");
    gs_eparam_t *rect_param =
        fxm_effect_param(effect, "backgroundRect");
    gs_eparam_t *title_background_param =
        fxm_effect_param(effect, "titleBackground");
    gs_eparam_t *mapping_param =
        fxm_effect_param(effect, "mappingMode");
    if (!background_param || !matrix_param || !background_size_param ||
        !logical_size_param || !rect_param || !title_background_param ||
        !mapping_param) {
        (void)g_obs_render_backend.end_frame(nullptr);
        return nullptr;
    }

    struct matrix4 mapping_matrix;
    if (local_to_background)
        matrix4_copy(&mapping_matrix, local_to_background);
    else
        matrix4_identity(&mapping_matrix);
    struct vec2 background_size;
    vec2_set(&background_size, static_cast<float>(background_width),
             static_cast<float>(background_height));
    struct vec2 logical_size;
    vec2_set(&logical_size, static_cast<float>(std::max(1u, logical_width)),
             static_cast<float>(std::max(1u, logical_height)));
    struct vec4 background_rect;
    vec4_set(&background_rect, rect_x, rect_y, rect_width, rect_height);
    double r, g, b, a;
    unpack_color(session->title.bg_color, r, g, b, a);
    struct vec4 title_background;
    vec4_set(&title_background, static_cast<float>(r * a),
             static_cast<float>(g * a), static_cast<float>(b * a),
             static_cast<float>(a));

    gs_effect_set_texture(background_param, background);
    gs_effect_set_matrix4(matrix_param, &mapping_matrix);
    gs_effect_set_vec2(background_size_param, &background_size);
    gs_effect_set_vec2(logical_size_param, &logical_size);
    gs_effect_set_vec4(rect_param, &background_rect);
    gs_effect_set_vec4(title_background_param, &title_background);
    gs_effect_set_int(mapping_param, static_cast<int>(mapping));
    gs_enable_blending(false);
    while (gs_effect_loop(effect, "Draw"))
        gs_draw_sprite(background, 0, session->width, session->height);
    if (!g_obs_render_backend.end_frame(nullptr))
        return nullptr;
    return fxm::obs_plugin::native_texture(
        session->external_background_local->texture());
}
