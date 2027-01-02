#pragma once

/* What the program's picture is measured and compared with: the scopes, and a
 * frame kept beside it. */

#include "editor.h"

#include <QQuickPaintedItem>

namespace flux::vision {

/* A waveform, a parade of the colours, a vectorscope or a histogram of what
 * the program monitor shows. */
class ScopeItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(Scope)
    Q_PROPERTY(QString kind MEMBER m_kind NOTIFY kindChanged) /* waveform, parade, vectorscope, histogram */

public:
    explicit ScopeItem(QQuickItem *parent = nullptr);
    ~ScopeItem() override;
    void paint(QPainter *painter) override;

signals:
    void kindChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData &data) override;

private:
    void look();
    void draw();
    bool m_looking = false;
    QString m_kind = QStringLiteral("waveform");
    QImage m_picture, m_trace;
};

/* The frame that was kept to compare with (Editor::keepReference). */
class ReferenceItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(ReferenceView)

public:
    explicit ReferenceItem(QQuickItem *parent = nullptr) : QQuickPaintedItem(parent)
    {
        connect(Editor::instance(), &Editor::referenceChanged, this, [this] { update(); });
    }
    void paint(QPainter *painter) override;
};

} // namespace flux::vision
