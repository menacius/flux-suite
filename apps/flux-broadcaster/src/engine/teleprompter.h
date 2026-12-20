#pragma once

/* The teleprompter's rules, without Qt: markers in a script, the jumps
 * between them, and the pause while the presenter's microphone is off
 * (the OBS O-Prompter plugin, built in). */

#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace flux::broadcaster::teleprompter {

/* A line "#marker Name" (any case, spaces before it): `name` gets "Name". */
inline bool is_marker(std::string_view line, std::string *name = nullptr)
{
    const auto trim = [](std::string_view &text) {
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
            text.remove_prefix(1);
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
            text.remove_suffix(1);
    };
    trim(line);
    constexpr std::string_view tag = "#marker";
    if (line.size() < tag.size())
        return false;
    for (std::size_t i = 0; i < tag.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(line[i])) != tag[i])
            return false;
    line.remove_prefix(tag.size());
    trim(line);
    if (name)
        *name = std::string(line);
    return true;
}

/* The marker after `position` (positions in order), or `position` itself.
 * A marker just reached does not count. */
inline double next_marker(const std::vector<double> &markers, double position)
{
    for (const double marker : markers)
        if (marker > position + 8.0)
            return marker;
    return position;
}

/* The marker before `position`, or the top. */
inline double previous_marker(const std::vector<double> &markers, double position)
{
    for (auto it = markers.rbegin(); it != markers.rend(); ++it)
        if (*it < position - 8.0)
            return *it;
    return 0.0;
}

/* Pauses the scrolling while the watched microphone is off, and resumes it
 * (when asked to) once it has been on again for `delay` seconds. Playing by
 * hand overrides it until the microphone comes back on. */
class MicGate {
public:
    enum class Action { None, Pause, Play };

    /* The user played: the gate leaves it alone while the microphone is off. */
    void play_by_hand() { m_override = true; m_paused = false; m_since = -1; }
    /* The user paused or stopped: nothing to resume. */
    void pause_by_hand() { m_override = false; m_paused = false; m_since = -1; }
    bool holding() const { return m_paused; }

    Action update(bool micOn, bool playing, bool resume, double delay, double now)
    {
        if (!micOn) {
            m_since = -1;
            if (m_override || !playing)
                return Action::None;
            m_paused = true;
            return Action::Pause;
        }
        m_override = false;
        if (playing || !m_paused || !resume) {
            m_since = -1;
            if (playing)
                m_paused = false;
            return Action::None;
        }
        if (m_since < 0)
            m_since = now;
        if (now - m_since < delay)
            return Action::None;
        m_paused = false;
        m_since = -1;
        return Action::Play;
    }

private:
    bool m_override = false;
    bool m_paused = false;
    double m_since = -1;
};

} // namespace flux::broadcaster::teleprompter
