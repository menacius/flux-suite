/* Virtual sets drawn by Flux Render (packages/flux-render), ray traced.
 *
 * A run of 3D layers that is a virtual set (built from the Virtual Set models)
 * is turned into one Flux Render scene: models and planes as geometry, scene
 * masks and texts as cards, the title's lights and camera. So is one with a
 * surface that shows a scene (fxm::object3d::scene_surfaces). Anything the
 * conversion does not cover returns nullptr and libobs draws the run as
 * before. FLUX_MOTION_RAYTRACE=0 turns it off. */

#ifdef FXM_HAS_FLUX_RENDER

/* Defined with the rest of the session, further down. */
static double gpu_layer_local_opacity(const Layer &layer, double title_time);
static std::string gpu_hardware_depth_camera_id(const Title &title, const Layer &layer, double title_time);

/* The set on the GPU, shared by every source that shows it: each camera of a
 * title is a source of its own, and adds only its own picture and history. */
struct FluxScene {
    std::mutex loading; /* held while it loads: it loads once */
    std::weak_ptr<flux::render::GpuScene> scene;
    std::string geometry; /* what its geometry is built from */
};
static std::unordered_map<std::string, std::shared_ptr<FluxScene>> g_flux_scenes;
static std::mutex g_flux_scenes_mutex; /* of the list alone */

/* A view being made on a thread of its own, for a live host. */
struct FluxLoad {
    std::atomic<bool> done{false}; /* then the rest is the drawing thread's */
    std::unique_ptr<fxm::raytrace::Bridge> bridge;
    std::shared_ptr<flux::render::GpuScene> scene;
    std::size_t geometry = 0, look = 0; /* Parts */
};
static std::atomic<int> g_flux_loads{0};

struct FluxRaytraceState {
    std::unique_ptr<fxm::raytrace::Bridge> bridge;
    /* Kept while the view is released: a camera that comes back on opens in a
     * frame, without loading the set. */
    std::shared_ptr<flux::render::GpuScene> scene;
    std::shared_ptr<FluxLoad> load;
    std::chrono::steady_clock::time_point used = std::chrono::steady_clock::now();
    std::uint32_t width = 0, height = 0;
    std::size_t geometry = 0, look = 0; /* of what is drawn: Parts */
    int rebuilds = 0; /* in consecutive frames: a shape that is animated */
    bool failed = false;
    bool moving = false;       /* failed as its shapes changed every frame: tried again at rest */
    std::size_t resting = 0;   /* the last geometry since then, and its frames */
    int rested = 0;
    double rest_time = -1;     /* the title's, at the last of them */
    int retries = 0;           /* of one edition: a set that moves again and again stays rasterized */
    std::uint64_t retried = 0; /* that edition */
    flux::render::Camera camera;
    std::chrono::steady_clock::time_point moved; /* when the view last changed */
    gs_texture_t *picture = nullptr;
    gs_texrender_t *frame = nullptr;

    ~FluxRaytraceState() { release_view(); }

    void release_view()
    {
        if (!bridge && !picture && !frame && !scene)
            return;
        obs_enter_graphics(); /* also orders the bridges' use of their queue */
        bridge.reset();
        gs_texture_destroy(picture);
        gs_texrender_destroy(frame);
        picture = nullptr;
        frame = nullptr;
        obs_leave_graphics();
    }
};

/* The source is on a screen: a still picture keeps what it gathered, although
 * nothing is traced for it. */
static void keep_flux_view(TitleGpuRenderSession *session)
{
    if (session && session->flux_raytrace)
        std::static_pointer_cast<FluxRaytraceState>(session->flux_raytrace)->used = std::chrono::steady_clock::now();
}

/* Graphics thread. A video tick is outside the graphics context, where there is
 * no device to ask: it gets what is known, and leaves the looking to a draw. */
static TitleVideoMemory flux_memory()
{
    static std::chrono::steady_clock::time_point looked;
    static TitleVideoMemory known;
    const auto now = std::chrono::steady_clock::now();
    if (looked != std::chrono::steady_clock::time_point{} && now - looked < std::chrono::seconds(1))
        return known;
    if (!gs_get_context())
        return known;
    looked = now;
    using Microsoft::WRL::ComPtr;
    auto *device = gs_get_device_type() == GS_DEVICE_DIRECT3D_11 ? static_cast<ID3D11Device *>(gs_get_device_obj())
                                                                 : nullptr;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter3> memory;
    DXGI_QUERY_VIDEO_MEMORY_INFO info{};
    if (device && SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
        SUCCEEDED(adapter.As(&memory)) &&
        SUCCEEDED(memory->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)))
        known = {std::int64_t(info.Budget), std::int64_t(info.CurrentUsage)};
    return known;
}

/* A camera that is not drawn for a while gives its pictures back; for a live
 * host only when memory is short, as opening it again takes a moment. */
static void release_idle_flux_view(TitleGpuRenderSession *session)
{
    if (!session || !session->flux_raytrace)
        return;
    auto state = std::static_pointer_cast<FluxRaytraceState>(session->flux_raytrace);
    if (state->bridge && std::chrono::steady_clock::now() - state->used > std::chrono::seconds(60) &&
        (!g_live_host.load(std::memory_order_relaxed) ||
         flux_memory().budget - flux_memory().used < (std::int64_t(1) << 30)))
        state->release_view();
}

