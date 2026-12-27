#include "virtual-set-source.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>

namespace flux::broadcaster::engine {

namespace {

constexpr std::uint32_t kWidth = 1920, kHeight = 1080;
constexpr double kMoveSeconds = 1.2;
/* Not shown for this long, a source gives its camera back to the set's. */
constexpr std::chrono::seconds kIdle{60};
/* A camera nobody shows is drawn at most this many frames ahead. */
constexpr int kWarmFrames = 300;
std::atomic<bool> g_rayReconstruction{false};
std::atomic<render::Upscaler> g_upscaler{render::Upscaler::None};
std::atomic<render::UpscaleQuality> g_upscaleQuality{render::UpscaleQuality::Quality};

/* Who makes the picture beside the ray tracer, and the size he makes it from. */
std::string means_of(const render::Renderer &renderer)
{
    std::string means;
    if (renderer.reconstructing())
        means = " · Ray Reconstruction";
    else if (renderer.upscaling() != render::Upscaler::None)
        means = renderer.upscaling() == render::Upscaler::Dlss ? " · DLSS" : " · FSR";
    if (!means.empty() && renderer.renderHeight() != kHeight)
        means += " " + std::to_string(renderer.renderWidth()) + "×" + std::to_string(renderer.renderHeight());
    return means;
}

render::Float3 mix(render::Float3 a, render::Float3 b, float t)
{
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

const render::SetInfo *find_set(const std::string &id)
{
    for (const render::SetInfo &set : render::builtin_sets())
        if (set.id == id)
            return &set;
    throw std::runtime_error("Unknown virtual set: " + id);
}

float number(const SourceSettings &settings, const std::string &key, float fallback)
{
    const auto found = settings.find(key);
    return found == settings.end() || found->second.empty() ? fallback : float(std::atof(found->second.c_str()));
}

std::string text(const SourceSettings &settings, const std::string &key, const std::string &fallback = {})
{
    const auto found = settings.find(key);
    return found == settings.end() ? fallback : found->second;
}

bool same(const render::Camera &a, const render::Camera &b)
{
    return a.eye.x == b.eye.x && a.eye.y == b.eye.y && a.eye.z == b.eye.z && a.target.x == b.target.x &&
           a.target.y == b.target.y && a.target.z == b.target.z && a.verticalFovDegrees == b.verticalFovDegrees &&
           a.aperture == b.aperture && a.focusDistance == b.focusDistance;
}

} // namespace

std::wstring virtual_set_assets()
{
    wchar_t value[MAX_PATH]{};
    if (GetEnvironmentVariableW(L"FLUX_BROADCASTER_VIRTUAL_SETS", value, MAX_PATH))
        return value;
    GetModuleFileNameW(nullptr, value, MAX_PATH);
    return (std::filesystem::path(value).parent_path() / L"virtual-sets").wstring();
}

/* Put on the GPU by a worker, on a queue of its own, as soon as there is a
 * source with the set. */
struct VirtualSetSource::LoadedSet {
    std::string id;
    const render::SetInfo *info = nullptr;
    ID3D12Device *device = nullptr;
    std::shared_ptr<render::GpuScene> scene;
    render::Scene lighting;         /* the set's lamps */
    std::atomic<bool> done{false};  /* the worker is, with or without the set */
    std::atomic<bool> failed{false};
    std::shared_future<void> ready; /* throws what went wrong */
    /* Cameras nobody shows, ready for a source that opens one, whichever it
     * is: two, and where the card has room as many as make one for each of
     * the set's cameras with the sources' own. */
    std::mutex spareMutex;
    std::vector<std::shared_ptr<View>> spares;
    int lent = 0;                              /* views the sources have */
    std::chrono::steady_clock::time_point made; /* when the last was begun */
    std::future<std::shared_ptr<View>> making; /* one more (engine thread) */
    std::future<void> worker; /* last: waits for it before the rest goes */

