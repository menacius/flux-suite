/* The object style library that ships with the editor. Included by
 * style-presets.cpp.
 *
 * Like the built-in gradients, these live in code only and are never written to
 * the user's styles.json. Sizes are in pixels and suit an object a few hundred
 * pixels across. Colours are AARRGGBB.
 *
 * The 3D styles carry no effects: a planar effect such as Drop Shadow renders a
 * solid as a flat card. */

void setObjectGradient(Layer &layer, std::initializer_list<uint32_t> colors, float angle)
{
    const std::vector<uint32_t> list(colors);
    layer.fill_type = 1;
    layer.gradient_type = 0;
    layer.gradient_angle = angle;
    layer.gradient_start_color = list.front();
    layer.gradient_end_color = list.back();
    layer.gradient_start_opacity = float(list.front() >> 24) / 255.0f;
    layer.gradient_end_opacity = float(list.back() >> 24) / 255.0f;
    layer.fill_color = list.front();
    layer.gradient_stops.clear();
    for (size_t index = 1; index + 1 < list.size(); ++index) {
        GradientStop stop;
        stop.color = list[index];
        stop.position = float(index) / float(list.size() - 1);
        stop.opacity = float(list[index] >> 24) / 255.0f;
        layer.gradient_stops.push_back(stop);
    }
}

void setObjectStroke(Layer &layer, uint32_t color, float width, int alignment = 0)
{
    layer.outline_enabled = true;
    layer.stroke_fill_type = 1;
    layer.stroke_color = color;
    layer.stroke_width = width;
    layer.outline_alignment = alignment;
    /* An inner stroke lies under the fill unless it is drawn on top. */
    layer.outline_on_front = alignment != 0;
}

void addObjectEffect(Layer &layer, LayerEffectType type, uint32_t color, float opacity,
                     float size, float distance = 0.0f, float angle = 135.0f,
                     float spread = 0.0f)
{
    LayerEffect effect = ::fxm::effects::make_default_layer_effect(type);
    effect.effect_color = color;
    effect.color_a.static_value = (color >> 24) & 0xFF;
    effect.color_r.static_value = (color >> 16) & 0xFF;
    effect.color_g.static_value = (color >> 8) & 0xFF;
    effect.color_b.static_value = color & 0xFF;
    effect.effect_opacity = opacity;
    effect.opacity_prop.static_value = opacity;
    effect.effect_size = size;
    effect.size_prop.static_value = size;
    effect.effect_distance = distance;
    effect.distance_prop.static_value = distance;
    effect.effect_angle = angle;
    effect.angle_prop.static_value = angle;
    effect.effect_spread = spread;
    effect.spread_prop.static_value = spread;
    layer.effects.push_back(std::move(effect));
}

struct ObjectMaterial {
    double specular, metallic, roughness;
};

void setObjectSolid(Layer &layer, const ObjectMaterial &material, double depth,
                    double bevel, double curvature = 100.0)
{
    layer.material_accepts_lights = true;
    layer.material_specular.static_value = material.specular;
    layer.material_metallic.static_value = material.metallic;
    layer.material_roughness.static_value = material.roughness;
    layer.geometry_extrusion_enabled = true;
    layer.geometry_extrusion_depth.static_value = depth;
    layer.geometry_bevel_enabled = bevel > 0.0;
    layer.geometry_bevel_depth.static_value = bevel;
    layer.geometry_bevel_segments = 10;
    layer.geometry_bevel_curvature = curvature;
}

struct BuiltInObjectStyle {
    bool three_d;
    const char *name;
    void (*build)(Layer &);
};

/* PBR materials. Dielectrics keep the standard 4% reflectance (specular 0.5)
 * and vary only in roughness. Metals are fully metallic: their fill colour is
 * the reflectance colour, so they read correctly only with an environment or
 * ambient light to reflect. */
constexpr ObjectMaterial kMatte{0.5, 0.0, 0.85};
constexpr ObjectMaterial kRubber{0.5, 0.0, 0.7};
constexpr ObjectMaterial kPlastic{0.5, 0.0, 0.4};
constexpr ObjectMaterial kGloss{0.5, 0.0, 0.15};
constexpr ObjectMaterial kGem{0.95, 0.0, 0.05};
constexpr ObjectMaterial metal(double roughness) { return {0.5, 1.0, roughness}; }

/* Measured base reflectance of common metals, in sRGB. */
constexpr uint32_t kGoldBase = 0xFFFFE29B;
constexpr uint32_t kSilverBase = 0xFFFCFAF5;
constexpr uint32_t kCopperBase = 0xFFFAD1C2;
constexpr uint32_t kChromeBase = 0xFFC4C5C5;

