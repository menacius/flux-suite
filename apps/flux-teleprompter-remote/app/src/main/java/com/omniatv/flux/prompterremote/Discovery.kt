package com.omniatv.flux.prompterremote

import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.SocketTimeoutException

data class Found(val host: String, val port: Int, val name: String, val title: String)

/** Asks the local networks who has a teleprompter (UDP 4458). Blocking. */
fun discover(timeoutMs: Long = 2000): List<Found> {
    val found = linkedMapOf<String, Found>()
    DatagramSocket().use { socket ->
        socket.broadcast = true
        socket.soTimeout = 300
        val ask = """{"type":"o-prompter-discover","version":1}""".toByteArray()
        val targets = mutableListOf(InetAddress.getByName("255.255.255.255"))
        NetworkInterface.getNetworkInterfaces()?.toList()
            ?.filter { it.isUp && !it.isLoopback }
            ?.forEach { network ->
                network.interfaceAddresses.mapNotNullTo(targets) { it.broadcast as? Inet4Address }
            }
        /* One unreachable network must not stop the others. */
        targets.distinct().forEach { runCatching { socket.send(DatagramPacket(ask, ask.size, it, 4458)) } }

        val buffer = ByteArray(4096)
        val end = System.nanoTime() + timeoutMs * 1_000_000
        while (System.nanoTime() < end) {
            val packet = DatagramPacket(buffer, buffer.size)
            try {
                socket.receive(packet)
            } catch (_: SocketTimeoutException) {
                continue
            }
            val json = runCatching { JSONObject(String(packet.data, 0, packet.length, Charsets.UTF_8)) }
                .getOrNull() ?: continue
            if (json.optString("type") != "o-prompter") continue
            val host = packet.address.hostAddress ?: continue
            val port = json.optInt("port", 4457)
            found["$host:$port"] = Found(host, port, json.optString("name"), json.optString("title"))
        }
    }
    return found.values.toList()
}
