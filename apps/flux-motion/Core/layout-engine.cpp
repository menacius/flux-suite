#include "layout-engine.h"

#include "title-snapshot.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace fxm::layout {
namespace {

constexpr double kEpsilon = 0.01;
constexpr int kMaxDepth = 48;
constexpr double kMaxExtent = 100000.0;

struct Rect {
    double x = 0.0;
    double y = 0.0;
    double w = 0.0;
    double h = 0.0;

    double right() const { return x + w; }
    double bottom() const { return y + h; }
};

struct SizeD {
    double w = 0.0;
    double h = 0.0;
};

double finite_or(double value, double fallback)
{
    return std::isfinite(value) ? value : fallback;
}

double clamp_extent(double value)
{
    return std::clamp(finite_or(value, 0.0), 0.0, kMaxExtent);
}

/* The layout is static: it is resolved once for the content, not per frame.
 * Animated inputs (font size, scale, size) are sampled at the middle of the
 * layer's span, where intro/outro animations normally rest. */
double rest_time(const Layer &layer)
{
    return std::max(0.0, (layer.out_time - layer.in_time) * 0.5);
}

bool is_visual_layer(const Layer &layer)
{
    return layer.type != LayerType::Audio && layer.type != LayerType::Light &&
           layer.type != LayerType::Adjustment;
}

bool is_layout_container(const Layer &layer)
{
    return layer.type == LayerType::Group && layer.layout.container.active();
}

double align_factor(LayoutAlign align)
{
    switch (align) {
    case LayoutAlign::Center: return 0.5;
    case LayoutAlign::End: return 1.0;
    default: return 0.0;
    }
}

LayoutAlign resolve_item_align(LayoutItemAlign item, LayoutAlign fallback)
{
    return item == LayoutItemAlign::Inherit
        ? fallback
        : static_cast<LayoutAlign>(static_cast<int>(item));
}

bool default_text_empty(const Layer &layer)
{
    const std::string &text = !layer.rich_text.plain_text.empty()
        ? layer.rich_text.plain_text
        : layer.text_content;
    return std::all_of(text.begin(), text.end(), [](unsigned char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    });
}

struct TableRecord {
    TableGeometry geometry;
};

class Solver {
public:
    Solver(Title &title, const Measurer &measurer)
        : title_(title), measurer_(measurer)
    {
        for (const auto &layer : title_.layers) {
            if (!layer || layer->id.empty())
                continue;
            by_id_[layer->id] = layer.get();
        }
        /* Layers are stored bottom -> top. Flow order follows the Layers
         * panel, which lists the top-most layer first. */
        for (auto it = title_.layers.rbegin(); it != title_.layers.rend(); ++it) {
            Layer *layer = it->get();
            if (!layer)
                continue;
            std::string parent = layer->parent_id;
            if (!parent.empty()) {
                auto found = by_id_.find(parent);
                if (found == by_id_.end() ||
                    !layer_type_is_container(found->second->type))
                    parent.clear();
            }
            children_[parent].push_back(layer);
        }
    }

    void run()
    {
        Rect canvas {0.0, 0.0, static_cast<double>(std::max(1, title_.width)),
                     static_cast<double>(std::max(1, title_.height))};
        std::vector<Layer *> &roots = children_[std::string()];
        for (Layer *layer : roots)
            realize(*layer, std::nullopt, std::nullopt, false, 0);
        resolve_pins(roots, canvas, 0);

        /* Layers that are no longer managed forget their resolved slot so a
         * later re-management snaps cleanly instead of applying a stale
         * delta to their keyframes. */
        for (const auto &layer : title_.layers) {
            if (!layer || !layer->layout.has_resolved_position)
                continue;
            if (managed_.find(layer.get()) == managed_.end())
                layer->layout.has_resolved_position = false;
        }
    }

    bool changed() const { return changed_; }

    const std::unordered_map<std::string, TableRecord> &tables() const
    {
        return tables_;
    }

private:
    Title &title_;
    const Measurer &measurer_;
    std::unordered_map<std::string, Layer *> by_id_;
    std::unordered_map<std::string, std::vector<Layer *>> children_;
    std::unordered_set<const Layer *> managed_;
    std::unordered_map<std::string, TableRecord> tables_;
    bool changed_ = false;

    /* ── Model accessors ─────────────────────────────────────────── */

    const std::vector<Layer *> &children_of(const Layer &layer)
    {
        static const std::vector<Layer *> empty;
        auto found = children_.find(layer.id);
        return found == children_.end() ? empty : found->second;
    }

    static SizeD scale_of(const Layer &layer)
    {
        const Vec2Value s = layer.scale.evaluate(rest_time(layer));
        return {finite_or(s.x, 1.0), finite_or(s.y, 1.0)};
    }

    static double origin_x(const Layer &layer)
    {
        return std::clamp(layer.origin_prop.is_animated()
                              ? layer.origin_prop.evaluate(rest_time(layer)).x
                              : static_cast<double>(layer.origin_x),
                          -10.0, 10.0);
    }

    static double origin_y(const Layer &layer)
    {
        return std::clamp(layer.origin_prop.is_animated()
                              ? layer.origin_prop.evaluate(rest_time(layer)).y
                              : static_cast<double>(layer.origin_y),
                          -10.0, 10.0);
    }

    static SizeD box_of(const Layer &layer)
    {
        if (layer.size.is_animated()) {
            const Vec2Value v = layer.size.evaluate(rest_time(layer));
            return {clamp_extent(v.x), clamp_extent(v.y)};
        }
        return {clamp_extent(layer.rect_width), clamp_extent(layer.rect_height)};
    }

    static Vec2Value position_of(const Layer &layer, double time)
    {
        if (layer.position_3d_path_enabled) {
            const Vec3Value v = layer.position_3d.evaluate(time);
            return {v.x, v.y, v.z};
        }
        return layer.position.evaluate(time);
    }

