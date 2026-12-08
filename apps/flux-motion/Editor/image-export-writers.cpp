#include "image-export-writers.h"

#include <QBuffer>
#include <QDateTime>
#include <QFile>
#include <QImageWriter>
#include <QSaveFile>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>

#if defined(FXM_HAVE_FFMPEG) && FXM_HAVE_FFMPEG
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/opt.h>
}
#endif

namespace fxm::image_writers {
namespace {

/* ── Byte helpers ──────────────────────────────────────────────────────── */

void put_be16(QByteArray &out, std::uint32_t v)
{
    out.append(char((v >> 8) & 0xFF));
    out.append(char(v & 0xFF));
}

void put_be32(QByteArray &out, std::uint32_t v)
{
    out.append(char((v >> 24) & 0xFF));
    out.append(char((v >> 16) & 0xFF));
    out.append(char((v >> 8) & 0xFF));
    out.append(char(v & 0xFF));
}

void put_le16(QByteArray &out, std::uint32_t v)
{
    out.append(char(v & 0xFF));
    out.append(char((v >> 8) & 0xFF));
}

void put_le32(QByteArray &out, std::uint32_t v)
{
    put_le16(out, v & 0xFFFF);
    put_le16(out, (v >> 16) & 0xFFFF);
}

void set_be32(QByteArray &out, qsizetype at, std::uint32_t v)
{
    out[at] = char((v >> 24) & 0xFF);
    out[at + 1] = char((v >> 16) & 0xFF);
    out[at + 2] = char((v >> 8) & 0xFF);
    out[at + 3] = char(v & 0xFF);
}

std::uint32_t get_be32(const QByteArray &in, qsizetype at)
{
    return (std::uint32_t(std::uint8_t(in[at])) << 24) |
           (std::uint32_t(std::uint8_t(in[at + 1])) << 16) |
           (std::uint32_t(std::uint8_t(in[at + 2])) << 8) |
           std::uint32_t(std::uint8_t(in[at + 3]));
}

void pad_to(QByteArray &out, qsizetype multiple)
{
    while (out.size() % multiple)
        out.append('\0');
}

QImage straight(const QImage &image)
{
    return image.format() == QImage::Format_ARGB32
        ? image : image.convertToFormat(QImage::Format_ARGB32);
}

bool write_file(const QString &path, const QByteArray &data, QString *error)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        if (error)
            *error = QStringLiteral("Could not write %1: %2").arg(path, file.errorString());
        return false;
    }
    return true;
}

/* ── GIF ───────────────────────────────────────────────────────────────── */

struct Palette {
    std::vector<QRgb> colors;          /* opaque entries */
    int transparent_index = -1;
    std::array<std::int16_t, 32768> lookup{};
    void reset_lookup() { lookup.fill(-1); }

    int nearest(int r, int g, int b)
    {
        const int key = ((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3);
        std::int16_t &cached = lookup[static_cast<std::size_t>(key)];
        if (cached >= 0)
            return cached;
        /* Match the centre of the 5-bit bin so every pixel of a bin agrees. */
        const int cr = ((r >> 3) << 3) | 4, cg = ((g >> 3) << 3) | 4, cb = ((b >> 3) << 3) | 4;
        int best = 0;
        long best_distance = std::numeric_limits<long>::max();
        for (int i = 0; i < static_cast<int>(colors.size()); ++i) {
            const long dr = qRed(colors[i]) - cr, dg = qGreen(colors[i]) - cg, db = qBlue(colors[i]) - cb;
            const long distance = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
            if (distance < best_distance) {
                best_distance = distance;
                best = i;
            }
        }
        cached = static_cast<std::int16_t>(best);
        return best;
    }
};

/* Median cut over a 15-bit histogram, weighted by pixel count. */
std::vector<QRgb> median_cut(const QImage &image, int max_colors, bool transparency)
{
    struct Bin { std::uint64_t r = 0, g = 0, b = 0, n = 0; };
    std::vector<Bin> bins(32768);
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x) {
            const QRgb p = row[x];
            if (transparency && qAlpha(p) < 128)
                continue;
            const int key = ((qRed(p) >> 3) << 10) | ((qGreen(p) >> 3) << 5) | (qBlue(p) >> 3);
            Bin &bin = bins[static_cast<std::size_t>(key)];
            bin.r += qRed(p);
            bin.g += qGreen(p);
            bin.b += qBlue(p);
            ++bin.n;
        }
    }
    std::vector<int> used;
    for (int i = 0; i < 32768; ++i)
        if (bins[static_cast<std::size_t>(i)].n)
            used.push_back(i);
    if (used.empty())
        return {qRgb(0, 0, 0)};

    struct Box { int begin, end; };
    auto channel = [](int key, int c) { return c == 0 ? (key >> 10) & 31 : (c == 1 ? (key >> 5) & 31 : key & 31); };
    auto widest = [&](const Box &box, int *range) {
        int lo[3] = {31, 31, 31}, hi[3] = {0, 0, 0};
        for (int i = box.begin; i < box.end; ++i)
            for (int c = 0; c < 3; ++c) {
                lo[c] = std::min(lo[c], channel(used[static_cast<std::size_t>(i)], c));
                hi[c] = std::max(hi[c], channel(used[static_cast<std::size_t>(i)], c));
            }
        /* Green carries most luminance; weight it so it splits first on ties. */
        const int spans[3] = {(hi[0] - lo[0]) * 3, (hi[1] - lo[1]) * 4, (hi[2] - lo[2]) * 2};
        const int best = int(std::max_element(spans, spans + 3) - spans);
        *range = hi[best] - lo[best];
        return best;
    };

    std::vector<Box> boxes{{0, static_cast<int>(used.size())}};
    while (static_cast<int>(boxes.size()) < max_colors) {
        /* Split the box holding the most pixels that can still be split. */
        int pick = -1;
        std::uint64_t pick_weight = 0;
        for (int i = 0; i < static_cast<int>(boxes.size()); ++i) {
            const Box &box = boxes[static_cast<std::size_t>(i)];
            if (box.end - box.begin < 2)
                continue;
            std::uint64_t weight = 0;
            for (int j = box.begin; j < box.end; ++j)
                weight += bins[static_cast<std::size_t>(used[static_cast<std::size_t>(j)])].n;
            if (weight > pick_weight) {
                pick_weight = weight;
                pick = i;
            }
        }
        if (pick < 0)
            break;
        Box box = boxes[static_cast<std::size_t>(pick)];
        int range = 0;
        const int c = widest(box, &range);
        std::sort(used.begin() + box.begin, used.begin() + box.end,
                  [&](int a, int b) { return channel(a, c) < channel(b, c); });
        std::uint64_t half = pick_weight / 2, running = 0;
        int split = box.begin + 1;
        for (int j = box.begin; j < box.end - 1; ++j) {
            running += bins[static_cast<std::size_t>(used[static_cast<std::size_t>(j)])].n;
            split = j + 1;
            if (running >= half)
                break;
        }
        boxes[static_cast<std::size_t>(pick)] = {box.begin, split};
        boxes.push_back({split, box.end});
    }

    std::vector<QRgb> palette;
    palette.reserve(boxes.size());
    for (const Box &box : boxes) {
        std::uint64_t r = 0, g = 0, b = 0, n = 0;
        for (int j = box.begin; j < box.end; ++j) {
            const Bin &bin = bins[static_cast<std::size_t>(used[static_cast<std::size_t>(j)])];
            r += bin.r; g += bin.g; b += bin.b; n += bin.n;
        }
        if (n)
            palette.push_back(qRgb(int(r / n), int(g / n), int(b / n)));
    }
    return palette;
}

