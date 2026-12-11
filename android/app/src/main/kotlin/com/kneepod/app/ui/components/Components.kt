package com.kneepod.app.ui.components

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.kneepod.app.ui.theme.Brand

/** The standard card: white-cream surface, 24 dp corners, a thin warm border, no shadow. */
@Composable
fun ByCard(
    modifier: Modifier = Modifier,
    color: Color = Brand.White,
    border: Color? = Brand.LineSoft,
    onClick: (() -> Unit)? = null,
    padding: PaddingValues = PaddingValues(20.dp),
    content: @Composable ColumnScope.() -> Unit,
) {
    val shape = MaterialTheme.shapes.large
    var m = modifier.fillMaxWidth().clip(shape).background(color)
    if (border != null) m = m.border(BorderStroke(1.dp, border), shape)
    if (onClick != null) m = m.clickable(onClick = onClick)
    Column(m.padding(padding), content = content)
}

/** Small spaced caps above a title: "TODAY", "YOUR PODS". */
@Composable
fun Eyebrow(text: String, modifier: Modifier = Modifier, color: Color = Brand.Stone) {
    Text(text.uppercase(), modifier, style = MaterialTheme.typography.labelMedium, color = color)
}

@Composable
fun PrimaryButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, enabled: Boolean = true, icon: ImageVector? = null) {
    Button(
        onClick = onClick, enabled = enabled,
        modifier = modifier.heightIn(min = 56.dp),
        shape = CircleShape,
        contentPadding = PaddingValues(horizontal = 28.dp, vertical = 14.dp),
        colors = ButtonDefaults.buttonColors(containerColor = Brand.Forest, contentColor = Brand.Cream),
    ) {
        Text(text, style = MaterialTheme.typography.labelLarge)
        if (icon != null) {
            Spacer(Modifier.width(10.dp))
            Icon(icon, contentDescription = null, modifier = Modifier.size(20.dp))
        }
    }
}

@Composable
fun SecondaryButton(text: String, onClick: () -> Unit, modifier: Modifier = Modifier, enabled: Boolean = true) {
    OutlinedButton(
        onClick = onClick, enabled = enabled,
        modifier = modifier.heightIn(min = 52.dp),
        shape = CircleShape,
        border = BorderStroke(1.5.dp, Brand.Forest.copy(alpha = if (enabled) 0.6f else 0.2f)),
        contentPadding = PaddingValues(horizontal = 24.dp, vertical = 12.dp),
        colors = ButtonDefaults.outlinedButtonColors(contentColor = Brand.Forest),
    ) { Text(text, style = MaterialTheme.typography.labelLarge) }
}

enum class Tone(val bg: Color, val fg: Color) {
    GOOD(Brand.Mint, Brand.ForestDeep),
    INFO(Brand.Sky, Brand.SkyInk),
    NOTICE(Brand.Butter, Color(0xFF6A5410)),
    WARM(Brand.Peach, Color(0xFF6B2412)),
    NEUTRAL(Brand.Sand, Brand.Stone),
}

