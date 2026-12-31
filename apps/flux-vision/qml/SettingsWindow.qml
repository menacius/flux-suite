import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* Settings: the pages on the left and the one chosen on the right, as in Flux
 * Broadcaster. All of them are kept for the program, not with the project. */
FluxWindow {
    id: win
    title: qsTr("Settings")
    width: 820
    height: 700
    minimumWidth: 640
    minimumHeight: 560

    property int page: 0
    /* In the order of the pages in the StackLayout below. */
    readonly property var pages: [
        { key: "general", icon: "settings", label: qsTr("General") },
        { key: "appearance", icon: "palette", label: qsTr("Appearance") },
        { key: "audio", icon: "headphones", label: qsTr("Audio") },
        { key: "keys", icon: "keyboard", label: qsTr("Keys") },
        { key: "plugins", icon: "plugin", label: qsTr("Plugins") },
        { key: "about", icon: "output", label: qsTr("About") }
    ]
    readonly property var values: AppSettings.values
    property bool restart: false
    property var devices: []
    function openAt(key) {
        page = Math.max(0, pages.findIndex(p => p.key === key))
        devices = Editor.audioDevices()
        open()
    }
    readonly property var keys: [
        [qsTr("Playing"), [[qsTr("Space"), qsTr("Play and pause")], ["J  K  L", qsTr("Backwards, stop, forwards; again: faster")], ["←  →", qsTr("A frame back or on; with Shift, five")], ["↑  ↓", qsTr("Previous or next cut")], ["Home  End", qsTr("Start and end")], ["Shift+K", qsTr("Play around the playhead")], ["Ctrl+Shift+Space", qsTr("Play from in to out")]]],
        [qsTr("Tools"), [["V", qsTr("Selection")], ["A", qsTr("Select everything from here on")], ["B", qsTr("Ripple edit")], ["N", qsTr("Rolling edit")], ["R", qsTr("Rate stretch")], ["C", qsTr("Razor")], ["Y", qsTr("Slip")], ["U", qsTr("Slide")], ["S", qsTr("Snap")]]],
        [qsTr("Editing"), [["I  O", qsTr("Mark in and out")], ["X", qsTr("Mark the clip")], [",  .", qsTr("Insert, overwrite with the source")], ["Ctrl+K", qsTr("Cut at the playhead")], ["Q  W", qsTr("Trim the start or the end to the playhead")], [";  '", qsTr("Lift, extract")], ["Ctrl+D", qsTr("Default video transition")], ["Alt+← →", qsTr("Move the clip by a frame")], ["M", qsTr("Add a marker")], ["1 – 9", qsTr("Camera of the multicam clip")], ["+  −  \\", qsTr("Timeline closer, further, all of it")]]]
    ]

    component Hint: FormHint { Layout.fillWidth: true }
    component Divider: Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }

    windowContent: RowLayout {
        spacing: 0

        /* Pages. */
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: 200
            color: Theme.gutter
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 8
                spacing: 2
                Text {
                    text: qsTr("Settings")
                    color: Theme.bright
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.titleFontSize
                    font.weight: Font.Bold
                    Layout.leftMargin: 8
                    Layout.topMargin: 6
                    Layout.bottomMargin: 8
                }
                ListView {
                    id: pageList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    spacing: 2
                    boundsBehavior: Flickable.StopAtBounds
                    model: win.pages
                    delegate: SelectableRow {
                        required property var modelData
                        required property int index
                        width: pageList.width
                        iconName: modelData.icon
                        label: modelData.label
                        selected: win.page === index
                        onClicked: win.page = index
                    }
                }
            }
        }
        Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            /* A page taller than the window scrolls. */
            Flickable {
                id: pageScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentHeight: Math.max(height, stack.needed + 40)
                ScrollBar.vertical: ScrollBar {}
                Connections { target: win; function onPageChanged() { pageScroll.contentY = 0 } }
                StackLayout {
                    id: stack
                    /* The page shown is the one visible. */
                    readonly property real needed: {
                        let most = 0
                        for (const page of children)
                            if (page.visible)
                                most = Math.max(most, page.implicitHeight)
                        return most
                    }
                    x: 20
                    y: 20
                    width: Math.min(pageScroll.width - 40, 960)
                    height: pageScroll.contentHeight - 40
                    currentIndex: win.page

                    /* General */
                    ColumnLayout {
                        spacing: 14
                        SettingsHeading { text: qsTr("General"); where: qsTr("Kept for the program, whatever the project.") }
                        FluxSwitch {
                            text: qsTr("Save the project by itself")
                            hint: qsTr("A little after each change, when it has a file. A copy for after a crash is always kept.")
                            checked: win.values.autosave === true
                            onToggled: (on) => AppSettings.setValue("autosave", on)
                        }
                        FluxSwitch {
                            text: qsTr("Open the window maximised")
                            checked: win.values.startMaximized !== false
                            onToggled: (on) => AppSettings.setValue("startMaximized", on)
                        }
                        Divider {}
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label { text: qsTr("Language") }
                            Choices {
                                options: Languages.available
                                current: win.values.language || ""
                                onChosen: (value) => { AppSettings.setValue("language", value); win.restart = true }
                            }
                            Hint {
                                text: Languages.resolve(win.values.language || "") !== Languages.current
                                      ? qsTr("Close and open Flux Vision again to see it in this language.")
                                      : qsTr("System follows the language of Windows. A change applies from the next start.")
                            }
                        }
                        Item { Layout.fillHeight: true }
                    }

                    /* Appearance */
                    ColumnLayout {
                        id: appearancePage
                        spacing: 14
                        readonly property var scales: [0.8, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2]
                        SettingsHeading { text: qsTr("Appearance"); where: qsTr("Kept for the program, whatever the project.") }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label { text: qsTr("Theme") }
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: themeList.implicitHeight + 8
                                radius: Theme.r(6)
                                color: Theme.raised
                                border.color: Theme.border
                                ColumnLayout {
                                    id: themeList
                                    x: 4
                                    y: 4
                                    width: parent.width - 8
                                    spacing: 2
                                    Repeater {
                                        model: Themes.themes
                                        delegate: SelectableRow {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            height: 30
                                            Layout.preferredHeight: 30
                                            iconName: "palette"
                                            label: modelData.name
                                            detail: modelData.builtin ? qsTr("Built in") : qsTr("In the themes folder")
                                            selected: Themes.selected === modelData.id
                                            onClicked: Themes.select(modelData.id)
                                        }
                                    }
                                }
                            }
                            Hint {
                                visible: Themes.selected === "system"
                                text: qsTr("System follows Windows: Light or Dark, as Settings > Personalisation > Colours has it.")
                            }
                            Hint { visible: Themes.error !== ""; color: Theme.warning; text: Themes.error }
                        }

                        /* The theme at work, in a few of its controls. */
                        Rectangle {
                            Layout.fillWidth: true
                            Layout.preferredHeight: previewRow.implicitHeight + 24
                            radius: Theme.radius
                            color: Theme.raised
                            border.color: Theme.border
                            RowLayout {
                                id: previewRow
                                anchors.fill: parent
                                anchors.margins: 12
                                spacing: 10
                                FluxButton { text: qsTr("Button"); iconName: "settings"; compact: true }
                                FluxButton { text: qsTr("Export"); iconName: "output"; compact: true; tone: Theme.accent; toneHover: Theme.accentHover }
                                FluxSwitch { Layout.fillWidth: false; checked: true }
                                FluxSlider { Layout.fillWidth: true; Layout.minimumWidth: 80; from: 0; to: 1; value: 0.6 }
                                Repeater {
                                    model: [Theme.accent, Theme.live, Theme.success, Theme.warning]
                                    delegate: Rectangle {
                                        required property color modelData
                                        width: 14; height: 14; radius: Theme.r(3)
                                        color: modelData
                                    }
                                }
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Flow {
                                Layout.fillWidth: true
                                spacing: 6
                                FluxButton {
                                    text: qsTr("Make a copy to edit")
                                    iconName: "copy"
                                    compact: true
                                    onClicked: {
                                        const id = Themes.duplicate(Themes.selected)
                                        if (id !== "") {
                                            Themes.select(id)
                                            Themes.openFolder()
                                        }
                                    }
                                }
                                FluxButton { text: qsTr("Open the themes folder"); iconName: "folder"; compact: true; onClicked: Themes.openFolder() }
                                FluxButton { text: qsTr("Read again"); iconName: "refresh"; compact: true; onClicked: Themes.reload() }
                            }
                            Hint { text: qsTr("A theme of your own is a JSON file in the themes folder, the same as Flux Broadcaster's. A change shows as soon as the file is saved.") }
                        }
                        Divider {}
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label { text: qsTr("Interface size") }
                            Choices {
                                enabled: !Themes.scaleFromEnvironment
                                opacity: enabled ? 1 : 0.5
                                options: appearancePage.scales.map(v => ({ value: v, label: Math.round(v * 100) + " %" }))
                                current: appearancePage.scales.reduce((best, v) => Math.abs(v - Themes.uiScale) < Math.abs(best - Themes.uiScale) ? v : best, 1)
                                onChosen: (value) => { Themes.setUiScale(value); win.restart = Math.abs(value - Themes.startupScale) > 0.001 }
                            }
                            Hint {
                                text: Themes.scaleFromEnvironment
                                      ? qsTr("QT_SCALE_FACTOR is set (%1), and it decides the size instead.").arg(Themes.startupScale)
                                      : qsTr("Everything in the windows, on top of the display scale Windows has. Applies from the next start.")
                            }
                        }
                        Item { Layout.fillHeight: true }
                    }

                    /* Audio */
                    ColumnLayout {
                        spacing: 14
                        SettingsHeading { text: qsTr("Audio"); where: qsTr("Where you hear what plays. It changes nothing in what is exported.") }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Label { text: qsTr("Sound from") }
                            Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: deviceList.implicitHeight + 8
                                radius: Theme.r(6)
                                color: Theme.raised
                                border.color: Theme.border
                                ColumnLayout {
                                    id: deviceList
                                    x: 4
                                    y: 4
                                    width: parent.width - 8
                                    spacing: 2
                                    Repeater {
                                        model: win.devices
                                        delegate: SelectableRow {
                                            required property var modelData
                                            Layout.fillWidth: true
                                            height: 30
                                            Layout.preferredHeight: 30
                                            iconName: "volume"
                                            label: modelData.label
                                            selected: (win.values.audioDevice || "") === modelData.id
                                            onClicked: Editor.setAudioDevice(modelData.id)
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            spacing: 6
                            FluxButton { text: qsTr("Look for devices again"); iconName: "refresh"; compact: true; onClicked: win.devices = Editor.audioDevices() }
                        }
                        Item { Layout.fillHeight: true }
                    }

                    /* Keys */
                    ColumnLayout {
                        spacing: 0
                        SettingsHeading { text: qsTr("Keys"); where: qsTr("They work in the main window, as in other editors.") }
                        Repeater {
                            model: win.keys
                            delegate: ColumnLayout {
                                id: keyGroup
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.bottomMargin: 10
                                spacing: 0
                                Text {
                                    text: keyGroup.modelData[0]
                                    color: Theme.accentText
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.smallFontSize
                                    font.weight: Font.Bold
                                    bottomPadding: 4
                                }
                                Repeater {
                                    model: keyGroup.modelData[1]
                                    delegate: Rectangle {
                                        id: keyRow
                                        required property var modelData
                                        required property int index
                                        Layout.fillWidth: true
                                        implicitHeight: 30
                                        color: index % 2 ? "transparent" : Theme.stripe
                                        Label {
                                            anchors.left: parent.left; anchors.leftMargin: 8
                                            anchors.right: chips.left; anchors.rightMargin: 8
                                            anchors.verticalCenter: parent.verticalCenter
                                            elide: Text.ElideRight
                                            text: keyRow.modelData[1]
                                        }
                                        Row {
                                            id: chips
                                            anchors.right: parent.right; anchors.rightMargin: 8
                                            anchors.verticalCenter: parent.verticalCenter
                                            spacing: 4
                                            Repeater {
                                                model: keyRow.modelData[0].split(/ {2,}/)
                                                delegate: Rectangle {
                                                    id: chip
                                                    required property string modelData
                                                    width: chipText.implicitWidth + 14
                                                    height: 22
                                                    radius: Theme.r(4)
                                                    color: Theme.input
                                                    border.color: Theme.border
                                                    Text {
                                                        id: chipText
                                                        anchors.centerIn: parent
                                                        text: chip.modelData
                                                        color: Theme.text
                                                        font.family: Theme.fontFamily
                                                        font.pixelSize: Theme.smallFontSize
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        Item { Layout.fillHeight: true }
                    }

                    /* Plugins */
                    ColumnLayout {
                        spacing: 10
                        SettingsHeading { text: qsTr("Plugins"); where: qsTr("Plugins add effects, transitions and more. A plugin is a DLL or a folder with a plugin.json in the plugins folder.") }
                        FluxButton { text: qsTr("Open the plugins folder"); iconName: "folder"; compact: true; onClicked: Editor.openPluginsFolder() }
                        Hint {
                            color: win.restart ? Theme.warning : Theme.muted
                            text: win.restart ? qsTr("Restart Flux Vision for the changes to take effect.")
                                              : qsTr("After you add, remove, turn on or turn off a plugin, restart Flux Vision.")
                        }
                        Divider {}
                        Label { visible: Editor.plugins.length === 0; text: qsTr("No plugins.") }
                        Repeater {
                            model: Editor.plugins
                            delegate: Rectangle {
                                id: card
                                required property var modelData
                                property bool on: modelData.enabled
                                Layout.fillWidth: true
                                implicitHeight: cardLine.implicitHeight + 20
                                radius: Theme.r(6)
                                color: Theme.raised
                                border.color: Theme.border
                                RowLayout {
                                    id: cardLine
                                    anchors.fill: parent
                                    anchors.margins: 10
                                    spacing: 12
                                    FluxIcon {
                                        Layout.alignment: Qt.AlignTop
                                        name: "plugin"
                                        size: 24
                                        color: !card.on ? Theme.disabled : card.modelData.error ? Theme.warning : Theme.bright
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true
                                        spacing: 2
                                        RowLayout {
                                            Layout.fillWidth: true
                                            spacing: 8
                                            Label { text: card.modelData.title; color: card.on ? Theme.bright : Theme.muted; font.weight: Font.DemiBold }
                                            Hint { wrapMode: Text.NoWrap; elide: Text.ElideRight; text: [card.modelData.version, card.modelData.author].filter(t => t).join(" · ") }
                                        }
                                        Hint { visible: text !== ""; text: card.modelData.description || "" }
                                        Hint { visible: text !== ""; text: (card.modelData.offers || []).join(", ") }
                                        Hint { visible: text !== ""; color: Theme.warning; text: card.on ? card.modelData.error || "" : "" }
                                        Hint {
                                            visible: card.on !== card.modelData.enabled
                                            color: Theme.warning
                                            text: card.on ? qsTr("Turns on when Flux Vision restarts") : qsTr("Turns off when Flux Vision restarts")
                                        }
                                    }
                                    FluxSwitch {
                                        Layout.fillWidth: false
                                        checked: card.on
                                        onToggled: (on) => {
                                            card.on = on
                                            const off = Object.assign({}, win.values.pluginsDisabled || {})
                                            if (on) delete off[card.modelData.name]
                                            else off[card.modelData.name] = { title: card.modelData.title, version: card.modelData.version, author: card.modelData.author, description: card.modelData.description }
                                            AppSettings.setValue("pluginsDisabled", off)
                                            win.restart = true
                                        }
                                    }
                                }
                            }
                        }
                        Item { Layout.fillHeight: true }
                    }

                    /* About */
                    ColumnLayout {
                        spacing: 10
                        SettingsHeading { text: "Flux Vision" }
                        Label { text: qsTr("Version %1").arg(fluxVersion) }
                        Hint { text: qsTr("The video editor of Flux Suite") }
                        Divider {}
                        Label { text: qsTr("Data folder") }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            FormField { Layout.fillWidth: true; readOnly: true; text: AppSettings.dataFolder }
                            FluxButton { text: qsTr("Open"); iconName: "folder"; compact: true; onClicked: AppSettings.openDataFolder() }
                        }
                        Hint { text: qsTr("Themes, plugins, recovered projects and these settings.") }
                        Item { Layout.fillHeight: true }
                    }
                }
            }

            WindowFooter { message: win.restart ? qsTr("Takes effect when Flux Vision opens again.") : ""; onCloseClicked: win.close() }
        }
    }
}
