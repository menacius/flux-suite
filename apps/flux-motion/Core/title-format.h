#pragma once

#include "title-data.h"

#include <algorithm>
#include <cmath>
#include <utility>

/* The portrait design of a graphic (Title::portrait_layers): what renderers
 * and the editor do to work on it as an ordinary Title. */
namespace fxm::title_format {

inline bool has_portrait(const Title &title)
{
    return title.portrait_width > 0 && title.portrait_height > 0;
}

/* Exchanges the two designs. */
inline void swap_designs(Title &title)
{
    title.layers.swap(title.portrait_layers);
    std::swap(title.width, title.portrait_width);
    std::swap(title.height, title.portrait_height);
    title.portrait_active = !title.portrait_active;
}

/* The same document as the store and files have it: landscape in `layers`. */
inline void make_canonical(Title &title)
{
    if (title.portrait_active)
        swap_designs(title);
}

/* Turns a private copy of a title into its portrait design alone; false,
 * leaving it as it is, for a title without one. */
inline bool project_portrait(Title &title)
{
    make_canonical(title);
    if (!has_portrait(title))
        return false;
    swap_designs(title);
    title.portrait_layers.clear();
    title.portrait_width = title.portrait_height = 0;
    title.portrait_active = false;
    return true;
}

/* A first portrait design: the landscape one, the sides exchanged, made to fit
 * the width and centred. Layer ids stay, so the cue columns are the same. */
inline void create_portrait(Title &title)
{
    make_canonical(title);
    if (has_portrait(title) || title.width <= 0 || title.height <= 0)
        return;
    title.portrait_width = std::min(title.width, title.height);
    title.portrait_height = std::max(title.width, title.height);
    const double scale = std::min(double(title.portrait_width) / title.width,
                                  double(title.portrait_height) / title.height);
    const double fromX = title.width * 0.5, fromY = title.height * 0.5;
    const double toX = title.portrait_width * 0.5, toY = title.portrait_height * 0.5;
    title.portrait_layers.clear();
    title.portrait_layers.reserve(title.layers.size());
    for (const auto &source : title.layers) {
        if (!source)
            continue;
        auto layer = std::make_shared<Layer>(*source);
        /* Children move and scale with their parent. */
        if (layer->parent_id.empty() && layer->transform_parent_id.empty()) {
            const auto place = [&](auto &value) {
                value.x = toX + (value.x - fromX) * scale;
                value.y = toY + (value.y - fromY) * scale;
            };
            place(layer->position.static_value);
            for (auto &key : layer->position.keyframes) {
                place(key.value);
                key.incoming_tangent.x *= scale;
                key.incoming_tangent.y *= scale;
                key.outgoing_tangent.x *= scale;
                key.outgoing_tangent.y *= scale;
            }
            layer->scale.static_value.x *= scale;
            layer->scale.static_value.y *= scale;
            for (auto &key : layer->scale.keyframes) {
                key.value.x *= scale;
                key.value.y *= scale;
            }
        }
        title.portrait_layers.push_back(std::move(layer));
    }
}

/* Text layers of the two designs are linked: a linked pair has one id, and
 * with it one column of cues, and one name. */
inline bool is_text_layer(const Layer &layer)
{
    return layer.type == LayerType::Text || layer.type == LayerType::Ticker || layer.type == LayerType::Clock;
}

inline std::shared_ptr<Layer> find_by_id(const std::vector<std::shared_ptr<Layer>> &layers, const std::string &id)
{
    for (const auto &layer : layers)
        if (layer && layer->id == id)
            return layer;
    return nullptr;
}

/* Gives a layer of the design another id, with what names it there. */
inline void change_layer_id(std::vector<std::shared_ptr<Layer>> &design, const std::string from, const std::string &to)
{
    for (const auto &layer : design) {
        if (!layer)
            continue;
        for (std::string *id : {&layer->id, &layer->parent_id, &layer->transform_parent_id,
                                &layer->text_path_restore.transform_parent_id, &layer->text_path_restore.path_side.transform_parent_id, &layer->mask_source_id,
                                &layer->text_path_layer_id, &layer->linked_media_layer_id, &layer->asset_owner_id})
            if (*id == from)
                *id = to;
    }
}

/* Links a text layer of the edited design, which has no counterpart, to one
 * of the other design that has none either and bears its name. The id of the
 * 16:9 layer is the one kept. False when there is none. */
inline bool link_by_name(Title &title, const std::shared_ptr<Layer> &layer)
{
    if (!layer || !is_text_layer(*layer) || find_by_id(title.portrait_layers, layer->id))
        return false;
    for (const auto &other : title.portrait_layers) {
        if (!other || other->type != layer->type || other->name != layer->name || find_by_id(title.layers, other->id))
            continue;
        if (title.portrait_active)
            change_layer_id(title.layers, layer->id, other->id);
        else
            change_layer_id(title.portrait_layers, other->id, layer->id);
        return true;
    }
    return false;
}

/* The counterpart, in the other design, of a text layer added to the edited
 * one: the same text and name, at the same place of the frame, made smaller
 * only where it would not fit across it. */
inline void add_counterpart(Title &title, const Layer &layer)
{
    if (!has_portrait(title) || title.width <= 0 || title.height <= 0)
        return;
    auto copy = std::make_shared<Layer>(layer);
    if (!copy->parent_id.empty() && !find_by_id(title.portrait_layers, copy->parent_id))
        copy->parent_id.clear();
    if (!copy->transform_parent_id.empty() && !find_by_id(title.portrait_layers, copy->transform_parent_id)) {
        copy->transform_parent_id.clear();
        copy->parent_bind_enabled = false;
    }
    if (copy->parent_id.empty() && copy->transform_parent_id.empty()) {
        const double sx = double(title.portrait_width) / title.width;
        const double sy = double(title.portrait_height) / title.height;
        const double wide = copy->rect_width * std::abs(copy->scale.static_value.x);
        const double fit = wide > title.portrait_width ? title.portrait_width / wide : 1.0;
        const auto place = [&](auto &value) {
            value.x *= sx;
            value.y *= sy;
        };
        place(copy->position.static_value);
        for (auto &key : copy->position.keyframes) {
            place(key.value);
            place(key.incoming_tangent);
            place(key.outgoing_tangent);
        }
        copy->scale.static_value.x *= fit;
        copy->scale.static_value.y *= fit;
        for (auto &key : copy->scale.keyframes) {
            key.value.x *= fit;
            key.value.y *= fit;
        }
    }
    title.portrait_layers.push_back(std::move(copy));
}

inline void remove_portrait(Title &title)
{
    make_canonical(title);
    title.portrait_layers.clear();
    title.portrait_width = title.portrait_height = 0;
}

} // namespace fxm::title_format
