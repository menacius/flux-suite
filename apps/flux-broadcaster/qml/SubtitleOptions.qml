import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import Flux.Broadcaster

/* A media source's subtitles (Source settings → Subtitles): which file, how
 * it is read, how it looks and where it goes. */
ColumnLayout {
    id: root
    property var settings: ({})
    property var media: ({})
    /* A playlist takes only the files beside its items. */
    property bool playlist: false
    signal changed(string key, string value)
    spacing: 8

    readonly property bool shown: settings.subtitles !== "0"
    readonly property var tracks: media.subtitleTracks || []
    function number(key, fallback) { return settings[key] === undefined || settings[key] === "" ? fallback : Number(settings[key]) }
    function flag(key, fallback) { return settings[key] === undefined ? fallback : settings[key] === "1" }
    function fileName(path) { return String(path).replace(/\\/g, "/").split("/").pop() }

    component Heading: Text {
        color: Theme.text
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSize
        font.weight: Font.DemiBold
        topPadding: 8
    }
    component Note: Text {
        color: Theme.muted
        font.family: Theme.fontFamily
        font.pixelSize: Theme.smallFontSize
        wrapMode: Text.WordWrap
        Layout.fillWidth: true
        Layout.leftMargin: 130
    }
    component Toggle: FluxSwitch {
        property string key
        property bool fallback: false
        checked: root.flag(key, fallback)
        onToggled: (on) => root.changed(key, on ? "1" : "0")
    }
    component Value: NumberField {
        property string key
        property real fallback: 0
        compact: true
        Layout.preferredWidth: 110
        value: root.number(key, fallback)
        onCommitted: (v) => root.changed(key, String(v))
    }
    component Swatch: Rectangle {
        id: swatch
        property string key
        property string fallback
        property string label
        property bool alpha: false
        implicitWidth: 60
        implicitHeight: 26
        radius: Theme.r(4)
        color: root.settings[key] || fallback
        border.color: Theme.borderStrong
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        TapHandler {
            onTapped: colorPopup.choose(swatch, root.settings[swatch.key] || swatch.fallback,
                                        (c) => root.changed(swatch.key, c.toString()), swatch.alpha, swatch.label)
        }
    }

    FluxColorPopup { id: colorPopup }
    FileDialog {
        id: fileDialog
        title: qsTr("Choose a subtitle file")
        nameFilters: [qsTr("Subtitles (*.srt *.ass *.ssa *.vtt *.sub *.smi *.sami *.mpl *.txt)"), qsTr("All files (*)")]
        onAccepted: {
            root.changed("subtitleTrack", "0") /* the file, not a track */
            root.changed("subtitleFile", decodeURIComponent(selectedFile.toString().replace(/^file:\/{3}/, "")))
        }
    }

    Toggle { text: qsTr("Show subtitles"); key: "subtitles"; fallback: true }

    ColumnLayout {
        Layout.fillWidth: true
        enabled: root.shown
        opacity: enabled ? 1 : 0.5
        spacing: 8

        Toggle {
            text: qsTr("Add the file beside the video")
            hint: qsTr("A file with the video's name (film.srt, film.el.srt) is loaded by itself.")
            key: "subtitleAuto"
            fallback: true
        }
        Toggle {
            text: qsTr("Use the subtitles inside the video")
            hint: qsTr("When there is no file: the Greek track, else the video's default one.")
            key: "subtitleEmbedded"
            fallback: true
        }
        SettingRow {
            visible: root.tracks.length > 0
            label: qsTr("Track in the video")
            SettingChoice {
                iconName: "text"
                Layout.fillWidth: true
                options: [{id: "0", label: qsTr("Automatic")}].concat(root.tracks)
                value: root.settings.subtitleTrack || "0"
                onChosen: (id) => root.changed("subtitleTrack", id)
            }
        }
        SettingRow {
            visible: !root.playlist
            label: qsTr("File")
            Text {
                Layout.fillWidth: true
                text: root.settings.subtitleFile ? root.fileName(root.settings.subtitleFile) : qsTr("None chosen")
                color: root.settings.subtitleFile ? Theme.text : Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSize
                elide: Text.ElideMiddle
            }
            FluxButton { text: qsTr("Choose…"); compact: true; onClicked: fileDialog.open() }
            FluxButton {
                iconName: "remove"
                compact: true
                enabled: !!root.settings.subtitleFile
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Remove")
                onClicked: root.changed("subtitleFile", "")
            }
        }
        Note {
            text: root.media.subtitleError ? root.fileName(root.media.subtitleFile) + ": " + root.media.subtitleError
                  : root.media.subtitleTrack > 0
                    ? (root.media.subtitleReading ? qsTr("In use: track %1 of the video, still being read (%2 lines)")
                                                  : qsTr("In use: track %1 of the video (%2 lines)"))
                          .arg(root.media.subtitleTrack).arg(root.media.subtitleLines)
                  : root.media.subtitleLines > 0
                    ? qsTr("In use: %1 (%2, %3)").arg(root.fileName(root.media.subtitleFile))
                          .arg(root.media.subtitleFormat).arg(root.media.subtitleEncoding)
                    : qsTr("No subtitles for what plays now.")
            color: root.media.subtitleError ? Theme.accentText : Theme.muted
        }
        SettingRow {
            label: qsTr("Encoding")
            SettingChoice {
                iconName: "text"
                Layout.fillWidth: true
                options: [{id: "auto", label: qsTr("Automatic")}, {id: "utf-8", label: "UTF-8"},
                          {id: "utf-16le", label: "UTF-16 LE"}, {id: "utf-16be", label: "UTF-16 BE"},
                          {id: "1253", label: qsTr("Greek (Windows-1253)")}, {id: "28597", label: qsTr("Greek (ISO-8859-7)")},
                          {id: "737", label: qsTr("Greek (DOS 737)")},
                          {id: "1252", label: qsTr("Western European (Windows-1252)")},
                          {id: "1250", label: qsTr("Central European (Windows-1250)")},
                          {id: "1251", label: qsTr("Cyrillic (Windows-1251)")},
                          {id: "1254", label: qsTr("Turkish (Windows-1254)")},
                          {id: "1255", label: qsTr("Hebrew (Windows-1255)")},
                          {id: "1256", label: qsTr("Arabic (Windows-1256)")},
                          {id: "1257", label: qsTr("Baltic (Windows-1257)")},
                          {id: "1258", label: qsTr("Vietnamese (Windows-1258)")},
                          {id: "874", label: qsTr("Thai (874)")}, {id: "932", label: qsTr("Japanese (Shift-JIS)")},
                          {id: "936", label: qsTr("Chinese, simplified (GBK)")},
                          {id: "950", label: qsTr("Chinese, traditional (Big5)")},
                          {id: "949", label: qsTr("Korean (949)")}]
                value: root.settings.subtitleEncoding || "auto"
                onChosen: (id) => root.changed("subtitleEncoding", id)
            }
        }
        SettingRow {
            label: qsTr("Delay")
            Value { key: "subtitleDelayMs"; suffix: "ms"; step: 100 }
            Text {
                Layout.fillWidth: true
                text: qsTr("A positive delay shows them later.")
                color: Theme.muted
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
                elide: Text.ElideRight
            }
        }

        Heading { text: qsTr("Text") }
        Note { text: qsTr("Picture subtitles (PGS, VobSub, DVB) keep their own look and place.") }
        SettingRow {
            label: qsTr("Font")
            FormChoice {
                iconName: "text"
                Layout.fillWidth: true
                model: Qt.fontFamilies()
                currentIndex: model.indexOf(root.settings.subtitleFont || "Arial")
                onActivated: (i) => root.changed("subtitleFont", model[i])
            }
            Value { key: "subtitleSize"; fallback: 54; from: 10; to: 300; suffix: "px" }
        }
        Note { text: qsTr("Sizes are those on a picture 1080 pixels high; on others they are scaled with it.") }
        Toggle { text: qsTr("Bold"); key: "subtitleBold" }
        Toggle { text: qsTr("Italic"); key: "subtitleItalic" }
        SettingRow {
            label: qsTr("Text colour")
            Swatch { key: "subtitleColor"; fallback: "#ffffff"; label: qsTr("Text colour") }
            Item { Layout.fillWidth: true }
        }
        SettingRow {
            label: qsTr("Outline")
            Swatch { key: "subtitleOutlineColor"; fallback: "#000000"; label: qsTr("Outline") }
            Value { key: "subtitleOutline"; fallback: 3; from: 0; to: 20; suffix: "px" }
            Item { Layout.fillWidth: true }
        }
        Toggle { text: qsTr("Shadow"); key: "subtitleShadow" }
        Toggle { text: qsTr("Background panel"); key: "subtitleBox" }
        SettingRow {
            visible: root.flag("subtitleBox", false)
            label: qsTr("Panel colour")
            Swatch { key: "subtitleBoxColor"; fallback: "#99000000"; alpha: true; label: qsTr("Panel colour") }
            Item { Layout.fillWidth: true }
        }
        Toggle {
            text: qsTr("Use the file's styles")
            hint: qsTr("Italic, bold, underline and colours written in the subtitle file.")
            key: "subtitleFileStyles"
            fallback: true
        }

        Heading { text: qsTr("Position") }
        SettingRow {
            label: qsTr("Vertical")
            SettingChoice {
                Layout.fillWidth: true
                options: [{id: "bottom", label: qsTr("Bottom")}, {id: "middle", label: qsTr("Middle")},
                          {id: "top", label: qsTr("Top")}]
                value: root.settings.subtitleVertical || "bottom"
                onChosen: (id) => root.changed("subtitleVertical", id)
            }
        }
        SettingRow {
            label: qsTr("Alignment")
            SettingChoice {
                Layout.fillWidth: true
                options: [{id: "left", label: qsTr("Left")}, {id: "center", label: qsTr("Centre")},
                          {id: "right", label: qsTr("Right")}]
                value: root.settings.subtitleAlign || "center"
                onChosen: (id) => root.changed("subtitleAlign", id)
            }
        }
        SettingRow {
            label: qsTr("Margin from edge")
            Value { key: "subtitleMarginV"; fallback: 5; from: 0; to: 45; suffix: "%" }
            Text { text: qsTr("Sides"); color: Theme.muted; font.family: Theme.fontFamily; font.pixelSize: Theme.fontSize }
            Value { key: "subtitleMarginH"; fallback: 5; from: 0; to: 45; suffix: "%" }
            Item { Layout.fillWidth: true }
        }
        SettingRow {
            label: qsTr("Line spacing")
            Value { key: "subtitleLineSpacing"; fallback: 1; from: 0.6; to: 2.5; decimals: 2; step: 0.05 }
            Item { Layout.fillWidth: true }
        }
    }
}
