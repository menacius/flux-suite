#include "transitions.h"

#include "transition-shaders.h"

#include "engine/luma-wipes.h"
#include "engine/sources/image-source.h"
#include "engine/wipe-patterns.h"

#include <QCoreApplication>
#include <QFile>

#include <d3dcompiler.h>

#include <algorithm>

using namespace flux::broadcaster::engine;

namespace flux::vision {

namespace {

struct Names {
    Q_DECLARE_TR_FUNCTIONS(Transitions)
};

TransitionParam number(const char *key, const QString &label, double min, double max, double value,
                       const QString &unit = QStringLiteral("%"))
{
    return {QString::fromLatin1(key), label, QStringLiteral("number"), min, max, 1, value, unit, {}};
}
TransitionParam choice(const char *key, const QString &label, const QStringList &options, double value = 0)
{
    return {QString::fromLatin1(key), label, QStringLiteral("choice"), 0, double(options.size() - 1), 1, value, {}, options};
}
TransitionParam color(const QString &label, int value)
{
    return {QStringLiteral("color"), label, QStringLiteral("color"), 0, 0xffffff, 1, double(value), {}, {}};
}
TransitionParam toggle(const char *key, const QString &label)
{
    return {QString::fromLatin1(key), label, QStringLiteral("toggle"), 0, 1, 1, 0, {}, {}};
}

/* The patterns with an image, in the order of the choice. */
const std::vector<int> &image_patterns()
{
    static const std::vector<int> list = [] {
        std::vector<int> found;
        for (int i = 0; i < kWipePatternCount; ++i)
            if (wipe_pattern_image(i))
                found.push_back(i);
        return found;
    }();
    return list;
}

QList<TransitionKind> built_in()
{
    /* Where lupdate files the texts that are given to a function called "tr". */
    const auto tr = [](const char *text) { return QCoreApplication::translate("flux::vision", text); };
    const QStringList ways{tr("To the right"), tr("To the left"), tr("Down"), tr("Up")};
    const QStringList sides{tr("To the left"), tr("To the right")};
    const TransitionParam way = choice("direction", tr("Direction"), ways);
    const TransitionParam soft = number("softness", tr("Softness"), 0, 100, 4);
    const QString mixes = tr("Dissolves"), wipes = tr("Wipes"), slides = tr("Slides"), zooms = tr("Zoom and motion"),
                  depth = tr("3D"), looks = tr("Stylised");
    QStringList patterns;
    for (const int index : image_patterns()) {
        QString name = QString::fromLatin1(kWipePatterns[index]);
        name.replace(QLatin1Char('_'), QLatin1Char(' '));
        name[0] = name[0].toUpper();
        patterns << name;
    }
    return {
        {"dissolve", tr("Cross dissolve"), mixes, {}, {}},
        {"film_dissolve", tr("Film dissolve"), mixes, {}, {}},
        {"additive_dissolve", tr("Additive dissolve"), mixes, {}, {}},
        {"dip", tr("Dip to colour"), mixes, {color(tr("Colour"), 0x000000)}, {}},
        {"blur_dissolve", tr("Blur dissolve"), mixes, {number("amount", tr("Blur"), 0, 30, 8)}, {}},
        {"wipe", tr("Wipe"), wipes, {way, soft}, {}},
        {"angle_wipe", tr("Angled wipe"), wipes, {number("angle", tr("Angle"), 0, 360, 30, QStringLiteral("°")), soft}, {}},
        {"barn_doors", tr("Barn doors"), wipes,
         {choice("axis", tr("Axis"), {tr("Horizontal"), tr("Vertical")}), soft, toggle("inward", tr("From the edges"))}, {}},
        {"iris", tr("Iris"), wipes,
         {choice("shape", tr("Shape"), {tr("Circle"), tr("Diamond"), tr("Box"), tr("Star")}), soft,
          toggle("inward", tr("From the edges"))}, {}},
        {"clock_wipe", tr("Clock wipe"), wipes, {toggle("back", tr("Anticlockwise")), soft}, {}},
        {"blinds", tr("Venetian blinds"), wipes,
         {choice("axis", tr("Axis"), {tr("Horizontal"), tr("Vertical")}), number("count", tr("Slats"), 2, 60, 12, {}), soft}, {}},
        {"checker", tr("Checkerboard"), wipes, {number("count", tr("Squares"), 2, 60, 12, {}), soft}, {}},
        {"random_blocks", tr("Random blocks"), wipes, {number("count", tr("Blocks"), 2, 120, 32, {}), soft}, {}},
        {"luma_wipe", tr("Pattern wipe"), wipes,
         {choice("pattern", tr("Pattern"), patterns), soft, toggle("invert", tr("Invert"))}, {}},
        {"push", tr("Push"), slides, {way}, {}},
        {"cover", tr("Slide over"), slides, {way}, {}},
        {"reveal", tr("Slide away"), slides, {way}, {}},
        {"split", tr("Split"), slides, {choice("axis", tr("Axis"), {tr("Horizontal"), tr("Vertical")})}, {}},
        {"zoom", tr("Cross zoom"), zooms,
         {number("amount", tr("Amount"), 10, 300, 100), choice("way", tr("Direction"), {tr("In"), tr("Out")})}, {}},
        {"zoom_blur", tr("Zoom blur"), zooms, {number("amount", tr("Amount"), 10, 200, 80)}, {}},
        {"whip", tr("Whip pan"), zooms, {way, number("blur", tr("Blur"), 0, 100, 50)}, {}},
        {"spin", tr("Spin"), zooms, {number("angle", tr("Angle"), -360, 360, 180, QStringLiteral("°"))}, {}},
        {"cube", tr("Cube"), depth, {choice("direction", tr("Direction"), sides), color(tr("Background"), 0x000000)}, {}},
        {"flip", tr("Flip over"), depth, {choice("direction", tr("Direction"), sides), color(tr("Background"), 0x000000)}, {}},
        {"page_turn", tr("Page turn"), depth, {choice("corner", tr("Corner"), {tr("Bottom right"), tr("Top right")})}, {}},
        {"glitch", tr("Glitch"), looks, {number("amount", tr("Amount"), 10, 100, 70)}, {}},
        {"light_leak", tr("Light leak"), looks, {color(tr("Colour"), 0xff8a3c), number("amount", tr("Amount"), 10, 200, 100)}, {}},
        {"ripple", tr("Ripple"), looks, {number("amount", tr("Amount"), 10, 200, 100)}, {}},
    };
}

QList<TransitionKind> &kinds()
{
    static QList<TransitionKind> list = built_in();
    return list;
}

/* Every pipeline's vertex shader: one triangle over the whole picture. */
constexpr const char *kEntry = R"hlsl(
struct Out { float4 position : SV_Position; float2 uv : TEXCOORD0; };
Out vs(uint id : SV_VertexID)
{
    Out o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.position = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
    return o;
}
float4 ps(Out i) : SV_Target
{
    float4 c = KIND(i.uv, progress);
    // Straight alpha, as every picture the compositor takes.
    return c.a > 1e-5 ? float4(max(c.rgb, 0.0) / c.a, saturate(c.a)) : 0;
}
)hlsl";

bool source_of(const TransitionKind &kind, QByteArray &text, QByteArray &entry, QString *error)
{
    text = kTransitionPrelude;
    if (kind.shader.isEmpty()) {
        text += kTransitionShaders1;
        text += kTransitionShaders2;
        entry = kind.id.toLatin1();
    } else {
        QFile file(kind.shader);
        if (!file.open(QIODevice::ReadOnly)) {
            if (error)
                *error = file.errorString();
            return false;
        }
        text += "\n#line 1 \"" + kind.id.toUtf8() + "\"\n" + file.readAll();
        entry = "transition";
    }
    text += "\n#define KIND " + entry + "\n" + kEntry;
    return true;
}

ComPtr<ID3DBlob> compile(const TransitionKind &kind, const char *entry, const char *target, QString *error)
{
    QByteArray text, name;
    if (!source_of(kind, text, name, error))
        return {};
    ComPtr<ID3DBlob> code, wrong;
    if (FAILED(D3DCompile(text.constData(), SIZE_T(text.size()), nullptr, nullptr, nullptr, entry, target,
                          D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &wrong))) {
        if (error && wrong)
            *error = QString::fromUtf8(static_cast<const char *>(wrong->GetBufferPointer())).trimmed();
        return {};
    }
    return code;
}

} // namespace

