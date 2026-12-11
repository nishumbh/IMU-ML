package com.kneepod.app.ui.today

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowForward
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.data.Metrics
import com.kneepod.app.data.Move
import com.kneepod.app.data.SessionMetrics
import com.kneepod.app.ui.brand.BrandMark
import com.kneepod.app.ui.brand.KneeMark
import com.kneepod.app.ui.charts.Bar
import com.kneepod.app.ui.charts.BarChart
import com.kneepod.app.ui.charts.Sparkline
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.FriendlyBanner
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.StatCard
import com.kneepod.app.ui.components.StatusChip
import com.kneepod.app.ui.components.Tone
import com.kneepod.app.ui.LiveNowCard
import com.kneepod.app.ui.friendlyError
import com.kneepod.app.ui.podsHeadline
import com.kneepod.app.ui.theme.Brand
import com.kneepod.protocol.Role
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.time.DayOfWeek
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId
import java.time.format.TextStyle as DateTextStyle
import java.util.Locale

class TodayViewModel(private val c: AppContainer) : ViewModel() {
    data class Ui(
        val sessions: List<SessionMetrics> = emptyList(),
        val saving: Boolean = false,
        val saveMessage: String? = null,
        val error: String? = null,
    )

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()

    fun load() = viewModelScope.launch {
        val list = withContext(Dispatchers.Default) {
            c.store.sessions().mapNotNull { s -> c.store.loadSession(s)?.let(Metrics::of) }
        }
        _ui.update { it.copy(sessions = list) }
    }

    /** Connects to the thigh in the app-wide scope (survives leaving this screen). */
    fun connect() = c.pods.connectInBackground(Role.THIGH)

    /** "Save to phone": downloads finished recordings from both pods. */
    fun saveNow() {
        if (_ui.value.saving) return
        _ui.update { it.copy(saving = true, error = null, saveMessage = null) }
        viewModelScope.launch {
            try {
                val n = c.sync.syncThigh({}, {}) + runCatching { c.sync.syncShank({}, {}) }.getOrDefault(0)
                _ui.update { it.copy(saveMessage = if (n > 0) "Saved to your phone" else "Everything is already saved") }
                load()
            } catch (e: Exception) {
                _ui.update { it.copy(error = friendlyError(e.message)) }
            } finally {
                _ui.update { it.copy(saving = false) }
            }
        }
    }
}

private val GREETINGS = listOf(
    "A little stronger" to "Small steps today. More confidence tomorrow.",
    "Nice to see you" to "Go at your own pace. Every bit counts.",
    "One step at a time" to "Your knee is on its way. Keep it gentle.",
)

