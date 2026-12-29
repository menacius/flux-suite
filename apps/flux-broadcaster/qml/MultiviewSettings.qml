import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings → Projectors → Multiview. */
ColumnLayout {
    id: page
    spacing: 14
    readonly property var values: AppSettings.values
    readonly property var excluded: {
        try { return JSON.parse(values.multiviewExcluded || "[]") } catch (e) { return [] }
    }
    signal openRequested()

    function setShown(name, shown) {
        const next = excluded.filter(n => n !== name)
        if (!shown) next.push(name)
        AppSettings.setValue("multiviewExcluded", JSON.stringify(next))
    }
    component Caption: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
    }
    component Note: Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }

    Note {
        text: qsTr("The preview, the program and the scenes on one screen. Choose Multiview for a display above, or open it in a window here or from the projector menu of a monitor.")
    }
    FluxButton {
        iconName: "app-window"; text: qsTr("Multiview in a window"); compact: true
        onClicked: page.openRequested()
    }
    Caption { text: qsTr("Layout") }
    FormChoice {
        iconName: "view-grid"
        Layout.fillWidth: true
        readonly property var layouts: [
            { id: "top8", label: qsTr("Preview and program on top, 8 scenes") },
            { id: "bottom8", label: qsTr("Preview and program at the bottom, 8 scenes") },
            { id: "grid4", label: qsTr("4 scenes") },
            { id: "grid9", label: qsTr("9 scenes") },
            { id: "grid16", label: qsTr("16 scenes") }]
        model: layouts
        textRole: "label"
        currentIndex: Math.max(0, layouts.findIndex(l => l.id === (page.values.multiviewLayout || "top8")))
        onActivated: (i) => AppSettings.setValue("multiviewLayout", layouts[i].id)
    }
    Caption { text: qsTr("Frame rate of the scenes") }
    FormChoice {
        iconName: "source-display"
        Layout.fillWidth: true
        readonly property var rates: [30, 15, 10, 5, 0]
        model: rates.map(r => r === 0 ? qsTr("As the program") : r + " fps")
        currentIndex: Math.max(0, rates.indexOf(Number(page.values.multiviewSceneFps || 0)))
        onActivated: (i) => AppSettings.setValue("multiviewSceneFps", rates[i])
    }
    Note { text: qsTr("A lower rate leaves more of the graphics card to the program.") }
    FluxSwitch {
        text: qsTr("Show names")
        checked: page.values.multiviewLabels !== false
        onToggled: (on) => AppSettings.setValue("multiviewLabels", on)
    }
    FluxSwitch {
        text: qsTr("Red frame on air, green in preview")
        checked: page.values.multiviewTally !== false
        onToggled: (on) => AppSettings.setValue("multiviewTally", on)
    }
    FluxSwitch {
        text: qsTr("Click a scene to switch to it")
        hint: qsTr("In studio mode a click puts it in the preview and a double click takes it to the program; otherwise a click takes it to the program.")
        checked: page.values.multiviewClick !== false
        onToggled: (on) => AppSettings.setValue("multiviewClick", on)
    }
    Caption { text: qsTr("Scenes in the multiview") }
    Note { text: qsTr("In the order of the Scenes dock. Hidden scenes are left out.") }
    Repeater {
        model: EngineController.scenes.filter(s => !s.hidden)
        delegate: FluxSwitch {
            required property var modelData
            text: modelData.name
            checked: page.excluded.indexOf(modelData.name) < 0
            onToggled: (on) => page.setShown(modelData.name, on)
        }
    }
}