const BuiltInObjectStyle kBuiltInObjectStyles[] = {
    {false, "Clean White", [](Layer &l) {
        l.fill_color = 0xFFFFFFFF;
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF000000, 0.35f, 28.0f, 14.0f);
    }},
    {false, "Soft Card", [](Layer &l) {
        setObjectGradient(l, {0xFFFFFFFF, 0xFFE4E8F0}, 90.0f);
        setObjectStroke(l, 0xFFFFFFFF, 4.0f, 2);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF101828, 0.4f, 56.0f, 24.0f);
    }},
    {false, "Ink Outline", [](Layer &l) {
        l.fill_color = 0xFF14161A;
        setObjectStroke(l, 0xFFFFFFFF, 12.0f, 2);
    }},
    {false, "Ghost Line", [](Layer &l) {
        l.fill_color = 0x00FFFFFF;
        setObjectStroke(l, 0xFFFFFFFF, 10.0f, 2);
    }},
    {false, "Bold Sticker", [](Layer &l) {
        l.fill_color = 0xFFFFC93C;
        setObjectStroke(l, 0xFFFFFFFF, 22.0f);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF000000, 0.45f, 18.0f, 18.0f);
    }},
    {false, "Neon Cyan", [](Layer &l) {
        l.fill_color = 0xFF07141C;
        setObjectStroke(l, 0xFF35F2FF, 10.0f, 1);
        addObjectEffect(l, LayerEffectType::Glow, 0xFF00D8FF, 0.9f, 36.0f);
    }},
    {false, "Neon Magenta", [](Layer &l) {
        l.fill_color = 0xFF1A0716;
        setObjectStroke(l, 0xFFFF4FD8, 10.0f, 1);
        addObjectEffect(l, LayerEffectType::Glow, 0xFFFF1FC4, 0.9f, 36.0f);
    }},
    {false, "Broadcast Blue", [](Layer &l) {
        setObjectGradient(l, {0xFF2F7BFF, 0xFF0B1F3A}, 90.0f);
        setObjectStroke(l, 0xFFBFD2EE, 5.0f, 2);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF000000, 0.4f, 24.0f, 12.0f);
    }},
    {false, "Breaking Red", [](Layer &l) {
        setObjectGradient(l, {0xFFFF4D5A, 0xFFD7142A, 0xFF7A0715}, 90.0f);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF3A0008, 0.55f, 24.0f, 14.0f);
    }},
    {false, "Sunset Pop", [](Layer &l) {
        setObjectGradient(l, {0xFFFF9A3C, 0xFFFF3D77, 0xFF7B2FF7}, 55.0f);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF3B0F5C, 0.5f, 40.0f, 20.0f);
    }},
    {false, "Gold Foil", [](Layer &l) {
        setObjectGradient(l, {0xFF8A5A12, 0xFFFFE9A3, 0xFFC9932E, 0xFFFFF4C8, 0xFF8A5A12}, 35.0f);
        setObjectStroke(l, 0xFF6E470C, 6.0f, 2);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF000000, 0.4f, 20.0f, 10.0f);
    }},
    {false, "Silver Sheen", [](Layer &l) {
        setObjectGradient(l, {0xFF7D8590, 0xFFFFFFFF, 0xFFA7AFBA, 0xFFE9EDF2, 0xFF6B7280}, 35.0f);
        setObjectStroke(l, 0xFF565D68, 5.0f, 2);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF000000, 0.4f, 20.0f, 10.0f);
    }},
    {false, "Frosted Glass", [](Layer &l) {
        setObjectGradient(l, {0x80FFFFFF, 0x26FFFFFF}, 60.0f);
        setObjectStroke(l, 0xB3FFFFFF, 4.0f, 2);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF000000, 0.25f, 36.0f, 16.0f);
    }},
    {false, "Offset Pop", [](Layer &l) {
        l.fill_color = 0xFF2EE6B6;
        setObjectStroke(l, 0xFF14161A, 8.0f, 2);
        addObjectEffect(l, LayerEffectType::DropShadow, 0xFF6C4CFF, 1.0f, 0.0f, 34.0f);
        l.effects.back().blend_mode = EffectBlendMode::Normal;
    }},
    {false, "Warm Halo", [](Layer &l) {
        l.fill_color = 0xFFFFF4DC;
        addObjectEffect(l, LayerEffectType::Glow, 0xFFFFA53D, 0.9f, 48.0f);
    }},
    {false, "Pressed Slate", [](Layer &l) {
        setObjectGradient(l, {0xFF3C424B, 0xFF262A31}, 90.0f);
        addObjectEffect(l, LayerEffectType::InnerShadow, 0xFF000000, 0.75f, 26.0f, 14.0f, 315.0f);
        setObjectStroke(l, 0xFF5B6370, 4.0f, 2);
    }},

    {true, "Matte White", [](Layer &l) {
        l.fill_color = 0xFFEDEBE6;
        setObjectSolid(l, kMatte, 70.0, 10.0);
    }},
    {true, "Soft Clay", [](Layer &l) {
        l.fill_color = 0xFFF2A488;
        setObjectSolid(l, kMatte, 80.0, 34.0);
    }},
    {true, "Rubber Black", [](Layer &l) {
        l.fill_color = 0xFF25272B;
        setObjectSolid(l, kRubber, 70.0, 20.0);
    }},
    {true, "Gloss Red", [](Layer &l) {
        l.fill_color = 0xFFE3202F;
        setObjectSolid(l, kGloss, 70.0, 22.0);
    }},
    {true, "Gloss Blue", [](Layer &l) {
        l.fill_color = 0xFF1D6BFF;
        setObjectSolid(l, kGloss, 70.0, 22.0);
    }},
    {true, "Candy Gradient", [](Layer &l) {
        setObjectGradient(l, {0xFFFF8AC6, 0xFF9B5CFF, 0xFF38B6E8}, 55.0f);
        setObjectSolid(l, kGloss, 80.0, 36.0);
    }},
    {true, "Studio Plastic", [](Layer &l) {
        setObjectGradient(l, {0xFF2EE6B6, 0xFF0E7C8F}, 90.0f);
        setObjectSolid(l, kPlastic, 70.0, 14.0);
    }},
    {true, "Polished Gold", [](Layer &l) {
        l.fill_color = kGoldBase;
        setObjectSolid(l, metal(0.22), 60.0, 20.0);
    }},
    {true, "Brushed Silver", [](Layer &l) {
        l.fill_color = kSilverBase;
        setObjectSolid(l, metal(0.45), 60.0, 16.0);
    }},
    {true, "Copper", [](Layer &l) {
        l.fill_color = kCopperBase;
        setObjectSolid(l, metal(0.3), 60.0, 20.0);
    }},
    {true, "Chrome", [](Layer &l) {
        l.fill_color = kChromeBase;
        setObjectSolid(l, metal(0.08), 60.0, 26.0);
    }},
    {true, "Gold Coin", [](Layer &l) {
        l.fill_color = kGoldBase;
        setObjectStroke(l, kGoldBase, 14.0f);
        setObjectSolid(l, metal(0.35), 45.0, 12.0, 0.0);
    }},
    {true, "Cut Stone", [](Layer &l) {
        l.fill_color = 0xFF8E939B;
        setObjectSolid(l, kMatte, 60.0, 40.0, 0.0);
        l.geometry_bevel_chisel = true;
        l.material_shade_type = 2;
    }},
    {true, "Faceted Gem", [](Layer &l) {
        setObjectGradient(l, {0xFF7CF5FF, 0xFF1D6BFF}, 60.0f);
        setObjectSolid(l, kGem, 60.0, 56.0, 100.0);
        l.geometry_bevel_segments = 3;
        l.geometry_facet_angle = 30.0;
        l.material_shade_type = 2;
    }},
    {true, "Neon Core", [](Layer &l) {
        l.fill_color = 0xFF0B2730;
        setObjectSolid(l, kPlastic, 60.0, 14.0);
        setObjectStroke(l, 0xFF35F2FF, 14.0f);
        l.material_emissive_color = 0xFF00D8FF;
        l.material_emissive_intensity.static_value = 0.35;
    }},
    {true, "Deep Block", [](Layer &l) {
        setObjectGradient(l, {0xFFFFB03A, 0xFFF1502F}, 90.0f);
        setObjectSolid(l, kPlastic, 180.0, 6.0);
    }},
};

QList<StylePreset> builtInObjectPresets()
{
    /* Every library instance appends these, so they are serialized once. */
    static const QList<StylePreset> presets = [] {
        QList<StylePreset> list;
        for (const BuiltInObjectStyle &entry : kBuiltInObjectStyles) {
            Layer layer;
            layer.type = LayerType::Shape;
            entry.build(layer);
            StylePreset preset;
            preset.name = QString::fromLatin1(entry.name);
            preset.category = entry.three_d ? QStringLiteral("3D") : QStringLiteral("2D");
            preset.kind = StylePresetKind::Object;
            preset.id = QStringLiteral("builtin:object:%1/%2")
                            .arg(preset.category, preset.name).toLower();
            preset.payload[QStringLiteral("style")] = QJsonDocument::fromJson(
                QByteArray::fromStdString(serialize_layer_object_style_json(layer, 0.0))).object();
            preset.payload[QStringLiteral("threeD")] = entry.three_d;
            list.append(preset);
        }
        return list;
    }();
    return presets;
}
