/* Material image maps and screen-space ambient occlusion of 3D layers. */

/* Id written beside the depth in shadow maps; 0 means none. */
static float gpu_shadow_caster_id(const Title &title, const Layer &layer)
{
    for (std::size_t index = 0; index < title.layers.size(); ++index) {
        if (title.layers[index].get() == &layer)
            return static_cast<float>(index + 1);
    }
    return 0.0f;
}

static void set_gpu_depth_output_param(const TitleGpuRenderSession *session,
                                       gs_effect_t *effect)
{
    gs_eparam_t *param = fxm_effect_param(effect, "depthOutput");
    if (!param)
        return;
    struct vec4 value;
    vec4_set(&value, session->depth_output[0], session->depth_output[1],
             session->depth_output[2], session->depth_output[3]);
    gs_effect_set_vec4(param, &value);
}

static void release_gpu_material_atlases(TitleGpuRenderSession *session)
{
    for (auto &entry : session->material_atlases) {
        if (entry.second.texture)
            gs_texture_destroy(entry.second.texture);
    }
    session->material_atlases.clear();
}

/* Irradiance of the active environment as one RGBM tile (range 16). */
static QImage gpu_irradiance_tile(const TitleGpuRenderSession *session,
                                  int tile)
{
    const auto &map = session->environment_map;
    if (map.irradiance_width <= 0 || map.irradiance_height <= 0 ||
        map.irradiance_texels.size() < static_cast<std::size_t>(
            map.irradiance_width) * map.irradiance_height * 4)
        return {};
    const QImage source(
        reinterpret_cast<const uchar *>(map.irradiance_texels.data()),
        map.irradiance_width, map.irradiance_height,
        map.irradiance_width * 8, QImage::Format_RGBA16FPx4);
    const QImage scaled = source
        .scaled(tile, tile, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
        .convertToFormat(QImage::Format_RGBA32FPx4);
    QImage result(tile, tile, QImage::Format_RGBA8888);
    if (scaled.isNull() || result.isNull())
        return {};
    for (int y = 0; y < tile; ++y) {
        const float *in = reinterpret_cast<const float *>(
            scaled.constScanLine(y));
        uchar *out = result.scanLine(y);
        for (int x = 0; x < tile; ++x, in += 4, out += 4) {
            const float peak = std::clamp(
                std::max({in[0], in[1], in[2]}) / 16.0f, 1.0f / 255.0f, 1.0f);
            const float scale = std::ceil(peak * 255.0f) / 255.0f;
            for (int c = 0; c < 3; ++c)
                out[c] = static_cast<uchar>(std::lround(std::clamp(
                    in[c] / (16.0f * scale), 0.0f, 1.0f) * 255.0f));
            out[3] = static_cast<uchar>(std::lround(scale * 255.0f));
        }
    }
    return result;
}

/* The atlas of a layer's material maps, or null when it has none that load.
 * Files are re-checked once a second. Needs the graphics context. */
/* Order: diffuse, specular, roughness, metallic, normal, emission, emission
 * strength. */
static const TitleGpuRenderSession::MaterialAtlasGpu *ensure_gpu_material_atlas(
    TitleGpuRenderSession *session,
    const std::array<const std::string *, 7> &paths, bool environment);

static const TitleGpuRenderSession::MaterialAtlasGpu *ensure_gpu_material_atlas(
    TitleGpuRenderSession *session, const Layer &layer, bool environment)
{
    return ensure_gpu_material_atlas(session, {
        &layer.material_diffuse_map, &layer.material_specular_map,
        &layer.material_roughness_map, &layer.material_metallic_map,
        &layer.material_normal_map, &layer.material_emissive_map,
        &layer.material_emissive_strength_map}, environment);
}

static const TitleGpuRenderSession::MaterialAtlasGpu *ensure_gpu_material_atlas(
    TitleGpuRenderSession *session, const fxm::object3d::ModelMaterial &material,
    bool environment)
{
    static const std::string none;
    return ensure_gpu_material_atlas(session, {
        &material.diffuse_map, &material.specular_map, &material.roughness_map,
        &material.metallic_map, &material.normal_map, &material.emission_map,
        &none}, environment);
}

static const TitleGpuRenderSession::MaterialAtlasGpu *ensure_gpu_material_atlas(
    TitleGpuRenderSession *session,
    const std::array<const std::string *, 7> &paths, bool environment)
{
    if (std::all_of(paths.begin(), paths.end(),
                    [](const std::string *path) { return path->empty(); }))
        return nullptr;
    std::string key;
    for (const std::string *path : paths)
        key += *path + '|';
    if (environment)
        key += session->environment_map.key;
    auto found = session->material_atlases.find(key);
    const qint64 now_ms = QDateTime::currentMSecsSinceEpoch();
    if (found != session->material_atlases.end() &&
        now_ms - found->second.checked_ms < 1000)
        return found->second.texture ? &found->second : nullptr;

    std::string state;
    for (const std::string *path : paths) {
        if (path->empty())
            continue;
        const QFileInfo info(QString::fromUtf8(path->c_str()));
        state += std::to_string(info.lastModified().toMSecsSinceEpoch()) +
            ':' + std::to_string(info.size()) + '|';
    }
    if (found == session->material_atlases.end()) {
        /* More than any virtual set has: a scene over the limit would load its
         * textures again for every frame. */
        if (session->material_atlases.size() >= 32)
            release_gpu_material_atlases(session);
        found = session->material_atlases.emplace(
            key, TitleGpuRenderSession::MaterialAtlasGpu {}).first;
    }
    auto &atlas = found->second;
    atlas.checked_ms = now_ms;
    if (atlas.state == state)
        return atlas.texture ? &atlas : nullptr;
    if (atlas.texture)
        gs_texture_destroy(atlas.texture);
    atlas.texture = nullptr;
    atlas.state = state;
    atlas.present.fill(false);

    std::array<QImage, 7> images;
    int largest = 64;
    for (std::size_t i = 0; i < paths.size(); ++i) {
        if (paths[i]->empty())
            continue;
        const QString file = QString::fromUtf8(paths[i]->c_str());
        QImageReader reader(file);
        reader.setAutoTransform(true);
        images[i] = reader.read();
        if (images[i].isNull()) {
            FXM_LOG_WARNING("Lighting", QStringLiteral(
                "stage=material-map-load result=failed path=%1 reason=%2")
                .arg(file, reader.errorString()));
            continue;
        }
        atlas.present[i] = true;
        largest = std::max({largest, images[i].width(), images[i].height()});
    }
    if (std::none_of(atlas.present.begin(), atlas.present.end(),
                     [](bool present) { return present; }))
        return nullptr;
    int tile = 64;
    while (tile < std::min(largest, 1024))
        tile *= 2;
    auto fitted = [tile](const QImage &image) {
        return image.convertToFormat(QImage::Format_RGBA8888)
            .scaled(tile, tile, Qt::IgnoreAspectRatio,
                    Qt::SmoothTransformation)
            .convertToFormat(QImage::Format_RGBA8888);
    };
    /* Tiles: diffuse, specular, normal, surface, irradiance, emission. */
    std::array<QImage, 6> tiles;
    if (atlas.present[0])
        tiles[0] = fitted(images[0]);
    if (atlas.present[1])
        tiles[1] = fitted(images[1]);
    if (atlas.present[4])
        tiles[2] = fitted(images[4]);
    if (atlas.present[5])
        tiles[5] = fitted(images[5]);
    if (atlas.present[2] || atlas.present[3] || atlas.present[6]) {
        tiles[3] = QImage(tile, tile, QImage::Format_RGBA8888);
        tiles[3].fill(Qt::white);
        /* Red is emission strength, green roughness, blue metallic. */
        for (int channel = 0; channel < 3; ++channel) {
            const int source = channel == 0 ? 6 : 1 + channel;
            if (!atlas.present[source])
                continue;
            const QImage map = fitted(images[source]);
            for (int y = 0; y < tile; ++y) {
                const uchar *in = map.constScanLine(y);
                uchar *out = tiles[3].scanLine(y);
                for (int x = 0; x < tile; ++x, in += 4, out += 4)
                    out[channel] = static_cast<uchar>(
                        (in[0] * 54 + in[1] * 183 + in[2] * 19) >> 8);
            }
        }
    }
    if (environment)
        tiles[4] = gpu_irradiance_tile(session, tile);

    std::vector<std::vector<uint8_t>> levels;
    for (int size = tile; size >= 1; size /= 2) {
        const std::size_t row = static_cast<std::size_t>(size) * 4 * 4;
        std::vector<uint8_t> level(row * size * 2, 0);
        for (std::size_t i = 0; i < tiles.size(); ++i) {
            if (tiles[i].isNull())
                continue;
            if (tiles[i].width() != size)
                tiles[i] = tiles[i]
                    .scaled(size, size, Qt::IgnoreAspectRatio,
                            Qt::SmoothTransformation)
                    .convertToFormat(QImage::Format_RGBA8888);
            const std::size_t left = (i % 4) * size * 4;
            const std::size_t top = (i / 4) * size;
            for (int y = 0; y < size; ++y)
                std::memcpy(level.data() + (top + y) * row + left,
                            tiles[i].constScanLine(y),
                            static_cast<std::size_t>(size) * 4);
        }
        levels.push_back(std::move(level));
    }
    std::vector<const uint8_t *> pointers;
    pointers.reserve(levels.size());
    for (const auto &level : levels)
        pointers.push_back(level.data());
    atlas.texture = gs_texture_create(
        static_cast<uint32_t>(tile * 4), static_cast<uint32_t>(tile * 2),
        GS_RGBA, static_cast<uint32_t>(pointers.size()), pointers.data(), 0);
    atlas.tile_size = static_cast<float>(tile);
    atlas.max_lod = static_cast<float>(pointers.size() - 1);
    if (!atlas.texture) {
        FXM_LOG_WARNING("Lighting", QStringLiteral(
            "stage=material-atlas result=texture-create-failed tile=%1")
            .arg(tile));
        return nullptr;
    }
    return &atlas;
}

/* Obscurance from the view depth of the 3D layers: nearby surfaces above the
 * tangent plane of a pixel darken it. The sample pattern repeats every 4x4
 * pixels and the depth-aware blur removes it, so nothing crawls over time. */
static constexpr const char *kGpuAmbientOcclusionEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d depthImage;
uniform float2 texelSize;
uniform float4 viewShape; /* half width, half height (per unit depth when
                             perspective), orthographic */
uniform float radius;
uniform float intensity;
sampler_state pointSampler { Filter = Point; AddressU = Clamp; AddressV = Clamp; };
struct VertDataIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VertDataOut { float4 pos : POSITION; float2 uv : TEXCOORD0; };
VertDataOut VSDefault(VertDataIn v)
{
    VertDataOut o;
    o.pos = mul(float4(v.pos.xyz, 1.0), ViewProj);
    o.uv = v.uv;
    return o;
}
float depth_at(float2 uv)
{
    return depthImage.SampleLevel(pointSampler, uv, 0.0).r;
}
float3 view_position(float2 uv, float depth)
{
    float2 ndc = float2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    float scale = viewShape.z > 0.5 ? 1.0 : depth;
    return float3(ndc * viewShape.xy * scale, depth);
}
float4 PSOcclude(VertDataOut v) : TARGET
{
    float depth = depth_at(v.uv);
    if (depth <= 0.0)
        return float4(1.0, 1.0, 1.0, 1.0);
    float3 origin = view_position(v.uv, depth);
    float2 stepX = float2(texelSize.x, 0.0);
    float2 stepY = float2(0.0, texelSize.y);
    float left = depth_at(v.uv - stepX);
    float right = depth_at(v.uv + stepX);
    float up = depth_at(v.uv - stepY);
    float down = depth_at(v.uv + stepY);
    /* The closer neighbour on each axis keeps the normal off silhouettes. */
    bool useRight = right > 0.0 &&
        (left <= 0.0 || abs(right - depth) < abs(depth - left));
    bool useDown = down > 0.0 &&
        (up <= 0.0 || abs(down - depth) < abs(depth - up));
    float3 alongX = useRight
        ? view_position(v.uv + stepX, right) - origin
        : origin - view_position(v.uv - stepX, left > 0.0 ? left : depth);
    float3 alongY = useDown
        ? view_position(v.uv + stepY, down) - origin
        : origin - view_position(v.uv - stepY, up > 0.0 ? up : depth);
    float3 normal = cross(alongX, alongY);
    if (dot(normal, normal) <= 0.000000000001)
        return float4(1.0, 1.0, 1.0, 1.0);
    normal = normalize(normal);
    float3 toEye = viewShape.z > 0.5 ? float3(0.0, 0.0, -1.0) : -origin;
    if (dot(normal, toEye) < 0.0)
        normal = -normal;
    float viewHeight = 2.0 * viewShape.y * (viewShape.z > 0.5 ? 1.0 : depth);
    float radiusPixels = min(radius / max(viewHeight, 0.0001) / texelSize.y,
                             0.25 / texelSize.y);
    if (radiusPixels < 1.0)
        return float4(1.0, 1.0, 1.0, 1.0);
    float2 pixel = floor(v.uv / texelSize);
    float2 cell = pixel - floor(pixel * 0.25) * 4.0;
    /* Sixteen distinct rotations and radius offsets per 4x4 tile; the blur
     * averages exactly one tile. */
    float tile = cell.x * 4.0 + cell.y;
    float turn = frac(tile * 0.4375);
    float jitter = frac(tile * 0.1875 + 0.03125);
    float occluded = 0.0;
    for (int i = 0; i < 32; ++i) {
        float distanceValue = sqrt((float(i) + jitter) / 32.0) * radiusPixels;
        float angle = (float(i) * 2.39996323) + turn * 6.28318530718;
        float2 uv = v.uv +
            float2(cos(angle), sin(angle)) * distanceValue * texelSize;
        float sampleDepth = depth_at(uv);
        if (sampleDepth <= 0.0)
            continue;
        float3 offset = view_position(uv, sampleDepth) - origin;
        float lengthSquared = max(dot(offset, offset), 0.0001);
        float above = dot(offset, normal) / sqrt(lengthSquared);
        occluded += saturate((above - 0.12) / 0.88) *
            saturate(1.0 - lengthSquared / (radius * radius * 4.0));
    }
    float result = saturate(1.0 - intensity * occluded / 32.0 * 2.6);
    return float4(result, result, result, 1.0);
}
float4 PSBlur(VertDataOut v) : TARGET
{
    float depth = depth_at(v.uv);
    if (depth <= 0.0)
        return float4(1.0, 1.0, 1.0, 1.0);
    float sum = 0.0;
    float total = 0.0;
    for (int y = -2; y < 2; ++y) {
        for (int x = -2; x < 2; ++x) {
            float2 uv = v.uv + float2(float(x), float(y)) * texelSize;
            float other = depth_at(uv);
            if (other <= 0.0)
                continue;
            float weight = exp(-abs(other - depth) / (depth * 0.004 + 1.0));
            sum += image.SampleLevel(pointSampler, uv, 0.0).r * weight;
            total += weight;
        }
    }
    float result = total > 0.0 ? sum / total : 1.0;
    return float4(result, result, result, 1.0);
}
technique Occlude { pass { vertex_shader = VSDefault(v); pixel_shader = PSOcclude(v); } }
technique Blur { pass { vertex_shader = VSDefault(v); pixel_shader = PSBlur(v); } }
)";

