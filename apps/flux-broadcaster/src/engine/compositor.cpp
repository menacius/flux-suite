#include "compositor.h"

#include "luma-wipes.h"
#include "sources/scene-source.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

namespace flux::broadcaster::engine {

const char *transition_kind_id(TransitionKind kind)
{
    switch (kind) {
    case TransitionKind::Cut: return "cut";
    case TransitionKind::Fade: return "fade";
    case TransitionKind::FadeColor: return "fade_color";
    case TransitionKind::Swipe: return "swipe";
    case TransitionKind::Slide: return "slide";
    case TransitionKind::LumaWipe: return "luma_wipe";
    case TransitionKind::Stinger: return "stinger";
    }
    return "fade";
}

bool transition_kind_from_id(const std::string &id, TransitionKind &kind)
{
    /* The names of earlier collections. */
    if (id == "fade_black" || id == "wipe") {
        kind = id == "wipe" ? TransitionKind::LumaWipe : TransitionKind::FadeColor;
        return true;
    }
    for (const TransitionKind k : {TransitionKind::Cut, TransitionKind::Fade, TransitionKind::FadeColor,
                                   TransitionKind::Swipe, TransitionKind::Slide, TransitionKind::LumaWipe,
                                   TransitionKind::Stinger})
        if (id == transition_kind_id(k)) {
            kind = k;
            return true;
        }
    return false;
}

double transition_point(const ActiveTransition &transition)
{
    switch (transition.kind) {
    case TransitionKind::Cut: return 0.0;
    case TransitionKind::Stinger: return transition.point;
    case TransitionKind::FadeColor: return transition.colorPoint;
    default: return 0.5;
    }
}

TransitionLevels transition_levels(const ActiveTransition &transition, double progress)
{
    /* As OBS's transitions mix their sound (their mix_a and mix_b). */
    if (progress >= 1.0 || transition.kind == TransitionKind::Cut)
        return {0.0f, 1.0f};
    const float t = float(std::clamp(progress, 0.0, 1.0));
    switch (transition.kind) {
    case TransitionKind::Swipe:
    case TransitionKind::Slide: {
        const float eased = cubic_ease_in_out(t);
        return {1.0f - eased, eased};
    }
    case TransitionKind::FadeColor: {
        const float point = transition.colorPoint;
        return {(1.0f - t) * (1.0f - obs_smoothstep(0.0f, point, t)), t * obs_smoothstep(point, 1.0f, t)};
    }
    case TransitionKind::Stinger:
        if (transition.audioFade != ActiveTransition::AudioFade::Crossfade) {
            const float point = std::clamp(transition.point, 0.0001f, 0.9999f);
            const float fadeOut = 1.0f - std::min(t / point, 1.0f);
            const float fadeIn = 1.0f - std::min((1.0f - t) / (1.0f - point), 1.0f);
            const bool past = t >= point;
            if (transition.audioFade == ActiveTransition::AudioFade::OutThenCut)
                return {fadeOut, past ? 1.0f : 0.0f};
            if (transition.audioFade == ActiveTransition::AudioFade::CutThenIn)
                return {past ? 0.0f : 1.0f, fadeIn};
            return {fadeOut, fadeIn}; /* out until the transition point, then in */
        }
        return {1.0f - t, t};
    default: return {1.0f - t, t};
    }
}

namespace {

constexpr float kPi = 3.14159265358979f;

DrawConstants layer_constants(const Canvas &canvas, const LayerTransform &t, const SourcePicture &picture,
                              bool toneMapHdr)
{
    /* Unit quad (u, v) -> canvas pixels: centre + R * ((u - .5) w, (v - .5) h),
     * then pixels -> NDC with y up. */
    const float W = float(canvas.width), H = float(canvas.height);
    const float cx = t.x + t.width * 0.5f, cy = t.y + t.height * 0.5f;
    const float angle = t.rotation * kPi / 180.0f;
    const float c = std::cos(angle), s = std::sin(angle);

    DrawConstants k{};
    k.row0[0] = 2.0f / W * c * t.width;
    k.row0[1] = -2.0f / W * s * t.height;
    k.row0[2] = 2.0f / W * (cx - 0.5f * c * t.width + 0.5f * s * t.height) - 1.0f;
    k.row1[0] = -2.0f / H * s * t.width;
    k.row1[1] = -2.0f / H * c * t.height;
    k.row1[2] = 1.0f - 2.0f / H * (cy - 0.5f * s * t.width - 0.5f * c * t.height);

    const float sw = float(std::max(1u, picture.width)), sh = float(std::max(1u, picture.height));
    k.uvRect[0] = t.cropLeft / sw;
    k.uvRect[1] = t.cropTop / sh;
    k.uvRect[2] = 1.0f - t.cropRight / sw;
    k.uvRect[3] = 1.0f - t.cropBottom / sh;
    if (t.flipH)
        std::swap(k.uvRect[0], k.uvRect[2]);
    if (t.flipV)
        std::swap(k.uvRect[1], k.uvRect[3]);
    k.params[0] = std::clamp(t.opacity, 0.0f, 1.0f);
    k.params[3] = W / H;
    k.color[0] = picture.scale;
    k.color[1] = toneMapHdr ? 1.0f : 0.0f;
    k.color[2] = picture.peak;
    return k;
}

DrawConstants full_target()
{
    DrawConstants k{};
    k.row0[0] = 2.0f; k.row0[2] = -1.0f;
    k.row1[1] = -2.0f; k.row1[2] = 1.0f;
    k.uvRect[2] = 1.0f; k.uvRect[3] = 1.0f;
    k.params[0] = 1.0f;
    return k;
}

/* Uniform scale and offset from one pixel space into another. */
struct Placement {
    float scale = 1, dx = 0, dy = 0;
};

Placement cover(const Canvas &from, const Canvas &to)
{
    const float s = std::max(float(to.width) / float(from.width), float(to.height) / float(from.height));
    return {s, (float(to.width) - float(from.width) * s) * 0.5f, (float(to.height) - float(from.height) * s) * 0.5f};
}

Placement contain(const Canvas &from, const Canvas &to)
{
    const float s = std::min(float(to.width) / float(from.width), float(to.height) / float(from.height));
    return {s, (float(to.width) - float(from.width) * s) * 0.5f, (float(to.height) - float(from.height) * s) * 0.5f};
}

/* a, then b. */
Placement then(const Placement &a, const Placement &b)
{
    return {a.scale * b.scale, a.dx * b.scale + b.dx, a.dy * b.scale + b.dy};
}

LayerTransform place(LayerTransform t, const Placement &p)
{
    t.x = t.x * p.scale + p.dx;
    t.y = t.y * p.scale + p.dy;
    t.width *= p.scale;
    t.height *= p.scale;
    return t;
}

/* A layer on its way in or out: `at` is how much of it is there, 0..1. */
void apply_item_transition(const ItemTransition &item, float at, const Canvas &target,
                           const SourcePicture &picture, LayerTransform &t)
{
    const Direction d = item.direction;
    if (item.kind == ItemTransition::Kind::Fade) {
        t.opacity *= at;
    } else if (item.kind == ItemTransition::Kind::Slide) {
        /* In from the edge the direction starts at, to where it belongs. */
        const float away = 1.0f - at;
        if (d == Direction::Left)
            t.x += away * (float(target.width) - t.x);
        else if (d == Direction::Right)
            t.x -= away * (t.x + t.width);
        else if (d == Direction::Up)
            t.y += away * (float(target.height) - t.y);
        else
            t.y -= away * (t.y + t.height);
    } else if (item.kind == ItemTransition::Kind::Swipe) {
        /* Uncovered in the direction, by cutting what is not there yet. */
        const float away = 1.0f - at;
        const bool across = d == Direction::Left || d == Direction::Right;
        const float crop = across ? float(picture.width) - t.cropLeft - t.cropRight
                                  : float(picture.height) - t.cropTop - t.cropBottom;
        const float gone = away * crop, size = (across ? t.width : t.height) * away;
        /* A flipped picture is cut on the other side of the source. */
        const bool fromStart = (d == Direction::Left || d == Direction::Up) != (across ? t.flipH : t.flipV);
        float &side = across ? (fromStart ? t.cropLeft : t.cropRight) : (fromStart ? t.cropTop : t.cropBottom);
        side += gone;
        (across ? t.width : t.height) -= size;
        if (d == Direction::Left)
            t.x += size;
        else if (d == Direction::Up)
            t.y += size;
    }
}

void bind_target(PassContext &pass, RGHandle target, const CompositorPipelines &pipelines)
{
    ID3D12GraphicsCommandList *list = pass.list();
    const RGTextureDesc &desc = pass.desc(target);
    const D3D12_CPU_DESCRIPTOR_HANDLE rtv = pass.rtv(target);
    list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
    D3D12_VIEWPORT viewport{0, 0, float(desc.width), float(desc.height), 0, 1};
    D3D12_RECT scissor{0, 0, LONG(desc.width), LONG(desc.height)};
    list->RSSetViewports(1, &viewport);
    list->RSSetScissorRects(1, &scissor);
    list->SetGraphicsRootSignature(pipelines.rootSignature());
    list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
}

} // namespace

const SourcePicture *Compositor::picture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources,
                                         bool toneMapHdr)
{
    if (Source *source = sources(id); source && source->kind() == SourceKind::Scene)
        return m_state ? scenePicture(frame, id, sources, toneMapHdr, m_state->canvas.width, m_state->canvas.height)
                       : nullptr;
    auto found = m_pictures.find(id);
    if (found == m_pictures.end()) {
        std::optional<SourcePicture> result;
        if (Source *source = sources(id)) {
            SourcePicture picture;
            const auto start = std::chrono::steady_clock::now();
            if (source->addToGraph(frame, picture))
                result = picture;
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            if (ms > m_slowest.ms)
                m_slowest = {id, source->kind(), ms};
        }
        found = m_pictures.emplace(id, result).first;
    }
    return found->second ? &*found->second : nullptr;
}

