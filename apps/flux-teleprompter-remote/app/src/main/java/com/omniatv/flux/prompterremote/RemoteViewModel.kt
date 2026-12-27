package com.omniatv.flux.prompterremote

import android.app.Application
import android.content.Context
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.IOException

enum class Link { IDLE, CONNECTING, CONNECTED, LOST }

enum class ThemeChoice { SYSTEM, LIGHT, DARK }

enum class Problem { UNREACHABLE, WRONG_CODE }

data class Prompter(
    val title: String = "",
    val playing: Boolean = false,
    val speed: Int = 0,
    val fontSize: Int = 0,
    val progress: Float = 0f,
)

@OptIn(ExperimentalCoroutinesApi::class)
class RemoteViewModel(app: Application) : AndroidViewModel(app) {
    private val prefs = app.getSharedPreferences("remote", Context.MODE_PRIVATE)
    private val client = RemoteClient()
    /* One thread, so requests and replies stay in step. */
    private val io = Dispatchers.IO.limitedParallelism(1)

    var host by mutableStateOf(prefs.getString("host", "") ?: "")
        private set
    var port by mutableStateOf(prefs.getString("port", "4457") ?: "4457")
        private set
    var code by mutableStateOf(prefs.getString("code", "") ?: "")
        private set
    var scriptUrl by mutableStateOf(prefs.getString("scriptUrl", "") ?: "")
        private set
    var keepAwake by mutableStateOf(prefs.getBoolean("keepAwake", true))
        private set

    var theme by mutableStateOf(
        ThemeChoice.entries.firstOrNull { it.name == prefs.getString("theme", null) } ?: ThemeChoice.SYSTEM,
    )
        private set
    var fullScreen by mutableStateOf(prefs.getBoolean("fullScreen", false))
        private set

    /* Connected before and not disconnected by hand: go straight back. */
    var paired by mutableStateOf(prefs.getBoolean("paired", false))
        private set
    var link by mutableStateOf(Link.IDLE)
        private set
    var problem by mutableStateOf<Problem?>(null)
        private set
    var prompter by mutableStateOf(Prompter())
        private set
    var scanning by mutableStateOf(false)
        private set
    var found by mutableStateOf<List<Found>?>(null)
        private set

    val canConnect: Boolean
        get() = host.isNotBlank() && code.length == 6 && port.toIntOrNull() in 1..65535

    fun editHost(value: String) = save("host", value.trim()) { host = it }
    fun editPort(value: String) = save("port", value.filter(Char::isDigit).take(5)) { port = it }
    fun editCode(value: String) = save("code", value.filter(Char::isDigit).take(6)) { code = it }
    fun editScriptUrl(value: String) = save("scriptUrl", value) { scriptUrl = it }

    private fun save(key: String, value: String, apply: (String) -> Unit) {
        apply(value)
        prefs.edit().putString(key, value).apply()
        problem = null
    }

    fun changeKeepAwake(value: Boolean) {
        keepAwake = value
        prefs.edit().putBoolean("keepAwake", value).apply()
    }

    fun changeTheme(value: ThemeChoice) {
        theme = value
        prefs.edit().putString("theme", value.name).apply()
    }

    fun changeFullScreen(value: Boolean) {
        fullScreen = value
        prefs.edit().putBoolean("fullScreen", value).apply()
    }

    fun choose(computer: Found) {
        editHost(computer.host)
        editPort(computer.port.toString())
    }

    fun scan() {
        if (scanning) return
        scanning = true
        viewModelScope.launch {
            found = withContext(Dispatchers.IO) { runCatching { discover() }.getOrDefault(emptyList()) }
            scanning = false
        }
    }

    fun connect() {
        if (!canConnect || link == Link.CONNECTING) return
        link = Link.CONNECTING
        problem = null
        viewModelScope.launch {
            if (request("status")) {
                updatePaired(true)
            } else {
                link = Link.IDLE
                if (problem == null) problem = Problem.UNREACHABLE
            }
        }
    }

    fun disconnect() {
        updatePaired(false)
        link = Link.IDLE
        problem = null
        prompter = Prompter()
        viewModelScope.launch(io) { client.close() }
    }

    private fun updatePaired(value: Boolean) {
        paired = value
        prefs.edit().putBoolean("paired", value).apply()
    }

    /** Keeps the screen in step; runs while the app is visible. */
    suspend fun poll() {
        while (true) {
            if (paired) request("status")
            delay(if (link == Link.CONNECTED) 700 else 2000)
        }
    }

    fun command(name: String, value: Number? = null) {
        viewModelScope.launch { request(name, value) }
    }

    fun loadScript() {
        viewModelScope.launch { request("loadUrl", url = scriptUrl.trim()) }
    }

    private suspend fun request(command: String, value: Number? = null, url: String? = null): Boolean {
        val message = JSONObject().put("token", code).put("command", command)
        value?.let { message.put("value", it) }
        url?.let { message.put("url", it) }
        val address = host
        val number = port.toIntOrNull() ?: return false
        val reply = try {
            withContext(io) { client.send(address, number, message) }
        } catch (_: IOException) {
            if (paired) link = Link.LOST
            return false
        } catch (_: IllegalArgumentException) {
            return false
        }
        if (!reply.optBoolean("ok")) {
            if (reply.optString("error") == "unauthorized") {
                /* The code was changed on the computer: ask again. */
                updatePaired(false)
                link = Link.IDLE
                problem = Problem.WRONG_CODE
                withContext(io) { client.close() }
            }
            return false
        }
        link = Link.CONNECTED
        prompter = Prompter(
            title = reply.optString("title"),
            playing = reply.optBoolean("playing"),
            speed = reply.optDouble("speed", 0.0).toInt(),
            fontSize = reply.optInt("fontSize"),
            progress = reply.optDouble("progress", 0.0).toFloat().coerceIn(0f, 1f),
        )
        return true
    }

    override fun onCleared() = client.close()
}
