/* The Sources list, as OBS's: several chosen at once, groups, order, copy and
 * paste (reference or duplicate), the Transform menu, colours, show and hide
 * transitions, adding an existing source, and moving, sizing and cropping
 * layers on the preview. */

#include "engine-controller.h"

#include <QRandomGenerator>
#include <QColor>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QUrl>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <utility>

using namespace flux::broadcaster::engine;

namespace {

const LayerGroup *group_of(const Scene &scene, int id)
{
    for (const LayerGroup &group : scene.groups)
        if (group.id == id)
            return &group;
    return nullptr;
}

/* The layers of a group next to each other, where the first of them is, and
 * no group without a layer on any canvas. */
void tidy(Scene &scene)
{
    const auto gather = [](std::vector<Layer> &layers) {
        std::vector<Layer> ordered;
        std::set<int> done;
        for (const Layer &layer : layers) {
            if (!layer.group) {
                ordered.push_back(layer);
            } else if (done.insert(layer.group).second) {
                for (const Layer &member : layers)
                    if (member.group == layer.group)
                        ordered.push_back(member);
            }
        }
        layers = std::move(ordered);
    };
    gather(scene.layers);
    for (auto &[canvas, layers] : scene.canvasLayers)
        gather(layers);
    std::erase_if(scene.groups, [&](const LayerGroup &group) {
        const auto has = [&](const std::vector<Layer> &layers) {
            return std::any_of(layers.begin(), layers.end(), [&](const Layer &l) { return l.group == group.id; });
        };
        return !has(scene.layers) &&
               std::none_of(scene.canvasLayers.begin(), scene.canvasLayers.end(),
                            [&](const auto &entry) { return has(entry.second); });
    });
}

/* Each list of layers of a scene: the main one and the canvases' own. */
template <class F> void each_list(Scene &scene, F f)
{
    f(scene.layers);
    for (auto &[canvas, layers] : scene.canvasLayers)
        f(layers);
}

} // namespace

bool EngineController::isLocked(const Layer &layer) const
{
    if (layer.locked)
        return true;
    const Scene *scene = findScene(editSceneId());
    const LayerGroup *group = scene && layer.group ? group_of(*scene, layer.group) : nullptr;
    return group && group->locked;
}

/* `visible` is the layer's own eye and its group's, together. */
void EngineController::applyVisibility(Scene &scene)
{
    const double now = engine() ? engine()->clock() : 0.0;
    each_list(scene, [&](std::vector<Layer> &layers) {
        for (Layer &layer : layers) {
            const LayerGroup *group = layer.group ? group_of(scene, layer.group) : nullptr;
            const bool visible = layer.eye && (!group || group->visible);
            if (visible != layer.visible) {
                layer.visible = visible;
                layer.changed = now;
                layer.once = layer.next;
                /* The state is drawn until the hide transition is over. */
                const ItemTransition &leaving = layer.transitionNow();
                if (!visible && leaving.kind != ItemTransition::Kind::None)
                    QTimer::singleShot(leaving.ms + 50, this, [this] { emit audioSourcesChanged(); });
            }
            layer.next.reset();
        }
    });
}

/* ---- selection ---- */

std::vector<int> EngineController::selectedIndices() const
{
    const std::vector<Layer> &layers = shownLayers();
    std::vector<int> list;
    if (m_selectedLayer < 0 || m_selectedLayer >= int(layers.size()))
        return list;
    /* Something else chose a layer: the others are let go. */
    if (!m_selection.count(layers[std::size_t(m_selectedLayer)].id))
        return {m_selectedLayer};
    for (int i = 0; i < int(layers.size()); ++i)
        if (m_selection.count(layers[std::size_t(i)].id))
            list.push_back(i);
    return list;
}

QVariantList EngineController::selection() const
{
    QVariantList list;
    for (const int index : selectedIndices())
        list.append(index);
    return list;
}

void EngineController::setSelection(const std::vector<int> &indices, int primary)
{
    const std::vector<Layer> &layers = shownLayers();
    m_selection.clear();
    for (const int index : indices)
        if (index >= 0 && index < int(layers.size()))
            m_selection.insert(layers[std::size_t(index)].id);
    m_selectedLayer = m_selection.empty() ? -1 : primary;
    emit selectionChanged();
}

/* Ctrl: one more or one less. */
void EngineController::toggleSelected(int index)
{
    std::vector<int> list = selectedIndices();
    const auto found = std::find(list.begin(), list.end(), index);
    if (found == list.end()) {
        list.push_back(index);
        setSelection(list, index);
    } else {
        list.erase(found);
        setSelection(list, list.empty() ? -1 : list.back());
    }
}

/* Shift: everything from the chosen one to this one. */
void EngineController::selectTo(int index)
{
    if (m_selectedLayer < 0) {
        selectLayer(index);
        return;
    }
    std::vector<int> list;
    for (int i = std::min(index, m_selectedLayer); i <= std::max(index, m_selectedLayer); ++i)
        list.push_back(i);
    const int primary = m_selectedLayer;
    setSelection(list, primary);
}

void EngineController::selectGroup(int group)
{
    const std::vector<Layer> &layers = shownLayers();
    std::vector<int> list;
    for (int i = 0; i < int(layers.size()); ++i)
        if (layers[std::size_t(i)].group == group)
            list.push_back(i);
    setSelection(list, list.empty() ? -1 : list.front());
}

/* ---- removing and order ---- */

void EngineController::releaseSource(SourceId source)
{
    const SourceRecord *record = findSource(source);
    /* A source no scene uses any more is closed (cameras are exclusive). */
    if (!record || sourceUsed(source) || record->settings.count("global"))
        return;
    std::erase_if(m_sources, [source](const SourceRecord &r) { return r.id == source; });
    if (engine())
        engine()->destroySource(source);
}

void EngineController::removeSelected()
{
    std::vector<Layer> *layers = editLayers();
    Scene *scene = findScene(editSceneId());
    if (!layers || !scene)
        return;
    std::vector<int> indices = selectedIndices();
    std::vector<SourceId> gone;
    for (auto it = indices.rbegin(); it != indices.rend(); ++it) {
        gone.push_back((*layers)[std::size_t(*it)].source);
        layers->erase(layers->begin() + *it);
    }
    if (gone.empty())
        return;
    tidy(*scene);
    for (const SourceId source : gone)
        releaseSource(source);
    m_selectedLayer = -1;
    m_selection.clear();
    emit selectionChanged();
    commit();
}