struct Compositor::Draw {
    SourcePicture picture;
    DrawConstants constants;
    /* Drawn only inside this rectangle of the target (a scene inline in
     * another); not clipped: the whole target. */
    bool clipped = false;
    D3D12_RECT clip{};
    LayerBlend blend = LayerBlend::Normal;
};

namespace {

/* Where two clip rectangles overlap (possibly nowhere). */
D3D12_RECT intersect(const D3D12_RECT &a, const D3D12_RECT &b)
{
    return {std::max(a.left, b.left), std::max(a.top, b.top), std::min(a.right, b.right),
            std::min(a.bottom, b.bottom)};
}

} // namespace

void Compositor::beginFrame(const RenderState &state)
{
    m_pictures.clear();
    m_slowest = {};
    m_scenePictures.clear();
    m_filtered.clear();
    m_upscaled.clear();
    m_state = &state;
}

namespace {

/* A colour value as saved (0xRRGGBB). */
float hex(const VideoFilter &filter, const char *key, double fallback)
{
    return float(std::clamp(filter.value(key, fallback), 0.0, double(0xffffff)));
}

/* The pass constants of one filter, or false for an unknown kind. Blur is
 * two passes: pass 0 across, pass 1 down. */
bool filter_constants(const VideoFilter &f, int pass, DrawConstants &k)
{
    k = full_target();
    float *p = k.uvRect; /* p0..p3, then params, then color.xyz */
    float *q = k.params;
    float *r = k.color;
    if (f.kind == "color_correction") {
        p[0] = float(f.value("gamma", 0.0));
        p[1] = float(f.value("contrast", 0.0));
        p[2] = float(f.value("brightness", 0.0));
        p[3] = float(f.value("saturation", 0.0));
        q[0] = float(f.value("hue", 0.0));
        q[1] = float(std::clamp(f.value("opacity", 1.0), 0.0, 1.0));
        q[2] = hex(f, "multiply", 0xffffff);
        r[3] = 1.0f;
    } else if (f.kind == "chroma_key") {
        p[0] = hex(f, "key_color", 0x00ff00);
        p[1] = float(std::clamp(f.value("threshold", 13.0), 0.0, 100.0));
        p[2] = float(std::clamp(f.value("black_clip_low", 0.0), 0.0, 255.0));
        p[3] = float(std::clamp(f.value("black_clip_high", 15.0), 0.0, 255.0));
        q[0] = float(std::clamp(f.value("white_clip_low", 200.0), 0.0, 255.0));
        q[1] = float(std::clamp(f.value("white_clip_high", 255.0), 0.0, 255.0));
        q[2] = float(std::clamp(f.value("spill", 0.8), 0.0, 1.0));
        q[3] = float(std::clamp(f.value("solidify", 0.19), 0.0, 1.0));
        r[0] = float(std::clamp(f.value("edge_color", 1.7), 0.0, 5.0));
        r[1] = float(std::clamp(f.value("display", 0.0), 0.0, 2.0));
        r[2] = float(std::clamp(f.value("smoothness", 0.0), 0.0, 100.0));
        r[3] = 2.0f;
    } else if (f.kind == "color_key") {
        p[0] = hex(f, "key_color", 0x00ff00);
        p[1] = float(f.value("similarity", 0.1));
        p[2] = float(f.value("smoothness", 0.05));
        r[3] = 3.0f;
    } else if (f.kind == "sharpen") {
        p[0] = float(std::clamp(f.value("amount", 0.08), 0.0, 1.0));
        r[3] = 4.0f;
    } else if (f.kind == "blur") {
        p[0] = float(std::clamp(f.value("radius", 4.0), 0.0, 64.0));
        p[1] = pass == 0 ? 1.0f : 0.0f;
        p[2] = pass == 0 ? 0.0f : 1.0f;
        r[3] = 5.0f;
    } else if (f.kind == "lut") {
        p[0] = float(std::clamp(f.value("amount", 1.0), 0.0, 1.0));
        r[3] = 6.0f;
    } else {
        return false;
    }
    /* The vertex shader maps the whole quad; the filter samples by `local`. */
    return true;
}

} // namespace

