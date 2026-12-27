/* The downstream keyer: scenes and graphics held over the program, through
 * its transitions. A key is switched on and off on its own, or belongs to a
 * group: the group goes on and off as one, by hand or with the scenes it is
 * assigned to. */

#include "engine-controller.h"

#include "engine/sources/title-source.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QTimer>

#include <algorithm>
#include <map>
#include <set>

using namespace flux::broadcaster::engine;

QVariantList EngineController::keys() const
{
    QVariantList list;
    for (auto record = m_keys.rbegin(); record != m_keys.rend(); ++record) {
        QString name;
        if (record->key.scene) {
            if (const Scene *scene = findScene(record->key.scene))
                name = QString::fromStdString(scene->name);
        } else if (const SourceRecord *source = findSource(record->key.source)) {
            name = source->name;
        }
        const QVariantMap transition = itemTransitionMap(record->key.transition);
        list.append(QVariantMap{
            {QStringLiteral("transition"), transition.value(QStringLiteral("kind"))},
            {QStringLiteral("direction"), transition.value(QStringLiteral("direction"))},
            {QStringLiteral("transitionMs"), record->key.transition.ms},
            {QStringLiteral("key"), record->id},
            {QStringLiteral("group"), record->group},
            {QStringLiteral("kind"), record->key.scene ? QStringLiteral("scene") : QStringLiteral("graphic")},
            {QStringLiteral("name"), name},
            {QStringLiteral("source"), int(record->key.source)},
            {QStringLiteral("scene"), int(record->key.scene)},
            /* The switch, and whether it is on the program now. */
            {QStringLiteral("enabled"), record->enabled},
            {QStringLiteral("on"), record->on},
        });
    }
    return list;
}

QVariantList EngineController::keyGroups() const
{
    QVariantList list;
    for (const KeyGroup &group : m_keyGroups) {
        QVariantList scenes;
        for (const SceneId scene : group.scenes)
            scenes.append(int(scene));
        list.append(QVariantMap{
            {QStringLiteral("group"), group.id},
            {QStringLiteral("name"), group.name},
            {QStringLiteral("on"), group.on},
            {QStringLiteral("expanded"), group.expanded},
            {QStringLiteral("scenes"), scenes},
        });
    }
    return list;
}

EngineController::KeyRecord *EngineController::findKey(int id)
{
    const auto found = std::find_if(m_keys.begin(), m_keys.end(), [id](const KeyRecord &r) { return r.id == id; });
    return found == m_keys.end() ? nullptr : &*found;
}

EngineController::KeyGroup *EngineController::findKeyGroup(int id)
{
    const auto found = std::find_if(m_keyGroups.begin(), m_keyGroups.end(),
                                    [id](const KeyGroup &g) { return g.id == id; });
    return found == m_keyGroups.end() ? nullptr : &*found;
}

std::set<SourceId> EngineController::keyedSources() const
{
    std::set<SourceId> sources;
    const double now = engine() ? engine()->clock() : 0.0;
    for (const KeyRecord &record : m_keys) {
        /* Fading out, it is still on screen. */
        if (!record.on && record.key.to <= 0.0f && record.key.level(now) <= 0.0f)
            continue;
        if (record.key.scene)
            sources.merge(sceneSources(record.key.scene));
        else {
            sources.insert(record.key.source);
            if (const SceneId nested = shownScene(record.key.source))
                sources.merge(sceneSources(nested));
        }
    }
    return sources;
}

std::set<SourceId> EngineController::programSources() const
{
    std::set<SourceId> sources = sceneSources(m_program);
    sources.merge(keyedSources());
    return sources;
}

/* What the engine draws, bottom first: the groups (the first of the list
 * highest), then the keys without one. A scene or graphic that two groups
 * hold is drawn once. */
