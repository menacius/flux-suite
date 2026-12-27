#pragma once

#include <QQuickImageProvider>

/* image://transition/<kind>?<settings>: one frame of a transition between a
 * blue "A" and an orange "B" picture, for the transition editor's preview.
 * The query holds: p (progress, 0 to 1000), dir (0 to 3, as the shader's),
 * in (swipe in), c (color, rrggbb), cp (color point, 0 to 100), pat (a
 * pattern's index), soft (softness, 0 to 100), inv (invert). */
class TransitionPreviewProvider : public QQuickImageProvider {
public:
    TransitionPreviewProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;
};