Compositor::Lut *Compositor::lut(SourceFrameContext &frame, const std::string &path)
{
    Lut &entry = m_luts[path];
    if (entry.failed)
        return nullptr;
    if (!entry.texture) {
        /* .cube: LUT_3D_SIZE N, then N^3 "r g b" lines, red fastest. */
        FILE *file = nullptr;
        std::vector<float> rgb;
        std::uint32_t size = 0;
        if (_wfopen_s(&file, std::filesystem::path(std::u8string(path.begin(), path.end())).c_str(), L"r") == 0 && file) {
            char line[512];
            while (std::fgets(line, sizeof line, file)) {
                if (std::strncmp(line, "LUT_3D_SIZE", 11) == 0) {
                    size = std::uint32_t(std::atoi(line + 11));
                    continue;
                }
                float r = 0, g = 0, b = 0;
                if ((line[0] >= '0' && line[0] <= '9') || line[0] == '-' || line[0] == '.')
                    if (sscanf_s(line, "%f %f %f", &r, &g, &b) == 3) {
                        rgb.push_back(r);
                        rgb.push_back(g);
                        rgb.push_back(b);
                    }
            }
            std::fclose(file);
        }
        if (size < 2 || size > 128 || rgb.size() != std::size_t(size) * size * size * 3) {
            entry.failed = true;
            return nullptr;
        }
        const std::uint32_t width = size * size, height = size;
        entry.texture = create_texture_2d(frame.context.device(), width, height, DXGI_FORMAT_R32G32B32A32_FLOAT,
                                          D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
                                          L"Flux Broadcaster LUT");
        entry.size = size;
        D3D12_RESOURCE_DESC desc = entry.texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        UINT rows = 0;
        UINT64 rowSize = 0, total = 0;
        frame.context.device()->GetCopyableFootprints(&desc, 0, 1, 0, &layout, &rows, &rowSize, &total);
        auto staging = frame.context.allocateUpload(total);
        /* Texel (r + b * N, g) holds entry r + g N + b N^2. */
        for (std::uint32_t g = 0; g < size; ++g) {
            float *row = reinterpret_cast<float *>(static_cast<std::uint8_t *>(staging.cpu) + layout.Offset +
                                                   std::size_t(g) * layout.Footprint.RowPitch);
            for (std::uint32_t b = 0; b < size; ++b)
                for (std::uint32_t r = 0; r < size; ++r) {
                    const std::size_t from = (std::size_t(r) + std::size_t(g) * size + std::size_t(b) * size * size) * 3;
                    float *to = row + (std::size_t(r) + std::size_t(b) * size) * 4;
                    to[0] = rgb[from];
                    to[1] = rgb[from + 1];
                    to[2] = rgb[from + 2];
                    to[3] = 1.0f;
                }
        }
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = entry.texture.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = staging.buffer;
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = layout;
        src.PlacedFootprint.Offset += staging.offset;
        frame.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        auto barrier = transition_barrier(entry.texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        frame.list->ResourceBarrier(1, &barrier);
    }
    return &entry;
}

ID3D12Resource *Compositor::lumaWipe(SourceFrameContext &frame, int pattern)
{
    LumaTexture &entry = m_lumaWipes[pattern];
    if (entry.failed)
        return nullptr;
    if (!entry.texture) {
        const LumaWipeImage *image = luma_wipe_image(pattern);
        if (!image) {
            entry.failed = true;
            return nullptr;
        }
        /* Not sRGB: OBS samples the image's values as they are. */
        entry.texture = create_texture_2d(frame.context.device(), image->width, image->height, DXGI_FORMAT_R8_UNORM,
                                          D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
                                          L"Flux Broadcaster luma wipe");
        D3D12_RESOURCE_DESC desc = entry.texture->GetDesc();
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT layout{};
        UINT rows = 0;
        UINT64 rowSize = 0, total = 0;
        frame.context.device()->GetCopyableFootprints(&desc, 0, 1, 0, &layout, &rows, &rowSize, &total);
        auto staging = frame.context.allocateUpload(total);
        for (std::uint32_t y = 0; y < image->height; ++y)
            std::memcpy(static_cast<std::uint8_t *>(staging.cpu) + layout.Offset + std::size_t(y) * layout.Footprint.RowPitch,
                        image->luma.data() + std::size_t(y) * image->width, image->width);
        D3D12_TEXTURE_COPY_LOCATION dst{};
        dst.pResource = entry.texture.Get();
        dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
        D3D12_TEXTURE_COPY_LOCATION src{};
        src.pResource = staging.buffer;
        src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        src.PlacedFootprint = layout;
        src.PlacedFootprint.Offset += staging.offset;
        frame.list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        auto barrier = transition_barrier(entry.texture.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                          D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        frame.list->ResourceBarrier(1, &barrier);
    }
    return entry.texture.Get();
}

SourcePicture Compositor::applyFilters(SourceFrameContext &frame, const SourcePicture &input,
                                       const std::vector<VideoFilter> &filters, bool toneMapHdr,
                                       const std::string &name)
{
    const CompositorPipelines &pipelines = frame.pipelines;
    RGTextureDesc desc{input.width, input.height, kCanvasFormat};
    desc.clear = {0, 0, 0, 0};
    RGHandle current = input.texture;

    /* Into canvas units with alpha, unless it is already (a scene). This
     * pass and the filters' (and FSR's, and a group's straight alpha) cover
     * the whole target without blending: nothing to clear. */
    if (input.layout != PixelLayout::Linear) {
        const RGHandle decoded = frame.graph.createTexture(desc, name + " decoded");
        DrawConstants k = full_target();
        k.color[0] = input.scale;
        k.color[1] = toneMapHdr ? 1.0f : 0.0f;
        k.color[2] = input.peak;
        const SourcePicture picture = input;
        frame.graph.addPass(name + " decode", [picture, decoded, k, &pipelines](PassContext &pass) {
            ID3D12GraphicsCommandList *list = pass.list();
            bind_target(pass, decoded, pipelines);
            ID3D12Resource *texture = pass.resource(picture.texture);
            std::vector<SrvRequest> srvs{{texture, picture.format, 0}, {texture, picture.format, 0}};
            Pipeline pipeline = Pipeline::DecodeRgba;
            switch (picture.layout) {
            case PixelLayout::Nv12:
                pipeline = Pipeline::DecodeNv12;
                srvs = {{texture, DXGI_FORMAT_R8_UNORM, 0}, {texture, DXGI_FORMAT_R8G8_UNORM, 1}};
                break;
            case PixelLayout::Rgbx: pipeline = Pipeline::DecodeRgbx; break;
            case PixelLayout::RgbaPremultiplied: pipeline = Pipeline::DecodeRgbaPremultiplied; break;
            case PixelLayout::ScRgb: pipeline = Pipeline::DecodeScRgb; break;
            case PixelLayout::Rgba:
            case PixelLayout::Linear: break;
            }
            list->SetPipelineState(pipelines.get(pipeline));
            list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter, pass.srvTable(srvs));
            list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(DrawConstants) / 4,
                                                &k, 0);
            list->DrawInstanced(4, 1, 0, 0);
        }).read(input.texture).write(decoded);
        current = decoded;
    }

    for (const VideoFilter &filter : filters) {
        if (!filter.enabled)
            continue;
        const int passes = filter.kind == "blur" ? 2 : 1;
        ID3D12Resource *lutTexture = nullptr;
        float lutSize = 0;
        if (filter.kind == "lut") {
            Lut *found = lut(frame, filter.file);
            if (!found)
                continue;
            lutTexture = found->texture.Get();
            lutSize = float(found->size);
        }
        for (int pass = 0; pass < passes; ++pass) {
            DrawConstants k;
            if (!filter_constants(filter, pass, k))
                break;
            if (lutTexture)
                k.uvRect[1] = lutSize;
            const RGHandle next = frame.graph.createTexture(desc, name + " " + filter.kind);
            const RGHandle from = current;
            frame.graph.addPass(name + " " + filter.kind, [from, next, k, lutTexture, &pipelines](PassContext &pass) {
                ID3D12GraphicsCommandList *list = pass.list();
                bind_target(pass, next, pipelines);
                list->SetPipelineState(pipelines.get(Pipeline::Filter));
                ID3D12Resource *source = pass.resource(from);
                const DXGI_FORMAT format = pass.desc(from).format;
                std::vector<SrvRequest> srvs{{source, format, 0}, {source, format, 0}};
                if (lutTexture)
                    srvs[1] = {lutTexture, DXGI_FORMAT_R32G32B32A32_FLOAT, 0};
                list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter, pass.srvTable(srvs));
                list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter,
                                                    sizeof(DrawConstants) / 4, &k, 0);
                list->DrawInstanced(4, 1, 0, 0);
            }).read(from).write(next);
            current = next;
        }
    }

    SourcePicture result;
    result.texture = current;
    result.layout = PixelLayout::Linear;
    result.format = kCanvasFormat;
    result.width = input.width;
    result.height = input.height;
    return result;
}

