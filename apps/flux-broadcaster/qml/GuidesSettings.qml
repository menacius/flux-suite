import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings → Guides: on which monitors they show, and how each is drawn. */
ColumnLayout {
    id: page
    spacing: 10

    GuideCatalog { id: catalog }
    FluxColorPopup { id: colorPopup }

    Text {
        text: qsTr("Guides")
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.titleFontSize
        font.weight: Font.DemiBold
    }
    Text {
        Layout.fillWidth: true
        wrapMode: Text.WordWrap
        text: qsTr("Kept for the app. Which guides are on is chosen with the grid button of each monitor.")
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
    }
    FluxSwitch {
        text: qsTr("Show on the Preview")
        checked: AppSettings.values.guidesPreview !== false
        onToggled: (on) => AppSettings.setValue("guidesPreview", on)
    }
    FluxSwitch {
        text: qsTr("Show on the Program")
        hint: qsTr("Only on the monitor: never in the outputs, recordings or projectors.")
        checked: AppSettings.values.guidesProgram !== false
        onToggled: (on) => AppSettings.setValue("guidesProgram", on)
    }
    Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }

    ScrollView {
        id: scroll
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            width: scroll.availableWidth - 12
            spacing: 4
            Repeater {
                model: catalog.list
                delegate: ColumnLayout {
                    id: entry
                    required property var modelData
                    readonly property var look: modelData.id ? catalog.styleOf(modelData.id) : ({})
                    Layout.fillWidth: true
                    spacing: 0
                    Text {
                        visible: entry.modelData.heading !== undefined
                        Layout.topMargin: 8
                        text: entry.modelData.heading || ""
                        color: Theme.bright
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSize
                        font.weight: Font.DemiBold
                    }
                    RowLayout {
                        visible: entry.modelData.id !== undefined
                        Layout.fillWidth: true
                        Layout.preferredHeight: visible ? 32 : 0
                        spacing: 10
                        Text {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            text: entry.modelData.label || ""
                            elide: Text.ElideRight
                            color: Theme.text
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSize
                        }
                        Rectangle {
                            id: swatch
                            implicitWidth: 44
                            implicitHeight: 24
                            radius: Theme.r(4)
                            color: entry.look.color || "#ffffff"
                            border.color: Theme.borderStrong
                            HoverHandler { cursorShape: Qt.PointingHandCursor }
                            TapHandler {
                                onTapped: colorPopup.choose(swatch, entry.look.color,
                                                            (c) => catalog.setStyle(entry.modelData.id, { color: c.toString() }),
                                                            false, entry.modelData.label)
                            }
                        }
                        NumberField {
                            compact: true
                            Layout.preferredWidth: 110
                            label: qsTr("Opacity")
                            suffix: "%"
                            value: Math.round((entry.look.opacity === undefined ? 0.85 : entry.look.opacity) * 100)
                            onCommitted: (v) => catalog.setStyle(entry.modelData.id, { opacity: Math.max(0, Math.min(100, v)) / 100 })
                        }
                        NumberField {
                            compact: true
                            Layout.preferredWidth: 100
                            label: qsTr("Width")
                            suffix: "px"
                            value: entry.look.width === undefined ? 1 : entry.look.width
                            onCommitted: (v) => catalog.setStyle(entry.modelData.id, { width: Math.max(0.5, Math.min(8, v)) })
                        }
                        FormCheck {
                            text: qsTr("Dotted")
                            checked: entry.look.dotted === true
                            onToggled: {
                                catalog.setStyle(entry.modelData.id, { dotted: checked })
                                checked = Qt.binding(() => entry.look.dotted === true)
                            }
                        }
                    }
                }
            }
        }
    }
    FluxButton {
        text: qsTr("Default looks")
        iconName: "restart"
        compact: true
        onClicked: catalog.resetStyles()
    }
}
