#pragma once

#include <string>
#include <vector>

/* Development Version 435: responsive layout.
 *
 * Layout is a document-level constraint system (similar to design-tool
 * "auto layout"). The solver in layout-engine.cpp writes the resolved box size
 * and position into the ordinary Layer fields, so every renderer, cache key
 * and editor overlay keeps consuming plain layers. Three tools share one
 * model:
 *
 *   - Stack containers: a Group lays out its children in a row or column with
 *     gap, padding, alignment and Hug/Fixed/Fill sizing.
 *   - Table containers: a Group arranges its children in a grid of columns
 *     and rows. Tracks are Auto (fit content), Fixed or Fill (weighted share),
 *     with cell padding, column/row gaps and per-item margins.
 *   - Pins: any layer outside a flow container can pin its edges or centre to
 *     a sibling layer or to its parent frame/canvas, with an offset.
 *
 * Every field defaults to "no layout", so titles saved by older builds
 * render exactly as before. */

enum class LayoutContainerMode : int {
    None = 0,
    Stack = 1,
    Table = 2,
};

enum class LayoutDirection : int {
    Horizontal = 0,
    Vertical = 1,
};

enum class LayoutJustify : int {
    Start = 0,
    Center = 1,
    End = 2,
    SpaceBetween = 3,
};

enum class LayoutAlign : int {
    Start = 0,
    Center = 1,
    End = 2,
    Stretch = 3,
};

/* Container axis sizing: Hug derives the frame from its content, Fixed keeps
 * the authored group Size. A container that is itself a Fill item receives
 * its size from its parent regardless of this setting. */
enum class LayoutContainerSizing : int {
    Hug = 0,
    Fixed = 1,
};

/* Item axis sizing inside a container. Hug: text measures its content,
 * containers hug their children, other layers keep their authored size.
 * Fixed: always the authored size. Fill: take the space the container
 * assigns (remaining main-axis space, cross-axis stretch or cell content). */
enum class LayoutItemSizing : int {
    Hug = 0,
    Fixed = 1,
    Fill = 2,
};

enum class LayoutItemRole : int {
    Flow = 0,           /* participates in the stack/table flow */
    Background = 1,     /* fills the complete container frame */
    CellBackground = 2, /* table only: fills its cell rectangle incl. padding */
    Absolute = 3,       /* ignored by the container; pins still apply */
};

enum class LayoutItemAlign : int {
    Inherit = -1,
    Start = 0,
    Center = 1,
    End = 2,
    Stretch = 3,
};

enum class LayoutTrackSizing : int {
    Auto = 0,  /* fit the widest/tallest content */
    Fixed = 1, /* size in pixels */
    Fill = 2,  /* weighted share of the remaining table space */
};

enum class LayoutEdge : int {
    Left = 0,
    Right = 1,
    Top = 2,
    Bottom = 3,
    CenterX = 4,
    CenterY = 5,
};

inline bool layout_edge_is_horizontal(LayoutEdge edge)
{
    return edge == LayoutEdge::Left || edge == LayoutEdge::Right ||
           edge == LayoutEdge::CenterX;
}

struct LayoutInsets {
    double left = 0.0;
    double top = 0.0;
    double right = 0.0;
    double bottom = 0.0;

    double horizontal() const { return left + right; }
    double vertical() const { return top + bottom; }
    bool is_zero() const
    {
        return left == 0.0 && top == 0.0 && right == 0.0 && bottom == 0.0;
    }
    bool operator==(const LayoutInsets &other) const
    {
        return left == other.left && top == other.top &&
               right == other.right && bottom == other.bottom;
    }
    bool operator!=(const LayoutInsets &other) const { return !(*this == other); }
};

struct LayoutTrack {
    LayoutTrackSizing sizing = LayoutTrackSizing::Auto;
    double size = 100.0;    /* pixels for Fixed, weight for Fill */
    double min_size = 0.0;
    double max_size = 0.0;  /* 0 = unlimited */