/* action: up, down, top, bottom. Inside a group the chosen move within it,
 * unless all of it is chosen; outside, a group is stepped over as one. */
void EngineController::orderSelected(const QString &action)
{
    std::vector<Layer> *layers = editLayers();
    Scene *scene = findScene(editSceneId());
    const std::vector<int> indices = selectedIndices();
    if (!layers || !scene || indices.empty())
        return;
    std::set<LayerId> chosen;
    for (const int index : indices)
        chosen.insert((*layers)[std::size_t(index)].id);
    const LayerId primary = (*layers)[std::size_t(m_selectedLayer)].id;

    const int group = (*layers)[std::size_t(m_selectedLayer)].group;
    const auto members = std::count_if(layers->begin(), layers->end(),
                                       [group](const Layer &l) { return group && l.group == group; });
    const bool within = group && int(indices.size()) < members &&
                        std::all_of(indices.begin(), indices.end(), [&](int i) {
                            return (*layers)[std::size_t(i)].group == group;
                        });

    /* What moves as one: a layer, or a whole group. */
    std::vector<std::vector<Layer>> units;
    std::size_t first = 0, last = 0;
    for (std::size_t i = 0; i < layers->size(); ++i) {
        const Layer &layer = (*layers)[i];
        if (within) {
            if (layer.group != group)
                continue;
            if (units.empty())
                first = i;
            last = i;
            units.push_back({layer});
        } else if (!layer.group || units.empty() || units.back().front().group != layer.group) {
            units.push_back({layer});
        } else {
            units.back().push_back(layer);
        }
    }
    const auto taken = [&](const std::vector<Layer> &unit) {
        return std::any_of(unit.begin(), unit.end(), [&](const Layer &l) { return chosen.count(l.id) > 0; });
    };
    if (action == QLatin1String("top") || action == QLatin1String("bottom")) {
        const bool top = action == QLatin1String("top");
        std::stable_partition(units.begin(), units.end(),
                              [&](const std::vector<Layer> &unit) { return taken(unit) == top; });
    } else if (action == QLatin1String("up")) {
        for (std::size_t i = 1; i < units.size(); ++i)
            if (taken(units[i]) && !taken(units[i - 1]))
                std::swap(units[i], units[i - 1]);
    } else if (action == QLatin1String("down")) {
        for (std::size_t i = units.size(); i-- > 1;)
            if (taken(units[i - 1]) && !taken(units[i]))
                std::swap(units[i], units[i - 1]);
    } else {
        return;
    }
    std::vector<Layer> ordered;
    for (const auto &unit : units)
        ordered.insert(ordered.end(), unit.begin(), unit.end());
    if (within)
        std::copy(ordered.begin(), ordered.end(), layers->begin() + first);
    else
        *layers = ordered;
    Q_UNUSED(last);
    std::vector<int> now;
    int at = -1;
    for (int i = 0; i < int(layers->size()); ++i) {
        const LayerId id = (*layers)[std::size_t(i)].id;
        if (chosen.count(id))
            now.push_back(i);
        if (id == primary)
            at = i;
    }
    setSelection(now, at);
    commit();
}

/* Dragged in the list: the layer at `from` goes before the one at `to` (the
 * list's size: to the end), into `group` (0: none). */
void EngineController::dragLayer(int from, int to, int group)
{
    std::vector<Layer> *layers = editLayers();
    Scene *scene = findScene(editSceneId());
    if (!layers || !scene || from < 0 || from >= int(layers->size()) || to < 0 || to > int(layers->size()) ||
        (group && !group_of(*scene, group)))
        return;
    Layer moved = (*layers)[std::size_t(from)];
    layers->erase(layers->begin() + from);
    if (to > from)
        --to;
    moved.group = group;
    layers->insert(layers->begin() + to, moved);
    const LayerId id = moved.id;
    tidy(*scene);
    applyVisibility(*scene);
    for (int i = 0; i < int(layers->size()); ++i)
        if ((*layers)[std::size_t(i)].id == id)
            setSelection({i}, i);
    commit();
}

void EngineController::dragGroup(int group, int to)
{
    std::vector<Layer> *layers = editLayers();
    Scene *scene = findScene(editSceneId());
    if (!layers || !scene || !group_of(*scene, group) || to < 0 || to > int(layers->size()))
        return;
    /* Not inside another group: before that group instead. */
    while (to > 0 && to < int(layers->size()) && (*layers)[std::size_t(to)].group &&
           (*layers)[std::size_t(to)].group != group &&
           (*layers)[std::size_t(to - 1)].group == (*layers)[std::size_t(to)].group)
        --to;
    std::vector<Layer> members, rest;
    int before = 0; /* of the layers before `to`, those that stay */
    for (int i = 0; i < int(layers->size()); ++i) {
        const Layer &layer = (*layers)[std::size_t(i)];
        if (layer.group == group) {
            members.push_back(layer);
        } else {
            rest.push_back(layer);
            if (i < to)
                ++before;
        }
    }
    if (members.empty())
        return;
    rest.insert(rest.begin() + before, members.begin(), members.end());
    *layers = std::move(rest);
    tidy(*scene);
    selectGroup(group);
    commit();
}

/* ---- groups ---- */

QVariantList EngineController::layerGroups() const
{
    QVariantList list;
    if (const Scene *scene = findScene(editSceneId()))
        for (const LayerGroup &group : scene->groups)
            list.append(QVariantMap{{QStringLiteral("group"), group.id},
                                    {QStringLiteral("name"), QString::fromStdString(group.name)},
                                    {QStringLiteral("visible"), group.visible},
                                    {QStringLiteral("locked"), group.locked},
                                    {QStringLiteral("expanded"), group.expanded},
                                    {QStringLiteral("filterCount"), int(group.filters.size())}});
    return list;
}

