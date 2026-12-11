package com.kneepod.app.ui.charts

import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.spring
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.kneepod.app.ui.theme.Brand
import com.kneepod.app.ui.theme.Nunito
import kotlin.math.cos
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** Target range for an exercise, in degrees of knee bend (0 = straight). */
data class Target(val low: Float, val high: Float)

private val axisStyle = TextStyle(fontFamily = Nunito, fontSize = 12.sp, color = Brand.Stone, fontWeight = FontWeight.SemiBold)

// ---------------------------------------------------------------- live dial ----

/**
 * Semicircle dial from 0° (straight, left) to [maxDeg] (right). The target band is Mint, the
 * needle Forest, the track Sand. The angle text sits in the middle (drawn by the caller).
 */
@Composable
fun AngleDial(angle: Float?, target: Target?, modifier: Modifier = Modifier, maxDeg: Float = 140f, content: @Composable () -> Unit = {}) {
    val shown by animateFloatAsState((angle ?: 0f).coerceIn(0f, maxDeg), spring(stiffness = 300f), label = "dial")
    val text = rememberTextMeasurer()
    val desc = if (angle == null) "Knee angle not available yet" else "Knee bent ${angle.toInt()} degrees" +
        (target?.let { ", aim ${it.low.toInt()} to ${it.high.toInt()}" } ?: "")
    Box(modifier.semantics { contentDescription = desc }, contentAlignment = Alignment.BottomCenter) {
        Canvas(Modifier.fillMaxWidth().height(190.dp)) {
            val stroke = 26.dp.toPx()
            val r = min(size.width / 2, size.height) - stroke / 2 - 14.dp.toPx()
            val c = Offset(size.width / 2, size.height - 6.dp.toPx())
            val tl = Offset(c.x - r, c.y - r)
            val sz = Size(r * 2, r * 2)
            fun sweep(deg: Float) = 180f * (deg / maxDeg)
            drawArc(Brand.Sand, 180f, 180f, false, tl, sz, style = Stroke(stroke, cap = StrokeCap.Round))
            if (target != null) {
                drawArc(Brand.Mint, 180f + sweep(target.low), sweep(target.high - target.low), false, tl, sz, style = Stroke(stroke))
            }
            if (angle != null) {
                drawArc(Brand.Forest.copy(alpha = 0.18f), 180f, sweep(shown), false, tl, sz, style = Stroke(stroke, cap = StrokeCap.Round))
            }
            // Tick labels 0, 45, 90, 135.
            for (d in listOf(0, 45, 90, 135)) {
                if (d > maxDeg) continue
                val a = Math.toRadians((180.0 + sweep(d.toFloat())))
                val p = Offset(c.x + (r - stroke / 2 - 16.dp.toPx()) * cos(a).toFloat(), c.y + (r - stroke / 2 - 16.dp.toPx()) * sin(a).toFloat())
                drawLabel(text, "$d°", p)
            }
            if (angle != null) {
                val a = Math.toRadians((180.0 + sweep(shown)))
                val tip = Offset(c.x + (r + stroke / 2) * cos(a).toFloat(), c.y + (r + stroke / 2) * sin(a).toFloat())
                val base = Offset(c.x + (r - stroke / 2) * cos(a).toFloat(), c.y + (r - stroke / 2) * sin(a).toFloat())
                drawLine(Brand.Forest, base, tip, 6.dp.toPx(), StrokeCap.Round)
                drawCircle(Brand.Forest, 9.dp.toPx(), tip)
                drawCircle(Brand.Cream, 4.dp.toPx(), tip)
            }
        }
        content()
    }
}

private fun DrawScope.drawLabel(text: TextMeasurer, s: String, center: Offset) {
    val l = text.measure(s, axisStyle)
    drawText(l, topLeft = Offset(center.x - l.size.width / 2f, center.y - l.size.height / 2f))
}

// --------------------------------------------------------------- live trace ----

/**
 * The last seconds of knee angle as a line (Forest) over a Mint target band, with a 0° line.
 * Null points break the line (link loss, gaps). Y range 0..[maxDeg] (grows if needed).
 */
