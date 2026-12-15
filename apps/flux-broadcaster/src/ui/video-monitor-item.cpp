#include "video-monitor-item.h"

#include <QFile>
#include <QMetaObject>
#include <QPointer>
#include <rhi/qrhi.h>
#include <rhi/qshader.h>

#include <memory>

namespace {

QShader load_shader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        qFatal("Flux Broadcaster: missing shader %s", qPrintable(path));
    return QShader::fromSerialized(file.readAll());
}

/* Matches the std140 block in shaders/test-pattern.*. */
struct FrameUniforms {
    float time;
    float aspect;
    float ndc_y_up;
    float pattern;
};

} // namespace

class VideoMonitorRenderer : public QQuickRhiItemRenderer {
public:
    void initialize(QRhiCommandBuffer *) override
    {
        QRhi *rhi = this->rhi();
        if (m_pipeline && m_renderPassFormat &&
            m_renderPassFormat->isCompatible(renderTarget()->renderPassDescriptor()))
            return;

        if (!m_uniforms) {
            m_uniforms.reset(rhi->newBuffer(QRhiBuffer::Dynamic, QRhiBuffer::UniformBuffer,
                                            sizeof(FrameUniforms)));
            m_uniforms->create();
            m_bindings.reset(rhi->newShaderResourceBindings());
            m_bindings->setBindings({QRhiShaderResourceBinding::uniformBuffer(
                0, QRhiShaderResourceBinding::VertexStage | QRhiShaderResourceBinding::FragmentStage,
                m_uniforms.get())});
            m_bindings->create();
        }

        m_pipeline.reset(rhi->newGraphicsPipeline());
        m_pipeline->setShaderStages({
            {QRhiShaderStage::Vertex, load_shader(QStringLiteral(":/shaders/test-pattern.vert.qsb"))},
            {QRhiShaderStage::Fragment, load_shader(QStringLiteral(":/shaders/test-pattern.frag.qsb"))},
        });
        m_pipeline->setVertexInputLayout({});
        m_pipeline->setShaderResourceBindings(m_bindings.get());
        m_renderPassFormat.reset(renderTarget()->renderPassDescriptor()->newCompatibleRenderPassDescriptor());
        m_pipeline->setRenderPassDescriptor(m_renderPassFormat.get());
        m_pipeline->create();
    }

    void synchronize(QQuickRhiItem *item) override
    {
        auto *monitor = static_cast<VideoMonitorItem *>(item);
        m_pattern = monitor->pattern();
        m_time = monitor->time();
        if (m_lastGpuMs >= 0.0) {
            /* This runs on the render thread; bindings must see the value on
             * the GUI thread. */
            QMetaObject::invokeMethod(monitor, [target = QPointer<VideoMonitorItem>(monitor), ms = m_lastGpuMs] {
                if (target)
                    target->reportGpuFrameMs(ms);
            }, Qt::QueuedConnection);
            m_lastGpuMs = -1.0;
        }
    }

    void render(QRhiCommandBuffer *cb) override
    {
        QRhi *rhi = this->rhi();
        const QSize size = renderTarget()->pixelSize();

        const FrameUniforms uniforms{
            static_cast<float>(m_time),
            size.height() > 0 ? float(size.width()) / float(size.height()) : 1.0f,
            rhi->isYUpInNDC() ? 1.0f : 0.0f,
            static_cast<float>(m_pattern),
        };
        QRhiResourceUpdateBatch *updates = rhi->nextResourceUpdateBatch();
        updates->updateDynamicBuffer(m_uniforms.get(), 0, sizeof(uniforms), &uniforms);

        cb->beginPass(renderTarget(), Qt::black, {1.0f, 0}, updates);
        cb->setGraphicsPipeline(m_pipeline.get());
        cb->setViewport(QRhiViewport(0, 0, float(size.width()), float(size.height())));
        cb->setShaderResources();
        cb->draw(3);
        cb->endPass();

        /* The RHI reports the GPU time of a frame a few frames later, for
         * the whole window rather than this item; it is still the honest
         * number for "how much GPU does the interface cost". */
        const double seconds = cb->lastCompletedGpuTime();
        if (seconds > 0.0)
            m_lastGpuMs = seconds * 1000.0;
    }

private:
    std::unique_ptr<QRhiBuffer> m_uniforms;
    std::unique_ptr<QRhiShaderResourceBindings> m_bindings;
    std::unique_ptr<QRhiGraphicsPipeline> m_pipeline;
    std::unique_ptr<QRhiRenderPassDescriptor> m_renderPassFormat;
    int m_pattern = 0;
    double m_time = 0.0;
    double m_lastGpuMs = -1.0;
};

VideoMonitorItem::VideoMonitorItem(QQuickItem *parent) : QQuickRhiItem(parent)
{
    /* Keep the monitor's texture at the item's pixel size. */
    setFixedColorBufferWidth(0);
    setFixedColorBufferHeight(0);
}

QQuickRhiItemRenderer *VideoMonitorItem::createRenderer()
{
    return new VideoMonitorRenderer;
}

void VideoMonitorItem::setPattern(int pattern)
{
    if (m_pattern == pattern)
        return;
    m_pattern = pattern;
    emit patternChanged();
    update();
}

void VideoMonitorItem::setTime(double time)
{
    if (qFuzzyCompare(m_time, time))
        return;
    m_time = time;
    emit timeChanged();
    update();
}

void VideoMonitorItem::reportGpuFrameMs(double ms)
{
    if (qFuzzyCompare(m_gpuFrameMs, ms))
        return;
    m_gpuFrameMs = ms;
    emit gpuFrameMsChanged();
}
