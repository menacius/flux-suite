import QtQuick
import QtQuick.Layouts
import Flux.Broadcaster

/* A wizard's first page: the name of a new scene collection or profile
 * (kind), and the way to OBS Studio's instead. */
ColumnLayout {
    id: page
    property string kind: "collection"
    property string title
    property string text
    property string name
    readonly property string problem: {
        void (kind === "collection" ? Workspace.collections : Workspace.profiles)
        return Workspace.checkName(kind, name)
    }
    default property alias more: extra.data
    signal obsImportRequested()
    signal accepted()
    spacing: 12

    /* A free name to begin with. */
    function load(base) {
        name = base
        for (let n = 2; Workspace.checkName(kind, name) !== ""; ++n)
            name = base + " " + n
        Qt.callLater(() => { field.forceActiveFocus(); field.selectAll() })
    }

    WizardHeading { title: page.title; text: page.text }
    FormLabel { text: qsTr("Name") }
    FormField {
        id: field
        Layout.fillWidth: true
        text: page.name
        onTextEdited: page.name = text
        onAccepted: if (page.problem === "") page.accepted()
    }
    FormHint { Layout.fillWidth: true; visible: page.problem !== ""; color: Theme.warning; text: page.problem }
    ColumnLayout { id: extra; Layout.fillWidth: true; Layout.fillHeight: false; spacing: 10 }
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
    FormHint { Layout.fillWidth: true; text: qsTr("Do you have it in OBS Studio already?") }
    FluxButton {
        text: qsTr("Import from OBS Studio…")
        iconName: "file-import"
        compact: true
        onClicked: page.obsImportRequested()
    }
    Item { Layout.fillHeight: true }
}
