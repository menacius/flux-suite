#pragma once

/* A scene as a source: the layers of another scene, drawn as one picture at
 * the main canvas's size. The compositor draws it (it has the scenes);
 * this only holds which scene it is. */

#include "../scene.h"
#include "source.h"

namespace flux::broadcaster::engine {

class SceneSource final : public Source {
public:
    explicit SceneSource(SceneId scene) : m_scene(scene) {}

    SourceKind kind() const override { return SourceKind::Scene; }
    bool addToGraph(SourceFrameContext &, SourcePicture &) override { return false; }
    std::string status() const override { return m_scene ? "Scene" : "No scene chosen"; }

    SceneId scene() const { return m_scene; }
    /* The compositor says how big the picture it draws is. */
    void setPictureSize(std::uint32_t width, std::uint32_t height) { setSize(width, height); }

private:
    SceneId m_scene;
};

} // namespace flux::broadcaster::engine