void EngineController::groupSelected()
{
    std::vector<Layer> *layers = editLayers();
    Scene *scene = findScene(editSceneId());
    const std::vector<int> indices = selectedIndices();
    if (!layers || !scene || indices.empty())
        return;
    int id = 1;
    for (const LayerGroup &group : scene->groups)
        id = std::max(id, group.id + 1);
    scene->groups.push_back({id, tr("Group %1").arg(id).toStdString()});
    std::vector<Layer> members, rest;
    for (int i = 0; i < int(layers->size()); ++i) {
        const bool chosen = std::find(indices.begin(), indices.end(), i) != indices.end();
        (chosen ? members : rest).push_back((*layers)[std::size_t(i)]);
        if (chosen)
            members.back().group = id;
    }
    /* Where the topmost of them was, not inside another group. */
    std::size_t at = std::min(std::size_t(indices.front()), rest.size());
    while (at > 0 && at < rest.size() && rest[at].group && rest[at - 1].group == rest[at].group)
        --at;
    rest.insert(rest.begin() + at, members.begin(), members.end());
    *layers = std::move(rest);
    tidy(*scene);
    applyVisibility(*scene);
    selectGroup(id);
    commit();
}

void EngineController::ungroup(int group)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || !group_of(*scene, group))
        return;
    each_list(*scene, [group](std::vector<Layer> &layers) {
        for (Layer &layer : layers)
            if (layer.group == group)
                layer.group = 0;
    });
    tidy(*scene);
    applyVisibility(*scene);
    emit selectionChanged();
    commit();
}

void EngineController::removeGroup(int group)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || !group_of(*scene, group))
        return;
    std::set<SourceId> gone;
    each_list(*scene, [&](std::vector<Layer> &layers) {
        for (const Layer &layer : layers)
            if (layer.group == group)
                gone.insert(layer.source);
        std::erase_if(layers, [group](const Layer &l) { return l.group == group; });
    });
    tidy(*scene);
    for (const SourceId source : gone)
        releaseSource(source);
    m_selectedLayer = -1;
    emit selectionChanged();
    commit();
}

void EngineController::renameGroup(int group, const QString &name)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || name.trimmed().isEmpty())
        return;
    for (LayerGroup &g : scene->groups)
        if (g.id == group)
            g.name = name.trimmed().toStdString();
    commit();
}

/* key: visible, locked or expanded. */
void EngineController::setGroupFlag(int group, const QString &key, bool value)
{
    Scene *scene = findScene(editSceneId());
    if (!scene)
        return;
    for (LayerGroup &g : scene->groups) {
        if (g.id != group)
            continue;
        if (key == QLatin1String("visible"))
            g.visible = value;
        else if (key == QLatin1String("locked"))
            g.locked = value;
        else if (key == QLatin1String("expanded"))
            g.expanded = value;
    }
    applyVisibility(*scene);
    emit selectionChanged();
    commit();
}

/* ---- adding ---- */

namespace {

/* The scene a scene source shows; 0 for the other kinds. */
SceneId scene_of(SourceKind kind, const SourceSettings &settings)
{
    const auto scene = settings.find("scene");
    return kind == SourceKind::Scene && scene != settings.end()
               ? SceneId(QString::fromStdString(scene->second).toULongLong())
               : 0;
}

} // namespace

/* Scenes and sources share one set of names, as in OBS. A scene and the
 * source that shows it are the same thing there, so they may share theirs. */
bool EngineController::sourceNameTaken(const QString &name, SourceId except, SceneId scene) const
{
    return std::any_of(m_sources.begin(), m_sources.end(),
                       [&](const SourceRecord &r) {
                           return r.id != except && r.name == name &&
                                  !(scene && !except && scene_of(r.kind, r.settings) == scene);
                       }) ||
           std::any_of(m_scenes.begin(), m_scenes.end(), [&](const Scene &s) {
               return s.id != scene && QString::fromStdString(s.name) == name;
           });
}

QString EngineController::uniqueSourceName(const QString &wanted, SourceId except, SceneId scene) const
{
    QString name = wanted;
    for (int n = 2; sourceNameTaken(name, except, scene); ++n)
        name = QStringLiteral("%1 %2").arg(wanted).arg(n);
    return name;
}

EngineController::SourceRecord *EngineController::sourceOfScene(SceneId scene)
{
    for (SourceRecord &record : m_sources)
        if (scene && scene_of(record.kind, record.settings) == scene)
            return &record;
    return nullptr;
}

/* `outer` is `inner`, or shows it at some depth: it cannot go into it. */
bool EngineController::sceneHolds(SceneId outer, SceneId inner) const
{
    std::set<SceneId> visited;
    std::vector<SceneId> pending{outer};
    while (!pending.empty()) {
        const SceneId current = pending.back();
        pending.pop_back();
        if (current == inner)
            return true;
        const Scene *scene = findScene(current);
        if (!scene || !visited.insert(current).second)
            continue;
        const auto add = [&](const std::vector<Layer> &layers) {
            for (const Layer &layer : layers)
                if (const SourceRecord *record = findSource(layer.source))
                    if (const SceneId nested = scene_of(record->kind, record->settings))
                        pending.push_back(nested);
        };
        add(scene->layers);
        for (const auto &[canvas, layers] : scene->canvasLayers)
            add(layers);
    }
    return false;
}