/* Classic variable-length-code GIF LZW (the compress(1) scheme). */
class GifLzw {
public:
    GifLzw(QByteArray &out, int min_code_size) : out_(out)
    {
        init_bits_ = min_code_size + 1;
        n_bits_ = init_bits_;
        maxcode_ = (1 << n_bits_) - 1;
        clear_code_ = 1 << min_code_size;
        eof_code_ = clear_code_ + 1;
        free_ent_ = clear_code_ + 2;
        htab_.assign(kHashSize, -1);
        codetab_.assign(kHashSize, 0);
    }

    void compress(const std::vector<std::uint8_t> &pixels)
    {
        output(clear_code_);
        if (pixels.empty()) {
            output(eof_code_);
            flush_packet();
            return;
        }
        int ent = pixels[0];
        for (std::size_t p = 1; p < pixels.size(); ++p) {
            const int c = pixels[p];
            const int fcode = (c << kMaxBits) + ent;
            int i = (c << kHashShift) ^ ent;
            if (htab_[static_cast<std::size_t>(i)] == fcode) {
                ent = codetab_[static_cast<std::size_t>(i)];
                continue;
            }
            bool found = false;
            if (htab_[static_cast<std::size_t>(i)] >= 0) {
                const int disp = i == 0 ? 1 : kHashSize - i;
                do {
                    if ((i -= disp) < 0)
                        i += kHashSize;
                    if (htab_[static_cast<std::size_t>(i)] == fcode) {
                        ent = codetab_[static_cast<std::size_t>(i)];
                        found = true;
                        break;
                    }
                } while (htab_[static_cast<std::size_t>(i)] >= 0);
            }
            if (found)
                continue;
            output(ent);
            ent = c;
            if (free_ent_ < kMaxMaxCode) {
                codetab_[static_cast<std::size_t>(i)] = free_ent_++;
                htab_[static_cast<std::size_t>(i)] = fcode;
            } else {
                std::fill(htab_.begin(), htab_.end(), -1);
                free_ent_ = clear_code_ + 2;
                clear_flag_ = true;
                output(clear_code_);
            }
        }
        output(ent);
        output(eof_code_);
        flush_packet();
    }

private:
    static constexpr int kMaxBits = 12;
    static constexpr int kMaxMaxCode = 1 << kMaxBits;
    static constexpr int kHashSize = 5003;
    static constexpr int kHashShift = 4;

    void output(int code)
    {
        accum_ |= std::uint64_t(code) << bits_;
        bits_ += n_bits_;
        while (bits_ >= 8) {
            byte_out(std::uint8_t(accum_ & 0xFF));
            accum_ >>= 8;
            bits_ -= 8;
        }
        if (free_ent_ > maxcode_ || clear_flag_) {
            if (clear_flag_) {
                n_bits_ = init_bits_;
                maxcode_ = (1 << n_bits_) - 1;
                clear_flag_ = false;
            } else {
                ++n_bits_;
                maxcode_ = n_bits_ == kMaxBits ? kMaxMaxCode : (1 << n_bits_) - 1;
            }
        }
        if (code == eof_code_) {
            while (bits_ > 0) {
                byte_out(std::uint8_t(accum_ & 0xFF));
                accum_ >>= 8;
                bits_ -= 8;
            }
            bits_ = 0;
        }
    }

    void byte_out(std::uint8_t byte)
    {
        packet_.append(char(byte));
        if (packet_.size() >= 255)
            flush_packet();
    }

    void flush_packet()
    {
        if (packet_.isEmpty())
            return;
        out_.append(char(packet_.size()));
        out_.append(packet_);
        packet_.clear();
    }

    QByteArray &out_;
    QByteArray packet_;
    std::vector<int> htab_, codetab_;
    std::uint64_t accum_ = 0;
    int bits_ = 0;
    int init_bits_ = 0, n_bits_ = 0, maxcode_ = 0;
    int clear_code_ = 0, eof_code_ = 0, free_ent_ = 0;
    bool clear_flag_ = false;
};

/* Indexes one frame. Semi-transparent pixels that stay visible are blended
 * onto the matte so anti-aliased edges keep their shape on a known
 * background; the rest becomes the transparent index. */
