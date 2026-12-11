package com.visorcraft.sugar1toolbox.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.visorcraft.sugar1toolbox.helper.HelperClient
import com.visorcraft.sugar1toolbox.helper.HelperReply
import com.visorcraft.sugar1toolbox.helper.KeymapStatus
import com.visorcraft.sugar1toolbox.helper.KeymapStatusParser
import com.visorcraft.sugar1toolbox.helper.adoptPolledKeymap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

private enum class KeymapKind(val label: String) {
    NONE("None"), BUTTON("Button"), KEY("Key"), TOUCH("Touch"),
}

private data class KeymapDraft(
    val kind: KeymapKind,
    val code: Int = 0,
    val panel: Int = 0,
    val x: Int = 0,
    val y: Int = 0,
)

private val keymapLabels = mapOf(
    "btn_a" to "A",
    "btn_b" to "B",
    "btn_x" to "X",
    "btn_y" to "Y",
    "btn_tl" to "L1",
    "btn_tr" to "R1",
    "btn_select" to "Select",
    "btn_start" to "Start",
    "btn_mode" to "Mode",
    "btn_thumbl" to "L3",
    "btn_thumbr" to "R3",
)

private val commonButtons = listOf(
    "A" to 304, "B" to 305, "X" to 307, "Y" to 308,
    "L1" to 310, "R1" to 311, "Select" to 314, "Start" to 315,
)
private val commonKeys = listOf(
    "Esc" to 1, "Enter" to 28, "Space" to 57, "Tab" to 15,
    "Backspace" to 14, "Left" to 105, "Right" to 106, "Up" to 103, "Down" to 108,
)

private fun parseKeymapAction(text: String): KeymapDraft {
    val parts = text.split(':')
    return when (parts[0]) {
        "button" -> KeymapDraft(KeymapKind.BUTTON, code = parts.getOrNull(1)?.toIntOrNull() ?: 304)
        "key" -> KeymapDraft(KeymapKind.KEY, code = parts.getOrNull(1)?.toIntOrNull() ?: 28)
        "touch" -> KeymapDraft(
            KeymapKind.TOUCH,
            panel = parts.getOrNull(1)?.toIntOrNull()?.coerceIn(0, 1) ?: 0,
            x = parts.getOrNull(2)?.toIntOrNull() ?: 0,
            y = parts.getOrNull(3)?.toIntOrNull() ?: 0,
        )
        else -> KeymapDraft(KeymapKind.NONE)
    }
}

private fun defaultAction(kind: KeymapKind): String = when (kind) {
    KeymapKind.NONE -> "none"
    KeymapKind.BUTTON -> "button:304"
    KeymapKind.KEY -> "key:28"
    KeymapKind.TOUCH -> "touch:0:540:1080"
}

internal fun updateKeymapFocusedField(current: String?, field: String, focused: Boolean): String? =
    if (focused) field else current?.takeUnless { it == field }