const QList<TransitionKind> &transition_kinds() { return kinds(); }

const TransitionKind *transition_kind(const QString &id)
{
    for (const TransitionKind &kind : std::as_const(kinds()))
        if (kind.id == id)
            return &kind;
    return nullptr;
}

bool add_transition_kind(const TransitionKind &kind, QString *error)
{
    if (kind.id.isEmpty() || transition_kind(kind.id) || kind.params.size() > 12) {
        if (error)
            *error = Names::tr("There is already a transition \"%1\".").arg(kind.id);
        return false;
    }
    if (!compile(kind, "ps", "ps_5_1", error))
        return false;
    kinds().append(kind);
    return true;
}

TransitionPipelines::TransitionPipelines(ID3D12Device *device) : m_device(device)
{
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, kSrvTableSize, 0, 0, 0};
    D3D12_ROOT_PARAMETER parameters[2]{};
    parameters[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[0].Constants = {0, 0, 20};
    parameters[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    parameters[1].DescriptorTable = {1, &range};
    parameters[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    const D3D12_ROOT_SIGNATURE_DESC desc{2, parameters, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> blob, wrong;
    throw_if_failed(D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &wrong),
                    "D3D12SerializeRootSignature");
    throw_if_failed(device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&m_root)),
                    "CreateRootSignature");
}