    /* Unscaled bounds relative to the layer's position point. */
    Rect local_bounds(const Layer &layer, int depth)
    {
        if (!is_visual_layer(layer) || layer.type == LayerType::Empty)
            return {};
        if (layer_type_is_container(layer.type) && !is_layout_container(layer)) {
            /* A plain group is as large as its content. */
            bool any = false;
            double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
            if (depth < kMaxDepth) {
                for (Layer *child : children_of(layer)) {
                    if (!child->visible || !is_visual_layer(*child))
                        continue;
                    const Rect r = parent_rect(*child, depth + 1);
                    if (r.w <= 0.0 && r.h <= 0.0)
                        continue;
                    if (!any) {
                        x1 = r.x; y1 = r.y; x2 = r.right(); y2 = r.bottom();
                        any = true;
                    } else {
                        x1 = std::min(x1, r.x); y1 = std::min(y1, r.y);
                        x2 = std::max(x2, r.right()); y2 = std::max(y2, r.bottom());
                    }
                }
            }
            if (!any) {
                const SizeD box = box_of(layer);
                return {-origin_x(layer) * box.w, -origin_y(layer) * box.h,
                        box.w, box.h};
            }
            return {x1, y1, x2 - x1, y2 - y1};
        }
        const SizeD box = box_of(layer);
        return {-origin_x(layer) * box.w, -origin_y(layer) * box.h, box.w, box.h};
    }

    /* Axis-aligned rectangle in the parent's space. Rotation is ignored by
     * design: layout arranges boxes, rotation is a presentation transform. */
    Rect parent_rect(const Layer &layer, int depth)
    {
        const Rect lb = local_bounds(layer, depth);
        const SizeD s = scale_of(layer);
        const Vec2Value p = position_of(layer, rest_time(layer));
        const double xa = p.x + lb.x * s.w;
        const double xb = p.x + lb.right() * s.w;
        const double ya = p.y + lb.y * s.h;
        const double yb = p.y + lb.bottom() * s.h;
        return {std::min(xa, xb), std::min(ya, yb), std::abs(xb - xa),
                std::abs(yb - ya)};
    }

    SizeD visual_size(const Layer &layer, int depth)
    {
        const Rect r = parent_rect(layer, depth);
        return {r.w, r.h};
    }

    bool text_empty(const Layer &layer) const
    {
        if (!layout_layer_is_text_like(layer))
            return false;
        return measurer_.is_text_empty ? measurer_.is_text_empty(layer)
                                       : default_text_empty(layer);
    }

    /* ── Writers ─────────────────────────────────────────────────── */

    void set_box(Layer &layer, std::optional<double> width,
                 std::optional<double> height)
    {
        if (layer.size.is_animated())
            return; /* authored Size animation wins */
        if (width) {
            const double w = std::max(1.0, clamp_extent(*width));
            if (std::abs(layer.rect_width - w) > kEpsilon ||
                std::abs(layer.size.static_value.x - w) > kEpsilon) {
                layer.rect_width = static_cast<float>(w);
                layer.size.static_value.x = w;
                changed_ = true;
            }
            if (layout_layer_is_text_like(layer) &&
                !layer.max_text_box_width_overridden &&
                std::abs(layer.max_text_box_width - w) > kEpsilon) {
                layer.max_text_box_width = static_cast<float>(w);
                changed_ = true;
            }
        }
        if (height) {
            const double h = std::max(1.0, clamp_extent(*height));
            if (std::abs(layer.rect_height - h) > kEpsilon ||
                std::abs(layer.size.static_value.y - h) > kEpsilon) {
                layer.rect_height = static_cast<float>(h);
                layer.size.static_value.y = h;
                changed_ = true;
            }
            if (layout_layer_is_text_like(layer) &&
                !layer.max_text_box_height_overridden &&
                std::abs(layer.max_text_box_height - h) > kEpsilon) {
                layer.max_text_box_height = static_cast<float>(h);
                changed_ = true;
            }
        }
    }

    void set_text_auto_flags(Layer &layer, bool width_managed,
                             bool height_managed)
    {
        /* The solver owns a managed text box. Leaving the legacy render-time
         * auto-size on would re-clamp the box to Max Text Box and fight the
         * layout. */
        if (width_managed && layer.text_box_width_to_text) {
            layer.text_box_width_to_text = false;
            changed_ = true;
        }
        if (height_managed && layer.text_box_height_to_text) {
            layer.text_box_height_to_text = false;
            changed_ = true;
        }
    }

    void shift_keyframes_x(Layer &layer, double dx)
    {
        if (layer.position_3d_path_enabled) {
            layer.position_3d.static_value.x += dx;
            for (auto &key : layer.position_3d.keyframes) key.value.x += dx;
        } else {
            layer.position.static_value.x += dx;
            for (auto &key : layer.position.keyframes) key.value.x += dx;
        }
    }

    void shift_keyframes_y(Layer &layer, double dy)
    {
        if (layer.position_3d_path_enabled) {
            layer.position_3d.static_value.y += dy;
            for (auto &key : layer.position_3d.keyframes) key.value.y += dy;
        } else {
            layer.position.static_value.y += dy;
            for (auto &key : layer.position.keyframes) key.value.y += dy;
        }
    }

    bool position_animated(const Layer &layer) const
    {
        return layer.position_3d_path_enabled ? layer.position_3d.is_animated()
                                              : layer.position.is_animated();
    }