void index_gif_frame(const QImage &source, const AnimationOptions &options,
                     Palette &palette, std::vector<std::uint8_t> &indices)
{
    QImage image = straight(source);
    const int w = image.width(), h = image.height();
    const QRgb matte = options.matte.rgb();
    bool has_transparent = false;
    for (int y = 0; y < h; ++y) {
        auto *row = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < w; ++x) {
            const QRgb p = row[x];
            const int alpha = qAlpha(p);
            if (options.transparency && alpha < 128) {
                has_transparent = true;
                continue;
            }
            if (alpha < 255) {
                auto mix = [alpha](int c, int m) { return (c * alpha + m * (255 - alpha) + 127) / 255; };
                row[x] = qRgba(mix(qRed(p), qRed(matte)), mix(qGreen(p), qGreen(matte)),
                               mix(qBlue(p), qBlue(matte)), 255);
            }
        }
    }
    const int max_colors = std::clamp(options.gif_colors, 2, 256) - (has_transparent ? 1 : 0);
    palette.colors = median_cut(image, std::max(1, max_colors), options.transparency);
    palette.transparent_index = has_transparent ? static_cast<int>(palette.colors.size()) : -1;
    palette.reset_lookup();

    indices.assign(static_cast<std::size_t>(w) * static_cast<std::size_t>(h), 0);
    std::vector<int> err_cur, err_next;
    if (options.gif_dither) {
        err_cur.assign(static_cast<std::size_t>(w + 2) * 3, 0);
        err_next.assign(static_cast<std::size_t>(w + 2) * 3, 0);
    }
    for (int y = 0; y < h; ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        std::uint8_t *out = indices.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w);
        if (options.gif_dither)
            std::fill(err_next.begin(), err_next.end(), 0);
        for (int x = 0; x < w; ++x) {
            const QRgb p = row[x];
            if (has_transparent && qAlpha(p) < 128) {
                out[x] = static_cast<std::uint8_t>(palette.transparent_index);
                continue;
            }
            int r = qRed(p), g = qGreen(p), b = qBlue(p);
            if (options.gif_dither) {
                const std::size_t e = static_cast<std::size_t>(x + 1) * 3;
                r = std::clamp(r + err_cur[e] / 16, 0, 255);
                g = std::clamp(g + err_cur[e + 1] / 16, 0, 255);
                b = std::clamp(b + err_cur[e + 2] / 16, 0, 255);
            }
            const int index = palette.nearest(r, g, b);
            out[x] = static_cast<std::uint8_t>(index);
            if (options.gif_dither) {
                const QRgb q = palette.colors[static_cast<std::size_t>(index)];
                const int er = r - qRed(q), eg = g - qGreen(q), eb = b - qBlue(q);
                const std::size_t e = static_cast<std::size_t>(x + 1) * 3;
                auto spread = [](std::vector<int> &row_err, std::size_t at, int vr, int vg, int vb, int k) {
                    row_err[at] += vr * k;
                    row_err[at + 1] += vg * k;
                    row_err[at + 2] += vb * k;
                };
                spread(err_cur, e + 3, er, eg, eb, 7);
                spread(err_next, e - 3, er, eg, eb, 3);
                spread(err_next, e, er, eg, eb, 5);
                spread(err_next, e + 3, er, eg, eb, 1);
            }
        }
        if (options.gif_dither)
            std::swap(err_cur, err_next);
    }
}

void append_gif_frame(QByteArray &out, const QImage &frame, const AnimationOptions &options,
                      int delay_cs, bool animated)
{
    Palette palette;
    std::vector<std::uint8_t> indices;
    index_gif_frame(frame, options, palette, indices);
    const int entries = static_cast<int>(palette.colors.size()) +
        (palette.transparent_index >= 0 ? 1 : 0);
    int bits = 1;
    while ((1 << bits) < entries)
        ++bits;

    /* Graphic control: full-canvas frames; restoring to background keeps a
     * transparent area of one frame from showing the previous one. */
    out.append(char(0x21));
    out.append(char(0xF9));
    out.append(char(4));
    const int disposal = animated ? (palette.transparent_index >= 0 ? 2 : 1) : 0;
    out.append(char((disposal << 2) | (palette.transparent_index >= 0 ? 1 : 0)));
    put_le16(out, static_cast<std::uint32_t>(std::max(0, delay_cs)));
    out.append(char(palette.transparent_index >= 0 ? palette.transparent_index : 0));
    out.append(char(0));

    out.append(char(0x2C));
    put_le16(out, 0);
    put_le16(out, 0);
    put_le16(out, static_cast<std::uint32_t>(frame.width()));
    put_le16(out, static_cast<std::uint32_t>(frame.height()));
    out.append(char(0x80 | (bits - 1)));
    for (int i = 0; i < (1 << bits); ++i) {
        const QRgb c = i < static_cast<int>(palette.colors.size())
            ? palette.colors[static_cast<std::size_t>(i)] : qRgb(0, 0, 0);
        out.append(char(qRed(c)));
        out.append(char(qGreen(c)));
        out.append(char(qBlue(c)));
    }
    const int min_code_size = std::max(2, bits);
    out.append(char(min_code_size));
    GifLzw lzw(out, min_code_size);
    lzw.compress(indices);
    out.append(char(0));
}

void append_gif_header(QByteArray &out, const QSize &size, int loop_count, bool animated)
{
    out.append("GIF89a", 6);
    put_le16(out, static_cast<std::uint32_t>(size.width()));
    put_le16(out, static_cast<std::uint32_t>(size.height()));
    out.append(char(0));   /* no global colour table */
    out.append(char(0));
    out.append(char(0));
    if (animated) {
        out.append(char(0x21));
        out.append(char(0xFF));
        out.append(char(11));
        out.append("NETSCAPE2.0", 11);
        out.append(char(3));
        out.append(char(1));
        put_le16(out, static_cast<std::uint32_t>(std::clamp(loop_count, 0, 65535)));
        out.append(char(0));
    }
}

class GifWriter final : public AnimationWriter {
public:
    bool begin(const QString &path, const QSize &size, const AnimationOptions &options) override
    {
        options_ = options;
        file_.setFileName(path);
        if (!file_.open(QIODevice::WriteOnly)) {
            error_ = QStringLiteral("Could not write %1: %2").arg(path, file_.errorString());
            return false;
        }
        QByteArray header;
        append_gif_header(header, size, options.loop_count, true);
        return write(header);
    }

    bool add_frame(const QImage &frame) override
    {
        /* Delays accumulate on the exact timeline so rounding to centiseconds
         * never drifts the animation. */
        const double fps = options_.fps > 0.0 ? options_.fps : 30.0;
        const int end_cs = static_cast<int>(std::lround((index_ + 1) * 100.0 / fps));
        const int start_cs = static_cast<int>(std::lround(index_ * 100.0 / fps));
        ++index_;
        QByteArray chunk;
        append_gif_frame(chunk, frame, options_, std::max(1, end_cs - start_cs), true);
        return write(chunk);
    }

    bool finish() override
    {
        const bool ok = write(QByteArray(1, char(0x3B))) && file_.commit();
        if (!ok && error_.isEmpty())
            error_ = file_.errorString();
        return ok;
    }

private:
    bool write(const QByteArray &data)
    {
        if (file_.write(data) == data.size())
            return true;
        error_ = file_.errorString();
        return false;
    }

    QSaveFile file_;
    AnimationOptions options_;
    long long index_ = 0;
};

/* ── APNG ──────────────────────────────────────────────────────────────── */

QByteArray png_chunk(const char *type, const QByteArray &data)
{
    QByteArray chunk;
    put_be32(chunk, static_cast<std::uint32_t>(data.size()));
    QByteArray body(type, 4);
    body.append(data);
    chunk.append(body);
    put_be32(chunk, crc32(body));
    return chunk;
}

