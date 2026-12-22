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

void SparklineGraph::reload()
{
    if (!m_monitor)
        return;
    const std::deque<double> &series = m_monitor->series(m_series);
    const std::size_t n = std::min<std::size_t>(series.size(), std::size_t(m_capacity));
    std::vector<double> samples(series.end() - std::ptrdiff_t(n), series.end());
    if (samples == m_samples)
        return;
    m_samples = std::move(samples);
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
    QPolygonF area = line;
    area.append({width(), h});
    area.append({line.first().x(), h});
    QColor fill = m_color;
    fill.setAlphaF(0.18f);
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    painter->drawPolygon(area);
    painter->setPen(QPen(m_color, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->setBrush(Qt::NoBrush);
    painter->drawPolyline(line);
}