std::vector<DownstreamKey> EngineController::renderKeys() const
{
    std::vector<DownstreamKey> keys;
    const int above = transitionsLayer();
    const auto add = [&](int group) {
        for (const KeyRecord &record : m_keys) {
            if (record.group != group)
                continue;
            DownstreamKey key = record.key;
            key.overTransition = keyUnit(record.id) < above;
            const auto same = std::find_if(keys.begin(), keys.end(), [&](const DownstreamKey &other) {
                return other.scene == record.key.scene && other.source == record.key.source;
            });
            if (same == keys.end()) {
                keys.push_back(key);
            } else if (key.to >= same->to) {
                keys.erase(same);
                keys.push_back(key);
            }
        }
    };
    for (auto group = m_keyGroups.rbegin(); group != m_keyGroups.rend(); ++group)
        add(group->id);
    add(0);
    return keys;
}

/* The row of the keyer a key is in, top first: a key without a group has its
 * own, then each group has one. */
int EngineController::keyUnit(int key) const
{
    int loose = 0;
    for (auto record = m_keys.rbegin(); record != m_keys.rend(); ++record) {
        if (record->group)
            continue;
        if (record->id == key)
            return loose;
        ++loose;
    }
    for (const KeyRecord &record : m_keys)
        if (record.id == key)
            for (std::size_t i = 0; i < m_keyGroups.size(); ++i)
                if (m_keyGroups[i].id == record.group)
                    return loose + int(i);
    return loose;
}

int EngineController::transitionsLayer() const
{
    int rows = int(m_keyGroups.size());
    for (const KeyRecord &record : m_keys)
        rows += record.group ? 0 : 1;
    return std::clamp(m_transitionsAt, 0, rows);
}

void EngineController::moveTransitionsLayer(int delta)
{
    const int before = transitionsLayer();
    m_transitionsAt = before + delta;
    m_transitionsAt = transitionsLayer(); /* within the rows */
    if (m_transitionsAt != before)
        commit(false);
}

void EngineController::setKeyFadeMs(int ms)
{
    ms = std::clamp(ms, 0, 10000);
    if (ms == m_keyFadeMs)
        return;
    m_keyFadeMs = ms;
    emit keysChanged();
    touched();
}

void EngineController::addKeyScene(int scene, int group)
{
    const SceneId id = SceneId(scene);
    if (!findScene(id) || (group && !findKeyGroup(group)) ||
        std::any_of(m_keys.begin(), m_keys.end(), [id, group](const KeyRecord &record) {
            return record.group == group && record.key.scene == id;
        }))
        return;
    KeyRecord record;
    record.id = m_nextKeyId++;
    record.group = group;
    record.enabled = group != 0; /* in a group it follows the group */
    record.key.scene = id;
    /* A row that comes above the Transitions layer leaves it where it is. */
    if (!group && transitionsLayer() > 0)
        m_transitionsAt = transitionsLayer() + 1;
    m_keys.push_back(record);
    syncKeys();
    commit(false);
}

void EngineController::addKeyGraphic(const QString &titleId, int group)
{
    if (group && !findKeyGroup(group))
        return;
    SourceId shared = 0;
    for (const KeyRecord &record : m_keys) {
        const SourceRecord *source = findSource(record.key.source);
        if (!source)
            continue;
        const auto title = source->settings.find("title");
        if (title == source->settings.end() || QString::fromStdString(title->second) != titleId)
            continue;
        if (record.group == group)
            return;
        shared = source->id;
    }
    const QVariantMap title = motionTitle(titleId);
    if (title.isEmpty() && !shared)
        return;
    /* A source of its own, in no scene: what the key shows does not depend
     * on what the scenes do with the title. Keys of the same title share it. */
    KeyRecord record;
    record.key.source = shared ? shared
                               : createSource(SourceKind::Title, {{"title", titleId.toStdString()}},
                                              uniqueSourceName(title.value(QStringLiteral("label")).toString(), 0));
    if (!record.key.source)
        return;
    record.id = m_nextKeyId++;
    record.group = group;
    record.enabled = group != 0;
    if (!group && transitionsLayer() > 0)
        m_transitionsAt = transitionsLayer() + 1;
    m_keys.push_back(record);
    syncKeys();
    commit(false);
}