class ApngWriter final : public AnimationWriter {
public:
    bool begin(const QString &path, const QSize &size, const AnimationOptions &options) override
    {
        options_ = options;
        size_ = size;
        file_.setFileName(path);
        if (!file_.open(QIODevice::WriteOnly)) {
            error_ = QStringLiteral("Could not write %1: %2").arg(path, file_.errorString());
            return false;
        }
        if (options.frame_count <= 0) {
            error_ = QStringLiteral("The number of frames must be known in advance.");
            return false;
        }
        return true;
    }

    bool add_frame(const QImage &source) override
    {
        QImage frame = straight(source);
        if (!options_.transparency)
            frame = frame.convertToFormat(QImage::Format_RGB32).convertToFormat(QImage::Format_ARGB32);
        QByteArray png;
        QBuffer buffer(&png);
        buffer.open(QIODevice::WriteOnly);
        QImageWriter writer(&buffer, "png");
        writer.setQuality(std::clamp(options_.quality, 0, 100));
        if (!writer.write(frame)) {
            error_ = writer.errorString();
            return false;
        }
        QByteArray ihdr, idat;
        for (qsizetype at = 8; at + 12 <= png.size();) {
            const std::uint32_t length = get_be32(png, at);
            const QByteArray type = png.mid(at + 4, 4);
            const QByteArray data = png.mid(at + 8, static_cast<qsizetype>(length));
            if (type == "IHDR")
                ihdr = data;
            else if (type == "IDAT")
                idat.append(data);
            at += 12 + static_cast<qsizetype>(length);
        }
        if (ihdr.size() != 13 || idat.isEmpty()) {
            error_ = QStringLiteral("A frame could not be encoded as PNG.");
            return false;
        }
        QByteArray out;
        if (index_ == 0) {
            first_ihdr_ = ihdr;
            out.append("\x89PNG\r\n\x1a\n", 8);
            out.append(png_chunk("IHDR", ihdr));
            QByteArray actl;
            put_be32(actl, static_cast<std::uint32_t>(options_.frame_count));
            put_be32(actl, static_cast<std::uint32_t>(std::max(0, options_.loop_count)));
            out.append(png_chunk("acTL", actl));
        } else if (ihdr != first_ihdr_) {
            error_ = QStringLiteral("Frames changed their pixel format.");
            return false;
        }
        /* Delay as a fraction: 100 / (fps * 100) keeps 29.97 exact. */
        const double fps = options_.fps > 0.0 ? options_.fps : 30.0;
        std::uint32_t delay_num = 100, delay_den = static_cast<std::uint32_t>(std::lround(fps * 100.0));
        while (delay_den > 65535) {
            delay_den /= 10;
            delay_num /= 10;
        }
        QByteArray fctl;
        put_be32(fctl, sequence_++);
        put_be32(fctl, static_cast<std::uint32_t>(size_.width()));
        put_be32(fctl, static_cast<std::uint32_t>(size_.height()));
        put_be32(fctl, 0);
        put_be32(fctl, 0);
        put_be16(fctl, std::max<std::uint32_t>(1, delay_num));
        put_be16(fctl, std::max<std::uint32_t>(1, delay_den));
        fctl.append(char(0));  /* APNG_DISPOSE_OP_NONE */
        fctl.append(char(0));  /* APNG_BLEND_OP_SOURCE: each frame replaces the canvas */
        out.append(png_chunk("fcTL", fctl));
        if (index_ == 0) {
            out.append(png_chunk("IDAT", idat));
        } else {
            QByteArray fdat;
            put_be32(fdat, sequence_++);
            fdat.append(idat);
            out.append(png_chunk("fdAT", fdat));
        }
        ++index_;
        if (file_.write(out) != out.size()) {
            error_ = file_.errorString();
            return false;
        }
        return true;
    }

    bool finish() override
    {
        if (index_ != options_.frame_count) {
            error_ = QStringLiteral("The animation is incomplete.");
            file_.cancelWriting();
            return false;
        }
        const QByteArray end = png_chunk("IEND", QByteArray());
        if (file_.write(end) != end.size() || !file_.commit()) {
            error_ = file_.errorString();
            return false;
        }
        return true;
    }

private:
    QSaveFile file_;
    AnimationOptions options_;
    QSize size_;
    QByteArray first_ihdr_;
    std::uint32_t sequence_ = 0;
    int index_ = 0;
};

/* ── Animated WebP (FFmpeg libwebp_anim) ───────────────────────────────── */

#if defined(FXM_HAVE_FFMPEG) && FXM_HAVE_FFMPEG
QString av_error_text(int code)
{
    char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
    av_strerror(code, buffer, sizeof(buffer));
    return QString::fromUtf8(buffer);
}

class WebpWriter final : public AnimationWriter {
public:
    ~WebpWriter() override { release(); }

    bool begin(const QString &path, const QSize &size, const AnimationOptions &options) override
    {
        options_ = options;
        const AVCodec *codec = avcodec_find_encoder_by_name("libwebp_anim");
        if (!codec) {
            error_ = QStringLiteral("This build has no animated WebP encoder.");
            return false;
        }
        path_ = path.toUtf8();
        int result = avformat_alloc_output_context2(&format_, nullptr, "webp", path_.constData());
        if (result < 0 || !format_)
            return fail(QStringLiteral("WebP output"), result);
        stream_ = avformat_new_stream(format_, nullptr);
        context_ = avcodec_alloc_context3(codec);
        if (!stream_ || !context_)
            return fail(QStringLiteral("WebP encoder"), AVERROR(ENOMEM));
        context_->width = size.width();
        context_->height = size.height();
        context_->pix_fmt = AV_PIX_FMT_BGRA;
        context_->time_base = AVRational{1, 1000};
        av_opt_set_double(context_->priv_data, "quality",
                          std::clamp(options.quality, 0, 100), 0);
        av_opt_set_int(context_->priv_data, "lossless", options.lossless ? 1 : 0, 0);
        if (format_->oformat->flags & AVFMT_GLOBALHEADER)
            context_->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        if ((result = avcodec_open2(context_, codec, nullptr)) < 0)
            return fail(QStringLiteral("WebP encoder"), result);
        avcodec_parameters_from_context(stream_->codecpar, context_);
        stream_->time_base = context_->time_base;
        if ((result = avio_open(&format_->pb, path_.constData(), AVIO_FLAG_WRITE)) < 0)
            return fail(QStringLiteral("Could not write %1").arg(path), result);
        AVDictionary *muxer_options = nullptr;
        av_dict_set_int(&muxer_options, "loop", std::max(0, options.loop_count), 0);
        result = avformat_write_header(format_, &muxer_options);
        av_dict_free(&muxer_options);
        if (result < 0)
            return fail(QStringLiteral("WebP header"), result);
        header_written_ = true;
        return true;
    }