QVariantList EngineController::existingSources() const
{
    std::map<SourceId, QStringList> scenes;
    std::set<SourceId> here;
    for (const Scene &scene : m_scenes) {
        std::set<SourceId> inScene;
        for (const Layer &layer : scene.layers)
            inScene.insert(layer.source);
        for (const auto &[canvas, layers] : scene.canvasLayers)
            for (const Layer &layer : layers)
                inScene.insert(layer.source);
        for (const SourceId source : inScene)
            scenes[source].append(QString::fromStdString(scene.name));
        if (scene.id == editSceneId())
            here = std::move(inScene);
    }
    std::vector<const SourceRecord *> records;
    for (const SourceRecord &record : m_sources) {
        const SceneId shown = scene_of(record.kind, record.settings);
        /* Not the keyer's own graphics, which are in no scene. */
        if (!record.settings.count("global") && (scenes.count(record.id) || !sourceUsed(record.id)) &&
            !(shown && sceneHolds(shown, editSceneId())))
            records.push_back(&record);
    }
    std::sort(records.begin(), records.end(), [](const auto *a, const auto *b) { return a->id > b->id; });
    QVariantList list;
    for (const SourceRecord *record : records) {
        const QVariantMap info = sourceInfo(int(record->id));
        list.append(QVariantMap{
            {QStringLiteral("source"), int(record->id)},
            {QStringLiteral("name"), record->name},
            {QStringLiteral("kind"), info.value(QStringLiteral("kindId"))},
            {QStringLiteral("plugin"), info.value(QStringLiteral("plugin"))},
            {QStringLiteral("icon"), info.value(QStringLiteral("icon"))},
            {QStringLiteral("video"), info.value(QStringLiteral("video"))},
            {QStringLiteral("virtualSet"), isVirtualSet(*record)},
            {QStringLiteral("title"), info.value(QStringLiteral("settings")).toMap().value(QStringLiteral("title"))},
            {QStringLiteral("scenes"), scenes[record->id]},
            {QStringLiteral("here"), here.count(record->id) > 0},
        });
    }
    return list;
}

void EngineController::addExistingSource(int source, bool visible)
{
    const SourceRecord *record = findSource(SourceId(source));
    if (!record)
        return;
    if (const SceneId shown = scene_of(record->kind, record->settings); shown && sceneHolds(shown, editSceneId())) {
        setError(tr("A scene cannot be inside itself."));
        return;
    }
    addLayer(SourceId(source), visible);
}

/* ---- copy and paste ---- */

void EngineController::copySelected()
{
    const std::vector<Layer> &layers = shownLayers();
    m_clipboard.clear();
    m_clipboardGroups.clear();
    const std::vector<int> indices = selectedIndices();
    std::set<int> groups;
    for (const int index : indices) {
        const Layer &layer = layers[std::size_t(index)];
        if (const SourceRecord *record = findSource(layer.source)) {
            m_clipboard.push_back({layer, *record});
            if (layer.group)
                groups.insert(layer.group);
        }
    }
    /* A group goes with them when all of its layers were chosen. */
    if (const Scene *scene = findScene(editSceneId()))
        for (const int group : groups) {
            const LayerGroup *found = group_of(*scene, group);
            bool whole = found != nullptr;
            for (int i = 0; whole && i < int(layers.size()); ++i)
                if (layers[std::size_t(i)].group == group &&
                    std::find(indices.begin(), indices.end(), i) == indices.end())
                    whole = false;
            if (whole)
                m_clipboardGroups.push_back(*found);
        }
    emit selectionChanged();
}

/* Reference: the same sources again. Otherwise copies of them, with their
 * settings and filters. */
void EngineController::pasteLayers(bool reference)
{
    Scene *scene = findScene(editSceneId());
    if (!scene || m_clipboard.empty())
        return;
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        layers = &scene->layers;
    /* The groups copied whole, new in this scene. */
    std::map<int, int> regrouped;
    int nextGroup = 1;
    for (const LayerGroup &group : scene->groups)
        nextGroup = std::max(nextGroup, group.id + 1);
    for (const LayerGroup &group : m_clipboardGroups) {
        LayerGroup copy = group;
        copy.id = nextGroup++;
        scene->groups.push_back(copy);
        regrouped[group.id] = copy.id;
    }
    std::vector<Layer> pasted;
    /* Sources removed since the copy, made again once each. */
    std::map<SourceId, SourceId> remade;
    for (const ClipboardLayer &item : m_clipboard) {
        Layer layer = item.layer;
        layer.id = m_nextLayerId++;
        const auto group = regrouped.find(layer.group);
        layer.group = group != regrouped.end() ? group->second : 0;
        layer.changed = 0;
        layer.visible = layer.eye;
        const SourceRecord &copy = item.source;
        const SceneId shown = scene_of(copy.kind, copy.settings);
        if (shown && (!findScene(shown) || sceneHolds(shown, scene->id))) {
            setError(tr("%1 cannot be shown in this scene.").arg(copy.name));
            continue;
        }
        const SourceRecord *original = findSource(layer.source);
        if (!original && shown)
            original = sourceOfScene(shown);
        /* A device, a scene or a WHIP address is one thing: no copies of its
         * source (OBS's "do not duplicate"). */
        const bool single = shown || copy.kind == SourceKind::Camera || copy.kind == SourceKind::AudioInput ||
                            copy.kind == SourceKind::AudioOutput || copy.kind == SourceKind::AudioApplication ||
                            copy.kind == SourceKind::WhipInput;
        if (original && (reference || single)) {
            layer.source = original->id;
        } else if (const auto again = remade.find(layer.source);
                   (reference || single) && again != remade.end()) {
            layer.source = again->second;
        } else {
            const SourceId created = createSource(copy.kind, copy.settings, uniqueSourceName(copy.name, 0, shown));
            if (!created)
                continue;
            remade[layer.source] = created;
            if (SourceRecord *record = findSourceRecord(created)) {
                record->filters = copy.filters;
                record->audioFilters = copy.audioFilters;
            }
            layer.source = created;
        }
        pasted.push_back(layer);
    }
    layers->insert(layers->begin(), pasted.begin(), pasted.end());
    tidy(*scene);
    applyVisibility(*scene);
    std::vector<int> chosen;
    for (int i = 0; i < int(layers->size()); ++i)
        if (std::any_of(pasted.begin(), pasted.end(), [&](const Layer &l) { return l.id == (*layers)[std::size_t(i)].id; }))
            chosen.push_back(i);
    setSelection(chosen, chosen.empty() ? -1 : chosen.front());
    commit();
}

void EngineController::copyTransform()
{
    if (const Layer *layer = selected()) {
        m_copiedTransform = layer->transform;
        emit selectionChanged();
    }
}

void EngineController::pasteTransform()
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || !m_copiedTransform)
        return;
    for (const int index : selectedIndices()) {
        Layer &layer = (*layers)[std::size_t(index)];
        if (!isLocked(layer))
            layer.transform = *m_copiedTransform;
    }
    emit selectionChanged();
    commit(false);
}