    /* Moves the layer's position point on the managed axes. Static positions
     * are set exactly; keyframed positions move their complete path so the
     * authored motion stays relative to the layout slot. */
    void set_position(Layer &layer, std::optional<double> x,
                      std::optional<double> y)
    {
        if (!x && !y)
            return;
        managed_.insert(&layer);
        LayerLayout &state = layer.layout;
        const bool animated = position_animated(layer);
        Vec2Value reference;
        if (animated && state.has_resolved_position) {
            reference.x = state.resolved_x;
            reference.y = state.resolved_y;
        } else {
            reference = position_of(layer, animated ? rest_time(layer) : 0.0);
        }
        if (x) {
            const double dx = *x - reference.x;
            if (std::abs(dx) > kEpsilon) {
                if (animated) {
                    shift_keyframes_x(layer, dx);
                } else if (layer.position_3d_path_enabled) {
                    layer.position_3d.static_value.x = *x;
                } else {
                    layer.position.static_value.x = *x;
                }
                changed_ = true;
            }
            state.resolved_x = *x;
        } else {
            state.resolved_x = reference.x;
        }
        if (y) {
            const double dy = *y - reference.y;
            if (std::abs(dy) > kEpsilon) {
                if (animated) {
                    shift_keyframes_y(layer, dy);
                } else if (layer.position_3d_path_enabled) {
                    layer.position_3d.static_value.y = *y;
                } else {
                    layer.position.static_value.y = *y;
                }
                changed_ = true;
            }
            state.resolved_y = *y;
        } else {
            state.resolved_y = reference.y;
        }
        state.has_resolved_position = true;
    }

    /* Places the layer so its visual box starts at (x, y) in parent space. */
    void place(Layer &layer, std::optional<double> left,
               std::optional<double> top, int depth)
    {
        const Rect current = parent_rect(layer, depth);
        const Vec2Value p = position_of(layer, rest_time(layer));
        std::optional<double> px, py;
        if (left) px = p.x + (*left - current.x);
        if (top) py = p.y + (*top - current.y);
        set_position(layer, px, py);
    }

    /* ── Realize: size a layer (optionally forced) and lay out its content.
     * Returns the resulting visual size in the parent's space. ─────── */

    SizeD realize(Layer &layer, std::optional<double> forced_w,
                  std::optional<double> forced_h, bool managed, int depth)
    {
        if (depth > kMaxDepth)
            return visual_size(layer, depth);
        const SizeD s = scale_of(layer);
        const double sx = std::max(1e-6, std::abs(s.w));
        const double sy = std::max(1e-6, std::abs(s.h));

        if (is_layout_container(layer)) {
            layout_container(layer, forced_w ? std::optional<double>(*forced_w / sx) : std::nullopt,
                             forced_h ? std::optional<double>(*forced_h / sy) : std::nullopt,
                             depth);
            return visual_size(layer, depth);
        }

        if (layer_type_is_container(layer.type)) {
            /* Plain group/asset: lay out nested containers and pins. A plain
             * group cannot be resized, so forced sizes do not apply. */
            const auto &kids = children_of(layer);
            for (Layer *child : kids)
                realize(*child, std::nullopt, std::nullopt, false, depth + 1);
            const Rect frame = local_bounds(layer, depth);
            resolve_pins(kids, frame, depth + 1);
            return visual_size(layer, depth);
        }

        if (!managed && !forced_w && !forced_h)
            return visual_size(layer, depth);

        const LayoutItem &item = layer.layout.item;
        std::optional<double> w, h;
        if (layout_layer_is_text_like(layer) && measurer_.measure_text) {
            const SizeD box = box_of(layer);
            double width = box.w;
            if (forced_w) {
                width = *forced_w / sx;
            } else if (item.width_sizing == LayoutItemSizing::Hug) {
                double mw = 0.0, mh = 0.0;
                if (measurer_.measure_text(layer, 0.0, rest_time(layer), mw, mh)) {
                    if (layer.max_text_box_width_overridden)
                        mw = std::min(mw, static_cast<double>(layer.max_text_box_width));
                    width = mw;
                }
            }
            double height = box.h;
            if (forced_h) {
                height = *forced_h / sy;
            } else if (item.height_sizing == LayoutItemSizing::Hug) {
                double mw = 0.0, mh = 0.0;
                if (measurer_.measure_text(layer, width, rest_time(layer), mw, mh))
                    height = mh;
            }
            const bool width_written =
                forced_w || item.width_sizing == LayoutItemSizing::Hug;
            const bool height_written =
                forced_h || item.height_sizing == LayoutItemSizing::Hug;
            if (width_written) w = width;
            if (height_written) h = height;
            set_text_auto_flags(layer, width_written, height_written);
        } else {
            if (forced_w) w = *forced_w / sx;
            if (forced_h) h = *forced_h / sy;
        }
        set_box(layer, w, h);
        return visual_size(layer, depth);
    }

    /* ── Containers ──────────────────────────────────────────────── */

    struct FlowEntry {
        Layer *layer = nullptr;
        LayoutInsets margin;
    };

    bool participates_in_flow(const Layer &child) const
    {
        if (!child.visible || !is_visual_layer(child))
            return false;
        if (child.layout.item.role != LayoutItemRole::Flow)
            return false;
        if (child.layout.has_enabled_pins())
            return false;
        if (child.layout.item.collapse_when_empty && text_empty(child))
            return false;
        return true;
    }

    void set_container_box(Layer &layer, double width, double height)
    {
        set_box(layer, width, height);
    }

    void layout_container(Layer &layer, std::optional<double> forced_w,
                          std::optional<double> forced_h, int depth)
    {
        if (layer.layout.container.mode == LayoutContainerMode::Table)
            layout_table(layer, forced_w, forced_h, depth);
        else
            layout_stack(layer, forced_w, forced_h, depth);
    }

    /* Finalizes Background / CellBackground / Absolute / pinned children. */
    void layout_non_flow_children(Layer &layer, const Rect &frame,
                                  const std::vector<Layer *> &kids, int depth)
    {
        std::vector<Layer *> free_children;
        for (Layer *child : kids) {
            if (participates_in_flow(*child))
                continue;
            if (child->visible && is_visual_layer(*child) &&
                !child->layout.has_enabled_pins() &&
                child->layout.item.role == LayoutItemRole::Background) {
                realize(*child, frame.w, frame.h, true, depth + 1);
                place(*child, frame.x, frame.y, depth + 1);
                continue;
            }
            if (child->layout.item.role == LayoutItemRole::CellBackground &&
                layer.layout.container.mode == LayoutContainerMode::Table &&
                !child->layout.has_enabled_pins())
                continue; /* placed by layout_table */
            free_children.push_back(child);
        }
        for (Layer *child : free_children)
            realize(*child, std::nullopt, std::nullopt, false, depth + 1);
        /* Pinned children may target flow siblings, so every child is a
         * candidate target; only pinned ones are moved. */
        resolve_pins(kids, frame, depth + 1);
    }

