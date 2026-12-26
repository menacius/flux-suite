package com.omniatv.flux.prompterremote.ui

import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.outlined.KeyboardArrowUp
import androidx.compose.material.icons.outlined.Remove
import androidx.compose.material.icons.outlined.Replay
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.SkipNext
import androidx.compose.material.icons.outlined.SkipPrevious
import androidx.compose.material.icons.outlined.Stop
import androidx.compose.material3.Card
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalIconButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LargeFloatingActionButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.role
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LifecycleEventEffect
import com.omniatv.flux.prompterremote.Link
import com.omniatv.flux.prompterremote.R
import com.omniatv.flux.prompterremote.RemoteViewModel
import kotlin.math.abs

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun ControlScreen(model: RemoteViewModel, openSettings: () -> Unit) {
    val state = model.prompter
    val online = model.link == Link.CONNECTED
    var sliderMode by rememberSaveable { mutableStateOf(false) }
    val haptics = LocalHapticFeedback.current
    fun press(command: String, value: Number? = null) {
        haptics.performHapticFeedback(HapticFeedbackType.LongPress)
        model.command(command, value)
    }

    Screen(
        title = stringResource(R.string.title_short),
        actions = {
            IconButton(onClick = openSettings) {
                Icon(Icons.Outlined.Settings, stringResource(R.string.settings))
            }
        },
    ) {
        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(
                    state.title.ifBlank { stringResource(R.string.untitled) },
                    style = MaterialTheme.typography.titleLarge,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
                Text(
                    stringResource(
                        when (model.link) {
                            Link.CONNECTED -> R.string.status_connected
                            Link.LOST -> R.string.status_lost
                            else -> R.string.status_connecting
                        },
                    ),
                    style = MaterialTheme.typography.labelLarge,
                    color = if (model.link == Link.LOST) MaterialTheme.colorScheme.error
                    else MaterialTheme.colorScheme.onSurfaceVariant,
                )
                val progressLabel = stringResource(R.string.progress)
                LinearProgressIndicator(
                    progress = { state.progress },
                    modifier = Modifier.fillMaxWidth().semantics { contentDescription = progressLabel },
                )
            }
        }

        SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
            listOf(R.string.mode_buttons, R.string.mode_slider).forEachIndexed { index, label ->
                SegmentedButton(
                    selected = sliderMode == (index == 1),
                    onClick = { sliderMode = index == 1 },
                    shape = SegmentedButtonDefaults.itemShape(index, 2),
                ) { Text(stringResource(label)) }
            }
        }

        if (sliderMode) {
            ScrollSlider(model, online)
            PlayButton(state.playing, online) { press("playPause") }
        } else {
            HoldButton(Icons.Outlined.KeyboardArrowUp, stringResource(R.string.hold_back), online, model, -5.0)
            PlayButton(state.playing, online) { press("playPause") }
            HoldButton(Icons.Outlined.KeyboardArrowDown, stringResource(R.string.hold_forward), online, model, 5.0)
        }

        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Action(Icons.Outlined.Stop, R.string.stop, online, Modifier.weight(1f)) { press("stop") }
            Action(Icons.Outlined.Replay, R.string.restart, online, Modifier.weight(1f)) { press("restart") }
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Action(Icons.Outlined.SkipPrevious, R.string.previous_marker, online, Modifier.weight(1f)) {
                press("previousMarker")
            }
            Action(Icons.Outlined.SkipNext, R.string.next_marker, online, Modifier.weight(1f)) {
                press("nextMarker")
            }
        }

        Card(Modifier.fillMaxWidth()) {
            Column(Modifier.padding(horizontal = 16.dp, vertical = 8.dp)) {
                Stepper(
                    R.string.speed, stringResource(R.string.speed_value, state.speed),
                    R.string.slower, R.string.faster, online,
                ) { press("speedDelta", it * 10) }
                Stepper(
                    R.string.text_size, stringResource(R.string.size_value, state.fontSize),
                    R.string.smaller, R.string.larger, online,
                ) { press("fontSizeDelta", it * 4) }
            }
        }
    }
}