void EngineController::copyFilters()
{
    const Layer *layer = selected();
    const SourceRecord *record = layer ? findSource(layer->source) : nullptr;
    if (!record)
        return;
    m_copiedFilters = {{record->filters, record->audioFilters}};
    emit selectionChanged();
}

void EngineController::pasteFilters()
{
    const std::vector<Layer> &layers = shownLayers();
    if (!m_copiedFilters)
        return;
    for (const int index : selectedIndices())
        if (SourceRecord *record = findSourceRecord(layers[std::size_t(index)].source)) {
            record->filters.insert(record->filters.end(), m_copiedFilters->first.begin(),
                                   m_copiedFilters->first.end());
            for (auto filter : m_copiedFilters->second) {
                /* A plugin's copy is an instance of its own. */
                if (filter.values.count("_uid"))
                    filter.values["_uid"] = double(QRandomGenerator::global()->bounded(1, 2147483646));
                record->audioFilters.push_back(std::move(filter));
            }
            emit filtersChanged(QStringLiteral("video:%1").arg(record->id));
            emit filtersChanged(QStringLiteral("audio:%1").arg(record->id));
        }
    commit(false);
}

/* ---- transform ---- */

/* A layer's rectangle (or bounding box) on the viewed canvas as it is now. */
LayerTransform EngineController::placedTransform(const Layer &layer) const
{
    LayerTransform t = layer.transform;
    if (engine()) {
        const auto [w, h] = engine()->sourceSize(layer.source);
        t = settled_transform(viewSize(), w, h, t);
    }
    t.fit = false;
    return t;
}

/* reset, rotate_cw, rotate_ccw, rotate_180, flip_h, flip_v, fit, stretch,
 * fill, center, center_h, center_v. */
void EngineController::transformSelected(const QString &action)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || !engine())
        return;
    const Canvas canvas = viewSize();
    const float W = float(canvas.width), H = float(canvas.height);
    for (const int index : selectedIndices()) {
        Layer &layer = (*layers)[std::size_t(index)];
        if (isLocked(layer))
            continue;
        const auto [sw, sh] = engine()->sourceSize(layer.source);
        LayerTransform t = placedTransform(layer);
        if (action == QLatin1String("reset")) {
            /* The source's own size, at the top left, as OBS's. */
            const LayerTransform old = t;
            t = LayerTransform{};
            t.width = sw ? float(sw) : W;
            t.height = sh ? float(sh) : H;
            t.fit = false;
            t.forWidth = float(sw);
            t.forHeight = float(sh);
            t.scaling = old.scaling;
            t.fsrSharpness = old.fsrSharpness;
        } else if (action == QLatin1String("rotate_cw")) {
            t.rotation = std::fmod(t.rotation + 90.0f, 360.0f);
        } else if (action == QLatin1String("rotate_ccw")) {
            t.rotation = std::fmod(t.rotation + 270.0f, 360.0f);
        } else if (action == QLatin1String("rotate_180")) {
            t.rotation = std::fmod(t.rotation + 180.0f, 360.0f);
        } else if (action == QLatin1String("flip_h")) {
            t.flipH = !t.flipH;
        } else if (action == QLatin1String("flip_v")) {
            t.flipV = !t.flipV;
        } else if (action == QLatin1String("fit")) {
            t.rotation = 0;
            t.fit = true;
            t.bounds = LayerBounds::None;
        } else if (action == QLatin1String("fill") || action == QLatin1String("stretch")) {
            /* The canvas as a bounding box, as OBS does it: covered, or
             * filled whatever the shape, also when the source changes size. */
            t.x = t.y = t.rotation = 0;
            t.width = W;
            t.height = H;
            t.bounds = action == QLatin1String("fill") ? LayerBounds::ScaleOuter : LayerBounds::Stretch;
            t.boundsAlign = 4;
        } else if (action == QLatin1String("center") || action == QLatin1String("center_h") ||
                   action == QLatin1String("center_v")) {
            if (action != QLatin1String("center_v"))
                t.x = (W - t.width) * 0.5f;
            if (action != QLatin1String("center_h"))
                t.y = (H - t.height) * 0.5f;
        } else {
            return;
        }
        layer.transform = t;
    }
    emit selectionChanged();
    commit(false);
}

void EngineController::setSelectedBounds(const QString &bounds)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || !engine())
        return;
    const LayerBounds wanted = layer_bounds_from_id(bounds.toStdString());
    for (const int index : selectedIndices()) {
        Layer &layer = (*layers)[std::size_t(index)];
        if (isLocked(layer))
            continue;
        LayerTransform t = placedTransform(layer);
        if (wanted == LayerBounds::None && t.bounds != LayerBounds::None) {
            /* As it shows in the box, without the box. */
            const auto [w, h] = engine()->sourceSize(layer.source);
            t.boundsCrop = false;
            t = content_transform(viewSize(), w, h, t);
        }
        t.bounds = wanted;
        layer.transform = t;
    }
    emit selectionChanged();
    commit(false);
}

/* ---- colour and item transitions ---- */

void EngineController::setSelectedColor(const QString &color)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        return;
    for (const int index : selectedIndices())
        (*layers)[std::size_t(index)].color = color.toStdString();
    emit selectionChanged();
    commit();
}

/* ---- blending ---- */

void EngineController::setSelectedBlend(const QString &blend)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        return;
    for (const int index : selectedIndices())
        if (Layer &layer = (*layers)[std::size_t(index)]; !isLocked(layer))
            layer.blend = layer_blend_from_id(blend.toStdString());
    emit selectionChanged();
    commit();
}

Layer *EngineController::layerOfSource(int source)
{
    if (Layer *layer = selected(); layer && layer->source == SourceId(source))
        return layer;
    if (std::vector<Layer> *layers = editLayers())
        for (Layer &layer : *layers)
            if (layer.source == SourceId(source))
                return &layer;
    return nullptr;
}

QString EngineController::sourceBlend(int source) const
{
    const Layer *layer = const_cast<EngineController *>(this)->layerOfSource(source);
    return layer ? QString::fromLatin1(layer_blend_id(layer->blend)) : QString();
}

void EngineController::setSourceBlend(int source, const QString &blend)
{
    Layer *layer = layerOfSource(source);
    if (!layer || isLocked(*layer))
        return;
    layer->blend = layer_blend_from_id(blend.toStdString());
    emit selectionChanged();
    commit();
}

