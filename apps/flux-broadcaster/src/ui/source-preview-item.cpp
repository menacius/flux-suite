#include "source-preview-item.h"

#include "engine-controller.h"
#include "../engine/engine.h"

#include <QCoreApplication>

#include <atomic>
#include <map>

using namespace flux::broadcaster::engine;

namespace {
/* The items showing a source, each with its source. */
std::map<SourcePreviewItem *, int> g_items;
/* A picture arrived that the interface has not looked at yet. */
std::atomic<bool> g_arrived{false};
} // namespace

SourcePreviewItem::SourcePreviewItem(QQuickItem *parent) : PictureItem(parent)
{
    m_timer.setInterval(250);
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
    setPicture({});
    updateRegistration();
    emit sourceChanged();
}

void SourcePreviewItem::setLive(bool live)
{
    if (live == m_live)
        return;
    m_live = live;
    updateRegistration();
    emit liveChanged();
}

void SourcePreviewItem::itemChange(ItemChange change, const ItemChangeData &value)
{
    PictureItem::itemChange(change, value);
    if (change == ItemVisibleHasChanged || change == ItemSceneChange)
        QMetaObject::invokeMethod(this, &SourcePreviewItem::updateRegistration, Qt::QueuedConnection);
}

/* Shown while visible in a window with a source; one that stands still, until
 * it has its picture. */
void SourcePreviewItem::updateRegistration()
{
    const bool wanted = m_source > 0 && isVisible() && window() && (m_live || !hasPicture());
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
    /* Each picture is shown as it arrives, not when a timer next looks:
     * that keeps the source's own pace. */
    engine->setSourcePreviewListener([] {
        if (!g_arrived.exchange(true) && QCoreApplication::instance())
            QMetaObject::invokeMethod(QCoreApplication::instance(), &SourcePreviewItem::pollAll, Qt::QueuedConnection);
    });
    engine->setSourcePreviews(std::move(ids));
}

void SourcePreviewItem::pollAll()
{
    g_arrived = false;
    std::vector<SourcePreviewItem *> items;
    for (const auto &[item, source] : g_items)
        items.push_back(item);
    for (SourcePreviewItem *item : items)
        if (g_items.count(item))
            item->poll();
}

void SourcePreviewItem::poll()
{
    Engine *engine = EngineController::engine();
    if (!engine || m_source <= 0)
        return;
    Engine::SceneThumbnail picture;
    if (!engine->sourcePreview(SourceId(m_source), picture)) {
        /* Stopped or gone: nothing to show (not its last picture). */
        if (hasPicture() && !engine->source(SourceId(m_source))) {
            m_serial = 0;
            setPicture({});
        }
        return;
    }
    if (picture.serial == m_serial)
        return;
    if (!engine->source(SourceId(m_source))) {
        setPicture({});
        return;
    }
    m_serial = picture.serial;
    setPicture(QImage(picture.rgba.data(), int(picture.width), int(picture.height), int(picture.width) * 4,
                      QImage::Format_RGBA8888)
                   .copy());
    if (!m_live)
        updateRegistration();
}