const SourcePicture *Compositor::shown(SourceFrameContext &frame, SourceId id, const SourceLookup &sources,
                                       bool toneMapHdr)
{
    const SourcePicture *raw = picture(frame, id, sources, toneMapHdr);
    if (!raw || !m_state)
        return raw;
    const auto filters = m_state->sourceFilters.find(id);
    if (filters == m_state->sourceFilters.end() || !has_enabled(filters->second))
        return raw;
    /* Only HDR pictures differ between SDR and HDR canvases. */
    const bool key = raw->layout == PixelLayout::ScRgb && toneMapHdr;
    auto found = m_filtered.find({id, key});
    if (found == m_filtered.end())
        found = m_filtered
                    .emplace(std::pair{id, key},
                             applyFilters(frame, *raw, filters->second, toneMapHdr, "Source " + std::to_string(id)))
                    .first;
    return found->second ? &*found->second : nullptr;
}

const SourcePicture *Compositor::upscaled(SourceFrameContext &frame, SourceId id, const SourcePicture &input,
                                          const LayerTransform &t, std::uint32_t width, std::uint32_t height,
                                          bool toneMapHdr)
{
    const float x0 = std::clamp(t.cropLeft, 0.0f, float(input.width) - 1.0f);
    const float y0 = std::clamp(t.cropTop, 0.0f, float(input.height) - 1.0f);
    const float w = std::max(1.0f, float(input.width) - x0 - std::max(0.0f, t.cropRight));
    const float h = std::max(1.0f, float(input.height) - y0 - std::max(0.0f, t.cropBottom));
    const float sharpness = std::exp2(-2.0f * (1.0f - std::clamp(t.fsrSharpness, 0.0f, 1.0f)));
    char key[160];
    std::snprintf(key, sizeof key, "%llu %d %u %u %g %g %g %g %g", static_cast<unsigned long long>(id),
                  input.layout == PixelLayout::ScRgb && toneMapHdr ? 1 : 0, width, height, x0, y0, w, h, sharpness);
    if (const auto found = m_upscaled.find(key); found != m_upscaled.end())
        return &found->second;

    const std::string name = "Source " + std::to_string(id) + " FSR";
    /* Into canvas units first (filters already did it). */
    const SourcePicture linear = input.layout == PixelLayout::Linear ? input
                                                                     : applyFilters(frame, input, {}, toneMapHdr, name);
    const CompositorPipelines &pipelines = frame.pipelines;
    const RGTextureDesc desc{width, height, kCanvasFormat};
    const RGHandle easu = frame.graph.createTexture(desc, name + " EASU");
    const RGHandle rcas = frame.graph.createTexture(desc, name + " RCAS");

    DrawConstants e = full_target();
    e.uvRect[0] = std::floor(x0);
    e.uvRect[1] = std::floor(y0);
    e.uvRect[2] = std::round(w);
    e.uvRect[3] = std::round(h);
    e.params[0] = float(width);
    e.params[1] = float(height);
    const RGHandle from = linear.texture;
    frame.graph.addPass(name + " EASU", [from, easu, e, &pipelines](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        bind_target(pass, easu, pipelines);
        list->SetPipelineState(pipelines.get(Pipeline::FsrEasu));
        ID3D12Resource *source = pass.resource(from);
        const DXGI_FORMAT format = pass.desc(from).format;
        list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                             pass.srvTable({{source, format, 0}, {source, format, 0}}));
        list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(DrawConstants) / 4, &e, 0);
        list->DrawInstanced(4, 1, 0, 0);
    }).read(from).write(easu);

    DrawConstants r = full_target();
    r.uvRect[0] = sharpness;
    frame.graph.addPass(name + " RCAS", [easu, rcas, r, &pipelines](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        bind_target(pass, rcas, pipelines);
        list->SetPipelineState(pipelines.get(Pipeline::FsrRcas));
        ID3D12Resource *source = pass.resource(easu);
        list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                             pass.srvTable({{source, kCanvasFormat, 0}, {source, kCanvasFormat, 0}}));
        list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(DrawConstants) / 4, &r, 0);
        list->DrawInstanced(4, 1, 0, 0);
    }).read(easu).write(rcas);

    SourcePicture result;
    result.texture = rcas;
    result.layout = PixelLayout::Linear;
    result.format = kCanvasFormat;
    result.width = width;
    result.height = height;
    return &m_upscaled.emplace(key, result).first->second;
}