    bool add_frame(const QImage &source) override
    {
        QImage frame = straight(source);
        if (!options_.transparency)
            frame = frame.convertToFormat(QImage::Format_RGB32).convertToFormat(QImage::Format_ARGB32);
        AVFrame *picture = av_frame_alloc();
        if (!picture)
            return fail(QStringLiteral("WebP frame"), AVERROR(ENOMEM));
        picture->format = AV_PIX_FMT_BGRA;
        picture->width = frame.width();
        picture->height = frame.height();
        int result = av_frame_get_buffer(picture, 32);
        if (result >= 0) {
            for (int y = 0; y < frame.height(); ++y)
                std::memcpy(picture->data[0] + static_cast<std::ptrdiff_t>(y) * picture->linesize[0],
                            frame.constScanLine(y), static_cast<std::size_t>(frame.width()) * 4);
            const double fps = options_.fps > 0.0 ? options_.fps : 30.0;
            picture->pts = static_cast<std::int64_t>(std::llround(index_ * 1000.0 / fps));
            ++index_;
            result = avcodec_send_frame(context_, picture);
        }
        av_frame_free(&picture);
        if (result < 0)
            return fail(QStringLiteral("WebP frame"), result);
        return drain();
    }

    bool finish() override
    {
        int result = avcodec_send_frame(context_, nullptr);
        if (result < 0 && result != AVERROR_EOF)
            return fail(QStringLiteral("WebP flush"), result);
        if (!drain())
            return false;
        result = av_write_trailer(format_);
        release();
        if (result < 0) {
            error_ = QStringLiteral("WebP trailer: %1").arg(av_error_text(result));
            return false;
        }
        return true;
    }

private:
    bool drain()
    {
        AVPacket *packet = av_packet_alloc();
        for (;;) {
            const int result = avcodec_receive_packet(context_, packet);
            if (result == AVERROR(EAGAIN) || result == AVERROR_EOF)
                break;
            if (result < 0) {
                av_packet_free(&packet);
                return fail(QStringLiteral("WebP encode"), result);
            }
            av_packet_rescale_ts(packet, context_->time_base, stream_->time_base);
            packet->stream_index = stream_->index;
            const int written = av_interleaved_write_frame(format_, packet);
            av_packet_unref(packet);
            if (written < 0) {
                av_packet_free(&packet);
                return fail(QStringLiteral("WebP write"), written);
            }
        }
        av_packet_free(&packet);
        return true;
    }

    bool fail(const QString &what, int code)
    {
        error_ = QStringLiteral("%1: %2").arg(what, av_error_text(code));
        release();
        return false;
    }

    void release()
    {
        if (context_)
            avcodec_free_context(&context_);
        if (format_) {
            if (format_->pb)
                avio_closep(&format_->pb);
            avformat_free_context(format_);
            format_ = nullptr;
        }
        stream_ = nullptr;
    }

    AnimationOptions options_;
    QByteArray path_;
    AVFormatContext *format_ = nullptr;
    AVStream *stream_ = nullptr;
    AVCodecContext *context_ = nullptr;
    bool header_written_ = false;
    long long index_ = 0;
};
#endif

/* ── PackBits (PSD) ────────────────────────────────────────────────────── */

void packbits_row(const std::uint8_t *row, int n, QByteArray &out)
{
    int i = 0;
    while (i < n) {
        int run = 1;
        while (i + run < n && run < 128 && row[i + run] == row[i])
            ++run;
        if (run >= 3) {
            out.append(char(1 - run));
            out.append(char(row[i]));
            i += run;
            continue;
        }
        const int start = i;
        int count = 0;
        while (i < n && count < 128) {
            if (i + 2 < n && row[i] == row[i + 1] && row[i] == row[i + 2])
                break;
            ++i;
            ++count;
        }
        out.append(char(count - 1));
        out.append(reinterpret_cast<const char *>(row + start), count);
    }
}

/* Channel planes of a straight-alpha image in PSD order R, G, B, A. */
std::array<std::vector<std::uint8_t>, 4> planes_of(const QImage &image)
{
    std::array<std::vector<std::uint8_t>, 4> planes;
    const std::size_t count = static_cast<std::size_t>(image.width()) * static_cast<std::size_t>(image.height());
    for (auto &plane : planes)
        plane.resize(count);
    std::size_t at = 0;
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x, ++at) {
            planes[0][at] = static_cast<std::uint8_t>(qRed(row[x]));
            planes[1][at] = static_cast<std::uint8_t>(qGreen(row[x]));
            planes[2][at] = static_cast<std::uint8_t>(qBlue(row[x]));
            planes[3][at] = static_cast<std::uint8_t>(qAlpha(row[x]));
        }
    }
    return planes;
}

/* Row byte counts followed by the packed rows of one plane. */
void packbits_plane(const std::vector<std::uint8_t> &plane, int w, int h,
                    QByteArray &counts, QByteArray &data)
{
    for (int y = 0; y < h; ++y) {
        const qsizetype before = data.size();
        packbits_row(plane.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(w), w, data);
        put_be16(counts, static_cast<std::uint32_t>(data.size() - before));
    }
}

QByteArray psd_layer_channel(const std::vector<std::uint8_t> &plane, int w, int h, bool compress)
{
    QByteArray out;
    if (w <= 0 || h <= 0) {
        put_be16(out, 0);
        return out;
    }
    if (!compress) {
        put_be16(out, 0);
        out.append(reinterpret_cast<const char *>(plane.data()), static_cast<qsizetype>(plane.size()));
        return out;
    }
    QByteArray counts, data;
    packbits_plane(plane, w, h, counts, data);
    put_be16(out, 1);
    out.append(counts);
    out.append(data);
    return out;
}

