pragma Singleton
import QtQuick

/* Flux Suite workspace neutrals (packages/flux-common/Shared/flux-theme-tokens.h)
 * with the Broadcaster's blue accent. */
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

    readonly property color accent: "#2b7de9"
    readonly property color accentHover: "#3d8cf0"
    readonly property color accentPressed: "#1f66c4"
    readonly property color accentText: "#8cbcff"
    readonly property color selection: "#1d3f6e"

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