    bool operator==(const LayoutTrack &other) const
    {
        return sizing == other.sizing && size == other.size &&
               min_size == other.min_size && max_size == other.max_size;
    }
    bool operator!=(const LayoutTrack &other) const { return !(*this == other); }
};

struct LayoutContainer {
    LayoutContainerMode mode = LayoutContainerMode::None;

    /* Stack */
    LayoutDirection direction = LayoutDirection::Vertical;
    double gap = 8.0;
    LayoutJustify justify = LayoutJustify::Start;
    LayoutAlign align = LayoutAlign::Start;

    /* Shared frame */
    LayoutInsets padding;
    LayoutContainerSizing width_sizing = LayoutContainerSizing::Hug;
    LayoutContainerSizing height_sizing = LayoutContainerSizing::Hug;
    double min_width = 0.0;
    double min_height = 0.0;

    /* Table */
    std::vector<LayoutTrack> columns;
    std::vector<LayoutTrack> rows;
    double column_gap = 0.0;
    double row_gap = 0.0;
    LayoutInsets cell_padding {12.0, 6.0, 12.0, 6.0};
    LayoutAlign cell_align_h = LayoutAlign::Start;
    LayoutAlign cell_align_v = LayoutAlign::Center;

    bool active() const { return mode != LayoutContainerMode::None; }
    int column_count() const
    {
        return columns.empty() ? 1 : static_cast<int>(columns.size());
    }
    int row_count() const
    {
        return rows.empty() ? 1 : static_cast<int>(rows.size());
    }
};

struct LayoutItem {
    LayoutItemRole role = LayoutItemRole::Flow;
    LayoutItemSizing width_sizing = LayoutItemSizing::Hug;
    LayoutItemSizing height_sizing = LayoutItemSizing::Hug;
    LayoutItemAlign align_h = LayoutItemAlign::Inherit;
    LayoutItemAlign align_v = LayoutItemAlign::Inherit;
    LayoutInsets margin;
    /* An empty text/clock item leaves the flow together with its gap, so an
     * optional second line (e.g. a role under a name) collapses cleanly. */
    bool collapse_when_empty = true;

    /* Table cell */
    int row = 0;
    int column = 0;
    int row_span = 1;
    int column_span = 1;
};

struct LayoutPin {
    bool enabled = true;
    LayoutEdge edge = LayoutEdge::Left;
    std::string target_id; /* sibling layer id; empty = parent frame/canvas */
    LayoutEdge target_edge = LayoutEdge::Left;
    double offset = 0.0;
};

struct LayerLayout {
    LayoutContainer container;
    LayoutItem item;
    std::vector<LayoutPin> pins;

    /* Solver bookkeeping, serialized so the solve stays idempotent across
     * saves. For a layer with keyframed Position the solver moves the whole
     * motion path by (new slot - resolved slot), keeping the authored motion
     * relative to the slot. */
    bool has_resolved_position = false;
    double resolved_x = 0.0;
    double resolved_y = 0.0;

    bool has_enabled_pins() const
    {
        for (const LayoutPin &pin : pins)
            if (pin.enabled)
                return true;
        return false;
    }
};

/* Remaps pin targets after layers were cloned. A target that was cloned
 * follows its clone; a target that still exists is kept; anything else
 * falls back to the parent frame so a copied pin never points at a layer
 * from another document. */
template <typename IdMap, typename ExistsFn>
inline void remap_layout_pin_targets(LayerLayout &layout, const IdMap &id_map,
                                     ExistsFn exists)
{
    for (LayoutPin &pin : layout.pins) {
        if (pin.target_id.empty())
            continue;
        const auto found = id_map.find(pin.target_id);
        if (found != id_map.end())
            pin.target_id = found->second;
        else if (!exists(pin.target_id))
            pin.target_id.clear();
    }
}
