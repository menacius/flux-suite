package com.omniatv.flux.prompterremote.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Computer
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.WifiFind
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedCard
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.omniatv.flux.prompterremote.Link
import com.omniatv.flux.prompterremote.Problem
import com.omniatv.flux.prompterremote.R
import com.omniatv.flux.prompterremote.RemoteViewModel

@Composable
fun ConnectScreen(model: RemoteViewModel, openSettings: () -> Unit) {
    Screen(
        title = stringResource(R.string.title_short),
        actions = {
            IconButton(onClick = openSettings) {
                Icon(Icons.Outlined.Settings, stringResource(R.string.settings))
            }
        },
    ) {
        Text(stringResource(R.string.connect_title), style = MaterialTheme.typography.headlineSmall)
        Text(
            stringResource(R.string.connect_help),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )

        FilledTonalButton(
            onClick = model::scan,
            enabled = !model.scanning,
            modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
        ) {
            if (model.scanning) {
                CircularProgressIndicator(Modifier.size(18.dp), strokeWidth = 2.dp)
            } else {
                Icon(Icons.Outlined.WifiFind, null, Modifier.size(18.dp))
            }
            androidx.compose.foundation.layout.Spacer(Modifier.width(8.dp))
            Text(stringResource(if (model.scanning) R.string.scanning else R.string.scan))
        }

        val found = model.found
        if (found != null && !model.scanning) {
            if (found.isEmpty()) {
                Text(stringResource(R.string.none_found), color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            found.forEach { computer ->
                OutlinedCard(Modifier.fillMaxWidth().clickable { model.choose(computer) }) {
                    ListItem(
                        headlineContent = { Text("${computer.host}:${computer.port}") },
                        supportingContent = { Text(computer.title.ifBlank { computer.name }) },
                        leadingContent = { Icon(Icons.Outlined.Computer, null) },
                    )
                }
            }
        }

        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.Top) {
            OutlinedTextField(
                value = model.host,
                onValueChange = model::editHost,
                label = { Text(stringResource(R.string.address)) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Next),
                modifier = Modifier.weight(1f),
            )
            OutlinedTextField(
                value = model.port,
                onValueChange = model::editPort,
                label = { Text(stringResource(R.string.port)) },
                singleLine = true,
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number, imeAction = ImeAction.Next),
                modifier = Modifier.width(96.dp),
            )
        }
        OutlinedTextField(
            value = model.code,
            onValueChange = model::editCode,
            label = { Text(stringResource(R.string.code)) },
            supportingText = {
                Text(
                    stringResource(
                        if (model.problem == Problem.WRONG_CODE) R.string.error_code else R.string.code_help,
                    ),
                )
            },
            isError = model.problem == Problem.WRONG_CODE,
            singleLine = true,
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.NumberPassword, imeAction = ImeAction.Go),
            keyboardActions = KeyboardActions(onGo = { model.connect() }),
            modifier = Modifier.fillMaxWidth(),
        )

        if (model.problem == Problem.UNREACHABLE) {
            Text(stringResource(R.string.error_unreachable), color = MaterialTheme.colorScheme.error)
        }

        Button(
            onClick = model::connect,
            enabled = model.canConnect && model.link != Link.CONNECTING,
            modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
        ) {
            Text(stringResource(if (model.link == Link.CONNECTING) R.string.status_connecting else R.string.connect))
        }
    }
}
