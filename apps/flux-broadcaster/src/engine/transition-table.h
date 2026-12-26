#pragma once

/* The transition table: which transition runs, and for how long, by what
 * leaves the program and what comes to it. It has the scenes, and the cameras
 * of each virtual set (or graphic with cameras of its own).
 *
 * A side left empty is "any". The most specific rule goes first: from this to
 * that, from this to any, from any to that. "From any to a scene" is the
 * scene's own transition (its right-click menu), which holds with the table
 * off too. */

#include "scene.h"

#include <map>
#include <set>
#include <string>
#include <tuple>
#include <utility>

namespace flux::broadcaster::engine {

struct TransitionRule {
    int transition = 0;
    int ms = 300;
};

class TransitionTable {
public:
    /* The source whose cameras these are, 0 for scenes; from; to. Scenes are
     * named by their id. */
    using Key = std::tuple<SourceId, std::string, std::string>;
    using Camera = std::pair<SourceId, std::string>;
    static constexpr SourceId kScenes = 0;

    bool enabled = true;
    std::map<Key, TransitionRule> rules;

    /* 0 is any scene. */
    static std::string scene_name(SceneId scene) { return scene ? std::to_string(scene) : std::string(); }

    const TransitionRule *find(SourceId source, const std::string &from, const std::string &to) const
    {
        const auto found = rules.find({source, from, to});
        return found == rules.end() ? nullptr : &found->second;
    }

    /* Within one source's cameras, or the scenes. A camera that is not known
     * (a graphic's timeline chooses it) is empty, and fits only "any". */
    const TransitionRule *resolve(SourceId source, const std::string &from, const std::string &to) const
    {
        if (enabled && from != to) {
            if (const TransitionRule *rule = find(source, from, to))
                return rule;
            if (const TransitionRule *rule = find(source, from, {}))
                return rule;
        }
        return enabled || source == kScenes ? find(source, {}, to) : nullptr;
    }

    /* A change of the program. leaving, coming: the cameras each side shows;
     * a source on both sides with other cameras is a change of camera. The
     * scenes' rules go first, unless the scene stays and only its cameras
     * change. */
    const TransitionRule *resolve(SceneId from, SceneId to, const std::set<Camera> &leaving,
                                  const std::set<Camera> &coming) const
    {
        const TransitionRule *scenes = resolve(kScenes, scene_name(from), scene_name(to));
        if (scenes && from != to)
            return scenes;
        for (const Camera &was : leaving) {
            if (coming.count(was))
                continue;
            for (const Camera &is : coming)
                if (is.first == was.first && !leaving.count(is))
                    if (const TransitionRule *rule = resolve(is.first, was.second, is.second))
                        return rule;
        }
        return scenes;
    }
};

} // namespace flux::broadcaster::engine
