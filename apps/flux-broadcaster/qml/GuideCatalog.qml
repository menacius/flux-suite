import QtQuick

/* The guides of the monitors (safe margins and grids) and how each is drawn.
 * The choice of guides and their looks are the app's settings: previewGuides
 * (ids, comma separated) and guideStyles (JSON: id -> {color, opacity,
 * width, dotted}). */
QtObject {
    id: catalog
    readonly property var list: [
        { heading: qsTr("Safe margins") },
        { id: "action", label: qsTr("Action safe (93%)") },
        { id: "title", label: qsTr("Title safe (90%)") },
        { id: "vertical", label: qsTr("Vertical safe margins (9:16)") },
        { id: "portrait45", label: qsTr("Portrait safe margins (4:5)") },
        { id: "square", label: qsTr("Square safe margins (1:1)") },
        { id: "classic", label: qsTr("Classic safe margins (4:3)") },
        { heading: qsTr("Grids") },
        { id: "thirds", label: qsTr("Rule of thirds (3x3)") },
        { id: "grid4", label: qsTr("Grid 4x4") },
        { id: "grid6", label: qsTr("Grid 6x6") },
        { id: "grid10", label: qsTr("Grid 10x10") },
        { id: "golden", label: qsTr("Golden ratio") },
        { id: "center", label: qsTr("Centre cross") },
        { id: "diagonals", label: qsTr("Diagonals") }
    ]
    readonly property var defaults: ({ color: "#ffffff", opacity: 0.85, width: 1, dotted: false })
    readonly property var styles: {
        try { return JSON.parse(AppSettings.values.guideStyles || "{}") } catch (e) { return {} }
    }
    function styleOf(id) { return Object.assign({}, defaults, styles[id] || {}) }
    function setStyle(id, change) {
        const next = Object.assign({}, styles)
        next[id] = Object.assign({}, styleOf(id), change)
        AppSettings.setValue("guideStyles", JSON.stringify(next))
    }
    function resetStyles() { AppSettings.setValue("guideStyles", "{}") }
}
