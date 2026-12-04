#include "chart-renderer.h"

#include "chart-data.h"

#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QGradient>
#include <QLineF>
#include <QLocale>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <vector>

namespace fxm::chart {
namespace {

QColor color(uint32_t argb, double opacity = 1.0)
{
    QColor result(static_cast<int>((argb >> 16) & 0xff),
                  static_cast<int>((argb >> 8) & 0xff),
                  static_cast<int>(argb & 0xff),
                  static_cast<int>((argb >> 24) & 0xff));
    result.setAlphaF(std::clamp(result.alphaF() * opacity, 0.0, 1.0));
    return result;
}

QGradient::Spread gradient_spread(int spread)
{
    if (spread == 1)
        return QGradient::ReflectSpread;
    if (spread == 2)
        return QGradient::RepeatSpread;
    return QGradient::PadSpread;
}

void add_gradient_stops(QGradient &gradient, const Layer &layer,
                        double opacity)
{
    const double overall = std::clamp<double>(
        layer.gradient_opacity * opacity, 0.0, 1.0);
    gradient.setColorAt(std::clamp<double>(layer.gradient_start_pos, 0.0, 1.0),
                        color(layer.gradient_start_color,
                              layer.gradient_start_opacity * overall));
    gradient.setColorAt(std::clamp<double>(layer.gradient_end_pos, 0.0, 1.0),
                        color(layer.gradient_end_color,
                              layer.gradient_end_opacity * overall));
    for (const GradientStop &stop : layer.gradient_stops) {
        gradient.setColorAt(std::clamp<double>(stop.position, 0.0, 1.0),
                            color(stop.color, stop.opacity * overall));
    }
}

QBrush chart_fill_brush(const Layer &layer, const QRectF &bounds,
                        uint32_t solid, double opacity)
{
    if (layer.fill_type != 1 || bounds.isEmpty())
        return QBrush(color(solid, opacity));

    if (layer.gradient_type == 1) {
        const QPointF center(
            bounds.left() + bounds.width() * layer.gradient_center_x,
            bounds.top() + bounds.height() * layer.gradient_center_y);
        const QPointF focal(
            bounds.left() + bounds.width() * layer.gradient_focal_x,
            bounds.top() + bounds.height() * layer.gradient_focal_y);
        QRadialGradient gradient(
            center,
            std::max<qreal>(1.0, std::max(bounds.width(), bounds.height()) *
                                     0.5 * std::max(0.01f, layer.gradient_scale)),
            focal);
        gradient.setSpread(gradient_spread(layer.gradient_spread));
        add_gradient_stops(gradient, layer, opacity);
        return QBrush(gradient);
    }
    if (layer.gradient_type == 2) {
        const QPointF center(
            bounds.left() + bounds.width() * layer.gradient_center_x,
            bounds.top() + bounds.height() * layer.gradient_center_y);
        QConicalGradient gradient(center, layer.gradient_angle);
        gradient.setSpread(gradient_spread(layer.gradient_spread));
        add_gradient_stops(gradient, layer, opacity);
        return QBrush(gradient);
    }
    const double radians = layer.gradient_angle *
        3.14159265358979323846 / 180.0;
    const QPointF center = bounds.center();
    const QPointF axis(std::cos(radians) * bounds.width() * 0.5,
                       std::sin(radians) * bounds.height() * 0.5);
    QLinearGradient gradient(center - axis, center + axis);
    gradient.setSpread(gradient_spread(layer.gradient_spread));
    add_gradient_stops(gradient, layer, opacity);
    return QBrush(gradient);
}

QString formatted_number(const Layer &layer, double value, int minimum_precision = 0)
{
    const int precision = std::max(
        std::clamp(layer.chart_decimal_precision, 0, 12), minimum_precision);
    QString number = layer.chart_thousands_separator
        ? QLocale().toString(value, 'f', precision)
        : QString::number(value, 'f', precision);
    return QString::fromStdString(layer.chart_number_prefix) + number +
           QString::fromStdString(layer.chart_number_suffix);
}

/* Axis range snapped to round 1 / 2 / 5 steps. */
struct Range {
    double minimum = 0.0;
    double maximum = 1.0;
    double step = 0.2;
    int ticks() const
    {
        return std::clamp(static_cast<int>(std::lround((maximum - minimum) / step)), 1, 20);
    }
    int decimals() const
    {
        if (step >= 1.0 && std::abs(step - std::round(step)) < 1.0e-9)
            return 0;
        int digits = 1;
        while (digits < 6 && std::abs(step * std::pow(10.0, digits) -
                                      std::round(step * std::pow(10.0, digits))) > 1.0e-6)
            ++digits;
        return digits;
    }
};

double nice_step(double raw)
{
    if (!(raw > 0.0) || !std::isfinite(raw))
        return 1.0;
    const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    const double normalized = raw / magnitude;
    const double nice = normalized <= 1.0 ? 1.0 : normalized <= 2.0 ? 2.0
                      : normalized <= 2.5 ? 2.5 : normalized <= 5.0 ? 5.0 : 10.0;
    return nice * magnitude;
}

/* `headroom` keeps space for the value label past the longest element. */
Range value_range(const DataSet &data, bool headroom)
{
    double minimum = 0.0;
    double maximum = 0.0;
    for (const Datum &datum : data.values) {
        minimum = std::min(minimum, datum.value);
        maximum = std::max(maximum, datum.value);
    }
    if (std::abs(maximum - minimum) < 1.0e-9)
        maximum = minimum + 1.0;
    Range result;
    result.step = nice_step((maximum - minimum) / 4.0);
    result.minimum = std::floor(minimum / result.step + 1.0e-9) * result.step;
    result.maximum = std::ceil(maximum / result.step - 1.0e-9) * result.step;
    if (headroom) {
        const double room = (result.maximum - result.minimum) * 0.07;
        if (maximum > 0.0 && result.maximum - maximum < room)
            result.maximum += result.step;
        if (minimum < 0.0 && minimum - result.minimum < room)
            result.minimum -= result.step;
    }
    return result;
}

const Datum *find_value(const DataSet &data, const std::string &series_id,
                        const std::string &category)
{
    auto found = std::find_if(data.values.begin(), data.values.end(),
        [&](const Datum &datum) {
            return datum.series_id == series_id && datum.category == category;
        });
    return found == data.values.end() ? nullptr : &*found;
}

double mapped_y(const QRectF &plot, const Range &range, double value)
{
    return plot.bottom() - (value - range.minimum) /
        (range.maximum - range.minimum) * plot.height();
}

double mapped_x(const QRectF &plot, const Range &range, double value)
{
    return plot.left() + (value - range.minimum) /
        (range.maximum - range.minimum) * plot.width();
}

/* Categories own equal bands, for bars and line points alike. */
double category_center(const QRectF &plot, int index, int count)
{
    return plot.left() + plot.width() * (index + 0.5) / std::max(1, count);
}

QString tick_label(const Layer &layer, const Range &range, int tick)
{
    return formatted_number(layer, range.minimum + tick * range.step, range.decimals());
}

void draw_grid_axes(QPainter &painter, const Layer &layer, const QRectF &content,
                    const QRectF &plot, const Range &range, const DataSet &data,
                    double label_opacity, bool horizontal)
{
    const int ticks = range.ticks();
    const auto value_line = [&](double value) {
        if (horizontal) {
            const double x = mapped_x(plot, range, value);
            return QLineF(x, plot.top(), x, plot.bottom());
        }
        const double y = mapped_y(plot, range, value);
        return QLineF(plot.left(), y, plot.right(), y);
    };
    if (layer.chart_grid_enabled) {
        painter.setPen(QPen(color(layer.chart_grid_color), 1.0));
        for (int tick = 0; tick <= ticks; ++tick)
            painter.drawLine(value_line(range.minimum + tick * range.step));
        /* The baseline reads stronger than the other lines. */
        painter.setPen(QPen(color(layer.chart_grid_color, 2.2), 1.25));
        painter.drawLine(value_line(0.0));
    }
    if (layer.chart_axes_enabled) {
        painter.setPen(QPen(color(layer.chart_axis_color), 1.25));
        painter.drawLine(plot.bottomLeft(), plot.topLeft());
        painter.drawLine(plot.bottomLeft(), plot.bottomRight());
    }
    if (!layer.chart_axis_labels_enabled || label_opacity <= 0.0001)
        return;
    painter.setPen(color(layer.chart_label_color, label_opacity * 0.72));
    const QFontMetricsF metrics(painter.font());
    const int category_count = static_cast<int>(data.categories.size());
    if (horizontal) {
        const double tick_width = plot.width() / ticks;
        for (int tick = 0; tick <= ticks; ++tick) {
            const double x = mapped_x(plot, range, range.minimum + tick * range.step);
            painter.drawText(QRectF(x - tick_width * 0.5, plot.bottom() + 6.0, tick_width,
                                    metrics.height()),
                             Qt::AlignHCenter | Qt::AlignTop, tick_label(layer, range, tick));
        }
        if (category_count <= 0)
            return;
        const double band = plot.height() / category_count;
        const int stride = std::max(1, static_cast<int>(std::ceil(metrics.height() / band)));
        const double room = std::max(1.0, plot.left() - 10.0 - content.left());
        for (int category = 0; category < category_count; category += stride) {
            const double y = plot.top() + band * (category + 0.5);
            painter.drawText(QRectF(plot.left() - 10.0 - room, y - metrics.height() * 0.5,
                                    room, metrics.height()),
                             Qt::AlignRight | Qt::AlignVCenter,
                             metrics.elidedText(QString::fromStdString(data.categories[category]),
                                                Qt::ElideRight, room));
        }
        return;
    }
    for (int tick = 0; tick <= ticks; ++tick) {
        const double y = mapped_y(plot, range, range.minimum + tick * range.step);
        const QString label = tick_label(layer, range, tick);
        const double width = metrics.horizontalAdvance(label) + 4.0;
        painter.drawText(QRectF(plot.left() - 10.0 - width, y - metrics.height() * 0.5,
                                width, metrics.height()),
                         Qt::AlignRight | Qt::AlignVCenter, label);
    }
    if (category_count <= 0)
        return;
    const int stride = std::max(1, static_cast<int>(std::ceil(
        category_count * metrics.averageCharWidth() * 5.0 /
        std::max(1.0, plot.width()))));
    const double width = plot.width() / category_count * stride;
    for (int category = 0; category < category_count; category += stride) {
        const double x = category_center(plot, category, category_count);
        painter.drawText(QRectF(x - width * 0.5, plot.bottom() + 8.0, width,
                                metrics.height()),
                         Qt::AlignHCenter | Qt::AlignTop,
                         metrics.elidedText(QString::fromStdString(data.categories[category]),
                                            Qt::ElideRight, width - 4.0));
    }
}

/* Pie and donut slices: the series colour first, then a fixed palette, unless
 * a value carries its own colour. */
uint32_t slice_color(const Datum &datum, std::size_t index)
{
    static constexpr uint32_t palette[] = {
        0xFF22D3EEu, 0xFFF59E0Bu, 0xFFF43F5Eu, 0xFF10B981u,
        0xFFA855F7u, 0xFF3B82F6u, 0xFFEAB308u, 0xFFEC4899u};
    if (datum.color_override || index == 0)
        return datum.color;
    return palette[(index - 1) % (sizeof(palette) / sizeof(palette[0]))];
}

std::vector<const Datum *> pie_values(const DataSet &data)
{
    const std::string first_series = data.series.empty() ? std::string()
        : (data.series.front().id.empty() ? data.series.front().name
                                         : data.series.front().id);
    std::vector<const Datum *> values;
    for (const Datum &datum : data.values)
        if ((first_series.empty() || datum.series_id == first_series) && datum.value > 0.0)
            values.push_back(&datum);
    return values;
}

struct LegendEntry {
    QString label;
    uint32_t argb;
};

std::vector<LegendEntry> legend_entries(const Layer &layer, const DataSet &data)
{
    std::vector<LegendEntry> entries;
    if (!layer.chart_legend_enabled)
        return entries;
    if (layer.chart_type == ChartType::Pie || layer.chart_type == ChartType::Donut) {
        const auto values = pie_values(data);
        for (std::size_t i = 0; i < values.size(); ++i)
            entries.push_back({QString::fromStdString(values[i]->category),
                               slice_color(*values[i], i)});
    } else {
        for (const ChartSeries &series : data.series)
            if (series.visible)
                entries.push_back({QString::fromStdString(series.name), series.color});
    }
    return entries;
}

/* Wrapping row of dot + name. Returns the height it needs. */
double legend_layout(QPainter &painter, const Layer &layer, const QRectF &bounds,
                     const std::vector<LegendEntry> &entries, double opacity, bool paint)
{
    if (entries.empty())
        return 0.0;
    const QFontMetricsF metrics(painter.font());
    const double line = metrics.height() * 1.35;
    const double dot = metrics.height() * 0.46;
    double x = bounds.left();
    double y = bounds.top();
    for (const LegendEntry &entry : entries) {
        const QString label = metrics.elidedText(entry.label, Qt::ElideRight,
                                                 bounds.width() * 0.6);
        const double width = dot + 8.0 + metrics.horizontalAdvance(label);
        if (x > bounds.left() && x + width > bounds.right()) {
            x = bounds.left();
            y += line;
        }
        if (paint && opacity > 0.0001) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(color(entry.argb, opacity));
            painter.drawEllipse(QRectF(x, y + (line - dot) * 0.5, dot, dot));
            painter.setPen(color(layer.chart_label_color, opacity));
            painter.drawText(QRectF(x + dot + 8.0, y, width, line),
                             Qt::AlignLeft | Qt::AlignVCenter, label);
        }
        x += width + metrics.height();
    }
    return y - bounds.top() + line;
}

/* Only the end away from the baseline is rounded. */
QPainterPath bar_path(const QRectF &rect, double radius, Qt::Edge end)
{
    QPainterPath path;
    const bool vertical = end == Qt::TopEdge || end == Qt::BottomEdge;
    const double r = std::min({radius, vertical ? rect.width() * 0.5 : rect.width(),
                               vertical ? rect.height() : rect.height() * 0.5});
    if (r <= 0.01) {
        path.addRect(rect);
        return path;
    }
    path.addRoundedRect(rect, r, r);
    QRectF square = rect;
    if (end == Qt::TopEdge) square.setTop(rect.bottom() - r);
    else if (end == Qt::BottomEdge) square.setBottom(rect.top() + r);
    else if (end == Qt::RightEdge) square.setRight(rect.left() + r);
    else square.setLeft(rect.right() - r);
    QPainterPath base;
    base.addRect(square);
    return path.united(base);
}

void draw_bars(QPainter &painter, const Layer &layer, const QRectF &plot,
               const Range &range, const DataSet &data, double element_opacity,
               double label_opacity, double progress, double local_time,
               bool horizontal)
{
    const int categories = static_cast<int>(data.categories.size());
    const int visible_series = static_cast<int>(std::count_if(
        data.series.begin(), data.series.end(), [](const ChartSeries &series) {
            return series.visible;
        }));
    if (categories == 0 || visible_series == 0)
        return;
    const double band = (horizontal ? plot.height() : plot.width()) / categories;
    const double group = band * std::clamp(
        layer.chart_bar_width.evaluate(local_time), 0.05, 1.0);
    const double slot = group / visible_series;
    const double thickness = slot * (1.0 - std::clamp(
        layer.chart_bar_spacing.evaluate(local_time), 0.0, 0.9));
    const double zero = horizontal ? mapped_x(plot, range, 0.0) : mapped_y(plot, range, 0.0);
    const double radius = std::max(0.0, layer.chart_corner_radius.evaluate(local_time));
    const QFontMetricsF metrics(painter.font());
    int series_index = 0;
    for (const ChartSeries &series : data.series) {
        if (!series.visible)
            continue;
        for (int category = 0; category < categories; ++category) {
            const Datum *datum = find_value(data,
                series.id.empty() ? series.name : series.id,
                data.categories[category]);
            if (!datum)
                continue;
            const double target = horizontal ? mapped_x(plot, range, datum->value)
                                             : mapped_y(plot, range, datum->value);
            const double end = zero + (target - zero) * progress;
            const double start = (horizontal ? plot.top() : plot.left()) +
                category * band + (band - group) * 0.5 + series_index * slot +
                (slot - thickness) * 0.5;
            const double length = std::max(0.5, std::abs(end - zero));
            const QRectF rect = horizontal
                ? QRectF(std::min(end, zero), start, length, thickness)
                : QRectF(start, std::min(end, zero), thickness, length);
            const bool negative = datum->value < 0.0;
            painter.setPen(datum->outline_enabled && layer.chart_outline_enabled
                ? QPen(color(datum->color, element_opacity), 1.0)
                : QPen(Qt::NoPen));
            painter.setBrush(datum->fill_enabled && layer.chart_fill_enabled
                ? chart_fill_brush(layer, rect, datum->fill_color, element_opacity)
                : QBrush(Qt::NoBrush));
            painter.drawPath(bar_path(rect, radius,
                horizontal ? (negative ? Qt::LeftEdge : Qt::RightEdge)
                           : (negative ? Qt::BottomEdge : Qt::TopEdge)));
            if (layer.chart_data_labels_enabled && label_opacity > 0.0001) {
                const QString text = formatted_number(layer, datum->value * progress);
                const double width = metrics.horizontalAdvance(text) + 8.0;
                const double height = metrics.height();
                const QRectF label = horizontal
                    ? QRectF(negative ? rect.left() - width - 4.0 : rect.right() + 4.0,
                             rect.center().y() - height * 0.5, width, height)
                    : QRectF(rect.center().x() - width * 0.5,
                             negative ? rect.bottom() + 4.0 : rect.top() - height - 4.0,
                             width, height);
                painter.setPen(color(layer.chart_label_color, label_opacity));
                painter.drawText(label, Qt::AlignCenter, text);
            }
        }
        ++series_index;
    }
}

/* Monotone cubic through the points: smooth, and never overshoots a value. */
std::vector<double> monotone_slopes(const std::vector<QPointF> &points)
{
    const std::size_t count = points.size();
    std::vector<double> slopes(count, 0.0);
    if (count < 2)
        return slopes;
    std::vector<double> secants(count - 1, 0.0);
    for (std::size_t i = 0; i + 1 < count; ++i) {
        const double dx = points[i + 1].x() - points[i].x();
        secants[i] = dx != 0.0 ? (points[i + 1].y() - points[i].y()) / dx : 0.0;
    }
    slopes.front() = secants.front();
    slopes.back() = secants.back();
    for (std::size_t i = 1; i + 1 < count; ++i)
        slopes[i] = secants[i - 1] * secants[i] <= 0.0
            ? 0.0 : 2.0 / (1.0 / secants[i - 1] + 1.0 / secants[i]);
    return slopes;
}

void add_segment(QPainterPath &path, const std::vector<QPointF> &points,
                 const std::vector<double> &slopes, std::size_t index, bool smooth)
{
    const QPointF &from = points[index - 1];
    const QPointF &to = points[index];
    if (!smooth) {
        path.lineTo(to);
        return;
    }
    const double third = (to.x() - from.x()) / 3.0;
    path.cubicTo(from.x() + third, from.y() + slopes[index - 1] * third,
                 to.x() - third, to.y() - slopes[index] * third,
                 to.x(), to.y());
}

void draw_line_area(QPainter &painter, const Layer &layer, const QRectF &plot,
                    const Range &range, const DataSet &data,
                    double element_opacity, double label_opacity,
                    double progress, bool area, double local_time)
{
    const int categories = static_cast<int>(data.categories.size());
    if (categories == 0)
        return;
    const double line_width = std::max(0.25, layer.chart_line_thickness.evaluate(local_time));
    const double reach = line_width * 4.0;
    painter.save();
    painter.setClipRect(QRectF(plot.left() - reach, plot.top() - reach,
                              (plot.width() + reach * 2.0) * progress,
                              plot.height() + reach * 2.0), Qt::IntersectClip);
    for (const ChartSeries &series : data.series) {
        if (!series.visible)
            continue;
        std::vector<QPointF> points;
        std::vector<const Datum *> point_data;
        for (int category = 0; category < categories; ++category) {
            const Datum *datum = find_value(data,
                series.id.empty() ? series.name : series.id,
                data.categories[category]);
            if (!datum)
                continue;
            points.emplace_back(category_center(plot, category, categories),
                                mapped_y(plot, range, datum->value));
            point_data.push_back(datum);
        }
        if (points.empty())
            continue;
        const bool smooth = layer.chart_smooth_lines;
        const std::vector<double> slopes = monotone_slopes(points);
        QPainterPath path(points.front());
        for (std::size_t i = 1; i < points.size(); ++i)
            add_segment(path, points, slopes, i, smooth);
        if (area && series.fill_enabled && layer.chart_fill_enabled) {
            const double baseline = mapped_y(plot, range, 0.0);
            QPainterPath fill = path;
            fill.lineTo(points.back().x(), baseline);
            fill.lineTo(points.front().x(), baseline);
            fill.closeSubpath();
            if (layer.fill_type == 1) {
                painter.fillPath(fill, chart_fill_brush(
                    layer, fill.boundingRect(), series.fill_color, element_opacity));
            } else {
                /* The fill fades out towards the baseline. */
                QLinearGradient fade(QPointF(0.0, fill.boundingRect().top()),
                                     QPointF(0.0, baseline));
                fade.setColorAt(0.0, color(series.fill_color, element_opacity * 0.75));
                fade.setColorAt(1.0, color(series.fill_color, element_opacity * 0.06));
                painter.fillPath(fill, QBrush(fade));
            }
        }
        const double width = series.line_thickness >= 0.0
            ? series.line_thickness : line_width;
        if (!series.outline_enabled || !layer.chart_outline_enabled)
            continue;
        const auto line_pen = [width](const QBrush &brush) {
            return QPen(brush, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        };
        painter.setBrush(Qt::NoBrush);
        const bool one_color = std::all_of(
            point_data.begin(), point_data.end(), [&](const Datum *datum) {
                return datum->color == point_data.front()->color;
            });
        if (layer.fill_type == 1 || one_color) {
            painter.setPen(line_pen(chart_fill_brush(
                layer, plot, point_data.front()->color, element_opacity)));
            painter.drawPath(path);
        } else {
            for (std::size_t i = 1; i < points.size(); ++i) {
                QPainterPath segment(points[i - 1]);
                add_segment(segment, points, slopes, i, smooth);
                painter.setPen(line_pen(color(point_data[i - 1]->color, element_opacity)));
                painter.drawPath(segment);
            }
        }
        const double marker = width * 1.5;
        for (std::size_t i = 0; i < points.size(); ++i) {
            painter.setPen(QPen(color(point_data[i]->color, element_opacity),
                                width * 0.8));
            painter.setBrush(color(0xFFFFFFFFu, element_opacity));
            painter.drawEllipse(points[i], marker, marker);
        }
    }
    painter.restore();
    if (!layer.chart_data_labels_enabled || label_opacity <= 0.0001)
        return;
    painter.setPen(color(layer.chart_label_color, label_opacity));
    const QFontMetricsF metrics(painter.font());
    for (const Datum &datum : data.values) {
        auto category = std::find(data.categories.begin(), data.categories.end(),
                                  datum.category);
        if (category == data.categories.end())
            continue;
        const double x = category_center(
            plot, static_cast<int>(category - data.categories.begin()), categories);
        const double y = mapped_y(plot, range, datum.value);
        const QString text = formatted_number(layer, datum.value);
        const double width = metrics.horizontalAdvance(text) + 8.0;
        painter.drawText(QRectF(x - width * 0.5, y - metrics.height() - line_width * 2.0 - 4.0,
                                width, metrics.height()), Qt::AlignCenter, text);
    }
}

void draw_pie(QPainter &painter, const Layer &layer, const QRectF &plot,
              const DataSet &data, double element_opacity,
              double label_opacity, double progress, bool donut)
{
    const std::vector<const Datum *> values = pie_values(data);
    double total = 0.0;
    for (const Datum *datum : values)
        total += datum->value;
    if (total <= 0.0)
        return;
    const double diameter = std::max(1.0, std::min(plot.width(), plot.height()));
    const QRectF pie(plot.center().x() - diameter * 0.5,
                     plot.center().y() - diameter * 0.5, diameter, diameter);
    const double hole = diameter * 0.64;
    const QRectF inner(pie.center().x() - hole * 0.5, pie.center().y() - hole * 0.5,
                       hole, hole);
    /* The outline switch separates the slices with a small gap. */
    const double gap = layer.chart_outline_enabled && values.size() > 1 ? 1.2 : 0.0;
    double start = 90.0;
    for (std::size_t index = 0; index < values.size(); ++index) {
        const Datum *datum = values[index];
        const double span = 360.0 * datum->value / total * progress;
        const double drawn = std::max(0.0, span - gap);
        const double from = start - gap * 0.5;
        QPainterPath segment;
        if (donut) {
            segment.arcMoveTo(pie, from);
            segment.arcTo(pie, from, -drawn);
            segment.arcTo(inner, from - drawn, drawn);
        } else {
            segment.moveTo(pie.center());
            segment.arcTo(pie, from, -drawn);
        }
        segment.closeSubpath();
        const uint32_t argb = slice_color(*datum, index);
        const bool filled = datum->fill_enabled && layer.chart_fill_enabled;
        painter.setPen(filled ? QPen(Qt::NoPen) : QPen(color(argb, element_opacity), 2.0));
        painter.setBrush(filled
            ? chart_fill_brush(layer, segment.boundingRect(), argb, element_opacity)
            : QBrush(Qt::NoBrush));
        painter.drawPath(segment);
        if (layer.chart_data_labels_enabled && label_opacity > 0.0001 && span > 16.0) {
            const double radians = (start - span * 0.5) * 3.14159265358979323846 / 180.0;
            const double radius = diameter * (donut ? 0.41 : 0.33);
            const QPointF point(pie.center().x() + std::cos(radians) * radius,
                                pie.center().y() - std::sin(radians) * radius);
            const QFontMetricsF metrics(painter.font());
            const QString text = formatted_number(layer, datum->value);
            const double width = metrics.horizontalAdvance(text) + 8.0;
            painter.setPen(color(layer.chart_label_color, label_opacity));
            painter.drawText(QRectF(point.x() - width * 0.5,
                                    point.y() - metrics.height() * 0.5,
                                    width, metrics.height()), Qt::AlignCenter, text);
        }
        start -= span;
    }
    if (donut && layer.chart_data_labels_enabled && label_opacity > 0.0001) {
        const QFont base = painter.font();
        QFont large = base;
        large.setBold(true);
        large.setPixelSize(std::max(6, static_cast<int>(hole * 0.2)));
        painter.setFont(large);
        painter.setPen(color(layer.chart_label_color, label_opacity));
        painter.drawText(inner, Qt::AlignCenter, formatted_number(layer, total * progress));
        painter.setFont(base);
    }
}

void draw_scatter(QPainter &painter, const Layer &layer, const QRectF &plot,
                  const Range &y_range, const DataSet &data,
                  double element_opacity, double label_opacity, double progress)
{
    Range x_range{0.0, 1.0, 0.2};
    for (const Datum &datum : data.values) {
        if (!datum.has_secondary_value)
            continue;
        x_range.minimum = std::min(x_range.minimum, datum.secondary_value);
        x_range.maximum = std::max(x_range.maximum, datum.secondary_value);
    }
    /* Keep the outermost markers and their labels inside the plot. */
    const double pad = (x_range.maximum - x_range.minimum) * 0.08;
    x_range.minimum -= pad;
    x_range.maximum += pad;
    const double band = plot.width() /
        std::max(1, static_cast<int>(data.categories.size()));
    for (const Datum &datum : data.values) {
        /* Without an X value a point sits in the middle of its category. */
        const auto found = std::find(data.categories.begin(),
                                     data.categories.end(), datum.category);
        const double x = datum.has_secondary_value
            ? plot.left() + (datum.secondary_value - x_range.minimum) /
                  (x_range.maximum - x_range.minimum) * plot.width()
            : plot.left() +
                  (static_cast<double>(found - data.categories.begin()) + 0.5) * band;
        const QPointF point(x, mapped_y(plot, y_range, datum.value));
        painter.setPen(datum.outline_enabled && layer.chart_outline_enabled
            ? QPen(color(datum.color, element_opacity), 1.0)
            : QPen(Qt::NoPen));
        const QRectF marker(point.x() - 5.0 * progress,
                            point.y() - 5.0 * progress,
                            10.0 * progress, 10.0 * progress);
        painter.setBrush(datum.fill_enabled && layer.chart_fill_enabled
            ? chart_fill_brush(layer, marker, datum.fill_color, element_opacity)
            : QBrush(Qt::NoBrush));
        painter.drawEllipse(point, 5.0 * progress, 5.0 * progress);
        if (layer.chart_data_labels_enabled && label_opacity > 0.0001) {
            painter.setPen(color(layer.chart_label_color, label_opacity));
            painter.drawText(QRectF(point.x() + 7.0, point.y() - 10.0, 100.0, 20.0),
                             Qt::AlignLeft | Qt::AlignVCenter,
                             formatted_number(layer, datum.value));
        }
    }
}

} // namespace

void render(QPainter &painter, const Layer &layer, const QRectF &bounds,
            double local_time)
{
    if (layer.type != LayerType::Chart || bounds.isEmpty())
        return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    if (layer.chart_background_enabled) {
        const double radius = std::min(24.0, std::min(bounds.width(), bounds.height()) * 0.045);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color(layer.chart_background_color));
        painter.drawRoundedRect(bounds, radius, radius);
    }
    painter.setClipRect(bounds, Qt::IntersectClip);