ID3D12PipelineState *TransitionPipelines::get(const QString &id)
{
    const auto found = m_pipelines.find(id);
    if (found != m_pipelines.end())
        return found->second.Get();
    ComPtr<ID3D12PipelineState> &pipeline = m_pipelines[id];
    const TransitionKind *kind = transition_kind(id);
    QString error;
    if (!kind)
        return nullptr;
    const ComPtr<ID3DBlob> vs = compile(*kind, "vs", "vs_5_1", &error), ps = compile(*kind, "ps", "ps_5_1", &error);
    if (!vs || !ps) {
        std::fprintf(stderr, "Transition %s: %s\n", qPrintable(id), qPrintable(error));
        return nullptr;
    }
    D3D12_GRAPHICS_PIPELINE_STATE_DESC desc{};
    desc.pRootSignature = m_root.Get();
    desc.VS = {vs->GetBufferPointer(), vs->GetBufferSize()};
    desc.PS = {ps->GetBufferPointer(), ps->GetBufferSize()};
    desc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    desc.SampleMask = UINT_MAX;
    desc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    desc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    desc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    desc.NumRenderTargets = 1;
    desc.RTVFormats[0] = kCanvasFormat;
    desc.SampleDesc.Count = 1;
    if (FAILED(m_device->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&pipeline))))
        pipeline.Reset();
    return pipeline.Get();
}

void TransitionSource::set(const QString &id, const QMap<QString, double> &values, SceneId from, SceneId to,
                           double progress, double seconds)
{
    /* One that is not there (a plugin gone) is a dissolve. */
    const TransitionKind *kind = transition_kind(id);
    if (!kind)
        kind = transition_kind(QStringLiteral("dissolve"));
    m_kind = kind->id;
    std::fill(std::begin(m_values), std::end(m_values), 0.0f);
    for (int i = 0; i < kind->params.size() && i < 12; ++i)
        m_values[i] = float(values.value(kind->params[i].key, kind->params[i].value));
    m_from = from;
    m_to = to;
    m_progress = std::clamp(progress, 0.0, 1.0);
    m_seconds = seconds;
}

