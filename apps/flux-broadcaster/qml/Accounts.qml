pragma Singleton
import QtQml
import QtQuick
import Flux.Broadcaster

/* The accounts of Settings → Accounts: each belongs to a connector
 * (ContentStore.connectors: a social network's pages and streaming server)
 * and adds that network's chat and control pages as docks. Kept in the
 * profile (Workspace.accounts): [{ id, connector, name, fields, docks, output }].
 * A dock's sign-in is the web page's, kept by its browser; the services with
 * a sign-in through their API (AccountLink) also give the channel's name and
 * the stream key. */
QtObject {
    id: accounts
    readonly property var list: Workspace.accounts
    readonly property var connectors: ContentStore.connectors
    function connector(id) { return connectors.find(c => c.id === id) || null }
    function of(connectorId) { return list.filter(a => a.connector === connectorId) }
    /* The networks whose logo the app carries (resources/icons/brand-*). */
    function icon(connectorId) {
        return ["youtube", "twitch", "facebook", "instagram", "tiktok", "x", "kick"].indexOf(connectorId) >= 0
            ? "brand-" + connectorId : ""
    }

    /* A text of a connector: a string, or one per language. */
    function text(value) {
        if (!value) return ""
        return typeof value === "string" ? value : value[Languages.current] || value.en || ""
    }
    /* What the user typed for a field: a whole address is reduced to the
     * part the connector's "match" names. */
    function fieldValue(connector, account, id) {
        const typed = String((account.fields || {})[id] || "").trim()
        const field = (connector.fields || []).find(f => f.id === id)
        if (!typed || !field || !field.match) return typed
        const found = typed.match(new RegExp(field.match))
        const part = found ? found.slice(1).find(g => g) : undefined
        return part || typed
    }
    /* A connector's docks; also the one of the program itself for a network
     * whose broadcasts are made through its API (BroadcastDock.qml). */
    function docksOf(connector) {
        const own = connector.docks || []
        return AccountLink.provider(connector.id).broadcasts
            ? own.concat({ id: "broadcast", title: qsTr("Broadcast and comments"), url: "flux:broadcast", icon: "stream" }) : own
    }
    /* A page's address with the account's fields in it; "" while one that it
     * needs is empty. */
    function address(connector, account, template) {
        let missing = false
        const url = String(template || "").replace(/\{([A-Za-z0-9_]+)\}/g, (all, id) => {
            const value = fieldValue(connector, account, id)
            if (!value) missing = true
            return encodeURIComponent(value)
        })
        return missing ? "" : url
    }
    /* The pages that take their colours from the address. */
    function themed(url, dark) {
        if (dark && /^https:\/\/www\.twitch\.tv\/popout\//.test(url))
            return url + (url.indexOf("?") < 0 ? "?" : "&") + "darkpopout"
        if (dark && /^https:\/\/www\.youtube\.com\/live_chat\?/.test(url))
            return url + "&dark_theme=1"
        return url
    }
    /* The docks of all accounts, as DockManager's browser docks: a page
     * whose field is not filled in yet has none. */
    readonly property var docks: {
        const all = []
        const dark = Theme.dark
        for (const account of list) {
            const c = connector(account.connector)
            if (!c) continue
            const several = of(account.connector).length > 1
            for (const dock of docksOf(c)) {
                if ((account.docks || []).indexOf(dock.id) < 0) continue
                const url = address(c, account, dock.url)
                if (!url) continue
                all.push({ key: "web:account-" + account.id + "-" + dock.id,
                           title: c.name + " · " + text(dock.title) + (several && account.name ? " (" + account.name + ")" : ""),
                           icon: icon(account.connector) || dock.icon || "source-browser", url: themed(url, dark), profile: account.id,
                           scheme: dark ? "dark" : "light",
                           account: dock.id === "broadcast" ? account.id : "" })
            }
        }
        return all
    }

    function save(next) { Workspace.setAccounts(next) }
    function add(connectorId) {
        const c = connector(connectorId)
        if (!c) return
        save(list.concat({ id: Date.now().toString(36), connector: connectorId, name: "", fields: {},
                           docks: (c.docks || []).filter(d => d.enabled !== false).map(d => d.id) }))
    }
    function remove(id) {
        /* A copied profile has the same account: it stays signed in there. */
        if (Workspace.otherProfilesWith(id).length === 0) AccountLink.disconnectAccount(id)
        else AccountLink.cancel(id)
        save(list.filter(a => a.id !== id))
    }
    function change(id, mutate) {
        const next = JSON.parse(JSON.stringify(list))
        const account = next.find(a => a.id === id)
        if (!account) return
        mutate(account)
        if (JSON.stringify(next) !== JSON.stringify(list)) save(next)
    }
    function setName(id, name) { change(id, a => a.name = name) }
    function setField(id, field, value) { change(id, a => { a.fields = a.fields || {}; a.fields[field] = value }) }
    function setDock(id, dock, on) {
        change(id, a => {
            a.docks = (a.docks || []).filter(d => d !== dock)
            if (on) a.docks.push(dock)
        })
    }
    /* A stream output set for the network; its id. The one made before for
     * this account is used again. Without a sign-in the key is typed in the
     * output's settings. */
    function addOutput(accountId, server) {
        const account = list.find(a => a.id === accountId)
        const c = account ? connector(account.connector) : null
        if (!c || !c.stream) return ""
        let id = account.output || ""
        if (!id || !OutputController.outputs.some(o => o.id === id)) {
            id = OutputController.addOutput("stream")
            OutputController.setOutputSetting(id, "name", account.name ? c.name + " · " + account.name : c.name)
            change(accountId, a => a.output = id)
        }
        OutputController.setOutputSetting(id, "server", server || c.stream.server || "")
        return id
    }

    /* The stream output of the account's next broadcast (or of the one that
     * has not ended), through the network's API. */
    function prepare(accountId) {
        const account = list.find(a => a.id === accountId)
        if (account) AccountLink.fetchStream(accountId, String((account.fields || {}).title || ""))
    }
    /* Instagram takes 720×1280 only. */
    readonly property var tallCanvas: EngineController.canvases.find(c => c.height > c.width) || null

    /* A new output whose settings are to be shown. */
    signal outputReady(string id)

    property Connections link: Connections {
        target: AccountLink
        function onConnected(accountId, login, name) {
            accounts.change(accountId, a => {
                if (!a.name) a.name = name
                a.fields = a.fields || {}
                if (a.connector === "twitch" || a.connector === "kick") a.fields.channel = login
                if (AccountLink.provider(a.connector).broadcasts && (a.docks || []).indexOf("broadcast") < 0)
                    a.docks = (a.docks || []).concat("broadcast")
            })
        }
        function onStreamReady(accountId, server, key, video) {
            if (video) accounts.setField(accountId, "video", video)
            const id = accounts.addOutput(accountId, server)
            if (!id) return
            OutputController.setOutputSecret(id, key)
            const account = accounts.list.find(a => a.id === accountId)
            if (account && account.connector === "instagram" && accounts.tallCanvas) {
                OutputController.setOutputSetting(id, "feed", "canvas:" + accounts.tallCanvas.id)
                OutputController.setOutputSetting(id, "size", "720x1280")
            }
            accounts.outputReady(id)
        }
    }
}