    void load()
    {
        const struct Done {
            std::atomic<bool> &flag;
            ~Done() { flag = true; }
        } finally{done};
        try {
            const render::Scene set = render::load_set(id, std::filesystem::path(virtual_set_assets()));
            lighting.lights = set.lights;
            lighting.environment = set.environment;
            ComPtr<ID3D12CommandQueue> queue;
            ComPtr<ID3D12CommandAllocator> allocator;
            ComPtr<ID3D12GraphicsCommandList> list;
            ComPtr<ID3D12Fence> fence;
            const D3D12_COMMAND_QUEUE_DESC direct{};
            throw_if_failed(device->CreateCommandQueue(&direct, IID_PPV_ARGS(&queue)), "virtual set queue");
            throw_if_failed(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "virtual set fence");
            throw_if_failed(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator)),
                            "virtual set allocator");
            throw_if_failed(device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator.Get(), nullptr,
                                                      IID_PPV_ARGS(&list)),
                            "virtual set command list");
            auto built = render::GpuScene::build(device, list.Get(), set);
            throw_if_failed(list->Close(), "virtual set upload");
            ID3D12CommandList *lists[] = {list.Get()};
            queue->ExecuteCommandLists(1, lists);
            throw_if_failed(queue->Signal(fence.Get(), 1), "virtual set upload");
            throw_if_failed(fence->SetEventOnCompletion(1, nullptr), "virtual set upload"); /* waits */
            throw_if_failed(device->GetDeviceRemovedReason(), "virtual set upload");
            built->releaseUploads();
            scene = std::move(built);
        } catch (...) {
            failed = true;
            throw;
        }
    }
};

struct VirtualSetSource::LoadedSets {
    std::mutex mutex;
    std::vector<std::weak_ptr<LoadedSet>> sets;

    static LoadedSets &instance()
    {
        static LoadedSets all;
        return all;
    }

    std::vector<std::shared_ptr<LoadedSet>> held()
    {
        std::vector<std::shared_ptr<LoadedSet>> result;
        std::lock_guard lock(mutex);
        std::erase_if(sets, [](const auto &set) { return set.expired(); });
        for (const auto &weak : sets)
            if (auto set = weak.lock())
                result.push_back(std::move(set));
        return result;
    }
};

std::shared_ptr<VirtualSetSource::LoadedSet> VirtualSetSource::loadSet(ID3D12Device *device, const std::string &id)
{
    auto &[mutex, sets] = LoadedSets::instance();
    std::lock_guard lock(mutex);
    std::erase_if(sets, [](const auto &set) { return set.expired(); });
    for (const auto &weak : sets)
        if (auto set = weak.lock(); set && set->id == id && set->device == device && !set->failed)
            return set;
    auto set = std::make_shared<LoadedSet>();
    set->id = id;
    set->info = find_set(id);
    set->device = device;
    std::packaged_task<void()> task([raw = set.get()] { raw->load(); });
    set->ready = task.get_future().share();
    set->worker = std::async(std::launch::async, std::move(task));
    sets.push_back(set);
    return set;
}

std::shared_ptr<VirtualSetSource::View> VirtualSetSource::makeView(ID3D12Device *device, LoadedSet &set)
{
    auto view = std::make_shared<View>(device);
    view->renderer.resize(kWidth, kHeight);
    view->output = view->renderer.output();
    if (set.done && !set.failed) {
        view->renderer.setScene(set.scene);
        view->attached = true;
    }
    return view;
}

/* One that is ready, the camera's own when there is that one, or a new one. */
std::shared_ptr<VirtualSetSource::View> VirtualSetSource::openView(ID3D12Device *device,
                                                                   const std::shared_ptr<LoadedSet> &set,
                                                                   const std::string &camera)
{
    std::shared_ptr<View> view;
    {
        std::lock_guard lock(set->spareMutex);
        ++set->lent;
        auto &spares = set->spares;
        const auto best = std::max_element(spares.begin(), spares.end(), [&](const auto &a, const auto &b) {
            return std::pair(a->warm, a->camera == camera) < std::pair(b->warm, b->camera == camera);
        });
        if (best != spares.end()) {
            view = std::move(*best);
            spares.erase(best);
        }
    }
    try {
        if (!view)
            view = makeView(device, *set);
    } catch (...) {
        std::lock_guard lock(set->spareMutex);
        --set->lent;
        throw;
    }
    view->lent = set.get();
    return view;
}

/* A camera no longer shown is ready for the next time. Frames on the GPU may
 * still draw it: the next ones come after them on the same queue. */
void VirtualSetSource::giveBack(std::shared_ptr<View> view)
{
    if (!view || !view->lent)
        return;
    std::lock_guard lock(m_loaded->spareMutex);
    --m_loaded->lent;
    view->lent = nullptr;
    if (view->attached && m_loaded->lent + m_loaded->spares.size() < m_loaded->info->cameras.size()) {
        view->camera.clear();
        view->warmed = 0;
        m_loaded->spares.push_back(std::move(view));
    }
}

