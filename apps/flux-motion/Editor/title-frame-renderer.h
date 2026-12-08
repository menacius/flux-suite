#pragma once

#include "title-data.h"

#include <QColor>
#include <QImage>
#include <QRect>
#include <QString>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct TitleGpuRenderSession;

namespace fxm::frame_export {

/* Renders exact, full-quality frames of a title for export.
 *
 * The renderer works on its own deep copy of the title, so the editor can keep
 * changing the live model while an export runs. Every variant (the complete
 * title, or one top-level layer with everything else hidden) owns a dedicated
 * GPU session with a stable model revision: consecutive frames then only move
 * the session time instead of rebuilding the model, and alternating between
 * layers never thrashes a shared session. */
class TitleFrameRenderer {
public:
    /* One entry of the flattened top-level stack, bottom to top. Groups and
     * assets are exported as a single layer containing their members. */
    struct StackLayer {
        std::string id;
        QString name;
        LayerType type = LayerType::Shape;
    };

    /* Return false to cancel. Called between render attempts, so it may
     * process events to keep a progress UI responsive. */
    using KeepGoing = std::function<bool()>;

    explicit TitleFrameRenderer(const Title &title);
    ~TitleFrameRenderer();
    TitleFrameRenderer(const TitleFrameRenderer &) = delete;
    TitleFrameRenderer &operator=(const TitleFrameRenderer &) = delete;

    const Title &title() const { return *title_; }
    int width() const;
    int height() const;
    double frame_rate() const;

    const std::vector<StackLayer> &stack() const { return stack_; }

    /* The complete frame at a title time, as Format_ARGB32_Premultiplied at
     * the title's resolution. A null image means the frame could not be
     * completed (see last_error()) or keep_going() cancelled it. */
    QImage render(double time, const KeepGoing &keep_going = {});

    /* One entry of stack() rendered alone, at the full canvas size. */
    QImage render_layer(std::size_t stack_index, double time,
                        const KeepGoing &keep_going = {});

    QString last_error() const { return last_error_; }

private:
    struct Slot {
        std::shared_ptr<Title> title;
        TitleGpuRenderSession *session = nullptr;
        std::uint64_t revision = 0;
    };

    QImage render_slot(Slot &slot, double time, const KeepGoing &keep_going);
    Slot make_slot(std::shared_ptr<Title> title) const;
    std::shared_ptr<Title> isolated_layer_title(const std::string &layer_id) const;
    void release(Slot &slot);

    std::shared_ptr<Title> title_;
    std::vector<StackLayer> stack_;
    Slot full_;
    std::vector<Slot> layer_slots_;
    QString last_error_;
};

/* Unpremultiplied ARGB32 copy, optionally composited over an opaque colour. */
QImage to_straight_alpha(const QImage &image);
QImage flatten_over(const QImage &image, const QColor &background);

/* The bounding box of all pixels whose alpha is not zero. Empty when the
 * image is fully transparent. */
QRect opaque_bounds(const QImage &image);

/* Title times of an export range sampled at an output frame rate. */
std::vector<double> sample_times(double start, double end, double fps);

} // namespace fxm::frame_export
