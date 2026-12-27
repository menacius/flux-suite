#pragma once

/* The line of a Sparkline: one of PerformanceMonitor's series, newest at the
 * right, drawn with QPainter into a small texture once a second. It reads the
 * samples in C++, so none of them passes through JavaScript. The top is the
 * largest sample, at least `floor`; `ceiling` above 0 fixes it. A sample that
 * was a warning or over the limit keeps that colour until it leaves the graph. */

#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

#include <vector>

class PerformanceMonitor;

class SparklineGraph : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QString series READ seriesName WRITE setSeriesName NOTIFY seriesChanged)
    Q_PROPERTY(int capacity READ capacity WRITE setCapacity NOTIFY shapeChanged)
    Q_PROPERTY(qreal floor READ floor WRITE setFloor NOTIFY shapeChanged)
    Q_PROPERTY(qreal ceiling READ ceiling WRITE setCeiling NOTIFY shapeChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY shapeChanged)
    Q_PROPERTY(QColor warningColor READ warningColor WRITE setWarningColor NOTIFY shapeChanged)
    Q_PROPERTY(QColor limitColor READ limitColor WRITE setLimitColor NOTIFY shapeChanged)
    Q_PROPERTY(int count READ count NOTIFY samplesChanged)

public:
    explicit SparklineGraph(QQuickItem *parent = nullptr);

    QString seriesName() const { return m_series; }
    void setSeriesName(const QString &name);
    int capacity() const { return m_capacity; }
    void setCapacity(int capacity);
    qreal floor() const { return m_floor; }
    void setFloor(qreal floor);
    qreal ceiling() const { return m_ceiling; }
    void setCeiling(qreal ceiling);
    QColor color() const { return m_color; }
    void setColor(const QColor &color);
    QColor warningColor() const { return m_warningColor; }
    void setWarningColor(const QColor &color);
    QColor limitColor() const { return m_limitColor; }
    void setLimitColor(const QColor &color);
    int count() const { return int(m_samples.size()); }

    /* The sample `ago` seconds back, newest 0: its value, where it is drawn and its colour. */
    Q_INVOKABLE double valueAt(int ago) const;
    Q_INVOKABLE QPointF pointAt(int ago) const;
    Q_INVOKABLE QColor colorAt(int ago) const;

    void paint(QPainter *painter) override;

signals:
    void seriesChanged();
    void shapeChanged();
    void samplesChanged();

protected:
    void componentComplete() override;

private:
    void reload();
    double peak() const;
    const QColor &levelColor(int level) const;

    QPointer<PerformanceMonitor> m_monitor;
    QString m_series;
    std::vector<double> m_samples, m_levels; /* as many of both */
    int m_capacity = 120;
    qreal m_floor = 1, m_ceiling = 0;
    QColor m_color, m_warningColor, m_limitColor;
};
