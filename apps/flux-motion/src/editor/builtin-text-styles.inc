/* The text style library that ships with the editor. Included by
 * style-presets.cpp after the object styles, whose fill and stroke helpers it
 * shares.
 *
 * Like the other built-ins, these live in code only. They set typeface, size,
 * fill and stroke, and leave alignment, paragraph and box settings of the layer
 * alone. Colours are AARRGGBB. */

void setStyleFont(Layer &layer, const char *family, const char *style, int size,
                  float tracking = 0.0f, int text_case = 0)
{
    layer.font_family = family;
    layer.font_style = style;
    layer.font_size = size;
    const QString name = QString::fromLatin1(style);
    layer.font_bold = name.contains(QStringLiteral("Bold"));
    layer.font_italic = name.contains(QStringLiteral("Italic"));
    layer.char_tracking = tracking;
    layer.text_style = text_case; /* 1 all caps, 2 small caps */
}

void setStyleColor(Layer &layer, uint32_t argb)
{
    layer.fill_type = 0;
    layer.text_color = argb;
}

/* Horizontal by default: across a line of text a vertical ramp hardly shows. */
void setStyleGradient(Layer &layer, std::initializer_list<uint32_t> colors, float angle = 0.0f)
{
    setObjectGradient(layer, colors, angle);
    layer.text_color = layer.gradient_start_color;
}

struct BuiltInTextStyle {
    const char *category;
    const char *name;
    void (*build)(Layer &);
};