namespace fxm_raytrace {

constexpr std::size_t kCards = 8; /* scene masks, texts and live surfaces of a view */
constexpr float kMetre = 200.0f; /* title units per metre, as the set templates */

/* Title space (X right, Y down, Z away) to the renderer's metres (Y up, Z
 * toward the viewer): a half turn around X, so handedness is kept. */
static flux::render::Float3 point(const Title &title, const QVector3D &v)
{
    return {(v.x() - title.width * 0.5f) / kMetre, (title.height - v.y()) / kMetre, -v.z() / kMetre};
}

static flux::render::Float3 direction(const QVector3D &v)
{
    const QVector3D n = v.normalized();
    return {n.x(), -n.y(), -n.z()};
}

static float linear(float srgb)
{
    return srgb <= 0.04045f ? srgb / 12.92f : std::pow((srgb + 0.055f) / 1.055f, 2.4f);
}

static flux::render::Float3 linear_color(std::uint32_t argb)
{
    return {linear(((argb >> 16) & 0xFF) / 255.0f), linear(((argb >> 8) & 0xFF) / 255.0f),
            linear((argb & 0xFF) / 255.0f)};
}

static std::filesystem::path file(const std::string &utf8)
{
    return std::filesystem::path(QString::fromStdString(utf8).toStdWString());
}

static int map(flux::render::Scene &scene, const std::string &path, bool srgb)
{
    return path.empty() ? -1 : flux::render::load_image(scene, file(path), srgb);
}

/* A set is lit by its own lights alone. Another title, traced for its screens,
 * keeps what the rasterizer gives it: no lighting, or Motion's default light. */
static bool holds_set(const Title &title)
{
    return std::any_of(title.layers.begin(), title.layers.end(),
                       [](const auto &layer) { return layer && is_virtual_set_model(layer->object3d_model_path); });
}

static bool lit(const Title &title)
{
    return title.lighting_enabled || holds_set(title);
}

static bool default_light(const Title &title)
{
    return title.lighting_enabled && title.default_light_enabled && !title.environment_enabled &&
           title.lights.empty() && !holds_set(title) &&
           std::none_of(title.layers.begin(), title.layers.end(),
                        [](const auto &layer) { return layer && layer->type == LayerType::Light; });
}

/* The layer's own material, or a model file's. */
static int add_material(flux::render::Scene &scene, const Layer &layer, double time, bool lighting,
                        const fxm::object3d::ModelMaterial *model, const std::string &name)
{
    const bool accepts_lights = lighting && layer.material_accepts_lights;
    flux::render::Material m;
    m.name = name;
    if (model) {
        /* An OBJ's colours are linear already; a Blender scene's and one
         * chosen here are not. */
        const auto plain = [model](std::uint32_t argb, bool edited) {
            return edited || model->srgb_colors ? linear_color(argb) : flux::render::Float3{float((argb >> 16) & 0xFF) / 255.0f, float((argb >> 8) & 0xFF) / 255.0f,
                                        float(argb & 0xFF) / 255.0f};
        };
        m.baseColor = model->has_diffuse_color ? plain(model->diffuse_color, model->diffuse_edited) : flux::render::Float3{1, 1, 1};
        m.roughness = float(model->has_roughness ? model->roughness : 0.5);
        m.metallic = float(model->has_metallic ? model->metallic : 0.0);
        m.baseColorMap = map(scene, model->diffuse_map, true);
        m.roughnessMap = map(scene, model->roughness_map, false);
        m.metallicMap = map(scene, model->metallic_map, false);
        m.normalMap = map(scene, model->normal_map, false);
        m.emissionMap = map(scene, model->emission_map, true);
        if (model->has_emission || m.emissionMap >= 0)
            m.emission = model->has_emission ? plain(model->emission_color, model->emission_color_edited)
                                             : flux::render::Float3{1, 1, 1};
        const float strength = float(model->emission_strength);
        m.emission = {m.emission.x * strength, m.emission.y * strength, m.emission.z * strength};
    } else {
        const auto channel = [time](const AnimatedProperty &p) {
            return std::uint32_t(std::clamp(int(std::lround(p.evaluate(time))), 0, 255));
        };
        m.baseColor = linear_color((channel(layer.fill_color_r) << 16) | (channel(layer.fill_color_g) << 8) |
                                   channel(layer.fill_color_b));
        m.roughness = float(layer.material_roughness.evaluate(time));
        m.metallic = float(layer.material_metallic.evaluate(time));
        m.baseColorMap = map(scene, layer.material_diffuse_map, true);
        m.roughnessMap = map(scene, layer.material_roughness_map, false);
        m.metallicMap = map(scene, layer.material_metallic_map, false);
        m.normalMap = map(scene, layer.material_normal_map, false);
        const float glow = float(layer.material_emissive_intensity.evaluate(time));
        if (glow > 0) {
            const flux::render::Float3 e = linear_color(evaluated_material_emissive_color(layer, time));
            m.emission = {e.x * glow, e.y * glow, e.z * glow};
            m.emissionMap = map(scene, layer.material_emissive_map, true); /* none without a strength */
        }
    }
    /* A surface with only a glowing picture is a screen: the lights do not
     * wash it out. */
    const bool screen = m.emissionMap >= 0 || (model ? model->emission_scene : layer.material_emissive_scene);
    if (screen && m.baseColorMap < 0 && accepts_lights) {
        m.baseColor = {0, 0, 0};
        m.roughness = 1.0f;
        m.roughnessMap = -1;
        m.metallic = 0.0f;
        m.metallicMap = -1;
    }
    if (!accepts_lights) { /* shadeless: its own colour, lit or not */
        m.emission = m.baseColor;
        m.emissionMap = m.baseColorMap;
        m.baseColor = {0, 0, 0};
        m.baseColorMap = -1;
        m.roughness = 1.0f; /* no glare of the lights on a screen */
        m.roughnessMap = -1;
        m.metallic = 0.0f;
        m.metallicMap = -1;
    }
    scene.materials.push_back(m);
    return int(scene.materials.size()) - 1;
}

/* What identifies the built scene: when it changes, it is built again. */
static void mix(std::size_t &hash, float value)
{
    hash = hash * 1099511628211ull ^ std::hash<float>{}(std::round(value * 1000.0f));
}

/* Names the materials of a solid in the scene: by its place, as the same scene
 * serves a copy of the title, whose layers have other ids. */
static std::string surface_name(std::size_t solid, const std::string &material)
{
    return std::to_string(solid) + '/' + material;
}

/* A surface that may show a live scene. */
struct LiveSurface {
    fxm::object3d::SceneSurface surface;
    std::string name; /* surface_name() */
};

struct Parts {
    std::vector<const Layer *> solids; /* models and planes */
    std::vector<const Layer *> cards;  /* scene masks and texts */
    std::vector<LiveSurface> surfaces;
    /* Where the solids are, each a body of the scene: what moves, turns or is
     * scaled builds nothing. */
    std::vector<flux::render::Pose> poses;
    std::size_t geometry = 1469598103934665603ull; /* what a new load is needed for */
    std::size_t look = 1469598103934665603ull;     /* the materials */
};

/* From the unit space of a solid's mesh (a plane's: 0..1 across and down) to
 * the renderer's metres: point() of where the title has it. */
static flux::render::Pose solid_pose(const Title &title, const Layer &layer, double time)
{
    namespace t3 = fxm::transform3d;
    const double local = std::max(0.0, time - layer.in_time);
    const double width = std::max(0.0001, eval_box_width(layer, local));
    const double height = std::max(0.0001, eval_box_height(layer, local));
    const double left = -eval_origin_x(layer, local) * width;
    const double top = -eval_origin_y(layer, local) * height;
    QMatrix4x4 place = t3::layer_world_matrix(title, layer, time);
    if (layer.type == LayerType::Object3D) {
        const double depth = std::max(0.0001, fxm::object3d::layer_mesh_depth(
            layer, width, height, layer.geometry_extrusion_depth.evaluate(local)));
        const double front = t3::layer_extrusion_front_z(layer, depth);
        place.translate(QVector3D(float(left + width * 0.5), float(top + height * 0.5), float(front + depth * 0.5)));
        place.scale(QVector3D{float(width), float(height), float(depth)});
    } else {
        place.translate(QVector3D(float(left), float(top), 0));
        place.scale(QVector3D{float(width), float(height), 1});
    }
    flux::render::Pose pose;
    for (int column = 0; column < 4; ++column) {
        pose.row[0][column] = (place(0, column) - (column == 3 ? title.width * 0.5f : 0.0f)) / kMetre;
        pose.row[1][column] = ((column == 3 ? title.height : 0.0f) - place(1, column)) / kMetre;
        pose.row[2][column] = -place(2, column) / kMetre;
    }
    return pose;
}

/* False for a run of layers the ray tracer cannot draw. One that has a set says
 * in `obstacle` what of it is in the way. */
static bool classify(const Title &title,
                     const std::vector<const Layer *> &layers, double title_time, Parts &parts,
                     RayTracingObstacle *obstacle = nullptr)
{
    using Reason = RayTracingObstacle::Reason;
    const auto blocked = [&](Reason reason, const Layer *layer) {
        if (obstacle && std::any_of(layers.begin(), layers.end(), [](const Layer *other) {
                return other && (is_virtual_set_model(other->object3d_model_path) || layer_has_scene_surface(*other));
            }))
            *obstacle = {reason, layer ? layer->id : std::string(), layer ? layer->name : std::string()};
        return false;
    };
    namespace t3 = fxm::transform3d;
    bool set = false;
    for (const Layer *layer : layers) {
        if (!layer)
            continue;
        const double time = gpu_layer_render_time(title, *layer, title_time);
        const double local = std::max(0.0, time - layer->in_time);
        const double opacity = gpu_layer_local_opacity(*layer, time);
        if (opacity <= 0.000001)
            continue;
        if (!layer->effects.empty())
            return blocked(Reason::Effect, layer);
        if (layer->mask_mode != MaskMode::None && !layer->mask_source_id.empty())
            return blocked(Reason::Mask, layer);
        const bool card = layer->use_as_scene_mask || layer->type == LayerType::Text ||
                          layer->type == LayerType::Clock || layer->type == LayerType::Ticker;
        if (card) {
            const QMatrix4x4 world = t3::layer_world_matrix(title, *layer, time);
            /* A card stands upright. */
            if (std::abs(world.mapVector(QVector3D(0, 1, 0)).normalized().y()) < 0.999f)
                return blocked(Reason::Tilted, layer);
            parts.cards.push_back(layer);
            continue;
        }
        if (layer->type != LayerType::Object3D && layer->type != LayerType::SolidRect &&
            layer->type != LayerType::Shape)
            return blocked(Reason::Kind, layer);
        if (opacity < 0.999)
            return blocked(Reason::Transparency, layer);
        set = set || is_virtual_set_model(layer->object3d_model_path) || layer_has_scene_surface(*layer);
        parts.solids.push_back(layer);
    }
    /* The layers come in painting order, which follows the camera: the scene,
     * and whether it changed, must not. */
    std::sort(parts.solids.begin(), parts.solids.end(), [](const Layer *a, const Layer *b) { return a->id < b->id; });
    for (std::size_t i = 0; i < parts.solids.size(); ++i)
        for (fxm::object3d::SceneSurface &surface : fxm::object3d::scene_surfaces(*parts.solids[i])) {
            std::string name = surface_name(i, surface.material);
            parts.surfaces.push_back({std::move(surface), std::move(name)});
        }
    for (const Layer *layer : parts.solids) {
        const double time = gpu_layer_render_time(title, *layer, title_time);
        const double local = std::max(0.0, time - layer->in_time);
        parts.poses.push_back(solid_pose(title, *layer, time));
        std::string shape = std::to_string(int(layer->type));
        if (layer->type == LayerType::Object3D) {
            fxm::object3d::layer_unit_mesh(*layer, &shape); /* a cached one */
            shape += fxm::object3d::layer_uses_model_materials(*layer) ? "|own" : "|";
        }
        parts.geometry = parts.geometry * 1099511628211ull ^ std::hash<std::string>{}(shape);
        for (const AnimatedProperty *p : {&layer->fill_color_r, &layer->fill_color_g, &layer->fill_color_b,
                                          &layer->material_roughness, &layer->material_metallic,
                                          &layer->material_emissive_intensity})
            mix(parts.look, float(p->evaluate(local)));
        mix(parts.look, float(evaluated_material_emissive_color(*layer, local) & 0xFFFFFFu));
        mix(parts.look, layer->material_accepts_lights ? 1.0f : 0.0f);
        mix(parts.look, layer->material_emissive_scene ? 1.0f : 0.0f);
        parts.look = parts.look * 1099511628211ull ^ std::hash<std::string>{}(
            layer->material_diffuse_map + '|' +
            layer->material_roughness_map + '|' + layer->material_metallic_map + '|' + layer->material_normal_map +
            '|' + layer->material_emissive_map);
        for (const ObjectMaterialEdit &edit : layer->object3d_material_edits)
            parts.look = parts.look * 1099511628211ull ^ std::hash<std::string>{}(edit.key());
    }
    mix(parts.look, lit(title) ? 1.0f : 0.0f);
    if (parts.cards.size() > kCards)
        return blocked(Reason::TooMany, nullptr);
    return set;
}

/* Names a geometry among all the sources'. */
static std::string geometry_key(const Parts &parts)
{
    return std::to_string(parts.geometry) + '|' + std::to_string(parts.solids.size());
}

/* Names the set among all the sources': what it is built from, and the files
 * as they are now, so one edited on disk is loaded again. */
static std::string scene_key(const Parts &parts)
{
    std::set<std::string> files;
    for (const Layer *layer : parts.solids) {
        for (const std::string *path : {&layer->object3d_model_path, &layer->material_diffuse_map,
                                        &layer->material_roughness_map, &layer->material_metallic_map,
                                        &layer->material_normal_map, &layer->material_emissive_map})
            if (!path->empty())
                files.insert(*path);
        if (layer->type == LayerType::Object3D && fxm::object3d::layer_uses_model_materials(*layer))
            for (const fxm::object3d::ModelMaterial &material :
                 fxm::object3d::read_layer_model_info(*layer).materials)
                for (const std::string *path : {&material.diffuse_map, &material.roughness_map,
                                                &material.metallic_map, &material.normal_map,
                                                &material.emission_map})
                    if (!path->empty())
                        files.insert(*path);
    }
    std::string key = geometry_key(parts) + '|' + std::to_string(parts.look);
    for (const std::string &path : files) {
        std::error_code error;
        const auto written = std::filesystem::last_write_time(file(path), error);
        key += '|' + path + '@' + std::to_string(error ? 0 : written.time_since_epoch().count());
    }
    return key;
}

/* Those of a part whose corners' u `takes` accepts, in the mesh's own space. */
template<typename Takes>
static void add_triangles(const fxm::object3d::Mesh &unit, const fxm::object3d::MeshPart &part,
                          flux::render::Mesh &mesh, Takes &&takes)
{
    std::unordered_map<std::uint32_t, std::uint32_t> used;
    for (std::uint32_t i = part.first_index; i < part.first_index + part.index_count; ++i) {
        const std::uint32_t source = unit.indices[i];
        const fxm::object3d::Vertex &v = unit.vertices[source];
        if (!takes(v.u)) /* the same for the three corners */
            continue;
        auto found = used.find(source);
        if (found == used.end()) {
            found = used.emplace(source, std::uint32_t(mesh.vertices.size())).first;
            mesh.vertices.push_back({{v.x, v.y, v.z}, {v.nx, v.ny, v.nz}, {v.u, v.v}});
        }
        mesh.indices.push_back(found->second);
    }
}

/* The title's lights at a time, and its ambient light as the environment. */
static void add_lights(const Title &title, double title_time, flux::render::Scene &scene)
{
    namespace t3 = fxm::transform3d;
    /* The title's ambient light; its values are sRGB-encoded as its colours. */
    flux::render::Float3 ambient{0.02f, 0.02f, 0.02f};
    if (title.environment_enabled) {
        const std::array<float, 3> radiance = title_environment_radiance(title);
        ambient = {linear(radiance[0]), linear(radiance[1]), linear(radiance[2])};
    }
    for (const auto &layer : title.layers) {
        if (!layer || layer->type != LayerType::Light || !layer->light.enabled ||
            !gpu_layer_chain_visible(title, *layer, title_time))
            continue;
        const TitleLight &light = layer->light;
        const QMatrix4x4 world = t3::layer_world_matrix(title, *layer, title_time);
        const Vec3Value p = light.position.evaluate(title_time), t = light.target.evaluate(title_time);
        const QVector3D from = world.map(QVector3D(float(p.x), float(p.y), float(p.z)));
        const QVector3D to = world.map(QVector3D(float(t.x), float(t.y), float(t.z)));
        const flux::render::Float3 color = linear_color(evaluated_light_color(light, title_time));
        const float strength = float(std::max(0.0, light.intensity.evaluate(title_time) / 100.0));
        if (light.type == TitleLightType::Ambient) {
            ambient = {ambient.x + color.x * strength, ambient.y + color.y * strength,
                       ambient.z + color.z * strength};
            continue;
        }
        flux::render::Light out;
        out.position = point(title, from);
        out.color = color;
        /* Motion's lights keep their strength over distance; here they fall
         * off, so give them what they have at their target. */
        const float reach = std::max(1.0f, (to - from).length() / kMetre);
        out.intensity = 3.14159265f * strength * reach * reach;
        out.radius = std::clamp(float(light.source_size.evaluate(title_time)) / kMetre, 0.05f, 0.8f);
        if (light.type == TitleLightType::Spot) {
            out.direction = direction(to - from);
            out.coneDegrees = float(light.cone_angle.evaluate(title_time));
        }
        if (title_light_has_profile(light)) {
            out.direction = direction(to - from);
            out.profile = light.ies;
            out.across = direction(t3::light_profile_across(light, world, title_time));
        }
        if (light.type == TitleLightType::Parallel) {
            const QVector3D away = from + (from - to).normalized() * 40.0f * kMetre;
            out.position = point(title, away);
            const float far_ = (to - away).length() / kMetre;
            out.intensity = 3.14159265f * strength * far_ * far_;
        }
        scene.lights.push_back(out);
    }
    if (default_light(title)) {
        /* That of the rasterizer (gpu-presentation-readback.inc): parallel,
         * from the upper left, a surface facing the camera keeps its colour. */
        const QVector3D way = QVector3D(0.35f, 0.45f, 0.82f).normalized();
        const QVector3D middle(title.width * 0.5f, title.height * 0.5f, 0.0f);
        const float away = 40.0f;
        flux::render::Light out;
        out.position = point(title, middle - way * away * kMetre);
        out.color = {1, 1, 1};
        out.intensity = 3.14159265f / way.z() * away * away;
        out.radius = 0.8f;
        scene.lights.push_back(out);
    }
    scene.environment = ambient;
}

/* With `from`, a set of the same geometry on the GPU, only what
 * GpuScene::restyle() takes: the meshes have their materials and no vertices. */
static flux::render::Scene build_scene(const Title &title, const Parts &parts, double title_time,
                                       const flux::render::GpuScene *from = nullptr)
{
    flux::render::Scene scene;
    scene.bodies = parts.poses;
    const bool lighting = lit(title);
    if (from)
        scene.resident = from->files();

    for (std::size_t solid = 0; solid < parts.solids.size(); ++solid) {
        const Layer *layer = parts.solids[solid];
        const double time = gpu_layer_render_time(title, *layer, title_time);
        const double local = std::max(0.0, time - layer->in_time);
        if (layer->type != LayerType::Object3D) {
            flux::render::Mesh mesh;
            mesh.material = add_material(scene, *layer, local, lighting, nullptr, surface_name(solid, {}));
            if (from)
                continue;
            mesh.body = int(solid);
            const float u[4] = {0, 1, 1, 0}, v[4] = {0, 0, 1, 1};
            for (int i = 0; i < 4; ++i)
                mesh.vertices.push_back({{u[i], v[i], 0}, {0, 0, -1}, {u[i], v[i]}});
            mesh.indices = {0, 3, 2, 0, 2, 1};
            scene.meshes.push_back(std::move(mesh));
            continue;
        }

        const std::shared_ptr<const fxm::object3d::Mesh> unit = fxm::object3d::layer_unit_mesh(*layer);
        if (!unit || unit->indices.empty())
            continue;
        const bool own = fxm::object3d::layer_uses_model_materials(*layer);
        const fxm::object3d::ModelInfo info =
            own ? fxm::object3d::read_layer_model_info(*layer)
                : fxm::object3d::ModelInfo{};
        std::vector<fxm::object3d::MeshPart> ranges = own ? unit->parts : std::vector<fxm::object3d::MeshPart>{};
        if (ranges.empty())
            ranges.push_back({0, std::uint32_t(unit->indices.size()), -1});
        /* The back and the edges of a curved screen are its housing, in the
         * fill colour: they are no part of its picture, nor glow. */
        const bool housed = layer->object3d_primitive == Object3DPrimitive::CurvedScreen;
        if (housed) {
            Layer housing = *layer;
            housing.material_emissive_scene = false;
            housing.material_emissive_map.clear();
            housing.material_diffuse_map.clear();
            housing.material_emissive_intensity = AnimatedProperty("material_emissive_intensity", 0.0);
            flux::render::Mesh body;
            body.material = add_material(scene, housing, local, lighting, nullptr, {});
            if (!from) {
                body.body = int(solid);
                add_triangles(*unit, {0, std::uint32_t(unit->indices.size()), -1}, body, [](float u) { return u < 0; });
                scene.meshes.push_back(std::move(body));
            }
        }
        for (const fxm::object3d::MeshPart &part : ranges) {
            flux::render::Mesh mesh;
            const bool from_file = own && part.material >= 0 && part.material < int(info.materials.size());
            const fxm::object3d::ModelMaterial *material =
                from_file ? &info.materials[std::size_t(part.material)] : nullptr;
            mesh.material = add_material(scene, *layer, local, lighting, material,
                                         surface_name(solid, material ? material->material_name : std::string()));
            if (from)
                continue;
            mesh.body = int(solid);
            add_triangles(*unit, part, mesh, [housed](float u) { return !housed || u >= 0; });
            scene.meshes.push_back(std::move(mesh));
        }
    }

    add_lights(title, title_time, scene);
    scene.exposure = 1.0f;
    return scene;
}

/* The title's camera, from the rays the editor uses for it. */
static bool camera(const Title &title, double title_time, const std::string &camera_id,
                   flux::render::Camera &out)
{
    namespace t3 = fxm::transform3d;
    t3::CameraRenderState state;
    if (!t3::camera_render_state(title, title_time, state, camera_id) ||
        state.projection == CameraProjection::Orthographic)
        return false;
    QVector3D eye, ahead, top_eye, top;
    const QPointF middle(title.width * 0.5, title.height * 0.5);
    if (!t3::canvas_world_ray(title, middle, title_time, eye, ahead, camera_id) ||
        !t3::canvas_world_ray(title, QPointF(middle.x(), 0), title_time, top_eye, top, camera_id))
        return false;
    out.eye = point(title, eye);
    /* The lens is a studio camera's: what the shot is on is sharp, the set
     * behind it soft. Scene masks stay sharp. */
    const t3::CameraPlayback *play = t3::camera_playback(camera_id);
    const double at = play && play->timed ? play->time : title_time;
    float reach = 4.0f;
    for (const TitleCamera &shot : title.cameras) {
        if (shot.id != camera_id || shot.use_canvas_default)
            continue;
        const Vec3Value target = evaluated_camera_target_3d(shot, at);
        const Vec3Value from = evaluated_camera_position_3d(shot, at);
        reach = std::max(0.5f, QVector3D(float(target.x - from.x), float(target.y - from.y),
                                         float(target.z - from.z)).length() / kMetre);
        out.aperture = 0.035f;
    }
    if (play) { /* what it was on is nearer once the camera moved towards it */
        reach = std::max(0.1f, reach + (play->focus - play->forward) / kMetre);
        out.aperture *= std::max(0.0f, play->blur);
    }
    out.target = point(title, eye + ahead.normalized() * kMetre * reach);
    const float cosine = std::clamp(QVector3D::dotProduct(ahead.normalized(), top.normalized()), -1.0f, 1.0f);
    out.verticalFovDegrees = 2.0f * std::acos(cosine) * 180.0f / 3.14159265f;
    return true;
}

/* The set, from the GPU's copy where there is one. Any thread. Throws. */
static std::shared_ptr<flux::render::GpuScene> shared_scene(fxm::raytrace::Bridge &bridge, const Title &title,
                                                            const Parts &parts, double title_time,
                                                            bool *loaded = nullptr)
{
    const std::string key = scene_key(parts), geometry = geometry_key(parts);
    std::shared_ptr<FluxScene> known;
    {
        std::lock_guard<std::mutex> lock(g_flux_scenes_mutex);
        for (auto it = g_flux_scenes.begin(); it != g_flux_scenes.end();)
            it = it->second.use_count() == 1 && it->second->scene.expired() ? g_flux_scenes.erase(it) : std::next(it);
        auto &entry = g_flux_scenes[key];
        if (!entry)
            entry = std::make_shared<FluxScene>();
        entry->geometry = geometry;
        known = entry;
    }
    std::lock_guard<std::mutex> lock(known->loading);
    std::shared_ptr<flux::render::GpuScene> scene = known->scene.lock();
    if (loaded)
        *loaded = !scene;
    if (!scene) {
        /* The same set in other materials or lights lends what it has. */
        std::shared_ptr<flux::render::GpuScene> like;
        {
            std::lock_guard<std::mutex> list(g_flux_scenes_mutex);
            for (const auto &[name, other] : g_flux_scenes) {
                if (like || other == known || other->geometry != geometry)
                    continue;
                if (std::unique_lock<std::mutex> idle(other->loading, std::try_to_lock); idle)
                    like = other->scene.lock();
            }
        }
        const auto from = std::chrono::steady_clock::now();
        scene = bridge.load(build_scene(title, parts, title_time, like.get()), like.get());
        known->scene = scene;
        if (loaded && like)
            *loaded = false; /* it took no time */
        blog(like ? LOG_DEBUG : LOG_INFO, "[flux-motion] ray tracing: loaded the set of \"%s\" in %lld ms", title.name.c_str(),
             static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - from).count()));
    }
    return scene;
}

