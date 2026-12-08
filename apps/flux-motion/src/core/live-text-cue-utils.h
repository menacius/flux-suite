#pragma once

#include "title-data.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

/* Shared live-text cue structure contract. Dock editing, OBS hotkeys, source
 * playback and cache generation must agree on exposed-layer order and row
 * remapping; local copies of these helpers previously made that easy to break. */
namespace fxm::live_text {

inline bool chart_value_exposed(const ChartValue &value)
{
    return value.expose_in_dock || value.expose_label || value.expose_color;
}

inline bool chart_has_exposed_values(const Layer &layer)
{
    return layer.type == LayerType::Chart &&
        layer.chart_data_mode == ChartDataMode::StaticData &&
        std::any_of(layer.chart_values.begin(), layer.chart_values.end(),
                    chart_value_exposed);
}

inline std::string chart_color_text(uint32_t argb)
{
    char text[10];
    std::snprintf(text, sizeof(text), "#%06X", argb & 0x00FFFFFFu);
    return text;
}

/* "#RRGGBB" or "#AARRGGBB"; the alpha of the current colour is kept for the
 * six-digit form. */
inline bool parse_chart_color(std::string text, uint32_t current, uint32_t *out)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())))
        text.erase(text.begin());
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
        text.pop_back();
    if (!text.empty() && text.front() == '#')
        text.erase(text.begin());
    if ((text.size() != 6 && text.size() != 8) ||
        !std::all_of(text.begin(), text.end(), [](char c) {
            return std::isxdigit(static_cast<unsigned char>(c)) != 0; }))
        return false;
    const uint32_t parsed = static_cast<uint32_t>(std::stoul(text, nullptr, 16));
    *out = text.size() == 8 ? parsed : ((current & 0xFF000000u) | parsed);
    return true;
}

/* One line per exposed value. A value that exposes only its number keeps the
 * original "Category / Series = 12" line; otherwise the exposed parts are
 * separated by " | " in the fixed order label | value | colour. */
inline std::string chart_cue_value(const Layer &layer)
{
    std::ostringstream stream;
    stream << std::setprecision(15);
    bool first = true;
    for (const ChartValue &value : layer.chart_values) {
        if (!chart_value_exposed(value))
            continue;
        if (!first)
            stream << '\n';
        first = false;
        if (value.expose_in_dock && !value.expose_label && !value.expose_color) {
            stream << value.category;
            const auto series = std::find_if(
                layer.chart_series.begin(), layer.chart_series.end(),
                [&](const ChartSeries &item) { return item.id == value.series_id; });
            if (series != layer.chart_series.end() && !series->name.empty())
                stream << " / " << series->name;
            stream << " = " << value.value;
            continue;
        }
        bool part = false;
        auto separator = [&]() { if (part) stream << " | "; part = true; };
        if (value.expose_label) { separator(); stream << value.category; }
        if (value.expose_in_dock) { separator(); stream << value.value; }
        if (value.expose_color) { separator(); stream << chart_color_text(value.color); }
    }
    return stream.str();
}

inline bool parse_chart_number(const std::string &number, double *out)
{
    try {
        std::size_t consumed = 0;
        const double parsed = std::stod(number, &consumed);
        while (consumed < number.size() &&
               std::isspace(static_cast<unsigned char>(number[consumed])))
            ++consumed;
        if (consumed == number.size() && std::isfinite(parsed)) {
            *out = parsed;
            return true;
        }
    } catch (...) {
    }
    return false;
}

inline bool apply_chart_cue_value(Layer &layer, const std::string &payload)
{
    if (layer.type != LayerType::Chart)
        return false;
    std::istringstream input(payload);
    std::string line;
    bool changed = false;
    for (ChartValue &value : layer.chart_values) {
        if (!chart_value_exposed(value) || !std::getline(input, line))
            continue;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (value.expose_in_dock && !value.expose_label && !value.expose_color) {
            const std::size_t equals = line.rfind('=');
            double parsed = 0.0;
            if (parse_chart_number(equals == std::string::npos
                                       ? line : line.substr(equals + 1), &parsed)) {
                changed = changed || value.value != parsed;
                value.value = parsed;
            }
            continue;
        }
        std::vector<std::string> parts;
        std::size_t from = 0;
        for (;;) {
            const std::size_t bar = line.find('|', from);
            parts.push_back(line.substr(from, bar == std::string::npos
                                                  ? std::string::npos : bar - from));
            if (bar == std::string::npos)
                break;
            from = bar + 1;
        }
        std::size_t index = 0;
        auto trimmed = [](std::string text) {
            const char *space = " \t\r\n";
            const std::size_t a = text.find_first_not_of(space);
            if (a == std::string::npos)
                return std::string();
            return text.substr(a, text.find_last_not_of(space) - a + 1);
        };
        if (value.expose_label && index < parts.size()) {
            const std::string label = trimmed(parts[index++]);
            changed = changed || value.category != label;
            value.category = label;
        }
        if (value.expose_in_dock && index < parts.size()) {
            double parsed = 0.0;
            if (parse_chart_number(parts[index++], &parsed)) {
                changed = changed || value.value != parsed;
                value.value = parsed;
            }
        }
        if (value.expose_color && index < parts.size()) {
            uint32_t argb = 0;
            if (parse_chart_color(parts[index++], value.color, &argb)) {
                changed = changed || value.color != argb || !value.color_override;
                value.color = argb;
                value.color_override = true;
            }
        }
    }
    return changed;
}

