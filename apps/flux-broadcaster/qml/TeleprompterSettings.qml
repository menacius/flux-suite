import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings → Teleprompter. Which display shows it is under Projectors. */
ColumnLayout {
    id: page
    spacing: 8

    readonly property var values: Teleprompter.values
    signal projectorsRequested()

    component Title: Text {
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
        topPadding: 8
    }
    component Toggle: FluxSwitch {
        property string key
        checked: Teleprompter.values[key] === true
        onToggled: (on) => Teleprompter.setValue(key, on)
    }
    component Number_: NumberField {
        wheelNeedsFocus: true
        property string key
        compact: true
        Layout.preferredWidth: 110
        value: Number(Teleprompter.values[key])
        onCommitted: (v) => Teleprompter.setValue(key, v)
    }
    component Choice: FormChoice {
        property string key
        property var options: []
        Layout.preferredWidth: 160
        model: options
        textRole: "label"
        currentIndex: options.findIndex(o => o.id === Teleprompter.values[key])
        onActivated: (i) => Teleprompter.setValue(key, options[i].id)
    }
    component Swatch: Rectangle {
        id: swatch
        property string key
        property string label
        implicitWidth: 60
        implicitHeight: 26
        radius: Theme.r(4)
        color: Teleprompter.values[key]
        border.color: Theme.borderStrong
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        FluxColorPopup { id: colorPopup }
        TapHandler {
            onTapped: colorPopup.choose(swatch, Teleprompter.values[swatch.key],
                                        (c) => Teleprompter.setValue(swatch.key, c.toString()), false, swatch.label)
        }
    }

    Title { text: qsTr("Text") }
    SettingRow {
        label: qsTr("Font")
        FormChoice { iconName: "text";
            Layout.preferredWidth: 220
            model: Qt.fontFamilies()
            currentIndex: model.indexOf(page.values.fontFamily)
            onActivated: (i) => Teleprompter.setValue("fontFamily", model[i])
        }
        Number_ { key: "fontSize"; suffix: "px" }
    }
    SettingRow {
        label: qsTr("Line spacing")
        FormField {
            Layout.preferredWidth: 80
            text: Number(page.values.lineSpacing).toFixed(2)
            validator: DoubleValidator { bottom: 0.75; top: 3; decimals: 2; locale: "C"
                                         notation: DoubleValidator.StandardNotation }
            onEditingFinished: Teleprompter.setValue("lineSpacing", Number(text))
        }
        FormHint { text: qsTr("times the font's own") }
    }
    SettingRow { label: qsTr("Paragraph gap"); Number_ { key: "paragraphSpacing"; suffix: "px" } }
    SettingRow { label: qsTr("Side margins"); Number_ { key: "margin"; suffix: "px" } }
    SettingRow {
        label: qsTr("Alignment")
        Choice { icons: ["arrow-left", "center-h", "arrow-right"];
            key: "horizontalAlign"
            options: [{ id: "left", label: qsTr("Left") }, { id: "center", label: qsTr("Centre") },
                      { id: "right", label: qsTr("Right") }]
        }
        Choice { icons: ["arrow-up", "center-v", "arrow-down"];
            key: "verticalAlign"
            enabled: page.values.indicator !== true
            options: [{ id: "top", label: qsTr("Top") }, { id: "center", label: qsTr("Middle") },
                      { id: "bottom", label: qsTr("Bottom") }]
        }
    }
    SettingRow {
        label: qsTr("Colours")
        Swatch { key: "textColor"; label: qsTr("Text colour") }
        Swatch { key: "backgroundColor"; label: qsTr("Background") }
    }
    FormHint {
        Layout.fillWidth: true
        text: qsTr("Sizes and speed are those of a 1080p screen and grow with the display. Top, middle and bottom place a script shorter than the screen, without the reading line.")
    }

    Title { text: qsTr("Screen") }
    RowLayout {
        Layout.fillWidth: true
        spacing: 8
        FormHint { Layout.fillWidth: true; text: qsTr("Which display shows the teleprompter is chosen under Projectors.") }
        FluxButton { compact: true; text: qsTr("Choose the display"); iconName: "source-display"
                     onClicked: page.projectorsRequested() }
    }
    Toggle { text: qsTr("Mirror horizontally"); hint: qsTr("For autocue glass."); key: "mirror" }
    Toggle { text: qsTr("Flip vertically"); key: "flip" }
    Toggle { text: qsTr("Reading line in the middle"); key: "indicator" }
    Toggle { text: qsTr("Progress bar"); key: "progressBar" }
    SettingRow {
        visible: page.values.progressBar === true
        label: qsTr("Bar")
        Choice { icons: ["arrow-left", "arrow-right"];
            key: "progressSide"
            options: [{ id: "left", label: qsTr("Left edge") }, { id: "right", label: qsTr("Right edge") }]
        }
        Number_ { key: "progressThickness"; suffix: "px" }
        Swatch { key: "progressColor"; label: qsTr("Progress bar") }
    }
    Toggle { text: qsTr("Information overlay"); key: "overlay" }
    ColumnLayout {
        visible: page.values.overlay === true
        Layout.fillWidth: true
        spacing: 6
        SettingRow {
            label: qsTr("Overlay place")
            Choice { iconName: "center";
                key: "overlayPosition"
                options: [{ id: "top-left", label: qsTr("Top left") }, { id: "top", label: qsTr("Top") },
                          { id: "top-right", label: qsTr("Top right") },
                          { id: "bottom-left", label: qsTr("Bottom left") }, { id: "bottom", label: qsTr("Bottom") },
                          { id: "bottom-right", label: qsTr("Bottom right") }]
            }
        }
        Toggle { text: qsTr("Title"); key: "overlayTitle" }
        Toggle { text: qsTr("Playing or paused"); key: "overlayState" }
        Toggle { text: qsTr("Speed"); key: "overlaySpeed" }
        Toggle { text: qsTr("Progress"); key: "overlayProgress" }
    }

    Title { text: qsTr("Pause with the microphone") }
    SettingRow {
        label: qsTr("Microphone")
        FormChoice { iconName: "text";
            Layout.preferredWidth: 260
            property var names: []
            function read() { names = Teleprompter.audioInputs() }
            Component.onCompleted: read()
            onPressedChanged: if (pressed) read()
            model: [qsTr("Off")].concat(names)
            currentIndex: page.values.micSource === "" ? 0 : names.indexOf(page.values.micSource) + 1
            displayText: page.values.micSource === "" ? qsTr("Off") : page.values.micSource
            onActivated: (i) => Teleprompter.setValue("micSource", i === 0 ? "" : names[i - 1])
        }
    }
    FormHint {
        Layout.fillWidth: true
        text: qsTr("The text pauses while this audio input is muted or not in the program. Play still starts it by hand.")
    }
    Toggle { text: qsTr("Go on when the microphone is back"); key: "micResume" }
    SettingRow {
        visible: page.values.micResume === true
        label: qsTr("After")
        Number_ { key: "micDelay"; suffix: "s" }
    }

    Title { text: qsTr("Remote control") }
    Toggle {
        text: qsTr("Allow remote control on the network")
        hint: qsTr("Works with the Remote for Flux Broadcaster Teleprompter app for Android. Anyone on the network with the token can control the teleprompter.")
        key: "remoteEnabled"
    }
    SettingRow {
        visible: page.values.remoteEnabled === true
        label: qsTr("Token")
        FormField { Layout.preferredWidth: 100; readOnly: true; text: page.values.remoteToken }
        FluxButton { compact: true; text: qsTr("New token"); iconName: "refresh"
                     onClicked: Teleprompter.newRemoteToken() }
    }
    FormHint {
        visible: page.values.remoteEnabled === true
        Layout.fillWidth: true
        text: Teleprompter.remoteStatus
    }
}
