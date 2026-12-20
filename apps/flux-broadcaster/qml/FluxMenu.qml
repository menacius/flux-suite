import QtQuick
import QtQuick.Controls.Basic

/* A context or drop-down menu: rounded, as wide as its longest entry. Its
 * entries are FluxMenuItem; a submenu's iconName is shown beside its title. */
Menu {
    id: menu
    property string iconName
    padding: 6
    margins: 4
    delegate: FluxMenuItem {}
    background: Rectangle {
        implicitWidth: 200
        implicitHeight: 40
        color: Theme.raised
        border.color: Theme.borderStrong
        radius: Theme.menuRadius
    }
    onAboutToShow: {
        let widest = 200
        for (let i = 0; i < count; ++i) {
            const item = itemAt(i)
            if (item && item.visible)
                widest = Math.max(widest, item.implicitWidth)
        }
        width = widest + leftPadding + rightPadding
    }
}
