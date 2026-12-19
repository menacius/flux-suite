import QtQuick

/* Title server commands for the Graphics dock's windows, with a callback
 * each: call("data-view", [request], (ok, result) => ...). Objects and
 * arrays travel as JSON; results that are JSON come back decoded. */
QtObject {
    id: calls
    property var pending: ({})
    property int busy: 0
    function call(command, args, done) {
        const token = EngineController.graphicsCall(command, args || [])
        pending[token] = done || null
        busy = Object.keys(pending).length
        return token
    }
    property Connections replies: Connections {
        target: EngineController
        function onGraphicsReply(token, ok, result) {
            if (!(token in calls.pending))
                return
            const done = calls.pending[token]
            delete calls.pending[token]
            calls.busy = Object.keys(calls.pending).length
            if (done)
                done(ok, result)
        }
    }
}
