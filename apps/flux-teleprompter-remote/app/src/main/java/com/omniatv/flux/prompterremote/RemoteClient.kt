package com.omniatv.flux.prompterremote

import org.json.JSONObject
import java.io.BufferedReader
import java.io.IOException
import java.io.OutputStream
import java.net.InetSocketAddress
import java.net.Socket
import java.net.SocketTimeoutException

/**
 * One TCP connection to the teleprompter: one JSON object a line each way.
 * Blocking; the caller keeps it on a single thread.
 */
class RemoteClient(private val connectTimeoutMs: Int = 2000, private val readTimeoutMs: Int = 2500) {
    private var socket: Socket? = null
    private var reader: BufferedReader? = null
    private var output: OutputStream? = null
    private var target: Pair<String, Int>? = null

    fun send(host: String, port: Int, request: JSONObject): JSONObject {
        if (target != host to port) close()
        val reused = socket != null
        return try {
            exchange(host, port, request)
        } catch (e: SocketTimeoutException) {
            /* It may have been carried out: never send a command twice. */
            close()
            throw e
        } catch (e: IOException) {
            close()
            if (!reused) throw e
            /* The old connection had gone (the program restarted). */
            exchange(host, port, request)
        }
    }

    private fun exchange(host: String, port: Int, request: JSONObject): JSONObject {
        if (socket == null) {
            val opened = Socket()
            try {
                opened.tcpNoDelay = true
                opened.soTimeout = readTimeoutMs
                opened.connect(InetSocketAddress(host, port), connectTimeoutMs)
            } catch (e: IOException) {
                opened.close()
                throw e
            }
            socket = opened
            reader = opened.getInputStream().bufferedReader(Charsets.UTF_8)
            output = opened.getOutputStream()
            target = host to port
        }
        output!!.apply {
            write((request.toString() + "\n").toByteArray(Charsets.UTF_8))
            flush()
        }
        /* A greeting may come first; it is never waited for on its own,
         * as older versions of Flux Broadcaster send none. */
        while (true) {
            val line = reader!!.readLine() ?: throw IOException("Connection closed")
            val reply = try {
                JSONObject(line)
            } catch (e: org.json.JSONException) {
                throw IOException("Not a teleprompter", e)
            }
            if (!reply.has("hello")) return reply
        }
    }

    fun close() {
        runCatching { socket?.close() }
        socket = null
        reader = null
        output = null
        target = null
    }
}