/* show: the show transition, else the hide one. kind: none, fade, slide or
 * swipe; direction: left, right, up or down. */
void EngineController::setItemTransition(bool show, const QString &kind, const QString &direction, int ms)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        return;
    ItemTransition item;
    item.kind = kind == QLatin1String("fade")    ? ItemTransition::Kind::Fade
                : kind == QLatin1String("slide") ? ItemTransition::Kind::Slide
                : kind == QLatin1String("swipe") ? ItemTransition::Kind::Swipe
                                                 : ItemTransition::Kind::None;
    item.direction = direction == QLatin1String("right")  ? Direction::Right
                     : direction == QLatin1String("up")   ? Direction::Up
                     : direction == QLatin1String("down") ? Direction::Down
                                                          : Direction::Left;
    item.ms = std::clamp(ms, 50, 20000);
    for (const int index : selectedIndices())
        (show ? (*layers)[std::size_t(index)].show : (*layers)[std::size_t(index)].hide) = item;
    emit selectionChanged();
    commit();
}

/* ---- the preview ---- */

QVariantList EngineController::layerRects() const
{
    QVariantList list;
    if (!engine())
        return list;
    const std::vector<Layer> &layers = shownLayers();
    const std::vector<int> chosen = selectedIndices();
    for (int i = 0; i < int(layers.size()); ++i) {
        const Layer &layer = layers[std::size_t(i)];
        const auto [w, h] = engine()->sourceSize(layer.source);
        if (!layer.visible || !w || !h) /* nothing to see: sound, or no picture yet */
            continue;
        const LayerTransform t = placedTransform(layer);
        LayerTransform inside = t;
        inside.boundsCrop = false;
        inside = content_transform(viewSize(), w, h, inside);
        const double cw = cropped_width(t, w), ch = cropped_height(t, h);
        list.append(QVariantMap{
            {QStringLiteral("index"), i},
            {QStringLiteral("x"), double(t.x)},
            {QStringLiteral("y"), double(t.y)},
            {QStringLiteral("width"), double(t.width)},
            {QStringLiteral("height"), double(t.height)},
            {QStringLiteral("rotation"), double(t.rotation)},
            {QStringLiteral("bounds"), t.bounds != LayerBounds::None},
            {QStringLiteral("aspect"), cw / ch},
            {QStringLiteral("flipH"), t.flipH},
            {QStringLiteral("flipV"), t.flipV},
            {QStringLiteral("cropLeft"), double(t.cropLeft)},
            {QStringLiteral("cropTop"), double(t.cropTop)},
            {QStringLiteral("cropRight"), double(t.cropRight)},
            {QStringLiteral("cropBottom"), double(t.cropBottom)},
            {QStringLiteral("scaleX"), inside.width / cw},
            {QStringLiteral("scaleY"), inside.height / ch},
            {QStringLiteral("locked"), isLocked(layer)},
            {QStringLiteral("selected"), std::find(chosen.begin(), chosen.end(), i) != chosen.end()},
        });
    }
    return list;
}

/* While the mouse is down only the engine hears of it; finishEdit() saves. */
void EngineController::moveSelectedBy(double dx, double dy)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers)
        return;
    for (const int index : selectedIndices()) {
        Layer &layer = (*layers)[std::size_t(index)];
        if (isLocked(layer))
            continue;
        LayerTransform t = placedTransform(layer);
        t.x += float(dx);
        t.y += float(dy);
        layer.transform = t;
    }
    pushState();
    emit selectionChanged();
}

void EngineController::setLayerRect(int index, double x, double y, double width, double height, bool flipH,
                                    bool flipV)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || index < 0 || index >= int(layers->size()) || isLocked((*layers)[std::size_t(index)]))
        return;
    Layer &layer = (*layers)[std::size_t(index)];
    LayerTransform t = placedTransform(layer);
    t.x = float(x);
    t.y = float(y);
    t.width = std::max(1.0f, float(width));
    t.height = std::max(1.0f, float(height));
    t.flipH = flipH;
    t.flipV = flipV;
    layer.transform = t;
    pushState();
    emit selectionChanged();
}

void EngineController::setLayerRotation(int index, double degrees)
{
    std::vector<Layer> *layers = editLayers();
    if (!layers || index < 0 || index >= int(layers->size()) || isLocked((*layers)[std::size_t(index)]))
        return;
    Layer &layer = (*layers)[std::size_t(index)];
    LayerTransform t = placedTransform(layer);
    t.rotation = float(std::fmod(std::fmod(degrees, 360.0) + 360.0, 360.0));
    layer.transform = t;
    pushState();
    emit selectionChanged();
}

/* Alt while resizing: the edges move by cutting into the source, the
 * opposite ones staying where they are. In a bounding box the source is
 * placed in it again, and the box stays. */
