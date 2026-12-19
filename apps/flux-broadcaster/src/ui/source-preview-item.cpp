#include "source-preview-item.h"

#include "engine-controller.h"
#include "../engine/engine.h"

#include <QPainter>

#include <map>

using namespace flux::broadcaster::engine;

namespace {
/* The items showing a source, each with its source. */
std::map<SourcePreviewItem *, int> g_items;
} // namespace

SourcePreviewItem::SourcePreviewItem(QQuickItem *parent) : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    m_timer.setInterval(33);
    connect(&m_timer, &QTimer::timeout, this, &SourcePreviewItem::poll);
}

SourcePreviewItem::~SourcePreviewItem()
{
    if (g_items.erase(this))
        publish();
}

void SourcePreviewItem::setSource(int source)
{
    if (source == m_source)
        return;
    m_source = source;
    m_serial = 0;
    const bool had = hasPicture();
    m_image = {};
    updateRegistration();
    update();
    emit sourceChanged();
    if (had)
        emit pictureChanged();
}

double SourcePreviewItem::aspect() const
{
    return m_image.isNull() || m_image.height() == 0 ? 16.0 / 9.0 : double(m_image.width()) / m_image.height();
}

void SourcePreviewItem::itemChange(ItemChange change, const ItemChangeData &value)
{
    QQuickPaintedItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged || change == ItemSceneChange)
        QMetaObject::invokeMethod(this, &SourcePreviewItem::updateRegistration, Qt::QueuedConnection);
}

/* Shown while visible in a window with a source. */
void SourcePreviewItem::updateRegistration()
{
    const bool wanted = m_source > 0 && isVisible() && window();
    if (wanted) {
        auto found = g_items.find(this);
        if (found == g_items.end() || found->second != m_source) {
            g_items[this] = m_source;
            publish();
        }
        m_timer.start();
    } else {
        if (g_items.erase(this))
            publish();
        m_timer.stop();
    }
}

void SourcePreviewItem::publish()
{
    Engine *engine = EngineController::engine();
    if (!engine)
        return;
    std::vector<SourceId> ids;
    for (const auto &[item, source] : g_items)
        if (std::find(ids.begin(), ids.end(), SourceId(source)) == ids.end())
            ids.push_back(SourceId(source));
    engine->setSourcePreviews(std::move(ids));
}

void SourcePreviewItem::poll()
{
    Engine *engine = EngineController::engine();
    if (!engine || m_source <= 0)
        return;
    Engine::SceneThumbnail picture;
    /* Stopped or gone: nothing to show (not its last picture). */
    if (!engine->source(SourceId(m_source)) || !engine->sourcePreview(SourceId(m_source), picture)) {
        if (!m_image.isNull() && !engine->source(SourceId(m_source))) {
            m_image = {};
            m_serial = 0;
            update();
            emit pictureChanged();
        }
        return;
    }
    if (picture.serial == m_serial)
        return;
    m_serial = picture.serial;
    const bool had = hasPicture();
    const double before = aspect();
    m_image = QImage(picture.rgba.data(), int(picture.width), int(picture.height), int(picture.width) * 4,
                     QImage::Format_RGBA8888)
                  .copy();
    update();
    if (!had || before != aspect())
        emit pictureChanged();
}

void SourcePreviewItem::paint(QPainter *painter)
{
    if (m_image.isNull())
        return;
    const QSizeF area = size();
    QSizeF fitted = QSizeF(m_image.size()).scaled(area, Qt::KeepAspectRatio);
    const QRectF target((area.width() - fitted.width()) / 2, (area.height() - fitted.height()) / 2, fitted.width(),
                        fitted.height());
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(target, m_image);
}
