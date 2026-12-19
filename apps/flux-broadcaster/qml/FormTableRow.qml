import QtQuick

/* A row of a simple table: cells of equal width. Header, chosen and
 * alternating rows. */
Rectangle {
    id: tableRow
    property var cells: []
    property bool header: false
    property bool chosen: false
    property int rowIndex: 0
    signal clicked()
    signal doubleClicked()
    implicitHeight: 26
    color: header ? Theme.raised : chosen ? Theme.selection : rowHover.hovered ? Theme.hover
         : rowIndex % 2 ? Qt.rgba(1, 1, 1, 0.025) : "transparent"
    HoverHandler { id: rowHover; enabled: !tableRow.header }
    TapHandler {
        enabled: !tableRow.header
        onTapped: tableRow.clicked()
        onDoubleTapped: tableRow.doubleClicked()
    }
    Row {
        anchors.fill: parent
        anchors.leftMargin: 6
        Repeater {
            model: tableRow.cells
            delegate: Text {
                required property var modelData
                width: (tableRow.width - 6) / Math.max(1, tableRow.cells.length)
                height: tableRow.height
                rightPadding: 6
                text: modelData === undefined || modelData === null ? "" : String(modelData).replace(/\n/g, " ⏎ ")
                color: tableRow.header ? Theme.muted : tableRow.chosen ? Theme.bright : Theme.text
                font.family: Theme.fontFamily
                font.pixelSize: tableRow.header ? Theme.smallFontSize : Theme.fontSize
                font.weight: tableRow.header ? Font.DemiBold : Font.Normal
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
            }
        }
    }
}
