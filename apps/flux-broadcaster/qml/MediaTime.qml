pragma Singleton
import QtQuick

/* Times in media files, seconds from and to text. */
QtObject {
    /* 1:02:03 */
    function clock(seconds) {
        const s = Math.max(0, Math.floor(seconds || 0))
        const h = Math.floor(s / 3600), m = Math.floor(s / 60) % 60, r = s % 60
        return (h > 0 ? h + ":" + String(m).padStart(2, "0") : String(m)) + ":" + String(r).padStart(2, "0")
    }
    /* 2:03.4: with tenths, for the places of a section. */
    function brief(seconds) {
        const tenths = Math.round(Math.max(0, seconds || 0) * 10)
        return clock(tenths / 10) + (tenths % 10 ? "." + tenths % 10 : "")
    }
    /* 0:03 – 0:09.5, a section; to 0: to the end of the file. */
    function section(from, to) { return brief(from) + " – " + (to > 0 ? brief(to) : qsTr("end")) }
    /* 01:02:03.456 */
    function code(seconds) {
        const ms = Math.round(Math.max(0, seconds || 0) * 1000)
        const two = (n) => String(n).padStart(2, "0")
        return two(Math.floor(ms / 3600000)) + ":" + two(Math.floor(ms / 60000) % 60) + ":"
             + two(Math.floor(ms / 1000) % 60) + "." + String(ms % 1000).padStart(3, "0")
    }
    /* Any of them, or plain seconds; -1: not a time. */
    function parse(text) {
        const parts = String(text).trim().replace(",", ".").split(":")
        if (parts.length > 3 || parts.some((p, i) => !(i === parts.length - 1 ? /^\d*\.?\d*$/ : /^\d+$/).test(p)) || !/\d/.test(text))
            return -1
        return parts.reduce((total, p) => total * 60 + Number(p || 0), 0)
    }
}