void VirtualSetSource::warmViews(SourceFrameContext &frame)
{
    /* What is shown needs the GPU first: every other frame. */
    static std::uint32_t frames = 0;
    if (++frames % 2)
        return;
    for (const std::shared_ptr<LoadedSet> &set : LoadedSets::instance().held()) {
        if (!set->done || set->failed || set->device != frame.context.device())
            continue;
        std::shared_ptr<View> view;
        const render::Camera *shot = nullptr;
        {
            std::lock_guard lock(set->spareMutex);
            const auto &cameras = set->info->cameras;
            if (set->making.valid() && set->making.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                try {
                    set->spares.push_back(set->making.get());
                } catch (const std::exception &e) {
                    std::fprintf(stderr, "Virtual set: %s\n", e.what());
                }
            } else if (!set->making.valid() && set->lent + set->spares.size() < cameras.size() &&
                       frame.context.videoMemory().used <
                           frame.context.videoMemory().budget / 3 * (set->spares.size() < 2 ? 2 : 1) &&
                       std::chrono::steady_clock::now() - set->made > std::chrono::seconds(1)) {
                set->made = std::chrono::steady_clock::now();
                set->making = std::async(std::launch::async,
                                         [raw = set.get()] { return makeView(raw->device, *raw); });
            }
            /* Each at a camera's place, no two at the same. */
            for (const std::shared_ptr<View> &spare : set->spares) {
                if (!spare->camera.empty())
                    continue;
                for (const render::CameraPreset &preset : cameras)
                    if (std::none_of(set->spares.begin(), set->spares.end(),
                                     [&](const auto &other) { return other->camera == preset.id; })) {
                        spare->camera = preset.id;
                        break;
                    }
            }
            for (const std::shared_ptr<View> &spare : set->spares)
                if (spare->warmed < kWarmFrames && (!view || spare->warmed < view->warmed))
                    view = spare;
            if (view)
                for (const render::CameraPreset &preset : cameras)
                    if (preset.id == view->camera)
                        shot = &preset.camera;
        }
        if (!view || !shot)
            continue;
        render::Settings settings;
        settings.rayReconstruction = g_rayReconstruction.load(std::memory_order_relaxed);
        settings.upscaler = g_upscaler.load(std::memory_order_relaxed);
        settings.upscaleQuality = g_upscaleQuality.load(std::memory_order_relaxed);
        view->warm = view->warm || view->renderer.ready(settings);
        if (view->renderer.converged(settings) && same(*shot, view->drawn)) {
            view->warmed = kWarmFrames;
            continue;
        }
        const RGHandle output = frame.graph.importTexture(
            view->output.Get(), {kWidth, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT},
            view->readable ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "virtual set, ahead");
        D3D12Context &context = frame.context;
        auto pass = frame.graph.addPass("virtual set, ahead", [view, &context, settings,
                                                               camera = *shot](PassContext &pass) {
            ID3D12GraphicsCommandList *list = pass.list();
            for (std::uint32_t i = 0; i < 8; ++i)
                view->renderer.setCardTexture(i, nullptr, DXGI_FORMAT_R16G16B16A16_FLOAT);
            view->renderer.setCards({});
            view->renderer.render(list, camera, settings);
            ID3D12DescriptorHeap *heaps[] = {context.shaderVisibleHeap()};
            list->SetDescriptorHeaps(1, heaps);
            view->drawn = camera;
            view->drawnCards = false;
        });
        pass.writeUnordered(output);
        frame.graph.markOutput(output);
        view->readable = true;
        ++view->warmed;
        return; /* one a frame, of all the sets */
    }
}

VirtualSetSource::VirtualSetSource(D3D12Context &context, const SourceSettings &settings)
    : m_set(find_set(text(settings, "set", "newsroom"))), m_device(context.device())
{
    if (!render::Renderer::supported(context.device()))
        throw std::runtime_error("Flux Render: the graphics card cannot ray trace (DXR 1.1)");
    m_loaded = loadSet(context.device(), m_set->id);
    configure(settings);
    m_current = m_wanted;
    m_camera = render::adjusted(render::camera_at(preset(m_current), 0), m_adjust);
    setSize(kWidth, kHeight);
    m_lastDrawn = std::chrono::steady_clock::now();
}