@Composable
private fun PlayButton(playing: Boolean, enabled: Boolean, onClick: () -> Unit) {
    val scheme = MaterialTheme.colorScheme
    Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally) {
        LargeFloatingActionButton(
            onClick = { if (enabled) onClick() },
            containerColor = when {
                !enabled -> scheme.surfaceVariant
                playing -> scheme.primary
                else -> scheme.primaryContainer
            },
            contentColor = when {
                !enabled -> scheme.onSurfaceVariant
                playing -> scheme.onPrimary
                else -> scheme.onPrimaryContainer
            },
            modifier = Modifier.size(128.dp),
        ) {
            Icon(
                if (playing) Icons.Filled.Pause else Icons.Filled.PlayArrow,
                stringResource(if (playing) R.string.pause else R.string.play),
                Modifier.size(64.dp),
            )
        }
    }
}

/** Scrolls while a finger is on it. */
@Composable
private fun HoldButton(
    icon: ImageVector,
    label: String,
    enabled: Boolean,
    model: RemoteViewModel,
    jog: Double,
) {
    var held by remember { mutableStateOf(false) }
    val haptics = LocalHapticFeedback.current
    val allowed by rememberUpdatedState(enabled)
    fun release() {
        if (held) {
            held = false
            model.command("jog", 0.0)
        }
    }
    /* Leaving the screen or the app must not leave it scrolling. */
    DisposableEffect(Unit) { onDispose { release() } }
    LifecycleEventEffect(Lifecycle.Event.ON_PAUSE) { release() }

    Surface(
        color = if (held) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.secondaryContainer,
        contentColor = if (held) MaterialTheme.colorScheme.onSecondary
        else MaterialTheme.colorScheme.onSecondaryContainer,
        shape = MaterialTheme.shapes.extraLarge,
        modifier = Modifier
            .fillMaxWidth()
            .heightIn(min = 80.dp)
            .semantics { role = Role.Button }
            .pointerInput(Unit) {
                detectTapGestures(onPress = {
                    if (!allowed) return@detectTapGestures
                    held = true
                    haptics.performHapticFeedback(HapticFeedbackType.LongPress)
                    model.command("jog", jog)
                    tryAwaitRelease()
                    release()
                })
            },
    ) {
        Column(
            Modifier.padding(12.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.Center,
        ) {
            Icon(icon, null, Modifier.size(32.dp))
            Text(label, style = MaterialTheme.typography.labelLarge)
        }
    }
}

/** Up is back, down is forward; it springs to the middle. */
@Composable
private fun ScrollSlider(model: RemoteViewModel, enabled: Boolean) {
    var value by remember { mutableFloatStateOf(0f) }
    fun release() {
        if (value != 0f) {
            value = 0f
            model.command("jog", 0.0)
        }
    }
    DisposableEffect(Unit) { onDispose { release() } }
    LifecycleEventEffect(Lifecycle.Event.ON_PAUSE) { release() }

    Card(Modifier.fillMaxWidth()) {
        Column(Modifier.padding(16.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Slider(
                value = value,
                onValueChange = { raw ->
                    /* Whole steps, so a drag is not a flood of commands. */
                    val next = if (abs(raw) < 0.5f) 0f else Math.round(raw * 2) / 2f
                    if (next != value) {
                        value = next
                        model.command("jog", next.toDouble())
                    }
                },
                onValueChangeFinished = { release() },
                valueRange = -5f..5f,
                enabled = enabled,
                modifier = Modifier.height(96.dp),
            )
            Text(
                stringResource(R.string.slider_help),
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
    }
}

@Composable
private fun Action(icon: ImageVector, label: Int, enabled: Boolean, modifier: Modifier, onClick: () -> Unit) {
    OutlinedButton(onClick = onClick, enabled = enabled, modifier = modifier.heightIn(min = 56.dp)) {
        Icon(icon, null, Modifier.size(20.dp))
        Spacer(Modifier.width(8.dp))
        Text(stringResource(label))
    }
}

@Composable
private fun Stepper(label: Int, value: String, less: Int, more: Int, enabled: Boolean, step: (Int) -> Unit) {
    Row(Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(stringResource(label), style = MaterialTheme.typography.titleMedium)
            Text(value, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        FilledTonalIconButton(onClick = { step(-1) }, enabled = enabled, modifier = Modifier.size(48.dp)) {
            Icon(Icons.Outlined.Remove, stringResource(less))
        }
        Spacer(Modifier.width(12.dp))
        FilledTonalIconButton(onClick = { step(1) }, enabled = enabled, modifier = Modifier.size(48.dp)) {
            Icon(Icons.Outlined.Add, stringResource(more))
        }
    }
}
