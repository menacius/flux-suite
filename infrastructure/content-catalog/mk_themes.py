# Writes the published themes (themes/<id>.json). Each colour set is complete
# enough to read well; what is left out comes from the theme it extends.
import json, os

def theme(id, name, base, c, shape=None, fonts=None, icons=None):
    t = {"name": name, "extends": base, "dark": base == "dark", "colors": c}
    if shape: t["shape"] = shape
    if fonts: t["fonts"] = fonts
    if icons: t["icons"] = icons
    with open(os.path.join(os.path.dirname(__file__), "themes", id + ".json"), "w", encoding="utf-8", newline="\n") as f:
        json.dump(t, f, indent=4)
        f.write("\n")

def surfaces(gutter, input, window, raised, button, hover, border, strong, disabled, muted, text, bright):
    return dict(gutter=gutter, input=input, window=window, raised=raised, button=button, hover=hover, border=border,
                borderStrong=strong, disabled=disabled, muted=muted, text=text, bright=bright)

def accent(a, hover, pressed, text, bright, selection, on):
    return dict(accent=a, accentHover=hover, accentPressed=pressed, accentText=text, accentBright=bright,
                selection=selection, onAccent=on)

theme("stream-violet", "Stream Violet", "dark",
      {**surfaces("#0e0e10", "#0b0b0d", "#18181b", "#1f1f23", "#2a2a30", "#35353b", "#2c2c31", "#48484f",
                  "#6a6a72", "#adadb8", "#dedee3", "#efeff1"),
       **accent("#9147ff", "#a970ff", "#772ce8", "#bf94ff", "#a970ff", "#3a2166", "#ffffff"),
       "live": "#eb0400", "liveHover": "#ff2420", "liveDim": "#5a0f0e", "success": "#00c787", "warning": "#ffb31a"},
      shape={"roundness": 0.8}, icons={"stroke": 2})

theme("video-red", "Video Red", "dark",
      {**surfaces("#0f0f0f", "#121212", "#181818", "#212121", "#272727", "#3f3f3f", "#303030", "#4a4a4a",
                  "#717171", "#aaaaaa", "#e4e4e4", "#ffffff"),
       **accent("#ff0033", "#ff335c", "#cc0029", "#ff8aa0", "#ff4d6d", "#4a1620", "#ffffff"),
       "live": "#cc0000", "liveHover": "#ff1a1a", "liveDim": "#520a0a", "success": "#2ba640", "warning": "#f9ab00"},
      shape={"roundness": 1.6}, fonts={"family": "Segoe UI Variable Text"})

theme("social-blue", "Social Blue", "dark",
      {**surfaces("#18191a", "#3a3b3c", "#242526", "#2f3031", "#3a3b3c", "#4e4f50", "#393a3b", "#55565a",
                  "#6f7175", "#b0b3b8", "#e4e6eb", "#ffffff"),
       **accent("#2374e1", "#3c87ea", "#1b5fbd", "#75b6ff", "#4599ff", "#263951", "#ffffff"),
       "live": "#f02849", "liveHover": "#ff4361", "liveDim": "#5e1a26", "success": "#45bd62", "warning": "#f7b928"},
      shape={"roundness": 1.2})

theme("short-neon", "Short Neon", "dark",
      {**surfaces("#000000", "#0a0a0c", "#121214", "#1c1c20", "#24242a", "#33333b", "#2a2a31", "#46464f",
                  "#66666e", "#9a9aa4", "#e6e6ea", "#ffffff"),
       **accent("#fe2c55", "#ff5274", "#d91f44", "#25f4ee", "#25f4ee", "#3d1422", "#ffffff"),
       "live": "#fe2c55", "liveHover": "#ff5274", "liveDim": "#55101f", "success": "#25f4ee", "warning": "#ffc83d"},
      shape={"roundness": 1.4}, icons={"stroke": 2.2})

theme("lime-green", "Lime Green", "dark",
      {**surfaces("#07090a", "#0b0e0f", "#111517", "#191e21", "#22282c", "#2e363b", "#252c30", "#3d474d",
                  "#5d696f", "#8f9ca3", "#dce3e6", "#ffffff"),
       **accent("#53fc18", "#77ff48", "#3fc710", "#8cff66", "#53fc18", "#17370e", "#08130a"),
       "live": "#ff3b30", "liveHover": "#ff5a50", "liveDim": "#571714", "success": "#53fc18", "warning": "#ffd023"},
      shape={"roundness": 0.5})

# Skeuomorphic: machined metal, lit from above.
theme("broadcast-console", "Broadcast Console", "dark",
      {**surfaces("#16181a", "#1b1d20", "#34383d", "#43484e", "#4a5057", "#596068", "#202327", "#14161a",
                  "#767c84", "#b4bac2", "#e6e9ed", "#ffffff"),
       **accent("#e8871e", "#f79a33", "#c56f10", "#ffc27a", "#ffa53d", "#5c4021", "#1d1003"),
       "live": "#d32b1e", "liveHover": "#ea3a2c", "liveDim": "#5c1a16", "success": "#62c46c", "warning": "#f0bf3c",
       "knob": "#e3e6ea", "handle": "#c9ced5", "handlePressed": "#eef1f4", "handleBorder": "#121316",
       "stripe": "#0affffff"},
      shape={"roundness": 0.7, "relief": 1.0}, icons={"stroke": 2.2})

theme("studio-graphite", "Studio Graphite", "dark",
      {**surfaces("#1d1d1f", "#242427", "#3a3a3e", "#46464b", "#505056", "#5f5f66", "#28282b", "#18181a",
                  "#7b7b82", "#b8b8bf", "#e8e8ec", "#ffffff"),
       **accent("#3d8bf2", "#57a0ff", "#2c6fca", "#a5caff", "#6aacff", "#2a4a74", "#ffffff"),
       "knob": "#f4f4f6", "handle": "#d6d6dc", "handleBorder": "#17171a"},
      shape={"roundness": 1.0, "relief": 0.85})

theme("brushed-aluminium", "Brushed Aluminium", "light",
      {**surfaces("#9da1a7", "#f2f3f5", "#cfd2d6", "#dde0e4", "#d4d7dc", "#e6e8eb", "#8f949b", "#6e737a",
                  "#80858c", "#4a4f56", "#1c1f23", "#0b0d10"),
       **accent("#2a6fd0", "#3b82e6", "#1f579f", "#12488f", "#1d63c4", "#a9c6ee", "#ffffff"),
       "knob": "#fbfcfd", "handle": "#eef0f3", "handlePressed": "#ffffff", "handleBorder": "#5d626a"},
      shape={"roundness": 1.0, "relief": 0.9})
