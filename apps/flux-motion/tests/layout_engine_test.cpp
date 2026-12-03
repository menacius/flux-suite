#include "layout-engine.h"
#include "title-data.h"

#include <cmath>
#include <iostream>
#include <memory>
#include <string>

namespace {

bool near(double actual, double expected, const std::string &label)
{
    if (std::abs(actual - expected) <= 0.05)
        return true;
    std::cerr << label << ": expected " << expected << ", got " << actual << "\n";
    return false;
}

bool check(bool value, const std::string &label)
{
    if (!value)
        std::cerr << label << ": failed\n";
    return value;
}

/* Deterministic fake typography: 10 px per character, 20 px per line, words
 * wrap when a max width is given. */
fxm::layout::Measurer fake_measurer()
{
    fxm::layout::Measurer m;
    m.measure_text = [](const Layer &layer, double max_width, double,
                        double &width, double &height) {
        const double natural = 10.0 * static_cast<double>(layer.text_content.size());
        if (max_width > 0.0 && natural > max_width) {
            width = max_width;
            height = 20.0 * std::ceil(natural / max_width);
        } else {
            width = std::max(1.0, natural);
            height = 20.0;
        }
        return true;
    };
    m.is_text_empty = [](const Layer &layer) { return layer.text_content.empty(); };
    return m;
}

std::shared_ptr<Layer> make_layer(Title &title, const std::string &id,
                                  LayerType type, const std::string &parent = {})
{
    auto layer = std::make_shared<Layer>();
    layer->id = id;
    layer->name = id;
    layer->type = type;
    layer->parent_id = parent;
    layer->origin_x = 0.0f;
    layer->origin_y = 0.0f;
    layer->origin_prop.static_value = {0.0, 0.0};
    layer->rect_width = 50.0f;
    layer->rect_height = 50.0f;
    layer->size.static_value = {50.0, 50.0};
    layer->in_time = 0.0;
    layer->out_time = 10.0;
    /* Bottom -> top storage. Callers add layers in panel order (top first),
     * so insert at the front. */
    title.layers.insert(title.layers.begin(), layer);
    return layer;
}

std::shared_ptr<Layer> make_text(Title &title, const std::string &id,
                                 const std::string &text, const std::string &parent)
{
    auto layer = make_layer(title, id, LayerType::Text, parent);
    layer->text_content = text;
    layer->rich_text.plain_text.clear();
    return layer;
}

double left_of(const Layer &layer)
{
    return layer.position.static_value.x - layer.origin_x * layer.rect_width;
}

double top_of(const Layer &layer)
{
    return layer.position.static_value.y - layer.origin_y * layer.rect_height;
}

bool test_vertical_stack()
{
    bool ok = true;
    Title title;
    title.width = 1920;
    title.height = 1080;
    auto group = make_layer(title, "lower-third", LayerType::Group);
    group->position.static_value = {100.0, 800.0};
    group->layout.container.mode = LayoutContainerMode::Stack;
    group->layout.container.direction = LayoutDirection::Vertical;
    group->layout.container.gap = 10.0;
    group->layout.container.padding = {24.0, 16.0, 24.0, 16.0};
    auto name = make_text(title, "name", "Jane Smith", "lower-third");          /* 100 px */
    auto role = make_text(title, "role", "Correspondent in Athens", "lower-third"); /* 230 px */
    auto bar = make_layer(title, "bar", LayerType::Shape, "lower-third");
    bar->layout.item.role = LayoutItemRole::Background;

    const auto m = fake_measurer();
    ok &= check(fxm::layout::apply_title_layout(title, m), "stack changed");
    ok &= near(group->rect_width, 24 + 230 + 24, "stack hug width");
    ok &= near(group->rect_height, 16 + 20 + 10 + 20 + 16, "stack hug height");
    ok &= near(left_of(*name), 24.0, "name left");
    ok &= near(top_of(*name), 16.0, "name top");
    ok &= near(name->rect_width, 100.0, "name hug width");
    ok &= near(top_of(*role), 16.0 + 20.0 + 10.0, "role top");
    ok &= near(bar->rect_width, group->rect_width, "background width");
    ok &= near(bar->rect_height, group->rect_height, "background height");
    ok &= near(left_of(*bar), 0.0, "background left");
    ok &= check(!fxm::layout::apply_title_layout(title, m), "stack idempotent");

    /* Live text change: the frame follows. */
    name->text_content = "A much longer presenter name";  /* 280 px */
    ok &= check(fxm::layout::apply_title_layout(title, m), "stack relayout");
    ok &= near(group->rect_width, 24 + 280 + 24, "stack grows with text");
    ok &= near(bar->rect_width, 24 + 280 + 24, "background grows with text");

    /* Collapse when empty. */
    role->text_content.clear();
    fxm::layout::apply_title_layout(title, m);
    ok &= near(group->rect_height, 16 + 20 + 16, "empty role collapses with gap");

    /* Centered origin on the container keeps the frame centred on position. */
    role->text_content = "Role";
    group->origin_x = 0.5f;
    fxm::layout::apply_title_layout(title, m);
    ok &= near(left_of(*name), -group->rect_width * 0.5 + 24.0, "origin-aware frame");
    return ok;
}

bool test_horizontal_fill()
{
    bool ok = true;
    Title title;
    auto row = make_layer(title, "row", LayerType::Group);
    row->layout.container.mode = LayoutContainerMode::Stack;
    row->layout.container.direction = LayoutDirection::Horizontal;
    row->layout.container.gap = 0.0;
    row->layout.container.width_sizing = LayoutContainerSizing::Fixed;
    row->rect_width = 500.0f;
    row->size.static_value.x = 500.0;
    row->layout.container.align = LayoutAlign::Center;
    auto logo = make_layer(title, "logo", LayerType::Image, "row");
    logo->rect_width = 80.0f; logo->rect_height = 80.0f;
    logo->size.static_value = {80.0, 80.0};
    auto spacer = make_layer(title, "spacer", LayerType::Shape, "row");
    spacer->layout.item.width_sizing = LayoutItemSizing::Fill;
    auto score = make_text(title, "score", "3-1", "row"); /* 30 px */

    fxm::layout::apply_title_layout(title, fake_measurer());
    ok &= near(spacer->rect_width, 500.0 - 80.0 - 30.0, "fill takes remaining width");
    ok &= near(left_of(*score), 470.0, "last item right-aligned by fill");
    ok &= near(row->rect_height, 80.0, "hug height = tallest");
    ok &= near(top_of(*score), 30.0, "cross-axis centre");
    return ok;
}

bool test_table()
{
    bool ok = true;
    Title title;
    auto table = make_layer(title, "table", LayerType::Group);
    LayoutContainer &c = table->layout.container;
    c.mode = LayoutContainerMode::Table;
    c.columns = {LayoutTrack {}, LayoutTrack {}};
    c.rows = {LayoutTrack {}, LayoutTrack {}};
    c.cell_padding = {5.0, 5.0, 5.0, 5.0};
    c.column_gap = 2.0;
    c.row_gap = 4.0;
    c.padding = {10.0, 10.0, 10.0, 10.0};

    auto a = make_text(title, "a", "Team", "table");        /* 40 */
    auto b = make_text(title, "b", "Points", "table");      /* 60 */
    auto d = make_text(title, "d", "Olympiacos", "table");  /* 100 */
    auto e = make_text(title, "e", "71", "table");          /* 20 */
    a->layout.item.row = 0; a->layout.item.column = 0;
    b->layout.item.row = 0; b->layout.item.column = 1;
    d->layout.item.row = 1; d->layout.item.column = 0;
    e->layout.item.row = 1; e->layout.item.column = 1;
    e->layout.item.align_h = LayoutItemAlign::End;
    auto cell_bg = make_layer(title, "bg", LayerType::Shape, "table");
    cell_bg->layout.item.role = LayoutItemRole::CellBackground;
    cell_bg->layout.item.row = 1;
    cell_bg->layout.item.column = 0;
    cell_bg->layout.item.column_span = 2;

    const auto m = fake_measurer();
    fxm::layout::apply_title_layout(title, m);
    /* col0 = 100 + 10, col1 = 60 + 10; rows = 20 + 10 each */
    ok &= near(table->rect_width, 10 + 110 + 2 + 70 + 10, "table hug width");
    ok &= near(table->rect_height, 10 + 30 + 4 + 30 + 10, "table hug height");
    ok &= near(left_of(*d), 10 + 5, "cell (1,0) left");
    ok &= near(top_of(*d), 10 + 30 + 4 + 5, "cell (1,0) top");
    ok &= near(left_of(*e), 10 + 110 + 2 + 70 - 5 - 20, "end-aligned cell");
    ok &= near(cell_bg->rect_width, 110 + 2 + 70, "spanning cell background width");
    ok &= near(cell_bg->rect_height, 30, "cell background height");
    ok &= near(top_of(*cell_bg), 10 + 30 + 4, "cell background top");

    const auto geometry = fxm::layout::table_geometry(title, *table, m);
    ok &= check(geometry.valid && geometry.column_width.size() == 2, "geometry");
    ok &= near(geometry.column_x[1], 10 + 110 + 2, "geometry column x");

    /* Fixed-width table with a Fill column. */
    c.width_sizing = LayoutContainerSizing::Fixed;
    table->rect_width = 400.0f;
    table->size.static_value.x = 400.0;
    c.columns[0].sizing = LayoutTrackSizing::Fill;
    c.columns[0].size = 1.0;
    fxm::layout::apply_title_layout(title, m);
    ok &= near(table->rect_width, 400.0, "fixed table width kept");
    ok &= near(left_of(*e), 400 - 10 - 5 - 20, "fill column pushes last column right");

    /* Fixed narrow column wraps its text. */
    c.columns[0].sizing = LayoutTrackSizing::Fixed;
    c.columns[0].size = 60.0; /* content width 50 */
    c.width_sizing = LayoutContainerSizing::Hug;
    fxm::layout::apply_title_layout(title, m);
    ok &= near(d->rect_width, 50.0, "wrapped text width");
    ok &= near(d->rect_height, 40.0, "wrapped text height");

    int row = -1, column = -1;
    fxm::layout::next_free_table_cell(title, *table, {}, row, column);
    ok &= check(row == 2 && column == 0, "next free cell appends a row");
    return ok;
}

bool test_pins()
{
    bool ok = true;
    Title title;
    title.width = 1920;
    title.height = 1080;
    auto text = make_text(title, "headline", "Breaking", {}); /* 80 */
    text->position.static_value = {200.0, 900.0};
    text->layout.pins.clear();
    auto underline = make_layer(title, "underline", LayerType::Shape);
    underline->rect_height = 4.0f;
    underline->size.static_value.y = 4.0;
    underline->layout.pins = {
        {true, LayoutEdge::Left, "headline", LayoutEdge::Left, -10.0},
        {true, LayoutEdge::Right, "headline", LayoutEdge::Right, 10.0},
        {true, LayoutEdge::Top, "headline", LayoutEdge::Bottom, 6.0},
    };
    auto corner = make_layer(title, "corner", LayerType::Image);
    corner->layout.pins = {
        {true, LayoutEdge::Right, "", LayoutEdge::Right, -40.0},
        {true, LayoutEdge::Top, "", LayoutEdge::Top, 40.0},
    };

    fxm::layout::apply_title_layout(title, fake_measurer());
    /* The headline itself is unmanaged and keeps its authored 50 px box. */
    ok &= near(underline->rect_width, 50.0 + 20.0, "pinned width follows target");
    ok &= near(left_of(*underline), 190.0, "pinned left");
    ok &= near(top_of(*underline), 900.0 + 50.0 + 6.0, "pinned below");
    ok &= near(left_of(*corner), 1920.0 - 40.0 - 50.0, "canvas right pin");
    ok &= near(top_of(*corner), 40.0, "canvas top pin");

    /* Cycles never hang and leave layers finite. */
    text->layout.pins = {{true, LayoutEdge::Left, "underline", LayoutEdge::Right, 0.0}};
    fxm::layout::apply_title_layout(title, fake_measurer());
    ok &= check(std::isfinite(text->position.static_value.x), "cycle finite");
    return ok;
}

bool test_animated_position_keeps_motion()
{
    bool ok = true;
    Title title;
    auto group = make_layer(title, "stack", LayerType::Group);
    group->layout.container.mode = LayoutContainerMode::Stack;
    group->layout.container.padding = {0.0, 0.0, 0.0, 0.0};
    auto text = make_text(title, "t", "Hello", "stack");
    VectorKeyframe k0;
    k0.time = 0.0;
    k0.value = {-500.0, 0.0};
    VectorKeyframe k1;
    k1.time = 1.0;
    k1.value = {0.0, 0.0};
    text->position.keyframes = {k0, k1};
    group->layout.container.padding.left = 30.0;

    const auto m = fake_measurer();
    fxm::layout::apply_title_layout(title, m);
    ok &= near(text->position.keyframes[1].value.x, 30.0, "rest key snapped to slot");
    ok &= near(text->position.keyframes[0].value.x, -470.0, "motion path moved with slot");
    ok &= check(!fxm::layout::apply_title_layout(title, m), "animated idempotent");
    group->layout.container.padding.left = 50.0;
    fxm::layout::apply_title_layout(title, m);
    ok &= near(text->position.keyframes[0].value.x, -450.0, "path follows slot change");
    return ok;
}

bool test_unmanaged_untouched()
{
    Title title;
    auto text = make_text(title, "free", "Free text", {});
    text->position.static_value = {12.0, 34.0};
    const bool changed = fxm::layout::apply_title_layout(title, fake_measurer());
    bool ok = check(!changed, "no layout = no change");
    ok &= near(text->rect_width, 50.0, "unmanaged size untouched");
    ok &= near(text->position.static_value.x, 12.0, "unmanaged position untouched");
    return ok;
}

} // namespace

int main()
{
    bool ok = true;
    ok &= test_vertical_stack();
    ok &= test_horizontal_fill();
    ok &= test_table();
    ok &= test_pins();
    ok &= test_animated_position_keeps_motion();
    ok &= test_unmanaged_untouched();
    if (ok)
        std::cout << "layout_engine_test: all checks passed\n";
    return ok ? 0 : 1;
}