@Composable
fun KeymapScreen(client: HelperClient, onBack: () -> Unit) {
    var status by remember { mutableStateOf<KeymapStatus?>(null) }
    var stale by remember { mutableStateOf(false) }
    var problem by remember { mutableStateOf<String?>(null) }
    var commandError by remember { mutableStateOf<String?>(null) }
    var pollTrigger by remember { mutableStateOf(0) }
    var focusedField by remember { mutableStateOf<String?>(null) }
    var commandInFlight by remember { mutableStateOf(false) }
    val interacting = focusedField != null || commandInFlight
    val scope = rememberCoroutineScope()

    fun send(command: String) {
        commandInFlight = true
        scope.launch {
            val outcome = withContext(Dispatchers.IO) {
                try {
                    Result.success(client.request(command))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }
            outcome.fold(
                onSuccess = { reply ->
                    if (HelperReply.isError(reply)) {
                        commandError = HelperReply.message(reply)
                    } else {
                        commandError = null
                        pollTrigger++
                    }
                    commandInFlight = false
                },
                onFailure = {
                    commandError = it.message ?: it::class.java.simpleName
                    commandInFlight = false
                },
            )
        }
    }

    fun update(button: String, action: String) {
        val current = status ?: return
        status = current.copy(actions = current.actions + (button to action))
        send("set-keymap $button $action")
    }

    LaunchedEffect(pollTrigger) {
        while (true) {
            val result = withContext(Dispatchers.IO) {
                try {
                    Result.success(KeymapStatusParser.parse(client.request("keymap")))
                } catch (e: Exception) {
                    Result.failure(e)
                }
            }
            result.fold(
                onSuccess = {
                    status = adoptPolledKeymap(status ?: it, it, interacting)
                    stale = false
                    problem = null
                },
                onFailure = {
                    stale = true
                    problem = it.message ?: it::class.java.simpleName
                },
            )
            delay(1000)
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize()
            .verticalScroll(rememberScrollState())
            .padding(24.dp),
    ) {
        TextButton(onClick = onBack) {
            Text("Back")
        }
        Text("Key mapping", fontSize = 24.sp, fontWeight = FontWeight.Bold)
        Spacer(Modifier.height(8.dp))
        Text(
            "One global mapping applies to every game; these are not per-game profiles.",
            style = MaterialTheme.typography.bodySmall,
        )
        Spacer(Modifier.height(12.dp))

        val current = status
        if (current == null) {
            Text(waitingHeadline(problem), fontSize = 18.sp, fontWeight = FontWeight.Medium)
            problem?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
            return@Column
        }
        if (stale) {
            Text(
                "Helper not responding — showing the last values it reported.",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.error,
            )
            problem?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
            Spacer(Modifier.height(8.dp))
        }

        for (button in KeymapStatusParser.buttons) {
            KeymapRow(
                label = keymapLabels.getValue(button),
                action = current.actions.getValue(button),
                onFieldFocus = { field, focused ->
                    focusedField = updateKeymapFocusedField(focusedField, "$button.$field", focused)
                },
                onChange = { update(button, it) },
            )
            HorizontalDivider(modifier = Modifier.padding(vertical = 12.dp))
        }

        commandError?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
            Spacer(Modifier.height(12.dp))
        }
        Button(onClick = { send("keymap-reset") }) {
            Text("Reset key mapping")
        }
    }
}

@Composable
private fun KeymapRow(
    label: String,
    action: String,
    onFieldFocus: (String, Boolean) -> Unit,
    onChange: (String) -> Unit,
) {
    val parsed = remember(action) { parseKeymapAction(action) }
    var code by remember(action) { mutableStateOf(parsed.code.takeIf { it > 0 }?.toString() ?: "") }
    var x by remember(action) { mutableStateOf(parsed.x.toString()) }
    var y by remember(action) { mutableStateOf(parsed.y.toString()) }
    var validationError by remember(action) { mutableStateOf<String?>(null) }

    DisposableEffect(label) {
        onDispose {
            onFieldFocus("code", false)
            onFieldFocus("x", false)
            onFieldFocus("y", false)
        }
    }

    Column(modifier = Modifier.fillMaxWidth()) {
        Text(label, style = MaterialTheme.typography.titleMedium)
        Text(action, style = MaterialTheme.typography.bodySmall)
        Spacer(Modifier.height(8.dp))
        ChoicePicker(
            title = "Action",
            choices = KeymapKind.entries.map { it.label to it },
            selected = parsed.kind,
            onSelect = { onChange(defaultAction(it)) },
        )

        when (parsed.kind) {
            KeymapKind.NONE -> Unit
            KeymapKind.BUTTON, KeymapKind.KEY -> {
                val choices = if (parsed.kind == KeymapKind.BUTTON) commonButtons else commonKeys
                CodeEditor(
                    code = code,
                    choices = choices,
                    onCodeChange = { code = it },
                    onFocusChange = { onFieldFocus("code", it) },
                    onApply = {
                        val value = code.toIntOrNull()
                        if (value == null || value <= 0) {
                            validationError = "Enter a positive input code."
                        } else {
                            validationError = null
                            val prefix = if (parsed.kind == KeymapKind.BUTTON) "button" else "key"
                            onChange("$prefix:$value")
                        }
                    },
                )
            }
            KeymapKind.TOUCH -> {
                Spacer(Modifier.height(8.dp))
                ChoicePicker(
                    title = "Panel",
                    choices = listOf("Display 0" to 0, "Display 1" to 1),
                    selected = parsed.panel,
                    onSelect = { panel ->
                        val maxY = if (panel == 0) 2160 else 1240
                        val nextY = (y.toIntOrNull() ?: 0).coerceAtMost(maxY)
                        onChange("touch:$panel:${x.toIntOrNull() ?: 0}:$nextY")
                    },
                )
                Spacer(Modifier.height(8.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(
                        value = x,
                        onValueChange = { x = it },
                        label = { Text("X (0–1080)") },
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                        singleLine = true,
                        modifier = Modifier
                            .weight(1f)
                            .onFocusChanged { onFieldFocus("x", it.isFocused) },
                    )
                    OutlinedTextField(
                        value = y,
                        onValueChange = { y = it },
                        label = { Text("Y (0–${if (parsed.panel == 0) 2160 else 1240})") },
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                        singleLine = true,
                        modifier = Modifier
                            .weight(1f)
                            .onFocusChanged { onFieldFocus("y", it.isFocused) },
                    )
                }
                Spacer(Modifier.height(8.dp))
                TouchPreview(
                    panel = parsed.panel,
                    x = x.toIntOrNull() ?: 0,
                    y = y.toIntOrNull() ?: 0,
                    onTap = { newX, newY ->
                        x = newX.toString()
                        y = newY.toString()
                    },
                )
                Spacer(Modifier.height(8.dp))
                Button(onClick = {
                    val newX = x.toIntOrNull()
                    val newY = y.toIntOrNull()
                    val maxY = if (parsed.panel == 0) 2160 else 1240
                    if (newX == null || newY == null || newX !in 0..1080 || newY !in 0..maxY) {
                        validationError = "Coordinates must fit the selected panel."
                    } else {
                        validationError = null
                        onChange("touch:${parsed.panel}:$newX:$newY")
                    }
                }) {
                    Text("Apply touch point")
                }
            }
        }
        validationError?.let {
            Text(it, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
        }
    }
}

@Composable
private fun <T> ChoicePicker(
    title: String,
    choices: List<Pair<String, T>>,
    selected: T,
    onSelect: (T) -> Unit,
) {
    var expanded by remember { mutableStateOf(false) }
    Box {
        Button(onClick = { expanded = true }) {
            Text("$title: ${choices.firstOrNull { it.second == selected }?.first ?: selected.toString()}")
        }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            for ((label, value) in choices) {
                DropdownMenuItem(
                    text = { Text(label) },
                    onClick = {
                        expanded = false
                        onSelect(value)
                    },
                )
            }
        }
    }
}

@Composable
private fun CodeEditor(
    code: String,
    choices: List<Pair<String, Int>>,
    onCodeChange: (String) -> Unit,
    onFocusChange: (Boolean) -> Unit,
    onApply: () -> Unit,
) {
    Spacer(Modifier.height(8.dp))
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        OutlinedTextField(
            value = code,
            onValueChange = onCodeChange,
            label = { Text("Input code") },
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
            singleLine = true,
            modifier = Modifier
                .weight(1f)
                .onFocusChanged { onFocusChange(it.isFocused) },
        )
        ChoicePicker(
            title = "Common",
            choices = choices.map { (label, value) -> "$label ($value)" to value },
            selected = code.toIntOrNull(),
            onSelect = { onCodeChange(it.toString()) },
        )
    }
    Spacer(Modifier.height(8.dp))
    Button(onClick = onApply) {
        Text("Apply code")
    }
}

@Composable
private fun TouchPreview(panel: Int, x: Int, y: Int, onTap: (Int, Int) -> Unit) {
    val maxY = if (panel == 0) 2160 else 1240
    val color = MaterialTheme.colorScheme.primary
    val background = MaterialTheme.colorScheme.surfaceVariant
    Canvas(
        modifier = Modifier
            .fillMaxWidth()
            .aspectRatio(1080f / maxY.toFloat())
            .background(background)
            .pointerInput(panel) {
                detectTapGestures { offset ->
                    onTap(
                        (offset.x * 1080f / size.width).roundToInt().coerceIn(0, 1080),
                        (offset.y * maxY / size.height).roundToInt().coerceIn(0, maxY),
                    )
                }
            },
    ) {
        val pointX = x.coerceIn(0, 1080) * size.width / 1080f
        val pointY = y.coerceIn(0, maxY) * size.height / maxY.toFloat()
        drawCircle(color = color, radius = 12.dp.toPx(), center = Offset(pointX, pointY))
        drawCircle(color = background, radius = 6.dp.toPx(), center = Offset(pointX, pointY))
    }
    Spacer(Modifier.size(4.dp))
    Text("Tap the preview to place the point.", style = MaterialTheme.typography.bodySmall)
}
