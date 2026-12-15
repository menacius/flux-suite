static QColor layer_type_color(LayerType type)
{
    switch (type) {
    case LayerType::Text:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::TextLayer);
    case LayerType::Clock:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::ClockLayer);
    case LayerType::Ticker:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::TickerLayer);
    case LayerType::Chart:
        return QColor(QStringLiteral("#38BDF8"));
    case LayerType::Object3D:
        return QColor(QStringLiteral("#A78BFA"));
    case LayerType::SolidRect:
    case LayerType::Shape:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::ObjectLayer);
    case LayerType::Image:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::ImageLayer);
    case LayerType::Video:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::VideoLayer);
    case LayerType::Audio:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::AudioLayer);
    case LayerType::Empty:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::EmptyLayer);
    case LayerType::Adjustment:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::AdjustmentLayer);
    case LayerType::ColorSolid:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::ColorSolidLayer);
    case LayerType::Light:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::LightLayer);
    case LayerType::Group:
    case LayerType::Asset:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::GroupLayer);
    case LayerType::TransitionInput:
        return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::ImageLayer);
    }
    return TitlePreferences::timeline_color(TitlePreferences::TimelineColorRole::ObjectLayer);
}

static QColor layer_color(const Layer &layer, int /*row*/)
{
    if (layer.custom_ui_color_enabled) {
        QColor custom = QColor::fromRgba(
            static_cast<QRgb>(layer.custom_ui_color));
        custom.setAlpha(255);
        if (custom.isValid())
            return custom;
    }
    return layer_type_color(layer.type);
}

static const char *layer_type_icon_name(LayerType type)
{
    switch (type) {
    case LayerType::Text: return "layer-type-text.svg";
    case LayerType::Clock: return "layer-type-clock.svg";
    case LayerType::Ticker: return "layer-type-ticker.svg";
    case LayerType::Chart: return "layer-type-chart.svg";
    case LayerType::Object3D: return "layer-type-object3d.svg";
    case LayerType::SolidRect:
    case LayerType::Shape: return "layer-type-shape.svg";
    case LayerType::Image: return "layer-type-image.svg";
    case LayerType::Video: return "layer-type-video.svg";
    case LayerType::Audio: return "layer-type-audio.svg";
    case LayerType::Empty: return "layer-type-empty.svg";
    case LayerType::Adjustment: return "layer-type-adjustment.svg";
    case LayerType::ColorSolid: return "layer-type-color-solid.svg";
    case LayerType::Light: return "layer-type-light.svg";
    case LayerType::Asset: return "asset-title.svg";
    case LayerType::Group:
    case LayerType::TransitionInput:
        return nullptr;
    }
    return nullptr;
}

static QString layer_type_short(LayerType type)
{
    switch (type) {
    case LayerType::Group: return "G";
    case LayerType::Asset: return "A";
    case LayerType::TransitionInput: return "A/B";
    default: return QString();
    }
}

static QIcon obs_icon(const char *file_name)
{
    return fxm_icon(file_name);
}

static QIcon layer_type_icon(LayerType type, const QColor &foreground)
{
    const char *file_name = layer_type_icon_name(type);
    if (!file_name)
        return QIcon();

    static QHash<QString, QIcon> cache;
    const QString key = QStringLiteral("%1|%2")
        .arg(QString::fromUtf8(file_name))
        .arg(static_cast<qulonglong>(foreground.rgba()), 8, 16, QLatin1Char('0'));
    const auto found = cache.constFind(key);
    if (found != cache.constEnd())
        return found.value();

    const QIcon icon = fxm_icon(file_name, foreground);
    cache.insert(key, icon);
    return icon;
}

static QIcon layer_type_icon(LayerType type)
{
    return layer_type_icon(type, fxm_icon_color());
}

constexpr double kToolIconPi = 3.14159265358979323846;

