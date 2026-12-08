#include "fxm-material-preview.h"

#include "fxm-canvas-background.h"
#include "layer-model.h"
#include "title-assets.h"

#include <QButtonGroup>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QImageReader>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QToolButton>
#include <QVector3D>

#include <algorithm>
#include <cmath>
#include <vector>

namespace fxm::ui {

namespace {

constexpr int kGripHeight = 10;
constexpr int kMinPictureHeight = 110;
constexpr int kMaxPictureHeight = 420;
constexpr int kMaxTextureEdge = 512;

const char *const kShapeKey = "TitleEditorLayout/materialPreviewShape";
const char *const kHeightKey = "TitleEditorLayout/materialPreviewHeight";

QImage load_texture(const QString &path)
{
    if (path.isEmpty())
        return {};
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (size.isValid() &&
        std::max(size.width(), size.height()) > kMaxTextureEdge)
        reader.setScaledSize(size.scaled(kMaxTextureEdge, kMaxTextureEdge,
                                         Qt::KeepAspectRatio));
    QImage image = reader.read();
    if (!image.isNull() &&
        std::max(image.width(), image.height()) > kMaxTextureEdge)
        image = image.scaled(kMaxTextureEdge, kMaxTextureEdge,
                             Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image.convertToFormat(QImage::Format_ARGB32);
}

QString file_key(const QString &path)
{
    if (path.isEmpty())
        return {};
    return path + QLatin1Char('@') + QString::number(
        QFileInfo(path).lastModified().toMSecsSinceEpoch());
}

struct Rgb {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
};

Rgb operator+(Rgb a, Rgb b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
Rgb operator*(Rgb a, Rgb b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }
Rgb operator*(Rgb a, float s) { return {a.r * s, a.g * s, a.b * s}; }
Rgb gray(float v) { return {v, v, v}; }
Rgb mix(Rgb a, Rgb b, float t) { return a * (1.0f - t) + b * t; }
Rgb rgb_of(const QColor &c)
{
    return {static_cast<float>(c.redF()), static_cast<float>(c.greenF()),
            static_cast<float>(c.blueF())};
}
float mixf(float a, float b, float t) { return a + (b - a) * t; }

/* Bilinear, repeating outside [0, 1]. */
QColor sample(const QImage &image, float u, float v)
{
    auto wrap = [](float x) {
        return x >= -0.001f && x <= 1.001f ? std::clamp(x, 0.0f, 1.0f)
                                           : x - std::floor(x);
    };
    const float x = wrap(u) * (image.width() - 1);
    const float y = wrap(v) * (image.height() - 1);
    const int x0 = static_cast<int>(x);
    const int y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, image.width() - 1);
    const int y1 = std::min(y0 + 1, image.height() - 1);
    const float fx = x - x0;
    const float fy = y - y0;
    const QRgb p[4] = {image.pixel(x0, y0), image.pixel(x1, y0),
                       image.pixel(x0, y1), image.pixel(x1, y1)};
    const float w[4] = {(1 - fx) * (1 - fy), fx * (1 - fy),
                        (1 - fx) * fy, fx * fy};
    float r = 0, g = 0, b = 0, a = 0;
    for (int i = 0; i < 4; ++i) {
        r += qRed(p[i]) * w[i];
        g += qGreen(p[i]) * w[i];
        b += qBlue(p[i]) * w[i];
        a += qAlpha(p[i]) * w[i];
    }
    return QColor::fromRgbF(std::min(1.0f, r / 255.0f),
                            std::min(1.0f, g / 255.0f),
                            std::min(1.0f, b / 255.0f),
                            std::min(1.0f, a / 255.0f));
}

/* World space of the preview: +y up, the camera looks towards -z. */
const QVector3D kCameraPosition(0.0f, 2.9f, 5.2f);
const QVector3D kCameraTarget(0.0f, 0.95f, 0.0f);
constexpr float kFieldOfView = 26.0f;
constexpr float kCubeHalf = 0.74f;
constexpr float kCubeYaw = 0.62f;
const QVector3D kSphereCentre(0.0f, 1.0f, 0.0f);

struct Camera {
    QVector3D forward;
    QVector3D right;
    QVector3D up;
    float half_height = 0.0f;
    float half_width = 0.0f;
    /* Lens shift on the image plane. */
    float shift_x = 0.0f;
    float shift_y = 0.0f;

    explicit Camera(float aspect)
    {
        forward = (kCameraTarget - kCameraPosition).normalized();
        right = QVector3D::crossProduct(forward, QVector3D(0, 1, 0))
                    .normalized();
        up = QVector3D::crossProduct(right, forward);
        half_height = std::tan(kFieldOfView * 0.5f * 3.14159265f / 180.0f);
        half_width = half_height * aspect;
    }

    /* x and y in [-1, 1], y up. */
    QVector3D ray(float x, float y) const
    {
        return (forward + right * (shift_x + x * half_width) +
                up * (shift_y + y * half_height))
            .normalized();
    }

    QPointF project(const QVector3D &point) const
    {
        const QVector3D d = point - kCameraPosition;
        const float z = QVector3D::dotProduct(d, forward);
        return {QVector3D::dotProduct(d, right) / z,
                QVector3D::dotProduct(d, up) / z};
    }

    /* Zooms and shifts the lens so the cube covers the screen height the
     * sphere does, in the same place. Perspective and floor stay as they are. */
    void frame_cube()
    {
        float low_x = 1.0e9f, low_y = 1.0e9f;
        float high_x = -1.0e9f, high_y = -1.0e9f;
        const float cs = std::cos(kCubeYaw);
        const float sn = std::sin(kCubeYaw);
        for (int i = 0; i < 8; ++i) {
            const float x = i & 1 ? kCubeHalf : -kCubeHalf;
            const float z = i & 4 ? kCubeHalf : -kCubeHalf;
            const QPointF p = project(QVector3D(
                x * cs + z * sn, i & 2 ? 2.0f * kCubeHalf : 0.0f,
                -x * sn + z * cs));
            low_x = std::min(low_x, static_cast<float>(p.x()));
            high_x = std::max(high_x, static_cast<float>(p.x()));
            low_y = std::min(low_y, static_cast<float>(p.y()));
            high_y = std::max(high_y, static_cast<float>(p.y()));
        }
        const float distance = (kSphereCentre - kCameraPosition).length();
        const float sphere_height =
            2.0f * std::tan(std::asin(1.0f / distance));
        const float scale = (high_y - low_y) / sphere_height;
        const QPointF sphere = project(kSphereCentre);
        shift_x = (low_x + high_x) * 0.5f -
                  static_cast<float>(sphere.x()) * scale;
        shift_y = (low_y + high_y) * 0.5f -
                  static_cast<float>(sphere.y()) * scale;
        half_width *= scale;
        half_height *= scale;
    }
};

struct Hit {
    float distance = 0.0f;
    QVector3D position;
    QVector3D normal;
    QVector3D tangent_u;
    QVector3D tangent_v;
    float u = 0.0f;
    float v = 0.0f;
};

struct Object {
    MaterialPreview::Shape shape = MaterialPreview::Sphere;
    const Camera *camera = nullptr;
    float card_half_width = 1.0f;
    float card_half_height = 1.0f;

    bool intersect(const QVector3D &origin, const QVector3D &direction,
                   Hit &hit) const
    {
        if (shape == MaterialPreview::Sphere) {
            const QVector3D o = origin - kSphereCentre;
            const float b = QVector3D::dotProduct(o, direction);
            const float c = o.lengthSquared() - 1.0f;
            const float h = b * b - c;
            if (h < 0.0f)
                return false;
            const float t = -b - std::sqrt(h);
            if (t <= 0.001f)
                return false;
            hit.distance = t;
            hit.position = origin + direction * t;
            hit.normal = (hit.position - kSphereCentre).normalized();
            const float angle = std::atan2(hit.normal.x(), hit.normal.z());
            hit.u = angle / 6.2831853f + 0.5f;
            hit.v = std::acos(std::clamp(hit.normal.y(), -1.0f, 1.0f)) /
                    3.14159265f;
            hit.tangent_u = QVector3D(std::cos(angle), 0, -std::sin(angle));
            hit.tangent_v =
                QVector3D::crossProduct(hit.tangent_u, hit.normal);
            if (hit.tangent_v.y() > 0.0f)
                hit.tangent_v = -hit.tangent_v;
            return true;
        }
        if (shape == MaterialPreview::Cube) {
            const float cs = std::cos(kCubeYaw);
            const float sn = std::sin(kCubeYaw);
            const QVector3D axes[3] = {QVector3D(cs, 0, -sn),
                                       QVector3D(0, 1, 0),
                                       QVector3D(sn, 0, cs)};
            const QVector3D o = origin - QVector3D(0, kCubeHalf, 0);
            float near_t = -1.0e9f;
            float far_t = 1.0e9f;
            int axis = 0;
            float side = 1.0f;
            float local_o[3], local_d[3];
            for (int i = 0; i < 3; ++i) {
                local_o[i] = QVector3D::dotProduct(o, axes[i]);
                local_d[i] = QVector3D::dotProduct(direction, axes[i]);
                const float d = std::abs(local_d[i]) < 1.0e-6f ? 1.0e-6f
                                                               : local_d[i];
                float t0 = (-kCubeHalf - local_o[i]) / d;
                float t1 = (kCubeHalf - local_o[i]) / d;
                if (t0 > t1)
                    std::swap(t0, t1);
                if (t0 > near_t) {
                    near_t = t0;
                    axis = i;
                    side = d > 0.0f ? -1.0f : 1.0f;
                }
                far_t = std::min(far_t, t1);
            }
            if (near_t > far_t || near_t <= 0.001f)
                return false;
            hit.distance = near_t;
            hit.position = origin + direction * near_t;
            hit.normal = axes[axis] * side;
            if (axis == 1) {
                hit.tangent_u = axes[0];
                hit.tangent_v = axes[2] * side;
            } else {
                hit.tangent_u = axis == 0 ? axes[2] * -side : axes[0] * side;
                hit.tangent_v = QVector3D(0, -1, 0);
            }
            const QVector3D local = hit.position - QVector3D(0, kCubeHalf, 0);
            hit.u = QVector3D::dotProduct(local, hit.tangent_u) /
                    (2.0f * kCubeHalf) + 0.5f;
            hit.v = QVector3D::dotProduct(local, hit.tangent_v) /
                    (2.0f * kCubeHalf) + 0.5f;
            return true;
        }
        /* The card faces the camera squarely. */
        const QVector3D normal = -camera->forward;
        const float facing = QVector3D::dotProduct(direction, normal);
        if (std::abs(facing) < 1.0e-6f)
            return false;
        const float t = QVector3D::dotProduct(kCameraTarget - origin, normal) /
                        facing;
        if (t <= 0.001f)
            return false;
        const QVector3D position = origin + direction * t;
        const QVector3D local = position - kCameraTarget;
        const float x = QVector3D::dotProduct(local, camera->right);
        const float y = QVector3D::dotProduct(local, camera->up);
        if (std::abs(x) > card_half_width || std::abs(y) > card_half_height)
            return false;
        hit.distance = t;
        hit.position = position;
        hit.normal = normal;
        hit.tangent_u = camera->right;
        hit.tangent_v = -camera->up;
        hit.u = x / (2.0f * card_half_width) + 0.5f;
        hit.v = 0.5f - y / (2.0f * card_half_height);
        return true;
    }
};

const QVector3D kKeyDirection = QVector3D(-0.55f, 0.72f, 0.55f).normalized();

/* Fraction of the key light that reaches a floor point. */
float key_visibility(const Object &object, const QVector3D &point)
{
    const QVector3D side =
        QVector3D::crossProduct(kKeyDirection, QVector3D(0, 1, 0))
            .normalized();
    const QVector3D other = QVector3D::crossProduct(side, kKeyDirection);
    constexpr int kSamples = 12;
    int clear = 0;
    Hit hit;
    for (int i = 0; i < kSamples; ++i) {
        const float radius = 0.11f * std::sqrt((i + 0.5f) / kSamples);
        const float angle = i * 2.39996323f;
        const QVector3D direction =
            (kKeyDirection + side * (radius * std::cos(angle)) +
             other * (radius * std::sin(angle))).normalized();
        if (!object.intersect(point, direction, hit))
            ++clear;
    }
    return static_cast<float>(clear) / kSamples;
}

/* Procedural studio environment: a soft sky over a dim floor, with two soft
 * boxes whose edges widen with roughness. */
float environment_radiance(const QVector3D &direction, float roughness)
{
    const float blur = std::clamp(roughness, 0.0f, 1.0f);
    const float t = std::clamp(
        direction.y() / (0.08f + blur) * 0.5f + 0.5f, 0.0f, 1.0f);
    float value = mixf(0.16f, 0.42f + 0.25f * std::max(0.0f, direction.y()), t);
    const float power = mixf(160.0f, 3.0f, std::sqrt(blur));
    const float strength = mixf(2.4f, 0.45f, blur);
    const QVector3D boxes[2] = {QVector3D(-0.6f, 0.55f, 0.58f).normalized(),
                                QVector3D(0.85f, 0.25f, -0.35f).normalized()};
    value += strength * std::pow(
        std::max(0.0f, QVector3D::dotProduct(direction, boxes[0])), power);
    value += strength * 0.5f * std::pow(
        std::max(0.0f, QVector3D::dotProduct(direction, boxes[1])), power);
    return value;
}

/* The preview is exposed brighter than the scene, so dark materials stay
 * readable. The curve lifts shadows and mid tones and leaves black and white
 * where they are, so highlights keep their detail. All channels get the gain
 * of the strongest one, which keeps the hue and saturation. */
Rgb exposed(Rgb color)
{
    constexpr float kLift = 2.1f;
    const float peak = std::max({color.r, color.g, color.b});
    if (peak <= 0.0f || peak >= 1.0f)
        return color;
    return color * (kLift / (1.0f + (kLift - 1.0f) * peak));
}

struct Surface {
    Rgb color;
    float alpha = 1.0f;
};

Surface shade(const MaterialPreviewState &state, const QImage &albedo,
              const std::array<QImage, 7> &maps, const Hit &hit,
              const QVector3D &view)
{
    const QColor texel = albedo.isNull() ? QColor(0xcc, 0xcc, 0xcc)
                                         : sample(albedo, hit.u, hit.v);
    Surface out;
    out.alpha = static_cast<float>(texel.alphaF());
    Rgb base = rgb_of(texel);
    if (!state.lit) {
        if (!maps[0].isNull())
            base = base * rgb_of(sample(maps[0], hit.u, hit.v));
        out.color = base;
        return out;
    }
    float metallic =
        std::clamp(static_cast<float>(state.metallic), 0.0f, 1.0f);
    float roughness =
        std::clamp(static_cast<float>(state.roughness), 0.02f, 1.0f);
    const float specular =
        std::clamp(static_cast<float>(state.specular), 0.0f, 1.0f);

    auto brightness = [&](std::size_t slot) {
        return qGray(sample(maps[slot], hit.u, hit.v).rgb()) / 255.0f;
    };
    Rgb specular_tint = gray(1.0f);
    if (!maps[0].isNull())
        base = base * rgb_of(sample(maps[0], hit.u, hit.v));
    if (!maps[1].isNull())
        specular_tint = rgb_of(sample(maps[1], hit.u, hit.v));
    if (!maps[2].isNull())
        metallic *= brightness(2);
    if (!maps[3].isNull())
        roughness = std::clamp(roughness * brightness(3), 0.02f, 1.0f);

    QVector3D normal = hit.normal;
    if (!maps[4].isNull()) {
        const QColor bump = sample(maps[4], hit.u, hit.v);
        const float strength = static_cast<float>(state.normal_strength);
        const float bx = (bump.redF() * 2.0f - 1.0f) * strength;
        const float by = (bump.greenF() * 2.0f - 1.0f) * strength;
        const float bz = std::max(
            static_cast<float>(bump.blueF()) * 2.0f - 1.0f, 0.05f);
        normal = (hit.tangent_u.normalized() * bx -
                  hit.tangent_v.normalized() * by + normal * bz).normalized();
    }

    /* Key light, matching the Parallel light response of the layer effect. */
    constexpr float kKeyIntensity = 0.54f;
    const Rgb f0 = mix(specular_tint * (0.08f * specular), base, metallic);
    const float f90 = std::clamp((f0.r + f0.g + f0.b) * 16.7f, 0.0f, 1.0f);
    const float n_dot_l =
        std::max(0.0f, QVector3D::dotProduct(normal, kKeyDirection));
    const float n_dot_v =
        std::max(0.0001f, QVector3D::dotProduct(normal, view));
    Rgb specular_light;
    Rgb diffuse_light;
    if (n_dot_l > 0.000001f) {
        const QVector3D half = (kKeyDirection + view).normalized();
        const float fresnel = std::pow(
            1.0f - std::max(0.0f, QVector3D::dotProduct(view, half)), 5.0f);
        const Rgb reflectance =
            f0 * (1.0f - fresnel) + gray(f90 * fresnel);
        diffuse_light = (gray(1.0f) + reflectance * -1.0f) *
                        (kKeyIntensity * n_dot_l);
        const float alpha = std::max(roughness * roughness, 0.002f);
        const float a2 = alpha * alpha;
        const float n_dot_h =
            std::max(0.0f, QVector3D::dotProduct(normal, half));
        const float denominator = n_dot_h * n_dot_h * (a2 - 1.0f) + 1.0f;
        const float visibility = 0.5f / std::max(
            n_dot_l * std::sqrt(n_dot_v * n_dot_v * (1.0f - a2) + a2) +
            n_dot_v * std::sqrt(n_dot_l * n_dot_l * (1.0f - a2) + a2),
            0.0001f);
        specular_light = reflectance * (kKeyIntensity * n_dot_l * visibility *
                                        a2 / (denominator * denominator));
    }

    /* Karis' fit of the split-sum environment BRDF, as in the layer effect. */
    const float rx = 1.0f - roughness;
    const float ry = 0.0425f - 0.0275f * roughness;
    const float a004 = std::min(rx * rx, std::pow(2.0f, -9.28f * n_dot_v)) *
                       rx + ry;
    const float scale = -1.04f * a004 + 1.04f - 0.572f * roughness;
    const float bias = 1.04f * a004 - 0.04f + 0.022f * roughness;
    const Rgb environment_specular =
        f0 * scale + gray(std::max(bias, 0.0f) * f90);
    const Rgb diffuse_color = base * (1.0f - metallic);

    const QVector3D reflected =
        normal * (2.0f * QVector3D::dotProduct(normal, view)) - view;
    const float irradiance = 0.25f + 0.24f * (normal.y() * 0.5f + 0.5f);
    const float glossy = environment_radiance(reflected, roughness);
    const Rgb environment =
        diffuse_color * (gray(1.0f) + environment_specular * -1.0f) *
            irradiance +
        environment_specular * glossy;

    Rgb emission = rgb_of(state.emissive) *
        (std::max(static_cast<float>(state.emissive_intensity), 0.0f) *
         static_cast<float>(state.emissive.alphaF()));
    if (!maps[5].isNull())
        emission = emission * rgb_of(sample(maps[5], hit.u, hit.v));
    if (!maps[6].isNull())
        emission = emission * brightness(6);
    out.color = exposed(diffuse_color * diffuse_light + specular_light +
                        environment + emission);
    return out;
}

/* Box-filtered checker coverage of the second colour, so distant cells fade
 * to the average instead of aliasing. */
float checker(float x, float z, float width_x, float width_z)
{
    auto integral = [](float p, float w) {
        auto triangle = [](float q) {
            const float f = q * 0.5f - std::floor(q * 0.5f);
            return 1.0f - 2.0f * std::abs(f - 0.5f);
        };
        /* Mean of the +-1 square wave of period 2 over [p - w/2, p + w/2]. */
        return (triangle(p + 0.5f * w) - triangle(p - 0.5f * w)) / w;
    };
    const float wx = std::max(width_x, 0.001f);
    const float wz = std::max(width_z, 0.001f);
    return std::clamp(0.5f - 0.5f * integral(x, wx) * integral(z, wz), 0.0f,
                      1.0f);
}

} // namespace

MaterialPreview::MaterialPreview(QWidget *parent) : QWidget(parent)
{
    QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    shape_ = static_cast<Shape>(std::clamp(
        settings.value(QLatin1String(kShapeKey), 0).toInt(), 0, 2));
    picture_height_ = std::clamp(
        settings.value(QLatin1String(kHeightKey), 170).toInt(),
        kMinPictureHeight, kMaxPictureHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(picture_height_ + kGripHeight);
    setMouseTracking(true);

    const char *icons[3] = {"material-preview-sphere.svg",
                            "material-preview-cube.svg",
                            "material-preview-flat.svg"};
    const char *tips[3] = {"Sphere", "Cube", "Flat"};
    auto *group = new QButtonGroup(this);
    for (int i = 0; i < 3; ++i) {
        auto *button = new QToolButton(this);
        button->setIcon(fxm_icon(icons[i], QColor(0xf0, 0xf0, 0xf0)));
        button->setIconSize(QSize(15, 15));
        button->setFixedSize(22, 22);
        button->setCheckable(true);
        button->setChecked(i == shape_);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolTip(QString::fromLatin1(tips[i]));
        button->setAccessibleName(QString::fromLatin1(tips[i]));
        button->setStyleSheet(QStringLiteral(
            "QToolButton{background:rgba(0,0,0,130);border:1px solid "
            "rgba(255,255,255,40);border-radius:4px;padding:0;}"
            "QToolButton:hover{border-color:rgba(255,255,255,120);}"
            "QToolButton:checked{background:palette(highlight);"
            "border-color:palette(highlight);}"));
        group->addButton(button, i);
        buttons_[i] = button;
        connect(button, &QToolButton::clicked, this, [this, i]() {
            shape_ = static_cast<Shape>(i);
            QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"))
                .setValue(QLatin1String(kShapeKey), i);
            invalidate();
        });
    }
    subscribe_canvas_background(this, [this]() { invalidate(); });
}

void MaterialPreview::set_state(const MaterialPreviewState &state)
{
    QString key = QStringLiteral("%1|%2|%3|%4|%5|%6")
        .arg(qHashBits(state.albedo.constBits(),
                       static_cast<size_t>(state.albedo.sizeInBytes())))
        .arg(file_key(state.albedo_path))
        .arg(int(state.lit) * 2 + int(state.casts_shadows))
        .arg(state.specular)
        .arg(state.metallic)
        .arg(state.roughness);
    key += QStringLiteral("|%1|%2|%3")
        .arg(state.emissive.rgba())
        .arg(state.emissive_intensity)
        .arg(state.normal_strength);
    for (const QString &map : state.maps)
        key += QLatin1Char('|') + file_key(map);
    if (key == state_key_)
        return;

    const bool albedo_path_changed =
        file_key(state.albedo_path) != file_key(state_.albedo_path) ||
        state_key_.isEmpty();
    if (state.albedo_path.isEmpty())
        albedo_ = state.albedo.convertToFormat(QImage::Format_ARGB32);
    else if (albedo_path_changed)
        albedo_ = load_texture(state.albedo_path);
    for (std::size_t i = 0; i < maps_.size(); ++i) {
        if (state_key_.isEmpty() ||
            file_key(state.maps[i]) != file_key(state_.maps[i]))
            maps_[i] = load_texture(state.maps[i]);
    }
    state_ = state;
    state_key_ = key;
    invalidate();
}

QSize MaterialPreview::sizeHint() const
{
    return {260, picture_height_ + kGripHeight};
}

QSize MaterialPreview::minimumSizeHint() const
{
    return {120, picture_height_ + kGripHeight};
}

QRect MaterialPreview::picture_rect() const
{
    return {0, 0, width(), std::max(1, height() - kGripHeight)};
}

QRect MaterialPreview::grip_rect() const
{
    return {0, height() - kGripHeight, width(), kGripHeight};
}

void MaterialPreview::invalidate()
{
    /* Rendering waits for the next paint, so hidden previews cost nothing and
     * bursts of edits render once. */
    rendered_ = QImage();
    update();
}

void MaterialPreview::place_buttons()
{
    int x = width() - 5;
    for (int i = 2; i >= 0; --i) {
        x -= buttons_[i]->width();
        buttons_[i]->move(x, 5);
        x -= 3;
    }
}

QImage MaterialPreview::render(const QSize &size) const
{
    const int width = std::max(1, size.width());
    const int height = std::max(1, size.height());
    QImage image(width, height, QImage::Format_RGB32);

    Camera camera(static_cast<float>(width) / height);
    if (shape_ == Cube)
        camera.frame_cube();
    Object object;
    object.shape = shape_;
    object.camera = &camera;
    if (shape_ == Flat) {
        const float distance = (kCameraTarget - kCameraPosition).length();
        const float max_height = distance * camera.half_height * 0.84f;
        const float max_width = distance * camera.half_width * 0.84f;
        const float aspect =
            !albedo_.isNull() && !state_.albedo_path.isEmpty()
                ? static_cast<float>(albedo_.width()) / albedo_.height()
                : 1.0f;
        object.card_half_height = std::min(max_height, max_width / aspect);
        object.card_half_width = object.card_half_height * aspect;
    }

    const int pattern = saved_canvas_background();
    const auto [first_color, second_color] = canvas_background_colors(pattern);
    const Rgb first = rgb_of(first_color);
    const Rgb second = rgb_of(second_color);
    constexpr float kCell = 0.8f;

    auto ndc_x = [&](float px) { return px / width * 2.0f - 1.0f; };
    auto ndc_y = [&](float py) { return 1.0f - py / height * 2.0f; };

    auto background = [&](float px, float py) {
        const QVector3D direction = camera.ray(ndc_x(px), ndc_y(py));
        if (direction.y() >= -0.001f)
            return first;
        auto floor_point = [&](const QVector3D &d) {
            return kCameraPosition + d * (-kCameraPosition.y() /
                                          std::min(d.y(), -0.001f));
        };
        const QVector3D point = floor_point(direction);
        const QVector3D dx =
            floor_point(camera.ray(ndc_x(px + 1.0f), ndc_y(py))) - point;
        const QVector3D dy =
            floor_point(camera.ray(ndc_x(px), ndc_y(py + 1.0f))) - point;
        const float coverage = checker(
            point.x() / kCell, point.z() / kCell,
            (std::abs(dx.x()) + std::abs(dy.x())) / kCell,
            (std::abs(dx.z()) + std::abs(dy.z())) / kCell);
        float light = 1.0f;
        if (state_.casts_shadows) {
            light = 0.68f + 0.32f * key_visibility(object, point);
            if (shape_ != Flat) {
                /* Contact darkening under the object. */
                const float d2 =
                    point.x() * point.x() + point.z() * point.z();
                light *= 1.0f - 0.25f * std::exp(-d2 * 1.8f);
            }
        }
        return mix(first, second, coverage) * light;
    };

    auto trace = [&](float px, float py, Rgb behind, bool &covered) {
        const QVector3D direction = camera.ray(ndc_x(px), ndc_y(py));
        Hit hit;
        covered = object.intersect(kCameraPosition, direction, hit);
        if (!covered)
            return behind;
        const Surface surface =
            shade(state_, albedo_, maps_, hit, -direction);
        return mix(behind, surface.color, surface.alpha);
    };

    auto pack = [](Rgb c) {
        auto channel = [](float v) {
            return static_cast<int>(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
        };
        return qRgb(channel(c.r), channel(c.g), channel(c.b));
    };

    std::vector<char> coverage(static_cast<std::size_t>(width) * height);
    std::vector<Rgb> behind(coverage.size());
    for (int y = 0; y < height; ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            behind[at] = background(x + 0.5f, y + 0.5f);
            bool covered = false;
            line[x] = pack(trace(x + 0.5f, y + 0.5f, behind[at], covered));
            coverage[at] = covered;
        }
    }
    /* Supersample the silhouette only. */
    for (int y = 0; y < height; ++y) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const std::size_t at = static_cast<std::size_t>(y) * width + x;
            const char here = coverage[at];
            const bool edge =
                (x > 0 && coverage[at - 1] != here) ||
                (x + 1 < width && coverage[at + 1] != here) ||
                (y > 0 && coverage[at - width] != here) ||
                (y + 1 < height && coverage[at + width] != here);
            if (!edge)
                continue;
            Rgb sum;
            for (int i = 0; i < 16; ++i) {
                bool covered = false;
                sum = sum + trace(x + (i % 4 + 0.5f) / 4.0f,
                                  y + (i / 4 + 0.5f) / 4.0f, behind[at],
                                  covered);
            }
            line[x] = pack(sum * (1.0f / 16.0f));
        }
    }
    return image;
}

void MaterialPreview::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRect picture = picture_rect();
    const qreal ratio = devicePixelRatioF();
    const QSize pixels = (QSizeF(picture.size()) * ratio).toSize();
    if (rendered_.size() != pixels)
        rendered_ = render(pixels);