/* Destroys the source of a removed key when nothing else shows it. */
void EngineController::releaseKeySource(SourceId source)
{
    if (!source || sourceUsed(source))
        return;
    std::erase_if(m_sources, [source](const SourceRecord &record) { return record.id == source; });
    if (engine())
        engine()->destroySource(source);
}

void EngineController::removeKey(int key)
{
    const KeyRecord *record = findKey(key);
    if (!record)
        return;
    const SourceId source = record->key.source;
    if (!record->group && keyUnit(key) < transitionsLayer())
        m_transitionsAt = transitionsLayer() - 1;
    std::erase_if(m_keys, [key](const KeyRecord &r) { return r.id == key; });
    releaseKeySource(source);
    commit(false);
}

/* By delta places among the keys of its group, as listed (-1: one up). */
void EngineController::moveKey(int key, int delta)
{
    const KeyRecord *record = findKey(key);
    if (!record)
        return;
    std::vector<std::size_t> places; /* top first */
    std::size_t at = 0;
    for (std::size_t i = m_keys.size(); i-- > 0;)
        if (m_keys[i].group == record->group) {
            if (m_keys[i].id == key)
                at = places.size();
            places.push_back(i);
        }
    const int target = int(at) + delta;
    if (target < 0 || target >= int(places.size()))
        return;
    std::swap(m_keys[places[at]], m_keys[places[std::size_t(target)]]);
    commit(false);
}

void EngineController::setKeyOn(int key, bool on)
{
    KeyRecord *record = findKey(key);
    if (!record || record->enabled == on)
        return;
    record->enabled = on;
    syncKeys();
    commit(false);
}

void EngineController::setKeyTransition(int key, const QString &kind, const QString &direction, int ms)
{
    KeyRecord *record = findKey(key);
    if (!record)
        return;
    ItemTransition item = item_transition_from_json(
        {{QStringLiteral("kind"), kind}, {QStringLiteral("direction"), direction}});
    item.ms = ms <= 0 ? 0 : std::clamp(ms, 50, 20000);
    if (item == record->key.transition)
        return;
    record->key.transition = item;
    emit keysChanged();
    commit(false);
}

int EngineController::addKeyGroup()
{
    KeyGroup group;
    group.id = m_nextKeyGroupId++;
    group.name = tr("Group %1").arg(group.id);
    m_keyGroups.push_back(group);
    commit(false);
    return group.id;
}

void EngineController::renameKeyGroup(int group, const QString &name)
{
    KeyGroup *found = findKeyGroup(group);
    if (!found || name.trimmed().isEmpty())
        return;
    found->name = name.trimmed();
    commit(false);
}

void EngineController::removeKeyGroup(int group)
{
    if (!findKeyGroup(group))
        return;
    std::set<SourceId> sources;
    int loose = 0;
    for (const KeyRecord &record : m_keys)
        loose += record.group ? 0 : 1;
    for (std::size_t i = 0; i < m_keyGroups.size(); ++i)
        if (m_keyGroups[i].id == group && loose + int(i) < transitionsLayer())
            m_transitionsAt = transitionsLayer() - 1;
    for (const KeyRecord &record : m_keys)
        if (record.group == group && record.key.source)
            sources.insert(record.key.source);
    std::erase_if(m_keys, [group](const KeyRecord &record) { return record.group == group; });
    std::erase_if(m_keyGroups, [group](const KeyGroup &g) { return g.id == group; });
    for (const SourceId source : sources)
        releaseKeySource(source);
    commit(false);
}

