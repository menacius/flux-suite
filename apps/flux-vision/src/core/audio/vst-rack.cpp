#include "vst-rack.h"

#include <QThread>

#include <utility>

namespace flux::vision {

namespace media = broadcaster::media;

namespace {

/* "clip 4/7/12" is clip 12 wherever it is heard from. */
std::string place_of(const std::string &owner)
{
    const auto space = owner.find(' '), slash = owner.rfind('/');
    return space == std::string::npos || slash == std::string::npos || slash < space ? owner
                                                                                    : owner.substr(0, space + 1) + owner.substr(slash + 1);
}
/* Of a mixer with a name of its own, which ends by itself. */
bool is_guest(const std::string &owner) { return owner.starts_with('#'); }
bool is_vst(const Effect &effect) { return effect.kind.startsWith(QLatin1String("vst3:")); }

} // namespace

VstRack &VstRack::instance()
{
    static VstRack *rack = new VstRack; /* plugins may outlive what is static */
    return *rack;
}

void VstRack::open()
{
    m_open = m_set = true;
    media::vst3_set_finder([this](const std::string &owner, std::uint64_t effect, const std::string &path, const std::string &kind,
                                  const std::string &state) { return find(owner, effect, path, kind, state); });
}

void VstRack::shut()
{
    m_open = false;
    if (!std::exchange(m_set, false))
        return;
    media::vst3_set_finder({});
    {
        std::lock_guard lock(m_mutex);
        m_held.clear();
    }
    media::vst3_shutdown();
}

std::shared_ptr<media::Vst3Plugin> VstRack::find(const std::string &owner, std::uint64_t effect, const std::string &path,
                                                 const std::string &kind, const std::string &state)
{
    const Key key{owner, effect};
    {
        std::lock_guard lock(m_mutex);
        const auto [found, fresh] = m_held.try_emplace(key);
        Held &held = found->second;
        held.idle = 0;
        if (!fresh && held.path == path && held.kind == kind)
            return held.plugin;
        held = {};
        held.path = path;
        held.kind = kind;
        held.given = state;
    }
    if (QThread::currentThread() == m_home.thread()) {
        make(key);
        std::lock_guard lock(m_mutex);
        return m_held[key].plugin;
    }
    QMetaObject::invokeMethod(&m_home, [this, key] { make(key); }, Qt::QueuedConnection);
    return nullptr;
}

void VstRack::make(const Key &key)
{
    std::string path, kind, given;
    {
        std::lock_guard lock(m_mutex);
        const auto found = m_held.find(key);
        if (found == m_held.end() || !found->second.coming || !m_open)
            return;
        path = found->second.path;
        kind = found->second.kind;
        given = found->second.given;
    }
    /* It may take seconds: the mixers do not wait for it. */
    auto plugin = media::vst3_acquire(key.first, key.second, path, kind, {});
    const std::string initial = plugin ? media::vst3_state(key.first, key.second) : std::string();
    std::string state = initial;
    if (plugin && !given.empty()) {
        media::vst3_set_state(key.first, key.second, given);
        state = media::vst3_state(key.first, key.second);
    }
    {
        std::lock_guard lock(m_mutex);
        if (const auto found = m_held.find(key); found != m_held.end()) {
            Held &held = found->second;
            held.plugin = std::move(plugin);
            held.initial = initial;
            held.state = state;
            held.coming = false;
        }
    }
    ++m_arrivals;
}

bool VstRack::coming(const std::string &owner, std::uint64_t effect) const
{
    std::lock_guard lock(m_mutex);
    const auto found = m_held.find({owner, effect});
    return found != m_held.end() && found->second.coming;
}

void VstRack::collect()
{
    if (QThread::currentThread() == m_home.thread())
        media::vst3_collect();
    else
        QMetaObject::invokeMethod(&m_home, [] { media::vst3_collect(); }, Qt::QueuedConnection);
}

void VstRack::release(const std::string &start)
{
    if (!m_open)
        return;
    {
        std::lock_guard lock(m_mutex);
        if (!std::erase_if(m_held, [&](const auto &entry) { return entry.first.first.starts_with(start); }))
            return;
    }
    collect();
}

void VstRack::want(const std::string &owner, const Effect &effect)
{
    if (!m_open || !effect.enabled || !is_vst(effect))
        return;
    const Key key{owner, std::uint64_t(effect.id)};
    const std::string path = effect.text.value(QStringLiteral("path")).toStdString(), kind = effect.kind.mid(5).toStdString();
    {
        std::lock_guard lock(m_mutex);
        const auto [found, fresh] = m_held.try_emplace(key);
        found->second.idle = 0;
        if (!fresh)
            return;
        found->second.path = path;
        found->second.kind = kind;
        found->second.given = effect.text.value(QStringLiteral("state")).toStdString();
    }
    /* One at a time, so that the window does not stand still for all. */
    QMetaObject::invokeMethod(&m_home, [this, key] { make(key); }, Qt::QueuedConnection);
}

bool VstRack::show(const std::string &owner, const Effect &effect, void *parent, const QString &title)
{
    if (!m_open || !is_vst(effect))
        return false;
    const Key key{owner, std::uint64_t(effect.id)};
    find(owner, key.second, effect.text.value(QStringLiteral("path")).toStdString(), effect.kind.mid(5).toStdString(),
         effect.text.value(QStringLiteral("state")).toStdString());
    make(key); /* when it was on its way */
    return media::vst3_open_editor(owner, key.second, parent, title.toStdString());
}

void VstRack::follow(const Project &project)
{
    if (!m_open)
        return;
    std::map<Key, const Effect *> there;
    const auto add = [&](const std::string &place, const QList<Effect> &effects) {
        for (const Effect &effect : effects)
            if (is_vst(effect))
                there[{place, std::uint64_t(effect.id)}] = &effect;
    };
    for (const Sequence &q : project.sequences) {
        add("master " + q.id.toStdString(), q.effects);
        for (const Track &track : q.tracks) {
            add("track " + std::to_string(track.id), track.effects);
            for (const Clip &clip : track.clips)
                if (!clip.effects.isEmpty())
                    add("clip " + std::to_string(clip.id), clip.effects);
        }
    }
    bool gone = false;
    std::vector<std::pair<Key, std::string>> other;
    {
        std::lock_guard lock(m_mutex);
        for (auto it = m_held.begin(); it != m_held.end();) {
            if (is_guest(it->first.first)) {
                ++it;
                continue;
            }
            const auto found = there.find({place_of(it->first.first), it->first.second});
            if (found == there.end()) {
                it = m_held.erase(it);
                gone = true;
                continue;
            }
            const std::string state = found->second->text.value(QStringLiteral("state")).toStdString();
            if (state != it->second.given) {
                it->second.given = state;
                if (it->second.plugin)
                    other.emplace_back(it->first, state.empty() ? it->second.initial : state);
            }
            ++it;
        }
    }
    for (const auto &[key, state] : other) {
        media::vst3_set_state(key.first, key.second, state);
        const std::string now = media::vst3_state(key.first, key.second);
        std::lock_guard lock(m_mutex);
        if (const auto found = m_held.find(key); found != m_held.end())
            found->second.state = now;
    }
    if (gone)
        collect();
}

std::vector<VstRack::Change> VstRack::changes()
{
    std::vector<Change> list;
    if (!m_open)
        return list;
    for (const media::Vst3Change &change : media::vst3_take_changes()) {
        if (is_guest(change.owner))
            continue;
        std::lock_guard lock(m_mutex);
        const auto found = m_held.find({change.owner, change.uid});
        /* Some say so when nothing is different. */
        if (found == m_held.end() || found->second.state == change.state)
            continue;
        found->second.state = found->second.given = change.state;
        list.push_back({place_of(change.owner), qint64(change.uid), QString::fromStdString(change.state)});
    }
    return list;
}

void VstRack::tidy(int calls)
{
    bool gone = false;
    {
        std::lock_guard lock(m_mutex);
        gone = std::erase_if(m_held, [&](auto &entry) {
                   Held &held = entry.second;
                   /* Two: the host's own, and this one. */
                   if (is_guest(entry.first.first) || held.coming || (held.plugin && held.plugin.use_count() > 2) ||
                       media::vst3_editor_open(entry.first.first, entry.first.second))
                       return false;
                   return ++held.idle > calls;
               }) > 0;
    }
    if (gone)
        collect();
}

} // namespace flux::vision