@Composable
fun AngleTrace(
    points: List<Float?>, target: Target?, modifier: Modifier = Modifier, maxDeg: Float = 120f,
    capacity: Int = points.size, marks: List<Int> = emptyList(), summary: String? = null,
) {
    val text = rememberTextMeasurer()
    Canvas(modifier.semantics { if (summary != null) contentDescription = summary }) {
        val left = 34.dp.toPx()
        val bottom = 6.dp.toPx()
        val values = points.filterNotNull()
        val lo = min(-5f, values.minOrNull() ?: 0f)
        val hi = max(maxDeg, (values.maxOrNull() ?: 0f) + 5f)
        val plotW = size.width - left
        val plotH = size.height - bottom
        fun y(v: Float) = plotH * (1 - (v - lo) / (hi - lo))
        drawRoundRect(Brand.Sand.copy(alpha = 0.6f), Offset(left, 0f), Size(plotW, plotH), CornerRadius(14.dp.toPx()))
        if (target != null) {
            drawRect(Brand.Mint, Offset(left, y(target.high)), Size(plotW, y(target.low) - y(target.high)))
        }
        for (g in listOf(0f, 45f, 90f)) {
            if (g < lo || g > hi) continue
            drawLine(Brand.Line, Offset(left, y(g)), Offset(size.width, y(g)), 1.dp.toPx(),
                pathEffect = if (g == 0f) null else PathEffect.dashPathEffect(floatArrayOf(8f, 8f)))
            val l = text.measure("${g.toInt()}°", axisStyle)
            drawText(l, topLeft = Offset(0f, y(g) - l.size.height / 2f))
        }
        val n = max(capacity, 2)
        val step = plotW / (n - 1)
        for (m in marks) {
            val x = left + m * step
            drawLine(Brand.Rust.copy(alpha = 0.35f), Offset(x, 0f), Offset(x, plotH), 2.dp.toPx())
        }
        val path = Path()
        var pen = false
        points.forEachIndexed { i, v ->
            if (v == null) pen = false else {
                val x = left + i * step
                if (pen) path.lineTo(x, y(v)) else path.moveTo(x, y(v))
                pen = true
            }
        }
        drawPath(path, Brand.Forest, style = Stroke(3.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))
        points.indexOfLast { it != null }.takeIf { it >= 0 }?.let { i ->
            drawCircle(Brand.Forest, 5.dp.toPx(), Offset(left + i * step, y(points[i]!!)))
        }
    }
}

// --------------------------------------------------------------- trend line ----

data class TrendPoint(val label: String, val value: Float?)

/**
 * A rounded line chart of one value per day/session (best bend), with an optional dashed goal
 * line. Labels under the first, middle and last points.
 */