@Composable
fun TodayScreen(
    container: AppContainer, onStart: (Move) -> Unit, onOpenMe: () -> Unit, onSetup: () -> Unit,
    onLiveData: () -> Unit = {},
) {
    val vm: TodayViewModel = viewModel { TodayViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    val pods by container.pods.pods.collectAsStateWithLifecycle()
    LaunchedEffect(Unit) { vm.load() }
    val head = podsHeadline(pods)
    val thigh = pods.getValue(Role.THIGH)
    val unsaved = (thigh.status?.unsyncedSegments ?: 0) + (pods.getValue(Role.SHANK).status?.unsyncedSegments ?: 0)
    val name = container.prefs.patientName
    val today = LocalDate.now()
    val (hello, sub) = GREETINGS[today.dayOfYear % GREETINGS.size]
    val nextMove = Move.of(thigh.status?.exercise)?.takeIf { it != Move.WALK } ?: Move.BENDS

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            BrandMark(size = 40.dp)
            Spacer(Modifier.weight(1f))
            StatusChip(head.text, head.tone, busy = head.busy, onClick = {
                when {
                    thigh.address == null && !container.prefs.setupDone -> onSetup()
                    head.tone == Tone.NOTICE && thigh.address != null -> vm.connect()
                    else -> onOpenMe()
                }
            })
        }
        Column {
            Eyebrow("Today · " + today.dayOfWeek.getDisplayName(DateTextStyle.FULL, Locale.getDefault()) + " " +
                today.dayOfMonth + " " + today.month.getDisplayName(DateTextStyle.SHORT, Locale.getDefault()))
            Text(if (name.isBlank()) "$hello." else "$hello, $name.", style = MaterialTheme.typography.headlineLarge,
                color = Brand.Ink, modifier = Modifier.padding(top = 6.dp))
            Text(sub, style = MaterialTheme.typography.bodyLarge, color = Brand.Stone, modifier = Modifier.padding(top = 4.dp))
        }

        // Live angle and tilts whenever the thigh pod is connected.
        if (thigh.link == com.kneepod.app.ble.GattConnection.State.READY) LiveNowCard(container, onOpen = onLiveData)

        // Next exercise: the main action.
        ByCard(color = Brand.Mint.copy(alpha = 0.75f), border = null, padding = androidx.compose.foundation.layout.PaddingValues(22.dp)) {
            Row(verticalAlignment = Alignment.Top) {
                Column(Modifier.weight(1f)) {
                    Eyebrow("Your next exercise", color = Brand.ForestDeep)
                    Text(nextMove.title, style = MaterialTheme.typography.headlineSmall, color = Brand.ForestDeep,
                        modifier = Modifier.padding(top = 8.dp))
                    Text(nextMove.aim, style = MaterialTheme.typography.bodyMedium, color = Brand.ForestDeep)
                }
                KneeMark(Modifier.size(72.dp), color = Brand.Forest.copy(alpha = 0.55f), strokeWidth = 4.dp,
                    angleDeg = if (nextMove == Move.STRAIGHTEN) 15f else 75f)
            }
            Spacer(Modifier.height(16.dp))
            PrimaryButton("Start exercise", onClick = { onStart(nextMove) }, icon = Icons.AutoMirrored.Filled.ArrowForward)
        }

        when {
            ui.saving -> FriendlyBanner("Saving your sessions to this phone…", Tone.INFO)
            ui.error != null -> FriendlyBanner(ui.error!!, Tone.WARM, action = "Try again", onAction = vm::saveNow)
            ui.saveMessage != null -> FriendlyBanner(ui.saveMessage!!, Tone.GOOD)
            unsaved > 0 -> FriendlyBanner(
                if (unsaved == 1) "1 recording is waiting on your pods" else "$unsaved recordings are waiting on your pods",
                Tone.NOTICE, action = "Save", onAction = vm::saveNow,
            )
        }

        val week = weekOf(ui.sessions, today)
        val withBend = ui.sessions.filter { it.bestBend != null }.sortedBy { it.session }
        val best = withBend.lastOrNull()?.bestBend
        val prev = withBend.dropLast(1).lastOrNull()?.bestBend
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            StatCard(
                "Latest best bend", best?.let { "${it.toInt()}" } ?: "–", Modifier.weight(1f), unit = if (best != null) "°" else null,
                note = when {
                    best == null -> "After your first session"
                    prev == null -> "Your starting point"
                    best >= prev -> "↑ ${(best - prev).toInt()}° from last time"
                    else -> "${(best - prev).toInt()}° from last time"
                },
                chart = if (withBend.size >= 2) ({ Sparkline(withBend.takeLast(8).map { it.bestBend!! }, Modifier.fillMaxWidth().height(28.dp)) }) else null,
            )
            StatCard(
                "This week", "${week.count { it > 0 }}", Modifier.weight(1f), unit = "days",
                note = if (week.sum() == 0) "Your week starts here" else "${week.sum()} sessions so far",
                color = Brand.Peach.copy(alpha = 0.45f),
            )
        }

        ByCard {
            Eyebrow("Your week")
            Spacer(Modifier.height(8.dp))
            BarChart(
                week.mapIndexed { i, n ->
                    val d = DayOfWeek.of(i + 1)
                    Bar(d.getDisplayName(DateTextStyle.NARROW, Locale.getDefault()), n.toFloat(), highlight = d == today.dayOfWeek)
                },
                Modifier.fillMaxWidth().height(120.dp),
            )
            Text(
                "Rest days are part of recovery too.", style = MaterialTheme.typography.bodySmall, color = Brand.Stone,
                modifier = Modifier.padding(top = 6.dp),
            )
        }
        Box(Modifier.height(8.dp))
    }
}

/** Sessions per day, Monday..Sunday of the current week (by session start time). */
private fun weekOf(sessions: List<SessionMetrics>, today: LocalDate): List<Int> {
    val monday = today.with(DayOfWeek.MONDAY)
    val counts = IntArray(7)
    for (s in sessions) {
        val ms = s.summary.startUnixMs ?: continue
        val d = Instant.ofEpochMilli(ms).atZone(ZoneId.systemDefault()).toLocalDate()
        val i = (d.toEpochDay() - monday.toEpochDay()).toInt()
        if (i in 0..6) counts[i]++
    }
    return counts.toList()
}