    void layout_stack(Layer &layer, std::optional<double> forced_w,
                      std::optional<double> forced_h, int depth)
    {
        const LayoutContainer &c = layer.layout.container;
        const bool horizontal = c.direction == LayoutDirection::Horizontal;
        const SizeD authored = box_of(layer);
        const auto &kids = children_of(layer);

        std::vector<FlowEntry> flow;
        for (Layer *child : kids)
            if (participates_in_flow(*child))
                flow.push_back({child, child->layout.item.margin});

        const double gap = std::max(0.0, finite_or(c.gap, 0.0));
        const double gaps = flow.size() > 1 ? gap * (flow.size() - 1) : 0.0;
        const LayoutInsets &pad = c.padding;

        std::optional<double> frame_w = forced_w;
        std::optional<double> frame_h = forced_h;
        if (!frame_w && c.width_sizing == LayoutContainerSizing::Fixed)
            frame_w = authored.w;
        if (!frame_h && c.height_sizing == LayoutContainerSizing::Fixed)
            frame_h = authored.h;

        std::vector<SizeD> sizes(flow.size());

        auto cross_align = [&](const Layer &child) {
            return resolve_item_align(horizontal ? child.layout.item.align_v
                                                 : child.layout.item.align_h,
                                      c.align);
        };
        auto main_fill = [&](const Layer &child) {
            return (horizontal ? child.layout.item.width_sizing
                               : child.layout.item.height_sizing) ==
                   LayoutItemSizing::Fill;
        };
        auto cross_fill = [&](const Layer &child) {
            return (horizontal ? child.layout.item.height_sizing
                               : child.layout.item.width_sizing) ==
                       LayoutItemSizing::Fill ||
                   cross_align(child) == LayoutAlign::Stretch;
        };

        if (horizontal) {
            /* Main axis = width. Natural widths first. */
            double natural_sum = 0.0;
            int fill_count = 0;
            for (std::size_t i = 0; i < flow.size(); ++i) {
                sizes[i] = realize(*flow[i].layer, std::nullopt, std::nullopt,
                                   true, depth + 1);
                if (main_fill(*flow[i].layer))
                    ++fill_count;
                else
                    natural_sum += sizes[i].w;
                natural_sum += flow[i].margin.horizontal();
            }
            if (frame_w && fill_count > 0) {
                const double inner = std::max(0.0, *frame_w - pad.horizontal());
                const double share =
                    std::max(0.0, (inner - natural_sum - gaps) / fill_count);
                for (std::size_t i = 0; i < flow.size(); ++i)
                    if (main_fill(*flow[i].layer))
                        sizes[i] = realize(*flow[i].layer, share, std::nullopt,
                                           true, depth + 1);
            }
            /* Cross axis = height. */
            double max_h = 0.0;
            for (std::size_t i = 0; i < flow.size(); ++i)
                if (!cross_fill(*flow[i].layer))
                    max_h = std::max(max_h, sizes[i].h + flow[i].margin.vertical());
                else
                    max_h = std::max(max_h, flow[i].margin.vertical() + 1.0);
            if (!frame_h)
                frame_h = std::max(c.min_height, max_h + pad.vertical());
            const double inner_h = std::max(0.0, *frame_h - pad.vertical());
            for (std::size_t i = 0; i < flow.size(); ++i) {
                if (!cross_fill(*flow[i].layer))
                    continue;
                const double target_h =
                    std::max(1.0, inner_h - flow[i].margin.vertical());
                const bool fill_w = main_fill(*flow[i].layer) && frame_w;
                sizes[i] = realize(*flow[i].layer,
                                   fill_w ? std::optional<double>(sizes[i].w)
                                          : std::nullopt,
                                   target_h, true, depth + 1);
            }
            double used = gaps;
            for (std::size_t i = 0; i < flow.size(); ++i)
                used += sizes[i].w + flow[i].margin.horizontal();
            if (!frame_w)
                frame_w = std::max(c.min_width, used + pad.horizontal());
        } else {
            /* Cross axis = width first, so wrapping text can measure its
             * height with the final width. */
            double max_w = 0.0;
            for (std::size_t i = 0; i < flow.size(); ++i) {
                sizes[i] = realize(*flow[i].layer, std::nullopt, std::nullopt,
                                   true, depth + 1);
                if (!cross_fill(*flow[i].layer))
                    max_w = std::max(max_w, sizes[i].w + flow[i].margin.horizontal());
                else
                    max_w = std::max(max_w, flow[i].margin.horizontal() + 1.0);
            }
            if (!frame_w)
                frame_w = std::max(c.min_width, max_w + pad.horizontal());
            const double inner_w = std::max(0.0, *frame_w - pad.horizontal());
            for (std::size_t i = 0; i < flow.size(); ++i) {
                Layer &child = *flow[i].layer;
                const double avail = std::max(1.0, inner_w - flow[i].margin.horizontal());
                if (cross_fill(child))
                    sizes[i] = realize(child, avail, std::nullopt, true, depth + 1);
                else if (sizes[i].w > avail + kEpsilon && layout_layer_is_text_like(child))
                    sizes[i] = realize(child, avail, std::nullopt, true, depth + 1);
            }
            /* Main axis = height. */
            double natural_sum = 0.0;
            int fill_count = 0;
            for (std::size_t i = 0; i < flow.size(); ++i) {
                if (main_fill(*flow[i].layer))
                    ++fill_count;
                else
                    natural_sum += sizes[i].h;
                natural_sum += flow[i].margin.vertical();
            }
            if (frame_h && fill_count > 0) {
                const double inner = std::max(0.0, *frame_h - pad.vertical());
                const double share =
                    std::max(0.0, (inner - natural_sum - gaps) / fill_count);
                for (std::size_t i = 0; i < flow.size(); ++i) {
                    Layer &child = *flow[i].layer;
                    if (!main_fill(child))
                        continue;
                    const double avail =
                        std::max(1.0, inner_w - flow[i].margin.horizontal());
                    sizes[i] = realize(child,
                                       cross_fill(child) ? std::optional<double>(avail)
                                                         : std::nullopt,
                                       share, true, depth + 1);
                }
            }
            double used = gaps;
            for (std::size_t i = 0; i < flow.size(); ++i)
                used += sizes[i].h + flow[i].margin.vertical();
            if (!frame_h)
                frame_h = std::max(c.min_height, used + pad.vertical());
        }

        const double W = std::max(1.0, *frame_w);
        const double H = std::max(1.0, *frame_h);
        if (!layer.size.is_animated())
            set_container_box(layer, W, H);
        const SizeD box = box_of(layer);
        const Rect frame {-origin_x(layer) * box.w, -origin_y(layer) * box.h,
                          box.w, box.h};
        const Rect inner {frame.x + pad.left, frame.y + pad.top,
                          std::max(0.0, frame.w - pad.horizontal()),
                          std::max(0.0, frame.h - pad.vertical())};

        /* Main-axis distribution. */
        double used = gaps;
        for (std::size_t i = 0; i < flow.size(); ++i)
            used += horizontal ? sizes[i].w + flow[i].margin.horizontal()
                               : sizes[i].h + flow[i].margin.vertical();
        const double inner_main = horizontal ? inner.w : inner.h;
        const double free_space = std::max(0.0, inner_main - used);
        double cursor = horizontal ? inner.x : inner.y;
        double step_gap = gap;
        switch (c.justify) {
        case LayoutJustify::Center: cursor += free_space * 0.5; break;
        case LayoutJustify::End: cursor += free_space; break;
        case LayoutJustify::SpaceBetween:
            if (flow.size() > 1)
                step_gap = gap + free_space / (flow.size() - 1);
            else
                cursor += free_space * 0.5;
            break;
        default: break;
        }

        for (std::size_t i = 0; i < flow.size(); ++i) {
            Layer &child = *flow[i].layer;
            const LayoutInsets &m = flow[i].margin;
            const LayoutAlign ca = cross_align(child);
            if (horizontal) {
                const double left = cursor + m.left;
                const double slot_top = inner.y + m.top;
                const double slot_h = std::max(0.0, inner.h - m.vertical());
                const double top = slot_top +
                    (slot_h - sizes[i].h) * align_factor(ca);
                place(child, left, top, depth + 1);
                cursor = left + sizes[i].w + m.right + step_gap;
            } else {
                const double top = cursor + m.top;
                const double slot_left = inner.x + m.left;
                const double slot_w = std::max(0.0, inner.w - m.horizontal());
                const double left = slot_left +
                    (slot_w - sizes[i].w) * align_factor(ca);
                place(child, left, top, depth + 1);
                cursor = top + sizes[i].h + m.bottom + step_gap;
            }
        }

        layout_non_flow_children(layer, frame, kids, depth);
    }