/* The surfaces with a scene, as cards. The rest keep their own look, as those
 * past the room there is. */
static void add_surfaces(TitleGpuRenderSession *session, const flux::render::GpuScene &scene, const Parts &parts,
                         std::vector<fxm::raytrace::BridgeCard> &cards)
{
    for (const LiveSurface &live : parts.surfaces) {
        if (cards.size() + parts.cards.size() >= kCards)
            break;
        const auto shown = session->scene_surfaces.find(live.surface.id);
        const bool chosen = shown != session->scene_surfaces.end();
        if (!chosen && !session->scene_mask_placeholder_preview_enabled)
            continue;
        const flux::render::Float2 size = scene.surfaceSize(live.name, parts.poses);
        if (size.x <= 0 || size.y <= 0)
            continue;
        const double width = size.x * kMetre, height = size.y * kMetre;
        fxm::raytrace::BridgeCard card;
        card.card.surface = live.name;
        card.card.premultiplied = true;
        gs_texture_t *picture = chosen ? shown->second.texture : surface_placeholder(session, live.surface, width, height);
        if (chosen && picture)
            scene_surface_fit(shown->second, width, height, card.card.span.x, card.card.span.y, card.card.shift.x,
                              card.card.shift.y);
        card.picture = picture ? static_cast<ID3D11Texture2D *>(gs_texture_get_obj(picture)) : nullptr;
        cards.push_back(card);
    }
}