bool write_psd(const QString &path, const LayeredDocument &document, QString *error)
{
    const int width = document.size.width(), height = document.size.height();
    if (width < 1 || height < 1 || width > 30000 || height > 30000) {
        if (error)
            *error = QStringLiteral("PSD supports canvases up to 30000 × 30000 pixels.");
        return false;
    }
    QByteArray out;
    out.append("8BPS", 4);
    put_be16(out, 1);
    out.append(QByteArray(6, '\0'));
    put_be16(out, 4);
    put_be32(out, static_cast<std::uint32_t>(height));
    put_be32(out, static_cast<std::uint32_t>(width));
    put_be16(out, 8);
    put_be16(out, 3);  /* RGB */
    put_be32(out, 0);  /* colour mode data */

    /* Image resources: resolution (0x03ED) so DPI survives the round trip. */
    QByteArray resources;
    {
        QByteArray resolution;
        const std::uint32_t fixed = static_cast<std::uint32_t>(std::lround(document.dpi * 65536.0));
        put_be32(resolution, fixed);
        put_be16(resolution, 1);
        put_be16(resolution, 1);
        put_be32(resolution, fixed);
        put_be16(resolution, 1);
        put_be16(resolution, 1);
        resources.append("8BIM", 4);
        put_be16(resources, 0x03ED);
        put_be16(resources, 0);  /* empty Pascal name, padded to even */
        put_be32(resources, static_cast<std::uint32_t>(resolution.size()));
        resources.append(resolution);
    }
    put_be32(out, static_cast<std::uint32_t>(resources.size()));
    out.append(resources);

    QByteArray records, channel_data;
    int layer_count = 0;
    for (const DocumentLayer &layer : document.layers) {
        const QImage image = layer.image.isNull() ? QImage() : straight(layer.image);
        const int w = image.isNull() ? 0 : image.width();
        const int h = image.isNull() ? 0 : image.height();
        const auto planes = image.isNull() ? std::array<std::vector<std::uint8_t>, 4>{} : planes_of(image);
        const std::array<int, 4> ids = {0, 1, 2, -1};
        std::array<QByteArray, 4> channels;
        for (int c = 0; c < 4; ++c)
            channels[static_cast<std::size_t>(c)] = psd_layer_channel(planes[static_cast<std::size_t>(c)], w, h,
                                                                       document.compress);

        put_be32(records, static_cast<std::uint32_t>(layer.offset.y()));
        put_be32(records, static_cast<std::uint32_t>(layer.offset.x()));
        put_be32(records, static_cast<std::uint32_t>(layer.offset.y() + h));
        put_be32(records, static_cast<std::uint32_t>(layer.offset.x() + w));
        put_be16(records, 4);
        /* Transparency first, as Photoshop writes it. */
        for (int c : {3, 0, 1, 2}) {
            put_be16(records, static_cast<std::uint32_t>(static_cast<std::uint16_t>(ids[static_cast<std::size_t>(c)])));
            put_be32(records, static_cast<std::uint32_t>(channels[static_cast<std::size_t>(c)].size()));
        }
        records.append("8BIMnorm", 8);
        records.append(char(std::clamp(static_cast<int>(std::lround(layer.opacity * 255.0)), 0, 255)));
        records.append(char(0));                       /* clipping */
        records.append(char(layer.visible ? 0x08 : 0x0A)); /* bit 1 = hidden */
        records.append(char(0));

        QByteArray extra;
        put_be32(extra, 0); /* layer mask */
        put_be32(extra, 0); /* blending ranges */
        QByteArray latin = layer.name.toLatin1().left(255);
        QByteArray pascal;
        pascal.append(char(latin.size()));
        pascal.append(latin);
        pad_to(pascal, 4);
        extra.append(pascal);
        /* Unicode name: keeps non-Latin layer names intact. */
        QByteArray luni;
        put_be32(luni, static_cast<std::uint32_t>(layer.name.size()));
        for (const QChar ch : layer.name)
            put_be16(luni, ch.unicode());
        pad_to(luni, 4);
        extra.append("8BIMluni", 8);
        put_be32(extra, static_cast<std::uint32_t>(luni.size()));
        extra.append(luni);

        put_be32(records, static_cast<std::uint32_t>(extra.size()));
        records.append(extra);

        for (int c : {3, 0, 1, 2})
            channel_data.append(channels[static_cast<std::size_t>(c)]);
        ++layer_count;
    }

    QByteArray layer_info;
    put_be16(layer_info, static_cast<std::uint32_t>(static_cast<std::uint16_t>(-layer_count)));
    layer_info.append(records);
    layer_info.append(channel_data);
    pad_to(layer_info, 4);

    QByteArray layer_and_mask;
    put_be32(layer_and_mask, static_cast<std::uint32_t>(layer_info.size()));
    layer_and_mask.append(layer_info);
    put_be32(layer_and_mask, 0); /* global layer mask */
    put_be32(out, static_cast<std::uint32_t>(layer_and_mask.size()));
    out.append(layer_and_mask);

    /* Merged result shown by readers that ignore layers. */
    QImage composite = document.composite.isNull()
        ? QImage(document.size, QImage::Format_ARGB32) : straight(document.composite);
    if (document.composite.isNull())
        composite.fill(Qt::transparent);
    const auto planes = planes_of(composite);
    if (document.compress) {
        QByteArray counts, data;
        for (const auto &plane : planes)
            packbits_plane(plane, width, height, counts, data);
        put_be16(out, 1);
        out.append(counts);
        out.append(data);
    } else {
        put_be16(out, 0);
        for (const auto &plane : planes)
            out.append(reinterpret_cast<const char *>(plane.data()), static_cast<qsizetype>(plane.size()));
    }
    return write_file(path, out, error);
}

/* ── XCF (GIMP) ────────────────────────────────────────────────────────── */

void xcf_rle_channel(const std::uint8_t *data, int n, QByteArray &out)
{
    int i = 0;
    while (i < n) {
        int run = 1;
        while (i + run < n && run < 32768 && data[i + run] == data[i])
            ++run;
        if (run >= 3) {
            if (run <= 127) {
                out.append(char(run - 1));
            } else {
                out.append(char(127));
                put_be16(out, static_cast<std::uint32_t>(run));
            }
            out.append(char(data[i]));
            i += run;
            continue;
        }
        const int start = i;
        int count = 0;
        while (i < n && count < 32768) {
            if (i + 2 < n && data[i] == data[i + 1] && data[i] == data[i + 2])
                break;
            ++i;
            ++count;
        }
        if (count <= 127) {
            out.append(char(256 - count));
        } else {
            out.append(char(128));
            put_be16(out, static_cast<std::uint32_t>(count));
        }
        out.append(reinterpret_cast<const char *>(data + start), count);
    }
}

void xcf_string(QByteArray &out, const QString &text)
{
    const QByteArray utf8 = text.toUtf8();
    put_be32(out, static_cast<std::uint32_t>(utf8.size() + 1));
    out.append(utf8);
    out.append('\0');
}

void xcf_property(QByteArray &out, std::uint32_t type, const QByteArray &payload)
{
    put_be32(out, type);
    put_be32(out, static_cast<std::uint32_t>(payload.size()));
    out.append(payload);
}