const BuiltInTextStyle kBuiltInTextStyles[] = {
    {"Broadcast", "Headline White", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Bold", 84);
        setStyleColor(l, 0xFFFFFFFF);
    }},
    {"Broadcast", "Breaking Caps", [](Layer &l) {
        setStyleFont(l, "Arial", "Bold Italic", 80, 1.0f, 1);
        setStyleColor(l, 0xFFFFFFFF);
        setObjectStroke(l, 0xFFD7142A, 6.0f);
    }},
    {"Broadcast", "Ticker Condensed", [](Layer &l) {
        setStyleFont(l, "Bahnschrift", "SemiBold Condensed", 48, 1.0f);
        setStyleColor(l, 0xFFF4F7FB);
    }},
    {"Broadcast", "Name Strap", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Semibold", 56);
        setStyleColor(l, 0xFFFFFFFF);
    }},
    {"Broadcast", "Role Line", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Regular", 32, 4.0f, 1);
        setStyleColor(l, 0xFF2EE6E6);
    }},
    {"Broadcast", "Scoreboard", [](Layer &l) {
        setStyleFont(l, "Bahnschrift", "Bold", 96);
        setStyleColor(l, 0xFFFFD23F);
        setObjectStroke(l, 0xFF10131A, 5.0f);
    }},
    {"Broadcast", "Live Tag", [](Layer &l) {
        setStyleFont(l, "Arial", "Bold", 40, 3.0f, 1);
        setStyleColor(l, 0xFFFF3B4D);
    }},
    {"Broadcast", "Clean Subtitle", [](Layer &l) {
        setStyleFont(l, "Arial", "Regular", 46);
        setStyleColor(l, 0xFFFFFFFF);
        setObjectStroke(l, 0xFF000000, 4.0f);
    }},

    {"Editorial", "Serif Headline", [](Layer &l) {
        setStyleFont(l, "Georgia", "Bold", 76);
        setStyleColor(l, 0xFFFFFFFF);
    }},
    {"Editorial", "Quote Italic", [](Layer &l) {
        setStyleFont(l, "Georgia", "Italic", 60);
        setStyleColor(l, 0xFFF3E9D8);
    }},
    {"Editorial", "Kicker", [](Layer &l) {
        setStyleFont(l, "Trebuchet MS", "Bold", 30, 6.0f, 1);
        setStyleColor(l, 0xFFE8B04B);
    }},
    {"Editorial", "Magazine Caps", [](Layer &l) {
        setStyleFont(l, "Palatino Linotype", "Regular", 68, 5.0f, 2);
        setStyleColor(l, 0xFFFFFFFF);
    }},
    {"Editorial", "Body Copy", [](Layer &l) {
        setStyleFont(l, "Cambria", "Regular", 36);
        setStyleColor(l, 0xFFE6E8EC);
    }},
    {"Editorial", "Accent Italic", [](Layer &l) {
        setStyleFont(l, "Cambria", "Bold Italic", 58);
        setStyleColor(l, 0xFF38C6D9);
    }},

    {"Display", "Gold Title", [](Layer &l) {
        setStyleFont(l, "Georgia", "Bold", 110, 2.0f, 1);
        setStyleGradient(l, {0xFFFFF4C8, 0xFFE8B84A, 0xFF9A6614, 0xFFFFE29A});
        setObjectStroke(l, 0xFF4A3006, 3.0f);
    }},
    {"Display", "Chrome Title", [](Layer &l) {
        setStyleFont(l, "Arial", "Bold Italic", 110, 0.0f, 1);
        setStyleGradient(l, {0xFFFFFFFF, 0xFFA7B4C6, 0xFF45536B, 0xFFE9EDF2});
        setObjectStroke(l, 0xFF101828, 4.0f);
    }},
    {"Display", "Sunset Impact", [](Layer &l) {
        setStyleFont(l, "Impact", "Regular", 120, 2.0f, 1);
        setStyleGradient(l, {0xFFFFD23F, 0xFFFF6B4A, 0xFFC4246E});
    }},
    {"Display", "Ocean Fade", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Black", 104);
        setStyleGradient(l, {0xFF7CF5FF, 0xFF1D6BFF});
    }},
    {"Display", "Neon Cyan", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Bold", 96, 3.0f);
        setStyleColor(l, 0xFFEFFFFF);
        setObjectStroke(l, 0xFF00D8FF, 4.0f);
    }},
    {"Display", "Neon Magenta", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Bold", 96, 3.0f);
        setStyleColor(l, 0xFFFFF0FB);
        setObjectStroke(l, 0xFFFF1FC4, 4.0f);
    }},
    {"Display", "Comic Pop", [](Layer &l) {
        setStyleFont(l, "Impact", "Regular", 110, 2.0f);
        setStyleColor(l, 0xFFFFDD2D);
        setObjectStroke(l, 0xFF17131F, 9.0f);
    }},
    {"Display", "Hollow Caps", [](Layer &l) {
        setStyleFont(l, "Arial", "Bold", 104, 4.0f, 1);
        setStyleColor(l, 0x00FFFFFF);
        setObjectStroke(l, 0xFFFFFFFF, 3.0f);
    }},

    {"Minimal", "Light Wide", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Light", 64, 10.0f, 1);
        setStyleColor(l, 0xFFFFFFFF);
    }},
    {"Minimal", "Modern Sans", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Semibold", 64);
        setStyleColor(l, 0xFFF5F3EF);
    }},
    {"Minimal", "Soft Grey", [](Layer &l) {
        setStyleFont(l, "Candara", "Regular", 52);
        setStyleColor(l, 0xFFB9C0CC);
    }},
    {"Minimal", "Mono Data", [](Layer &l) {
        setStyleFont(l, "Consolas", "Regular", 44, 1.0f);
        setStyleColor(l, 0xFF5EE6C5);
    }},
    {"Minimal", "Small Label", [](Layer &l) {
        setStyleFont(l, "Verdana", "Regular", 24, 3.0f, 1);
        setStyleColor(l, 0xFFC9CED8);
    }},
    {"Minimal", "Dark Ink", [](Layer &l) {
        setStyleFont(l, "Segoe UI", "Bold", 64);
        setStyleColor(l, 0xFF14161A);
        setObjectStroke(l, 0xFFFFFFFF, 3.0f);
    }},
};

QList<StylePreset> builtInTextPresets()
{
    static const QList<StylePreset> presets = [] {
        QList<StylePreset> list;
        for (const BuiltInTextStyle &entry : kBuiltInTextStyles) {
            Layer layer;
            layer.type = LayerType::Text;
            entry.build(layer);
            StylePreset preset = StylePresetLibrary::makeTextPreset(
                layer, QString::fromLatin1(entry.name), QString::fromLatin1(entry.category));
            preset.id = QStringLiteral("builtin:text:%1/%2")
                            .arg(preset.category, preset.name).toLower();
            for (const char *key : {"alignH", "alignV", "leading", "paragraphBefore",
                                    "paragraphAfter", "paragraphLeft", "paragraphRight",
                                    "paragraphFirst", "paragraphHyphenate", "overflowMode",
                                    "fitMinScale", "boxWidthToText", "boxHeightToText",
                                    "maxBoxWidth", "maxBoxHeight", "maxBoxWidthOverridden",
                                    "maxBoxHeightOverridden"})
                preset.payload.remove(QLatin1String(key));
            list.append(preset);
        }
        return list;
    }();
    return presets;
}