static QString shape_display_name(ShapeType shape_type)
{
    switch (shape_type) {
    case ShapeType::RoundedRectangle: return fxm_tr("OBSTitles.RoundedRectangle");
    case ShapeType::Ellipse: return fxm_tr("OBSTitles.Ellipse");
    case ShapeType::Triangle: return fxm_tr("OBSTitles.Triangle");
    case ShapeType::Star: return fxm_tr("OBSTitles.Star");
    case ShapeType::Polygon: return fxm_tr("OBSTitles.Polygon");
    case ShapeType::Diamond: return fxm_tr("OBSTitles.Diamond");
    case ShapeType::Line: return fxm_tr("OBSTitles.Line");
    case ShapeType::Path: return fxm_tr("OBSTitles.Path");
    case ShapeType::Rectangle:
    default: return fxm_tr("OBSTitles.Rectangle");
    }
}

static QPainterPath tool_shape_path(ShapeType shape_type, const QRectF &rect)
{
    QPainterPath path;
    switch (shape_type) {
    case ShapeType::RoundedRectangle:
        path.addRoundedRect(rect, 3.0, 3.0);
        break;
    case ShapeType::Ellipse:
        path.addEllipse(rect);
        break;
    case ShapeType::Triangle: {
        path.moveTo(rect.center().x(), rect.top());
        path.lineTo(rect.right(), rect.bottom());
        path.lineTo(rect.left(), rect.bottom());
        path.closeSubpath();
        break;
    }
    case ShapeType::Star: {
        const QPointF c = rect.center();
        const double rx = rect.width() / 2.0;
        const double ry = rect.height() / 2.0;
        for (int i = 0; i < 10; ++i) {
            const double r = (i % 2 == 0) ? 1.0 : 0.45;
            const double a = -kToolIconPi / 2.0 + kToolIconPi * i / 5.0;
            const QPointF pt(c.x() + std::cos(a) * rx * r, c.y() + std::sin(a) * ry * r);
            if (i == 0) path.moveTo(pt); else path.lineTo(pt);
        }
        path.closeSubpath();
        break;
    }
    case ShapeType::Polygon: {
        const QPointF c = rect.center();
        const double rx = rect.width() / 2.0;
        const double ry = rect.height() / 2.0;
        for (int i = 0; i < 6; ++i) {
            const double a = -kToolIconPi / 2.0 + 2.0 * kToolIconPi * i / 6.0;
            const QPointF pt(c.x() + std::cos(a) * rx, c.y() + std::sin(a) * ry);
            if (i == 0) path.moveTo(pt); else path.lineTo(pt);
        }
        path.closeSubpath();
        break;
    }
    case ShapeType::Diamond:
        path.moveTo(rect.center().x(), rect.top());
        path.lineTo(rect.right(), rect.center().y());
        path.lineTo(rect.center().x(), rect.bottom());
        path.lineTo(rect.left(), rect.center().y());
        path.closeSubpath();
        break;
    case ShapeType::Line:
        path.moveTo(rect.left(), rect.center().y());
        path.lineTo(rect.right(), rect.center().y());
        break;
    case ShapeType::Path:
        path.moveTo(rect.left(), rect.bottom());
        path.cubicTo(rect.left() + rect.width() * 0.25, rect.top(),
                     rect.left() + rect.width() * 0.75, rect.bottom(),
                     rect.right(), rect.top());
        break;
    case ShapeType::Rectangle:
    default:
        path.addRect(rect);
        break;
    }
    return path;
}

static QPainterPath editor_layer_rounded_rect_path(const Layer &layer, const QRectF &rect);

static QPainterPath editor_scene_mask_shape_path(const Layer &layer, const QRectF &rect)
{
    return fxm::layer_shape_path(layer, rect);
}

