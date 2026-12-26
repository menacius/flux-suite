package com.omniatv.flux.prompterremote.ui

import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.omniatv.flux.prompterremote.Link
import com.omniatv.flux.prompterremote.R
import com.omniatv.flux.prompterremote.RemoteViewModel
import com.omniatv.flux.prompterremote.ThemeChoice

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun SettingsScreen(model: RemoteViewModel, back: () -> Unit) {
    val context = LocalContext.current
    val version = remember { context.packageManager.getPackageInfo(context.packageName, 0).versionName.orEmpty() }
    var sent by remember { mutableStateOf(false) }

    Screen(
        title = stringResource(R.string.settings),
        navigation = {
            IconButton(onClick = back) {
                Icon(Icons.AutoMirrored.Outlined.ArrowBack, stringResource(R.string.back))
            }
        },
    ) {
        if (model.paired) {
            Text(stringResource(R.string.load_script), style = MaterialTheme.typography.titleMedium)
            OutlinedTextField(
                value = model.scriptUrl,
                onValueChange = {
                    sent = false
                    model.editScriptUrl(it)
                },
                label = { Text(stringResource(R.string.script_url)) },
                supportingText = if (sent) {
                    { Text(stringResource(R.string.load_sent)) }
                } else {
                    null
                },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri),
                modifier = Modifier.fillMaxWidth(),
            )
            FilledTonalButton(
                onClick = {
                    model.loadScript()
                    sent = true
                },
                enabled = model.link == Link.CONNECTED && model.scriptUrl.isNotBlank(),
                modifier = Modifier.heightIn(min = 48.dp),
            ) { Text(stringResource(R.string.load)) }
            HorizontalDivider()
        }

        Text(stringResource(R.string.theme), style = MaterialTheme.typography.titleMedium)
        SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
            ThemeChoice.entries.forEachIndexed { index, choice ->
                SegmentedButton(
                    selected = model.theme == choice,
                    onClick = { model.changeTheme(choice) },
                    shape = SegmentedButtonDefaults.itemShape(index, ThemeChoice.entries.size),
                ) {
                    Text(
                        stringResource(
                            when (choice) {
                                ThemeChoice.SYSTEM -> R.string.theme_system
                                ThemeChoice.LIGHT -> R.string.theme_light
                                ThemeChoice.DARK -> R.string.theme_dark
                            },
                        ),
                    )
                }
            }
        }

        ListItem(
            headlineContent = { Text(stringResource(R.string.full_screen)) },
            supportingContent = { Text(stringResource(R.string.full_screen_help)) },
            trailingContent = { Switch(checked = model.fullScreen, onCheckedChange = null) },
            modifier = Modifier.toggleable(
                value = model.fullScreen,
                role = Role.Switch,
                onValueChange = model::changeFullScreen,
            ),
        )

        ListItem(
            headlineContent = { Text(stringResource(R.string.keep_awake)) },
            supportingContent = { Text(stringResource(R.string.keep_awake_help)) },
            trailingContent = { Switch(checked = model.keepAwake, onCheckedChange = null) },
            modifier = Modifier.toggleable(
                value = model.keepAwake,
                role = Role.Switch,
                onValueChange = model::changeKeepAwake,
            ),
        )

        if (model.paired) {
            HorizontalDivider()
            ListItem(
                headlineContent = { Text("${model.host}:${model.port}") },
                supportingContent = { Text("Flux Broadcaster") },
            )
            OutlinedButton(
                onClick = {
                    model.disconnect()
                    back()
                },
                modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
            ) { Text(stringResource(R.string.disconnect)) }
        }

        Text(
            stringResource(R.string.app_name) + "\n" + stringResource(R.string.version, version) + " · OmniaTV",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}
