/* Shared by the editor preview (canvas-rendering-helpers.inc) and the
 * runtime renderer (source-runtime.inc).
 * Included inside both translation units; keep it free of includes. */

static double eval_box_width(const Layer &layer, double t)
{
    double width = layer.size.is_animated()
        ? layer.size.evaluate(t).x
        : static_cast<double>(layer.rect_width);
    if (layer.text_box_width_to_text && is_text_box_auto_size_layer(layer))
        width = std::min(natural_text_width(layer, t), std::max(1.0, (double)layer.max_text_box_width));
    return std::max(0.0, width);
}

static double eval_box_height(const Layer &layer, double t)
{
    double height = layer.size.is_animated()
        ? layer.size.evaluate(t).y
        : static_cast<double>(layer.rect_height);
    if (layer.text_box_height_to_text && is_text_box_auto_size_layer(layer)) {
        const double width = eval_box_width(layer, t);
        height = std::min(natural_text_height(layer, width, t), std::max(1.0, (double)layer.max_text_box_height));
    }
    return std::max(0.0, height);
}

static double eval_image_width(const Layer &layer, double t)
{
    const double width = layer.image_size.is_animated()
        ? layer.image_size.evaluate(t).x
        : static_cast<double>(layer.image_width);
    return std::max(0.0, width);
}

static double eval_image_height(const Layer &layer, double t)
{
    const double height = layer.image_size.is_animated()
        ? layer.image_size.evaluate(t).y
        : static_cast<double>(layer.image_height);
    return std::max(0.0, height);
}
