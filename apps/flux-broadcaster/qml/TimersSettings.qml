import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Flux.Broadcaster

/* Settings → Projectors → Timers: the timers drawn on projectors, for the
 * crew. They are never on the program or in an output. */
ColumnLayout {
    id: page
    spacing: 8

    readonly property var values: AppSettings.values
    readonly property var places: [
        { id: "top-left", label: qsTr("Top left") }, { id: "top", label: qsTr("Top") },
        { id: "top-right", label: qsTr("Top right") }, { id: "left", label: qsTr("Left") },
        { id: "center", label: qsTr("Centre") }, { id: "right", label: qsTr("Right") },
        { id: "bottom-left", label: qsTr("Bottom left") }, { id: "bottom", label: qsTr("Bottom") },
        { id: "bottom-right", label: qsTr("Bottom right") }
    ]

    component Title: Text {
        color: Theme.bright
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
        topPadding: 8
    }
    component Toggle: FluxSwitch {
        property string key
        checked: AppSettings.values[key] === true
        onToggled: (on) => AppSettings.setValue(key, on)
    }
    component Number_: NumberField {
        wheelNeedsFocus: true
        property string key
        value: Number(AppSettings.values[key])
        onCommitted: (v) => AppSettings.setValue(key, Math.max(0, Math.round(v)))
    }
    component Swatch: Rectangle {
        id: swatch
        property string key
        property string label
        implicitWidth: 60
        implicitHeight: 26
        radius: Theme.r(4)
        color: AppSettings.values[key]
        border.color: Theme.borderStrong
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        FluxColorPopup { id: colorPopup }
        TapHandler {
            onTapped: colorPopup.choose(swatch, AppSettings.values[swatch.key],
                                        (c) => AppSettings.setValue(swatch.key, c.toString()), false, swatch.label)
        }
    }
    /* A value's switch, place and distance from the edges. */
    component Value: ColumnLayout {
        id: value
        property string text
        property string show
        property string place
        property string distance
        property var places
        Layout.fillWidth: true
        spacing: 4
        Toggle { text: value.text; key: value.show }
        RowLayout {
            spacing: 8
            enabled: AppSettings.values[value.show] === true
            opacity: enabled ? 1 : 0.5
            FormChoice { iconName: "source-display";
                Layout.preferredWidth: 150
                model: value.places
                textRole: "label"
                currentIndex: (value.places || []).findIndex(p => p.id === AppSettings.values[value.place])
                onActivated: (i) => AppSettings.setValue(value.place, value.places[i].id)
            }
            Number_ { compact: true; key: value.distance; suffix: "px"; Layout.preferredWidth: 100 }
        }
    }

    Toggle {
        text: qsTr("Show timers on projectors")
        hint: qsTr("For the crew: never on the program or in an output. Each display above has its own Timers switch.")
        key: "timersEnabled"
    }
    FormCheck {
        text: qsTr("Also on projector windows")
        checked: Screens.timersOn("windows")
        onToggled: Screens.setTimersOn("windows", checked)
    }

    Title { text: qsTr("Values") }
    Value {
        text: qsTr("Streaming time"); show: "timersShowStreaming"
        place: "timersStreamingPosition"; distance: "timersStreamingOffset"; places: page.places
    }
    Value {
        text: qsTr("Recording time"); show: "timersShowRecording"
        place: "timersRecordingPosition"; distance: "timersRecordingOffset"; places: page.places
    }
    Value {
        text: qsTr("Media elapsed time"); show: "timersShowMediaElapsed"
        place: "timersElapsedPosition"; distance: "timersElapsedOffset"; places: page.places
    }
    Value {
        text: qsTr("Media remaining time"); show: "timersShowMediaRemaining"
        place: "timersRemainingPosition"; distance: "timersRemainingOffset"; places: page.places
    }
    FormHint {
        Layout.fillWidth: true
        text: qsTr("Media times are of a file with “Time on projectors” on in its source settings, on the program or cued in the preview (then in italics).")
    }
    Toggle { text: qsTr("Media times only while the file plays on the program"); key: "timersMediaOnlyPlaying" }

    Title { text: qsTr("Look") }
    SettingRow {
        label: qsTr("Font")
        FormChoice { iconName: "text";
            Layout.preferredWidth: 220
            model: Qt.fontFamilies()
            currentIndex: model.indexOf(page.values.timersFont)
            onActivated: (i) => AppSettings.setValue("timersFont", model[i])
        }
        Number_ { compact: true; key: "timersFontSize"; suffix: "pt"; Layout.preferredWidth: 90 }
    }
    SettingRow {
        label: qsTr("Text colour")
        Swatch { key: "timersTextColor"; label: qsTr("Text colour") }
    }
    SettingRow {
        label: qsTr("Background")
        Swatch { key: "timersBackgroundColor"; label: qsTr("Background") }
        Number_ { compact: true; key: "timersBackgroundOpacity"; suffix: "/255"; Layout.preferredWidth: 100 }
    }
    SettingRow {
        label: qsTr("Padding")
        Number_ { compact: true; key: "timersPadding"; suffix: "px"; Layout.preferredWidth: 100 }
    }

    Title { text: qsTr("Media end warning") }
    SettingRow {
        label: qsTr("Before the end")
        Number_ { compact: true; key: "timersMediaWarningSeconds"; suffix: "s"; Layout.preferredWidth: 100 }
        FormHint { text: qsTr("0: no warning. The media times blink.") }
    }
    SettingRow {
        label: qsTr("Background")
        Swatch { key: "timersMediaWarningColor"; label: qsTr("Warning background") }
        Number_ { compact: true; key: "timersMediaWarningOpacity"; suffix: "/255"; Layout.preferredWidth: 100 }
    }

    Title { text: qsTr("Stream and recording time warning") }
    Toggle { text: qsTr("Warn on the streaming time"); key: "timersTimeWarningStreaming" }
    Toggle { text: qsTr("Warn on the recording time"); key: "timersTimeWarningRecording" }
    SettingRow {
        label: qsTr("Every")
        FormField {
            Layout.preferredWidth: 110
            text: ProjectorTimers.timeText(Number(page.values.timersTimeWarningInterval))
            placeholderText: "HH:MM:SS"
            onEditingFinished: {
                const seconds = ProjectorTimers.timeSeconds(text)
                if (seconds >= 0) AppSettings.setValue("timersTimeWarningInterval", seconds)
                else text = ProjectorTimers.timeText(Number(page.values.timersTimeWarningInterval))
            }
        }
        FormHint { text: qsTr("HH:MM:SS") }
    }
    SettingRow {
        label: qsTr("For")
        Number_ { compact: true; key: "timersTimeWarningDuration"; suffix: "s"; Layout.preferredWidth: 100 }
    }
    SettingRow {
        label: qsTr("Background")
        Swatch { key: "timersTimeWarningColor"; label: qsTr("Warning background") }
        Number_ { compact: true; key: "timersTimeWarningOpacity"; suffix: "/255"; Layout.preferredWidth: 100 }
    }
}