void EngineController::moveKeyGroup(int group, int delta)
{
    for (int i = 0; i < int(m_keyGroups.size()); ++i) {
        if (m_keyGroups[std::size_t(i)].id != group)
            continue;
        const int target = i + delta;
        if (target < 0 || target >= int(m_keyGroups.size()))
            return;
        std::swap(m_keyGroups[std::size_t(i)], m_keyGroups[std::size_t(target)]);
        commit(false);
        return;
    }
}

void EngineController::setKeyGroupOn(int group, bool on)
{
    KeyGroup *found = findKeyGroup(group);
    if (!found || found->on == on)
        return;
    found->on = on;
    syncKeys();
    commit(false);
}

void EngineController::arrangeKeys(const QVariantList &rows)
{
    std::vector<int> groupOrder;            /* top first */
    std::map<int, std::vector<int>> listed; /* group (0: none) -> keys, top first */
    int current = 0, units = 0, transitionsAt = -1;
    std::set<int> seenKeys;
    for (const QVariant &entry : rows) {
        const QVariantMap row = entry.toMap();
        if (row.value(QStringLiteral("transitions")).toBool()) {
            transitionsAt = units;
        } else if (row.contains(QStringLiteral("key"))) {
            const int key = row.value(QStringLiteral("key")).toInt();
            if (!findKey(key) || !seenKeys.insert(key).second)
                return;
            listed[current].push_back(key);
            if (!current)
                ++units;
        } else if (row.contains(QStringLiteral("group"))) {
            const int group = row.value(QStringLiteral("group")).toInt();
            if (!findKeyGroup(group) ||
                std::find(groupOrder.begin(), groupOrder.end(), group) != groupOrder.end())
                return;
            groupOrder.push_back(group);
            current = group;
            ++units;
        }
    }
    /* Everything once, and no group with the same picture twice. */
    if (seenKeys.size() != m_keys.size() || groupOrder.size() != m_keyGroups.size())
        return;
    for (const auto &[group, keys] : listed) {
        std::set<std::pair<SceneId, SourceId>> pictures;
        for (const int key : keys) {
            const KeyRecord *record = findKey(key);
            if (!pictures.insert({record->key.scene, record->key.source}).second)
                return;
        }
    }
    /* m_keys: bottom first within a group (the listing reversed). */
    std::vector<KeyRecord> keys;
    std::vector<KeyGroup> groups;
    const auto take = [&](int group) {
        const auto found = listed.find(group);
        if (found == listed.end())
            return;
        for (auto key = found->second.rbegin(); key != found->second.rend(); ++key) {
            KeyRecord record = *findKey(*key);
            record.group = group;
            keys.push_back(record);
        }
    };
    for (auto group = groupOrder.rbegin(); group != groupOrder.rend(); ++group)
        take(*group);
    take(0);
    for (const int group : groupOrder)
        groups.push_back(*findKeyGroup(group));
    m_keys = std::move(keys);
    m_keyGroups = std::move(groups);
    if (transitionsAt >= 0)
        m_transitionsAt = transitionsAt;
    syncKeys();
    commit(false);
}

void EngineController::setKeyGroupExpanded(int group, bool expanded)
{
    KeyGroup *found = findKeyGroup(group);
    if (!found || found->expanded == expanded)
        return;
    found->expanded = expanded;
    emit keysChanged();
    commit(false);
}

void EngineController::setKeyGroupScene(int group, int scene, bool assigned)
{
    KeyGroup *found = findKeyGroup(group);
    const SceneId id = SceneId(scene);
    if (!found || !findScene(id))
        return;
    if (assigned)
        found->scenes.insert(id);
    else
        found->scenes.erase(id);
    /* On air at once when it is the program's. */
    if (id == m_program) {
        found->on = assigned;
        syncKeys();
    }
    commit(false);
}

/* The program changed: groups assigned to the new scene go on, those of the
 * scene that left go off; the others stay as they are. */
