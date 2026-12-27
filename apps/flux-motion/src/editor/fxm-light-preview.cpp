#include "fxm-light-preview.h"

#include "flux-render/ies.h"
#include "title-localization.h"

#include <QButtonGroup>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSettings>
#include <QToolButton>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <vector>

namespace fxm::ui {

namespace {

constexpr int kGripHeight = 10;
constexpr int kMinPictureHeight = 90;
constexpr int kMaxPictureHeight = 420;
constexpr float kPlane = 0.85f; /* how much of the light the plane returns */

const char *const kViewKey = "TitleEditorLayout/lightPreviewView";
const char *const kHeightKey = "TitleEditorLayout/lightPreviewHeight";

float to_linear(float c)
{
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

float to_srgb(float c)
{
    c = std::clamp(c, 0.0f, 1.0f);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

} // namespace

bool LightPreview::State::operator==(const State &o) const
{
    return enabled == o.enabled && type == o.type && falloff == o.falloff && color == o.color &&
           intensity == o.intensity && source_size == o.source_size &&
           falloff_distance == o.falloff_distance && distance == o.distance && cone == o.cone &&
           feather == o.feather && rotation == o.rotation && ies == o.ies;
}

LightPreview::LightPreview(QWidget *parent) : QWidget(parent)
{
    const QSettings settings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"));
    view_ = settings.value(QLatin1String(kViewKey), 0).toInt() == Wall ? Wall : Facing;
    picture_height_ = std::clamp(settings.value(QLatin1String(kHeightKey), 150).toInt(),
                                 kMinPictureHeight, kMaxPictureHeight);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(picture_height_ + kGripHeight);
    setMouseTracking(true);
    setAccessibleName(fxm_tr("OBSTitles.LightPreview"));

    const QString names[2] = {fxm_tr("OBSTitles.LightPreviewFacing"), fxm_tr("OBSTitles.LightPreviewWall")};
    const QString tips[2] = {fxm_tr("OBSTitles.LightPreviewFacingTooltip"),
                             fxm_tr("OBSTitles.LightPreviewWallTooltip")};
    auto *group = new QButtonGroup(this);
    for (int i = 0; i < 2; ++i) {
        auto *button = new QToolButton(this);
        button->setText(names[i]);
        button->setToolTip(tips[i]);
        button->setCheckable(true);
        button->setChecked(i == view_);
        button->setCursor(Qt::PointingHandCursor);
        button->setStyleSheet(QStringLiteral(
            "QToolButton{background:rgba(0,0,0,130);color:#f0f0f0;font-size:10px;border:1px solid "
            "rgba(255,255,255,40);border-radius:4px;padding:2px 6px;}"
            "QToolButton:hover{border-color:rgba(255,255,255,120);}"
            "QToolButton:checked{background:palette(highlight);color:palette(highlighted-text);"
            "border-color:palette(highlight);}"));
        group->addButton(button, i);
        buttons_[std::size_t(i)] = button;
        connect(button, &QToolButton::clicked, this, [this, i]() {
            view_ = static_cast<View>(i);
            QSettings(QStringLiteral("FluxMotion"), QStringLiteral("Dock"))
                .setValue(QLatin1String(kViewKey), i);
            invalidate();
        });
    }
}

void LightPreview::set_light(const TitleLight &light, double time)
{
    State now;
    now.enabled = light.enabled;
    now.type = light.type;
    now.falloff = light.falloff;
    now.color = evaluated_light_color(light, time);
    now.intensity = std::max(0.0, light.intensity.evaluate(time) / 100.0);
    now.source_size = std::max(0.0, light.source_size.evaluate(time));
    now.falloff_distance = std::max(0.0001, light.falloff_distance.evaluate(time));
    const Vec3Value p = evaluated_light_position(light, time), t = evaluated_light_target(light, time);
    now.distance = std::max(1.0, std::hypot(t.x - p.x, t.y - p.y, t.z - p.z));
    now.cone = std::clamp(light.cone_angle.evaluate(time), 0.1, 179.0);
    now.feather = std::clamp(light.cone_feather.evaluate(time) / 100.0, 0.0, 1.0);
    now.rotation = light.ies_rotation.evaluate(time);
    if (title_light_has_profile(light))
        now.ies = light.ies;
    if (now == state_)
        return;
    const bool shaped = now.type == TitleLightType::Point || now.type == TitleLightType::Spot;
    for (QToolButton *button : buttons_)
        button->setVisible(shaped);
    state_ = now;
    invalidate();
}

QSize LightPreview::sizeHint() const { return {260, picture_height_ + kGripHeight}; }
QSize LightPreview::minimumSizeHint() const { return {120, picture_height_ + kGripHeight}; }
QRect LightPreview::picture_rect() const { return {0, 0, width(), std::max(1, height() - kGripHeight)}; }
QRect LightPreview::grip_rect() const { return {0, height() - kGripHeight, width(), kGripHeight}; }

void LightPreview::invalidate()
{
    /* Drawn at the next paint: a hidden preview costs nothing. */
    rendered_ = QImage();
    update();
}

QImage LightPreview::render(const QSize &size) const
{
    const int width = std::max(1, size.width()), height = std::max(1, size.height());
    const bool shaped = state_.type == TitleLightType::Point || state_.type == TitleLightType::Spot;
    const bool spot = state_.type == TitleLightType::Spot;
    std::vector<float> light(std::size_t(width) * std::size_t(height), 1.0f);

    if (shaped) {
        const double outer = qDegreesToRadians(state_.cone * 0.5);
        const double cos_outer = std::cos(outer), cos_inner = std::cos(outer * (1.0 - state_.feather));
        const double turn = qDegreesToRadians(state_.rotation);
        const double cos_turn = std::cos(turn), sin_turn = std::sin(turn);
        /* As the lit effect has it (light_distance_attenuation). */
        const auto falloff = [&](double distance) {
            if (state_.falloff == TitleLightFalloff::None)
                return 1.0;
            const double n = std::max(0.0, distance - state_.source_size) / state_.falloff_distance;
            return state_.falloff == TitleLightFalloff::Linear ? std::clamp(1.0 - n, 0.0, 1.0)
                                                               : 1.0 / (1.0 + 4.0 * n * n);
        };
        /* What the light gives along (x, y, z) in its own frame: z is where it
         * points, x and y are right and down as the canvas shows them. */
        const auto shape = [&](double x, double y, double z, double length) {
            double value = 1.0;
            if (spot) {
                const double s = std::clamp((z / length - cos_outer) / std::max(1e-6, cos_inner - cos_outer), 0.0, 1.0);
                value = s * s * (3.0 - 2.0 * s);
            }
            if (value > 0.0 && state_.ies)
                value *= state_.ies->at(float(x * cos_turn + y * sin_turn), float(y * cos_turn - x * sin_turn),
                                        float(z));
            return value;
        };
        if (view_ == Facing) {
            /* As much of the plane as the light reaches. */
            double half = 1.2;
            if (state_.ies)
                half = std::tan(std::clamp(double(state_.ies->reach) * 1.1, 0.12, 1.1));
            if (spot)
                half = std::min(state_.ies ? half : 1e9, std::tan(std::min(outer, 1.2)) * 1.25);
            const double unit = half * 2.0 / std::min(width, height);
            const double middle = std::max(1e-9, falloff(state_.distance));
            for (int j = 0; j < height; ++j)
                for (int i = 0; i < width; ++i) {
                    const double x = (i + 0.5 - width * 0.5) * unit, y = (j + 0.5 - height * 0.5) * unit;
                    const double length = std::sqrt(x * x + y * y + 1.0);
                    /* Past the end of a linear falloff the plane shows the shape alone. */
                    const double share = middle > 1e-6 ? falloff(length * state_.distance) / middle : 1.0;
                    light[std::size_t(j) * std::size_t(width) + std::size_t(i)] =
                        float(shape(x, y, 1.0, length) * share / length);
                }
        } else {
            /* The light hangs in front of a wall and points down along it. The
             * brightest spot of the wall gets the light's full strength. */
            constexpr double kAway = 1.0, kHeight = 6.0, kAbove = 1.2;
            const double unit = kHeight / height;
            const double scale = state_.distance / (kHeight - kAbove);
            float most = 0.0f;
            for (int j = 0; j < height; ++j)
                for (int i = 0; i < width; ++i) {
                    const double x = (i + 0.5 - width * 0.5) * unit, down = (j + 0.5) * unit - kAbove;
                    const double length = std::sqrt(x * x + down * down + kAway * kAway);
                    float &here = light[std::size_t(j) * std::size_t(width) + std::size_t(i)];
                    here = float(shape(x, -kAway, down, length) * falloff(length * scale) * kAway / length);
                    most = std::max(most, here);
                }
            if (most > 0.0f)
                for (float &here : light)
                    here /= most;
        }
    }

    const float strength = state_.enabled
        ? float(state_.intensity) * float((state_.color >> 24) & 0xFFu) / 255.0f * kPlane : 0.0f;
    const float color[3] = {to_linear(float((state_.color >> 16) & 0xFFu) / 255.0f) * strength,
                            to_linear(float((state_.color >> 8) & 0xFFu) / 255.0f) * strength,
                            to_linear(float(state_.color & 0xFFu) / 255.0f) * strength};
    QImage image(width, height, QImage::Format_RGB32);
    for (int j = 0; j < height; ++j) {
        auto *line = reinterpret_cast<QRgb *>(image.scanLine(j));
        for (int i = 0; i < width; ++i) {
            const float here = light[std::size_t(j) * std::size_t(width) + std::size_t(i)];
            /* A little noise keeps the dark gradients free of bands. */
            const float grain = std::fmod(52.9829189f * std::fmod(0.06711056f * i + 0.00583715f * j, 1.0f), 1.0f) - 0.5f;
            int c[3];
            for (int k = 0; k < 3; ++k)
                c[k] = std::clamp(int(to_srgb(0.004f + here * color[k]) * 255.0f + 0.5f + grain), 0, 255);
            line[i] = qRgb(c[0], c[1], c[2]);
        }
    }
    return image;
}

void LightPreview::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRect picture = picture_rect();
    const QSize pixels = (QSizeF(picture.size()) * devicePixelRatioF()).toSize();
    if (rendered_.size() != pixels)
        rendered_ = render(pixels);

    QPainterPath frame;
    frame.addRoundedRect(QRectF(picture), 6.0, 6.0);
    painter.save();
    painter.setClipPath(frame);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    painter.drawImage(QRectF(picture), rendered_);
    painter.restore();

    if (!state_.enabled) {
        const QString note = fxm_tr("OBSTitles.LightPreviewOff");
        QFont font = painter.font();
        font.setPixelSize(11);
        painter.setFont(font);
        painter.setPen(QColor(0xf0, 0xf0, 0xf0));
        painter.drawText(picture, Qt::AlignCenter, note);
    }

    painter.setPen(Qt::NoPen);
    painter.setBrush(palette().color(QPalette::Mid).lighter(150));
    const QPointF centre = QRectF(grip_rect()).center();
    for (int i = 0; i < 4; ++i)
        painter.drawEllipse(centre + QPointF((i - 1.5) * 5.0, 0.0), 1.3, 1.3);
}

void LightPreview::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    int x = width() - 5;
    for (int i = 1; i >= 0; --i) {
        QToolButton *button = buttons_[std::size_t(i)];
        button->adjustSize();
        x -= button->width();
        button->move(x, 5);
        x -= 3;
    }
}

void LightPreview::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !grip_rect().contains(event->pos())) {
        QWidget::mousePressEvent(event);
        return;
    }
    resizing_ = true;
    drag_origin_y_ = static_cast<int>(event->globalPosition().y());
    drag_origin_height_ = picture_height_;
    event->accept();
}

void LightPreview::mouseMoveEvent(QMouseEvent *event)
{
    if (resizing_) {
        picture_height_ = std::clamp(
            drag_origin_height_ + static_cast<int>(event->globalPosition().y()) - drag_origin_y_,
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

void LightPreview::mouseReleaseEvent(QMouseEvent *event)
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
