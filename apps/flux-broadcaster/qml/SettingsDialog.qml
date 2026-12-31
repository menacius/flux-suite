import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings (the header's gear, or Ctrl+,): one place for what is not
 * edited in a dock. A window of its own: the program runs on behind it. Each page says where its settings are kept: the app
 * (settings.json), the scene collection or the profile. */
FluxWindow {
    id: dialog
    property HotkeyActions actions
    escapeCloses: !Hotkeys.capturing
    onClosed: Hotkeys.cancelCapture()
    signal resetLayoutRequested()
    signal restartRequested(bool safe)
    signal setupRequested()
    signal sourceSettingsRequested(int source)

    title: qsTr("Settings")
    width: 820
    height: 700
    minimumWidth: 640
    minimumHeight: 560
    /* The pictures of the displays need the engine's device; set before the
     * window is first shown. */
    Component.onCompleted: EngineController.adoptWindow(dialog)

    property int page: 0
    property int projectorTab: 0
    signal multiviewRequested()
    signal outputSettingsRequested(string id)
    /* In the order of the pages in the StackLayout below. */
    readonly property var pages: [
        { key: "general", icon: "settings", label: qsTr("General") },
        { key: "connection", icon: "stream", label: qsTr("Connection") },
        { key: "accounts", icon: "user-circle", label: qsTr("Accounts") },
        { key: "appearance", icon: "palette", label: qsTr("Appearance") },
        { key: "video", icon: "canvas-main", label: qsTr("Video") },
        { key: "3d", icon: "source-virtual-set", label: qsTr("3D") },
        { key: "audio", icon: "headphones", label: qsTr("Audio") },
        { key: "devices", icon: "source-camera", label: qsTr("Devices") },
        { key: "studio", icon: "transition", label: qsTr("Studio") },
        { key: "projectors", icon: "source-display", label: qsTr("Projectors") },
        { key: "teleprompter", icon: "teleprompter", label: qsTr("Teleprompter") },
        { key: "hotkeys", icon: "keyboard", label: qsTr("Hotkeys and layout") },
        { key: "graphics", icon: "source-title", label: qsTr("Graphics") },
        { key: "guides", icon: "view-grid", label: qsTr("Guides") },
        { key: "remote", icon: "api", label: qsTr("Remote control") },
        { key: "plugins", icon: "plugin", label: qsTr("Plugins") },
        { key: "about", icon: "output", label: qsTr("About") }
    ].concat(EngineController.pluginSettingsPages.map(p => ({ key: "plugin:" + p.plugin + "/" + p.id,
                                                              icon: p.icon, label: p.title })))
    function pageOf(key) { return Math.max(0, pages.findIndex(p => p.key === key)) }
    readonly property var values: AppSettings.values

    /* Video: edited here, applied with the button. */
    property int videoWidth: 1920
    property int videoHeight: 1080
    property int videoFps: 60
    property string videoError: ""
    function loadVideo() {
        const v = EngineController.video
        videoWidth = v.width; videoHeight = v.height; videoFps = v.fps
        videoError = ""
    }
    readonly property bool videoChanged: videoWidth !== EngineController.video.width
                                         || videoHeight !== EngineController.video.height
                                         || videoFps !== EngineController.video.fps

    property var devices: []
    onAboutToShow: {
        loadVideo()
        devicesPage.load()
        devices = OutputController.audioDevices("desktop")
    }

    component Heading: Text {
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.titleFontSize
        font.weight: Font.DemiBold
        bottomPadding: 2
    }
    component Where: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
        bottomPadding: 8
    }
    component Label: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        wrapMode: Text.WordWrap
    }
    component Hint: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
    }
    component Divider: Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
    component Toggle: FluxSwitch {}
    component Field: TextField {
        id: field
        implicitHeight: 28
        color: Theme.text
        selectedTextColor: Theme.bright
        selectionColor: Theme.selection
        selectByMouse: true
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        leftPadding: 8
        background: Rectangle { color: Theme.input; radius: Theme.r(4); border.color: field.activeFocus ? Theme.accent : Theme.border }
    }
    /* A row of choices, one picked. */
    component Choices: Row {
        id: choices
        property var options: []    // [{ value, label, disabled }]
        property var current
        signal chosen(var value)
        spacing: 4
        Repeater {
            model: choices.options
            delegate: Rectangle {
                id: choice
                required property var modelData
                readonly property bool picked: choices.current === modelData.value
                enabled: modelData.disabled !== true
                opacity: enabled ? 1 : 0.5
                width: choiceText.implicitWidth + 18
                height: 26
                radius: Theme.r(4)
                color: picked ? Theme.selection : choiceHover.hovered ? Theme.hover : Theme.button
                border.color: picked ? Theme.accent : Theme.border
                HoverHandler { id: choiceHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: choices.chosen(choice.modelData.value) }
                Text {
                    id: choiceText
                    anchors.centerIn: parent
                    text: choice.modelData.label
                    color: choice.picked ? Theme.bright : Theme.text
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSize
                }
            }
        }
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Folder for new recordings")
        currentFolder: "file:///" + (dialog.values.recordFolder || "")
        onAccepted: AppSettings.setValue("recordFolder", decodeURIComponent(selectedFolder.toString().replace(/^file:\/{3}/, "")))
    }

    FolderDialog {
        id: screenshotDialog
        title: qsTr("Folder for screenshots")
        onAccepted: AppSettings.setValue("screenshotFolder", decodeURIComponent(selectedFolder.toString().replace(/^file:\/{3}/, "")))
    }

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
                    model: dialog.pages
                    /* The page opened from elsewhere is in sight. */
                    currentIndex: dialog.page
                    onCurrentIndexChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                    onHeightChanged: positionViewAtIndex(currentIndex, ListView.Contain)
                    highlightFollowsCurrentItem: false
                    ScrollBar.vertical: ScrollBar { id: pageBar; policy: pageList.contentHeight > pageList.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
                    delegate: SelectableRow {
                        required property var modelData
                        required property int index
                        width: pageList.width - (pageBar.policy === ScrollBar.AlwaysOn ? 10 : 0)
                        iconName: modelData.icon
                        label: modelData.label
                        selected: dialog.page === index
                        onClicked: dialog.page = index
                    }
                }
            }
        }
        Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            /* A page taller than the window scrolls; one with a list of its
             * own fills it. */
            Flickable {
              id: pageScroll
              Layout.fillWidth: true
              Layout.fillHeight: true
              clip: true
              boundsBehavior: Flickable.StopAtBounds
              contentHeight: Math.max(height, stack.needed + 40)
              ScrollBar.vertical: ScrollBar {}
              Connections { target: dialog; function onPageChanged() { pageScroll.contentY = 0 } }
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
                currentIndex: dialog.page

                /* General */
                ColumnLayout {
                    spacing: 14
                    Heading { text: qsTr("General") }
                    Where { text: qsTr("Kept for the app, whatever the scene collection and profile.") }
                    Toggle {
                        text: qsTr("Ask before closing while an output runs")
                        hint: qsTr("Closing stops every stream, recording and replay buffer.")
                        checked: dialog.values.confirmExit === true
                        onToggled: (on) => AppSettings.setValue("confirmExit", on)
                    }
                    Toggle {
                        text: qsTr("Open the window maximised")
                        checked: dialog.values.startMaximized === true
                        onToggled: (on) => AppSettings.setValue("startMaximized", on)
                    }
                    Toggle {
                        text: qsTr("Full screen takes the other windows too")
                        hint: qsTr("When the main window goes full screen, the windows of docks do as well, each on its own screen; leaving it puts them back.")
                        checked: dialog.values.fullScreenDockWindows === true
                        onToggled: (on) => AppSettings.setValue("fullScreenDockWindows", on)
                    }
                    Toggle {
                        text: qsTr("Date and time in the status bar")
                        checked: dialog.values.statusClock === true
                        onToggled: (on) => AppSettings.setValue("statusClock", on)
                    }
                    Choices {
                        visible: dialog.values.statusClock === true
                        options: [{ value: false, label: qsTr("Always") }, { value: true, label: qsTr("Only in full screen") }]
                        current: dialog.values.statusClockFullScreenOnly === true
                        onChosen: (value) => AppSettings.setValue("statusClockFullScreenOnly", value)
                    }
                    Toggle {
                        text: qsTr("Never let the computer sleep")
                        hint: qsTr("While Flux Broadcaster runs, the computer does not go to sleep by itself and the screens stay on. Sleep chosen by hand still works.")
                        checked: dialog.values.keepAwake === true
                        onToggled: (on) => AppSettings.setValue("keepAwake", on)
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Setup wizard") }
                        Hint { text: qsTr("The questions of the first start again: video, stream, recording, sound and scenes. It starts from what you have now.") }
                        FluxButton { text: qsTr("Run the wizard…"); iconName: "star"; compact: true
                                     onClicked: dialog.setupRequested() }
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Safe mode") }
                        Hint {
                            text: fluxSafeMode
                                  ? qsTr("Flux Broadcaster is in safe mode: plugins, VST3 effects and browser docks are off.")
                                  : qsTr("Starts without plugins, VST3 effects and browser docks, to find which one causes trouble. Nothing is removed.")
                        }
                        FluxButton {
                            text: fluxSafeMode ? qsTr("Restart normally") : qsTr("Restart in safe mode")
                            iconName: "refresh"; compact: true
                            onClicked: dialog.restartRequested(!fluxSafeMode)
                        }
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Language") }
                        Choices {
                            options: Languages.available
                            current: dialog.values.language || ""
                            onChosen: (value) => AppSettings.setValue("language", value)
                        }
                        Hint {
                            text: Languages.resolve(dialog.values.language || "") !== Languages.current
                                  ? qsTr("Close and open Flux Broadcaster again to see it in this language.")
                                  : qsTr("System follows the language of Windows. A change applies from the next start.")
                        }
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        /* The button beside the title: the choices alone fill
                         * the width in some languages. */
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            Label { text: qsTr("Scene thumbnails are drawn again"); Layout.fillWidth: true }
                            FluxButton { text: qsTr("Refresh now"); iconName: "refresh"; compact: true
                                         onClicked: EngineController.refreshThumbnails() }
                        }
                        Choices {
                            options: [
                                { value: 0, label: qsTr("Live") },
                                { value: 1, label: qsTr("Every second") },
                                { value: 5, label: qsTr("Every 5 s") },
                                { value: 30, label: qsTr("Every 30 s") },
                                { value: -1, label: qsTr("Once, at start") }
                            ]
                            current: Number(dialog.values.thumbnailInterval || 0)
                            onChosen: (value) => AppSettings.setValue("thumbnailInterval", value)
                        }
                        Hint { text: qsTr("Live draws each scene in turn, a few times a second; less often costs the GPU less with many scenes. Once draws each scene when the app opens (and a new scene when it is made); Refresh now draws them all again.") }
                    }
                    Divider {}
                    Toggle {
                        text: qsTr("Unload hidden sources")
                        hint: qsTr("A source whose layers are all hidden (the eye off, in every scene) is closed: a camera or capture card is let go, a video or web page stops, and the CPU and GPU it took are freed. Showing it opens it again, which takes a moment (a camera up to a second or two). Graphics, nested scenes, sound sources and what the keyer or a stinger uses stay open.")
                        checked: dialog.values.unloadHiddenSources === true
                        onToggled: (on) => AppSettings.setValue("unloadHiddenSources", on)
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Folder for new recordings and replay buffers") }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Field {
                                Layout.fillWidth: true
                                readOnly: true
                                text: (dialog.values.recordFolder || "").replace(/\//g, "\\")
                            }
                            FluxButton { text: qsTr("Browse…"); compact: true; onClicked: folderDialog.open() }
                        }
                        Hint { text: qsTr("Outputs you already have keep their own folder (their settings).") }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Folder for screenshots") }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 6
                            Field {
                                Layout.fillWidth: true
                                readOnly: true
                                text: EngineController.screenshotFolder(dialog.values.screenshotFolder || "").replace(/\//g, "\\")
                            }
                            FluxButton { text: qsTr("Browse…"); compact: true; onClicked: screenshotDialog.open() }
                        }
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Label { text: qsTr("Scene collection “%1” · profile “%2”").arg(Workspace.collection).arg(Workspace.profile) }
                        Hint { text: qsTr("Switch and manage them from the two selectors under the name in the header.") }
                    }
                    Item { Layout.fillHeight: true }
                }

                /* Connection: what a stream does when the network fails it. */
                ColumnLayout {
                    id: connectionPage
                    spacing: 14
                    readonly property bool reconnects: dialog.values.reconnect === true
                    Heading { text: qsTr("Connection") }
                    Where { text: qsTr("Kept for the app, for every stream output.") }
                    Toggle {
                        text: qsTr("Reconnect when the connection is lost")
                        hint: qsTr("Off: the stream output stops.")
                        checked: connectionPage.reconnects
                        onToggled: (on) => AppSettings.setValue("reconnect", on)
                    }
                    NumberField {
                        wheelNeedsFocus: true
                        enabledEdit: connectionPage.reconnects
                        label: qsTr("Wait before each attempt")
                        suffix: qsTr("s"); from: 1; to: 60
                        value: dialog.values.reconnectDelay
                        onCommitted: (v) => AppSettings.setValue("reconnectDelay", Math.round(v))
                    }
                    NumberField {
                        wheelNeedsFocus: true
                        enabledEdit: connectionPage.reconnects
                        label: qsTr("Attempts in a row (0: no limit)")
                        from: 0; to: 1000
                        value: dialog.values.reconnectAttempts
                        onCommitted: (v) => AppSettings.setValue("reconnectAttempts", Math.round(v))
                    }
                    NumberField {
                        wheelNeedsFocus: true
                        label: qsTr("Lost after this long without an answer")
                        suffix: qsTr("s"); from: 3; to: 60
                        value: dialog.values.reconnectTimeout
                        onCommitted: (v) => AppSettings.setValue("reconnectTimeout", Math.round(v))
                    }
                    Hint { text: qsTr("These apply the next time a stream starts.") }
                    Divider {}
                    Toggle {
                        enabled: connectionPage.reconnects
                        text: qsTr("Reconnect when the connection stays poor")
                        hint: qsTr("Poor: frames are dropped, or much video waits to be sent. A reconnection interrupts the broadcast for a moment.")
                        checked: dialog.values.reconnectOnPoor === true
                        onToggled: (on) => AppSettings.setValue("reconnectOnPoor", on)
                    }
                    NumberField {
                        wheelNeedsFocus: true
                        enabledEdit: connectionPage.reconnects && dialog.values.reconnectOnPoor === true
                        label: qsTr("After being poor for")
                        suffix: qsTr("s"); from: 15; to: 600
                        value: dialog.values.reconnectPoorSeconds
                        onCommitted: (v) => AppSettings.setValue("reconnectPoorSeconds", Math.round(v))
                    }
                    Item { Layout.fillHeight: true }
                }

                /* Accounts */
                ColumnLayout {
                    id: accountsPage
                    spacing: 14
                    property int tab: 0
                    Heading { text: qsTr("Accounts") }
                    Where { text: qsTr("Kept with the profile “%1”: another profile has accounts of its own.").arg(Workspace.profile) }
                    FormTabs {
                        labels: [qsTr("Installed"), qsTr("Get more")]
                        current: accountsPage.tab
                        controlled: true
                        onPicked: (index) => accountsPage.tab = index
                    }
                    AccountsView {
                        visible: accountsPage.tab === 0
                        Layout.fillWidth: true
                        onGetMore: accountsPage.tab = 1
                        onOutputAdded: (id) => dialog.outputSettingsRequested(id)
                    }
                    ContentList {
                        visible: accountsPage.tab === 1
                        Layout.fillWidth: true
                        type: "connector"
                    }
                    Item { Layout.fillHeight: true }
                }

                /* Appearance */
                ColumnLayout {
                    id: appearancePage
                    spacing: 14
                    readonly property var scales: [0.8, 0.9, 1, 1.1, 1.25, 1.5, 1.75, 2]
                    property int tab: 0
                    Heading { text: qsTr("Appearance") }
                    Where { text: qsTr("Kept for the app, whatever the scene collection and profile.") }
                    FormTabs {
                        labels: [qsTr("Installed"), qsTr("Online themes")]
                        current: appearancePage.tab
                        controlled: true
                        onPicked: (index) => appearancePage.tab = index
                    }
                    ContentList {
                        visible: appearancePage.tab === 1
                        Layout.fillWidth: true
                        type: "theme"
                    }
                    ColumnLayout {
                        visible: appearancePage.tab === 0
                        Layout.fillWidth: true
                        spacing: 14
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
                        Text {
                            visible: Themes.error !== ""
                            Layout.fillWidth: true
                            text: Themes.error
                            color: Theme.warning
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                            wrapMode: Text.WordWrap
                        }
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
                            FluxButton { text: qsTr("Go Live"); iconName: "stream"; compact: true
                                         tone: Theme.accent; toneHover: Theme.accentHover }
                            FluxSwitch { checked: true }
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
                        RowLayout {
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
                            FluxButton { text: qsTr("Open the themes folder"); iconName: "folder"; compact: true
                                         onClicked: Themes.openFolder() }
                            Item { Layout.fillWidth: true }
                            FluxButton { text: qsTr("Read again"); iconName: "refresh"; compact: true
                                         onClicked: Themes.reload() }
                        }
                        Hint { text: qsTr("A theme of your own is a JSON file in the themes folder: its colours, fonts, the roundness of its corners and its icons (a folder of SVG files that replace those of the same name, and the width of their lines). It needs only what differs from the theme it extends; a copy has every value written out. A change shows as soon as the file is saved.") }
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
                            onChosen: (value) => Themes.setUiScale(value)
                        }
                        Hint {
                            text: Themes.scaleFromEnvironment
                                  ? qsTr("QT_SCALE_FACTOR is set (%1), and it decides the size instead.").arg(Themes.startupScale)
                                  : qsTr("Everything in the windows, on top of the display scale Windows has. Applies from the next start.")
                        }
                        Text {
                            visible: !Themes.scaleFromEnvironment && Math.abs(Themes.uiScale - Themes.startupScale) > 0.001
                            Layout.fillWidth: true
                            text: qsTr("Close and open Flux Broadcaster again for %1 %.").arg(Math.round(Themes.uiScale * 100))
                            color: Theme.warning
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                            wrapMode: Text.WordWrap
                        }
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Badges on dock tabs") }
                        Choices {
                            options: [{ value: "always", label: qsTr("Always") },
                                      { value: "hidden", label: qsTr("Only when the dock is not in front") }]
                            current: Themes.badgeMode
                            onChosen: (value) => Themes.badgeMode = value
                        }
                        Label { text: qsTr("Corner of the icon") }
                        Choices {
                            options: [{ value: "topLeft", label: qsTr("Top left") },
                                      { value: "topRight", label: qsTr("Top right") },
                                      { value: "bottomLeft", label: qsTr("Bottom left") },
                                      { value: "bottomRight", label: qsTr("Bottom right") }]
                            current: Themes.badgeCorner
                            onChosen: (value) => Themes.badgeCorner = value
                        }
                        Hint { text: qsTr("Dots that a plugin puts on its dock's tab, such as a call in progress.") }
                    }
                    }
                    Item { Layout.fillHeight: true }
                }

                /* Video */
                ColumnLayout {
                    spacing: 14
                    Heading { text: qsTr("Video") }
                    Where { text: qsTr("The main canvas and the frame rate, kept with the profile “%1”. Further canvases (a vertical one) are added above the monitors and kept with the scene collection.").arg(Workspace.profile) }
                    Label { text: qsTr("Canvas size") }
                    Choices {
                        options: [
                            { value: "1280x720", label: "1280 × 720" },
                            { value: "1920x1080", label: "1920 × 1080" },
                            { value: "2560x1440", label: "2560 × 1440" },
                            { value: "3840x2160", label: "3840 × 2160" }
                        ]
                        current: dialog.videoWidth + "x" + dialog.videoHeight
                        onChosen: (value) => {
                            const parts = value.split("x")
                            dialog.videoWidth = parseInt(parts[0])
                            dialog.videoHeight = parseInt(parts[1])
                        }
                    }
                    RowLayout {
                        spacing: 6
                        Field {
                            Layout.preferredWidth: 80
                            text: dialog.videoWidth
                            validator: IntValidator { bottom: 16; top: 7680 }
                            onEditingFinished: dialog.videoWidth = parseInt(text) || dialog.videoWidth
                        }
                        Label { text: "×" }
                        Field {
                            Layout.preferredWidth: 80
                            text: dialog.videoHeight
                            validator: IntValidator { bottom: 16; top: 4320 }
                            onEditingFinished: dialog.videoHeight = parseInt(text) || dialog.videoHeight
                        }
                        Hint { text: qsTr("pixels"); Layout.fillWidth: false }
                    }
                    Label { text: qsTr("Frame rate") }
                    Choices {
                        options: [24, 25, 30, 50, 60, 120].map(f => ({ value: f, label: f + " fps" }))
                        current: dialog.videoFps
                        onChosen: (value) => dialog.videoFps = value
                    }
                    RowLayout {
                        spacing: 8
                        FluxButton {
                            text: qsTr("Apply")
                            compact: true
                            enabled: dialog.videoChanged
                            tone: enabled ? Theme.accent : Theme.button
                            toneHover: Theme.accentHover
                            textColor: enabled ? Theme.onAccent : Theme.disabled
                            onClicked: dialog.videoError = EngineController.setVideo(dialog.videoWidth, dialog.videoHeight, dialog.videoFps)
                        }
                        FluxButton { text: qsTr("Undo"); compact: true; visible: dialog.videoChanged; onClicked: dialog.loadVideo() }
                        Text {
                            text: dialog.videoError
                            color: Theme.warning
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.smallFontSize
                        }
                    }
                    Hint { text: qsTr("Not while an output runs. Outputs set to their feed's own size follow the canvas.") }
                    Item { Layout.fillHeight: true }
                }

                /* 3D: as in Flux Motion's Preferences. */
                ColumnLayout {
                    spacing: 14
                    Heading { text: qsTr("3D") }
                    Where { text: qsTr("How ray traced virtual sets are drawn: the Virtual set source and the sets of Graphics. Kept for the app.") }
                    Toggle {
                        text: qsTr("Ray tracing in graphics virtual sets")
                        hint: qsTr("Virtual sets of Graphics are drawn with ray tracing: real shadows, reflections and bounced light. It needs a graphics card with ray tracing; off, or without one, they are drawn the older way, which costs the GPU less. The Virtual set source is always ray traced.")
                        checked: dialog.values.motionRayTracing !== false
                        onToggled: (on) => AppSettings.setValue("motionRayTracing", on)
                    }
                    Divider {}
                    Toggle {
                        readonly property bool available: GpuStatus.rtx && GpuStatus.reconstructionInstalled
                        text: qsTr("Ray Reconstruction (NVIDIA RTX)")
                        hint: !GpuStatus.rtx ? qsTr("Needs an NVIDIA RTX graphics card. Ray traced sets are cleaned of noise by the app's own denoiser.")
                            : !GpuStatus.reconstructionInstalled ? qsTr("Not installed: flux-ray-reconstruction.dll and nvngx_dlssd.dll are not beside the app. Ray traced sets are cleaned of noise by the app's own denoiser.")
                            : qsTr("While a camera moves in a ray traced set, NVIDIA's DLSS cleans the picture of noise instead of the app's own denoiser: sharper reflections and shadows. It is meant for newer cards (RTX 40 and 50); on older ones it takes much longer per frame. It uses more video memory for each camera and is ready a few seconds after it is turned on.")
                        enabled: available
                        checked: available && dialog.values.rayReconstruction === true
                        onToggled: (on) => AppSettings.setValue("rayReconstruction", on)
                    }
                    Divider {}
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Passes per frame in graphics virtual sets") }
                        Choices {
                            options: [1, 2, 3, 4].map(n => ({ value: n, label: String(n) }))
                            current: Number(dialog.values.rayPasses ?? 2)
                            onChosen: (value) => AppSettings.setValue("rayPasses", value)
                        }
                        Hint { text: qsTr("While a camera moves, each frame is ray traced this many times: more passes give less noise and cost the GPU more. A still picture only takes them until it is finished. With Ray Reconstruction or upscaling on, one pass is used.") }
                    }
                    Divider {}
                    ColumnLayout {
                        id: upscaling
                        readonly property bool dlss: GpuStatus.rtx && GpuStatus.dlssInstalled
                        readonly property string upscaler: dialog.values.upscaler || "off"
                        readonly property bool on: upscaler === "dlss" || upscaler === "fsr"
                        Layout.fillWidth: true
                        spacing: 6
                        Label { text: qsTr("Upscaling of ray traced sets") }
                        Choices {
                            options: [
                                { value: "off", label: qsTr("Off") },
                                { value: "dlss", label: qsTr("DLSS (NVIDIA RTX)"), disabled: !upscaling.dlss },
                                { value: "fsr", label: qsTr("FSR (any card)"), disabled: !GpuStatus.fsrInstalled }
                            ]
                            current: upscaling.upscaler
                            onChosen: (value) => AppSettings.setValue("upscaler", value)
                        }
                        Hint {
                            text: qsTr("Virtual sets are drawn with fewer pixels and brought to full size, which costs the GPU less; live pictures and the rest of the scene stay at full size. Once the camera rests, the picture sharpens to full detail.")
                                  + (!GpuStatus.rtx ? " " + qsTr("DLSS needs an NVIDIA RTX graphics card.")
                                     : !GpuStatus.dlssInstalled ? " " + qsTr("DLSS is not installed: flux-ray-reconstruction.dll and nvngx_dlss.dll are not beside the app.") : "")
                                  + (!GpuStatus.fsrInstalled ? " " + qsTr("FSR is not installed: amd_fidelityfx_dx12.dll is not beside the app.") : "")
                        }
                        Label { text: qsTr("Upscaling quality"); opacity: upscaling.on ? 1 : 0.5 }
                        Choices {
                            enabled: upscaling.on
                            opacity: enabled ? 1 : 0.5
                            options: [
                                { value: 0, label: qsTr("Full size") },
                                { value: 1, label: qsTr("Quality") },
                                { value: 2, label: qsTr("Balanced") },
                                { value: 3, label: qsTr("Performance") },
                                { value: 4, label: qsTr("Ultra performance") }
                            ]
                            current: Number(dialog.values.upscaleQuality ?? 1)
                            onChosen: (value) => AppSettings.setValue("upscaleQuality", value)
                        }
                        Hint {
                            readonly property var sizes: ["1920 × 1080", "1280 × 720", "1129 × 635", "960 × 540", "640 × 360"]
                            text: qsTr("A 1920 × 1080 set is drawn at %1. Full size only smooths the edges.").arg(sizes[Number(dialog.values.upscaleQuality ?? 1)])
                                  + (dialog.values.rayReconstruction === true && GpuStatus.rtx && GpuStatus.reconstructionInstalled
                                     ? " " + qsTr("With Ray Reconstruction on, it does the upscaling itself, at this quality.") : "")
                        }
                    }
                    Item { Layout.fillHeight: true }
                }

                /* Audio */
                ColumnLayout {
                    spacing: 10
                    Heading { text: qsTr("Audio") }
                    /* Sound heard in every scene: the usual desktop and microphone. */
                    Label { text: qsTr("Global audio sources") }
                    Where { text: qsTr("In every scene, kept with the scene collection “%1”. A scene's own sound is a source in the scene (Sources → Add → Audio input or output capture), or a camera's or window's.").arg(Workspace.collection) }
                    /* A Column: see MonitorDevices. */
                    Column {
                        id: globalList
                        Layout.fillWidth: true
                        spacing: 10
                        Repeater {
                            model: EngineController.globalAudio
                            delegate: SelectableRow {
                                required property var modelData
                                width: globalList.width
                                height: 32
                                iconName: modelData.icon
                                label: modelData.name
                                detail: modelData.status === qsTranslate("Engine", "Capturing") ? "" : modelData.status
                                onDoubleClicked: dialog.sourceSettingsRequested(modelData.source)
                                trailing: [
                                    FluxButton { iconName: "settings"; compact: true; tone: "transparent"
                                                 ToolTip.visible: hovered; ToolTip.text: qsTr("Device, volume and filters")
                                                 onClicked: dialog.sourceSettingsRequested(modelData.source) },
                                    FluxButton { iconName: "remove"; compact: true; tone: "transparent"
                                                 ToolTip.visible: hovered; ToolTip.text: qsTr("Remove")
                                                 onClicked: EngineController.removeGlobalAudio(modelData.source) }
                                ]
                            }
                        }
                    }
                    RowLayout {
                        spacing: 6
                        FluxButton { text: qsTr("Add desktop audio"); iconName: "audio-desktop"; compact: true
                                     onClicked: EngineController.addGlobalAudio("audio_output", "", "") }
                        FluxButton { text: qsTr("Add Mic/Aux"); iconName: "audio-input"; compact: true
                                     onClicked: EngineController.addGlobalAudio("audio_input", "", "") }
                    }
                    Item { Layout.preferredHeight: 6 }
                    NumberField {
                        wheelNeedsFocus: true
                        label: qsTr("Clear the mixer's peaks after")
                        suffix: qsTr("s"); from: 0; to: 3600
                        value: dialog.values.peakClearSeconds
                        onCommitted: (v) => AppSettings.setValue("peakClearSeconds", Math.round(v))
                    }
                    Hint { text: qsTr("The red mark of a channel that peaked goes out by itself, so long after its last peak. 0: only with a click on it, which always works too.") }
                    Item { Layout.preferredHeight: 6 }
                    Label { text: qsTr("Monitoring devices") }
                    Where { text: qsTr("Monitoring is kept with the profile “%1”. The same list is under the headphones button of the audio mixer.").arg(Workspace.profile) }
                    MonitorDevices { Layout.fillWidth: true }
                    Toggle {
                        text: qsTr("Monitor the master")
                        hint: qsTr("Every channel, as the outputs hear them (and the monitor-only ones).")
                        checked: OutputController.monitorMaster
                        onToggled: (on) => OutputController.monitorMaster = on
                    }
                    Toggle {
                        text: qsTr("Monitor the preview")
                        hint: qsTr("In studio mode, the sound of the preview scene's sources, before they go on air.")
                        checked: OutputController.monitorPreview
                        onToggled: (on) => OutputController.monitorPreview = on
                    }
                    Hint {
                        text: OutputController.monitorStatus === "" ? qsTr("Nothing is monitored now.")
                                                                    : qsTr("Monitoring: %1").arg(OutputController.monitorStatus)
                    }
                    Hint { text: qsTr("Each source's monitoring and devices are under its headphones in the mixer and in its audio settings; the master and the preview play on the first device. Audio is 48 kHz stereo.") }
                    Item { Layout.preferredHeight: 6 }
                    Label { text: qsTr("Virtual camera sound") }
                    SettingChoice {
                        iconName: "audio-desktop"
                        Layout.fillWidth: true
                        /* The first of the list is the default device: not offered. */
                        options: [{id: "", label: qsTr("Only the camera's own audio device")}].concat(
                                     OutputController.audioDevices("desktop").slice(1).map(d => ({id: d.id, label: d.name})))
                        value: OutputController.virtualCameraOutput
                        onChosen: (id) => OutputController.virtualCameraOutput = id
                    }
                    Hint { text: qsTr("The virtual camera sends the master. Programs that read DirectShow devices find it as “Flux Broadcaster Virtual Camera Audio”. Zoom, Teams, Discord and browsers only take a microphone: install a virtual audio cable, choose its input here and its output as the microphone there.") }
                    Item { Layout.fillHeight: true }
                }

                /* Devices: the user's names for cameras and sound devices, by
                 * their id. */
                ColumnLayout {
                    id: devicesPage
                    spacing: 10
                    property var sections: []
                    function load() {
                        sections = [
                            { title: qsTr("Cameras and capture cards"), icon: "source-camera",
                              list: EngineController.devices("camera") },
                            { title: qsTr("Audio inputs"), icon: "audio-input",
                              list: EngineController.devices("audio_input") },
                            { title: qsTr("Audio outputs"), icon: "audio-desktop",
                              list: EngineController.devices("audio_output") },
                            { title: qsTr("Not connected"), icon: "settings", missing: true,
                              list: EngineController.devices("missing") }
                        ]
                    }
                    function rename(id, name) {
                        EngineController.setDeviceName(id, name)
                        load()
                    }
                    /* A camera's symbolic link without the prefix and the class:
                     * bus, vendor, product and instance. Others as they are. */
                    function shortId(id) {
                        if (!id.startsWith("\\\\?\\"))
                            return id
                        const parts = id.substring(4).split("#")
                        return parts.length >= 3 ? parts.slice(0, 3).join("#") : id
                    }
                    Heading { text: qsTr("Devices") }
                    Where { text: qsTr("Kept for the app (settings.json): a name belongs to the device itself, whatever the scene collection.") }
                    RowLayout {
                        Layout.fillWidth: true
                        Hint { text: qsTr("Give a device a name of your own to tell identical ones apart, as two Cam Links or two USB microphones. The name shows in the device lists of sources, monitoring and health messages, and on new sources; sources still called by the old name take the new one. To find which is which, unplug one and press Refresh.") }
                        FluxButton { text: qsTr("Refresh"); iconName: "refresh"; compact: true; onClicked: devicesPage.load()
                                     Layout.alignment: Qt.AlignTop }
                    }
                    ScrollView {
                        /* With nothing of its own to scroll, the wheel is the page's. */
                        wheelEnabled: contentHeight > availableHeight + 1
                        id: devicesScroll
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        contentWidth: availableWidth
                        clip: true
                        Column {
                            id: deviceSections
                            width: devicesScroll.availableWidth
                            spacing: 18
                            Repeater {
                                model: devicesPage.sections
                                delegate: Column {
                                    id: section
                                    required property var modelData
                                    width: deviceSections.width
                                    spacing: 10
                                    visible: modelData.list.length > 0 || !modelData.missing
                                    Label { text: section.modelData.title; font.weight: Font.DemiBold }
                                    Hint {
                                        width: section.width
                                        visible: section.modelData.list.length === 0
                                        text: qsTr("None connected.")
                                    }
                                    Repeater {
                                        model: section.modelData.list
                                        delegate: ColumnLayout {
                                            id: deviceRow
                                            required property var modelData
                                            width: section.width
                                            spacing: 4
                                            RowLayout {
                                                Layout.fillWidth: true
                                                spacing: 8
                                                FluxIcon { visible: !section.modelData.missing
                                                           name: section.modelData.icon
                                                           size: 16
                                                           color: deviceRow.modelData.connected ? Theme.text : Theme.disabled }
                                                Field {
                                                    Layout.fillWidth: true
                                                    text: deviceRow.modelData.name
                                                    placeholderText: deviceRow.modelData.deviceName || qsTr("Name")
                                                    placeholderTextColor: Theme.muted
                                                    onEditingFinished: {
                                                        if (text.trim() !== (deviceRow.modelData.name || ""))
                                                            devicesPage.rename(deviceRow.modelData.id, text)
                                                    }
                                                }
                                                FluxButton {
                                                    visible: (deviceRow.modelData.name || "") !== ""
                                                    iconName: deviceRow.modelData.connected ? "refresh" : "remove"
                                                    compact: true; tone: "transparent"
                                                    ToolTip.visible: hovered
                                                    ToolTip.text: deviceRow.modelData.connected ? qsTr("Back to the device's own name")
                                                                                                : qsTr("Forget this name")
                                                    onClicked: devicesPage.rename(deviceRow.modelData.id, "")
                                                }
                                            }
                                            Hint {
                                                Layout.leftMargin: 24
                                                elide: Text.ElideMiddle
                                                wrapMode: Text.NoWrap
                                                text: (deviceRow.modelData.connected
                                                       ? qsTr("Device: %1").arg(deviceRow.modelData.deviceName) + " · "
                                                       : "") + devicesPage.shortId(deviceRow.modelData.id)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                /* Studio */
                ColumnLayout {
                    spacing: 14
                    Heading { text: qsTr("Studio") }
                    Where { text: qsTr("Kept with the scene collection “%1”.").arg(Workspace.collection) }
                    Toggle {
                        text: qsTr("Studio mode")
                        hint: qsTr("Edit the preview, then cut or transition it to the program.")
                        checked: EngineController.studioMode
                        onToggled: (on) => EngineController.studioMode = on
                    }
                    Toggle {
                        text: qsTr("Swap preview and program")
                        hint: qsTr("When the transition is over, the scene that left the program goes to the preview.")
                        checked: EngineController.swapScenes
                        onToggled: (on) => EngineController.swapScenes = on
                    }
                    RowLayout {
                        spacing: 8
                        Label { text: qsTr("Transition"); Layout.fillWidth: true }
                        FormChoice { iconName: "transition";
                            Layout.preferredWidth: 160
                            model: EngineController.transitions
                            textRole: "name"
                            currentIndex: EngineController.transitions.findIndex(t => t.id === EngineController.currentTransition)
                            onActivated: (i) => EngineController.currentTransition = EngineController.transitions[i].id
                        }
                    }
                    RowLayout {
                        spacing: 8
                        Label { text: qsTr("Transition duration"); Layout.fillWidth: true }
                        Field {
                            Layout.preferredWidth: 80
                            text: EngineController.transitionMs
                            validator: IntValidator { bottom: 0; top: 10000 }
                            onEditingFinished: EngineController.transitionMs = parseInt(text) || 0
                        }
                        Hint { text: "ms"; Layout.fillWidth: false }
                    }
                    Item { Layout.fillHeight: true }
                }

                /* Projectors */
                ColumnLayout {
                    spacing: 10
                    Heading { text: qsTr("Projectors") }
                    Where { text: qsTr("Kept for the app. Pick a display and give it something to show, or open a projector with the button or a right click on the program or preview monitor, or from a scene's menu.") }
                    ScreenSettings {
                        Layout.fillWidth: true
                        live: dialog.visible && dialog.page === dialog.pageOf("projectors")
                    }
                    FormTabs {
                        labels: [qsTr("Timers"), qsTr("Multiview"), qsTr("Options")]
                        current: dialog.projectorTab
                        controlled: true
                        onPicked: (index) => {
                            dialog.projectorTab = index
                            projectorScroll.ScrollBar.vertical.position = 0
                        }
                    }
                    Divider {}
                    ScrollView {
                        /* With nothing of its own to scroll, the wheel is the page's. */
                        wheelEnabled: contentHeight > availableHeight + 1
                        id: projectorScroll
                        /* As tall as the tab shown, not the longest one. */
                        contentHeight: projectorTabs.height
                        Layout.preferredHeight: contentHeight
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        contentWidth: availableWidth
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff

                        StackLayout {
                            id: projectorTabs
                            width: projectorScroll.availableWidth - 12
                            /* The shown tab's height, not the longest one's. */
                            height: currentIndex === 0 ? timersTab.implicitHeight
                                    : currentIndex === 1 ? multiviewTab.implicitHeight : optionsTab.implicitHeight
                            currentIndex: dialog.projectorTab
                            TimersSettings { id: timersTab }
                            MultiviewSettings { id: multiviewTab; onOpenRequested: dialog.multiviewRequested() }
                            ColumnLayout {
                                id: optionsTab
                                spacing: 14
                        Label { text: qsTr("Resolution") }
                        Choices {
                            options: [
                                { value: "", label: qsTr("Canvas") },
                                { value: "1280x720", label: "720p" },
                                { value: "1920x1080", label: "1080p" },
                                { value: "2560x1440", label: "1440p" },
                                { value: "3840x2160", label: "4K" }
                            ]
                            current: dialog.values.projectorResolution || ""
                            onChosen: (value) => AppSettings.setValue("projectorResolution", value)
                        }
                        Hint { text: qsTr("The size the picture is composited at; a vertical canvas is fitted inside it.") }
                        Label { text: qsTr("Frame rate") }
                        Choices {
                            options: [{ value: 0, label: qsTr("Canvas") }].concat(
                                         [60, 50, 30, 25, 24, 15].map(f => ({ value: f, label: f + " fps" })))
                            current: Number(dialog.values.projectorFps || 0)
                            onChosen: (value) => AppSettings.setValue("projectorFps", value)
                        }
                        Hint { text: qsTr("Never more than the canvas's own rate.") }
                        Divider {}
                        Toggle {
                            text: qsTr("Always on top")
                            checked: dialog.values.projectorOnTop === true
                            onToggled: (on) => AppSettings.setValue("projectorOnTop", on)
                        }
                        Toggle {
                            text: qsTr("Hide the mouse pointer on a full-screen projector")
                            checked: dialog.values.projectorHideCursor === true
                            onToggled: (on) => AppSettings.setValue("projectorHideCursor", on)
                        }
                        Toggle {
                            text: qsTr("Projector windows without a title bar")
                            hint: qsTr("Drag the picture to move the window.")
                            checked: dialog.values.projectorBorderless === true
                            onToggled: (on) => AppSettings.setValue("projectorBorderless", on)
                        }
                        Toggle {
                            text: qsTr("Open the projector windows again at the next start")
                            hint: qsTr("What a display shows full screen is kept above.")
                            checked: dialog.values.projectorRestore === true
                            onToggled: (on) => AppSettings.setValue("projectorRestore", on)
                        }
                            }
                        }
                    }
                }

                /* Teleprompter */
                ColumnLayout {
                    spacing: 10
                    Heading { text: qsTr("Teleprompter") }
                    Where { text: qsTr("Kept for the app. The script is each scene collection's own.") }
                    Item {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 150
                        PrompterView {
                            anchors.horizontalCenter: parent.horizontalCenter
                            height: parent.height
                            width: Math.min(parent.width, height * Teleprompter.aspect)
                        }
                    }
                    Divider {}
                    ScrollView {
                        /* With nothing of its own to scroll, the wheel is the page's. */
                        wheelEnabled: contentHeight > availableHeight + 1
                        id: prompterScroll
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        contentWidth: availableWidth
                        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                        TeleprompterSettings {
                            width: prompterScroll.availableWidth - 12
                            onProjectorsRequested: dialog.page = dialog.pageOf("projectors")
                        }
                    }
                }

                /* Hotkeys and layout */
                ColumnLayout {
                    spacing: 8
                    Heading { text: qsTr("Hotkeys and layout") }
                    HotkeySettings {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        actions: dialog.actions
                    }
                    Divider {}
                    RowLayout {
                        spacing: 8
                        Label { text: qsTr("Docks back where they started (named layouts are in the header's Layout menu)"); Layout.fillWidth: true }
                        FluxButton { text: qsTr("Reset the layout"); iconName: "refresh"; compact: true
                                     onClicked: dialog.resetLayoutRequested() }
                    }
                }

                /* Flux Motion */
                ColumnLayout {
                    spacing: 14
                    Heading { text: qsTr("Graphics") }
                    Where { text: qsTr("Graphics come from the Graphics editor's store, through its server.") }
                    Label {
                        Layout.fillWidth: true
                        text: EngineController.motionState === "loading" ? qsTr("Loading the graphics…")
                            : EngineController.motionState !== "" ? EngineController.motionState
                            : qsTr("%n graphic(s)", "", EngineController.motionTitles.length)
                    }
                    RowLayout {
                        spacing: 8
                        FluxButton { text: qsTr("Reload the graphics"); iconName: "refresh"; compact: true
                                     onClicked: EngineController.refreshMotionTitles() }
                    }
                    Hint { text: qsTr("Its log is %TEMP%\\flux-broadcaster-motion.log.") }
                    Item { Layout.fillHeight: true }
                }

                /* Guides */
                GuidesSettings {}

                /* Remote control */
                ColumnLayout {
                    id: remotePage
                    spacing: 12
                    property bool showPassword: false
                    readonly property string password: dialog.values.remotePassword || ""
                    Heading { text: qsTr("Remote control") }
                    Where { text: qsTr("Kept for the app. Stream Deck, Bitfocus Companion, Touch Portal and scripts made for OBS connect as they would to obs-websocket 5.") }
                    Hint {
                        visible: RemoteServer.overridden
                        color: Theme.warning
                        text: qsTr("FLUX_BROADCASTER_REMOTE sets the port and password for this run; the settings below apply next time.")
                    }
                    Toggle {
                        text: qsTr("Accept remote control (WebSocket)")
                        hint: qsTr("Anyone who can reach this computer on the port, and knows the password, can switch scenes and start or stop outputs.")
                        checked: dialog.values.remoteEnabled === true
                        onToggled: (on) => AppSettings.setValue("remoteEnabled", on)
                    }
                    RowLayout {
                        spacing: 8
                        Label { text: qsTr("Port") }
                        Field {
                            Layout.preferredWidth: 90
                            text: dialog.values.remotePort
                            validator: IntValidator { bottom: 1024; top: 65535 }
                            onEditingFinished: if (acceptableInput) AppSettings.setValue("remotePort", parseInt(text))
                        }
                        Hint {
                            Layout.fillWidth: true
                            color: RemoteServer.error !== "" ? Theme.warning : Theme.muted
                            text: RemoteServer.error !== "" ? RemoteServer.error
                                : RemoteServer.running ? qsTr("Listening on port %1 · %n client(s) connected", "", RemoteServer.clients).arg(RemoteServer.port)
                                : qsTr("Off")
                        }
                    }
                    Divider {}
                    Toggle {
                        text: qsTr("Require a password")
                        hint: qsTr("Turn off only on a network you trust.")
                        checked: dialog.values.remoteAuth === true
                        onToggled: (on) => AppSettings.setValue("remoteAuth", on)
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        enabled: dialog.values.remoteAuth === true
                        opacity: enabled ? 1 : 0.5
                        Label { text: qsTr("Password") }
                        Field {
                            id: passwordField
                            Layout.fillWidth: true
                            readOnly: true
                            text: remotePage.password
                            echoMode: remotePage.showPassword ? TextInput.Normal : TextInput.Password
                        }
                        FluxButton {
                            text: remotePage.showPassword ? qsTr("Hide") : qsTr("Show")
                            compact: true
                            onClicked: remotePage.showPassword = !remotePage.showPassword
                        }
                        FluxButton {
                            text: qsTr("Copy")
                            compact: true
                            onClicked: { copyHelper.text = remotePage.password; copyHelper.selectAll(); copyHelper.copy() }
                        }
                        FluxButton {
                            text: qsTr("New password")
                            iconName: "refresh"
                            compact: true
                            onClicked: RemoteServer.newPassword()
                        }
                        TextInput { id: copyHelper; visible: false }
                    }
                    Hint { text: qsTr("A new password takes effect for the next connection; clients already connected stay.") }
                    Divider {}
                    Label { text: qsTr("Connect to") }
                    Repeater {
                        model: RemoteServer.addresses
                        delegate: Text {
                            required property string modelData
                            text: "ws://" + modelData + ":" + (dialog.values.remotePort || 4455)
                            color: Theme.text
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.fontSize
                        }
                    }
                    Hint { text: qsTr("or ws://localhost:%1 on this computer. The requests are listed in the Flux Suite docs (FLUX_BROADCASTER_REMOTE_API.md).").arg(dialog.values.remotePort || 4455) }
                    Item { Layout.fillHeight: true }
                }

                /* Plugins */
                ColumnLayout {
                    id: pluginsPage
                    spacing: 10
                    property var list: []
                    property string log: ""
                    function refresh() { list = EngineController.plugins(); log = EngineController.pluginLog() }
                    Component.onCompleted: refresh()
                    property int tab: 0
                    Heading { text: qsTr("Plugins") }
                    FormTabs {
                        labels: [qsTr("Installed"), qsTr("Online plugins")]
                        current: pluginsPage.tab
                        controlled: true
                        onPicked: (index) => { pluginsPage.tab = index; pluginsPage.refresh() }
                    }
                    ContentList {
                        visible: pluginsPage.tab === 1
                        Layout.fillWidth: true
                        type: "plugin"
                    }
                    Item { Layout.fillHeight: true; visible: pluginsPage.tab === 1 }
                    ColumnLayout {
                        visible: pluginsPage.tab === 0
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        spacing: 10
                    Where { text: qsTr("DLLs in the plugins folder of the data folder, or next to the program, load at start-up. They add sources, filters, docks and remote control requests (the Flux Broadcaster plugin SDK, a C interface). One that is off is not loaded.") }
                    RowLayout {
                        spacing: 6
                        FluxButton { text: qsTr("Open the plugins folder"); iconName: "folder"; compact: true
                                     onClicked: EngineController.openPluginsFolder() }
                        FluxButton { text: qsTr("Refresh"); iconName: "refresh"; compact: true; onClicked: pluginsPage.refresh() }
                    }
                    Hint {
                        readonly property bool waiting: pluginsPage.list.some(p => p.restart)
                        color: waiting ? Theme.warning : Theme.muted
                        text: waiting ? qsTr("Restart Flux Broadcaster for the changes to take effect.")
                                      : qsTr("After you add, remove, turn on or turn off a plugin, restart Flux Broadcaster.")
                    }
                    Divider {}
                    Label { visible: pluginsPage.list.length === 0; text: qsTr("No plugins.") }
                    Repeater {
                        model: pluginsPage.list
                        delegate: Rectangle {
                            id: pluginRow
                            required property var modelData
                            readonly property bool failed: !modelData.loaded && modelData.enabled && !modelData.restart
                            Layout.fillWidth: true
                            implicitHeight: pluginLine.implicitHeight + 20
                            radius: Theme.r(6)
                            color: Theme.raised
                            border.color: Theme.border
                            RowLayout {
                                id: pluginLine
                                anchors.fill: parent
                                anchors.margins: 10
                                spacing: 12
                                FluxIcon {
                                    Layout.alignment: Qt.AlignTop
                                    name: pluginRow.modelData.icon
                                    size: 24
                                    color: !pluginRow.modelData.enabled ? Theme.disabled
                                         : pluginRow.failed ? Theme.warning : Theme.bright
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8
                                        Label {
                                            text: pluginRow.modelData.title
                                            color: pluginRow.modelData.enabled ? Theme.bright : Theme.muted
                                            font.weight: Font.DemiBold
                                        }
                                        Hint {
                                            wrapMode: Text.NoWrap
                                            elide: Text.ElideRight
                                            text: [pluginRow.modelData.version, pluginRow.modelData.author]
                                                  .filter(t => t !== "").join(" · ")
                                        }
                                    }
                                    Hint { visible: text !== ""; text: pluginRow.modelData.description }
                                    Hint { visible: text !== ""; text: pluginRow.modelData.offers }
                                    Hint { visible: pluginRow.failed; color: Theme.warning; text: pluginRow.modelData.error }
                                    Hint {
                                        visible: pluginRow.modelData.restart
                                        color: Theme.warning
                                        text: pluginRow.modelData.enabled ? qsTr("Turns on when Flux Broadcaster restarts")
                                                                          : qsTr("Turns off when Flux Broadcaster restarts")
                                    }
                                    Hint {
                                        wrapMode: Text.NoWrap
                                        elide: Text.ElideMiddle
                                        color: Theme.disabled
                                        text: pluginRow.modelData.path
                                    }
                                }
                                FluxButton {
                                    visible: pluginRow.modelData.settingsKey !== ""
                                    iconName: "settings"
                                    compact: true
                                    tone: "transparent"
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Settings")
                                    onClicked: dialog.page = dialog.pageOf(pluginRow.modelData.settingsKey)
                                }
                                FluxSwitch {
                                    Layout.fillWidth: false
                                    checked: pluginRow.modelData.enabled
                                    onToggled: (on) => {
                                        EngineController.setPluginEnabled(pluginRow.modelData.name, on)
                                        Qt.callLater(pluginsPage.refresh)
                                    }
                                }
                            }
                        }
                    }
                    Divider { visible: pluginsPage.log !== "" }
                    Label { visible: pluginsPage.log !== ""; text: qsTr("Log") }
                    ScrollView {
                        /* With nothing of its own to scroll, the wheel is the page's. */
                        wheelEnabled: contentHeight > availableHeight + 1
                        visible: pluginsPage.log !== ""
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        TextArea {
                            readOnly: true
                            text: pluginsPage.log
                            color: Theme.muted
                            font.family: Theme.monoFamily
                            font.pixelSize: Theme.smallFontSize
                            wrapMode: TextArea.Wrap
                            background: null
                        }
                    }
                    Item { Layout.fillHeight: true; visible: pluginsPage.log === "" }
                    }
                }

                /* About */
                ColumnLayout {
                    spacing: 10
                    Heading { text: "Flux Broadcaster" }
                    Label { text: fluxDevelopmentVersion ? qsTr("Version %1 · Development Version %2").arg(fluxVersion).arg(fluxDevelopmentVersion)
                                                         : qsTr("Version %1").arg(fluxVersion) }
                    Hint { text: (EngineController.stats.adapter || "") + (EngineController.stats.debugLayer ? " · D3D12 debug layer" : "") }
                    Divider {}
                    Label { text: qsTr("Data folder") }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Field { Layout.fillWidth: true; readOnly: true; text: AppSettings.dataFolder }
                        FluxButton { text: qsTr("Open"); iconName: "folder"; compact: true; onClicked: AppSettings.openDataFolder() }
                    }
                    Hint { text: qsTr("Scene collections, profiles, layouts and these settings.") }
                    Item { Layout.fillHeight: true }
                }

                /* The plugins' own pages, last, as in `pages`. */
                Repeater {
                    model: EngineController.pluginSettingsPages
                    delegate: PluginSettingsView {
                        required property var modelData
                        info: modelData
                    }
                }
              }
            }

            WindowFooter { onCloseClicked: dialog.close() }
        }
    }
}
