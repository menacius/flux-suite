pragma Singleton
import QtQuick

/* The labels' colours, once. */
QtObject {
    id: helper
    property TimelineView view: TimelineView {}
    readonly property var labels: view.labels()
    function color(id) { return view.labelColor(id, "") }
}