void EngineController::applyGroupScenes(SceneId from, SceneId to)
{
    for (KeyGroup &group : m_keyGroups) {
        if (group.scenes.count(to))
            group.on = true;
        else if (group.scenes.count(from))
            group.on = false;
    }
    syncKeys();
}

/* Brings what is on the program in line with the switches. A scene or graphic
 * that goes from one key to another stays on screen, without a fade. */
void EngineController::syncKeys()
{
    const auto wanted = [this](const KeyRecord &record) {
        if (!record.group)
            return record.enabled;
        const KeyGroup *group = findKeyGroup(record.group);
        return group && group->on && record.enabled;
    };
    using Picture = std::pair<SceneId, SourceId>;
    std::set<Picture> before, after;
    for (const KeyRecord &record : m_keys) {
        if (record.on)
            before.insert({record.key.scene, record.key.source});
        if (wanted(record))
            after.insert({record.key.scene, record.key.source});
    }
    std::set<SourceId> cued;
    bool changed = false;
    for (KeyRecord &record : m_keys) {
        const bool on = wanted(record);
        if (on == record.on)
            continue;
        record.on = on;
        ++record.generation;
        changed = true;
        const Picture picture{record.key.scene, record.key.source};
        const SourceId source = record.key.source;
        const SourceRecord *found = findSource(source);
        const Scene *scene = findScene(record.key.scene);
        logEvent(QStringLiteral("key %1\t%2")
                     .arg(on ? QStringLiteral("on") : QStringLiteral("off"),
                          scene   ? QString::fromStdString(scene->name)
                          : found ? found->name
                                  : QString()));
        if (on ? before.count(picture) > 0 : after.count(picture) > 0) {
            fadeKey(record, on ? 1.0f : 0.0f, true);
        } else if (on) {
            fadeKey(record, 1.0f);
            if (source && cued.insert(source).second)
                cueTitle(int(source));
        } else if (source && !sceneSources(m_program).count(source)) {
            /* The graphic plays out first, then the key lets go of it. */
            uncueTitle(int(source));
            fadeKeyWhenPlayedOut(record.id, record.generation, 0);
        } else {
            fadeKey(record, 0.0f);
        }
    }
    if (changed)
        emit keysChanged();
}

/* The caller commits. */
void EngineController::fadeKey(KeyRecord &record, float to, bool instant)
{
    const double now = engine() ? engine()->clock() : 0.0;
    record.key.from = instant ? to : record.key.level(now);
    record.key.to = to;
    record.key.start = now;
    const int ms = record.key.transition.kind == ItemTransition::Kind::None ? 0
                   : record.key.transition.ms > 0                           ? record.key.transition.ms
                                                                            : m_keyFadeMs;
    /* A cut still has a length (next to none): a key under the Transitions
     * layer is then shown on its own side of a scene transition. */
    record.key.seconds = instant ? 0.0 : std::max(ms / 1000.0, 1e-6);
    /* Faded out: the titles it held are no longer on the program. */
    if (to <= 0.0f && !instant)
        QTimer::singleShot(ms + 50, this, [this] { commit(false); });
}

void EngineController::fadeKeyWhenPlayedOut(int key, int generation, int polls)
{
    QTimer::singleShot(50, this, [this, key, generation, polls] {
        KeyRecord *record = findKey(key);
        /* Removed, or switched again while it waited. */
        if (!record || record->generation != generation || !engine())
            return;
        const auto title = std::dynamic_pointer_cast<TitleSource>(engine()->source(record->key.source));
        /* A stalled outro (a lost renderer): go on after 20 s. */
        if (title && (title->cueStatus().active || title->cueStatus().pending) && polls < 400) {
            fadeKeyWhenPlayedOut(key, generation, polls + 1);
        } else {
            fadeKey(*record, 0.0f);
            commit(false);
        }
    });
}