@Composable
fun TrendChart(points: List<TrendPoint>, modifier: Modifier = Modifier, goal: Float? = null, color: Color = Brand.Forest, unit: String = "°") {
    val text = rememberTextMeasurer()
    Canvas(modifier) {
        val left = 36.dp.toPx()
        val bottom = 22.dp.toPx()
        val vals = points.mapNotNull { it.value } + listOfNotNull(goal)
        if (vals.isEmpty()) return@Canvas
        val lo = (vals.min() - 10f).coerceAtLeast(0f)
        val hi = vals.max() + 10f
        val plotW = size.width - left
        val plotH = size.height - bottom
        fun y(v: Float) = plotH * (1 - (v - lo) / (hi - lo))
        val n = points.size
        fun x(i: Int) = left + if (n <= 1) plotW / 2 else plotW * i / (n - 1)
        for (k in 0..3) {
            val v = lo + (hi - lo) * k / 3
            drawLine(Brand.LineSoft, Offset(left, y(v)), Offset(size.width, y(v)), 1.dp.toPx())
            val l = text.measure("${v.toInt()}$unit", axisStyle)
            drawText(l, topLeft = Offset(0f, y(v) - l.size.height / 2f))
        }
        if (goal != null) {
            drawLine(Brand.Rust.copy(alpha = 0.6f), Offset(left, y(goal)), Offset(size.width, y(goal)), 2.dp.toPx(),
                pathEffect = PathEffect.dashPathEffect(floatArrayOf(12f, 10f)))
        }
        // Soft area under the line.
        val area = Path()
        val line = Path()
        var started = false
        var lastX = 0f
        points.forEachIndexed { i, p ->
            val v = p.value ?: return@forEachIndexed
            if (!started) { line.moveTo(x(i), y(v)); area.moveTo(x(i), plotH); area.lineTo(x(i), y(v)); started = true }
            else { line.lineTo(x(i), y(v)); area.lineTo(x(i), y(v)) }
            lastX = x(i)
        }
        if (started) {
            area.lineTo(lastX, plotH); area.close()
            drawPath(area, color.copy(alpha = 0.10f))
            drawPath(line, color, style = Stroke(3.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))
        }
        points.forEachIndexed { i, p ->
            val v = p.value ?: return@forEachIndexed
            drawCircle(Brand.White, 6.dp.toPx(), Offset(x(i), y(v)))
            drawCircle(color, 6.dp.toPx(), Offset(x(i), y(v)), style = Stroke(2.5.dp.toPx()))
        }
        val labelIdx = if (n <= 4) (0 until n).toList() else listOf(0, n / 2, n - 1)
        for (i in labelIdx) {
            val l = text.measure(points[i].label, axisStyle)
            val lx = (x(i) - l.size.width / 2f).coerceIn(left, size.width - l.size.width)
            drawText(l, topLeft = Offset(lx, plotH + 4.dp.toPx()))
        }
    }
}

/** A tiny line for stat cards. */
@Composable
fun Sparkline(values: List<Float>, modifier: Modifier = Modifier, color: Color = Brand.Forest) {
    Canvas(modifier) {
        if (values.size < 2) return@Canvas
        val lo = values.min()
        val hi = max(values.max(), lo + 1f)
        val path = Path()
        values.forEachIndexed { i, v ->
            val x = size.width * i / (values.size - 1)
            val y = size.height * (1 - (v - lo) / (hi - lo))
            if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
        }
        drawPath(path, color, style = Stroke(2.5.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round))
    }
}

// ---------------------------------------------------------------- week bars ----

data class Bar(val label: String, val value: Float, val highlight: Boolean = false)

/** Rounded bars (Mint, today/this week in Forest) with day labels; value labels on top. */
@Composable
fun BarChart(bars: List<Bar>, modifier: Modifier = Modifier, valueLabel: (Float) -> String = { if (it > 0) it.toInt().toString() else "" }) {
    val text = rememberTextMeasurer()
    Canvas(modifier) {
        if (bars.isEmpty()) return@Canvas
        val bottom = 22.dp.toPx()
        val top = 18.dp.toPx()
        val plotH = size.height - bottom - top
        val maxV = max(bars.maxOf { it.value }, 1f)
        val slot = size.width / bars.size
        val bw = min(slot * 0.56f, 34.dp.toPx())
        bars.forEachIndexed { i, b ->
            val cx = slot * i + slot / 2
            val h = if (b.value <= 0f) 6.dp.toPx() else max(plotH * b.value / maxV, 8.dp.toPx())
            val color = when {
                b.value <= 0f -> Brand.LineSoft
                b.highlight -> Brand.Forest
                else -> Brand.Mint
            }
            drawRoundRect(color, Offset(cx - bw / 2, top + plotH - h), Size(bw, h), CornerRadius(bw / 2.6f))
            val v = valueLabel(b.value)
            if (v.isNotEmpty()) {
                val l = text.measure(v, axisStyle)
                drawText(l, topLeft = Offset(cx - l.size.width / 2f, top + plotH - h - l.size.height - 2.dp.toPx()))
            }
            val l = text.measure(b.label, axisStyle.copy(color = if (b.highlight) Brand.Forest else Brand.Stone))
            drawText(l, topLeft = Offset(cx - l.size.width / 2f, size.height - l.size.height))
        }
    }
}

/** Legend item: a coloured swatch and its words. */
@Composable
fun LegendText(text: String, modifier: Modifier = Modifier) {
    Column(modifier) { Text(text, style = MaterialTheme.typography.bodySmall, color = Brand.Stone) }
}
