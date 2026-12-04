#pragma once

#include "title-data.h"

#include <functional>
#include <string>

/* Responsive layout solver (Development Version 435).
 *
 * apply_title_layout() resolves every Stack/Table container and every pin in
 * a title and writes the result into the layers' Size and Position. It is
 * idempotent: a second call on an unchanged title changes nothing. The editor
 * runs it after each edit; the OBS source re-runs it after live text (cue
 * rows, external data) has changed the content.
 *
 * Text measurement depends on the pipeline's rich-text evaluation, so the
 * caller supplies it. Everything else is plain model arithmetic. */
namespace fxm::layout {

struct Measurer {
    /* Natural unscaled box of a text-like layer (Text/Clock). max_width <= 0
     * means unconstrained (single-line natural width). local_time is the
     * layer-local reference time used for font-size style evaluation.
     * Return false when the layer cannot be measured as text. */
    std::function<bool(const Layer &layer, double max_width, double local_time,
                       double &width, double &height)>
        measure_text;
    /* True when a text-like layer currently displays no text. Optional; the
     * default inspects the canonical rich text and text_content. */
    std::function<bool(const Layer &layer)> is_text_empty;
};

/* True when any layer is a layout container, a pinned layer or a child of a
 * container. Lets callers skip the solver for ordinary titles. */
bool title_uses_layout(const Title &title);

/* True for layer types the solver can measure as text. */
bool layout_layer_is_text_like(const Layer &layer);

/* Resolves the complete title. Returns true when any layer changed. */
bool apply_title_layout(Title &title, const Measurer &measurer);

/* The container (Stack/Table Group) that manages this layer's position, or
 * nullptr. Pinned/Absolute/hidden children are not managed by the flow. */
const Layer *layout_flow_parent(const Title &title, const Layer &layer);

/* Editor helpers for presenting what controls a layer. */
bool layout_controls_position(const Title &title, const Layer &layer);
bool layout_controls_width(const Title &title, const Layer &layer);
bool layout_controls_height(const Title &title, const Layer &layer);

/* First table cell that has no flow item yet (row-major); falls back to a new
 * row below the last one. Used when a layer is dropped into a table. */
void next_free_table_cell(const Title &title, const Layer &table,
                          const std::string &ignored_child_id, int &row,
                          int &column);

/* Resolved table geometry in the table's local space, for canvas overlays. */
struct TableGeometry {
    bool valid = false;
    double frame_x = 0.0;
    double frame_y = 0.0;
    double frame_width = 0.0;
    double frame_height = 0.0;
    std::vector<double> column_x;     /* left edge per column */
    std::vector<double> column_width;
    std::vector<double> row_y;        /* top edge per row */
    std::vector<double> row_height;
};
TableGeometry table_geometry(const Title &title, const Layer &table,
                             const Measurer &measurer);

} // namespace fxm::layout
