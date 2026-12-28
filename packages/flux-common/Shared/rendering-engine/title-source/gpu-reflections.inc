/* Real-time reflections of 3D layers.
 *
 * Both techniques read a canvas-sized surface image (view depth, world normal,
 * strength and roughness) drawn like the ambient occlusion depth. Planar
 * reflections add a half-size image of the scene mirrored in one flat layer;
 * screen-space reflections trace the surface image itself. */

static constexpr const char *kGpuReflectionEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d surfaceImage;
uniform texture2d colorImage;
uniform texture2d planarImage;
uniform texture2d reflectionImage;
uniform float2 canvasSize;
/* A view depth d at uv is originBase + uv * origin axes +
 * (rayBase + uv * ray axes) * d. */
uniform float3 cameraEye;
uniform float3 cameraForward;
uniform float3 originBase;
uniform float3 originU;
uniform float3 originV;
uniform float3 rayBase;
uniform float3 rayU;
uniform float3 rayV;
uniform int orthographic;
uniform int planarEnabled;
uniform int traceEnabled;
uniform float3 mirrorNormal;
uniform float mirrorOffset;
sampler_state linearSampler {
    Filter = Linear;
    AddressU = Clamp;
    AddressV = Clamp;
};
sampler_state pointSampler {
    Filter = Point;
    AddressU = Clamp;
    AddressV = Clamp;
};
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v)
{
    VertDataOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.uv = v.uv;
    return o;
}
float3 decode_normal(float2 encoded)
{
    float3 n = float3(encoded, 1.0 - abs(encoded.x) - abs(encoded.y));
    if (n.z < 0.0) {
        float2 folded = (1.0 - abs(n.yx)) *
            float2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n = float3(folded, n.z);
    }
    return normalize(n);
}
float3 world_at(float2 uv, float depth)
{
    return originBase + originU * uv.x + originV * uv.y +
        (rayBase + rayU * uv.x + rayV * uv.y) * depth;
}
float2 uv_of(float3 position, float depth)
{
    float3 offset;
    float3 axisU;
    float3 axisV;
    if (orthographic != 0) {
        offset = position - originBase - rayBase * depth;
        axisU = originU;
        axisV = originV;
    } else {
        offset = (position - cameraEye) / depth - rayBase;
        axisU = rayU;
        axisV = rayV;
    }
    return float2(dot(offset, axisU) / dot(axisU, axisU),
                  dot(offset, axisV) / dot(axisV, axisV));
}
float4 trace(float3 position, float3 normal, float depth)
{
    float3 viewRay = orthographic != 0
        ? cameraForward : normalize(position - cameraEye);
    float3 direction = reflect(viewRay, normal);
    float3 start = position + normal * (depth * 0.002);
    float reach = depth * 3.0;
    float previous = 0.0;
    [loop] for (int i = 1; i <= 112; ++i) {
        float fraction = float(i) / 112.0;
        float t = reach * fraction * fraction;
        float3 probe = start + direction * t;
        float probeDepth = dot(probe - cameraEye, cameraForward);
        if (probeDepth <= 1.0)
            break;
        float2 uv = uv_of(probe, probeDepth);
        if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0)
            break;
        float stored = surfaceImage.SampleLevel(pointSampler, uv, 0.0).r;
        float thickness = depth * 0.02 + (t - previous);
        if (stored > 0.0 && probeDepth > stored &&
            probeDepth - stored < thickness) {
            float low = previous;
            float high = t;
            [loop] for (int step = 0; step < 6; ++step) {
                float middle = (low + high) * 0.5;
                float3 point3 = start + direction * middle;
                float pointDepth = dot(point3 - cameraEye, cameraForward);
                float found = surfaceImage.SampleLevel(
                    pointSampler, uv_of(point3, pointDepth), 0.0).r;
                if (found > 0.0 && pointDepth > found)
                    high = middle;
                else
                    low = middle;
            }
            float3 hit = start + direction * high;
            float hitDepth = dot(hit - cameraEye, cameraForward);
            float2 hitUv = uv_of(hit, hitDepth);
            float4 seen = surfaceImage.SampleLevel(pointSampler, hitUv, 0.0);
            /* The ray only passed behind a silhouette, or came from the
             * back of what is seen there: keep marching. */
            if (seen.r <= 0.0 || abs(hitDepth - seen.r) > depth * 0.006 ||
                dot(decode_normal(seen.gb), direction) > -0.05) {
                previous = t;
                continue;
            }
            float2 border = min(hitUv, float2(1.0, 1.0) - hitUv);
            float fade = saturate(min(border.x, border.y) * 12.0) *
                saturate((1.0 - fraction) * 4.0);
            return colorImage.SampleLevel(linearSampler, hitUv, 0.0) * fade;
        }
        previous = t;
    }
    return float4(0.0, 0.0, 0.0, 0.0);
}
float4 PSTrace(VertDataOut v) : TARGET
{
    float4 surface = surfaceImage.SampleLevel(pointSampler, v.uv, 0.0);
    float depth = surface.r;
    float packedValue = abs(surface.a);
    float strength = floor(packedValue) / 255.0;
    if (depth <= 0.0 || strength <= 0.0)
        return float4(0.0, 0.0, 0.0, 0.0);
    float3 normal = decode_normal(surface.gb);
    float3 position = world_at(v.uv, depth);
    if (planarEnabled != 0 && surface.a < 0.0 &&
        abs(dot(normal, mirrorNormal)) > 0.98 &&
        abs(dot(position, mirrorNormal) - mirrorOffset) < 2.0)
        return planarImage.SampleLevel(linearSampler, v.uv, 0.0) * strength;
    if (traceEnabled != 0)
        return trace(position, normal, depth) * strength;
    return float4(0.0, 0.0, 0.0, 0.0);
}
/* One direction of a Gaussian over the reflection. Rays that missed count as
 * empty, so the border between a hit and the sky fades instead of cutting.
 * Only pixels of the same surface are mixed. */
