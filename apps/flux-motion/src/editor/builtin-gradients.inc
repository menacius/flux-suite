/* The gradient library that ships with the editor. Included by style-presets.cpp.
 *
 * Built-in gradients live in code only: they are never written to the user's
 * styles.json, so they can be extended or corrected by an update without
 * touching anything the user saved.
 *
 * `stops` is a space separated list of RRGGBB[:position[:opacity]]. Positions
 * left out are spread evenly. Angles: 0 runs left to right, 90 top to bottom. */

enum : int { kLinear = 0, kRadial = 1, kConical = 2 };

struct BuiltInGradient {
    const char *category;
    const char *name;
    int type;
    float angle;
    const char *stops;
};

constexpr BuiltInGradient kBuiltInGradients[] = {
    /* Colour sets that match the template series. */
    {"Broadcast", "Cyan News Bar", kLinear, 0, "00A1B9 0B2530"},
    {"Broadcast", "Orange Alert", kLinear, 0, "F15B24 1B1B1B"},
    {"Broadcast", "Breaking Red", kLinear, 0, "FF2A3D D7142A:0.45 7A0715"},
    {"Broadcast", "Network Navy", kLinear, 90, "16335C 0B1F3A"},
    {"Broadcast", "Anchor Blue", kLinear, 0, "0B1F3A 1E4A86:0.55 0B1F3A"},
    {"Broadcast", "Ice Strap", kLinear, 90, "FFFFFF BFD2EE"},
    {"Broadcast", "Live Badge", kLinear, 90, "FF4D5A B80F22"},
    {"Broadcast", "Sports Green", kLinear, 15, "0E8F4E 05361F"},
    {"Broadcast", "Election Split", kLinear, 0, "1D4ED8 1D4ED8:0.48 DC2626:0.52 DC2626"},

    {"TV Panel", "Studio Night", kLinear, 90, "152036 0A101C"},
    {"TV Panel", "Electric Edge", kLinear, 0, "2F7BFF 152036"},
    {"TV Panel", "Steel Desk", kLinear, 90, "9FB3D1 4B5D7A"},
    {"TV Panel", "Studio Spot", kRadial, 0, "24385F 0A101C"},
    {"TV Panel", "Electric Pulse", kLinear, 0, "0A101C 2F7BFF:0.5 0A101C"},
    {"TV Panel", "Debate Sides", kLinear, 0, "2F7BFF 152036:0.5 FF4D5A"},

    {"Events", "Keynote Indigo", kLinear, 35, "15123B 252061"},
    {"Events", "Violet Stage", kLinear, 20, "6C4CFF 15123B"},
    {"Events", "Teal Spark", kLinear, 0, "2EE6B6 6C4CFF"},
    {"Events", "Mist Card", kLinear, 90, "FFFFFF C9C6F5"},
    {"Events", "Spotlight", kRadial, 0, "4535A8 15123B"},
    {"Events", "Summit", kLinear, 25, "15123B 6C4CFF:0.6 2EE6B6"},

    {"Podcast", "Plum Room", kLinear, 35, "3A2A60 1F1735"},
    {"Podcast", "Coral Voice", kLinear, 0, "FF6B4A FF9A62"},
    {"Podcast", "Mint Wave", kLinear, 0, "5EE6C5 38B6E8"},
    {"Podcast", "Lilac Haze", kLinear, 45, "B9AEDD 6E5BA6"},
    {"Podcast", "After Hours", kLinear, 15, "1F1735 7A2E65:0.6 FF6B4A"},
    {"Podcast", "Warm Mic", kRadial, 0, "FF8A62 1F1735"},

    {"Minimal", "Ink", kLinear, 90, "262A31 14161A"},
    {"Minimal", "Paper", kLinear, 90, "FFFFFF F5F3EF"},
    {"Minimal", "Fog", kLinear, 90, "ECEEF1 D5D8DD"},
    {"Minimal", "Amber Line", kLinear, 0, "F6CE7E E8B04B"},
    {"Minimal", "Graphite", kLinear, 0, "3C424B 1C1F24"},
    {"Minimal", "Porcelain", kRadial, 0, "FFFFFF DCD8D0"},

    {"Warm", "Sunset", kLinear, 0, "FF512F F09819"},
    {"Warm", "Peach", kLinear, 35, "FFECD2 FCB69F"},
    {"Warm", "Ember", kLinear, 90, "F83600 8A0F0F"},
    {"Warm", "Golden Hour", kLinear, 90, "FFE259 FFA751"},
    {"Warm", "Rose", kLinear, 25, "F857A6 FF5858"},
    {"Warm", "Dusk", kLinear, 90, "2C1654 A8336B:0.55 FF9966"},
    {"Warm", "Sunrise", kLinear, 90, "355C7D 6C5B7B:0.4 C06C84:0.7 F8B195"},
    {"Warm", "Lava", kLinear, 15, "200122 8B0000:0.55 FF7A18"},

    {"Cool", "Ocean", kLinear, 0, "2193B0 6DD5ED"},
    {"Cool", "Deep Sea", kLinear, 90, "1A6A8A 0B2B45:0.55 030B17"},
    {"Cool", "Aurora", kLinear, 20, "00C9FF 92FE9D"},
    {"Cool", "Glacier", kLinear, 90, "E0F7FF 8EC5FC"},
    {"Cool", "Royal", kLinear, 35, "141E70 4361EE"},
    {"Cool", "Emerald", kLinear, 25, "11998E 38EF7D"},
    {"Cool", "Twilight", kLinear, 90, "0F2027 203A43:0.5 2C5364"},
    {"Cool", "Lagoon", kLinear, 0, "43CEA2 185A9D"},

    {"Neon", "Cyberpunk", kLinear, 0, "FF00CC 333399"},
    {"Neon", "Laser Lime", kLinear, 0, "CCFF00 00FF95"},
    {"Neon", "Synthwave", kLinear, 90, "2B0A57 B5179E:0.5 FF7A59"},
    {"Neon", "Electric Violet", kLinear, 30, "7F00FF E100FF"},
    {"Neon", "Plasma", kLinear, 0, "00F0FF 7B2CFF:0.5 FF2BD6"},
    {"Neon", "Toxic", kLinear, 45, "39FF14 003B1F"},

    {"Pastel", "Cotton Candy", kLinear, 0, "FFAFBD FFC3A0"},
    {"Pastel", "Baby Blue", kLinear, 25, "A1C4FD C2E9FB"},
    {"Pastel", "Mint Cream", kLinear, 25, "D4FC79 96E6A1"},
    {"Pastel", "Lavender", kLinear, 35, "E0C3FC 8EC5FC"},
    {"Pastel", "Sherbet", kLinear, 0, "FDEB71 F8B8C8"},
    {"Pastel", "Iridescent", kLinear, 20, "A8EDEA FED6E3:0.35 D9C6FF:0.7 C2F0FC"},

    {"Metals", "Gold", kLinear, 90, "8A6A1F F9E79F:0.35 C9A227:0.55 FFF3B0:0.75 7D5A10"},
    {"Metals", "Silver", kLinear, 90, "8E9196 F4F5F7:0.35 AEB2B8:0.55 FFFFFF:0.75 6F737A"},
    {"Metals", "Bronze", kLinear, 90, "5C3317 E3A87C:0.35 A0623A:0.55 F2C59C:0.75 4A2812"},
    {"Metals", "Copper", kLinear, 35, "7B341E F2A477:0.5 8C3B22"},
    {"Metals", "Rose Gold", kLinear, 35, "B76E79 F7D4CF:0.5 B0707A"},
    {"Metals", "Chrome", kLinear, 90, "FFFFFF 9AA4B2:0.48 3B4350:0.52 C9D1DC"},
    {"Metals", "Titanium", kLinear, 0, "4B5057 AEB4BC:0.5 4B5057"},

    {"Dark", "Midnight", kLinear, 35, "232526 0B0C0E"},
    {"Dark", "Navy Depth", kRadial, 0, "1B2A4A 050914"},
    {"Dark", "Carbon", kLinear, 90, "2B2E33 101113"},
    {"Dark", "Aubergine", kLinear, 35, "2D1B3D 0D0714"},
    {"Dark", "Forest Night", kLinear, 35, "0F2E22 040D09"},
    {"Dark", "Wine", kLinear, 35, "4A0E1F 14040A"},

    /* Transparency ramps, for legibility scrims behind text and video. */
    {"Fades", "Black Fade Up", kLinear, 90, "000000:0:0 000000:1:0.9"},
    {"Fades", "Black Fade Down", kLinear, 90, "000000:0:0.9 000000:1:0"},
    {"Fades", "Black Fade Right", kLinear, 0, "000000:0:0.9 000000:1:0"},
    {"Fades", "Black Fade Left", kLinear, 0, "000000:0:0 000000:1:0.9"},
    {"Fades", "White Fade Right", kLinear, 0, "FFFFFF:0:0.95 FFFFFF:1:0"},
    {"Fades", "Navy Fade Right", kLinear, 0, "0B1F3A:0:1 0B1F3A:0.55:0.85 0B1F3A:1:0"},
    {"Fades", "Soft Edges", kLinear, 0, "000000:0:0 000000:0.25:0.8 000000:0.75:0.8 000000:1:0"},
    {"Fades", "Vignette", kRadial, 0, "000000:0:0 000000:0.55:0 000000:1:0.85"},
    {"Fades", "Light Streak", kLinear, 0, "FFFFFF:0:0 FFFFFF:0.5:0.85 FFFFFF:1:0"},

    {"Radial & Conical", "Sun Glow", kRadial, 0, "FFF6B7 F6A04D:0.5 7A2E0E"},
    {"Radial & Conical", "Blue Halo", kRadial, 0, "BDE3FF 2F7BFF:0.45 0A101C"},
    {"Radial & Conical", "Soft Light", kRadial, 0, "FFFFFF:0:0.75 FFFFFF:1:0"},
    {"Radial & Conical", "Color Wheel", kConical, 0, "FF0000 FFFF00 00FF00 00FFFF 0000FF FF00FF FF0000"},
    {"Radial & Conical", "Radar Sweep", kConical, 0, "2EE6B6:0:0 2EE6B6:0.75:0.15 2EE6B6:1:1"},
    {"Radial & Conical", "Brushed Disc", kConical, 45, "D9DDE3 70767F D9DDE3 70767F D9DDE3"},
};