/* Makes a view, and its set if it is not on the GPU, beside the drawing. */
static std::shared_ptr<FluxLoad> load_beside(const Title &title, const std::vector<const Layer *> &layers,
                                             double title_time, std::uint32_t width, std::uint32_t height,
                                             const Parts &parts)
{
    auto load = std::make_shared<FluxLoad>();
    load->geometry = parts.geometry;
    load->look = parts.look;
    auto copy = std::make_shared<Title>(clone_title_snapshot(title));
    std::vector<const Layer *> twins;
    for (const Layer *layer : layers)
        if (const Layer *twin = layer ? find_layer_by_id(*copy, layer->id) : nullptr)
            twins.push_back(twin);
    Microsoft::WRL::ComPtr<ID3D11Device> device(static_cast<ID3D11Device *>(gs_get_device_obj()));
    ++g_flux_loads;
    std::thread([load, copy, twins = std::move(twins), title_time, width, height, device] {
        try {
            auto bridge = fxm::raytrace::Bridge::create(device.Get(), width, height);
            Parts parts;
            if (bridge && classify(*copy, twins, title_time, parts)) {
                load->scene = shared_scene(*bridge, *copy, parts, title_time);
                bridge->setScene(load->scene);
                load->bridge = std::move(bridge);
            }
        } catch (const std::exception &e) {
            blog(LOG_WARNING, "[flux-motion] ray tracing: %s", e.what());
        }
        load->done.store(true, std::memory_order_release);
        --g_flux_loads;
    }).detach();
    return load;
}

} // namespace fxm_raytrace