    QPainterPath frame;
    frame.addRoundedRect(QRectF(picture), 6.0, 6.0);
    painter.save();
    painter.setClipPath(frame);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(QRectF(picture), rendered_);
    painter.restore();

    if (!state_.lit) {
        const QString note = QStringLiteral("Shadeless");
        QFont font = painter.font();
        font.setPixelSize(11);
        painter.setFont(font);
        QRectF box = painter.fontMetrics().boundingRect(note);
        box = QRectF(6.0, picture.height() - box.height() - 10.0,
                     box.width() + 12.0, box.height() + 4.0);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(0, 0, 0, 170));
        painter.drawRoundedRect(box, 4.0, 4.0);
        painter.setPen(QColor(0xf0, 0xf0, 0xf0));
        painter.drawText(box, Qt::AlignCenter, note);
    }

    painter.setPen(Qt::NoPen);
    painter.setBrush(palette().color(QPalette::Mid).lighter(150));
    const QPointF centre = QRectF(grip_rect()).center();
    for (int i = 0; i < 4; ++i)
        painter.drawEllipse(centre + QPointF((i - 1.5) * 5.0, 0.0), 1.3, 1.3);
}

void MaterialPreview::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    place_buttons();
}

void MaterialPreview::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton ||
        !grip_rect().contains(event->pos())) {
        QWidget::mousePressEvent(event);
        return;
    }
    resizing_ = true;
    drag_origin_y_ = static_cast<int>(event->globalPosition().y());
    drag_origin_height_ = picture_height_;
    event->accept();
}

void MaterialPreview::mouseMoveEvent(QMouseEvent *event)
{
    if (resizing_) {
        picture_height_ = std::clamp(
            drag_origin_height_ +
                static_cast<int>(event->globalPosition().y()) - drag_origin_y_,
            kMinPictureHeight, kMaxPictureHeight);
        setFixedHeight(picture_height_ + kGripHeight);
        updateGeometry();
        event->accept();
        return;
    }
    if (grip_rect().contains(event->pos()))
        setCursor(Qt::SizeVerCursor);
    else
        unsetCursor();
    QWidget::mouseMoveEvent(event);
}

void MaterialPreview::mouseReleaseEvent(QMouseEvent *event)
{
    if (!resizing_) {
        QWidget::mouseReleaseEvent(event);
        return;
    }
    resizing_ = false;
    QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"))
        .setValue(QLatin1String(kHeightKey), picture_height_);
    event->accept();
}

} // namespace fxm::ui