bool write_xcf(const QString &path, const LayeredDocument &document, QString *error)
{
    constexpr std::uint32_t PROP_END = 0, PROP_OPACITY = 6, PROP_MODE = 7, PROP_VISIBLE = 8,
                            PROP_OFFSETS = 15, PROP_COMPRESSION = 17, PROP_RESOLUTION = 19;
    constexpr int kTile = 64;

    std::vector<const DocumentLayer *> layers;
    for (auto it = document.layers.rbegin(); it != document.layers.rend(); ++it)
        if (!it->image.isNull() && it->image.width() > 0 && it->image.height() > 0)
            layers.push_back(&*it); /* XCF lists the top layer first */

    QByteArray out;
    out.append("gimp xcf file", 13);
    out.append('\0');
    put_be32(out, static_cast<std::uint32_t>(document.size.width()));
    put_be32(out, static_cast<std::uint32_t>(document.size.height()));
    put_be32(out, 0); /* RGB */
    {
        QByteArray compression(1, char(document.compress ? 1 : 0));
        xcf_property(out, PROP_COMPRESSION, compression);
        QByteArray resolution;
        float dpi = static_cast<float>(document.dpi);
        std::uint32_t bits = 0;
        std::memcpy(&bits, &dpi, 4);
        put_be32(resolution, bits);
        put_be32(resolution, bits);
        xcf_property(out, PROP_RESOLUTION, resolution);
        xcf_property(out, PROP_END, QByteArray());
    }
    const qsizetype layer_table = out.size();
    for (std::size_t i = 0; i <= layers.size(); ++i)
        put_be32(out, 0);
    put_be32(out, 0); /* no channels */

    for (std::size_t index = 0; index < layers.size(); ++index) {
        const DocumentLayer &layer = *layers[index];
        const QImage image = straight(layer.image);
        const int w = image.width(), h = image.height();
        set_be32(out, layer_table + static_cast<qsizetype>(index) * 4, static_cast<std::uint32_t>(out.size()));
        put_be32(out, static_cast<std::uint32_t>(w));
        put_be32(out, static_cast<std::uint32_t>(h));
        put_be32(out, 1); /* RGBA */
        xcf_string(out, layer.name);
        QByteArray value;
        put_be32(value, static_cast<std::uint32_t>(std::clamp(static_cast<int>(std::lround(layer.opacity * 255.0)), 0, 255)));
        xcf_property(out, PROP_OPACITY, value);
        value.clear();
        put_be32(value, 0);
        xcf_property(out, PROP_MODE, value);
        value.clear();
        put_be32(value, layer.visible ? 1 : 0);
        xcf_property(out, PROP_VISIBLE, value);
        value.clear();
        put_be32(value, static_cast<std::uint32_t>(layer.offset.x()));
        put_be32(value, static_cast<std::uint32_t>(layer.offset.y()));
        xcf_property(out, PROP_OFFSETS, value);
        xcf_property(out, PROP_END, QByteArray());
        const qsizetype hierarchy_pointer = out.size();
        put_be32(out, 0);
        put_be32(out, 0); /* no layer mask */

        set_be32(out, hierarchy_pointer, static_cast<std::uint32_t>(out.size()));
        put_be32(out, static_cast<std::uint32_t>(w));
        put_be32(out, static_cast<std::uint32_t>(h));
        put_be32(out, 4);
        const qsizetype level_pointer = out.size();
        put_be32(out, 0);
        put_be32(out, 0);

        set_be32(out, level_pointer, static_cast<std::uint32_t>(out.size()));
        put_be32(out, static_cast<std::uint32_t>(w));
        put_be32(out, static_cast<std::uint32_t>(h));
        const int tiles_x = (w + kTile - 1) / kTile, tiles_y = (h + kTile - 1) / kTile;
        const qsizetype tile_table = out.size();
        for (int i = 0; i <= tiles_x * tiles_y; ++i)
            put_be32(out, 0);

        int tile_index = 0;
        std::vector<std::uint8_t> channel;
        for (int ty = 0; ty < tiles_y; ++ty) {
            for (int tx = 0; tx < tiles_x; ++tx, ++tile_index) {
                set_be32(out, tile_table + static_cast<qsizetype>(tile_index) * 4,
                         static_cast<std::uint32_t>(out.size()));
                const int x0 = tx * kTile, y0 = ty * kTile;
                const int tw = std::min(kTile, w - x0), th = std::min(kTile, h - y0);
                if (!document.compress) {
                    for (int y = 0; y < th; ++y) {
                        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y0 + y)) + x0;
                        for (int x = 0; x < tw; ++x) {
                            out.append(char(qRed(row[x])));
                            out.append(char(qGreen(row[x])));
                            out.append(char(qBlue(row[x])));
                            out.append(char(qAlpha(row[x])));
                        }
                    }
                    continue;
                }
                channel.resize(static_cast<std::size_t>(tw) * static_cast<std::size_t>(th));
                for (int c = 0; c < 4; ++c) {
                    std::size_t at = 0;
                    for (int y = 0; y < th; ++y) {
                        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y0 + y)) + x0;
                        for (int x = 0; x < tw; ++x)
                            channel[at++] = static_cast<std::uint8_t>(
                                c == 0 ? qRed(row[x]) : c == 1 ? qGreen(row[x])
                                       : c == 2 ? qBlue(row[x]) : qAlpha(row[x]));
                    }
                    xcf_rle_channel(channel.data(), static_cast<int>(channel.size()), out);
                }
            }
        }
        if (out.size() > 0x7FFFFFF0) {
            if (error)
                *error = QStringLiteral("The XCF file would exceed 2 GB; export fewer or smaller layers.");
            return false;
        }
    }
    return write_file(path, out, error);
}

/* ── OpenRaster ────────────────────────────────────────────────────────── */

class StoredZip {
public:
    void add(const QString &name, const QByteArray &data)
    {
        const QByteArray encoded = name.toUtf8();
        const std::uint32_t crc = crc32(data);
        Entry entry{encoded, crc, static_cast<std::uint32_t>(data.size()),
                    static_cast<std::uint32_t>(out_.size())};
        const bool utf8 = encoded != name.toLatin1();
        put_le32(out_, 0x04034b50);
        put_le16(out_, 20);
        put_le16(out_, utf8 ? 0x0800 : 0);
        put_le16(out_, 0);       /* stored */
        put_le16(out_, dos_time_);
        put_le16(out_, dos_date_);
        put_le32(out_, crc);
        put_le32(out_, entry.size);
        put_le32(out_, entry.size);
        put_le16(out_, static_cast<std::uint32_t>(encoded.size()));
        put_le16(out_, 0);
        out_.append(encoded);
        out_.append(data);
        entry.utf8 = utf8;
        entries_.push_back(entry);
    }

