pragma Singleton
import QtQuick

/* The default theme: Flux Suite workspace neutrals with the Broadcaster's
 * blue accent (kBroadcasterAccent in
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

    readonly property color accent: "#2f7df6"
    readonly property color accentHover: "#4a90ff"
    readonly property color accentPressed: "#2466d1"
    readonly property color accentText: "#9cc4ff"
    readonly property color accentBright: "#5aa2ff"
    readonly property color selection: "#173b6c"

    /* On air and recording. */
    readonly property color live: "#d92d20"
    readonly property color liveHover: "#ee3b2d"
    readonly property color liveDim: "#5c1a16"

    readonly property int radius: 6
    readonly property int menuRadius: 10 /* menus and drop-downs */
    readonly property int spacing: 8
    readonly property int fontSize: 12
    readonly property int smallFontSize: 11
    readonly property string fontFamily: "Segoe UI Variable Text"
    readonly property string monoFamily: "Cascadia Mono"
}
