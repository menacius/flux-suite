#include "compositor.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace flux::broadcaster::engine {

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

const SourcePicture *Compositor::picture(SourceFrameContext &frame, SourceId id, const SourceLookup &sources)
{
    auto found = m_pictures.find(id);
    if (found == m_pictures.end()) {
        std::optional<SourcePicture> result;
        if (Source *source = sources(id)) {
            SourcePicture picture;
            if (source->addToGraph(frame, picture))
                result = picture;
        }
        found = m_pictures.emplace(id, result).first;
    }
    return found->second ? &*found->second : nullptr;
}

struct Compositor::Draw {
    SourcePicture picture;
    DrawConstants constants;
};

void Compositor::beginFrame()
{
    m_pictures.clear();
}

void Compositor::renderScene(SourceFrameContext &frame, const RenderState &state, const Scene *scene,
                             CanvasId canvasId, RGHandle target, std::uint32_t width, std::uint32_t height,
                             const SourceLookup &sources, bool toneMapHdr)
{
    std::vector<Draw> draws;
    if (scene) {
        const Canvas canvas = state.canvasSize(canvasId);
        bool own = false;
        const std::vector<Layer> &layers = scene->layersFor(canvasId, &own);
        /* Layers are laid out on `layout`; a canvas without its own layout
         * shows the main one scaled to cover it. Then into the target. */
        const Canvas layout = own ? canvas : state.canvas;
        const Placement toCanvas = own ? Placement{} : cover(state.canvas, canvas);
        const Canvas targetSize{width, height, canvas.fps};
        const Placement total = then(toCanvas, contain(canvas, targetSize));
        for (auto layer = layers.rbegin(); layer != layers.rend(); ++layer) {
            if (!layer->visible || layer->transform.opacity <= 0.0f)
                continue;
            const SourcePicture *pic = picture(frame, layer->source, sources);
            if (!pic)
                continue;
            LayerTransform transform = layer->transform;
            if (transform.fit)
                transform = fit_to_canvas(layout, pic->width, pic->height, transform);
            draws.push_back({*pic, layer_constants(targetSize, place(transform, total), *pic, toneMapHdr)});
        }
    }
    drawPass(frame, scene ? "Scene " + scene->name : "Empty scene", std::move(draws), target);
}

void Compositor::buildScene(SourceFrameContext &frame, const RenderState &state, SceneId scene, CanvasId canvas,
                            RGHandle target, std::uint32_t width, std::uint32_t height,
                            const SourceLookup &sources, bool toneMapHdr)
{
    renderScene(frame, state, state.find(scene), canvas, target, width, height, sources, toneMapHdr);
}

void Compositor::drawPass(SourceFrameContext &frame, const std::string &name, std::vector<Draw> draws,
                          RGHandle target)
{
    const CompositorPipelines &pipelines = frame.pipelines;
    auto builder = frame.graph.addPass(name, [draws, target, &pipelines](PassContext &pass) {
        if (draws.empty())
            return;
        ID3D12GraphicsCommandList *list = pass.list();
        bind_target(pass, target, pipelines);
        for (const Draw &draw : draws) {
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
            }
            list->SetPipelineState(pipelines.get(pipeline));
            list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter, pass.srvTable(srvs));
            list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter,
                                                sizeof(DrawConstants) / 4, &draw.constants, 0);
            list->DrawInstanced(4, 1, 0, 0);
        }
    });
    builder.write(target, true, {0.0f, 0.0f, 0.0f, 1.0f});
    for (const Draw &draw : draws)
        builder.read(draw.picture.texture);
}

void Compositor::buildCanvas(SourceFrameContext &frame, const RenderState &state, CanvasId canvas,
                             const Targets &targets, std::uint32_t width, std::uint32_t height,
                             const SourceLookup &sources, bool toneMapHdr)
{
    const RGTextureDesc desc{width, height, kCanvasFormat};
    const CompositorPipelines &pipelines = frame.pipelines;

    double progress = 1.0;
    if (state.transitionActive && state.transition.durationSeconds > 0.0)
        progress = (frame.timeSeconds - state.transition.startSeconds) / state.transition.durationSeconds;

    if (progress < 1.0) {
        const RGHandle from = frame.graph.createTexture(desc, "Transition from");
        const RGHandle to = frame.graph.createTexture(desc, "Transition to");
        renderScene(frame, state, state.find(state.transition.from), canvas, from, width, height, sources,
                    toneMapHdr);
        renderScene(frame, state, state.find(state.program), canvas, to, width, height, sources, toneMapHdr);
        /* Smoothstep easing. */
        const float t = float(std::clamp(progress, 0.0, 1.0));
        const float mix = t * t * (3.0f - 2.0f * t);
        const RGHandle program = targets.program;
        frame.graph.addPass("Crossfade", [from, to, program, mix, &pipelines](PassContext &pass) {
            ID3D12GraphicsCommandList *list = pass.list();
            bind_target(pass, program, pipelines);
            list->SetPipelineState(pipelines.get(Pipeline::Crossfade));
            list->SetGraphicsRootDescriptorTable(CompositorPipelines::kTextureTableParameter,
                                                 pass.srvTable({pass.srv(from), pass.srv(to)}));
            DrawConstants k = full_target();
            k.params[2] = mix;
            list->SetGraphicsRoot32BitConstants(CompositorPipelines::kConstantsParameter,
                                                sizeof(DrawConstants) / 4, &k, 0);
            list->DrawInstanced(4, 1, 0, 0);
        }).read(from).read(to).write(program);
    } else {
        renderScene(frame, state, state.find(state.program), canvas, targets.program, width, height, sources,
                    toneMapHdr);
    }

    if (targets.preview.valid())
        renderScene(frame, state, state.find(state.preview), canvas, targets.preview, width, height, sources,
                    toneMapHdr);
}

void Compositor::buildSource(SourceFrameContext &frame, SourceId source, RGHandle target, std::uint32_t width,
                             std::uint32_t height, const SourceLookup &sources, bool toneMapHdr)
{
    std::vector<Draw> draws;
    if (const SourcePicture *pic = picture(frame, source, sources)) {
        const Canvas targetSize{width, height, 0};
        draws.push_back({*pic, layer_constants(targetSize, fit_to_canvas(targetSize, pic->width, pic->height), *pic,
                                                       toneMapHdr)});
    }
    drawPass(frame, "Source " + std::to_string(source), std::move(draws), target);
}

} // namespace flux::broadcaster::engine