/* One live-cue column per exposed chart item: every exposed part (category,
 * value, colour) of every data row is its own cell. Non-chart columns carry no
 * slot. A chart layer appears once per slot in the exposed-column list, so the
 * slot of column `col` is the number of earlier columns of the same layer. */
struct CueSlot {
    int value = -1; /* index into Layer::chart_values */
    int part = -1;  /* 0 category, 1 value, 2 colour */
    bool valid() const { return part >= 0; }
};

inline std::vector<CueSlot> chart_cue_slots(const Layer &layer)
{
    std::vector<CueSlot> cue_items;
    if (layer.type != LayerType::Chart)
        return cue_items;
    for (std::size_t i = 0; i < layer.chart_values.size(); ++i) {
        const ChartValue &value = layer.chart_values[i];
        if (value.expose_label) cue_items.push_back({static_cast<int>(i), 0});
        if (value.expose_in_dock) cue_items.push_back({static_cast<int>(i), 1});
        if (value.expose_color) cue_items.push_back({static_cast<int>(i), 2});
    }
    return cue_items;
}

inline CueSlot cue_slot_at(const std::vector<std::shared_ptr<Layer>> &exposed,
                           std::size_t column)
{
    if (column >= exposed.size() || !exposed[column] ||
        exposed[column]->type != LayerType::Chart)
        return {};
    std::size_t ordinal = 0;
    for (std::size_t i = 0; i < column; ++i) {
        if (exposed[i].get() == exposed[column].get())
            ++ordinal;
    }
    const std::vector<CueSlot> cue_items = chart_cue_slots(*exposed[column]);
    return ordinal < cue_items.size() ? cue_items[ordinal] : CueSlot{};
}

inline const char *chart_slot_part_name(int part)
{
    return part == 0 ? "Category" : part == 1 ? "Value" : "Color";
}

/* Stable column identity stored in Title::live_text_column_order. */
inline std::string cue_column_id(const std::vector<std::shared_ptr<Layer>> &exposed,
                                 std::size_t column)
{
    if (column >= exposed.size() || !exposed[column])
        return {};
    const CueSlot slot = cue_slot_at(exposed, column);
    if (!slot.valid())
        return exposed[column]->id;
    return exposed[column]->id + "#" + std::to_string(slot.value) + "." +
           std::to_string(slot.part);
}

inline std::string cue_column_layer_id(const std::string &column_id)
{
    return column_id.substr(0, column_id.find('#'));
}

inline std::string chart_slot_value(const Layer &layer, const CueSlot &slot)
{
    if (!slot.valid() || slot.value < 0 ||
        slot.value >= static_cast<int>(layer.chart_values.size()))
        return {};
    const ChartValue &value = layer.chart_values[static_cast<std::size_t>(slot.value)];
    if (slot.part == 0)
        return value.category;
    if (slot.part == 2)
        return chart_color_text(value.color);
    std::ostringstream stream;
    stream << std::setprecision(15) << value.value;
    return stream.str();
}

inline bool apply_chart_cue_slot(Layer &layer, const CueSlot &slot,
                                 const std::string &text)
{
    if (layer.type != LayerType::Chart || !slot.valid() || slot.value < 0 ||
        slot.value >= static_cast<int>(layer.chart_values.size()))
        return false;
    ChartValue &value = layer.chart_values[static_cast<std::size_t>(slot.value)];
    if (slot.part == 0) {
        std::string label = text;
        const char *space = " \t\r\n";
        const std::size_t a = label.find_first_not_of(space);
        label = a == std::string::npos
            ? std::string() : label.substr(a, label.find_last_not_of(space) - a + 1);
        const bool changed = value.category != label;
        value.category = label;
        return changed;
    }
    if (slot.part == 1) {
        double parsed = 0.0;
        if (!parse_chart_number(text, &parsed))
            return false;
        const bool changed = value.value != parsed;
        value.value = parsed;
        return changed;
    }
    uint32_t argb = 0;
    if (!parse_chart_color(text, value.color, &argb))
        return false;
    const bool changed = value.color != argb || !value.color_override;
    value.color = argb;
    value.color_override = true;
    return changed;
}