    QFont font(QString::fromStdString(layer.chart_font_family));
    font.setPixelSize(std::max(6, static_cast<int>(std::lround(
        layer.chart_font_size.evaluate(local_time)))));
    painter.setFont(font);

    const double padding = std::max(0.0, layer.chart_padding.evaluate(local_time));
    const QRectF content = bounds.adjusted(padding, padding, -padding, -padding);
    const double left = std::max(0.0, layer.chart_margin_left.evaluate(local_time));
    const double top = std::max(0.0, layer.chart_margin_top.evaluate(local_time));
    const double right = std::max(0.0, layer.chart_margin_right.evaluate(local_time));
    const double bottom = std::max(0.0, layer.chart_margin_bottom.evaluate(local_time));
    const bool round_chart = layer.chart_type == ChartType::Pie ||
                             layer.chart_type == ChartType::Donut;
    /* Axis margins mean nothing around a circle. */
    QRectF plot = round_chart ? content : content.adjusted(left, top, -right, -bottom);

    const DataSet data = resolved_layer_data(layer, local_time);
    const double overall = std::clamp(
        layer.chart_animation_progress.evaluate(local_time), 0.0, 1.0);
    const double reveal = std::clamp(
        layer.chart_reveal_progress.evaluate(local_time), 0.0, 1.0) * overall;
    const double element_opacity = std::clamp(
        layer.chart_element_opacity.evaluate(local_time), 0.0, 1.0) * overall;
    const double label_opacity = std::clamp(
        layer.chart_label_opacity.evaluate(local_time), 0.0, 1.0) * overall;

