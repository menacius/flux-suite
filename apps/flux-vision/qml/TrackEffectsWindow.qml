import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The effects on a track's sound, or on the whole mix. */
FluxWindow {
    id: win
    property var track: 0
    property string name
    property var list: []
    property var picked: 0
    readonly property var shown: list.find(e => e.id === picked) || null
    title: qsTr("Effects of %1").arg(name)
    width: 620; height: 460
    function openAt(id, label) { track = id; name = label; read(); picked = list.length ? list[0].id : 0; open() }
    function read() { list = Editor.trackEffects(track) }
    Connections { target: Editor; enabled: win.visible; function onSequenceChanged() { win.read() } }
    FluxMenu {
        id: kinds
        Repeater { model: Editor.audioEffects; delegate: FluxMenuItem { required property var modelData; text: modelData.label; iconName: "volume"; onTriggered: { Editor.trackEffect(win.track, "add", 0, modelData.kind); win.read(); win.picked = win.list[win.list.length - 1].id } } }
    }
    windowContent: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            ColumnLayout {
                Layout.fillWidth: false
                Layout.preferredWidth: 220
                Layout.fillHeight: true
                Layout.margins: 10
                FluxButton { id: add; Layout.fillWidth: true; compact: true; iconName: "add"; text: qsTr("Add an effect"); onClicked: kinds.popup(add, 0, add.height + 2) }
                ListView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: win.list
                    delegate: SelectableRow {
                        required property var modelData
                        width: ListView.view.width
                        iconName: "volume"
                        label: modelData.label
                        selected: win.picked === modelData.id
                        opacity: modelData.enabled ? 1 : 0.5
                        onClicked: win.picked = modelData.id
                        trailing: Row {
                            IconToggle { name: "move-up"; size: 13; onClicked: Editor.trackEffect(win.track, "up", modelData.id) }
                            IconToggle { name: "visible"; size: 14; on: modelData.enabled; onClicked: Editor.trackEffect(win.track, "toggle", modelData.id) }
                            IconToggle { name: "remove"; size: 14; onClicked: Editor.trackEffect(win.track, "remove", modelData.id) }
                        }
                    }
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }
            Flickable {
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentHeight: rows.implicitHeight + 24
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                QtObject { id: keeper; readonly property var effect: win.picked; function set(key, value, live) { Editor.trackEffect(win.track, "set", win.picked, value, key, live) } }
                ColumnLayout {
                    id: rows
                    x: 12; y: 12
                    width: parent.width - 28
                    spacing: 6
                    Repeater {
                        model: win.shown ? win.shown.params.length : 0
                        delegate: ParamRow { required property int index; param: win.shown ? win.shown.params[index] || ({}) : ({}); values: win.shown ? win.shown.values : ({}); store: keeper }
                    }
                }
            }
        }
        WindowFooter { onCloseClicked: win.close() }
    }
}