/* Turns the view depth in occlusion_depth_target into a canvas-sized factor
 * image. Returns null while the effect is not ready. */
static gs_texture_t *filter_gpu_ambient_occlusion(
    TitleGpuRenderSession *session,
    const fxm::transform3d::CameraRenderState &camera)
{
    if (!session->occlusion_effect &&
        !ensure_session_shader_effect(
            session, session->occlusion_effect, "core:ambient-occlusion",
            "GPU ambient occlusion", kGpuAmbientOcclusionEffect,
            "obs-fxm-gpu-ambient-occlusion.effect",
            &session->occlusion_effect))
        return nullptr;
    gs_effect_t *effect = session->occlusion_effect;
    gs_texture_t *depth =
        gs_texrender_get_texture(session->occlusion_depth_target);
    if (!effect || !depth)
        return nullptr;
    const bool orthographic =
        camera.projection == CameraProjection::Orthographic;
    const float half_height = orthographic
        ? camera.ortho_half_height
        : static_cast<float>(std::tan(
              camera.vertical_fov * 3.14159265358979323846 / 360.0));
    const float half_width = orthographic
        ? camera.ortho_half_width : half_height * camera.aspect;

    gs_texture_t *input = depth;
    const std::array<std::pair<gs_texrender_t **, const char *>, 2> passes {{
        {&session->occlusion_target, "Occlude"},
        {&session->occlusion_blur_target, "Blur"}}};
    for (const auto &pass : passes) {
        gs_texrender_t *&target = *pass.first;
        if (!target)
            target = gs_texrender_create(session->color_format, GS_ZS_NONE);
        gs_eparam_t *image = fxm_effect_param(effect, "image");
        gs_eparam_t *depth_image = fxm_effect_param(effect, "depthImage");
        gs_eparam_t *texel = fxm_effect_param(effect, "texelSize");
        gs_eparam_t *shape = fxm_effect_param(effect, "viewShape");
        gs_eparam_t *radius = fxm_effect_param(effect, "radius");
        gs_eparam_t *intensity = fxm_effect_param(effect, "intensity");
        if (!target || !depth_image || !texel)
            return nullptr;
        gs_texrender_reset(target);
        if (!gs_texrender_begin(target, session->width, session->height))
            return nullptr;
        gs_ortho(0.0f, static_cast<float>(session->width),
                 0.0f, static_cast<float>(session->height), -100.0f, 100.0f);
        gs_enable_color(true, true, true, true);
        gs_enable_depth_test(false);
        gs_enable_blending(false);
        gs_set_cull_mode(GS_NEITHER);
        if (image)
            gs_effect_set_texture(image, input);
        gs_effect_set_texture(depth_image, depth);
        struct vec2 texel_value;
        vec2_set(&texel_value, 1.0f / static_cast<float>(session->width),
                 1.0f / static_cast<float>(session->height));
        gs_effect_set_vec2(texel, &texel_value);
        if (shape) {
            struct vec4 value;
            vec4_set(&value, half_width, half_height,
                     orthographic ? 1.0f : 0.0f, 0.0f);
            gs_effect_set_vec4(shape, &value);
        }
        /* The radius is authored in pixels of the full-size canvas. */
        if (radius)
            gs_effect_set_float(radius, static_cast<float>(
                TitlePreferences::ambient_occlusion_radius_px()));
        if (intensity)
            gs_effect_set_float(intensity, static_cast<float>(
                TitlePreferences::ambient_occlusion_intensity_percent()) /
                100.0f);
        gs_matrix_push();
        gs_matrix_identity();
        while (gs_effect_loop(effect, pass.second))
            gs_draw_sprite(depth, 0, session->width, session->height);
        gs_matrix_pop();
        gs_enable_blending(true);
        gs_texrender_end(target);
        input = gs_texrender_get_texture(target);
        if (!input)
            return nullptr;
    }
    return input;
}