    const std::vector<LegendEntry> entries = legend_entries(layer, data);
    const double legend_height =
        legend_layout(painter, layer, content, entries, label_opacity, false);
    if (legend_height > 0.0)
        plot.setTop(std::max(plot.top(), content.top() + legend_height +
                             QFontMetricsF(painter.font()).height() * 0.6));

    const bool horizontal = layer.chart_type == ChartType::HorizontalBar;
    const Range range = value_range(data, layer.chart_data_labels_enabled);
    if (!round_chart && layer.chart_axis_labels_enabled && !data.values.empty()) {
        /* Widen the left margin when its labels would not fit. */
        const QFontMetricsF metrics(painter.font());
        double widest = 0.0;
        if (horizontal)
            for (const std::string &category : data.categories)
                widest = std::max(widest, std::min(content.width() * 0.35,
                    metrics.horizontalAdvance(QString::fromStdString(category))));
        else
            for (int tick = 0; tick <= range.ticks(); ++tick)
                widest = std::max(widest,
                    metrics.horizontalAdvance(tick_label(layer, range, tick)));
        plot.setLeft(std::max(plot.left(), content.left() + widest + 14.0));
    }
    if (plot.width() < 2.0 || plot.height() < 2.0) {
        painter.restore();
        return;
    }

    legend_layout(painter, layer, content, entries, label_opacity, true);
    if (data.values.empty()) {
        painter.setPen(color(layer.chart_label_color, label_opacity * 0.65));
        painter.drawText(plot, Qt::AlignCenter, QStringLiteral("No chart data"));
        painter.restore();
        return;
    }

    if (!round_chart)
        draw_grid_axes(painter, layer, content, plot, range, data, label_opacity,
                       horizontal);
    switch (layer.chart_type) {
    case ChartType::Bar:
    case ChartType::HorizontalBar:
        draw_bars(painter, layer, plot, range, data, element_opacity,
                  label_opacity, reveal, local_time, horizontal);
        break;
    case ChartType::Line:
    case ChartType::Area:
        draw_line_area(painter, layer, plot, range, data, element_opacity,
                       label_opacity, reveal, layer.chart_type == ChartType::Area,
                       local_time);
        break;
    case ChartType::Pie:
    case ChartType::Donut:
        draw_pie(painter, layer, plot, data, element_opacity, label_opacity,
                 reveal, layer.chart_type == ChartType::Donut);
        break;
    case ChartType::Scatter:
        draw_scatter(painter, layer, plot, range, data, element_opacity,
                     label_opacity, reveal);
        break;
    }
    painter.restore();
}

} // namespace fxm::chart