float4 soften(float2 uv, float2 axis)
{
    float4 surface = surfaceImage.SampleLevel(pointSampler, uv, 0.0);
    float packedValue = abs(surface.a);
    if (surface.r <= 0.0 || packedValue < 1.0)
        return float4(0.0, 0.0, 0.0, 0.0);
    float roughness = saturate(frac(packedValue) / 0.9);
    /* A planar mirror has no hit border to hide and may stay crisp. */
    float radius = ((surface.a < 0.0 ? 1.0 : 6.0) + roughness * 70.0) *
        canvasSize.y / 1080.0;
    float3 normal = decode_normal(surface.gb);
    float3 position = world_at(uv, surface.r);
    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float total = 0.0;
    for (int i = -12; i <= 12; ++i) {
        float x = float(i) / 12.0;
        float2 tapUv = uv + axis * (x * radius) / canvasSize;
        float4 tap = surfaceImage.SampleLevel(pointSampler, tapUv, 0.0);
        if (tap.r <= 0.0 || abs(tap.a) < 1.0 ||
            dot(decode_normal(tap.gb), normal) < 0.85 ||
            abs(dot(world_at(tapUv, tap.r) - position, normal)) >
                surface.r * 0.006)
            continue;
        float weight = exp(-3.0 * x * x);
        sum += reflectionImage.SampleLevel(linearSampler, tapUv, 0.0) * weight;
        total += weight;
    }
    return total > 0.0 ? sum / total : float4(0.0, 0.0, 0.0, 0.0);
}
float4 PSSoftenX(VertDataOut v) : TARGET
{
    return soften(v.uv, float2(1.0, 0.0));
}
float4 PSSoftenY(VertDataOut v) : TARGET
{
    return soften(v.uv, float2(0.0, 1.0));
}
/* Adds the reflection to the pass, keeping its coverage. */
float4 PSApply(VertDataOut v) : TARGET
{
    float4 color = colorImage.SampleLevel(pointSampler, v.uv, 0.0);
    float3 added = reflectionImage.SampleLevel(linearSampler, v.uv, 0.0).rgb;
    return float4(color.rgb + added * color.a, color.a);
}
technique Trace { pass { vertex_shader = VSDefault(v); pixel_shader = PSTrace(v); } }
technique SoftenX { pass { vertex_shader = VSDefault(v); pixel_shader = PSSoftenX(v); } }
technique SoftenY { pass { vertex_shader = VSDefault(v); pixel_shader = PSSoftenY(v); } }
technique Apply { pass { vertex_shader = VSDefault(v); pixel_shader = PSApply(v); } }
)";

/* The single mirror of a depth run. The normal faces the camera. */
struct GpuPlanarMirror {
    const Layer *layer = nullptr;
    QVector3D normal;
    float offset = 0.0f;
    QMatrix4x4 matrix;
};