    struct TrackSolve {
        std::vector<double> sizes;
    };

    static void apply_track_limits(const LayoutTrack &track, double &size)
    {
        size = std::max(size, std::max(0.0, track.min_size));
        if (track.max_size > 0.0)
            size = std::min(size, track.max_size);
    }

    /* Resolves one axis of the table. needs[i] = content need per item with
     * its first track and span. */
    struct TrackNeed {
        int first = 0;
        int span = 1;
        double size = 0.0;
    };

    static std::vector<double> solve_tracks(const std::vector<LayoutTrack> &defs,
                                            int count,
                                            const std::vector<TrackNeed> &needs,
                                            double gap,
                                            std::optional<double> available)
    {
        std::vector<LayoutTrack> tracks(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i)
            if (i < static_cast<int>(defs.size()))
                tracks[i] = defs[i];
        std::vector<double> sizes(static_cast<std::size_t>(count), 0.0);
        for (int i = 0; i < count; ++i)
            if (tracks[i].sizing == LayoutTrackSizing::Fixed)
                sizes[i] = std::max(0.0, finite_or(tracks[i].size, 0.0));

        /* Single-span content first, then spans distribute their remainder
         * over the flexible tracks they cover. */
        for (const TrackNeed &need : needs) {
            if (need.span != 1)
                continue;
            if (tracks[need.first].sizing != LayoutTrackSizing::Fixed)
                sizes[need.first] = std::max(sizes[need.first], need.size);
        }
        for (const TrackNeed &need : needs) {
            if (need.span <= 1)
                continue;
            double covered = gap * (need.span - 1);
            std::vector<int> flexible;
            for (int i = need.first; i < need.first + need.span; ++i) {
                covered += sizes[i];
                if (tracks[i].sizing != LayoutTrackSizing::Fixed)
                    flexible.push_back(i);
            }
            const double missing = need.size - covered;
            if (missing <= 0.0 || flexible.empty())
                continue;
            for (int i : flexible)
                sizes[i] += missing / flexible.size();
        }
        for (int i = 0; i < count; ++i)
            apply_track_limits(tracks[i], sizes[i]);

        if (available) {
            double fixed_sum = gap * std::max(0, count - 1);
            double weight_sum = 0.0;
            for (int i = 0; i < count; ++i) {
                if (tracks[i].sizing == LayoutTrackSizing::Fill)
                    weight_sum += std::max(0.0001, finite_or(tracks[i].size, 1.0));
                else
                    fixed_sum += sizes[i];
            }
            if (weight_sum > 0.0) {
                const double remaining = std::max(0.0, *available - fixed_sum);
                for (int i = 0; i < count; ++i) {
                    if (tracks[i].sizing != LayoutTrackSizing::Fill)
                        continue;
                    const double weight =
                        std::max(0.0001, finite_or(tracks[i].size, 1.0));
                    double share = remaining * weight / weight_sum;
                    share = std::max(share, sizes[i]); /* never clip content */
                    apply_track_limits(tracks[i], share);
                    sizes[i] = share;
                }
            }
        }
        return sizes;
    }