std::vector<SceneId> TransitionSource::inputScenes() const
{
    std::vector<SceneId> scenes;
    if (m_from)
        scenes.push_back(m_from);
    if (m_to)
        scenes.push_back(m_to);
    return scenes;
}

bool TransitionSource::addToGraph(SourceFrameContext &frame, SourcePicture &picture)
{
    RGHandle from, to;
    RGTextureDesc desc;
    for (const SceneInput &input : m_inputs) {
        if (!input.texture.valid())
            continue;
        desc = input.desc;
        (input.scene == m_from ? from : to) = input.texture;
    }
    m_inputs.clear();
    ID3D12PipelineState *pipeline = m_pipelines->get(m_kind);
    if (!desc.width || !pipeline)
        return false;
    ID3D12Resource *luma = nullptr;
    if (m_kind == QLatin1String("luma_wipe")) {
        const std::vector<int> &patterns = image_patterns();
        const int pattern = patterns[std::size_t(std::clamp(int(m_values[0]), 0, int(patterns.size()) - 1))];
        if (pattern != m_pattern) {
            const LumaWipeImage *image = luma_wipe_image(pattern);
            if (!image)
                return false;
            std::vector<std::uint8_t> bgra(image->luma.size() * 4);
            for (std::size_t i = 0; i < image->luma.size(); ++i)
                std::fill_n(bgra.data() + i * 4, 4, image->luma[i]);
            /* The one before may still be drawn by the GPU: the frame after
             * next is soon enough, and a graph import would hold it. */
            if (m_luma)
                frame.context.waitForGpu();
            m_luma = upload_bgra_image(frame, bgra.data(), image->width, image->height);
            const auto barrier = transition_barrier(m_luma.Get(), D3D12_RESOURCE_STATE_COPY_DEST,
                                                    D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
            frame.list->ResourceBarrier(1, &barrier);
            m_pattern = pattern;
        }
        luma = m_luma.Get();
    }
    struct Constants {
        float progress, aspect, width, height, seconds, hasFrom, hasTo, unused;
        float values[12];
    } k{float(m_progress), float(desc.width) / float(desc.height), float(desc.width), float(desc.height),
        float(m_seconds), from.valid() ? 1.0f : 0.0f, to.valid() ? 1.0f : 0.0f, 0, {}};
    std::copy(std::begin(m_values), std::end(m_values), k.values);
    const RGHandle out = frame.graph.createTexture({desc.width, desc.height, kCanvasFormat, {0, 0, 0, 0}}, "Transition");
    auto pass = frame.graph.addPass("Transition", [=, root = m_pipelines->root()](PassContext &p) {
        ID3D12GraphicsCommandList *list = p.list();
        const D3D12_CPU_DESCRIPTOR_HANDLE rtv = p.rtv(out);
        const D3D12_VIEWPORT viewport{0, 0, k.width, k.height, 0, 1};
        const D3D12_RECT scissor{0, 0, LONG(k.width), LONG(k.height)};
        list->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
        list->RSSetViewports(1, &viewport);
        list->RSSetScissorRects(1, &scissor);
        list->SetGraphicsRootSignature(root);
        list->SetPipelineState(pipeline);
        const SrvRequest any = p.srv(from.valid() ? from : to);
        std::vector<SrvRequest> srvs{from.valid() ? p.srv(from) : any, to.valid() ? p.srv(to) : any, any};
        if (luma)
            srvs[2] = {luma, luma->GetDesc().Format, 0};
        list->SetGraphicsRootDescriptorTable(1, p.srvTable(srvs));
        list->SetGraphicsRoot32BitConstants(0, sizeof k / 4, &k, 0);
        list->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        list->DrawInstanced(3, 1, 0, 0);
    });
    if (from.valid())
        pass.read(from);
    if (to.valid())
        pass.read(to);
    pass.write(out);
    picture.texture = out;
    picture.layout = PixelLayout::Linear;
    picture.format = kCanvasFormat;
    picture.width = desc.width;
    picture.height = desc.height;
    setSize(desc.width, desc.height);
    return true;
}

} // namespace flux::vision