static QPainterPath editor_corner_rect_path(const QRectF &rect, double top_left, double top_right,
                                            double bottom_right, double bottom_left, double bevel_roundness)
{
    constexpr double kCubicCircle = 0.5522847498307933984;
    const double max_radius = std::max(0.0, std::min(rect.width(), rect.height()) / 2.0);
    const double tl = std::clamp(top_left, 0.0, max_radius);
    const double tr = std::clamp(top_right, 0.0, max_radius);
    const double br = std::clamp(bottom_right, 0.0, max_radius);
    const double bl = std::clamp(bottom_left, 0.0, max_radius);
    QPainterPath path;
    if (tl <= 0.0 && tr <= 0.0 && br <= 0.0 && bl <= 0.0) {
        path.addRect(rect);
        return path;
    }
    const double roundness = std::clamp(bevel_roundness, -100.0, 100.0) / 100.0;
    auto add_corner = [&](const QPointF &corner, const QPointF &from, const QPointF &to,
                          const QPointF &cutout, double radius) {
        if (radius <= 0.0) {
            path.lineTo(corner);
            return;
        }
        if (std::abs(roundness) <= 1e-6) {
            path.lineTo(to);
        } else if (roundness < 0.0) {
            const double inverted = -roundness;
            const QPointF flat_c1 = from + (to - from) / 3.0;
            const QPointF flat_c2 = from + (to - from) * (2.0 / 3.0);
            const QPointF arc_c1 = from + (cutout - to) * kCubicCircle;
            const QPointF arc_c2 = to - (corner - from) * kCubicCircle;
            path.cubicTo(flat_c1 + (arc_c1 - flat_c1) * inverted,
                         flat_c2 + (arc_c2 - flat_c2) * inverted,
                         to);
        } else {
            const QPointF control = corner + (cutout - corner) * (1.0 - roundness);
            path.cubicTo(control, control, to);
        }
    };
    path.moveTo(rect.left() + tl, rect.top());
    path.lineTo(rect.right() - tr, rect.top());
    if (tr > 0.0 && roundness >= 0.999)
        path.arcTo(QRectF(rect.right() - 2.0 * tr, rect.top(), 2.0 * tr, 2.0 * tr), 90.0, -90.0);
    else if (tr > 0.0 && roundness <= -0.999)
        path.arcTo(QRectF(rect.right() - tr, rect.top() - tr, 2.0 * tr, 2.0 * tr), 180.0, 90.0);
    else
        add_corner(rect.topRight(), QPointF(rect.right() - tr, rect.top()), QPointF(rect.right(), rect.top() + tr),
                   QPointF(rect.right() - tr, rect.top() + tr), tr);
    path.lineTo(rect.right(), rect.bottom() - br);
    if (br > 0.0 && roundness >= 0.999)
        path.arcTo(QRectF(rect.right() - 2.0 * br, rect.bottom() - 2.0 * br, 2.0 * br, 2.0 * br), 0.0, -90.0);
    else if (br > 0.0 && roundness <= -0.999)
        path.arcTo(QRectF(rect.right() - br, rect.bottom() - br, 2.0 * br, 2.0 * br), -90.0, 90.0);
    else
        add_corner(rect.bottomRight(), QPointF(rect.right(), rect.bottom() - br), QPointF(rect.right() - br, rect.bottom()),
                   QPointF(rect.right() - br, rect.bottom() - br), br);
    path.lineTo(rect.left() + bl, rect.bottom());
    if (bl > 0.0 && roundness >= 0.999)
        path.arcTo(QRectF(rect.left(), rect.bottom() - 2.0 * bl, 2.0 * bl, 2.0 * bl), 270.0, -90.0);
    else if (bl > 0.0 && roundness <= -0.999)
        path.arcTo(QRectF(rect.left() - bl, rect.bottom() - bl, 2.0 * bl, 2.0 * bl), 0.0, 90.0);
    else
        add_corner(rect.bottomLeft(), QPointF(rect.left() + bl, rect.bottom()), QPointF(rect.left(), rect.bottom() - bl),
                   QPointF(rect.left() + bl, rect.bottom() - bl), bl);
    path.lineTo(rect.left(), rect.top() + tl);
    if (tl > 0.0 && roundness >= 0.999)
        path.arcTo(QRectF(rect.left(), rect.top(), 2.0 * tl, 2.0 * tl), 180.0, -90.0);
    else if (tl > 0.0 && roundness <= -0.999)
        path.arcTo(QRectF(rect.left() - tl, rect.top() - tl, 2.0 * tl, 2.0 * tl), 90.0, 90.0);
    else
        add_corner(rect.topLeft(), QPointF(rect.left(), rect.top() + tl), QPointF(rect.left() + tl, rect.top()),
                   QPointF(rect.left() + tl, rect.top() + tl), tl);
    path.closeSubpath();
    return path;
}