/* Before the graphics device goes. */
static void wait_for_flux_loads()
{
    for (int i = 0; i < 1000 && g_flux_loads.load() > 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

static gs_texture_t *render_gpu_flux_run(TitleGpuRenderSession *session, const Title &title,
                                         const std::vector<const Layer *> &layers, double title_time,
                                         gs_texture_t *background)
{
    const bool traced = ray_tracing_on();
    if (session && !traced) {
        session->flux_refining = false;
        session->flux_raytrace.reset();
        session->flux_obstacle = {};
    }
    if (!traced || !session || !background || layers.empty() || !layers.front() || !session->blit_effect ||
        session->mirror_active ||
        gs_get_device_type() != GS_DEVICE_DIRECT3D_11)
        return nullptr;
    fxm_raytrace::Parts parts;
    RayTracingObstacle obstacle;
    if (!fxm_raytrace::classify(title, layers, title_time, parts, &obstacle)) {
        /* A run of other layers says nothing about the set of this draw. */
        if (obstacle || session->flux_obstacle_serial != session->diagnostics_render_serial) {
            if (obstacle && !(obstacle == session->flux_obstacle))
                blog(LOG_WARNING, "[flux-motion] ray tracing: off for \"%s\", reason %d, layer \"%s\"",
                     title.name.c_str(), int(obstacle.reason), obstacle.layer_name.c_str());
            session->flux_obstacle = std::move(obstacle);
            session->flux_obstacle_serial = session->diagnostics_render_serial;
        }
        return nullptr;
    }
    /* The set can be traced, unless its shapes were found to change (below). */
    if (session->flux_obstacle.reason != RayTracingObstacle::Reason::Shape)
        session->flux_obstacle = {};
    session->flux_obstacle_serial = session->diagnostics_render_serial;
    flux::render::Camera camera;
    if (!fxm_raytrace::camera(title, title_time,
                              gpu_hardware_depth_camera_id(title, *layers.front(), title_time), camera))
        return nullptr;

    auto state = std::static_pointer_cast<FluxRaytraceState>(session->flux_raytrace);
    const std::uint32_t width = session->width, height = session->height;
    if (!state || state->width != width || state->height != height) {
        state = std::make_shared<FluxRaytraceState>();
        state->width = width;
        state->height = height;
        session->flux_raytrace = state;
    }
    state->used = std::chrono::steady_clock::now();
    bool changed = false; /* the picture starts over */
    bool loaded = false;  /* which took a while already */
    if (state->load && state->load->done.load(std::memory_order_acquire)) {
        const std::shared_ptr<FluxLoad> load = std::move(state->load);
        state->load.reset();
        state->bridge = std::move(load->bridge);
        state->failed = !state->bridge;
        if (state->bridge) {
            state->scene = load->scene;
            state->geometry = load->geometry;
            state->look = load->look;
            gs_texture_destroy(state->picture);
            state->picture = gs_texture_create(width, height, GS_RGBA16F, 1, nullptr, GS_RENDER_TARGET);
            state->failed = !state->picture;
            changed = true;
        }
        state->moving = false;
        state->rebuilds = 0;
    }
    /* Nothing on air waits for a set, or a view, to be made. */
    if (!state->failed && !state->bridge && g_live_host.load(std::memory_order_relaxed)) {
        if (!state->load)
            state->load = fxm_raytrace::load_beside(title, layers, title_time, width, height, parts);
        session->flux_loading = session->flux_refining = true; /* drawn again until it is there */
        return background;
    }
    if (!state->failed && !state->bridge) {
        state->bridge = fxm::raytrace::Bridge::create(static_cast<ID3D11Device *>(gs_get_device_obj()), width,
                                                      height);
        state->picture = gs_texture_create(width, height, GS_RGBA16F, 1, nullptr, GS_RENDER_TARGET);
        state->failed = !state->bridge || !state->picture;
        if (!state->failed && state->scene) { /* the view was released */
            state->bridge->setScene(state->scene);
            state->look = 0; /* the scene's own may be older */
            changed = true;
        }
    }
    if (state->failed) {
        session->flux_refining = false;
        if (state->moving && !state->load) {
            /* Two sets at one time are parts of a split scene, not a motion:
             * nothing is drawn again for those. */
            const bool same = parts.geometry == state->resting;
            session->flux_refining = same || title_time != state->rest_time;
            state->rested = same ? state->rested + 1 : 0;
            state->resting = parts.geometry;
            state->rest_time = title_time;
            /* Made beside the drawing: the rasterizer's picture stays until then. */
            if (state->rested >= 30)
                state->load = fxm_raytrace::load_beside(title, layers, title_time, width, height, parts);
        }
        if (state->load) /* drawn again until it is there */
            session->flux_refining = true;
        return nullptr;
    }

    /* What moves, and the lights and materials, are values of the view: they
     * change as often as they like. A new shape is a new load, too slow for
     * every frame; other maps are one of what they need. */
    bool load = parts.geometry != state->geometry;
    if (load && ++state->rebuilds > 8) {
        if (state->retried != session->content_revision())
            state->retries = 0;
        state->retried = session->content_revision();
        state->failed = true;
        state->moving = state->retries++ < 2;
        state->rested = 0;
        session->flux_refining = state->moving;
        session->flux_obstacle = {RayTracingObstacle::Reason::Shape, {}, {}};
        blog(LOG_WARNING, "[flux-motion] ray tracing: the shapes of \"%s\" change every frame; rasterized until they rest",
             title.name.c_str());
        return nullptr;
    }
    if (!load)
        state->rebuilds = 0;
    session->flux_obstacle = {};
    try {
        if (!load && parts.look != state->look)
            load = !state->bridge->setMaterials(
                fxm_raytrace::build_scene(title, parts, title_time, state->scene.get()));
        if (load) {
            std::shared_ptr<flux::render::GpuScene> scene =
                fxm_raytrace::shared_scene(*state->bridge, title, parts, title_time, &loaded);
            state->bridge->setScene(scene);
            state->scene = std::move(scene);
            changed = true;
        }
    } catch (const std::exception &e) {
        blog(LOG_WARNING, "[flux-motion] ray tracing: %s", e.what());
        state->failed = true;
        return nullptr;
    }
    state->geometry = parts.geometry;
    state->look = parts.look;
    {
        flux::render::Scene now;
        fxm_raytrace::add_lights(title, title_time, now);
        state->bridge->setLights(now.lights, now.environment);
        state->bridge->setPoses(parts.poses);
    }

    std::vector<fxm::raytrace::BridgeCard> cards;
    fxm_raytrace::add_surfaces(session, *state->scene, parts, cards);
    for (const Layer *layer : parts.cards) {
        auto *entry = gpu_session_layer_raster(session, *layer);
        if (!entry || !entry->texture)
            continue;
        const double time = gpu_layer_render_time(title, *layer, title_time);
        const QMatrix4x4 world = fxm::transform3d::layer_world_matrix(title, *layer, time);
        const float x0 = float(entry->origin.x()), y0 = float(entry->origin.y());
        const float x1 = x0 + float(entry->logical_width), y1 = y0 + float(entry->logical_height);
        const QVector3D bottom_left = world.map(QVector3D(x0, y1, 0)), bottom_right = world.map(QVector3D(x1, y1, 0));
        const QVector3D top_left = world.map(QVector3D(x0, y0, 0));
        fxm::raytrace::BridgeCard card;
        card.card.center = fxm_raytrace::point(title, (bottom_left + bottom_right) * 0.5f);
        card.card.width = (bottom_right - bottom_left).length() / fxm_raytrace::kMetre;
        card.card.height = (top_left - bottom_left).length() / fxm_raytrace::kMetre;
        card.card.center.y += card.card.height * 0.5f;
        const flux::render::Float3 right = fxm_raytrace::direction(bottom_right - bottom_left);
        card.card.yawDegrees = std::atan2(-right.z, right.x) * 180.0f / 3.14159265f;
        card.card.brightness = float(std::clamp(gpu_layer_local_opacity(*layer, time), 0.0, 1.0));
        card.card.premultiplied = true;
        card.card.castsShadow = layer->use_as_scene_mask;
        card.picture = static_cast<ID3D11Texture2D *>(gs_texture_get_obj(entry->texture));
        cards.push_back(card);
    }

    const bool moved = changed || state->bridge->changing() || std::memcmp(&camera, &state->camera, sizeof(camera)) != 0;
    state->camera = camera;
    flux::render::Settings settings;
    settings.targetSamples = 96;
    settings.encodeSrgb = true;
    settings.transparentMisses = true;
    const int reconstruct = g_ray_reconstruction.load(std::memory_order_relaxed);
    settings.rayReconstruction = reconstruct < 0 ? TitlePreferences::ray_reconstruction_enabled() : reconstruct == 1;
    int upscaling = g_upscaling.load(std::memory_order_relaxed);
    if (upscaling < 0)
        upscaling = TitlePreferences::ray_upscaler() * 8 + TitlePreferences::ray_upscale_quality();
    settings.upscaler = static_cast<flux::render::Upscaler>(upscaling / 8);
    settings.upscaleQuality = static_cast<flux::render::UpscaleQuality>(upscaling % 8);
    /* A program output must keep its frame rate: a new shot starts with few
     * samples and gains them over the next frames (flux_refining has the
     * source draw those). The editor, and a set just built, get more at once. */
    const bool program = g_live_host.load(std::memory_order_relaxed) ||
                         session->realtime_output.load(std::memory_order_relaxed);
    /* Ray Reconstruction and the upscalers need one sample a frame, and cost
     * more for each. */
    const bool reconstructing = (settings.rayReconstruction && state->bridge->reconstructing()) ||
                                (settings.upscaler != flux::render::Upscaler::None && state->bridge->upscaling());
    /* The editor's canvas keeps up with the mouse, and refines what rests. */
    const auto now = std::chrono::steady_clock::now();
    const bool dragged = moved && !loaded && session->scene_mask_placeholder_preview_enabled &&
                         now - state->moved < std::chrono::milliseconds(250);
    if (moved)
        state->moved = now;
    /* A finished picture is only put together again, with the live pictures. */
    const bool finished = !moved && !loaded && state->bridge->converged(settings);
    const int passes = finished                                               ? 1
                       : loaded && !g_live_host.load(std::memory_order_relaxed) ? 16
                       : program || dragged ? (reconstructing ? 1 : g_ray_passes.load(std::memory_order_relaxed))
                       : !moved                                               ? 4
                       : session->scene_mask_placeholder_preview_enabled      ? 6
                       : reconstructing                                       ? 8
                                                                              : 16;
    for (int i = 0; i < passes; ++i) {
        if (!state->bridge->render(camera, settings, cards,
                                   static_cast<ID3D11Texture2D *>(gs_texture_get_obj(state->picture)))) {
            state->failed = true;
            session->flux_refining = false;
            return nullptr;
        }
    }
    /* An upscaled picture that rests takes more frames, each a part of one. */
    session->flux_refining = !state->bridge->converged(settings);
    session->flux_unready = !state->bridge->ready(settings);

    if (!state->frame)
        state->frame = gs_texrender_create(gs_texture_get_color_format(background), GS_ZS_NONE);
    gs_texrender_reset(state->frame);
    if (!gs_texrender_begin(state->frame, width, height))
        return nullptr;
    gs_ortho(0.0f, float(width), 0.0f, float(height), -100.0f, 100.0f);
    const auto draw = [session, width, height](gs_texture_t *texture, bool blend) {
        gs_effect_set_texture(fxm_effect_param(session->blit_effect, "image"), texture);
        gs_enable_depth_test(false);
        gs_enable_blending(blend);
        if (blend)
            gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
        while (gs_effect_loop(session->blit_effect, "Draw"))
            gs_draw_sprite(texture, 0, width, height);
    };
    gs_blend_state_push();
    draw(background, false);
    draw(state->picture, true);
    gs_blend_state_pop();
    gs_texrender_end(state->frame);
    return gs_texrender_get_texture(state->frame);
}

#endif // FXM_HAS_FLUX_RENDER