void EngineController::dropKeys(SceneId scene, SourceId source)
{
    int gone = 0;
    for (const KeyRecord &record : m_keys)
        if (!record.group && ((scene && record.key.scene == scene) || (source && record.key.source == source)) &&
            keyUnit(record.id) < transitionsLayer())
            ++gone;
    if (gone)
        m_transitionsAt = transitionsLayer() - gone;
    std::erase_if(m_keys, [&](const KeyRecord &record) {
        return (scene && record.key.scene == scene) || (source && record.key.source == source);
    });
    if (scene)
        for (KeyGroup &group : m_keyGroups)
            group.scenes.erase(scene);
}

QJsonArray EngineController::saveKeys() const
{
    QJsonArray saved;
    for (const KeyRecord &record : m_keys)
        saved.append(QJsonObject{{QStringLiteral("scene"), qint64(record.key.scene)},
                                 {QStringLiteral("source"), qint64(record.key.source)},
                                 {QStringLiteral("group"), record.group},
                                 {QStringLiteral("enabled"), record.enabled},
                                 {QStringLiteral("on"), record.on},
                                 {QStringLiteral("transition"),
                                  QJsonObject::fromVariantMap(itemTransitionMap(record.key.transition))}});
    return saved;
}

QJsonArray EngineController::saveKeyGroups() const
{
    QJsonArray saved;
    for (const KeyGroup &group : m_keyGroups) {
        QJsonArray scenes;
        for (const SceneId scene : group.scenes)
            scenes.append(qint64(scene));
        saved.append(QJsonObject{{QStringLiteral("id"), group.id},
                                 {QStringLiteral("name"), group.name},
                                 {QStringLiteral("expanded"), group.expanded},
                                 {QStringLiteral("scenes"), scenes}});
    }
    return saved;
}

void EngineController::loadKeys(const QJsonArray &saved, const QJsonArray &groups,
                                const std::map<SourceId, SourceId> &remap)
{
    for (const QJsonValue &value : groups) {
        const QJsonObject object = value.toObject();
        KeyGroup group;
        group.id = object.value(QStringLiteral("id")).toInt();
        if (group.id <= 0 || findKeyGroup(group.id))
            continue;
        group.name = object.value(QStringLiteral("name")).toString();
        group.expanded = object.value(QStringLiteral("expanded")).toBool(true);
        for (const QJsonValue &scene : object.value(QStringLiteral("scenes")).toArray())
            if (findScene(SceneId(scene.toInteger())))
                group.scenes.insert(SceneId(scene.toInteger()));
        m_nextKeyGroupId = std::max(m_nextKeyGroupId, group.id + 1);
        m_keyGroups.push_back(group);
    }
    for (const QJsonValue &value : saved) {
        const QJsonObject object = value.toObject();
        KeyRecord record;
        record.key.scene = SceneId(object.value(QStringLiteral("scene")).toInteger());
        if (!record.key.scene) {
            const auto mapped = remap.find(SourceId(object.value(QStringLiteral("source")).toInteger()));
            if (mapped == remap.end())
                continue;
            record.key.source = mapped->second;
        } else if (!findScene(record.key.scene)) {
            continue;
        }
        record.group = object.value(QStringLiteral("group")).toInt();
        if (record.group && !findKeyGroup(record.group))
            record.group = 0;
        record.id = m_nextKeyId++;
        if (const QJsonObject transition = object.value(QStringLiteral("transition")).toObject(); !transition.isEmpty()) {
            record.key.transition = item_transition_from_json(transition);
            if (transition.value(QStringLiteral("ms")).toInt() <= 0)
                record.key.transition.ms = 0;
        }
        if (record.group) {
            /* The group goes on with its scenes (applyGroupScenes). */
            record.enabled = object.value(QStringLiteral("enabled")).toBool(true);
        } else if (record.key.scene && object.value(QStringLiteral("on")).toBool()) {
            /* A scene comes back as it was; a graphic waits to be cued. */
            record.enabled = record.on = true;
            record.key.from = record.key.to = 1.0f;
        }
        m_keys.push_back(record);
    }
}