VirtualSetSource::~VirtualSetSource()
{
    std::lock_guard lock(m_viewMutex);
    try {
        if (m_opening.valid())
            m_view = m_opening.get();
    } catch (const std::exception &) {
    }
    giveBack(std::move(m_view));
}

bool VirtualSetSource::loading() const
{
    if (!m_loaded->done)
        return true;
    std::lock_guard lock(m_viewMutex);
    return !m_view && m_opening.valid() &&
           m_opening.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
}

void VirtualSetSource::prepare()
{
    std::lock_guard lock(m_viewMutex);
    m_lastDrawn = std::chrono::steady_clock::now();
    if (!m_view && !m_opening.valid())
        open();
}

/* With m_viewMutex. */
void VirtualSetSource::open()
{
    std::string camera;
    {
        std::lock_guard lock(m_mutex);
        camera = m_wanted;
    }
    {
        /* One that is ready is there at once. */
        std::unique_lock lock(m_loaded->spareMutex);
        const bool ready = std::any_of(m_loaded->spares.begin(), m_loaded->spares.end(),
                                       [](const auto &view) { return view->warm; });
        lock.unlock();
        if (ready) {
            m_view = openView(m_device.Get(), m_loaded, camera);
            return;
        }
    }
    m_opening = std::async(std::launch::async, [device = m_device, set = m_loaded, camera] {
        set->ready.wait();
        return openView(device.Get(), set, camera);
    });
}

void VirtualSetSource::setInUse(bool inUse)
{
    if (inUse)
        return;
    std::lock_guard lock(m_viewMutex);
    if (std::chrono::steady_clock::now() - m_lastDrawn > kIdle)
        giveBack(std::move(m_view));
}

const render::CameraPreset &VirtualSetSource::preset(const std::string &camera) const
{
    for (const render::CameraPreset &p : m_set->cameras)
        if (p.id == camera)
            return p;
    return m_set->cameras.front();
}

void VirtualSetSource::setRayReconstruction(bool on) { g_rayReconstruction.store(on, std::memory_order_relaxed); }

void VirtualSetSource::setUpscaling(render::Upscaler upscaler, render::UpscaleQuality quality)
{
    g_upscaler.store(upscaler, std::memory_order_relaxed);
    g_upscaleQuality.store(quality, std::memory_order_relaxed);
}

void VirtualSetSource::configure(const SourceSettings &settings, const render::CameraClock &clock)
{
    std::vector<Placement> places;
    for (const render::PictureSlot &slot : m_set->places) {
        Placement place;
        place.scene = SceneId(std::strtoull(text(settings, slot.id, "0").c_str(), nullptr, 10));
        place.size = std::clamp(number(settings, slot.id + "Size", 100.0f), 10.0f, 400.0f) / 100.0f;
        place.x = number(settings, slot.id + "X", 0.0f);
        place.y = number(settings, slot.id + "Y", 0.0f);
        place.brightness = std::clamp(number(settings, slot.id + "Brightness", 100.0f), 20.0f, 200.0f) / 100.0f;
        place.warmth = std::clamp(number(settings, slot.id + "Warmth", 0.0f), -100.0f, 100.0f) / 100.0f;
        places.push_back(place);
    }
    std::lock_guard lock(m_mutex);
    m_wanted = text(settings, "camera", "wide");
    m_adjust = camera_play(settings, m_wanted).adjust;
    m_clock = clock;
    m_places = std::move(places);
    const auto percent = [&](const char *key, float fallback) {
        return std::clamp(number(settings, key, fallback), 0.0f, 100.0f) / 100.0f;
    };
    m_lightWrap = percent("lightWrap", 35.0f);
    m_contactShadow = percent("contactShadow", 60.0f);
    m_colorMatch = percent("colorMatch", 50.0f);
}

std::vector<SceneId> VirtualSetSource::inputScenes() const
{
    std::lock_guard lock(m_mutex);
    std::vector<SceneId> scenes;
    for (const Placement &place : m_places)
        if (place.scene)
            scenes.push_back(place.scene);
    return scenes;
}

void VirtualSetSource::setStatus(std::string status, bool failed)
{
    std::lock_guard lock(m_mutex);
    m_status = std::move(status);
    m_failed = failed;
}

std::string VirtualSetSource::status() const
{
    std::lock_guard lock(m_mutex);
    return m_status;
}