static QPainterPath editor_layer_rounded_rect_path(const Layer &layer, const QRectF &rect)
{
    return editor_corner_rect_path(rect, layer.corner_radius_tl, layer.corner_radius_tr,
                                   layer.corner_radius_br, layer.corner_radius_bl, layer.corner_bevel_roundness);
}

static void set_layer_corner_radii(Layer &layer, float top_left, float top_right,
                                   float bottom_right, float bottom_left)
{
    layer.corner_radius_tl = std::max(0.0f, top_left);
    layer.corner_radius_tr = std::max(0.0f, top_right);
    layer.corner_radius_br = std::max(0.0f, bottom_right);
    layer.corner_radius_bl = std::max(0.0f, bottom_left);
    layer.corner_radius = layer.corner_radius_tl;
    if (layer.corner_radius_tl == layer.corner_radius_tr &&
        layer.corner_radius_tl == layer.corner_radius_br &&
        layer.corner_radius_tl == layer.corner_radius_bl)
        layer.shape_roundness = layer.corner_radius_tl;
}

static void set_layer_all_corner_radii(Layer &layer, float radius)
{
    set_layer_corner_radii(layer, radius, radius, radius, radius);
}

static QBrush scene_mask_hatch_brush()
{
    QPixmap pattern(12, 12);
    pattern.fill(Qt::transparent);
    QPainter painter(&pattern);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setPen(QPen(QColor(255, 0, 200, 180), 2.0));
    painter.drawLine(QPointF(-2.0, 12.0), QPointF(12.0, -2.0));
    painter.drawLine(QPointF(4.0, 14.0), QPointF(14.0, 4.0));
    painter.end();
    return QBrush(pattern);
}

/* This file is also built into targets without the Editor's tool palette, so
 * it names the shared SVGs itself. */
static QIcon shape_tool_icon(ShapeType shape_type)
{
    switch (shape_type) {
    case ShapeType::RoundedRectangle: return fxm_icon("shape-rounded-rectangle.svg");
    case ShapeType::Ellipse: return fxm_icon("shape-ellipse.svg");
    case ShapeType::Triangle: return fxm_icon("shape-triangle.svg");
    case ShapeType::Star: return fxm_icon("shape-star.svg");
    case ShapeType::Polygon: return fxm_icon("shape-polygon.svg");
    case ShapeType::Diamond: return fxm_icon("shape-diamond.svg");
    case ShapeType::Line: return fxm_icon("shape-line.svg");
    case ShapeType::Path: return fxm_icon("shape-path.svg");
    case ShapeType::Rectangle:
    default: return fxm_icon("shape-rectangle.svg");
    }
}

static QString text_tool_display_name(LayerType type)
{
    if (type == LayerType::Clock) return fxm_tr("OBSTitles.Clock");
    if (type == LayerType::Ticker) return fxm_tr("OBSTitles.Ticker");
    return fxm_tr("OBSTitles.Text");
}

static std::string editor_text_std(const char *key)
{
    return fxm_tr(key).toStdString();
}

static QFont font_for_layer(const Layer &layer, double t = 0.0);
#include "layer-evaluation/text-font.inc"

#include "layer-evaluation/text-layout.inc"

static QPainterPath ticker_text_path(const QFont &font, const QRectF &rect,
                                     Qt::Alignment alignment, const QString &text,
                                     const Layer &layer, const std::string &title_id, double local_time)
{
    struct TickerLayoutCache { QString key; QPainterPath path; QRectF bounds; };
    static thread_local TickerLayoutCache layout_cache;
    QPainterPath path;
    QFontMetricsF metrics(font);
    const double speed = std::max(1.0, layer.ticker_speed);
    const TickerRuntimeSnapshot ticker_state =
        fxm::ticker_runtime::sample(title_id, layer, false);
    const double now = ticker_state.time_seconds;
    const bool custom_playback = layer.ticker_playback_mode ==
        static_cast<int>(TickerPlaybackMode::CustomPlayback);
    const double completion = std::clamp(
        layer.ticker_completion_prop.is_animated()
            ? layer.ticker_completion_prop.evaluate(local_time)
            : layer.ticker_completion,
        0.0, 100.0) / 100.0;
