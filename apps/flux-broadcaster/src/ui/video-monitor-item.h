#pragma once

/* A program or preview monitor: draws the engine's newest output frame.
 *
 * The interface runs on the engine's own D3D12 device and queue, so the
 * engine's ring textures are wrapped as QRhi textures without any copy, and
 * submission order on the shared queue guarantees a published frame is
 * complete before the interface samples it. */

#include <QQuickRhiItem>
#include <QtQml/qqmlregistration.h>

class VideoMonitorItem : public QQuickRhiItem {
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(Output output READ output WRITE setOutput NOTIFY outputChanged)
    /* Above 0: that projector's picture (EngineController::setProjector). */
    Q_PROPERTY(int projector READ projector WRITE setProjector NOTIFY outputChanged)
    /* False when the interface did not get the engine's device (another
     * graphics API was forced, or the import failed); nothing is drawn. */
    Q_PROPERTY(bool sharedDevice READ sharedDevice NOTIFY sharedDeviceChanged)
    /* GPU time of the whole interface frame, from the RHI's timestamps. */
    Q_PROPERTY(double gpuFrameMs READ gpuFrameMs NOTIFY gpuFrameMsChanged)

public:
    enum class Output { Program, Preview };
    Q_ENUM(Output)

    explicit VideoMonitorItem(QQuickItem *parent = nullptr);

    Output output() const { return m_output; }
    void setOutput(Output output);
    int projector() const { return m_projector; }
    void setProjector(int id);
    bool sharedDevice() const { return m_sharedDevice; }
    double gpuFrameMs() const { return m_gpuFrameMs; }

signals:
    void outputChanged();
    void sharedDeviceChanged();
    void gpuFrameMsChanged();

protected:
    QQuickRhiItemRenderer *createRenderer() override;

private:
    friend class VideoMonitorRenderer;
    void report(bool sharedDevice, double gpuMs);

    Output m_output = Output::Program;
    int m_projector = 0;
    bool m_sharedDevice = true;
    double m_gpuFrameMs = 0.0;
};
