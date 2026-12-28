/* The portrait design of a graphic: how it is made, edited and drawn. */
#include "title-format.h"

#include <cmath>
#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char *what)
{
    if (!ok) {
        std::fprintf(stderr, "FAILED: %s\n", what);
        ++failures;
    }
}
bool near(double a, double b) { return std::abs(a - b) < 1e-6; }
} // namespace

int main()
{
    namespace format = fxm::title_format;
    Title title;
    title.width = 1920;
    title.height = 1080;
    auto root = std::make_shared<Layer>();
    root->id = "name";
    root->position.static_value.x = 960;
    root->position.static_value.y = 1040;
    root->scale.static_value.x = root->scale.static_value.y = 1.0;
    auto child = std::make_shared<Layer>(*root);
    child->id = "child";
    child->parent_id = "name";
    title.layers = {root, child};

    check(!format::has_portrait(title), "a new title has no portrait design");
    Title untouched = title;
    check(!format::project_portrait(untouched), "nothing to project without one");

    format::create_portrait(title);
    check(format::has_portrait(title), "created");
    check(title.portrait_width == 1080 && title.portrait_height == 1920, "sides exchanged");
    check(title.portrait_layers.size() == 2, "every layer copied");
    const auto &copy = title.portrait_layers[0];
    check(copy != root && copy->id == "name", "a copy under the same id");
    check(near(copy->position.static_value.x, 540), "stays centred");
    check(near(copy->position.static_value.y, 960 + 500 * 0.5625), "scaled about the centre");
    check(near(copy->scale.static_value.x, 0.5625), "scaled to the width");
    check(near(title.portrait_layers[1]->position.static_value.x, 960), "a child moves with its parent");
    check(near(root->position.static_value.x, 960), "the landscape design is as it was");

    format::swap_designs(title);
    check(title.portrait_active && title.width == 1080 && title.layers[0] == copy, "editing the portrait one");
    format::make_canonical(title);
    check(!title.portrait_active && title.width == 1920 && title.layers[0] == root, "back as stored");

    Title drawn = title;
    check(format::project_portrait(drawn), "projected");
    check(drawn.width == 1080 && drawn.height == 1920 && drawn.layers[0] == copy, "the portrait design");
    check(!format::has_portrait(drawn) && drawn.portrait_layers.empty() && !drawn.portrait_active,
          "an ordinary title");

    /* A text added to one design comes with a counterpart in the other. */
    auto added = std::make_shared<Layer>(*root);
    added->id = "added";
    added->name = "Role";
    added->type = LayerType::Text;
    added->rect_width = 1600;
    title.layers.push_back(added);
    format::add_counterpart(title, *added);
    const auto other = format::find_by_id(title.portrait_layers, "added");
    check(other && other != added && other->name == "Role", "counterpart");
    check(other && near(other->position.static_value.x, 540), "at the same place of the frame");
    check(other && near(other->scale.static_value.x, 1080.0 / 1600), "made to fit across");

    /* Layers made apart are linked by their name, keeping the 16:9 id. */
    auto wide = std::make_shared<Layer>(*added);
    wide->id = "wide";
    wide->name = "Place";
    auto tall = std::make_shared<Layer>(*wide);
    tall->id = "tall";
    title.layers.push_back(wide);
    title.portrait_layers.push_back(tall);
    auto pinned = std::make_shared<Layer>(*tall);
    pinned->id = "pinned";
    pinned->name = "Line";
    pinned->parent_id = "tall";
    title.portrait_layers.push_back(pinned);
    check(format::link_by_name(title, wide), "linked");
    check(tall->id == "wide" && pinned->parent_id == "wide", "one id, and its children follow");
    check(!format::link_by_name(title, wide), "linked once");
    title.layers.resize(2);

    format::remove_portrait(title);
    check(!format::has_portrait(title) && title.layers.size() == 2, "removed");

    if (!failures)
        std::puts("title format: ok");
    return failures ? 1 : 0;
}
