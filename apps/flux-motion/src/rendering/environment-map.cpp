#include "environment-map.h"

#include <QByteArray>
#include <QFile>
#include <QImage>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

namespace fxm::environment {
namespace {

constexpr int kMaxWidth = 2048;
constexpr int kMinWidth = 64;
constexpr int kSmallestMipWidth = 4;
constexpr double kPi = 3.14159265358979323846;

struct FloatImage {
    int width = 0;
    int height = 0;
    std::vector<float> rgb; /* width * height * 3, linear */
};

std::uint16_t float_to_half(float value)
{
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    const std::uint32_t sign = (bits >> 16) & 0x8000u;
    const int exponent = static_cast<int>((bits >> 23) & 0xFFu) - 127 + 15;
    std::uint32_t mantissa = bits & 0x7FFFFFu;
    if (((bits >> 23) & 0xFFu) == 0xFFu) /* Inf / NaN */
        return static_cast<std::uint16_t>(sign | 0x7C00u | (mantissa ? 0x200u : 0u));
    if (exponent >= 31) /* overflow: clamp to the largest finite half */
        return static_cast<std::uint16_t>(sign | 0x7BFFu);
    if (exponent <= 0) {
        if (exponent < -10)
            return static_cast<std::uint16_t>(sign);
        mantissa |= 0x800000u;
        const int shift = 14 - exponent;
        std::uint32_t half = mantissa >> shift;
        if ((mantissa >> (shift - 1)) & 1u)
            ++half;
        return static_cast<std::uint16_t>(sign | half);
    }
    std::uint32_t half = sign | (static_cast<std::uint32_t>(exponent) << 10) |
                         (mantissa >> 13);
    if (mantissa & 0x1000u)
        ++half; /* round to nearest; carry into the exponent is correct */
    return static_cast<std::uint16_t>(half);
}

float srgb_to_linear(float c)
{
    return c <= 0.04045f ? c / 12.92f
                         : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

/* Radiance RGBE decoder (flat and run-length-encoded scanlines). */
bool decode_radiance_hdr(const QByteArray &data, FloatImage &out,
                         QString *error)
{
    const auto *bytes = reinterpret_cast<const unsigned char *>(data.constData());
    const std::size_t size = static_cast<std::size_t>(data.size());
    std::size_t pos = 0;
    auto read_line = [&](std::string &line) {
        line.clear();
        while (pos < size && bytes[pos] != '\n')
            line.push_back(static_cast<char>(bytes[pos++]));
        if (pos >= size)
            return false;
        ++pos;
        return true;
    };

    std::string line;
    if (!read_line(line) || line.rfind("#?", 0) != 0) {
        if (error) *error = QStringLiteral("not a Radiance HDR file");
        return false;
    }
    bool format_ok = false;
    while (read_line(line)) {
        if (line.empty())
            break;
        if (line.find("32-bit_rle_rgbe") != std::string::npos)
            format_ok = true;
    }
    if (!format_ok || !read_line(line)) {
        if (error) *error = QStringLiteral("unsupported HDR pixel format");
        return false;
    }
    char y_sign = 0, x_sign = 0;
    int height = 0, width = 0;
    if (std::sscanf(line.c_str(), "%cY %d %cX %d", &y_sign, &height, &x_sign,
                    &width) != 4 ||
        width <= 0 || height <= 0 || width > 65536 || height > 65536) {
        if (error) *error = QStringLiteral("unsupported HDR orientation");
        return false;
    }

    out.width = width;
    out.height = height;
    out.rgb.assign(static_cast<std::size_t>(width) * height * 3, 0.0f);
    std::vector<unsigned char> scan(static_cast<std::size_t>(width) * 4);

    for (int y = 0; y < height; ++y) {
        if (pos + 4 > size) {
            if (error) *error = QStringLiteral("truncated HDR data");
            return false;
        }
        const bool rle = width >= 8 && width < 32768 && bytes[pos] == 2 &&
            bytes[pos + 1] == 2 && (bytes[pos + 2] & 0x80u) == 0;
        if (rle) {
            if (((bytes[pos + 2] << 8) | bytes[pos + 3]) != width) {
                if (error) *error = QStringLiteral("corrupt HDR scanline");
                return false;
            }
            pos += 4;
            for (int channel = 0; channel < 4; ++channel) {
                int x = 0;
                while (x < width) {
                    if (pos >= size) {
                        if (error) *error = QStringLiteral("truncated HDR data");
                        return false;
                    }
                    int count = bytes[pos++];
                    if (count > 128) {
                        count -= 128;
                        if (pos >= size || x + count > width) {
                            if (error) *error = QStringLiteral("corrupt HDR run");
                            return false;
                        }
                        const unsigned char value = bytes[pos++];
                        for (int i = 0; i < count; ++i)
                            scan[static_cast<std::size_t>(x++) * 4 + channel] = value;
                    } else {
                        if (count == 0 || pos + count > size ||
                            x + count > width) {
                            if (error) *error = QStringLiteral("corrupt HDR run");
                            return false;
                        }
                        for (int i = 0; i < count; ++i)
                            scan[static_cast<std::size_t>(x++) * 4 + channel] =
                                bytes[pos++];
                    }
                }
            }
        } else {
            const std::size_t need = static_cast<std::size_t>(width) * 4;
            if (pos + need > size) {
                if (error) *error = QStringLiteral("truncated HDR data");
                return false;
            }
            std::memcpy(scan.data(), bytes + pos, need);
            pos += need;
        }
        /* Rows are stored top to bottom for "-Y"; flip for "+Y". */
        const int row = y_sign == '-' ? y : height - 1 - y;
        for (int x = 0; x < width; ++x) {
            const unsigned char *rgbe = &scan[static_cast<std::size_t>(x) * 4];
            float *dst = &out.rgb[(static_cast<std::size_t>(row) * width +
                                   (x_sign == '+' ? x : width - 1 - x)) * 3];
            if (rgbe[3] == 0) {
                dst[0] = dst[1] = dst[2] = 0.0f;
            } else {
                const float scale = std::ldexp(1.0f, static_cast<int>(rgbe[3]) - 136);
                dst[0] = rgbe[0] * scale;
                dst[1] = rgbe[1] * scale;
                dst[2] = rgbe[2] * scale;
            }
        }
    }
    return true;
}

bool decode_qt_image(const QByteArray &data, FloatImage &out, QString *error)
{
    QImage image;
    if (!image.loadFromData(data)) {
        if (error) *error = QStringLiteral("unsupported image format");
        return false;
    }
    image = image.convertToFormat(QImage::Format_RGBA8888);
    out.width = image.width();
    out.height = image.height();
    if (out.width <= 0 || out.height <= 0)
        return false;
    out.rgb.resize(static_cast<std::size_t>(out.width) * out.height * 3);
    std::array<float, 256> lut {};
    for (int i = 0; i < 256; ++i)
        lut[static_cast<std::size_t>(i)] = srgb_to_linear(i / 255.0f);
    for (int y = 0; y < out.height; ++y) {
        const uchar *src = image.constScanLine(y);
        float *dst = &out.rgb[static_cast<std::size_t>(y) * out.width * 3];
        for (int x = 0; x < out.width; ++x) {
            dst[x * 3 + 0] = lut[src[x * 4 + 0]];
            dst[x * 3 + 1] = lut[src[x * 4 + 1]];
            dst[x * 3 + 2] = lut[src[x * 4 + 2]];
        }
    }
    return true;
}

/* Box-filters the source into a (width x height) image. */
FloatImage resample(const FloatImage &source, int width, int height)
{
    FloatImage result;
    result.width = width;
    result.height = height;
    result.rgb.assign(static_cast<std::size_t>(width) * height * 3, 0.0f);
    for (int y = 0; y < height; ++y) {
        const int y0 = static_cast<int>(static_cast<long long>(y) * source.height / height);
        const int y1 = std::max(y0 + 1, static_cast<int>(
            static_cast<long long>(y + 1) * source.height / height));
        for (int x = 0; x < width; ++x) {
            const int x0 = static_cast<int>(static_cast<long long>(x) * source.width / width);
            const int x1 = std::max(x0 + 1, static_cast<int>(
                static_cast<long long>(x + 1) * source.width / width));
            double r = 0.0, g = 0.0, b = 0.0;
            int n = 0;
            for (int sy = y0; sy < std::min(y1, source.height); ++sy) {
                for (int sx = x0; sx < std::min(x1, source.width); ++sx) {
                    const float *p = &source.rgb[(static_cast<std::size_t>(sy) *
                                                  source.width + sx) * 3];
                    r += p[0]; g += p[1]; b += p[2];
                    ++n;
                }
            }
            n = std::max(n, 1);
            float *dst = &result.rgb[(static_cast<std::size_t>(y) * width + x) * 3];
            dst[0] = static_cast<float>(r / n);
            dst[1] = static_cast<float>(g / n);
            dst[2] = static_cast<float>(b / n);
        }
    }
    return result;
}

EnvironmentImage::Level to_half_level(const FloatImage &image)
{
    EnvironmentImage::Level level;
    level.width = image.width;
    level.height = image.height;
    level.texels.resize(static_cast<std::size_t>(image.width) * image.height * 4);
    const std::uint16_t one = float_to_half(1.0f);
    for (std::size_t i = 0, n = static_cast<std::size_t>(image.width) * image.height;
         i < n; ++i) {
        /* Half floats top out near 65504; clamp so the sun cannot become Inf. */
        for (int c = 0; c < 3; ++c)
            level.texels[i * 4 + c] = float_to_half(
                std::clamp(image.rgb[i * 3 + c], 0.0f, 60000.0f));
        level.texels[i * 4 + 3] = one;
    }
    return level;
}

FloatImage halve(const FloatImage &source)
{
    return resample(source, std::max(1, source.width / 2),
                    std::max(1, source.height / 2));
}

/* Real spherical-harmonic basis, bands 0-2. */
std::array<double, 9> sh_basis(double x, double y, double z)
{
    return {0.282095,
            0.488603 * y, 0.488603 * z, 0.488603 * x,
            1.092548 * x * y, 1.092548 * y * z,
            0.315392 * (3.0 * z * z - 1.0),
            1.092548 * x * z, 0.546274 * (x * x - y * y)};
}

void equirect_direction(double u, double v, double &x, double &y, double &z)
{
    const double phi = (u - 0.5) * 2.0 * kPi;
    const double theta = v * kPi;
    x = std::sin(theta) * std::sin(phi);
    z = std::sin(theta) * std::cos(phi);
    y = -std::cos(theta);
}

EnvironmentImage::Level build_irradiance(const FloatImage &source)
{
    std::array<std::array<double, 3>, 9> coefficients {};
    const double d_theta = kPi / source.height;
    const double d_phi = 2.0 * kPi / source.width;
    for (int py = 0; py < source.height; ++py) {
        const double v = (py + 0.5) / source.height;
        const double weight = std::sin(v * kPi) * d_theta * d_phi;
        for (int px = 0; px < source.width; ++px) {
            double x, y, z;
            equirect_direction((px + 0.5) / source.width, v, x, y, z);
            const auto basis = sh_basis(x, y, z);
            const float *p = &source.rgb[(static_cast<std::size_t>(py) *
                                          source.width + px) * 3];
            for (int i = 0; i < 9; ++i)
                for (int c = 0; c < 3; ++c)
                    coefficients[static_cast<std::size_t>(i)][static_cast<std::size_t>(c)] +=
                        p[c] * basis[static_cast<std::size_t>(i)] * weight;
        }
    }
    /* Cosine-lobe convolution per band; dividing by pi gives average radiance. */
    const std::array<double, 9> band_scale {
        1.0, 2.0 / 3.0, 2.0 / 3.0, 2.0 / 3.0,
        0.25, 0.25, 0.25, 0.25, 0.25};

    FloatImage irradiance;
    irradiance.width = 32;
    irradiance.height = 16;
    irradiance.rgb.resize(static_cast<std::size_t>(irradiance.width) *
                          irradiance.height * 3);
    for (int py = 0; py < irradiance.height; ++py) {
        for (int px = 0; px < irradiance.width; ++px) {
            double x, y, z;
            equirect_direction((px + 0.5) / irradiance.width,
                               (py + 0.5) / irradiance.height, x, y, z);
            const auto basis = sh_basis(x, y, z);
            for (int c = 0; c < 3; ++c) {
                double value = 0.0;
                for (int i = 0; i < 9; ++i)
                    value += coefficients[static_cast<std::size_t>(i)][static_cast<std::size_t>(c)] *
                             basis[static_cast<std::size_t>(i)] *
                             band_scale[static_cast<std::size_t>(i)];
                irradiance.rgb[(static_cast<std::size_t>(py) * irradiance.width + px) * 3 +
                               static_cast<std::size_t>(c)] =
                    static_cast<float>(std::max(0.0, value));
            }
        }
    }
    return to_half_level(irradiance);
}

} // namespace

std::shared_ptr<EnvironmentImage> load_environment_image(const QString &path,
                                                         QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) *error = QStringLiteral("cannot open file");
        return nullptr;
    }
    /* Guard against absurd files; a 16k RGBE panorama is well below this. */
    if (file.size() > (512ll << 20)) {
        if (error) *error = QStringLiteral("file too large");
        return nullptr;
    }
    const QByteArray data = file.readAll();

    FloatImage decoded;
    const bool is_hdr = data.startsWith("#?");
    if (is_hdr ? !decode_radiance_hdr(data, decoded, error)
               : !decode_qt_image(data, decoded, error))
        return nullptr;

    int width = kMinWidth;
    while (width * 2 <= std::min(decoded.width, kMaxWidth))
        width *= 2;
    const int height = std::max(kMinWidth / 2, width / 2);
    FloatImage base = (decoded.width == width && decoded.height == height)
        ? std::move(decoded) : resample(decoded, width, height);

    auto result = std::make_shared<EnvironmentImage>();
    FloatImage irradiance_source;
    FloatImage level = base;
    bool irradiance_taken = false;
    while (true) {
        result->radiance.push_back(to_half_level(level));
        if (!irradiance_taken && level.width <= 64) {
            irradiance_source = level;
            irradiance_taken = true;
        }
        if (level.width <= kSmallestMipWidth)
            break;
        level = halve(level);
    }
    if (!irradiance_taken)
        irradiance_source = level;
    result->irradiance = build_irradiance(irradiance_source);
    return result;
}

} // namespace fxm::environment
