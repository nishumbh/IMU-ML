package com.kneepod.app.ui.brand

import android.annotation.SuppressLint
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.buildAnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.withStyle
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.kneepod.app.ui.theme.Brand
import com.kneepod.app.ui.theme.Nunito
import kotlin.math.cos
import kotlin.math.sin

/*
 * LOGO SLOTS (docs/APP_UX_PLAN.md, section 3). Drop the files in and they are used; no code change:
 *   res/drawable/brand_logo.xml  (or res/drawable-nodpi/brand_logo.png)  mark + "BraceYourself" lockup
 *   res/drawable/brand_mark.xml  (or res/drawable-nodpi/brand_mark.png)  the symbol only, square
 * Until then BrandLogo() shows the wordmark in Nunito and BrandMark() the knee-angle mark.
 */

@SuppressLint("DiscouragedApi")
@Composable
private fun drawableOrNull(name: String): Int? {
    val context = LocalContext.current
    return remember(name) {
        context.resources.getIdentifier(name, "drawable", context.packageName).takeIf { it != 0 }
    }
}

/** The horizontal logo lockup. [height] is the logo height; the wordmark scales with it. */
@Composable
fun BrandLogo(modifier: Modifier = Modifier, height: Dp = 32.dp) {
    val res = drawableOrNull("brand_logo")
    if (res != null) {
        Image(painterResource(res), contentDescription = "Brace Yourself", modifier = modifier.height(height))
    } else {
        Text(
            buildAnnotatedString {
                withStyle(SpanStyle(color = Brand.Forest)) { append("Brace") }
                withStyle(SpanStyle(color = Brand.Rust)) { append("Yourself") }
            },
            modifier = modifier,
            style = TextStyle(fontFamily = Nunito, fontWeight = FontWeight.ExtraBold, fontSize = (height.value * 0.72f).sp),
        )
    }
}

/** The square brand mark (app header, splash). Falls back to the knee-angle mark on a Mint tile. */
@Composable
fun BrandMark(modifier: Modifier = Modifier, size: Dp = 40.dp) {
    val res = drawableOrNull("brand_mark")
    if (res != null) {
        Image(painterResource(res), contentDescription = "Brace Yourself", modifier = modifier.size(size))
    } else {
        Box(
            modifier.size(size).clip(RoundedCornerShape(size * 0.3f)).background(Brand.Mint),
            contentAlignment = Alignment.Center,
        ) { KneeMark(Modifier.size(size * 0.7f), color = Brand.Forest, strokeWidth = size * 0.07f) }
    }
}

/**
 * The cover's knee-angle mark: thigh and shin as two strokes meeting at the knee, with the
 * angle arc between them. Exactly what the kit measures.
 */
@Composable
fun KneeMark(modifier: Modifier = Modifier, color: Color = Brand.Forest, strokeWidth: Dp = 3.dp, angleDeg: Float = 60f) {
    Canvas(modifier) { drawKneeMark(color, strokeWidth.toPx(), angleDeg) }
}

fun DrawScope.drawKneeMark(color: Color, stroke: Float, angleDeg: Float) {
    val w = size.width
    val h = size.height
    val knee = Offset(w * 0.42f, h * 0.48f)
    val hip = Offset(w * 0.10f, h * 0.12f)
    val len = (knee - hip).getDistance()
    // Shin hangs from the knee, bent by angleDeg away from the straight-leg line.
    val thighDir = (knee - hip) / len
    val a = Math.toRadians(angleDeg.toDouble())
    val shinDir = Offset(
        (thighDir.x * cos(a) - thighDir.y * sin(a)).toFloat(),
        (thighDir.x * sin(a) + thighDir.y * cos(a)).toFloat(),
    )
    val ankle = knee + shinDir * (len * 1.05f)
    drawLine(color, hip, knee, stroke, StrokeCap.Round)
    drawLine(color, knee, ankle, stroke, StrokeCap.Round)
    drawCircle(color, stroke * 1.3f, knee)
    val r = len * 0.38f
    val start = Math.toDegrees(kotlin.math.atan2(thighDir.y.toDouble(), thighDir.x.toDouble())).toFloat()
    drawArc(
        color.copy(alpha = color.alpha * 0.7f), start, angleDeg, useCenter = false,
        topLeft = knee - Offset(r, r), size = Size(r * 2, r * 2), style = Stroke(stroke * 0.7f, cap = StrokeCap.Round),
    )
}

/**
 * The calm page background: Cream with large, soft pastel shapes (Peach top right, Mint bottom
 * left, a hint of Sky) and, when [watermark] is set, a faint knee-angle mark. Static: no motion.
 */
@Composable
fun PastelBackground(modifier: Modifier = Modifier, watermark: Boolean = false, content: @Composable BoxScope.() -> Unit) {
    Box(modifier.fillMaxSize().background(Brand.Cream)) {
        Canvas(Modifier.fillMaxSize()) {
            fun blob(color: Color, cx: Float, cy: Float, r: Float) = drawCircle(
                Brush.radialGradient(listOf(color, color.copy(alpha = 0f)), center = Offset(cx, cy), radius = r),
                radius = r, center = Offset(cx, cy),
            )
            val w = size.width
            val h = size.height
            blob(Brand.Peach.copy(alpha = 0.55f), w * 1.0f, h * 0.02f, w * 0.75f)
            blob(Brand.Mint.copy(alpha = 0.60f), w * -0.05f, h * 0.92f, w * 0.85f)
            blob(Brand.Sky.copy(alpha = 0.35f), w * 0.95f, h * 0.62f, w * 0.45f)
            if (watermark) {
                val s = w * 0.48f
                translate(w - s * 0.78f, h * 0.70f) {
                    val old = this.size
                    drawContext.size = Size(s, s)
                    drawKneeMark(Brand.Forest.copy(alpha = 0.05f), s * 0.035f, 58f)
                    drawContext.size = old
                }
            }
        }
        content()
    }
}

private fun DrawScope.translate(x: Float, y: Float, block: DrawScope.() -> Unit) {
    drawContext.transform.translate(x, y)
    block()
    drawContext.transform.translate(-x, -y)
}
