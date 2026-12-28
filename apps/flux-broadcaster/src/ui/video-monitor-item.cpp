#include "video-monitor-item.h"

#include "engine-controller.h"
#include "../engine/late-frame-log.h"
#include "../engine/media/media-clock.h"

#include <QFile>
#include <QQuickWindow>
#include <QMetaObject>
#include <QPointer>
#include <rhi/qrhi.h>
#include <rhi/qrhi_platform.h>
#include <rhi/qshader.h>

#include <windows.h>

#include <array>
#include <atomic>
#include <memory>

using flux::broadcaster::engine::Engine;
using flux::broadcaster::engine::EngineOutput;

namespace {

QShader load_shader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Flux Broadcaster: missing shader %s", qPrintable(path));
    return QShader::fromSerialized(file.readAll());
}

} // namespace

class VideoMonitorRenderer : public QQuickRhiItemRenderer {
public:
    void initialize(QRhiCommandBuffer *) override
    {
        QRhi *rhi = this->rhi();
        Engine *engine = EngineController::engine();

        if (!m_checkedDevice) {
            m_checkedDevice = true;
            m_shared = false;
            if (engine && rhi->backend() == QRhi::D3D12) {
                const auto *handles = static_cast<const QRhiD3D12NativeHandles *>(rhi->nativeHandles());
                /* Same device is required (the textures are shared as is);
                 * Qt keeps its own queue, synchronised with fences below. */
                m_shared = handles && handles->dev == engine->context().device() && handles->commandQueue;
                if (m_shared)
                    m_queue = static_cast<ID3D12CommandQueue *>(handles->commandQueue);
            }
            if (!m_shared) {
                const auto *h = rhi->backend() == QRhi::D3D12
                                    ? static_cast<const QRhiD3D12NativeHandles *>(rhi->nativeHandles())
                                    : nullptr;
                qWarning("Flux Broadcaster: the interface is not on the engine's D3D12 device; monitors stay "
                         "black (backend %s, Qt device %p queue %p, engine device %p queue %p)",
                         rhi->backendName(), h ? h->dev : nullptr, h ? h->commandQueue : nullptr,
                         engine ? static_cast<void *>(engine->context().device()) : nullptr,
                         engine ? static_cast<void *>(engine->context().interfaceQueue()) : nullptr);
            }
        }

        if (!m_uniforms) {
            m_uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer, 16));
            m_uniforms->create();
            m_sampler.reset(rhi->newSampler(QRhiSampler::Linear, QRhiSampler::Linear, QRhiSampler::None,
                                            QRhiSampler::ClampToEdge, QRhiSampler::ClampToEdge));
            m_sampler->create();
        }

        if (m_pipeline && m_renderPassFormat &&
            m_renderPassFormat->isCompatible(renderTarget()->renderPassDescriptor()))
            return;

        /* A layout-only SRB: any slot's SRB is compatible with it. */
        m_layoutSrb.reset(rhi->newShaderResourceBindings());
        m_layoutSrb->setBindings({
            QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_uniforms.get()),
            QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage, nullptr,
                                                      m_sampler.get()),
        });
        m_layoutSrb->create();

        m_pipeline.reset(rhi->newGraphicsPipeline());
        m_pipeline->setShaderStages({
            {QRhiShaderStage::Vertex, load_shader(QStringLiteral(":/shaders/monitor.vert.qsb"))},
            {QRhiShaderStage::Fragment, load_shader(QStringLiteral(":/shaders/monitor.frag.qsb"))},
        });
        m_pipeline->setVertexInputLayout({});
        m_pipeline->setShaderResourceBindings(m_layoutSrb.get());
        m_renderPassFormat.reset(renderTarget()->renderPassDescriptor()->newCompatibleRenderPassDescriptor());
        m_pipeline->setRenderPassDescriptor(m_renderPassFormat.get());
        m_pipeline->create();
    }

    void synchronize(QQuickRhiItem *item) override
    {
        auto *monitor = static_cast<VideoMonitorItem *>(item);
        m_projector = monitor->projector();
        m_readProjector->store(m_projector);
        if (!m_frameEndConnected && monitor->window() && m_shared) {
            /* After Qt submits a frame, tell the engine which slots it read. */
            m_frameEndConnected = true;
            ID3D12CommandQueue *queue = m_queue;
            const auto projector = m_readProjector;
            QObject::connect(monitor->window(), &QQuickWindow::afterFrameEnd, monitor->window(), [queue, projector] {
                if (Engine *engine = EngineController::engine())
                    engine->completeInterfaceReads(projector->load(), queue);
            }, Qt::DirectConnection);
        }
        m_output = monitor->output() == VideoMonitorItem::Output::Program ? EngineOutput::Program
                                                                         : EngineOutput::Preview;
        if (m_reportGpuMs >= 0.0 || m_reportShared != m_shared) {
            /* synchronize() runs on the render thread; bindings must see the
             * values on the GUI thread. */
            QMetaObject::invokeMethod(monitor,
                                      [target = QPointer<VideoMonitorItem>(monitor), shared = m_shared,
                                       ms = m_reportGpuMs] {
                                          if (target)
                                              target->report(shared, ms);
                                      },
                                      Qt::QueuedConnection);
            m_reportShared = m_shared;
            m_reportGpuMs = -1.0;
        }
    }

    void render(QRhiCommandBuffer *cb) override
    {
        QRhi *rhi = this->rhi();
        const QSize size = renderTarget()->pixelSize();
        Engine *engine = EngineController::engine();

        QRhiShaderResourceBindings *srb = nullptr;
        if (m_shared && engine) {
            const Engine::OutputFrame frame = engine->latest(m_output, m_projector);
            /* The outputs and the projectors number their rings apart, so
             * the same generation can mean another ring: a texture of the one
             * wrapped before may be gone. */
            if (frame.generation != m_generation || m_wrappedOutput != m_output || m_wrappedProjector != m_projector)
                wrapRing(rhi, engine, frame);
            if (frame.slot >= 0 && m_slots[frame.slot].texture) {
                engine->beginInterfaceRead(frame.slot, m_projector);
                /* GPU-side: Qt's queue waits for the engine frame. */
                m_queue->Wait(engine->context().frameFence(), frame.fenceValue);
                /* The engine leaves every slot in PIXEL_SHADER_RESOURCE. */
                m_slots[frame.slot].texture->setNativeLayout(int(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE));
                srb = m_slots[frame.slot].srb.get();
                if (m_output == EngineOutput::Program && !m_projector)
                    noteShown(frame.serial);
            }
        }

        QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
        const float yUp = rhi->isYUpInNDC() ? 1.0f : 0.0f;
        updates->updateDynamicBuffer(m_uniforms.get(), 0, sizeof(float), &yUp);

        /* Transparent matches the clear value Qt creates the item texture with
         * (black triggers a slow-clear warning); the monitor frame behind is
         * black anyway. */
        cb->beginPass(renderTarget(), Qt::transparent, {1.0f, 0}, updates);
        if (srb) {
            cb->setGraphicsPipeline(m_pipeline.get());
            cb->setViewport(QRhiViewport(0, 0, float(size.width()), float(size.height())));
            cb->setShaderResources(srb);
            cb->draw(3);
        }
        cb->endPass();

        /* The next display frame draws the newest picture too, asked for
         * here, on the scene graph's thread: it then does not wait for the
         * interface thread, which a rearranged window keeps busy. It costs
         * the interface thread a wait for every frame, felt as slow hovering
         * and clicking: not while the mouse or keyboard is in use, and not in
         * projector windows, each of which would add its own wait. A hidden
         * window stops it; the window's FrameAnimation starts it again. */
        if (!m_projector && inputIdle())
            update();

        const double seconds = cb->lastCompletedGpuTime();
        if (seconds > 0.0)
            m_reportGpuMs = seconds * 1000.0;
    }

