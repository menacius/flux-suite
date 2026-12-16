pragma Singleton
import QtQuick

/* The default theme: Flux Suite workspace neutrals with the Broadcaster's
 * orange accent (kBroadcasterAccent in
 * packages/flux-common/Shared/flux-theme-tokens.h, and the app icon). */
QtObject {
    readonly property color gutter: "#121214"
    readonly property color input: "#17171a"
    readonly property color window: "#1e1e21"
    readonly property color raised: "#29292e"
    readonly property color button: "#2a2a2f"
    readonly property color hover: "#35353c"
    readonly property color border: "#303036"
    readonly property color borderStrong: "#46464e"
    readonly property color disabled: "#6c6c74"
    readonly property color muted: "#92929b"
    readonly property color text: "#d8d8dd"
    readonly property color bright: "#f2f2f5"
    readonly property color success: "#55b87a"
    readonly property color warning: "#d6a94d"

    readonly property color accent: "#e2711a"
    readonly property color accentHover: "#ef7d1c"
    readonly property color accentPressed: "#c45f12"
    readonly property color accentText: "#ffb978"
    readonly property color accentBright: "#ffa94d"
    readonly property color selection: "#6b3a12"

    /* On air and recording. */
    readonly property color live: "#d92d20"
    readonly property color liveHover: "#ee3b2d"
    readonly property color liveDim: "#5c1a16"

    readonly property int radius: 6
    readonly property int spacing: 8
    readonly property int fontSize: 12
    readonly property int smallFontSize: 11
    readonly property string fontFamily: "Segoe UI Variable Text"
    readonly property string monoFamily: "Cascadia Mono"
}