std::vector<Compositor::Draw> Compositor::sceneDraws(SourceFrameContext &frame, const RenderState &state,
                                                    const Scene &scene, CanvasId canvasId, std::uint32_t width,
                                                    std::uint32_t height, const SourceLookup &sources,
                                                    bool toneMapHdr, float opacity, const Inset *inset)
{
    std::vector<Draw> draws;
    const Canvas canvas = state.canvasSize(canvasId);
    bool own = false;
    const std::vector<Layer> &layers = scene.layersFor(canvasId, &own);
    /* Layers are laid out on `layout`; a canvas without its own layout
     * shows the main one scaled to cover it. Then into the target. */
    const Canvas layout = own ? canvas : state.canvas;
    const Placement toCanvas = own ? Placement{} : cover(state.canvas, canvas);
    const Canvas targetSize{width, height, canvas.fps};
    const Placement total =
        then(toCanvas, inset ? Placement{inset->scale, inset->dx, inset->dy} : contain(canvas, targetSize));
    /* Inline in another scene: everything of this one stays inside it. */
    const auto clipAll = [&](std::vector<Draw> &list) {
        if (!inset)
            return;
        for (Draw &draw : list) {
            draw.clip = draw.clipped ? intersect(draw.clip, inset->clip) : inset->clip;
            draw.clipped = true;
        }
    };
    /* The layers of a group with filters are drawn together, filtered, then
     * onto the scene: `out` is where the layer being drawn goes. */
    std::vector<Draw> grouped;
    const LayerGroup *open = nullptr;
    const auto closeGroup = [&] {
        if (!open)
            return;
        clipAll(grouped);
        if (!grouped.empty())
            draws.push_back(groupDraw(frame, std::move(grouped), open->filters, width, height, toneMapHdr,
                                      "Group " + open->name));
        grouped.clear();
        open = nullptr;
    };
    for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer) {
        if (!layer->drawn(frame.timeSeconds) || layer->transform.opacity <= 0.0f)
            continue;
        const LayerGroup *group = nullptr;
        if (layer->group)
            for (const LayerGroup &candidate : scene.groups)
                if (candidate.id == layer->group && has_enabled(candidate.filters))
                    group = &candidate;
        const double progress = layer->itemProgress(frame.timeSeconds);

        /* A scene as a source: a picture of the main canvas. Without filters
         * of its own it needs no picture: drawn where it shows, scaled
         * evenly and whole, its layers go straight into this scene, clipped
         * to it; else the picture is made no larger than it shows. */
        Source *source = sources(layer->source);
        const Scene *nested = nullptr;
        if (source && source->kind() == SourceKind::Scene && state.canvas.width && state.canvas.height) {
            nested = state.find(static_cast<SceneSource *>(source)->scene());
            const auto filters = state.sourceFilters.find(layer->source);
            if (nested && (m_building.count(nested->id) || has_enabled(nested->filters) ||
                           (filters != state.sourceFilters.end() && has_enabled(filters->second))))
                nested = nullptr;
        }
        const SourcePicture *pic = nullptr;
        if (nested) {
            const float W = float(state.canvas.width), H = float(state.canvas.height);
            LayerTransform transform = layer->transform;
            transform.opacity *= opacity;
            if (transform.fit)
                transform = fit_to_canvas(layout, state.canvas.width, state.canvas.height, transform);
            const LayerTransform placed = place(transform, total);
            const bool whole = transform.cropLeft == 0 && transform.cropTop == 0 && transform.cropRight == 0 &&
                               transform.cropBottom == 0;
            const float sx = placed.width / W, sy = placed.height / H;
            if (layer->blend == LayerBlend::Normal && progress >= 1.0 && transform.opacity >= 0.999f && whole && !transform.flipH && !transform.flipV &&
                std::fmod(transform.rotation, 360.0f) == 0.0f && transform.scaling != LayerScaling::Fsr &&
                sx > 0 && sy > 0 && std::abs(sx - sy) <= 0.001f * std::max(sx, sy)) {
                if (group != open)
                    closeGroup();
                open = group;
                Inset into;
                into.scale = sx;
                into.dx = placed.x;
                into.dy = placed.y;
                into.clip = {LONG(std::floor(placed.x)), LONG(std::floor(placed.y)),
                             LONG(std::ceil(placed.x + placed.width)), LONG(std::ceil(placed.y + placed.height))};
                if (inset)
                    into.clip = intersect(into.clip, inset->clip);
                static_cast<SceneSource *>(source)->setPictureSize(state.canvas.width, state.canvas.height);
                m_building.insert(nested->id);
                std::vector<Draw> inner = sceneDraws(frame, state, *nested, kMainCanvas, width, height, sources,
                                                     toneMapHdr, 1.0f, &into);
                m_building.erase(nested->id);
                std::vector<Draw> &out = group ? grouped : draws;
                for (Draw &draw : inner)
                    out.push_back(std::move(draw));
                continue;
            }
            /* The texture at the size the canvas shows at (whole, the crop
             * left out shows larger), in steps of 16 pixels; the full size
             * while it moves, or for FSR, which reads it by the pixel. */
            float shows = 1.0f;
            if (progress >= 1.0 && transform.scaling != LayerScaling::Fsr) {
                const float cropW = std::max(1.0f, W - transform.cropLeft - transform.cropRight);
                const float cropH = std::max(1.0f, H - transform.cropTop - transform.cropBottom);
                shows = std::min(1.0f, std::max(std::abs(placed.width) / cropW, std::abs(placed.height) / cropH));
            }
            const auto step = [](float v, std::uint32_t full) {
                return std::clamp<std::uint32_t>((std::uint32_t(std::ceil(v)) + 15u) & ~15u, 16u, full);
            };
            pic = scenePicture(frame, layer->source, sources, toneMapHdr, step(W * shows, state.canvas.width),
                               step(H * shows, state.canvas.height));
        } else {
            pic = shown(frame, layer->source, sources, toneMapHdr);
        }
        if (!pic)
            continue;
        if (group != open)
            closeGroup();
        open = group;
        std::vector<Draw> &out = group ? grouped : draws;
        const auto layerDraw = [&](const SourcePicture &of, const LayerTransform &at) {
            Draw draw{of, layer_constants(targetSize, at, of, toneMapHdr)};
            draw.blend = layer->blend;
            draw.constants.color[3] = CompositorPipelines::blend_output(layer->blend);
            return draw;
        };
        LayerTransform transform = layer->transform;
        transform.opacity *= opacity;
        if (transform.fit)
            transform = fit_to_canvas(layout, pic->width, pic->height, transform);
        LayerTransform placed = place(transform, total);
        if (progress < 1.0) {
            const ItemTransition &item = layer->transitionNow();
            /* OBS's timing: Fade evenly, Slide and Swipe eased in and out. */
            const float t = float(layer->visible ? progress : 1.0 - progress);
            const float at = item.kind == ItemTransition::Kind::Fade ? t : cubic_ease_in_out(t);
            apply_item_transition(item, at, targetSize, *pic, placed);
            /* Moving or partly there: drawn as it is, without upscaling. */
            out.push_back(layerDraw(*pic, placed));
            continue;
        }
        /* FSR 1 where the layer is drawn larger than its (cropped) picture. */
        if (transform.scaling == LayerScaling::Fsr) {
            const std::uint32_t w = std::uint32_t(std::lround(std::abs(placed.width)));
            const std::uint32_t h = std::uint32_t(std::lround(std::abs(placed.height)));
            const float cropW = float(pic->width) - transform.cropLeft - transform.cropRight;
            const float cropH = float(pic->height) - transform.cropTop - transform.cropBottom;
            if (w >= 1 && h >= 1 && w <= 8192 && h <= 8192 && cropW >= 1 && cropH >= 1 &&
                (float(w) > cropW * 1.01f || float(h) > cropH * 1.01f)) {
                if (const SourcePicture *up = upscaled(frame, layer->source, *pic, transform, w, h, toneMapHdr)) {
                    placed.cropLeft = placed.cropTop = placed.cropRight = placed.cropBottom = 0;
                    out.push_back(layerDraw(*up, placed));
                    continue;
                }
            }
        }
        out.push_back(layerDraw(*pic, placed));
    }
    closeGroup();
    clipAll(draws);
    return draws;
}

