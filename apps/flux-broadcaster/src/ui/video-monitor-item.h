#pragma once

/* A preview or program monitor, drawn with Qt's RHI on the window's graphics
 * device (D3D12 by default).
 *
 * For now it draws a moving test pattern; once the engine composes scenes it
 * will draw the engine's output texture, which lives on the same device. */

#include <QQuickRhiItem>
#include <QtQml/qqmlregistration.h>

class VideoMonitorItem : public QQuickRhiItem {
    Q_OBJECT
    QML_ELEMENT

    /* 0: colour bars (program), 1: framing grid (preview). */
    Q_PROPERTY(int pattern READ pattern WRITE setPattern NOTIFY patternChanged)
    /* Seconds; QML advances it every frame. */
    Q_PROPERTY(double time READ time WRITE setTime NOTIFY timeChanged)
    /* GPU-side cost of the last frame of this monitor, in milliseconds, as the
     * RHI measured it (0 where the backend has no timestamps). */
    Q_PROPERTY(double gpuFrameMs READ gpuFrameMs NOTIFY gpuFrameMsChanged)

public:
    explicit VideoMonitorItem(QQuickItem *parent = nullptr);

    int pattern() const { return m_pattern; }
    void setPattern(int pattern);
    double time() const { return m_time; }
    void setTime(double time);
    double gpuFrameMs() const { return m_gpuFrameMs; }

signals:
    void patternChanged();
    void timeChanged();
    void gpuFrameMsChanged();

protected:
    QQuickRhiItemRenderer *createRenderer() override;

private:
    friend class VideoMonitorRenderer;
    void reportGpuFrameMs(double ms);

    int m_pattern = 0;
    double m_time = 0.0;
    double m_gpuFrameMs = 0.0;
};