    struct CellItem {
        Layer *layer = nullptr;
        int row = 0;
        int column = 0;
        int row_span = 1;
        int column_span = 1;
        LayoutInsets margin;
    };

    static void clamp_cell(const LayoutItem &item, int rows, int columns,
                           CellItem &cell)
    {
        cell.row = std::clamp(item.row, 0, rows - 1);
        cell.column = std::clamp(item.column, 0, columns - 1);
        cell.row_span = std::clamp(item.row_span, 1, rows - cell.row);
        cell.column_span = std::clamp(item.column_span, 1, columns - cell.column);
    }

    void layout_table(Layer &layer, std::optional<double> forced_w,
                      std::optional<double> forced_h, int depth)
    {
        const LayoutContainer &c = layer.layout.container;
        const int columns = std::max(1, c.column_count());
        const int rows = std::max(1, c.row_count());
        const SizeD authored = box_of(layer);
        const auto &kids = children_of(layer);
        const LayoutInsets &pad = c.padding;
        const LayoutInsets &cp = c.cell_padding;
        const double col_gap = std::max(0.0, finite_or(c.column_gap, 0.0));
        const double row_gap = std::max(0.0, finite_or(c.row_gap, 0.0));

        std::vector<CellItem> items;
        std::vector<CellItem> cell_backgrounds;
        for (Layer *child : kids) {
            CellItem cell;
            cell.layer = child;
            cell.margin = child->layout.item.margin;
            clamp_cell(child->layout.item, rows, columns, cell);
            if (participates_in_flow(*child))
                items.push_back(cell);
            else if (child->visible && is_visual_layer(*child) &&
                     !child->layout.has_enabled_pins() &&
                     child->layout.item.role == LayoutItemRole::CellBackground)
                cell_backgrounds.push_back(cell);
        }

        std::optional<double> frame_w = forced_w;
        std::optional<double> frame_h = forced_h;
        if (!frame_w && c.width_sizing == LayoutContainerSizing::Fixed)
            frame_w = authored.w;
        if (!frame_h && c.height_sizing == LayoutContainerSizing::Fixed)
            frame_h = authored.h;

        auto h_align = [&](const Layer &child) {
            return resolve_item_align(child.layout.item.align_h, c.cell_align_h);
        };
        auto v_align = [&](const Layer &child) {
            return resolve_item_align(child.layout.item.align_v, c.cell_align_v);
        };
        auto width_fills = [&](const Layer &child) {
            return child.layout.item.width_sizing == LayoutItemSizing::Fill ||
                   h_align(child) == LayoutAlign::Stretch;
        };
        auto height_fills = [&](const Layer &child) {
            return child.layout.item.height_sizing == LayoutItemSizing::Fill ||
                   v_align(child) == LayoutAlign::Stretch;
        };

        /* Columns: natural widths. Fill-width items contribute their natural
         * width as the minimum so text never overflows an Auto column. */
        std::vector<SizeD> natural(items.size());
        std::vector<TrackNeed> col_needs;
        for (std::size_t i = 0; i < items.size(); ++i) {
            natural[i] = realize(*items[i].layer, std::nullopt, std::nullopt,
                                 true, depth + 1);
            col_needs.push_back({items[i].column, items[i].column_span,
                                 natural[i].w + items[i].margin.horizontal() +
                                     cp.horizontal()});
        }
        std::optional<double> col_available;
        if (frame_w)
            col_available = std::max(0.0, *frame_w - pad.horizontal());
        const std::vector<double> col_w =
            solve_tracks(c.columns, columns, col_needs, col_gap, col_available);

        auto span_width = [&](int first, int span) {
            double w = col_gap * (span - 1);
            for (int i = first; i < first + span; ++i) w += col_w[i];
            return w;
        };

        /* Widths are final: size every item horizontally, measure heights. */
        std::vector<SizeD> sized(items.size());
        for (std::size_t i = 0; i < items.size(); ++i) {
            Layer &child = *items[i].layer;
            const double avail = std::max(
                1.0, span_width(items[i].column, items[i].column_span) -
                         cp.horizontal() - items[i].margin.horizontal());
            if (width_fills(child) ||
                (natural[i].w > avail + kEpsilon && layout_layer_is_text_like(child)))
                sized[i] = realize(child, avail, std::nullopt, true, depth + 1);
            else
                sized[i] = natural[i];
        }

        std::vector<TrackNeed> row_needs;
        for (std::size_t i = 0; i < items.size(); ++i)
            row_needs.push_back({items[i].row, items[i].row_span,
                                 sized[i].h + items[i].margin.vertical() +
                                     cp.vertical()});
        std::optional<double> row_available;
        if (frame_h)
            row_available = std::max(0.0, *frame_h - pad.vertical());
        const std::vector<double> row_h =
            solve_tracks(c.rows, rows, row_needs, row_gap, row_available);

        auto span_height = [&](int first, int span) {
            double h = row_gap * (span - 1);
            for (int i = first; i < first + span; ++i) h += row_h[i];
            return h;
        };

        double content_w = col_gap * (columns - 1);
        for (double w : col_w) content_w += w;
        double content_h = row_gap * (rows - 1);
        for (double h : row_h) content_h += h;
        if (!frame_w)
            frame_w = std::max(c.min_width, content_w + pad.horizontal());
        if (!frame_h)
            frame_h = std::max(c.min_height, content_h + pad.vertical());

        if (!layer.size.is_animated())
            set_container_box(layer, std::max(1.0, *frame_w), std::max(1.0, *frame_h));
        const SizeD box = box_of(layer);
        const Rect frame {-origin_x(layer) * box.w, -origin_y(layer) * box.h,
                          box.w, box.h};

        TableGeometry geometry;
        geometry.valid = true;
        geometry.frame_x = frame.x;
        geometry.frame_y = frame.y;
        geometry.frame_width = frame.w;
        geometry.frame_height = frame.h;
        double x = frame.x + pad.left;
        for (int i = 0; i < columns; ++i) {
            geometry.column_x.push_back(x);
            geometry.column_width.push_back(col_w[i]);
            x += col_w[i] + col_gap;
        }
        double y = frame.y + pad.top;
        for (int i = 0; i < rows; ++i) {
            geometry.row_y.push_back(y);
            geometry.row_height.push_back(row_h[i]);
            y += row_h[i] + row_gap;
        }

        auto cell_rect = [&](const CellItem &cell) {
            return Rect {geometry.column_x[cell.column], geometry.row_y[cell.row],
                         span_width(cell.column, cell.column_span),
                         span_height(cell.row, cell.row_span)};
        };

        for (std::size_t i = 0; i < items.size(); ++i) {
            Layer &child = *items[i].layer;
            const Rect cell = cell_rect(items[i]);
            const LayoutInsets &m = items[i].margin;
            const Rect slot {cell.x + cp.left + m.left, cell.y + cp.top + m.top,
                             std::max(1.0, cell.w - cp.horizontal() - m.horizontal()),
                             std::max(1.0, cell.h - cp.vertical() - m.vertical())};
            if (height_fills(child)) {
                sized[i] = realize(child,
                                   width_fills(child) || sized[i].w > slot.w + kEpsilon
                                       ? std::optional<double>(slot.w)
                                       : std::nullopt,
                                   slot.h, true, depth + 1);
            }
            const double left = slot.x + (slot.w - sized[i].w) * align_factor(h_align(child));
            const double top = slot.y + (slot.h - sized[i].h) * align_factor(v_align(child));
            place(child, left, top, depth + 1);
        }

        for (const CellItem &bg : cell_backgrounds) {
            const Rect cell = cell_rect(bg);
            const LayoutInsets &m = bg.margin;
            const Rect slot {cell.x + m.left, cell.y + m.top,
                             std::max(1.0, cell.w - m.horizontal()),
                             std::max(1.0, cell.h - m.vertical())};
            realize(*bg.layer, slot.w, slot.h, true, depth + 1);
            place(*bg.layer, slot.x, slot.y, depth + 1);
        }

        tables_[layer.id].geometry = std::move(geometry);
        layout_non_flow_children(layer, frame, kids, depth);
    }

