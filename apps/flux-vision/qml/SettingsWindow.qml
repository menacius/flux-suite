import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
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
        { key: "storage", icon: "folder", label: qsTr("Media cache") },
        { key: "keys", icon: "keyboard", label: qsTr("Keys") },
        { key: "plugins", icon: "plugin", label: qsTr("Plugins") },
        { key: "about", icon: "output", label: qsTr("About") }
    ]
    readonly property var values: AppSettings.values
    property bool restart: false
    property var devices: []
    /* The sounds kept on disk. */
    property var cacheSizes: ({})
    function gigabytes(bytes) { return bytes > 0 && bytes < 53687091 ? qsTr("%1 MB").arg(Math.max(1, Math.round(bytes / 1048576))) : qsTr("%1 GB").arg(((bytes || 0) / 1073741824).toLocaleString(Qt.locale(), "f", 1)) }
    property int cacheLimit: 20
    readonly property string cacheChosen: values.cacheFolder || ""
    property string cacheNow: "" /* the folder at work */
    onPageChanged: readCache()
    function readCache() {
        cacheSizes = Editor.cacheSizes()
        cacheLimit = Editor.cacheLimit()
        cacheNow = Editor.cacheFolder()
    }
    function setCacheFolder(folder) {
        Editor.setCacheFolder(folder)
        readCache()
    }
    property var microphones: []
    readonly property string engine: values.audioEngine || "wasapi"
    readonly property var sound: Editor.audioState
    onEngineChanged: readDevices()
    function readDevices() { devices = Editor.audioDevices(engine) }
    function openAt(key) {
        page = Math.max(0, pages.findIndex(p => p.key === key))
        readDevices()
        microphones = Editor.microphones()
        readCache()
        open()
    }

    FolderDialog {
        id: cacheDialog
        title: qsTr("Folder for the media cache")
        onAccepted: win.setCacheFolder(decodeURIComponent(selectedFolder.toString().replace(/^file:\/{3}/, "").replace(/^file:/, "")))
    }
    Timer { interval: 2000; repeat: true; running: win.visible && win.pages[win.page].key === "storage"; onTriggered: win.cacheSizes = Editor.cacheSizes() }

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
                            hint: qsTr("In its own file, once it has one. A copy for after a crash is always kept.")
                            checked: win.values.autosave === true
                            onToggled: (on) => AppSettings.setValue("autosave", on)
                        }
                        RowLayout {
                            spacing: 8
                            enabled: win.values.autosave === true
                            opacity: enabled ? 1 : 0.5
                            VisionLabel { text: qsTr("Every") }
                            FormNumberBox { implicitWidth: 60; value: win.values.autosaveMinutes || 5; from: 1; to: 120; onCommitted: (v) => AppSettings.setValue("autosaveMinutes", Math.round(v)) }
                            VisionLabel { text: qsTr("minutes, when something has changed") }
                        }
                        FluxSwitch {
                            text: qsTr("Open the window maximised")
                            checked: win.values.startMaximized !== false
                            onToggled: (on) => AppSettings.setValue("startMaximized", on)
                        }
                        FluxSwitch {
                            text: qsTr("Begin with the recent projects")
                            hint: qsTr("The start screen, when Flux Vision opens without a project.")
                            checked: win.values.startScreen !== false
                            onToggled: (on) => AppSettings.setValue("startScreen", on)
                        }
                        Divider {}
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            VisionLabel { text: qsTr("Language") }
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
                            VisionLabel { text: qsTr("Theme") }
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
                            VisionLabel { text: qsTr("Interface size") }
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
                            VisionLabel { text: qsTr("Audio engine") }
                            Choices {
                                options: [{ value: "wasapi", label: qsTr("Windows (WASAPI)") }, { value: "exclusive", label: qsTr("WASAPI exclusive") }, { value: "asio", label: "ASIO" }]
                                current: win.engine
                                onChosen: (value) => Editor.setAudioEngine(value)
                            }
                            Hint {
                                text: win.engine === "asio" ? qsTr("Straight to the driver of your sound card, with the least delay. It has to play at 48 kHz.")
                                    : win.engine === "exclusive" ? qsTr("The device plays Flux Vision only, without Windows' mixer. Other programs are not heard from it.")
                                    : qsTr("Through Windows' mixer, together with the other programs.")
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            VisionLabel { text: win.engine === "asio" ? qsTr("ASIO driver") : qsTr("Sound from") }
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
                                            selected: ((win.engine === "asio" ? win.values.asioDevice : win.values.audioDevice) || "") === modelData.id
                                            onClicked: Editor.setAudioDevice(modelData.id)
                                        }
                                    }
                                }
                            }
                        }
                        Hint { visible: win.engine === "asio" && win.devices.length === 0; text: qsTr("There is no ASIO driver on this computer. It comes with the sound card, from its maker.") }
                        SettingRow {
                            visible: win.engine === "asio" && (win.sound.outputs || []).length > 0
                            label: qsTr("Outputs")
                            SettingChoice {
                                Layout.fillWidth: true
                                iconName: "volume"
                                options: {
                                    const names = win.sound.outputs || [], list = []
                                    for (let i = 0; i < names.length; i += 2)
                                        list.push({ id: i, label: i + 1 < names.length ? (i + 1) + "-" + (i + 2) + "  " + names[i] + ", " + names[i + 1] : (i + 1) + "  " + names[i] })
                                    return list
                                }
                                value: String(win.values.asioOutput || 0)
                                onChosen: (id) => Editor.setAudioOutput(Number(id))
                            }
                            FluxButton { compact: true; text: qsTr("Driver settings…"); iconName: "settings"; onClicked: Editor.openAudioPanel() }
                        }
                        Hint {
                            color: win.sound.problem ? Theme.warning : Theme.muted
                            text: win.sound.problem ? (win.sound.open ? qsTr("%1. It plays through Windows instead.").arg(win.sound.problem) : win.sound.problem)
                                : win.sound.open ? qsTr("Playing with %1 samples of buffer, %2 ms of delay.").arg(win.sound.buffer).arg(Number(win.sound.latency).toFixed(1)) : ""
                            visible: text !== ""
                        }
                        SettingRow {
                            label: qsTr("Voice over microphone")
                            SettingChoice {
                                Layout.fillWidth: true
                                iconName: "audio-input"
                                options: win.microphones
                                value: win.values.recordDevice || ""
                                onChosen: (id) => AppSettings.setValue("recordDevice", id)
                            }
                        }
                        RowLayout {
                            spacing: 6
                            FluxButton { text: qsTr("Look for devices again"); iconName: "refresh"; compact: true; onClicked: { win.readDevices(); win.microphones = Editor.microphones() } }
                        }
                        Item { Layout.fillHeight: true }
                    }

                    /* Storage */
                    ColumnLayout {
                        spacing: 14
                        SettingsHeading { text: qsTr("Media cache"); where: qsTr("Flux Vision keeps the sound and the thumbnails of your media ready on disk, so that they open at once. They are made again when they are needed.") }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            VisionLabel { text: qsTr("Where it is kept") }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 6
                                FormField { Layout.fillWidth: true; readOnly: true; text: win.cacheNow.replace(/\//g, "\\"); onTextChanged: cursorPosition = 0 }
                                FluxButton { text: qsTr("Choose…"); iconName: "folder"; compact: true; onClicked: cacheDialog.open() }
                                FluxButton { text: qsTr("Open"); compact: true; onClicked: Editor.openCacheFolder() }
                                FluxButton { visible: win.cacheChosen !== ""; text: qsTr("The usual one"); compact: true; onClicked: win.setCacheFolder("") }
                            }
                            Hint {
                                readonly property bool missing: win.cacheChosen !== "" && !win.cacheNow.startsWith(win.cacheChosen)
                                color: missing ? Theme.warning : Theme.muted
                                text: missing ? qsTr("This folder could not be written to, so the usual one is used for now.")
                                              : qsTr("A fast disk with room is best. A change applies at once to what is loaded from now on, and the files in the folder before are deleted at the next start.")
                            }
                        }
                        Divider {}
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            VisionLabel { text: qsTr("At most") }
                            Choices {
                                options: [5, 10, 20, 50, 100, 200].map(v => ({ value: v, label: qsTr("%1 GB").arg(v) })).concat([{ value: 0, label: qsTr("No limit") }])
                                current: win.cacheLimit
                                onChosen: (value) => { Editor.setCacheLimit(value); win.readCache() }
                            }
                            Hint { text: qsTr("When there is more, what was used longest ago is deleted. The sounds of the open project stay, even if they need more than this. An hour of sound takes about 1.4 GB.") }
                        }
                        Divider {}
                        GridLayout {
                            columns: 2
                            columnSpacing: 24
                            rowSpacing: 4
                            Repeater {
                                model: [qsTr("Sound"), "sound", qsTr("Thumbnails"), "pictures", qsTr("Sound of graphics"), "graphics", qsTr("Proxies"), "proxies"]
                                delegate: VisionLabel {
                                    required property string modelData
                                    required property int index
                                    readonly property bool size: index % 2 === 1
                                    Layout.alignment: size ? Qt.AlignRight : Qt.AlignLeft
                                    color: size ? Theme.text : Theme.muted
                                    font.family: size ? Theme.monoFamily : Theme.fontFamily
                                    text: size ? win.gigabytes(win.cacheSizes[modelData]) : modelData
                                }
                            }
                        }
                        Hint { text: qsTr("Proxies do not count towards the limit. They are deleted from the project panel, by right-clicking their videos.") }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 10
                            VisionLabel { text: qsTr("Taken up now: %1").arg(win.gigabytes(win.cacheSizes.all)) }
                            FluxButton { text: qsTr("Delete what is not in use"); iconName: "fxm-delete"; compact: true; onClicked: { Editor.clearCache(); win.readCache() } }
                        }
                        Item { Layout.fillHeight: true }
                    }

                    /* Keys */
                    ColumnLayout {
                        spacing: 0
                        SettingsHeading { text: qsTr("Keys"); where: qsTr("They work in every window of docks too.") }
                        KeySettings { Layout.fillWidth: true; Layout.fillHeight: true }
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
                        VisionLabel { visible: Editor.plugins.length === 0; text: qsTr("No plugins.") }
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
                                            VisionLabel { text: card.modelData.title; color: card.on ? Theme.bright : Theme.muted; font.weight: Font.DemiBold }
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
                        VisionLabel { text: qsTr("Version %1").arg(fluxVersion) }
                        Hint { text: qsTr("The video editor of Flux Suite") }
                        Divider {}
                        VisionLabel { text: qsTr("Data folder") }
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