void EngineController::cropLayerFrom(const QVariantMap &start, double left, double top, double right, double bottom)
{
    std::vector<Layer> *layers = editLayers();
    const int index = start.value(QStringLiteral("index"), -1).toInt();
    if (!layers || !engine() || index < 0 || index >= int(layers->size()) ||
        isLocked((*layers)[std::size_t(index)]))
        return;
    Layer &layer = (*layers)[std::size_t(index)];
    const auto [sw, sh] = engine()->sourceSize(layer.source);
    const auto at = [&](const char *key) { return start.value(QString::fromLatin1(key)).toDouble(); };
    const double sx = at("scaleX"), sy = at("scaleY");
    if (!sw || !sh || sx <= 0.0 || sy <= 0.0)
        return;
    LayerTransform t = placedTransform(layer);
    /* Whole source pixels; both sides of an axis are never cut at once. */
    const auto cut = [](double crop, double opposite, double size, double amount) {
        return amount == 0.0 ? crop : std::clamp(std::round(crop + amount), 0.0, std::max(0.0, size - opposite - 1.0));
    };
    /* A flipped picture shows the source's other side at this edge. */
    const char *leftSide = t.flipH ? "cropRight" : "cropLeft", *rightSide = t.flipH ? "cropLeft" : "cropRight";
    const char *topSide = t.flipV ? "cropBottom" : "cropTop", *bottomSide = t.flipV ? "cropTop" : "cropBottom";
    const double l = cut(at(leftSide), at(rightSide), sw, left / sx), r = cut(at(rightSide), at(leftSide), sw, right / sx);
    const double u = cut(at(topSide), at(bottomSide), sh, top / sy), d = cut(at(bottomSide), at(topSide), sh, bottom / sy);
    (t.flipH ? t.cropRight : t.cropLeft) = float(l);
    (t.flipH ? t.cropLeft : t.cropRight) = float(r);
    (t.flipV ? t.cropBottom : t.cropTop) = float(u);
    (t.flipV ? t.cropTop : t.cropBottom) = float(d);
    if (t.bounds == LayerBounds::None) {
        const double cl = (l - at(leftSide)) * sx, cr = (r - at(rightSide)) * sx;
        const double cu = (u - at(topSide)) * sy, cd = (d - at(bottomSide)) * sy;
        const double width = at("width") - cl - cr, height = at("height") - cu - cd;
        /* The middle moves half as much, turned with the layer. */
        const double a = at("rotation") * 3.14159265358979 / 180.0, dx = (cl - cr) / 2, dy = (cu - cd) / 2;
        t.x = float(at("x") + at("width") / 2 + dx * std::cos(a) - dy * std::sin(a) - width / 2);
        t.y = float(at("y") + at("height") / 2 + dx * std::sin(a) + dy * std::cos(a) - height / 2);
        t.width = float(width);
        t.height = float(height);
    }
    t.forWidth = cropped_width(t, sw);
    t.forHeight = cropped_height(t, sh);
    layer.transform = t;
    pushState();
    emit selectionChanged();
}

void EngineController::selectLayers(const QVariantList &indices)
{
    std::vector<int> list;
    for (const QVariant &index : indices)
        list.push_back(index.toInt());
    setSelection(list, list.empty() ? -1 : list.back());
}

void EngineController::finishEdit()
{
    emit selectionChanged();
    commit();
}

/* ---- scenes ---- */

void EngineController::duplicateScene(int index)
{
    if (index < 0 || index >= int(m_scenes.size()))
        return;
    Scene scene = m_scenes[std::size_t(index)];
    const SceneId from = scene.id;
    const QString base = QString::fromStdString(scene.name);
    scene.id = m_nextSceneId++;
    QString name = tr("%1 copy").arg(base);
    for (int n = 2; sourceNameTaken(name, 0); ++n)
        name = tr("%1 copy %2").arg(base).arg(n);
    scene.name = name.toStdString();
    scene.hidden = false;
    each_list(scene, [this](std::vector<Layer> &layers) {
        for (Layer &layer : layers)
            layer.id = m_nextLayerId++;
    });
    /* The copy comes and goes with the transitions of the first. */
    const std::string was = TransitionTable::scene_name(from), is = TransitionTable::scene_name(scene.id);
    for (const auto &[key, rule] : std::map(m_transitionTable.rules)) {
        const auto &[source, leaving, coming] = key;
        if (source == TransitionTable::kScenes && (leaving == was || coming == was))
            m_transitionTable.rules[{source, leaving == was ? is : leaving, coming == was ? is : coming}] = rule;
    }
    m_scenes.insert(m_scenes.begin() + index + 1, std::move(scene));
    emit transitionTableChanged();
    activateScene(index + 1);
    commit();
}

void EngineController::dragScene(int from, int to)
{
    const int count = int(m_scenes.size());
    if (from < 0 || from >= count || to < 0 || to > count || to == from || to == from + 1)
        return;
    Scene moved = std::move(m_scenes[std::size_t(from)]);
    m_scenes.erase(m_scenes.begin() + from);
    if (to > from)
        --to;
    m_scenes.insert(m_scenes.begin() + to, std::move(moved));
    commit();
}

void EngineController::moveScene(int index, int delta)
{
    const int target = index + delta;
    if (index < 0 || target < 0 || index >= int(m_scenes.size()) || target >= int(m_scenes.size()))
        return;
    std::swap(m_scenes[std::size_t(index)], m_scenes[std::size_t(target)]);
    commit();
}

/* ---- files that are not where the collection says ---- */

namespace {

/* The file a stored value means; "" for what is not a file of this computer's
 * (an address, nothing). */
QString local_file(const QString &value)
{
    if (value.startsWith(QLatin1String("file:")))
        return QUrl(value).toLocalFile();
    const bool drive = value.size() > 2 && value.at(1) == QLatin1Char(':') && value.at(0).isLetter();
    return drive || value.startsWith(QLatin1String("\\\\")) || value.startsWith(QLatin1Char('/')) ? value : QString();
}

/* The settings of a source that hold one file, and those that hold one a
 * line (a playlist's line has its section after a tab). */
std::vector<const char *> one_file_settings(SourceKind kind)
{
    switch (kind) {
    case SourceKind::Media:
    case SourceKind::Image: return {"path"};
    case SourceKind::Browser: return {"url"};
    default: return {};
    }
}

const char *file_list_setting(SourceKind kind)
{
    return kind == SourceKind::Media ? "playlist" : kind == SourceKind::Slideshow ? "files" : nullptr;
}

} // namespace