QString builtInGradientId(const BuiltInGradient &entry)
{
    return QStringLiteral("builtin:gradient:%1/%2")
        .arg(QString::fromLatin1(entry.category), QString::fromLatin1(entry.name))
        .toLower();
}

StylePreset builtInGradientPreset(const BuiltInGradient &entry)
{
    const QStringList tokens = QString::fromLatin1(entry.stops).split(QLatin1Char(' '), Qt::SkipEmptyParts);
    std::vector<GradientStop> stops;
    for (int index = 0; index < tokens.size(); ++index) {
        const QStringList parts = tokens.at(index).split(QLatin1Char(':'));
        GradientStop stop;
        stop.color = 0xff000000u | parts.at(0).toUInt(nullptr, 16);
        stop.position = parts.size() > 1
            ? parts.at(1).toFloat()
            : float(index) / float(std::max(1, int(tokens.size()) - 1));
        stop.opacity = parts.size() > 2 ? parts.at(2).toFloat() : 1.0f;
        stops.push_back(stop);
    }

    RichTextFill fill;
    fill.type = 1;
    fill.gradient_type = entry.type;
    fill.gradient_spread = 0;
    fill.gradient_angle = entry.angle;
    fill.gradient_center_x = 0.5f;
    fill.gradient_center_y = 0.5f;
    fill.gradient_focal_x = 0.5f;
    fill.gradient_focal_y = 0.5f;
    fill.gradient_scale = 1.0f;
    fill.gradient_opacity = 1.0f;
    fill.gradient_start_color = stops.front().color;
    fill.gradient_start_pos = stops.front().position;
    fill.gradient_start_opacity = stops.front().opacity;
    fill.gradient_end_color = stops.back().color;
    fill.gradient_end_pos = stops.back().position;
    fill.gradient_end_opacity = stops.back().opacity;
    fill.color = fill.gradient_start_color;

    StylePreset preset = StylePresetLibrary::makeGradientPreset(
        fill, std::vector<GradientStop>(stops.begin() + 1, stops.end() - 1),
        QString::fromLatin1(entry.name), QString::fromLatin1(entry.category));
    preset.id = builtInGradientId(entry);
    return preset;
}
