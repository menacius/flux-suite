#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QPoint>
#include <QString>

#include <cstdint>
#include <memory>
#include <vector>

class QIODevice;

/* Self-contained image file writers used by the image export dialog.
 *
 * Qt covers single still images. Animated GIF/APNG and the layered PSD, XCF
 * and OpenRaster formats are written here directly so they do not depend on
 * optional Qt plugins; animated WebP uses FFmpeg's libwebp encoder when the
 * linked build provides it. All images handed to a writer are
 * QImage::Format_ARGB32 (straight alpha). */
namespace fxm::image_writers {

std::uint32_t crc32(const QByteArray &data, std::uint32_t crc = 0);

/* ── Animation ─────────────────────────────────────────────────────────── */

struct AnimationOptions {
    double fps = 30.0;
    int loop_count = 0;          /* 0 = forever */
    bool transparency = true;
    QColor matte = Qt::black;    /* GIF: semi-transparent edges are blended onto it */
    int quality = 90;            /* WebP 0..100, PNG compression is derived from it */
    bool lossless = false;       /* WebP */
    int gif_colors = 256;        /* 2..256 */
    bool gif_dither = true;
    int frame_count = 0;         /* APNG needs it before the first frame */
};

class AnimationWriter {
public:
    virtual ~AnimationWriter() = default;
    virtual bool begin(const QString &path, const QSize &size,
                       const AnimationOptions &options) = 0;
    virtual bool add_frame(const QImage &frame) = 0;
    virtual bool finish() = 0;
    QString error() const { return error_; }

protected:
    QString error_;
};

enum class AnimationFormat { Gif, Apng, WebP };

std::unique_ptr<AnimationWriter> make_animation_writer(AnimationFormat format);
bool animated_webp_available();

/* One frame as a standalone file in memory: used for previews and estimates. */
QByteArray encode_gif_frame(const QImage &frame, const AnimationOptions &options);

/* ── Layered documents ─────────────────────────────────────────────────── */

struct DocumentLayer {
    QString name;
    QImage image;          /* cropped to the layer's pixels; may be null when empty */
    QPoint offset;         /* top-left of image on the canvas */
    bool visible = true;
    double opacity = 1.0;
};

struct LayeredDocument {
    QSize size;
    std::vector<DocumentLayer> layers; /* bottom to top */
    QImage composite;                  /* full canvas */
    double dpi = 72.0;
    bool compress = true;
};

enum class LayeredFormat { Psd, Xcf, OpenRaster };

bool write_layered(LayeredFormat format, const QString &path,
                   const LayeredDocument &document, QString *error);

} // namespace fxm::image_writers
