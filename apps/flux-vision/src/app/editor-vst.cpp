#include "editor.h"

#include "core/audio/vst-rack.h"

#include <QGuiApplication>
#include <QWindow>

/* The windows of the VST3 effects, and what is set in them. */

namespace flux::vision {

namespace {

constexpr double kAhead = 15;  /* seconds of the sequence whose plugins are ready */
constexpr int kIdleCalls = 60; /* looks, a second apart, before one not heard goes */

std::string of_clip(qint64 id) { return "clip " + std::to_string(id); }
std::string of_track(qint64 id) { return "track " + std::to_string(id); }
std::string of_master(const Sequence &s) { return "master " + s.id.toStdString(); }

} // namespace

bool Editor::openPlugin(qint64 id)
{
    const Sequence *s = active();
    if (!s)
        return false;
    std::string owner;
    const Effect *found = nullptr;
    const auto look = [&](const QList<Effect> &effects, const std::string &place) {
        for (const Effect &effect : effects)
            if (!found && effect.id == id) {
                found = &effect;
                owner = place;
            }
    };
    /* Two clips cut from one share the effect's number: the one chosen. */
    if (const Clip *clip = shownClip())
        look(clip->effects, of_clip(clip->id));
    look(s->effects, of_master(*s));
    for (const Track &track : s->tracks) {
        look(track.effects, of_track(track.id));
        for (const Clip &clip : track.clips)
            look(clip.effects, of_clip(clip.id));
    }
    if (!found)
        return false;
    /* Over the main window: another one may be closed before it. */
    QWindow *window = QGuiApplication::focusWindow();
    while (window && window->transientParent())
        window = window->transientParent();
    const QString label = effectKind(found->kind).value(QStringLiteral("label")).toString();
    return VstRack::instance().show(owner, *found, window ? reinterpret_cast<void *>(window->winId()) : nullptr, label);
}

void Editor::keepPlugins()
{
    if (m_dragging || !active())
        return;
    VstRack &rack = VstRack::instance();
    for (const VstRack::Change &made : rack.changes())
        change(tr("Settings of a plugin"), [&](Project &, Sequence &s) {
            const auto put = [&](QList<Effect> &effects) {
                for (qsizetype i = 0; i < effects.size(); ++i)
                    if (std::as_const(effects)[i].id == made.effect)
                        effects[i].text[QStringLiteral("state")] = made.state;
            };
            if (made.place == of_master(s))
                put(s.effects);
            for (Track &track : s.tracks) {
                if (made.place == of_track(track.id))
                    put(track.effects);
                for (Clip &clip : track.clips)
                    if (!std::as_const(clip).effects.isEmpty() && made.place == of_clip(clip.id))
                        put(clip.effects);
            }
        }, QStringLiteral("vst %1 %2").arg(QString::fromStdString(made.place)).arg(made.effect));

    /* Ready before the sound gets there. */
    const Sequence &s = *active();
    const auto want = [&](const QList<Effect> &effects, const std::string &place) {
        for (const Effect &effect : effects)
            rack.want(place, effect);
    };
    want(s.effects, of_master(s));
    const qint64 until = m_position + s.rate.framesFloor(kAhead);
    for (const Track &track : s.tracks) {
        want(track.effects, of_track(track.id));
        for (const Clip &clip : track.clips)
            if (!clip.effects.isEmpty() && clip.start < until && clip.end() > m_position)
                want(clip.effects, of_clip(clip.id));
    }
    rack.tidy(kIdleCalls);
}

} // namespace flux::vision