void Compositor::renderScene(SourceFrameContext &frame, const RenderState &state, const Scene *scene,
                             CanvasId canvasId, RGHandle target, std::uint32_t width, std::uint32_t height,
                             const SourceLookup &sources, bool toneMapHdr)
{
    std::vector<Draw> draws;
    if (scene)
        draws = sceneDraws(frame, state, *scene, canvasId, width, height, sources, toneMapHdr, 1.0f);
    const std::string name = scene ? "Scene " + scene->name : "Empty scene";
    if (!scene || !has_enabled(scene->filters)) {
        drawPass(frame, name, std::move(draws), target);
        return;
    }
    /* Scene filters: the layers into a picture of their own, filtered, then
     * onto the target. */
    const RGHandle layers = frame.graph.createTexture({width, height, kCanvasFormat}, name + " layers");
    drawPass(frame, name, std::move(draws), layers);
    SourcePicture composed;
    composed.texture = layers;
    composed.layout = PixelLayout::Linear;
    composed.format = kCanvasFormat;
    composed.width = width;
    composed.height = height;
    const SourcePicture filtered = applyFilters(frame, composed, scene->filters, toneMapHdr, name);
    std::vector<Draw> draw;
    draw.push_back({filtered, layer_constants({width, height, 0}, LayerTransform{0, 0, float(width), float(height)},
                                              filtered, toneMapHdr)});
    drawPass(frame, name + " filtered", std::move(draw), target);
}

void Compositor::buildScene(SourceFrameContext &frame, const RenderState &state, SceneId scene, CanvasId canvas,
                            RGHandle target, std::uint32_t width, std::uint32_t height,
                            const SourceLookup &sources, bool toneMapHdr)
{
    renderScene(frame, state, state.find(scene), canvas, target, width, height, sources, toneMapHdr);
}

void Compositor::drawPass(SourceFrameContext &frame, const std::string &name, std::vector<Draw> draws,
                          RGHandle target, bool clear, float clearAlpha)
{
    const CompositorPipelines &pipelines = frame.pipelines;
    auto builder = frame.graph.addPass(name, [draws, target, &pipelines](PassContext &pass) {
        if (draws.empty())
            return;
        ID3D12GraphicsCommandList *list = pass.list();
        bind_target(pass, target, pipelines);
        const RGTextureDesc &desc = pass.desc(target);
        const D3D12_RECT whole{0, 0, LONG(desc.width), LONG(desc.height)};
        bool scissored = false;
        for (const Draw &draw : draws) {
            if (draw.clipped) {
                const D3D12_RECT clip = intersect(draw.clip, whole);
                if (clip.right <= clip.left || clip.bottom <= clip.top)
                    continue;
                list->RSSetScissorRects(1, &clip);
                scissored = true;
            } else if (scissored) {
                list->RSSetScissorRects(1, &whole);
                scissored = false;
            }
            std::vector<SrvRequest> srvs;
            Pipeline pipeline = Pipeline::LayerRgba;
            ID3D12Resource *texture = pass.resource(draw.picture.texture);
            switch (draw.picture.layout) {
            case PixelLayout::Nv12:
                pipeline = Pipeline::LayerNv12;
                srvs = {{texture, DXGI_FORMAT_R8_UNORM, 0}, {texture, DXGI_FORMAT_R8G8_UNORM, 1}};
                break;
            case PixelLayout::Rgbx:
                pipeline = Pipeline::LayerRgbx;
                srvs = {{texture, draw.picture.format, 0}, {texture, draw.picture.format, 0}};
                break;
            case PixelLayout::RgbaPremultiplied:
                pipeline = Pipeline::LayerRgbaPremultiplied;
                srvs = {{texture, draw.picture.format, 0}, {texture, draw.picture.format, 0}};
                break;
            case PixelLayout::ScRgb:
                pipeline = Pipeline::LayerScRgb;
                srvs = {{texture, draw.picture.format, 0}, {texture, draw.picture.format, 0}};
                break;
            case PixelLayout::Rgba:
                srvs = {{texture, draw.picture.format, 0}, {texture, draw.picture.format, 0}};
                break;
            case PixelLayout::Linear:
                pipeline = Pipeline::LayerLinear;
                srvs = {{texture, draw.picture.format, 0}, {texture, draw.picture.format, 0}};
                break;
            }
            list->SetPipelineState(pipelines.get(pipeline, draw.blend));
            list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter, pass.srvTable(srvs));
            list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter,
                                                sizeof(DrawConstants) / 4, &draw.constants, 0);
            list->DrawInstanced(4, 1, 0, 0);
            if (draw.blend == LayerBlend::Subtract) {
                /* The same quad again, taking what went below black back to it. */
                list->SetPipelineState(pipelines.get(Pipeline::BlendFloor));
                list->DrawInstanced(4, 1, 0, 0);
            }
        }
    });
    builder.write(target, clear, {0.0f, 0.0f, 0.0f, clearAlpha});
    for (const Draw &draw : draws)
        builder.read(draw.picture.texture);
}

