#include "monitor-item.h"

#include "editor.h"

#include <QFile>
#include <QQuickWindow>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <rhi/qshader.h>

#include <deque>

namespace flux::vision {

namespace {

QShader load_shader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Flux Vision: missing shader %s", qPrintable(path));
    return QShader::fromSerialized(file.readAll());
}

/* The pictures are the engine's textures on its own device, which is Qt's
 * too; Qt keeps its own queue, and fences on the GPU keep the two apart. */
class MonitorRenderer : public QQuickRhiItemRenderer {
public:
    ~MonitorRenderer() override { QObject::disconnect(m_ends); }

    void initialize(QRhiCommandBuffer *) override
    {
        QRhi *rhi = this->rhi();
        if (!m_checked) {
            m_checked = true;
            Editor *editor = Editor::instance();
            if (editor && rhi->backend() == QRhi::D3D12) {
                const auto *handles = static_cast<const QRhiD3D12NativeHandles *>(rhi->nativeHandles());
                if (handles && handles->dev == editor->player().context().device())
                    m_queue = static_cast<ID3D12CommandQueue *>(handles->commandQueue);
            }
            if (!m_queue)
                qWarning("Flux Vision: the interface is not on the renderer's D3D12 device; monitors stay black");
        }
        if (!m_uniforms) {
            m_uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
            m_uniforms->create();
            m_sampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                            QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            m_sampler->create();
        }
        if (m_pipeline && m_format && m_format->isCompatible(renderTarget()->renderPassDescriptor()))
            return;
        m_layout.reset(rhi->newShaderResourceBindings());
        m_layout->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_uniforms.get()),
                               QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, nullptr,
                                                                         m_sampler.get())});
        m_layout->create();
        m_pipeline.reset(rhi->newGraphicsPipeline());
        m_pipeline->setShaderStages({{QRhiShaderStage::Vertex, load_shader(QStringLiteral(":/shaders/monitor.vert.qsb"))},
                                     {QRhiShaderStage::Fragment, load_shader(QStringLiteral(":/shaders/monitor.frag.qsb"))}});
        m_pipeline->setVertexInputLayout({});
        m_pipeline->setShaderResourceBindings(m_layout.get());
        m_format.reset(renderTarget()->renderPassDescriptor()->newCompatibleRenderPassDescriptor());
        m_pipeline->setRenderPassDescriptor(m_format.get());
        m_pipeline->create();
    }

    void synchronize(QQuickRhiItem *item) override
    {
        const auto *monitor = static_cast<MonitorItem *>(item);
        if (const auto show = Player::Monitor(monitor->show()); show != m_show) {
            m_show = show;
            m_generation = 0;
        }
        if (m_queue && monitor->window() && m_window != monitor->window()) {
            QObject::disconnect(m_ends);
            m_window = monitor->window();
            m_ends = QObject::connect(m_window, &QQuickWindow::afterFrameEnd, monitor, [queue = m_queue, show = m_show] {
                if (Editor *editor = Editor::instance())
                    editor->player().endReads(show, queue);
            }, Qt::DirectConnection);
        }
    }

    void render(QRhiCommandBuffer *cb) override
    {
        QRhi *rhi = this->rhi();
        const QSize size = renderTarget()->pixelSize();
        QRhiShaderResourceBindings *srb = nullptr;
        ++m_frame;
        while (!m_old.empty() && m_frame - m_old.front().first > 8)
            m_old.pop_front();
        if (Editor *editor = Editor::instance(); editor && m_queue) {
            const Player::Picture picture = editor->player().acquire(m_show);
            if (picture.slot >= 0) {
                if (picture.generation != m_generation)
                    wrap(rhi, editor->player(), picture);
                Slot &slot = m_slots[std::size_t(picture.slot)];
                if (slot.wrapped) {
                    m_queue->Wait(editor->player().context().frameFence(), picture.fence);
                    slot.wrapped->setNativeLayout(int(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
                    srb = slot.srb.get();
                }
            }
        }
        QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
        const float yUp = rhi->isYUpInNDC() ? 1.0f : 0.0f;
        updates->updateDynamicBuffer(m_uniforms.get(), 0, sizeof(float), &yUp);
        cb->beginPass(renderTarget(), Qt::transparent, {1.0f, 0}, updates);
        if (srb) {
            cb->setGraphicsPipeline(m_pipeline.get());
            cb->setViewport(QRhiViewport(0, 0, float(size.width()), float(size.height())));
            cb->setShaderResources(srb);
            cb->draw(3);
        }
        cb->endPass();
    }

private:
    struct Slot {
        broadcaster::engine::ComPtr<ID3D12Resource> texture;
        std::unique_ptr<QRhiTexture> wrapped;
        std::unique_ptr<QRhiShaderResourceBindings> srb;
    };
    using Slots = std::array<Slot, Player::kSlots>;

    void wrap(QRhi *rhi, Player &player, const Player::Picture &picture)
    {
        /* Frames on their way may still use the ones before. */
        m_old.emplace_back(m_frame, std::move(m_slots));
        m_slots = {};
        std::uint64_t generation = 0;
        const auto textures = player.textures(m_show, &generation);
        if (generation != picture.generation)
            return; /* changed again: the next frame has it */
        m_generation = generation;
        for (std::size_t i = 0; i < textures.size(); ++i) {
            Slot &slot = m_slots[i];
            if (!textures[i])
                continue;
            slot.texture = textures[i];
            slot.wrapped.reset(rhi->newTexture(QRhiTexture::RGBA8, QSize(picture.width, picture.height)));
            if (!slot.wrapped->createFrom({quint64(textures[i].Get()), int(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)})) {
                slot.wrapped.reset();
                continue;
            }
            slot.srb.reset(rhi->newShaderResourceBindings());
            slot.srb->setBindings({QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_uniforms.get()),
                                   QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                                             slot.wrapped.get(), m_sampler.get())});
            slot.srb->create();
        }
    }

    bool m_checked = false;
    QQuickWindow *m_window = nullptr;
    QMetaObject::Connection m_ends;
    ID3D12CommandQueue *m_queue = nullptr;
    Player::Monitor m_show = Player::Program;
    std::uint64_t m_generation = 0, m_frame = 0;
    std::unique_ptr<QRhiBuffer> m_uniforms;
    std::unique_ptr<QRhiSampler> m_sampler;
    std::unique_ptr<QRhiShaderResourceBindings> m_layout;
    std::unique_ptr<QRhiGraphicsPipeline> m_pipeline;
    std::unique_ptr<QRhiRenderPassDescriptor> m_format;
    std::deque<std::pair<std::uint64_t, Slots>> m_old;
    Slots m_slots;
};

} // namespace

MonitorItem::MonitorItem(QQuickItem *parent) : QQuickRhiItem(parent)
{
    connect(&Editor::instance()->player(), &Player::shown, this, [this](int monitor) {
        if (monitor == m_show)
            update();
    }, Qt::QueuedConnection);
}

void MonitorItem::setShow(Show show)
{
    if (m_show == show)
        return;
    m_show = show;
    emit showChanged();
    update();
}

QQuickRhiItemRenderer *MonitorItem::createRenderer() { return new MonitorRenderer; }

} // namespace flux::vision
