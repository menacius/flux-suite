import QtQuick
import Flux.Broadcaster

/* The teleprompter's picture: the script laid out by Teleprompter in a frame
 * 1080 high, scaled into this item. The display's window, the dock's preview
 * and the settings draw the same. */
Item {
    id: view
    readonly property var values: Teleprompter.values

    Item {
        id: frame
        width: Teleprompter.frameWidth
        height: Teleprompter.frameHeight
        anchors.centerIn: parent
        scale: Math.min(view.width / width, view.height / height)
        clip: true

        Rectangle {
            anchors.fill: parent
            color: view.values.backgroundColor
        }

        /* The glass of an autocue turns the picture round. */
        Item {
            anchors.fill: parent
            transform: Scale {
                origin.x: frame.width / 2
                origin.y: frame.height / 2
                xScale: view.values.mirror === true ? -1 : 1
                yScale: view.values.flip === true ? -1 : 1
            }

            Item {
                y: -Teleprompter.position
                width: parent.width
                Repeater {
                    model: Teleprompter.blocks
                    delegate: Text {
                        required property var modelData
                        readonly property real margin: Math.min(Number(view.values.margin), frame.width * 0.4)
                        x: margin
                        y: modelData.y
                        width: frame.width - 2 * margin
                        visible: modelData.y + modelData.height > Teleprompter.position - frame.height
                                 && modelData.y < Teleprompter.position + 2 * frame.height
                        text: modelData.text
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Teleprompter.linePx
                        horizontalAlignment: view.values.horizontalAlign === "left" ? Text.AlignLeft
                                           : view.values.horizontalAlign === "right" ? Text.AlignRight
                                           : Text.AlignHCenter
                        color: view.values.textColor
                        font.family: view.values.fontFamily
                        font.pixelSize: Number(view.values.fontSize)
                    }
                }
            }

            /* The reading line, under the line being read. */
            Rectangle {
                visible: view.values.indicator === true
                x: 24
                y: (frame.height + Teleprompter.linePx) / 2
                width: frame.width - 48
                height: 3
                color: "#b4ff4040"
            }

            /* The overlay: what the operator wants the reader to see. */
            Rectangle {
                id: badge
                readonly property string place: view.values.overlayPosition
                readonly property string text: {
                    const parts = []
                    if (view.values.overlayTitle && Teleprompter.title !== "") parts.push(Teleprompter.title)
                    if (view.values.overlayState)
                        parts.push(Teleprompter.playing ? qsTr("PLAYING") : qsTr("PAUSED"))
                    if (view.values.overlaySpeed) parts.push(qsTr("%1 px/s").arg(Math.round(Teleprompter.speed)))
                    if (view.values.overlayProgress) parts.push(Math.round(Teleprompter.progress * 100) + "%")
                    return parts.join("  |  ")
                }
                visible: view.values.overlay === true && text !== ""
                width: badgeText.implicitWidth + 41
                height: badgeText.implicitHeight + 24
                x: place.endsWith("left") ? 28 : place.endsWith("right") ? frame.width - width - 28
                                                                         : (frame.width - width) / 2
                y: place.startsWith("top") ? 28 : frame.height - height - 28
                radius: Theme.r(7)
                color: "#dc0b1220"
                Rectangle { width: 5; height: parent.height; radius: Theme.r(3); color: Theme.accent }
                Text {
                    id: badgeText
                    x: 23
                    anchors.verticalCenter: parent.verticalCenter
                    text: badge.text
                    color: "#e5e7eb"
                    font.family: "Arial"
                    font.pixelSize: 24
                    font.weight: Font.DemiBold
                }
            }
        }

        /* Over the turned picture: it fills from the bottom whatever. */
        Rectangle {
            visible: view.values.progressBar === true
            x: view.values.progressSide === "left" ? 0 : frame.width - width
            width: Number(view.values.progressThickness)
            height: frame.height
            color: Qt.alpha(view.values.progressColor, 0.3)
            Rectangle {
                anchors.bottom: parent.bottom
                width: parent.width
                height: parent.height * Teleprompter.progress
                color: view.values.progressColor
            }
        }
    }
}
