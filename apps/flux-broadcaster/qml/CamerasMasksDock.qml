import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Cameras & Masks, as the OBS plugin's dock: for every title source with
 * cameras or a Scene Mask, the camera it is shown through (with a frame
 * through each), the cameras' moves and adjustments, and its masks' scenes,
 * position and zoom; and the cameras of the Virtual Set sources. Those in the
 * program or preview come first. */
Panel {
    id: dock
    title: qsTr("Cameras & Masks")

    readonly property var setups: {
        const rank = (s) => s.inProgram ? 0 : s.inPreview ? 1 : 2
        const titles = EngineController.titleSetups
            .filter(s => s.supported === false || (s.cameras || []).length > 0 || (s.masks || []).length > 0)
        /* A Virtual Set source has its cameras only. */
        const sets = {}
        for (const c of EngineController.cameras)
            if (!titles.some(s => s.source === c.source)) {
                const set = sets[c.source] || (sets[c.source] = { source: c.source, name: c.sourceName, set: true, camera: "",
                                                                  cameras: [], inProgram: false, inPreview: false })
                set.cameras.push({ id: c.camera, name: c.name })
                if (c.selected) set.camera = c.camera
                set.inProgram = set.inProgram || c.inProgram
                set.inPreview = set.inPreview || c.inPreview
            }
        return titles.concat(Object.values(sets))
            .sort((a, b) => rank(a) - rank(b) || a.source - b.source)
    }
    /* Sources in order: a change of values keeps the cards. */
    readonly property string order: setups.map(s => s.source).join(",")

    Text {
        visible: dock.setups.length === 0
        anchors.centerIn: parent
        width: parent.width - 32
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.WordWrap
        text: qsTr("No virtual set, camera or Scene Mask in this collection.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
    }
    Flickable {
        id: scroller
        anchors.fill: parent
        anchors.margins: 8
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        ColumnLayout {
            id: column
            width: scroller.width
            spacing: 14
            Repeater {
                model: dock.order === "" ? [] : dock.order.split(",")
                delegate: ColumnLayout {
                    id: entry
                    required property string modelData
                    readonly property var setup: dock.setups.find(s => String(s.source) === modelData) || ({})
                    Layout.fillWidth: true
                    spacing: 6
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Rectangle {
                            implicitWidth: 8; implicitHeight: 8; radius: Theme.r(4)
                            color: entry.setup.inProgram ? Theme.live : entry.setup.inPreview ? Theme.accent : Theme.borderStrong
                        }
                        Text {
                            Layout.fillWidth: true
                            text: entry.setup.name || ""
                            elide: Text.ElideRight
                            color: Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                            font.weight: Font.Bold
                        }
                    }
                    TitleOptions { Layout.fillWidth: true; visible: !entry.setup.set; setup: entry.setup.set ? ({}) : entry.setup }
                    Loader {
                        Layout.fillWidth: true
                        active: entry.setup.set === true
                        visible: active
                        sourceComponent: CameraControls { source: entry.setup.source ?? -1 }
                    }
                }
            }
        }
    }
}
