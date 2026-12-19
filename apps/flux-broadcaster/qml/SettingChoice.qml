import QtQuick

/* A choice of {id, label} options that follows the setting's value. */
FormChoice {
    id: choice
    property var options: []
    property string value
    property string missing
    signal chosen(string id)
    model: options
    textRole: "label"
    displayText: currentIndex >= 0 && currentIndex < options.length ? options[currentIndex].label : missing
    function sync() { currentIndex = options.findIndex(o => o.id === value) }
    /* A new model puts the box on its first entry; set it right after. */
    onOptionsChanged: Qt.callLater(sync)
    onValueChanged: sync()
    Component.onCompleted: sync()
    onActivated: (i) => chosen(options[i].id)
}