/** A pill with a dot (or spinner) and words: never colour alone. */
@Composable
fun StatusChip(text: String, tone: Tone, modifier: Modifier = Modifier, busy: Boolean = false, onClick: (() -> Unit)? = null) {
    var m = modifier.clip(CircleShape).background(tone.bg)
    if (onClick != null) m = m.clickable(onClick = onClick)
    Row(m.padding(horizontal = 14.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
        if (busy) {
            CircularProgressIndicator(Modifier.size(12.dp), color = tone.fg, strokeWidth = 2.dp)
        } else {
            Box(Modifier.size(9.dp).clip(CircleShape).background(tone.fg))
        }
        Spacer(Modifier.width(8.dp))
        Text(text, style = MaterialTheme.typography.labelLarge, color = tone.fg)
    }
}

/** A calm full-width message: icon + words on a pastel. */
@Composable
fun FriendlyBanner(text: String, tone: Tone, modifier: Modifier = Modifier, action: String? = null, onAction: (() -> Unit)? = null) {
    val icon = when (tone) {
        Tone.GOOD -> Icons.Filled.CheckCircle
        Tone.NOTICE, Tone.WARM -> Icons.Filled.Warning
        else -> Icons.Filled.Info
    }
    Row(
        modifier.fillMaxWidth().clip(RoundedCornerShape(18.dp)).background(tone.bg).padding(16.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Icon(icon, contentDescription = null, tint = tone.fg, modifier = Modifier.size(22.dp))
        Spacer(Modifier.width(12.dp))
        Text(text, Modifier.weight(1f), style = MaterialTheme.typography.bodyMedium, color = tone.fg)
        if (action != null && onAction != null) {
            Text(
                action, Modifier.clip(CircleShape).clickable(onClick = onAction).padding(horizontal = 10.dp, vertical = 6.dp),
                style = MaterialTheme.typography.labelLarge, color = tone.fg,
            )
        }
    }
}

/** A stat tile: small label, big number with a unit, and a friendly footnote. */
@Composable
fun StatCard(
    label: String, value: String, modifier: Modifier = Modifier, unit: String? = null, note: String? = null,
    color: Color = Brand.White, chart: (@Composable () -> Unit)? = null,
) {
    ByCard(modifier, color = color, padding = PaddingValues(18.dp)) {
        Text(label, style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
        Row(verticalAlignment = Alignment.Bottom, modifier = Modifier.padding(top = 6.dp)) {
            Text(value, style = MaterialTheme.typography.headlineLarge, color = Brand.Ink)
            if (unit != null) {
                Spacer(Modifier.width(4.dp))
                Text(unit, style = MaterialTheme.typography.bodyMedium, color = Brand.Stone, modifier = Modifier.padding(bottom = 5.dp))
            }
        }
        if (chart != null) Box(Modifier.padding(top = 8.dp)) { chart() }
        if (note != null) Text(note, style = MaterialTheme.typography.bodySmall, color = Brand.Stone, modifier = Modifier.padding(top = 4.dp))
    }
}

/** Progress dots for a multi-step flow. */
@Composable
fun StepDots(count: Int, current: Int, modifier: Modifier = Modifier) {
    Row(modifier, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        repeat(count) { i ->
            val done = i <= current
            Box(
                Modifier.size(width = if (i == current) 26.dp else 10.dp, height = 10.dp)
                    .clip(CircleShape).background(if (done) Brand.Forest else Brand.Line),
            )
        }
    }
}

/** A circular ring that fills (Mint track, Forest arc) with a centred label. */
@Composable
fun CountdownRing(progress: Float, label: String, modifier: Modifier = Modifier, size: Dp = 160.dp) {
    val p by animateFloatAsState(progress.coerceIn(0f, 1f), tween(300), label = "ring")
    Box(modifier.size(size), contentAlignment = Alignment.Center) {
        Canvas(Modifier.size(size)) {
            val w = 14.dp.toPx()
            drawArc(Brand.Mint, 0f, 360f, false, style = Stroke(w), topLeft = androidx.compose.ui.geometry.Offset(w / 2, w / 2),
                size = androidx.compose.ui.geometry.Size(this.size.width - w, this.size.height - w))
            drawArc(Brand.Forest, -90f, 360f * p, false, style = Stroke(w, cap = StrokeCap.Round),
                topLeft = androidx.compose.ui.geometry.Offset(w / 2, w / 2),
                size = androidx.compose.ui.geometry.Size(this.size.width - w, this.size.height - w))
        }
        Text(label, style = MaterialTheme.typography.headlineMedium, color = Brand.Forest, textAlign = TextAlign.Center)
    }
}

/** A key/value line for detail cards (only shown in the technical details). */
@Composable
fun DetailRow(key: String, value: String) {
    Row(Modifier.fillMaxWidth().padding(vertical = 3.dp)) {
        Text(key, Modifier.weight(1f), style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
        Text(value, style = MaterialTheme.typography.bodySmall, fontWeight = FontWeight.SemiBold, color = Brand.Ink)
    }
}

/** A selectable big card with an illustration slot (exercise choice). */
@Composable
fun ChoiceCard(
    title: String, subtitle: String, color: Color, modifier: Modifier = Modifier, selected: Boolean = false,
    art: @Composable () -> Unit, onClick: () -> Unit,
) {
    Surface(
        onClick = onClick, modifier = modifier.fillMaxWidth(), shape = MaterialTheme.shapes.large, color = color,
        border = BorderStroke(if (selected) 2.dp else 1.dp, if (selected) Brand.Forest else Brand.LineSoft),
    ) {
        Row(Modifier.padding(18.dp), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(64.dp).clip(RoundedCornerShape(18.dp)).background(Brand.White.copy(alpha = 0.7f)), contentAlignment = Alignment.Center) { art() }
            Spacer(Modifier.width(16.dp))
            Column(Modifier.weight(1f)) {
                Text(title, style = MaterialTheme.typography.titleMedium, color = Brand.Ink)
                Text(subtitle, style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
            }
        }
    }
}