/* Value shown in the dock cell of column `column`. */
inline std::string live_cue_column_value(
    const std::vector<std::shared_ptr<Layer>> &exposed, std::size_t column);

inline bool is_exposed_cue_layer(const std::shared_ptr<Layer> &layer)
{
    if (!layer || layer->use_as_scene_mask)
        return false;

    const bool exposes_value = layer->expose_text &&
        (layer->type == LayerType::Text ||
         layer->type == LayerType::Ticker ||
         layer->type == LayerType::Image);
    const bool exposes_chart = chart_has_exposed_values(*layer);
    const bool exposes_color = layer->expose_fill_color || layer->expose_stroke_color;
    return exposes_value || exposes_chart || exposes_color;
}

/* Repeats every chart layer once per exposed item. */
inline std::vector<std::shared_ptr<Layer>> expand_chart_cue_columns(
    const std::vector<std::shared_ptr<Layer>> &layers)
{
    std::vector<std::shared_ptr<Layer>> columns;
    columns.reserve(layers.size());
    for (const auto &layer : layers) {
        if (!layer || layer->type != LayerType::Chart) {
            columns.push_back(layer);
            continue;
        }
        const std::size_t count = chart_cue_slots(*layer).size();
        for (std::size_t i = 0; i < count; ++i)
            columns.push_back(layer);
    }
    return columns;
}

inline std::vector<std::shared_ptr<Layer>> order_exposed_text_layers_unexpanded(
    const std::vector<std::shared_ptr<Layer>> &exposed,
    const std::vector<std::string> &column_order)
{
    if (column_order.empty())
        return exposed;

    std::vector<std::shared_ptr<Layer>> ordered;
    ordered.reserve(exposed.size());
    for (const auto &column_id : column_order) {
        const std::string layer_id = cue_column_layer_id(column_id);
        const auto it = std::find_if(
            exposed.begin(), exposed.end(),
            [&](const std::shared_ptr<Layer> &layer) {
                return layer && layer->id == layer_id;
            });
        if (it != exposed.end() &&
            std::find(ordered.begin(), ordered.end(), *it) == ordered.end())
            ordered.push_back(*it);
    }
    for (const auto &layer : exposed) {
        if (!layer)
            continue;
        const auto it = std::find_if(
            ordered.begin(), ordered.end(),
            [&](const std::shared_ptr<Layer> &ordered_layer) {
                return ordered_layer && ordered_layer->id == layer->id;
            });
        if (it == ordered.end())
            ordered.push_back(layer);
    }
    return ordered;
}

inline std::vector<std::shared_ptr<Layer>> order_exposed_text_layers(
    const std::vector<std::shared_ptr<Layer>> &exposed,
    const std::vector<std::string> &column_order)
{
    return expand_chart_cue_columns(
        order_exposed_text_layers_unexpanded(exposed, column_order));
}

inline std::vector<std::shared_ptr<Layer>> exposed_text_layers(
    const Title &title)
{
    std::vector<std::shared_ptr<Layer>> exposed;
    for (const auto &layer : title.layers) {
        if (is_exposed_cue_layer(layer))
            exposed.push_back(layer);
    }
    return order_exposed_text_layers(exposed, title.live_text_column_order);
}

inline std::vector<std::shared_ptr<Layer>> exposed_text_layers(
    const std::shared_ptr<Title> &title)
{
    return title ? exposed_text_layers(*title)
                 : std::vector<std::shared_ptr<Layer>>{};
}

inline std::string live_cue_layer_value(
    const std::shared_ptr<Layer> &layer)
{
    if (!layer)
        return {};
    if (layer->type == LayerType::Image)
        return layer->image_path;
    if (layer->type == LayerType::Chart)
        return chart_cue_value(*layer);
    return layer->expose_text ? layer->text_content : std::string{};
}

inline std::string live_cue_column_value(
    const std::vector<std::shared_ptr<Layer>> &exposed, std::size_t column)
{
    if (column >= exposed.size() || !exposed[column])
        return {};
    const CueSlot slot = cue_slot_at(exposed, column);
    if (slot.valid())
        return chart_slot_value(*exposed[column], slot);
    return live_cue_layer_value(exposed[column]);
}

