pragma Singleton
import QtQuick
import Flux.Broadcaster

/* The theme in use (Themes, src/ui/theme-manager.h): Dark, Light or one of
 * the user's, chosen in Settings > Appearance. Dark is the Flux Suite
 * workspace neutrals with the Broadcaster's blue accent (kBroadcasterAccent
 * in packages/flux-common/Shared/flux-theme-tokens.h, and the app icon);
 * resources/themes/dark.json has every value. */
QtObject {
    readonly property var tokens: Themes.tokens
    readonly property bool dark: Themes.dark

    readonly property color gutter: tokens.gutter
    readonly property color input: tokens.input
    readonly property color window: tokens.window
    readonly property color raised: tokens.raised
    readonly property color button: tokens.button
    readonly property color hover: tokens.hover
    readonly property color border: tokens.border
    readonly property color borderStrong: tokens.borderStrong
    readonly property color disabled: tokens.disabled
    readonly property color muted: tokens.muted
    readonly property color text: tokens.text
    readonly property color bright: tokens.bright /* the strongest text: white on dark, black on light */
    readonly property color success: tokens.success
    readonly property color warning: tokens.warning

    readonly property color accent: tokens.accent
    readonly property color accentHover: tokens.accentHover
    readonly property color accentPressed: tokens.accentPressed
    readonly property color accentText: tokens.accentText
    readonly property color accentBright: tokens.accentBright
    readonly property color selection: tokens.selection
    /* Text and icons on the accent and on air colours. */
    readonly property color onAccent: tokens.onAccent

    /* On air and recording. */
    readonly property color live: tokens.live
    readonly property color liveHover: tokens.liveHover
    readonly property color liveDim: tokens.liveDim

    /* The knob of a switch, and the handle of a slider. */
    readonly property color knob: tokens.knob
    readonly property color handle: tokens.handle
    readonly property color handlePressed: tokens.handlePressed
    readonly property color handleBorder: tokens.handleBorder
    /* Every other row of a table. */
    readonly property color stripe: tokens.stripe
    /* The graphics' cue states (GraphicsDock). */
    readonly property color cueOnAir: tokens.cueOnAir
    readonly property color cueQueued: tokens.cueQueued
    readonly property color cueEnding: tokens.cueEnding
    readonly property color cueIdle: tokens.cueIdle

    /* Corners: roundness multiplies them all; r() for a corner of its own. */
    readonly property real roundness: tokens.roundness
    readonly property real radius: tokens.radius * roundness
    readonly property real menuRadius: tokens.menuRadius * roundness /* menus and drop-downs */
    function r(px) { return px * roundness }
    /* How raised buttons, bars and knobs look: 0 flat, 1 as machines'. */
    readonly property real relief: tokens.relief

    readonly property int spacing: 8
    readonly property int fontSize: tokens.fontSize
    readonly property int smallFontSize: tokens.smallFontSize
    readonly property int tinyFontSize: tokens.tinyFontSize   /* meter scales, badges */
    readonly property int titleFontSize: tokens.titleFontSize /* page and dialog titles */
    readonly property string fontFamily: tokens.fontFamily
    readonly property string monoFamily: tokens.monoFamily

    /* A title in capitals (with Font.AllUppercase). Greek capitals have no
     * accent; two vowels that the accent kept apart get a diaeresis instead
     * (ρολόι, ΡΟΛΟΪ), and the word ή keeps its accent. */
    function capitals(text) {
        return String(text).replace(/[A-Za-z\u0370-\u03ff]+/g, word => {
            if (word === "ή" || word === "Ή")
                return "Ή"
            const plain = { "ά": "α", "έ": "ε", "ή": "η", "ί": "ι", "ό": "ο", "ύ": "υ", "ώ": "ω", "ΐ": "ϊ", "ΰ": "ϋ" }
            return word.toLowerCase()
                .replace(/([άέήόύ])([ιυ])/g, (all, first, second) => first + (second === "ι" ? "ϊ" : "ϋ"))
                .replace(/[άέήίόύώΐΰ]/g, letter => plain[letter]).toUpperCase()
        })
    }

    /* An icon's address (FluxIcon): the theme's own, else the built-in one. */
    function iconSource(name) { return name ? "image://fluxicon/" + name + "?" + Themes.revision : "" }
}