/* The layers of a group on a transparent picture of their own (their alpha
 * adds up, colour premultiplied), back to straight alpha, filtered, and ready
 * to be drawn over the rest of the scene. */
Compositor::Draw Compositor::groupDraw(SourceFrameContext &frame, std::vector<Draw> draws,
                                       const std::vector<VideoFilter> &filters, std::uint32_t width,
                                       std::uint32_t height, bool toneMapHdr, const std::string &name)
{
    const CompositorPipelines &pipelines = frame.pipelines;
    RGTextureDesc desc{width, height, kCanvasFormat};
    desc.clear = {0, 0, 0, 0};
    const RGHandle layers = frame.graph.createTexture(desc, name + " layers");
    drawPass(frame, name, std::move(draws), layers, true, 0.0f);

    const RGHandle straight = frame.graph.createTexture(desc, name + " straight");
    DrawConstants k = full_target();
    frame.graph.addPass(name + " straight", [layers, straight, k, &pipelines](PassContext &pass) {
        ID3D12GraphicsCommandList *list = pass.list();
        bind_target(pass, straight, pipelines);
        list->SetPipelineState(pipelines.get(Pipeline::Unpremultiply));
        ID3D12Resource *source = pass.resource(layers);
        const DXGI_FORMAT format = pass.desc(layers).format;
        list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                             pass.srvTable({{source, format, 0}, {source, format, 0}}));
        list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter, sizeof(DrawConstants) / 4, &k, 0);
        list->DrawInstanced(4, 1, 0, 0);
    }).read(layers).write(straight);

    SourcePicture composed;
    composed.texture = straight;
    composed.layout = PixelLayout::Linear;
    composed.format = kCanvasFormat;
    composed.width = width;
    composed.height = height;
    const SourcePicture filtered = applyFilters(frame, composed, filters, toneMapHdr, name);
    return {filtered, layer_constants({width, height, 0}, LayerTransform{0, 0, float(width), float(height)}, filtered,
                                      toneMapHdr)};
}

const SourcePicture *Compositor::scenePicture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources,
                                              bool toneMapHdr, std::uint32_t width, std::uint32_t height)
{
    const auto key = std::tuple{id, toneMapHdr, width, height};
    auto found = m_scenePictures.find(key);
    if (found == m_scenePictures.end()) {
        std::optional<SourcePicture> result;
        Source *source = sources(id);
        auto *scene = source && source->kind() == SourceKind::Scene ? static_cast<SceneSource *>(source) : nullptr;
        const Scene *shown = scene && m_state ? m_state->find(scene->scene()) : nullptr;
        const Canvas canvas = m_state ? m_state->canvas : Canvas{};
        if (shown && !m_building.count(shown->id) && canvas.width && canvas.height && width && height) {
            scene->setPictureSize(canvas.width, canvas.height);
            m_building.insert(shown->id);
            std::vector<Draw> draws =
                sceneDraws(frame, *m_state, *shown, kMainCanvas, width, height, sources, toneMapHdr, 1.0f);
            m_building.erase(shown->id);
            result = groupDraw(frame, std::move(draws), shown->filters, width, height, toneMapHdr,
                               "Scene source " + shown->name)
                         .picture;
            /* Laid out (fit, crop) as a picture of the canvas, whatever the
             * size of its texture: it is sampled by its uv. */
            result->width = canvas.width;
            result->height = canvas.height;
        }
        found = m_scenePictures.emplace(key, result).first;
    }
    return found->second ? &*found->second : nullptr;
}