static bool gpu_layer_reflects(const Title &title, const Layer &layer,
                               double title_time)
{
    const double local_time = std::max(
        0.0, gpu_layer_render_time(title, layer, title_time) - layer.in_time);
    return title.lighting_enabled && layer.material_accepts_lights &&
        (!layer.material_roughness_map.empty() ||
         layer.material_roughness.evaluate(local_time) < 0.85);
}

static GpuPlanarMirror gpu_planar_mirror(
    const Title &title, const std::vector<const Layer *> &layers,
    double title_time)
{
    GpuPlanarMirror mirror;
    if (!TitlePreferences::planar_reflections_enabled())
        return mirror;
    for (const auto &authored : title.layers) {
        const Layer *layer = authored.get();
        if (!layer || !layer->material_planar_reflector ||
            std::find(layers.begin(), layers.end(), layer) == layers.end() ||
            !gpu_layer_reflects(title, *layer, title_time))
            continue;
        const double time =
            gpu_layer_transform_time(title, *layer, title_time);
        const QMatrix4x4 world =
            fxm::transform3d::layer_world_matrix(title, *layer, time);
        float front = 0.0f;
        if (fxm::transform3d::layer_has_extrusion(title, *layer, time))
            front = static_cast<float>(
                fxm::transform3d::layer_extrusion_front_z(
                    *layer, layer->geometry_extrusion_depth.evaluate(std::max(
                        0.0, time - layer->in_time))));
        const QVector3D point = world.map(QVector3D(0.0f, 0.0f, front));
        QVector3D normal = world.inverted().transposed()
            .mapVector(QVector3D(0.0f, 0.0f, 1.0f)).normalized();
        const QVector3D eye = fxm::transform3d::evaluate(
            title, *layer, time).camera_position;
        if (QVector3D::dotProduct(normal, eye - point) < 0.0f)
            normal = -normal;
        const float offset = QVector3D::dotProduct(normal, point);
        const float x = normal.x(), y = normal.y(), z = normal.z();
        mirror.layer = layer;
        mirror.normal = normal;
        mirror.offset = offset;
        mirror.matrix = QMatrix4x4(
            1 - 2 * x * x, -2 * x * y, -2 * x * z, 2 * offset * x,
            -2 * x * y, 1 - 2 * y * y, -2 * y * z, 2 * offset * y,
            -2 * x * z, -2 * y * z, 1 - 2 * z * z, 2 * offset * z,
            0, 0, 0, 1);
        break;
    }
    return mirror;
}

/* Runs the reflection effect over surface_target and returns color with the
 * reflections added, or null while the effect is not ready. */
