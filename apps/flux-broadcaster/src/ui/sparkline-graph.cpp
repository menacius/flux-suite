#include "sparkline-graph.h"

#include "performance-monitor.h"

#include <QPainter>
#include <QPainterPath>
#include <QQmlEngine>

#include <algorithm>
#include <cmath>
#include <limits>

SparklineGraph::SparklineGraph(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    /* Drawn again when the samples or the look change, not each frame. */
    connect(this, &SparklineGraph::shapeChanged, this, [this] { update(); });
}

void SparklineGraph::componentComplete()
{
    QQuickPaintedItem::componentComplete();
    if (QQmlEngine *engine = qmlEngine(this))
        m_monitor = engine->singletonInstance<PerformanceMonitor *>("Flux.Broadcaster", "PerformanceMonitor");
    if (m_monitor)
        connect(m_monitor, &PerformanceMonitor::sampled, this, &SparklineGraph::reload);
    reload();
}

void SparklineGraph::setSeriesName(const QString &name)
{
    if (name == m_series)
        return;
    m_series = name;
    emit seriesChanged();
    reload();
}

void SparklineGraph::setCapacity(int capacity)
{
    capacity = std::max(2, capacity);
    if (capacity == m_capacity)
        return;
    m_capacity = capacity;
    emit shapeChanged();
}

void SparklineGraph::setFloor(qreal floor)
{
    if (qFuzzyCompare(floor, m_floor))
        return;
    m_floor = floor;
    emit shapeChanged();
}

void SparklineGraph::setCeiling(qreal ceiling)
{
    if (qFuzzyCompare(ceiling, m_ceiling))
        return;
    m_ceiling = ceiling;
    emit shapeChanged();
}

void SparklineGraph::setColor(const QColor &color)
{
    if (color == m_color)
        return;
    m_color = color;
    emit shapeChanged();
}

void SparklineGraph::setWarningColor(const QColor &color)
{
    if (color == m_warningColor)
        return;
    m_warningColor = color;
    emit shapeChanged();
}

void SparklineGraph::setLimitColor(const QColor &color)
{
    if (color == m_limitColor)
        return;
    m_limitColor = color;
    emit shapeChanged();
}

void SparklineGraph::reload()
{
    if (!m_monitor)
        return;
    const std::deque<double> &series = m_monitor->series(m_series);
    const std::size_t n = std::min<std::size_t>(series.size(), std::size_t(m_capacity));
    std::vector<double> samples(series.end() - std::ptrdiff_t(n), series.end());
    const std::deque<double> &marks = m_monitor->sampleLevels(m_series);
    std::vector<double> levels(marks.end() - std::ptrdiff_t(std::min(marks.size(), n)), marks.end());
    levels.resize(n);
    if (samples == m_samples && levels == m_levels)
        return;
    m_samples = std::move(samples);
    m_levels = std::move(levels);
    emit samplesChanged();
    /* Hidden (another tab of the dock, a closed dock): drawn when shown. */
    update();
}

double SparklineGraph::peak() const
{
    if (m_ceiling > 0)
        return m_ceiling;
    double top = m_floor;
    for (const double value : m_samples)
        top = std::max(top, value);
    return top > 0 ? top : 1;
}

double SparklineGraph::valueAt(int ago) const
{
    if (ago < 0 || ago >= int(m_samples.size()))
        return std::numeric_limits<double>::quiet_NaN();
    return m_samples[m_samples.size() - 1 - std::size_t(ago)];
}

QPointF SparklineGraph::pointAt(int ago) const
{
    const double value = valueAt(ago);
    if (std::isnan(value))
        return {};
    const double step = width() / double(m_capacity - 1), h = height();
    return {width() - ago * step, h - 1 - std::min(1.0, value / peak()) * (h - 2)};
}

const QColor &SparklineGraph::levelColor(int level) const
{
    return level >= 2 ? m_limitColor : level == 1 ? m_warningColor : m_color;
}

QColor SparklineGraph::colorAt(int ago) const
{
    if (ago < 0 || ago >= int(m_levels.size()))
        return m_color;
    return levelColor(int(m_levels[m_levels.size() - 1 - std::size_t(ago)]));
}

void SparklineGraph::paint(QPainter *painter)
{
    const std::size_t n = m_samples.size();
    if (n < 2 || width() <= 0 || height() <= 0)
        return;
    const double top = peak(), step = width() / double(m_capacity - 1), h = height();
    QPolygonF line;
    line.reserve(qsizetype(n));
    for (std::size_t i = 0; i < n; ++i)
        line.append({width() - double(n - 1 - i) * step, h - 1 - std::min(1.0, m_samples[i] / top) * (h - 2)});

    painter->setRenderHint(QPainter::Antialiasing);
    /* The area under a stretch of the line, then the stretch itself. */
    const auto draw = [&](const QPolygonF &stretch, const QColor &color, double thickness) {
        QPolygonF area = stretch;
        area.append({stretch.last().x(), h});
        area.append({stretch.first().x(), h});
        QColor fill = color;
        fill.setAlphaF(0.18f);
        painter->setPen(Qt::NoPen);
        painter->setBrush(fill);
        painter->drawPolygon(area);
        painter->setPen(QPen(color, thickness, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPolyline(stretch);
    };
    draw(line, m_color, 1.2);
    /* Over it the samples that were a warning, then those over the limit, each
     * with the line to its neighbours; thicker, as one second may be less than
     * a pixel wide. */
    for (int level = 1; level <= 2; ++level) {
        for (std::size_t i = 0; i < n; ++i) {
            if (int(m_levels[i]) != level)
                continue;
            const std::size_t first = i > 0 ? i - 1 : 0;
            while (i + 1 < n && int(m_levels[i + 1]) == level)
                ++i;
            const std::size_t last = std::min(i + 1, n - 1);
            draw(line.mid(qsizetype(first), qsizetype(last - first + 1)), levelColor(level), 1.8);
        }
    }
}