    /* ── Pins ────────────────────────────────────────────────────── */

    static double edge_value(const Rect &r, LayoutEdge edge)
    {
        switch (edge) {
        case LayoutEdge::Left: return r.x;
        case LayoutEdge::Right: return r.right();
        case LayoutEdge::Top: return r.y;
        case LayoutEdge::Bottom: return r.bottom();
        case LayoutEdge::CenterX: return r.x + r.w * 0.5;
        case LayoutEdge::CenterY: return r.y + r.h * 0.5;
        }
        return 0.0;
    }

    void resolve_pins(const std::vector<Layer *> &siblings, const Rect &frame,
                      int depth)
    {
        std::vector<Layer *> pinned;
        std::unordered_map<std::string, Layer *> sibling_ids;
        for (Layer *layer : siblings) {
            sibling_ids[layer->id] = layer;
            if (layer->layout.has_enabled_pins())
                pinned.push_back(layer);
        }
        if (pinned.empty())
            return;

        /* Depth-first order: targets resolve before the layers pinned to
         * them. Cycles are broken by ignoring the edge that closes them. */
        std::unordered_set<const Layer *> done;
        std::unordered_set<const Layer *> visiting;
        std::function<void(Layer &)> visit = [&](Layer &layer) {
            if (done.count(&layer) || visiting.count(&layer))
                return;
            visiting.insert(&layer);
            for (const LayoutPin &pin : layer.layout.pins) {
                if (!pin.enabled || pin.target_id.empty())
                    continue;
                auto target = sibling_ids.find(pin.target_id);
                if (target != sibling_ids.end() && target->second != &layer &&
                    target->second->layout.has_enabled_pins())
                    visit(*target->second);
            }
            apply_pins(layer, frame, sibling_ids, visiting, depth);
            visiting.erase(&layer);
            done.insert(&layer);
        };
        for (Layer *layer : pinned)
            visit(*layer);
    }

    void apply_pins(Layer &layer, const Rect &frame,
                    const std::unordered_map<std::string, Layer *> &siblings,
                    const std::unordered_set<const Layer *> &visiting, int depth)
    {
        std::optional<double> left, right, center_x, top, bottom, center_y;
        for (const LayoutPin &pin : layer.layout.pins) {
            if (!pin.enabled)
                continue;
            if (layout_edge_is_horizontal(pin.edge) !=
                layout_edge_is_horizontal(pin.target_edge))
                continue;
            Rect target = frame;
            if (!pin.target_id.empty()) {
                auto found = siblings.find(pin.target_id);
                if (found == siblings.end() || found->second == &layer ||
                    visiting.count(found->second))
                    continue;
                target = parent_rect(*found->second, depth);
            }
            const double value =
                edge_value(target, pin.target_edge) + finite_or(pin.offset, 0.0);
            switch (pin.edge) {
            case LayoutEdge::Left: left = value; break;
            case LayoutEdge::Right: right = value; break;
            case LayoutEdge::CenterX: center_x = value; break;
            case LayoutEdge::Top: top = value; break;
            case LayoutEdge::Bottom: bottom = value; break;
            case LayoutEdge::CenterY: center_y = value; break;
            }
        }
        std::optional<double> forced_w, forced_h;
        if (left && right) forced_w = std::max(1.0, *right - *left);
        if (top && bottom) forced_h = std::max(1.0, *bottom - *top);
        const SizeD size = realize(layer, forced_w, forced_h,
                                   forced_w.has_value() || forced_h.has_value(),
                                   depth);
        std::optional<double> x, y;
        if (left) x = *left;
        else if (right) x = *right - size.w;
        else if (center_x) x = *center_x - size.w * 0.5;
        if (top) y = *top;
        else if (bottom) y = *bottom - size.h;
        else if (center_y) y = *center_y - size.h * 0.5;
        place(layer, x, y, depth);
    }
};

} // namespace