std::map<QString, QStringList> EngineController::fileReferences() const
{
    std::map<QString, QStringList> files;
    const auto note = [&files](const QString &value, const QString &owner) {
        const QString path = local_file(value);
        if (!path.isEmpty() && !files[path].contains(owner))
            files[path].append(owner);
    };
    const auto filters = [&note](const std::vector<VideoFilter> &list, const QString &owner) {
        for (const VideoFilter &filter : list)
            note(QString::fromStdString(filter.file), owner);
    };
    for (const SourceRecord &record : m_sources) {
        const auto value = [&record](const char *key) {
            const auto found = record.settings.find(key);
            return found == record.settings.end() ? QString() : QString::fromStdString(found->second);
        };
        for (const char *key : one_file_settings(record.kind))
            note(value(key), record.name);
        if (const char *key = file_list_setting(record.kind))
            for (const QString &line : value(key).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
                note(line.section(QLatin1Char('\t'), 0, 0).trimmed(), record.name);
        filters(record.filters, record.name);
    }
    for (const Scene &scene : m_scenes) {
        filters(scene.filters, QString::fromStdString(scene.name));
        for (const LayerGroup &group : scene.groups)
            filters(group.filters, QString::fromStdString(group.name));
    }
    for (const TransitionRecord &record : m_transitions)
        note(record.settings.value(QStringLiteral("path")).toString(), record.name);
    return files;
}

QVariantList EngineController::missingFiles() const
{
    QVariantList list;
    for (const auto &[path, owners] : fileReferences())
        if (!QFileInfo::exists(path))
            list.append(QVariantMap{{QStringLiteral("path"), path},
                                    {QStringLiteral("name"), QFileInfo(path).fileName()},
                                    {QStringLiteral("usedBy"), owners.join(QStringLiteral(", "))}});
    return list;
}

void EngineController::replaceFiles(const std::map<QString, QString> &found)
{
    if (found.empty())
        return;
    /* The new value for a stored one; as it was when its file is not among them. */
    const auto moved = [&found](const QString &value) {
        const auto at = found.find(local_file(value));
        return at == found.end() ? value : at->second;
    };
    std::vector<std::pair<SourceId, QVariantMap>> sources;
    for (const SourceRecord &record : m_sources) {
        const auto value = [&record](const char *key) {
            const auto it = record.settings.find(key);
            return it == record.settings.end() ? QString() : QString::fromStdString(it->second);
        };
        QVariantMap changes;
        for (const char *key : one_file_settings(record.kind))
            if (const QString was = value(key); moved(was) != was)
                changes.insert(QString::fromLatin1(key), moved(was));
        if (const char *key = file_list_setting(record.kind)) {
            const QString was = value(key);
            QStringList lines = was.split(QLatin1Char('\n'));
            for (int i = int(lines.size()) - 1; i >= 0; --i) {
                const QString file = lines[i].section(QLatin1Char('\t'), 0, 0).trimmed();
                const QString to = moved(file);
                if (to == file)
                    continue;
                if (to.isEmpty())
                    lines.removeAt(i);
                else
                    lines[i].replace(0, lines[i].indexOf(file) + file.size(), to);
            }
            if (const QString now = lines.join(QLatin1Char('\n')); now != was)
                changes.insert(QString::fromLatin1(key), now);
        }
        if (changes.isEmpty())
            continue;
        /* A playlist's own file removed: the first of those left takes over. */
        const QString left = changes.value(QStringLiteral("playlist")).toString();
        if (record.kind == SourceKind::Media && !left.isEmpty() && changes.contains(QStringLiteral("path")) &&
            changes.value(QStringLiteral("path")).toString().isEmpty())
            changes.insert(QStringLiteral("path"),
                           left.section(QLatin1Char('\n'), 0, 0).section(QLatin1Char('\t'), 0, 0));
        /* The same file in a new place: its section stays. */
        if (!changes.value(QStringLiteral("path")).toString().isEmpty())
            for (const char *key : {"in", "out"})
                if (record.kind == SourceKind::Media && record.settings.count(key))
                    changes.insert(QString::fromLatin1(key), value(key));
        sources.emplace_back(record.id, changes);
    }
    const auto filters = [&moved](std::vector<VideoFilter> &list) {
        bool changed = false;
        for (VideoFilter &filter : list) {
            const QString was = QString::fromStdString(filter.file);
            if (const QString now = moved(was); now != was) {
                filter.file = now.toStdString();
                changed = true;
            }
        }
        return changed;
    };
    bool filtered = false;
    for (SourceRecord &record : m_sources)
        filtered |= filters(record.filters);
    for (Scene &scene : m_scenes) {
        filtered |= filters(scene.filters);
        for (LayerGroup &group : scene.groups)
            filtered |= filters(group.filters);
    }
    std::vector<std::pair<int, QString>> stingers;
    for (const TransitionRecord &record : m_transitions) {
        const QString was = record.settings.value(QStringLiteral("path")).toString();
        if (const QString now = moved(was); now != was)
            stingers.emplace_back(record.id, now);
    }
    for (const auto &[id, changes] : sources)
        setSourceSettings(int(id), changes);
    for (const auto &[id, path] : stingers)
        setTransitionSetting(id, QStringLiteral("path"), path);
    if (filtered)
        commit();
}

int EngineController::replaceMissingFile(const QString &path, const QUrl &file)
{
    const QString chosen = QDir::toNativeSeparators(file.toLocalFile());
    if (chosen.isEmpty() || !QFileInfo::exists(chosen))
        return 0;
    std::map<QString, QString> found{{path, chosen}};
    const QDir folder = QFileInfo(chosen).dir();
    for (const auto &[other, owners] : fileReferences())
        if (other != path && !QFileInfo::exists(other) && folder.exists(QFileInfo(other).fileName()))
            found[other] = QDir::toNativeSeparators(folder.filePath(QFileInfo(other).fileName()));
    replaceFiles(found);
    return int(found.size());
}

void EngineController::removeMissingFile(const QString &path)
{
    replaceFiles({{path, QString()}});
}

void EngineController::removeAllMissingFiles()
{
    std::map<QString, QString> gone;
    for (const auto &[path, owners] : fileReferences())
        if (!QFileInfo::exists(path))
            gone.emplace(path, QString());
    replaceFiles(gone);
}

int EngineController::findMissingFiles(const QUrl &folder)
{
    const QString root = folder.toLocalFile();
    if (root.isEmpty())
        return 0;
    std::multimap<QString, QString> wanted; /* name, in lower case -> missing path */
    for (const auto &[path, owners] : fileReferences())
        if (!QFileInfo::exists(path))
            wanted.emplace(QFileInfo(path).fileName().toLower(), path);
    std::map<QString, QString> found;
    QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
    /* A whole disk would take the interface with it: so far and no further. */
    for (int seen = 0; it.hasNext() && seen < 200000 && found.size() < wanted.size(); ++seen) {
        const QString file = it.next();
        const auto [first, last] = wanted.equal_range(it.fileName().toLower());
        for (auto match = first; match != last; ++match)
            found.emplace(match->second, QDir::toNativeSeparators(file));
    }
    replaceFiles(found);
    return int(found.size());
}
