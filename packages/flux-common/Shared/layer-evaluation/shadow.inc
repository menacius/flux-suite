/* Shared by the editor preview (canvas-rendering-helpers.inc) and the
 * runtime renderer (scene-masks-properties.inc).
 * Included inside both translation units; keep it free of includes. */

static bool eval_shadow_enabled(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::DropShadow);
    return effect && eval_effect_enabled(*effect, t);
}

static bool eval_long_shadow_enabled(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::LongShadow);
    return effect && eval_effect_enabled(*effect, t);
}

static double eval_shadow_opacity(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::DropShadow);
    return effect ? std::clamp(effect->opacity_prop.is_animated() ? effect->opacity_prop.evaluate(t) : (double)effect->effect_opacity, 0.0, 1.0) : 0.0;
}

static double eval_shadow_distance(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::DropShadow);
    return effect ? std::max(0.0, effect->distance_prop.is_animated() ? effect->distance_prop.evaluate(t) : (double)effect->effect_distance) : 0.0;
}

static double eval_shadow_angle(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::DropShadow);
    return effect ? (effect->angle_prop.is_animated() ? effect->angle_prop.evaluate(t) : (double)effect->effect_angle) : 0.0;
}

static double eval_shadow_blur(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::DropShadow);
    return effect ? std::max(0.0, effect->size_prop.is_animated() ? effect->size_prop.evaluate(t) : (double)effect->effect_size) : 0.0;
}

static double eval_shadow_spread(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::DropShadow);
    return effect ? std::max(0.0, effect->spread_prop.is_animated() ? effect->spread_prop.evaluate(t) : (double)effect->effect_spread) : 0.0;
}

static uint32_t eval_shadow_color(const Layer &layer, double t)
{
    const auto *effect = find_layer_effect(layer, LayerEffectType::DropShadow);
    return effect ? eval_effect_color(*effect, t) : 0x00000000;
}
