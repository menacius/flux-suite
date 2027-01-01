import QtQuick

/* What the clips of the timeline show: pictures on the video, waves on the
 * sound. Kept for the program. */
FluxMenu {
    id: menu
    title: qsTr("Clips in the timeline")
    iconName: "view-thumbs"
    readonly property string film: AppSettings.values.timelineFilm || ""
    readonly property bool waves: AppSettings.values.timelineWaves !== false
    FluxMenuItem { text: qsTr("Pictures along the clip"); iconName: menu.film === "" ? "check" : "none"; onTriggered: AppSettings.setValue("timelineFilm", "") }
    FluxMenuItem { text: qsTr("Pictures at its start and end"); iconName: menu.film === "ends" ? "check" : "none"; onTriggered: AppSettings.setValue("timelineFilm", "ends") }
    FluxMenuItem { text: qsTr("No pictures"); iconName: menu.film === "none" ? "check" : "none"; onTriggered: AppSettings.setValue("timelineFilm", "none") }
    FluxMenuSeparator {}
    FluxMenuItem { text: qsTr("Sound waves"); iconName: menu.waves ? "check" : "none"; onTriggered: AppSettings.setValue("timelineWaves", !menu.waves) }
}