private:
    /* No mouse or keyboard input, in any program, for a second. */
    static bool inputIdle()
    {
        LASTINPUTINFO last{sizeof(LASTINPUTINFO), 0};
        return GetLastInputInfo(&last) && GetTickCount() - last.dwTime > 1000;
    }

    /* FLUX_BROADCASTER_MONITOR_LOG=file: a line whenever the program monitor
     * left out pictures of the engine or kept one for over 60 ms. */
    void noteShown(std::uint64_t serial)
    {
        static const QByteArray path = qgetenv("FLUX_BROADCASTER_MONITOR_LOG");
        if (path.isEmpty() || serial == m_shownSerial)
            return;
        static flux::broadcaster::engine::BackgroundLog log(path.toStdString());
        const double now = flux::broadcaster::media::now_seconds();
        const double held = now - m_shownAt;
        if (m_shownSerial && serial > m_shownSerial && (serial - m_shownSerial > 1 || held > 0.06)) {
            char line[96];
            std::snprintf(line, sizeof line, "%.3f\tleft out %llu\theld %.0f ms\n", now,
                          static_cast<unsigned long long>(serial - m_shownSerial - 1), held * 1000.0);
            log.add(line);
        }
        m_shownSerial = serial;
        m_shownAt = now;
    }

    std::uint64_t m_shownSerial = 0;
    double m_shownAt = 0;

    void wrapRing(QRhi *rhi, Engine *engine, const Engine::OutputFrame &frame)
    {
        m_generation = frame.generation;
        m_wrappedOutput = m_output;
        m_wrappedProjector = m_projector;
        for (int slot = 0; slot < Engine::kOutputSlots; ++slot) {
            Slot &s = m_slots[slot];
            s.srb.reset();
            s.texture.reset();
            void *native = engine->outputTexture(m_output, slot, m_projector);
            if (!native)
                continue;
            s.texture.reset(rhi->newTexture(QRhiTexture::RGBA8, QSize(int(frame.width), int(frame.height))));
            if (!s.texture->createFrom({quint64(native), int(D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)})) {
                s.texture.reset();
                continue;
            }
            s.srb.reset(rhi->newShaderResourceBindings());
            s.srb->setBindings({
                QRhiShaderResourceBinding::uniformBuffer(0, QRhiShaderResourceBinding::VertexStage, m_uniforms.get()),
                QRhiShaderResourceBinding::sampledTexture(1, QRhiShaderResourceBinding::FragmentStage,
                                                          s.texture.get(), m_sampler.get()),
            });
            s.srb->create();
        }
    }

    struct Slot {
        std::unique_ptr<QRhiTexture> texture;
        std::unique_ptr<QRhiShaderResourceBindings> srb;
    };

    std::unique_ptr<QRhiBuffer> m_uniforms;
    std::unique_ptr<QRhiSampler> m_sampler;
    std::unique_ptr<QRhiShaderResourceBindings> m_layoutSrb;
    std::unique_ptr<QRhiGraphicsPipeline> m_pipeline;
    std::unique_ptr<QRhiRenderPassDescriptor> m_renderPassFormat;
    std::array<Slot, Engine::kOutputSlots> m_slots;
    std::uint64_t m_generation = 0;
    EngineOutput m_output = EngineOutput::Program;
    EngineOutput m_wrappedOutput = EngineOutput::Program;
    int m_projector = 0;
    int m_wrappedProjector = 0;
    /* For the frame-end signal, which outlives a change of projector. */
    std::shared_ptr<std::atomic<int>> m_readProjector = std::make_shared<std::atomic<int>>(0);
    bool m_checkedDevice = false;
    bool m_frameEndConnected = false;
    ID3D12CommandQueue *m_queue = nullptr;
    bool m_shared = false;
    bool m_reportShared = true;
    double m_reportGpuMs = -1.0;
};

VideoMonitorItem::VideoMonitorItem(QQuickItem *parent) : QQuickRhiItem(parent)
{
}

QQuickRhiItemRenderer *VideoMonitorItem::createRenderer()
{
    return new VideoMonitorRenderer;
}

void VideoMonitorItem::setOutput(Output output)
{
    if (m_output == output)
        return;
    m_output = output;
    emit outputChanged();
    update();
}

void VideoMonitorItem::setProjector(int id)
{
    if (m_projector == id)
        return;
    m_projector = id;
    emit outputChanged();
    update();
}

void VideoMonitorItem::report(bool sharedDevice, double gpuMs)
{
    if (m_sharedDevice != sharedDevice) {
        m_sharedDevice = sharedDevice;
        emit sharedDeviceChanged();
    }
    if (gpuMs >= 0.0 && !qFuzzyCompare(m_gpuFrameMs, gpuMs)) {
        m_gpuFrameMs = gpuMs;
        emit gpuFrameMsChanged();
    }
}
