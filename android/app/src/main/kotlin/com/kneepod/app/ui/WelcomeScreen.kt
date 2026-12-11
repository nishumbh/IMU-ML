package com.kneepod.app.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.unit.dp
import com.kneepod.app.AppContainer
import com.kneepod.app.ui.brand.BrandLogo
import com.kneepod.app.ui.brand.KneeMark
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.theme.Brand

/** First run: the promise in three lines, an optional first name, then setup. */
@Composable
fun WelcomeScreen(container: AppContainer, onSetup: () -> Unit, onSkip: () -> Unit) {
    var name by remember { mutableStateOf(container.prefs.patientName) }
    fun save() { container.prefs.patientName = name; container.prefs.welcomeSeen = true }
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 24.dp, vertical = 28.dp),
        verticalArrangement = Arrangement.spacedBy(18.dp),
    ) {
        BrandLogo(height = 40.dp)
        Box(Modifier.fillMaxWidth().height(200.dp), contentAlignment = Alignment.Center) {
            KneeMark(Modifier.size(180.dp), color = Brand.Forest, strokeWidth = 6.dp, angleDeg = 62f)
        }
        Text("Know your knee is on track.", style = MaterialTheme.typography.headlineLarge, color = Brand.Ink)
        for ((title, body, color) in listOf(
            Triple("Two small pods", "They clip onto the brace you already wear.", Brand.Mint),
            Triple("Live cues", "See your knee angle while you exercise, and when you're in range.", Brand.Sky),
            Triple("Your data, your choice", "It stays on your phone unless you share it with your physio.", Brand.Peach),
        )) {
            ByCard(color = color.copy(alpha = 0.6f), border = null, padding = androidx.compose.foundation.layout.PaddingValues(18.dp)) {
                Text(title, style = MaterialTheme.typography.titleMedium, color = Brand.Ink)
                Text(body, style = MaterialTheme.typography.bodyMedium, color = Brand.Ink)
            }
        }
        OutlinedTextField(
            value = name, onValueChange = { name = it }, label = { Text("Your first name (optional)") }, singleLine = true,
            keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Words),
            shape = RoundedCornerShape(16.dp), modifier = Modifier.fillMaxWidth(),
            colors = OutlinedTextFieldDefaults.colors(focusedBorderColor = Brand.Forest, unfocusedBorderColor = Brand.Line,
                focusedContainerColor = Brand.White, unfocusedContainerColor = Brand.White),
        )
        PrimaryButton("Let's set up your pods", onClick = { save(); onSetup() }, modifier = Modifier.fillMaxWidth())
        TextButton(onClick = { save(); onSkip() }, modifier = Modifier.align(Alignment.CenterHorizontally)) {
            Text("My pods are already set up", color = Brand.Forest, style = MaterialTheme.typography.labelLarge)
        }
        Spacer(Modifier.height(8.dp))
        Text(
            "Brace Yourself is an exercise aid, not a medical device. Always follow your physio's advice.",
            style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
        )
    }
}
