package com.omniatv.flux.prompterremote

import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Assume.assumeNotNull
import org.junit.Test
import java.net.ServerSocket
import kotlin.concurrent.thread

class RemoteClientTest {
    /* Answers each line of each connection; closes after `perConnection`. */
    private fun server(greeting: String?, perConnection: Int = 100, connections: Int = 1): ServerSocket {
        val server = ServerSocket(0)
        thread(isDaemon = true) {
            var count = 0
            repeat(connections) {
                server.accept().use { socket ->
                    val out = socket.getOutputStream()
                    greeting?.let { out.write("$it\n".toByteArray()) }
                    val reader = socket.getInputStream().bufferedReader()
                    repeat(perConnection) {
                        reader.readLine() ?: return@use
                        out.write("{\"ok\":true,\"n\":${++count}}\n".toByteArray())
                    }
                }
            }
        }
        return server
    }

    private fun ask(client: RemoteClient, server: ServerSocket) =
        client.send("127.0.0.1", server.localPort, JSONObject().put("command", "status")).getInt("n")

    @Test
    fun serverThatSaysNothingFirst() {
        val server = server(greeting = null)
        val client = RemoteClient()
        assertEquals(1, ask(client, server))
        assertEquals(2, ask(client, server))
    }

    @Test
    fun greetingIsNotTakenForAReply() {
        val server = server(greeting = "{\"hello\":\"flux-broadcaster\",\"ok\":true}")
        val client = RemoteClient()
        assertEquals(1, ask(client, server))
        assertEquals(2, ask(client, server))
    }

    @Test
    fun reconnectsAfterTheServerClosed() {
        val server = server(greeting = null, perConnection = 1, connections = 2)
        val client = RemoteClient()
        assertEquals(1, ask(client, server))
        assertEquals(2, ask(client, server))
    }

    /* Against a running Flux Broadcaster, when FLUX_PROMPTER_TOKEN is set. */
    @Test
    fun liveBroadcaster() {
        val token = System.getenv("FLUX_PROMPTER_TOKEN")
        assumeNotNull(token)
        val client = RemoteClient()
        fun send(command: String) = client.send(
            "127.0.0.1", 4457, JSONObject().put("token", token).put("command", command),
        )
        val before = send("status")
        assertEquals(true, before.getBoolean("ok"))
        println("LIVE $before")
        println("LIVE discovery ${discover()}")
    }
}