/* Splits a pre-slot chart cell ("a | 3 | #FF0000" per exposed value, one value
 * per line) into the cell of one slot. */
inline std::string legacy_chart_cell_slot_value(const Layer &layer,
                                                const std::string &legacy,
                                                const CueSlot &slot)
{
    Layer copy;
    copy.type = LayerType::Chart;
    copy.chart_values = layer.chart_values;
    copy.chart_series = layer.chart_series;
    copy.chart_data_mode = layer.chart_data_mode;
    apply_chart_cue_value(copy, legacy);
    return chart_slot_value(copy, slot);
}

inline void normalize_live_text_rows(
    const std::shared_ptr<Title> &title,
    const std::vector<std::shared_ptr<Layer>> &exposed)
{
    if (!title || exposed.empty())
        return;

    std::vector<std::string> new_order;
    new_order.reserve(exposed.size());
    for (std::size_t col = 0; col < exposed.size(); ++col)
        new_order.push_back(cue_column_id(exposed, col));

    const std::vector<std::string> old_order = title->live_text_column_order;
    if (!old_order.empty() && old_order != new_order) {
        for (auto &row : title->live_text_rows) {
            std::vector<std::string> remapped;
            remapped.reserve(exposed.size());
            for (std::size_t new_col = 0; new_col < new_order.size(); ++new_col) {
                const auto it = std::find(old_order.begin(), old_order.end(),
                                          new_order[new_col]);
                if (it != old_order.end()) {
                    const std::size_t old_col = static_cast<std::size_t>(
                        std::distance(old_order.begin(), it));
                    remapped.push_back(old_col < row.size()
                        ? row[old_col]
                        : live_cue_column_value(exposed, new_col));
                } else {
                    /* Charts used to keep every exposed item in one cell. */
                    const CueSlot slot = cue_slot_at(exposed, new_col);
                    const auto legacy = slot.valid() && exposed[new_col]
                        ? std::find(old_order.begin(), old_order.end(),
                                    exposed[new_col]->id)
                        : old_order.end();
                    if (legacy != old_order.end()) {
                        const std::size_t old_col = static_cast<std::size_t>(
                            std::distance(old_order.begin(), legacy));
                        remapped.push_back(old_col < row.size()
                            ? legacy_chart_cell_slot_value(
                                  *exposed[new_col], row[old_col], slot)
                            : live_cue_column_value(exposed, new_col));
                    } else {
                        remapped.push_back(live_cue_column_value(exposed, new_col));
                    }
                }
            }
            row = std::move(remapped);
        }
    }
    title->live_text_column_order = std::move(new_order);

    if (title->live_text_rows.empty()) {
        std::vector<std::string> row;
        row.reserve(exposed.size());
        for (std::size_t col = 0; col < exposed.size(); ++col)
            row.push_back(live_cue_column_value(exposed, col));
        title->live_text_rows.push_back(std::move(row));
    }
    for (auto &row : title->live_text_rows) {
        const std::size_t old_size = row.size();
        row.resize(exposed.size());
        for (std::size_t i = old_size; i < exposed.size(); ++i)
            row[i] = live_cue_column_value(exposed, i);
    }
    for (std::size_t col = 0; col < exposed.size(); ++col) {
        if (!exposed[col] || !exposed[col]->exposed_single_value ||
            title->live_text_rows.empty())
            continue;
        const std::string shared_value =
            col < title->live_text_rows.front().size()
                ? title->live_text_rows.front()[col]
                : live_cue_column_value(exposed, col);
        for (auto &row : title->live_text_rows) {
            if (col < row.size())
                row[col] = shared_value;
        }
    }
    ensure_live_text_row_ids(*title);
    prune_live_text_cue_style_overrides(*title);

    /* new_order has already been moved into live_text_column_order above.
     * Never validate bindings against the moved-from local vector: on the
     * common STL implementations it is empty, which deleted every generated
     * table-cell binding immediately before the dock rebuilt its widgets. */
    title->live_text_external_bindings.erase(
        std::remove_if(title->live_text_external_bindings.begin(),
                       title->live_text_external_bindings.end(),
            [&title](const LiveTextExternalBinding &cell) {
                const bool row_exists = std::find(title->live_text_row_ids.begin(),
                                                  title->live_text_row_ids.end(),
                                                  cell.row_id) != title->live_text_row_ids.end();
                const bool layer_exists = std::find(
                    title->live_text_column_order.begin(),
                    title->live_text_column_order.end(),
                    cell.layer_id) != title->live_text_column_order.end();
                return !row_exists || !layer_exists;
            }),
        title->live_text_external_bindings.end());
}

} // namespace fxm::live_text