static gs_texture_t *composite_gpu_reflections(
    TitleGpuRenderSession *session, const Title &title, double camera_time,
    const std::string &camera_id,
    const fxm::transform3d::CameraRenderState &camera,
    const GpuPlanarMirror &mirror, gs_texture_t *planar, gs_texture_t *color)
{
    static const std::string reflection_source =
        gpu_effect_source_for_device(kGpuReflectionEffect);
    if (!session->reflection_effect &&
        !ensure_session_shader_effect(
            session, session->reflection_effect, "core:reflections",
            "GPU reflections", reflection_source.c_str(),
            "obs-fxm-gpu-reflections.effect", &session->reflection_effect))
        return nullptr;
    gs_effect_t *effect = session->reflection_effect;
    gs_texture_t *surface =
        gs_texrender_get_texture(session->reflection_surface_target);
    if (!effect || !surface || !color)
        return nullptr;

    const bool orthographic =
        camera.projection == CameraProjection::Orthographic;
    const double width = std::max(1, title.width);
    const double height = std::max(1, title.height);
    const std::array<QPointF, 4> corners {
        QPointF(width * 0.5, height * 0.5), QPointF(0.0, 0.0),
        QPointF(width, 0.0), QPointF(0.0, height)};
    std::array<QVector3D, 4> origins;
    std::array<QVector3D, 4> rays;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        if (!fxm::transform3d::canvas_world_ray(
                title, corners[i], camera_time, origins[i], rays[i],
                camera_id))
            return nullptr;
    }
    const QVector3D eye = camera.view.inverted().map(QVector3D());
    const QVector3D forward = rays[0];
    for (std::size_t i = 1; i < corners.size(); ++i) {
        if (orthographic) {
            origins[i] -= forward *
                QVector3D::dotProduct(origins[i] - eye, forward);
            rays[i] = forward;
        } else {
            const float along = QVector3D::dotProduct(rays[i], forward);
            if (along <= 0.000001f)
                return nullptr;
            rays[i] /= along;
            origins[i] = eye;
        }
    }

    auto set_vec3 = [effect](const char *name, const QVector3D &value) {
        if (gs_eparam_t *param = fxm_effect_param(effect, name)) {
            struct vec3 v;
            vec3_set(&v, value.x(), value.y(), value.z());
            gs_effect_set_vec3(param, &v);
        }
    };
    auto set_texture = [effect](const char *name, gs_texture_t *texture) {
        if (gs_eparam_t *param = fxm_effect_param(effect, name))
            gs_effect_set_texture(param, texture);
    };
    auto set_int = [effect](const char *name, int value) {
        if (gs_eparam_t *param = fxm_effect_param(effect, name))
            gs_effect_set_int(param, value);
    };
    auto draw = [&](gs_texrender_t *&target, uint32_t target_width,
                    uint32_t target_height, gs_color_format format,
                    const char *technique) -> gs_texture_t * {
        if (!target)
            target = gs_texrender_create(format, GS_ZS_NONE);
        if (!target)
            return nullptr;
        gs_texrender_reset(target);
        if (!gs_texrender_begin(target, target_width, target_height))
            return nullptr;
        gs_ortho(0.0f, static_cast<float>(session->width),
                 0.0f, static_cast<float>(session->height), -100.0f, 100.0f);
        gs_enable_color(true, true, true, true);
        gs_enable_depth_test(false);
        gs_enable_blending(false);
        gs_set_cull_mode(GS_NEITHER);
        gs_matrix_push();
        gs_matrix_identity();
        while (gs_effect_loop(effect, technique))
            gs_draw_sprite(surface, 0, session->width, session->height);
        gs_matrix_pop();
        gs_enable_blending(true);
        gs_texrender_end(target);
        return gs_texrender_get_texture(target);
    };

    /* libobs forgets parameter values when a pass ends. */
    auto set_view = [&]() {
        if (gs_eparam_t *size = fxm_effect_param(effect, "canvasSize")) {
            struct vec2 value;
            vec2_set(&value, static_cast<float>(session->width),
                     static_cast<float>(session->height));
            gs_effect_set_vec2(size, &value);
        }
        set_vec3("cameraEye", eye);
        set_vec3("cameraForward", forward);
        set_vec3("originBase", origins[1]);
        set_vec3("originU", origins[2] - origins[1]);
        set_vec3("originV", origins[3] - origins[1]);
        set_vec3("rayBase", rays[1]);
        set_vec3("rayU", rays[2] - rays[1]);
        set_vec3("rayV", rays[3] - rays[1]);
        set_int("orthographic", orthographic ? 1 : 0);
        set_int("planarEnabled", planar ? 1 : 0);
        set_int("traceEnabled",
                TitlePreferences::screen_space_reflections_enabled() ? 1 : 0);
        set_vec3("mirrorNormal", mirror.normal);
        if (gs_eparam_t *offset = fxm_effect_param(effect, "mirrorOffset"))
            gs_effect_set_float(offset, mirror.offset);
    };
    set_view();
    set_texture("surfaceImage", surface);
    set_texture("colorImage", color);
    set_texture("planarImage", planar ? planar : color);
    set_texture("reflectionImage", color);
    gs_texture_t *reflection = draw(
        session->reflection_trace_target, session->width, session->height,
        GS_RGBA16F, "Trace");
    if (!reflection)
        return nullptr;

    for (const bool vertical : {false, true}) {
        set_view();
        set_texture("surfaceImage", surface);
        set_texture("reflectionImage", reflection);
        reflection = draw(
            vertical ? session->reflection_trace_target
                     : session->reflection_blur_target,
            session->width, session->height, GS_RGBA16F,
            vertical ? "SoftenY" : "SoftenX");
        if (!reflection)
            return nullptr;
    }

    set_texture("surfaceImage", surface);
    set_texture("colorImage", color);
    set_texture("reflectionImage", reflection);
    return draw(session->reflection_output_target,
                gs_texture_get_width(color), gs_texture_get_height(color),
                session->color_format, "Apply");
}
