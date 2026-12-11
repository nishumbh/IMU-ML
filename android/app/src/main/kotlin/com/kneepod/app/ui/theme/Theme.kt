package com.kneepod.app.ui.theme

import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.ExperimentalTextApi
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontVariation
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.kneepod.app.R

/**
 * Brace Yourself brand palette, from the Milestone 3 moodboard (slide 4) and the deck theme.
 * Light theme only. See docs/APP_UX_PLAN.md, section 2.
 */
object Brand {
    val Cream = Color(0xFFFBF8F1)
    val Sand = Color(0xFFF3EEE2)
    val Line = Color(0xFFD9D1C0)
    val LineSoft = Color(0xFFECE5D6)
    val Forest = Color(0xFF1F6140)
    val ForestDeep = Color(0xFF174A31)
    val Mint = Color(0xFFD3EAD3)
    val MintSoft = Color(0xFFE3EFE3)
    val Sky = Color(0xFFCFE1F6)
    val SkyInk = Color(0xFF1F497D)
    val Peach = Color(0xFFF8D3C5)
    val Butter = Color(0xFFFBEBB5)
    val Rust = Color(0xFFA63A1F)
    val Ink = Color(0xFF3A3A42)
    val Stone = Color(0xFF6E6A64)
    val White = Color(0xFFFFFEFB)
}

private val Colors = lightColorScheme(
    primary = Brand.Forest,
    onPrimary = Brand.Cream,
    primaryContainer = Brand.Mint,
    onPrimaryContainer = Brand.ForestDeep,
    secondary = Brand.SkyInk,
    onSecondary = Brand.Cream,
    secondaryContainer = Brand.Sky,
    onSecondaryContainer = Brand.SkyInk,
    tertiary = Brand.Rust,
    onTertiary = Brand.Cream,
    tertiaryContainer = Brand.Peach,
    onTertiaryContainer = Color(0xFF6B2412),
    error = Brand.Rust,
    onError = Brand.Cream,
    errorContainer = Brand.Peach,
    onErrorContainer = Color(0xFF6B2412),
    background = Brand.Cream,
    onBackground = Brand.Ink,
    surface = Brand.Cream,
    onSurface = Brand.Ink,
    surfaceVariant = Brand.Sand,
    onSurfaceVariant = Brand.Stone,
    surfaceContainerLowest = Brand.White,
    surfaceContainerLow = Brand.White,
    surfaceContainer = Brand.Sand,
    surfaceContainerHigh = Brand.Sand,
    surfaceContainerHighest = Brand.LineSoft,
    outline = Brand.Line,
    outlineVariant = Brand.LineSoft,
    inverseSurface = Brand.Ink,
    inverseOnSurface = Brand.Cream,
    inversePrimary = Brand.Mint,
    scrim = Color(0x663A3A42),
)

@OptIn(ExperimentalTextApi::class)
private fun nunito(weight: Int) = Font(
    R.font.nunito,
    weight = FontWeight(weight),
    variationSettings = FontVariation.Settings(FontVariation.weight(weight)),
)

/** Nunito, bundled (SIL OFL, android/third_party/Nunito-OFL.txt): "rounded and friendly, not clinical". */
val Nunito = FontFamily(nunito(400), nunito(500), nunito(600), nunito(700), nunito(800))

private fun style(size: Int, weight: FontWeight, line: Int, spacing: Double = 0.0) = TextStyle(
    fontFamily = Nunito, fontWeight = weight, fontSize = size.sp, lineHeight = line.sp, letterSpacing = spacing.sp,
)

private val Type = Typography(
    displayLarge = style(64, FontWeight.ExtraBold, 68),
    displayMedium = style(52, FontWeight.ExtraBold, 56),
    displaySmall = style(40, FontWeight.ExtraBold, 46),
    headlineLarge = style(32, FontWeight.Bold, 38),
    headlineMedium = style(28, FontWeight.Bold, 34),
    headlineSmall = style(24, FontWeight.Bold, 30),
    titleLarge = style(21, FontWeight.Bold, 27),
    titleMedium = style(18, FontWeight.Bold, 24),
    titleSmall = style(16, FontWeight.Bold, 22),
    bodyLarge = style(17, FontWeight.Normal, 25),
    bodyMedium = style(16, FontWeight.Normal, 23),
    bodySmall = style(14, FontWeight.Normal, 20),
    labelLarge = style(16, FontWeight.Bold, 20),
    labelMedium = style(13, FontWeight.Bold, 18, 1.2),
    labelSmall = style(12, FontWeight.SemiBold, 16, 1.0),
)

private val Shape = Shapes(
    extraSmall = RoundedCornerShape(10.dp),
    small = RoundedCornerShape(14.dp),
    medium = RoundedCornerShape(20.dp),
    large = RoundedCornerShape(24.dp),
    extraLarge = RoundedCornerShape(32.dp),
)

@Composable
fun BraceTheme(content: @Composable () -> Unit) {
    MaterialTheme(colorScheme = Colors, typography = Type, shapes = Shape, content = content)
}
