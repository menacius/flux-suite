import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

/* The frame of the wizards (SetupWizard, CollectionWizard, ProfileWizard): the
 * steps on the left, the page of the step, and at the bottom the button that
 * skips the wizard, Back, and Next or the last step's button. Nothing is
 * applied before that button, so closing the window changes nothing. */
FluxWindow {
    id: wizard
    /* [{ icon, label }], in the order of the pages. */
    property var steps: []
    property int step: 0
    property alias pages: stack.data
    property string skipText: qsTr("Skip the wizard")
    property string skipTip
    property bool skipEnabled: true
    property string finishText: qsTr("Finish")
    /* The step's own condition, and one for applying anything at all. */
    property bool nextEnabled: true
    property bool finishEnabled: true
    property string message
    /* Applying takes a moment: nothing can be pressed meanwhile. */
    property bool working: false
    property string workingText
    readonly property bool last: step === steps.length - 1
    signal skipped()
    signal finished()

    width: 860
    height: 640
    minimumWidth: 700
    minimumHeight: 480
    onAboutToShow: step = 0

    windowContent: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: 200
                color: Theme.gutter
                Column {
                    x: 8
                    y: 12
                    width: parent.width - 16
                    spacing: 2
                    Repeater {
                        model: wizard.steps
                        delegate: SelectableRow {
                            required property var modelData
                            required property int index
                            width: parent.width
                            iconName: index < wizard.step ? "check" : modelData.icon
                            label: modelData.label
                            selected: index === wizard.step
                            enabled: !wizard.working && (index <= wizard.step || wizard.nextEnabled)
                            opacity: enabled ? 1 : 0.5
                            onClicked: wizard.step = index
                        }
                    }
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: Theme.border }
            Flickable {
                id: scroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                contentHeight: Math.max(height, stack.needed + 40)
                ScrollBar.vertical: ScrollBar {}
                Connections { target: wizard; function onStepChanged() { scroll.contentY = 0 } }
                StackLayout {
                    id: stack
                    readonly property real needed: {
                        let most = 0
                        for (const page of children)
                            if (page.visible)
                                most = Math.max(most, page.implicitHeight)
                        return most
                    }
                    x: 20
                    y: 20
                    width: scroll.width - 40
                    height: scroll.contentHeight - 40
                    currentIndex: wizard.step
                }
            }
        }

        Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: Theme.border }
        RowLayout {
            Layout.fillWidth: true
            Layout.margins: 10
            spacing: 8
            FluxButton {
                text: wizard.skipText
                enabled: wizard.skipEnabled && !wizard.working
                ToolTip.visible: hovered && wizard.skipTip !== ""
                ToolTip.text: wizard.skipTip
                onClicked: wizard.skipped()
            }
            Text {
                Layout.fillWidth: true
                text: wizard.working ? wizard.workingText : wizard.message
                color: wizard.working ? Theme.text : Theme.warning
                wrapMode: Text.WordWrap
                font.family: Theme.fontFamily
                font.pixelSize: Theme.smallFontSize
            }
            FluxButton {
                visible: wizard.step > 0
                text: qsTr("Back")
                enabled: !wizard.working
                onClicked: wizard.step -= 1
            }
            FluxButton {
                text: wizard.last ? wizard.finishText : qsTr("Next")
                tone: Theme.accent
                toneHover: Theme.accentHover
                enabled: !wizard.working && wizard.nextEnabled && (!wizard.last || wizard.finishEnabled)
                onClicked: wizard.last ? wizard.finished() : wizard.step += 1
            }
        }
    }
}