void Compositor::buildCanvas(SourceFrameContext &frame, const RenderState &state, CanvasId canvas,
                             const Targets &targets, std::uint32_t width, std::uint32_t height,
                             const SourceLookup &sources, bool toneMapHdr, bool keys)
{
    const RGTextureDesc desc{width, height, kCanvasFormat};
    const CompositorPipelines &pipelines = frame.pipelines;

    const double progress = state.transitionProgress(frame.timeSeconds);
    const bool moving = progress < 1.0;
    const ActiveTransition &t = state.transition;

    /* The keyer's layers over (or under) the Transitions layer, bottom first.
     * `side`: -1 the scene that leaves, 1 the one that comes, 0 neither. A key
     * under the layer that went on or off with the scene change is shown on
     * its own side of the transition only. */
    const auto drawKeys = [&](RGHandle target, bool over, int side) {
        if (!keys)
            return;
        std::vector<Draw> keyed;
        for (const DownstreamKey &key : state.keys) {
            if (key.overTransition != over)
                continue;
            float level = key.level(frame.timeSeconds);
            if (side && key.seconds > 0.0 && key.start >= t.startSeconds - 0.001)
                level = side < 0 ? key.from : key.to;
            if (level <= 0.0f)
                continue;
            const Canvas targetSize{width, height, 0};
            const ItemTransition &item = key.transition;
            /* As the sources' show and hide transitions: Fade evenly, Slide
             * and Swipe eased in and out. A cut's level is only ever 0 or 1. */
            const bool travels =
                level < 1.0f &&
                (item.kind == ItemTransition::Kind::Slide || item.kind == ItemTransition::Kind::Swipe);
            if (key.scene) {
                if (const Scene *scene = state.find(key.scene)) {
                    std::vector<Draw> inner = sceneDraws(frame, state, *scene, canvas, width, height, sources,
                                                         toneMapHdr, travels ? 1.0f : level);
                    if (travels) {
                        /* The scene as one picture, which moves or is uncovered. */
                        Draw whole = groupDraw(frame, std::move(inner), {}, width, height, toneMapHdr,
                                               "Keyed scene " + scene->name);
                        LayerTransform transform{0, 0, float(width), float(height)};
                        apply_item_transition(item, cubic_ease_in_out(level), targetSize, whole.picture, transform);
                        whole.constants = layer_constants(targetSize, transform, whole.picture, toneMapHdr);
                        keyed.push_back(std::move(whole));
                    } else {
                        for (Draw &draw : inner)
                            keyed.push_back(std::move(draw));
                    }
                }
            } else if (const SourcePicture *pic = shown(frame, key.source, sources, toneMapHdr)) {
                LayerTransform transform = fit_to_canvas(targetSize, pic->width, pic->height);
                if (travels)
                    apply_item_transition(item, cubic_ease_in_out(level), targetSize, *pic, transform);
                else
                    transform.opacity = level;
                keyed.push_back({*pic, layer_constants(targetSize, transform, *pic, toneMapHdr)});
            }
        }
        if (!keyed.empty())
            drawPass(frame, "Downstream keyer", std::move(keyed), target, false);
    };

    /* One pass from two pictures: the transition shader's shapes; `luma`:
     * a luma wipe's image (tex2). */
    const auto mixPass = [&](const char *name, RGHandle from, RGHandle to, RGHandle target, DrawConstants k,
                             ID3D12Resource *luma = nullptr, RGHandle matte = {}) {
        frame.graph.addPass(name, [from, to, target, k, luma, matte, &pipelines](PassContext &pass) {
            ID3D12GraphicsCommandList *list = pass.list();
            bind_target(pass, target, pipelines);
            list->SetPipelineState(pipelines.get(Pipeline::Crossfade));
            std::vector<SrvRequest> srvs{pass.srv(from), pass.srv(to)};
            if (luma)
                srvs.push_back({luma, DXGI_FORMAT_R8_UNORM, 0});
            else if (matte.valid())
                srvs.push_back(pass.srv(matte));
            list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter, pass.srvTable(srvs));
            list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter,
                                                sizeof(DrawConstants) / 4, &k, 0);
            list->DrawInstanced(4, 1, 0, 0);
        }).read(from).read(to).read(matte).write(target);
    };

    /* Fading to black covers everything, so it is made last. */
    const float black = keys ? state.black(frame.timeSeconds) : 0.0f;
    const RGHandle program = black > 0.0f ? frame.graph.createTexture(desc, "Before black") : targets.program;

    if (moving && t.kind != TransitionKind::Stinger) {
        const RGHandle from = frame.graph.createTexture(desc, "Transition from");
        const RGHandle to = frame.graph.createTexture(desc, "Transition to");
        renderScene(frame, state, state.find(t.from), canvas, from, width, height, sources, toneMapHdr);
        drawKeys(from, false, -1);
        renderScene(frame, state, state.find(state.program), canvas, to, width, height, sources, toneMapHdr);
        drawKeys(to, false, 1);
        /* A luma wipe of OBS's draws by its image; the older patterns by formula. */
        ID3D12Resource *luma = t.kind == TransitionKind::LumaWipe ? lumaWipe(frame, t.pattern) : nullptr;
        DrawConstants k = full_target();
        k.params[0] = float(t.color);
        k.params[1] = t.colorPoint;
        k.params[2] = transition_picture(t.kind, progress);
        k.params[3] = float(t.kind);
        k.color[0] = t.kind == TransitionKind::LumaWipe ? (luma ? -1.0f : float(t.pattern)) : float(t.direction);
        /* Luma Wipe: its softness. Fade and Fade to Color: mixed as OBS does
         * for an SDR (sRGB) canvas, in sRGB values; in linear light for HDR. */
        k.color[1] = t.kind == TransitionKind::LumaWipe ? t.softness : (toneMapHdr ? 1.0f : 0.0f);
        k.color[2] = t.kind == TransitionKind::LumaWipe ? (t.invert ? 1.0f : 0.0f) : (t.swipeIn ? 1.0f : 0.0f);
        k.color[3] = float(width) / float(height);
        mixPass("Transition", from, to, program, k, luma);
    } else if (moving) {
        /* A stinger, as OBS's: its video stretched over the canvas. With a
         * track matte, the part of the video the layout says (or all of it). */
        const SourcePicture *pic = shown(frame, t.media, sources, toneMapHdr);
        const Canvas targetSize{width, height, 0};
        using Matte = ActiveTransition::Matte;
        const auto part = [&](const SourcePicture &p, bool matte) {
            LayerTransform l{0, 0, float(width), float(height)};
            const float halfW = float(p.width) * 0.5f, halfH = float(p.height) * 0.5f;
            if (t.matte == Matte::Horizontal)
                (matte ? l.cropLeft : l.cropRight) = halfW;
            else if (t.matte == Matte::Vertical)
                (matte ? l.cropTop : l.cropBottom) = halfH;
            return l;
        };
        if (t.matte != Matte::None && pic) {
            /* The scenes mix by the matte's brightness (stinger_matte_transition.effect). */
            const RGHandle from = frame.graph.createTexture(desc, "Transition from");
            const RGHandle to = frame.graph.createTexture(desc, "Transition to");
            const RGHandle matte = frame.graph.createTexture(desc, "Track matte");
            renderScene(frame, state, state.find(t.from), canvas, from, width, height, sources, toneMapHdr);
            drawKeys(from, false, -1);
            renderScene(frame, state, state.find(state.program), canvas, to, width, height, sources, toneMapHdr);
            drawKeys(to, false, 1);
            std::vector<Draw> matteDraw;
            matteDraw.push_back({*pic, layer_constants(targetSize, part(*pic, true), *pic, toneMapHdr)});
            drawPass(frame, "Track matte", std::move(matteDraw), matte, true);
            DrawConstants k = full_target();
            k.params[3] = float(TransitionKind::Stinger);
            k.color[1] = toneMapHdr ? 1.0f : 0.0f;
            k.color[2] = t.invertMatte ? 1.0f : 0.0f;
            mixPass("Track matte transition", from, to, program, k, nullptr, matte);
        } else {
            /* The old scene until its point, the new one after; with a matte
             * whose video has no picture yet, likewise. */
            const bool past = progress >= t.point;
            renderScene(frame, state, state.find(past ? state.program : t.from), canvas, program, width, height,
                        sources, toneMapHdr);
            drawKeys(program, false, past ? 1 : -1);
        }
        if (pic && t.matte != Matte::Mask && progress < t.videoEnd) {
            /* The video over it, on the Transitions layer. */
            std::vector<Draw> draw;
            draw.push_back({*pic, layer_constants(targetSize, part(*pic, false), *pic, toneMapHdr)});
            drawPass(frame, "Stinger", std::move(draw), program, false);
        }
    } else {
        renderScene(frame, state, state.find(state.program), canvas, program, width, height, sources, toneMapHdr);
        drawKeys(program, false, 0);
    }
    drawKeys(program, true, 0);

    if (black > 0.0f) {
        DrawConstants k = full_target();
        k.params[2] = black;
        k.params[3] = float(TransitionKind::FadeColor);
        k.color[2] = 1.0f; /* evenly to the colour (black), not through it */
        mixPass("Fade to black", program, program, targets.program, k);
    }

    if (targets.preview.valid())
        renderScene(frame, state, state.find(state.preview), canvas, targets.preview, width, height, sources,
                    toneMapHdr);
}

void Compositor::buildSource(SourceFrameContext &frame, SourceId source, RGHandle target, std::uint32_t width,
                             std::uint32_t height, const SourceLookup &sources, bool toneMapHdr, float clearAlpha)
{
    std::vector<Draw> draws;
    if (const SourcePicture *pic = shown(frame, source, sources, toneMapHdr)) {
        const Canvas targetSize{width, height, 0};
        draws.push_back({*pic, layer_constants(targetSize, fit_to_canvas(targetSize, pic->width, pic->height), *pic,
                                                       toneMapHdr)});
    }
    drawPass(frame, "Source " + std::to_string(source), std::move(draws), target, true, clearAlpha);
}

} // namespace flux::broadcaster::engine