SourceHealth VirtualSetSource::health() const
{
    std::lock_guard lock(m_mutex);
    return m_failed ? SourceHealth{HealthLevel::Bad, {}} : SourceHealth{};
}

bool VirtualSetSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    std::shared_ptr<View> view;
    try {
        LoadedSet &set = *m_loaded;
        /* What went wrong is said once. */
        if (!set.done || (set.failed && m_announced))
            return false;
        set.ready.get(); /* throws what went wrong */
        {
            std::lock_guard lock(m_viewMutex);
            /* Not asked for ahead: it opens on a worker, a frame or two. */
            if (!m_view && !m_opening.valid())
                open();
            if (!m_view && (!m_opening.valid() ||
                            m_opening.wait_for(std::chrono::seconds(0)) != std::future_status::ready))
                return false;
            if (!m_view)
                m_view = m_opening.get();
            view = m_view;
            m_lastDrawn = std::chrono::steady_clock::now();
        }
        if (!view->attached) {
            view->renderer.setScene(set.scene);
            view->attached = true;
        }
        if (std::string means = means_of(view->renderer); !m_announced || means != m_means) {
            m_announced = true;
            m_means = std::move(means);
            setStatus(std::to_string(kWidth) + "×" + std::to_string(kHeight) + " · ray traced" + m_means, false);
        }

        std::string wanted;
        render::CameraAdjust adjust;
        render::CameraClock clock;
        std::vector<Placement> places;
        float wrap = 0, contact = 0, match = 0;
        {
            std::lock_guard lock(m_mutex);
            wanted = m_wanted;
            adjust = m_adjust;
            clock = m_clock;
            places = m_places;
            wrap = m_lightWrap;
            contact = m_contactShadow;
            match = m_colorMatch;
        }
        if (wanted != m_current) {
            m_current = wanted;
            m_from = m_camera;
            m_moveStart = frame.timeSeconds;
        }
        /* Where the camera is now: in its move by its clock, else at rest. */
        const render::CameraPreset &shot = preset(wanted);
        const render::Camera to = render::adjusted(
            clock.set ? render::camera_at(shot, clock.position(frame.timeSeconds)) : shot.camera, adjust);
        m_camera = to;
        if (m_moveStart >= 0) {
            /* From the camera before, to this one as it moves. */
            float t = float(std::clamp((frame.timeSeconds - m_moveStart) / kMoveSeconds, 0.0, 1.0));
            if (t >= 1.0f)
                m_moveStart = -1.0;
            t = t * t * (3 - 2 * t);
            const auto between = [t](float a, float b) { return a + (b - a) * t; };
            if (t < 1.0f)
                m_camera = {mix(m_from.eye, to.eye, t), mix(m_from.target, to.target, t),
                            between(m_from.verticalFovDegrees, to.verticalFovDegrees),
                            between(m_from.aperture, to.aperture), between(m_from.focusDistance, to.focusDistance)};
        }

        /* The pictures standing in the set, as cards. */
        std::vector<render::Card> cards;
        std::vector<RGHandle> pictures;
        for (std::size_t i = 0; i < places.size() && i < m_set->places.size(); ++i) {
            const Placement &place = places[i];
            const auto input = std::find_if(m_inputs.begin(), m_inputs.end(),
                                            [&](const Input &in) { return in.scene == place.scene; });
            const render::PictureSlot &slot = m_set->places[i];
            const bool arrived = place.scene && input != m_inputs.end() && input->texture.valid();
            if (!slot.surface.empty() && place.scene) {
                /* A surface of the set: without its picture for a moment it is
                 * dark, not the set's own again (the set would be lit anew). */
                render::Card card;
                const RGTextureDesc desc = arrived ? input->desc : RGTextureDesc{kWidth, kHeight};
                render::lay_on(card, slot, float(desc.width) / float(std::max(1u, desc.height)), place.size, place.x,
                               place.y);
                card.brightness = arrived ? place.brightness : 0.0f;
                const float warm = 0.25f * place.warmth;
                card.tint = {1.0f + warm, 1.0f, 1.0f - warm};
                cards.push_back(card);
                pictures.push_back(arrived ? input->texture : RGHandle{});
                continue;
            }
            if (!arrived)
                continue;
            const RGTextureDesc &desc = input->desc;
            render::Card card;
            card.height = slot.height * place.size;
            card.width = card.height * float(desc.width) / float(std::max(1u, desc.height));
            card.center = {slot.bottomCenter.x + place.x, slot.bottomCenter.y + place.y + card.height * 0.5f,
                           slot.bottomCenter.z};
            card.yawDegrees = slot.yawDegrees;
            card.castsShadow = slot.presenter;
            /* A flat picture stands square to the set (turned to the camera it
             * would reach into the desk); widen it by what the angle of view
             * takes away. */
            const float dx = m_camera.eye.x - card.center.x, dz = m_camera.eye.z - card.center.z;
            if (slot.presenter)
                card.width /= std::max(0.7f, std::fabs(dz) / std::max(0.01f, std::sqrt(dx * dx + dz * dz)));
            card.brightness = place.brightness;
            const float warm = 0.25f * place.warmth;
            card.tint = {1.0f + warm, 1.0f, 1.0f - warm};
            if (slot.presenter) {
                const render::Float3 light = render::light_tint(set.lighting, card.center);
                card.tint = {card.tint.x * (1 + (light.x - 1) * match), card.tint.y * (1 + (light.y - 1) * match),
                             card.tint.z * (1 + (light.z - 1) * match)};
                card.lightWrap = wrap;
                card.contactShadow = contact;
            }
            cards.push_back(card);
            pictures.push_back(input->texture);
        }
        m_inputs.clear();

        render::Settings settings;
        settings.rayReconstruction = g_rayReconstruction.load(std::memory_order_relaxed);
        settings.upscaler = g_upscaler.load(std::memory_order_relaxed);
        settings.upscaleQuality = g_upscaleQuality.load(std::memory_order_relaxed);
        /* A finished still picture without live pictures stays as it is. */
        const bool draw = !view->readable || !cards.empty() || view->drawnCards ||
                          !same(m_camera, view->drawn) || !view->renderer.converged(settings);
        const D3D12_RESOURCE_STATES current =
            view->readable ? D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        const RGHandle output = frame.graph.importTexture(
            view->output.Get(), {kWidth, kHeight, DXGI_FORMAT_R16G16B16A16_FLOAT}, current,
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, "virtual set");
        if (draw) {
            D3D12Context &context = frame.context;
            auto pass = frame.graph.addPass("virtual set", [view, &context, cards, pictures, settings,
                                                            camera = m_camera](PassContext &pass) {
                ID3D12GraphicsCommandList *list = pass.list();
                /* The graph has the pictures readable by pixel shaders; the
                 * renderer reads them from compute. */
                std::vector<D3D12_RESOURCE_BARRIER> barriers;
                for (std::size_t i = 0; i < pictures.size(); ++i)
                    if (pictures[i].valid() && std::find_if(pictures.begin(), pictures.begin() + i, [&](RGHandle h) {
                            return h.index == pictures[i].index;
                        }) == pictures.begin() + i)
                        barriers.push_back(transition_barrier(pass.resource(pictures[i]),
                                                              D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE));
                if (!barriers.empty())
                    list->ResourceBarrier(UINT(barriers.size()), barriers.data());
                for (std::uint32_t i = 0; i < 8; ++i)
                    view->renderer.setCardTexture(i, i < pictures.size() && pictures[i].valid() ? pass.resource(pictures[i]) : nullptr,
                                              DXGI_FORMAT_R16G16B16A16_FLOAT);
                view->renderer.setCards(cards);
                view->renderer.render(list, camera, settings);
                for (D3D12_RESOURCE_BARRIER &barrier : barriers)
                    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
                if (!barriers.empty())
                    list->ResourceBarrier(UINT(barriers.size()), barriers.data());
                /* The renderer bound its own heap: the engine's again. */
                ID3D12DescriptorHeap *heaps[] = {context.shaderVisibleHeap()};
                list->SetDescriptorHeaps(1, heaps);
                view->drawn = camera;
                view->drawnCards = !cards.empty();
            });
            for (RGHandle handle : pictures)
                if (handle.valid())
                    pass.read(handle);
            pass.writeUnordered(output);
        }
        view->readable = true;
        picture.texture = output;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "Virtual set: %s\n", e.what());
        m_announced = true;
        setStatus(e.what(), true);
        return false;
    }
    picture.layout = PixelLayout::Linear;
    picture.format = DXGI_FORMAT_R16G16B16A16_FLOAT;
    picture.width = kWidth;
    picture.height = kHeight;
    return true;
}

} // namespace flux::broadcaster::engine