    QByteArray finish()
    {
        const std::uint32_t directory = static_cast<std::uint32_t>(out_.size());
        for (const Entry &entry : entries_) {
            put_le32(out_, 0x02014b50);
            put_le16(out_, 20);
            put_le16(out_, 20);
            put_le16(out_, entry.utf8 ? 0x0800 : 0);
            put_le16(out_, 0);
            put_le16(out_, dos_time_);
            put_le16(out_, dos_date_);
            put_le32(out_, entry.crc);
            put_le32(out_, entry.size);
            put_le32(out_, entry.size);
            put_le16(out_, static_cast<std::uint32_t>(entry.name.size()));
            put_le16(out_, 0);
            put_le16(out_, 0);
            put_le16(out_, 0);
            put_le16(out_, 0);
            put_le32(out_, 0);
            put_le32(out_, entry.offset);
            out_.append(entry.name);
        }
        const std::uint32_t directory_size = static_cast<std::uint32_t>(out_.size()) - directory;
        put_le32(out_, 0x06054b50);
        put_le16(out_, 0);
        put_le16(out_, 0);
        put_le16(out_, static_cast<std::uint32_t>(entries_.size()));
        put_le16(out_, static_cast<std::uint32_t>(entries_.size()));
        put_le32(out_, directory_size);
        put_le32(out_, directory);
        put_le16(out_, 0);
        return out_;
    }

    StoredZip()
    {
        const QDateTime now = QDateTime::currentDateTime();
        dos_time_ = static_cast<std::uint32_t>((now.time().hour() << 11) | (now.time().minute() << 5) |
                                               (now.time().second() / 2));
        dos_date_ = static_cast<std::uint32_t>(((std::max(1980, now.date().year()) - 1980) << 9) |
                                               (now.date().month() << 5) | now.date().day());
    }

private:
    struct Entry {
        QByteArray name;
        std::uint32_t crc = 0, size = 0, offset = 0;
        bool utf8 = false;
    };
    QByteArray out_;
    std::vector<Entry> entries_;
    std::uint32_t dos_time_ = 0, dos_date_ = 0;
};

QByteArray png_bytes(const QImage &image, int quality)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, "png");
    writer.setQuality(quality);
    writer.write(image);
    return bytes;
}

QString xml_escape(const QString &text)
{
    QString escaped = text.toHtmlEscaped();
    escaped.replace(QLatin1Char('\''), QStringLiteral("&apos;"));
    return escaped;
}

bool write_ora(const QString &path, const LayeredDocument &document, QString *error)
{
    const int png_quality = document.compress ? 30 : 90;
    StoredZip zip;
    zip.add(QStringLiteral("mimetype"), QByteArrayLiteral("image/openraster"));

    QString stack = QStringLiteral(
        "<?xml version='1.0' encoding='UTF-8'?>\n"
        "<image version=\"0.0.5\" w=\"%1\" h=\"%2\" xres=\"%3\" yres=\"%3\">\n <stack>\n")
        .arg(document.size.width()).arg(document.size.height()).arg(qRound(document.dpi));
    int index = 0;
    std::vector<std::pair<QString, QByteArray>> files;
    for (auto it = document.layers.rbegin(); it != document.layers.rend(); ++it) {
        if (it->image.isNull())
            continue;
        const QString src = QStringLiteral("data/layer%1.png").arg(index++);
        files.emplace_back(src, png_bytes(straight(it->image), png_quality));
        stack += QStringLiteral("  <layer name=\"%1\" src=\"%2\" x=\"%3\" y=\"%4\" opacity=\"%5\" "
                                "visibility=\"%6\" composite-op=\"svg:src-over\"/>\n")
                     .arg(xml_escape(it->name), src)
                     .arg(it->offset.x()).arg(it->offset.y())
                     .arg(std::clamp(it->opacity, 0.0, 1.0), 0, 'f', 3)
                     .arg(it->visible ? QStringLiteral("visible") : QStringLiteral("hidden"));
    }
    stack += QStringLiteral(" </stack>\n</image>\n");
    zip.add(QStringLiteral("stack.xml"), stack.toUtf8());
    for (const auto &file : files)
        zip.add(file.first, file.second);

    QImage composite = document.composite.isNull()
        ? QImage(document.size, QImage::Format_ARGB32) : straight(document.composite);
    if (document.composite.isNull())
        composite.fill(Qt::transparent);
    zip.add(QStringLiteral("mergedimage.png"), png_bytes(composite, png_quality));
    zip.add(QStringLiteral("Thumbnails/thumbnail.png"),
            png_bytes(composite.scaled(256, 256, Qt::KeepAspectRatio, Qt::SmoothTransformation), 50));
    return write_file(path, zip.finish(), error);
}

} // namespace

std::uint32_t crc32(const QByteArray &data, std::uint32_t crc)
{
    static const auto table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t n = 0; n < 256; ++n) {
            std::uint32_t c = n;
            for (int k = 0; k < 8; ++k)
                c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            values[n] = c;
        }
        return values;
    }();
    crc = ~crc;
    for (const char byte : data)
        crc = table[(crc ^ static_cast<std::uint8_t>(byte)) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

std::unique_ptr<AnimationWriter> make_animation_writer(AnimationFormat format)
{
    switch (format) {
    case AnimationFormat::Gif: return std::make_unique<GifWriter>();
    case AnimationFormat::Apng: return std::make_unique<ApngWriter>();
    case AnimationFormat::WebP:
#if defined(FXM_HAVE_FFMPEG) && FXM_HAVE_FFMPEG
        return std::make_unique<WebpWriter>();
#else
        return nullptr;
#endif
    }
    return nullptr;
}

bool animated_webp_available()
{
#if defined(FXM_HAVE_FFMPEG) && FXM_HAVE_FFMPEG
    return avcodec_find_encoder_by_name("libwebp_anim") != nullptr;
#else
    return false;
#endif
}

QByteArray encode_gif_frame(const QImage &frame, const AnimationOptions &options)
{
    QByteArray out;
    append_gif_header(out, frame.size(), 0, false);
    append_gif_frame(out, frame, options, 0, false);
    out.append(char(0x3B));
    return out;
}

bool write_layered(LayeredFormat format, const QString &path,
                   const LayeredDocument &document, QString *error)
{
    switch (format) {
    case LayeredFormat::Psd: return write_psd(path, document, error);
    case LayeredFormat::Xcf: return write_xcf(path, document, error);
    case LayeredFormat::OpenRaster: return write_ora(path, document, error);
    }
    return false;
}

} // namespace fxm::image_writers