bool layout_layer_is_text_like(const Layer &layer)
{
    return layer.type == LayerType::Text || layer.type == LayerType::Clock;
}

bool title_uses_layout(const Title &title)
{
    for (const auto &layer : title.layers) {
        if (!layer)
            continue;
        if (layer->type == LayerType::Group && layer->layout.container.active())
            return true;
        if (layer->layout.has_enabled_pins())
            return true;
    }
    return false;
}

bool apply_title_layout(Title &title, const Measurer &measurer)
{
    if (!title_uses_layout(title)) {
        /* Forget stale bookkeeping once layout was removed entirely. This is
         * not a visual change, so it does not report one. */
        for (const auto &layer : title.layers)
            if (layer)
                layer->layout.has_resolved_position = false;
        return false;
    }
    Solver solver(title, measurer);
    solver.run();
    return solver.changed();
}

const Layer *layout_flow_parent(const Title &title, const Layer &layer)
{
    if (layer.parent_id.empty() || layer.layout.has_enabled_pins() ||
        layer.layout.item.role == LayoutItemRole::Absolute)
        return nullptr;
    const Layer *parent = nullptr;
    for (const auto &candidate : title.layers)
        if (candidate && candidate->id == layer.parent_id) {
            parent = candidate.get();
            break;
        }
    if (!parent || parent->type != LayerType::Group ||
        !parent->layout.container.active())
        return nullptr;
    if (layer.layout.item.role == LayoutItemRole::CellBackground &&
        parent->layout.container.mode != LayoutContainerMode::Table)
        return nullptr;
    return parent;
}

bool layout_controls_position(const Title &title, const Layer &layer)
{
    return layout_flow_parent(title, layer) != nullptr ||
           layer.layout.has_enabled_pins();
}

static bool pins_cover_axis(const Layer &layer, bool horizontal)
{
    bool first = false, second = false;
    for (const LayoutPin &pin : layer.layout.pins) {
        if (!pin.enabled || layout_edge_is_horizontal(pin.edge) != horizontal)
            continue;
        if (pin.edge == LayoutEdge::Left || pin.edge == LayoutEdge::Top)
            first = true;
        if (pin.edge == LayoutEdge::Right || pin.edge == LayoutEdge::Bottom)
            second = true;
    }
    return first && second;
}

bool layout_controls_width(const Title &title, const Layer &layer)
{
    if (layer.type == LayerType::Group && layer.layout.container.active() &&
        layer.layout.container.width_sizing == LayoutContainerSizing::Hug)
        return true;
    if (pins_cover_axis(layer, true))
        return true;
    if (!layout_flow_parent(title, layer))
        return false;
    const LayoutItem &item = layer.layout.item;
    if (item.role == LayoutItemRole::Background ||
        item.role == LayoutItemRole::CellBackground)
        return true;
    return item.width_sizing == LayoutItemSizing::Fill ||
           (item.width_sizing == LayoutItemSizing::Hug &&
            layout_layer_is_text_like(layer));
}

bool layout_controls_height(const Title &title, const Layer &layer)
{
    if (layer.type == LayerType::Group && layer.layout.container.active() &&
        layer.layout.container.height_sizing == LayoutContainerSizing::Hug)
        return true;
    if (pins_cover_axis(layer, false))
        return true;
    if (!layout_flow_parent(title, layer))
        return false;
    const LayoutItem &item = layer.layout.item;
    if (item.role == LayoutItemRole::Background ||
        item.role == LayoutItemRole::CellBackground)
        return true;
    return item.height_sizing == LayoutItemSizing::Fill ||
           (item.height_sizing == LayoutItemSizing::Hug &&
            layout_layer_is_text_like(layer));
}

void next_free_table_cell(const Title &title, const Layer &table,
                          const std::string &ignored_child_id, int &row,
                          int &column)
{
    const int columns = std::max(1, table.layout.container.column_count());
    const int rows = std::max(1, table.layout.container.row_count());
    std::vector<char> used(static_cast<std::size_t>(rows * columns), 0);
    int last_row = -1;
    for (const auto &layer : title.layers) {
        if (!layer || layer->parent_id != table.id || layer->id == ignored_child_id)
            continue;
        const LayoutItem &item = layer->layout.item;
        if (item.role != LayoutItemRole::Flow)
            continue;
        const int r0 = std::clamp(item.row, 0, rows - 1);
        const int c0 = std::clamp(item.column, 0, columns - 1);
        const int r1 = std::min(rows, r0 + std::max(1, item.row_span));
        const int c1 = std::min(columns, c0 + std::max(1, item.column_span));
        for (int r = r0; r < r1; ++r)
            for (int c = c0; c < c1; ++c)
                used[static_cast<std::size_t>(r * columns + c)] = 1;
        last_row = std::max(last_row, r1 - 1);
    }
    for (int r = 0; r < rows; ++r)
        for (int c = 0; c < columns; ++c)
            if (!used[static_cast<std::size_t>(r * columns + c)]) {
                row = r;
                column = c;
                return;
            }
    row = std::max(rows, last_row + 1);
    column = 0;
}

TableGeometry table_geometry(const Title &title, const Layer &table,
                             const Measurer &measurer)
{
    if (table.type != LayerType::Group ||
        table.layout.container.mode != LayoutContainerMode::Table)
        return {};
    Title scratch = clone_title_snapshot(title);
    Solver solver(scratch, measurer);
    solver.run();
    const auto found = solver.tables().find(table.id);
    return found == solver.tables().end() ? TableGeometry {}
                                          : found->second.geometry;
}

} // namespace fxm::layout
