import QtQuick
import QtQuick.Controls.Basic

/* The line between the groups of a menu. */
MenuSeparator {
    topPadding: 4
    bottomPadding: 4
    leftPadding: 4
    rightPadding: 4
    contentItem: Rectangle { implicitHeight: 1; color: Theme.border }
    background: null
}
