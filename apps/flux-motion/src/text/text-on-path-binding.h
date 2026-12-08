#pragma once

#include "layer-model.h"

#include <string>

/* Attach a text-like layer to a Path layer and detach it again. Binding makes
 * the text box cover exactly the path's box. When reparenting is possible the
 * text layer takes over the path's transform and parent, and the path becomes
 * the text layer's hidden child, so the text layer is the one the user moves.
 * Everything changed on both layers is stored on the text layer and put back
 * by text_on_path_unbind(). */

/* True when `ancestor_id` is `layer` itself or one of its transform parents. */
inline bool text_on_path_in_parent_chain(const Title &title, const Layer &layer,
                                         const std::string &ancestor_id)
{
    const Layer *cursor = &layer;
    for (int depth = 0; cursor && depth < 256; ++depth) {
        if (cursor->id == ancestor_id)
            return true;
        if (cursor->transform_parent_id.empty())
            return false;
        const Layer *next = nullptr;
        for (const auto &candidate : title.layers)
            if (candidate && candidate->id == cursor->transform_parent_id) {
                next = candidate.get();
                break;
            }
        cursor = next;
    }
    return false;
}

inline void text_on_path_bind(Layer &text, Layer &path, bool reparent)
{
    if (!text.text_path_restore.valid) {
        TextPathRestoreState &r = text.text_path_restore;
        r.position = text.position;
        r.scale = text.scale;
        r.size = text.size;
        r.origin_prop = text.origin_prop;
        r.rotation = text.rotation;
        r.origin_x = text.origin_x;
        r.origin_y = text.origin_y;
        r.rect_width = text.rect_width;
        r.rect_height = text.rect_height;
        r.text_box_width_to_text = text.text_box_width_to_text;
        r.text_box_height_to_text = text.text_box_height_to_text;
        r.transform_parent_id = text.transform_parent_id;
        r.parent_bind_enabled = text.parent_bind_enabled;
        r.parent_bind_matrix = text.parent_bind_matrix;
        r.valid = true;
    }

    text.text_path_layer_id = path.id;
    text.text_box_width_to_text = false;
    text.text_box_height_to_text = false;

    /* Same box and origin as the path: the text box is the path's area. */
    const Vec2Value path_size = path.size.static_value;
    text.size.keyframes.clear();
    text.size.static_value = path_size;
    text.rect_width = path.rect_width;
    text.rect_height = path.rect_height;
    text.origin_x = path.origin_x;
    text.origin_y = path.origin_y;
    text.origin_prop.keyframes.clear();
    text.origin_prop.static_value = path.origin_prop.static_value;

    if (reparent && !text.text_path_restore.path_side.valid) {
        auto &side = text.text_path_restore.path_side;
        side.valid = true;
        side.visible = path.visible;
        side.position = path.position;
        side.scale = path.scale;
        side.rotation = path.rotation;
        side.transform_parent_id = path.transform_parent_id;
        side.parent_bind_enabled = path.parent_bind_enabled;
        side.parent_bind_matrix = path.parent_bind_matrix;

        /* The text layer takes the path's place in the transform hierarchy. */
        text.position = path.position;
        text.scale = path.scale;
        text.rotation = path.rotation;
        text.transform_parent_id = path.transform_parent_id;
        text.parent_bind_enabled = path.parent_bind_enabled;
        text.parent_bind_matrix = path.parent_bind_matrix;

        /* The path rides on the text layer, invisible. */
        path.position.keyframes.clear();
        path.position.static_value = Vec2Value{};
        path.scale.keyframes.clear();
        path.scale.static_value = Vec2Value{1.0, 1.0, 1.0};
        path.rotation.keyframes.clear();
        path.rotation.static_value = 0.0;
        path.transform_parent_id = text.id;
        path.parent_bind_enabled = false;
        path.visible = false;
    }
}

/* `path` may be null when the path layer no longer exists. */
inline void text_on_path_unbind(Layer &text, Layer *path)
{
    text.text_path_layer_id.clear();
    TextPathRestoreState &r = text.text_path_restore;
    if (!r.valid)
        return;
    if (r.path_side.valid && path) {
        path->position = r.path_side.position;
        path->scale = r.path_side.scale;
        path->rotation = r.path_side.rotation;
        path->transform_parent_id = r.path_side.transform_parent_id;
        path->parent_bind_enabled = r.path_side.parent_bind_enabled;
        path->parent_bind_matrix = r.path_side.parent_bind_matrix;
        path->visible = r.path_side.visible;
    }
    text.position = r.position;
    text.scale = r.scale;
    text.size = r.size;
    text.origin_prop = r.origin_prop;
    text.rotation = r.rotation;
    text.origin_x = r.origin_x;
    text.origin_y = r.origin_y;
    text.rect_width = r.rect_width;
    text.rect_height = r.rect_height;
    text.text_box_width_to_text = r.text_box_width_to_text;
    text.text_box_height_to_text = r.text_box_height_to_text;
    text.transform_parent_id = r.transform_parent_id;
    text.parent_bind_enabled = r.parent_bind_enabled;
    text.parent_bind_matrix = r.parent_bind_matrix;
    r = TextPathRestoreState{};
}
