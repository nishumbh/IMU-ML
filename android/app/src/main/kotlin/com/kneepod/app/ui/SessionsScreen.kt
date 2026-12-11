package com.kneepod.app.ui

import android.content.Context
import android.content.Intent
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Share
import androidx.compose.material3.FilterChip
import androidx.compose.material3.FilterChipDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.core.content.FileProvider
import androidx.lifecycle.ViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.lifecycle.viewModelScope
import androidx.lifecycle.viewmodel.compose.viewModel
import com.kneepod.app.AppContainer
import com.kneepod.app.data.Metrics
import com.kneepod.app.data.SessionMetrics
import com.kneepod.app.ui.brand.KneeMark
import com.kneepod.app.ui.charts.AngleTrace
import com.kneepod.app.ui.charts.Bar
import com.kneepod.app.ui.charts.BarChart
import com.kneepod.app.ui.charts.TrendChart
import com.kneepod.app.ui.charts.TrendPoint
import com.kneepod.app.ui.components.ByCard
import com.kneepod.app.ui.components.DetailRow
import com.kneepod.app.ui.components.Eyebrow
import com.kneepod.app.ui.components.FriendlyBanner
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.StatCard
import com.kneepod.app.ui.components.Tone
import com.kneepod.app.ui.theme.Brand
import com.kneepod.protocol.SessionCsv
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.time.temporal.ChronoUnit

class SessionsViewModel(private val c: AppContainer) : ViewModel() {
    data class Ui(
        val loading: Boolean = false,
        val sessions: List<SessionMetrics> = emptyList(),
        val selected: Long? = null,
        val error: String? = null,
    )

    private val _ui = MutableStateFlow(Ui())
    val ui: StateFlow<Ui> = _ui.asStateFlow()

    fun load() = viewModelScope.launch {
        _ui.update { it.copy(loading = true, error = null) }
        try {
            val list = withContext(Dispatchers.Default) {
                c.store.sessions().mapNotNull { s -> c.store.loadSession(s)?.let(Metrics::of) }
            }
            _ui.update { it.copy(sessions = list.sortedByDescending { it.session }) }
        } catch (e: Exception) {
            _ui.update { it.copy(error = friendlyError(e.message)) }
        } finally {
            _ui.update { it.copy(loading = false) }
        }
    }

    fun select(session: Long?) = _ui.update { it.copy(selected = session) }

    fun feeling(session: Long): Int? = c.prefs.feeling(session)

    /** "Share with my physio": the calibrated CSV through the Android share sheet. */
    fun export(context: Context, session: Long) = viewModelScope.launch {
        try {
            val file = withContext(Dispatchers.IO) {
                val merged = c.store.loadSession(session) ?: throw IllegalStateException("this session has no readable data")
                val dir = File(context.cacheDir, "exports").apply { mkdirs() }
                val f = File(dir, "braceyourself_session_%08x.csv".format(session))
                f.bufferedWriter().use { SessionCsv.write(merged, it, SessionCsv.Units.SI_CALIBRATED) }
                f
            }
            val uri = FileProvider.getUriForFile(context, "${context.packageName}.files", file)
            val send = Intent(Intent.ACTION_SEND).apply {
                type = "text/csv"
                putExtra(Intent.EXTRA_STREAM, uri)
                putExtra(Intent.EXTRA_SUBJECT, "Brace Yourself session")
                addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
            }
            context.startActivity(Intent.createChooser(send, "Share with my physio"))
        } catch (e: Exception) {
            _ui.update { it.copy(error = friendlyError(e.message)) }
        }
    }

    fun delete(session: Long) = viewModelScope.launch {
        withContext(Dispatchers.IO) { c.store.deleteSession(session) }
        _ui.update { it.copy(selected = null) }
        load()
    }
}

private enum class Span(val label: String, val days: Long?) { WEEK("1 week", 7), MONTH("1 month", 30), ALL("All", null) }

@Composable
fun ProgressScreen(container: AppContainer) {
    val vm: SessionsViewModel = viewModel { SessionsViewModel(container) }
    val ui by vm.ui.collectAsStateWithLifecycle()
    val context = LocalContext.current
    LaunchedEffect(Unit) { vm.load() }
    val selected = ui.sessions.firstOrNull { it.session == ui.selected }
    BackHandler(enabled = selected != null) { vm.select(null) }
    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(16.dp),
    ) {
        if (selected != null) {
            SessionDetail(selected, vm.feeling(selected.session), container.prefs.technicalDetails,
                onBack = { vm.select(null) }, onShare = { vm.export(context, selected.session) },
                onDelete = { vm.delete(selected.session) })
            return@Column
        }
        Column {
            Eyebrow("Progress")
            Text("How your knee is doing", style = MaterialTheme.typography.headlineMedium, color = Brand.Ink,
                modifier = Modifier.padding(top = 6.dp))
        }
        if (ui.loading) LinearProgressIndicator(Modifier.fillMaxWidth(), color = Brand.Forest, trackColor = Brand.Mint)
        ui.error?.let { FriendlyBanner(it, Tone.WARM) }
        if (ui.sessions.isEmpty() && !ui.loading) {
            ByCard(color = Brand.Mint.copy(alpha = 0.5f), border = null) {
                KneeMark(Modifier.size(56.dp), color = Brand.Forest, strokeWidth = 3.dp)
                Text("Your first session will show up here", style = MaterialTheme.typography.titleMedium, color = Brand.ForestDeep,
                    modifier = Modifier.padding(top = 10.dp))
                Text("Do an exercise, then save it to your phone from Today.", style = MaterialTheme.typography.bodyMedium, color = Brand.ForestDeep)
            }
            return@Column
        }

        var span by remember { mutableStateOf(Span.MONTH) }
        val now = LocalDate.now()
        val inSpan = ui.sessions.filter { s ->
            val d = s.day() ?: return@filter span == Span.ALL
            span.days == null || ChronoUnit.DAYS.between(d, now) < span.days!!
        }.sortedBy { it.session }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (s in Span.entries) {
                FilterChip(
                    selected = span == s, onClick = { span = s }, label = { Text(s.label) }, shape = CircleShape,
                    colors = FilterChipDefaults.filterChipColors(selectedContainerColor = Brand.Mint, selectedLabelColor = Brand.ForestDeep),
                )
            }
        }

        // Range of motion trend.
        val bends = inSpan.filter { it.bestBend != null }
        ByCard {
            Eyebrow("Best bend")
            val first = bends.firstOrNull()?.bestBend
            val last = bends.lastOrNull()?.bestBend
            Text(
                when {
                    first == null || last == null -> "No bends recorded in this time yet"
                    bends.size == 1 -> "Your best bend: ${last.toInt()}°"
                    last > first -> "Up from ${first.toInt()}° to ${last.toInt()}°. Lovely progress."
                    else -> "From ${first.toInt()}° to ${last.toInt()}°. Some days are like that."
                },
                style = MaterialTheme.typography.titleMedium, color = Brand.Ink, modifier = Modifier.padding(top = 6.dp, bottom = 12.dp),
            )
            if (bends.isNotEmpty()) {
                TrendChart(bends.map { TrendPoint(it.shortDate(), it.bestBend) }, Modifier.fillMaxWidth().height(180.dp), goal = 90f)
                Row(Modifier.padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                    Text("— ", color = Brand.Rust); Text("Goal 90°", style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
                }
            }
        }

        // Sessions per week, last 6 weeks.
        ByCard {
            Eyebrow("Sessions per week")
            Spacer(Modifier.height(10.dp))
            val weeks = (5 downTo 0).map { w ->
                val start = now.minusWeeks(w.toLong()).with(java.time.DayOfWeek.MONDAY)
                val n = ui.sessions.count { s -> s.day()?.let { !it.isBefore(start) && it.isBefore(start.plusDays(7)) } == true }
                Bar(if (w == 0) "Now" else "-${w}w", n.toFloat(), highlight = w == 0)
            }
            BarChart(weeks, Modifier.fillMaxWidth().height(130.dp))
        }

        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            StatCard("Sessions", "${inSpan.size}", Modifier.weight(1f), color = Brand.Sky.copy(alpha = 0.55f))
            StatCard("Time moving", "${(inSpan.sumOf { it.durationS } / 60).toInt()}", Modifier.weight(1f), unit = "min",
                color = Brand.Peach.copy(alpha = 0.45f))
        }

        Eyebrow("Your sessions")
        for (s in ui.sessions) SessionCard(s, vm.feeling(s.session)) { vm.select(s.session) }
    }
}

@Composable
private fun SessionCard(s: SessionMetrics, feeling: Int?, onClick: () -> Unit) {
    ByCard(onClick = onClick, padding = androidx.compose.foundation.layout.PaddingValues(18.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text(s.move?.title ?: "Exercise", style = MaterialTheme.typography.titleMedium, color = Brand.Ink)
                Text("${s.longDate()} · ${durationWords(s.durationS)}", style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
            }
            if (feeling != null) Text(FEELINGS[feeling - 1].first, style = MaterialTheme.typography.titleLarge,
                modifier = Modifier.padding(end = 10.dp))
            Column(horizontalAlignment = Alignment.End) {
                Text(s.bestBend?.let { "${it.toInt()}°" } ?: "–", style = MaterialTheme.typography.titleLarge, color = Brand.Forest)
                Text("best bend", style = MaterialTheme.typography.labelSmall, color = Brand.Stone)
            }
        }
    }
}

@Composable
private fun SessionDetail(
    s: SessionMetrics, feeling: Int?, technical: Boolean, onBack: () -> Unit, onShare: () -> Unit, onDelete: () -> Unit,
) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = onBack, modifier = Modifier.clip(CircleShape)) {
            Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back", tint = Brand.Ink)
        }
        Column {
            Text(s.move?.title ?: "Exercise", style = MaterialTheme.typography.titleLarge, color = Brand.Ink)
            Text("${s.longDate()} · ${durationWords(s.durationS)}", style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
        }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        StatCard("Best bend", s.bestBend?.let { "${it.toInt()}" } ?: "–", Modifier.weight(1f), unit = "°", color = Brand.Mint.copy(alpha = 0.6f))
        StatCard("Straightest", s.straightest?.let { "${it.toInt()}" } ?: "–", Modifier.weight(1f), unit = "°", color = Brand.Sky.copy(alpha = 0.6f))
        StatCard(if (s.move == com.kneepod.app.data.Move.WALK) "Steps" else "Reps", "${s.reps}", Modifier.weight(1f),
            color = Brand.Peach.copy(alpha = 0.5f))
    }
    ByCard {
        Eyebrow("Your knee during the session")
        Spacer(Modifier.height(10.dp))
        AngleTrace(
            s.trace, s.move?.target, Modifier.fillMaxWidth().height(200.dp),
            summary = "Knee angle over the session, best bend ${s.bestBend?.toInt() ?: 0} degrees",
        )
        s.inRangePct?.let {
            Text("In your target range $it% of the time you were bending.", style = MaterialTheme.typography.bodyMedium,
                color = Brand.Ink, modifier = Modifier.padding(top = 10.dp))
        }
        if (!s.zeroMarked) Text("No starting point was set, so angles are estimated.", style = MaterialTheme.typography.bodySmall,
            color = Brand.Stone, modifier = Modifier.padding(top = 6.dp))
        if (s.oddReadingsPct >= 2) Text(
            "${s.oddReadingsPct}% of this session's readings were impossible for a knee and were left out. " +
                "A pod was probably loose or slipped.",
            style = MaterialTheme.typography.bodySmall, color = Brand.Rust, modifier = Modifier.padding(top = 6.dp),
        )
    }
    if (feeling != null) {
        ByCard(color = Brand.Peach.copy(alpha = 0.35f), border = null) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(FEELINGS[feeling - 1].first, style = MaterialTheme.typography.headlineMedium)
                Spacer(Modifier.size(12.dp))
                Text("Your knee felt: ${FEELINGS[feeling - 1].second.lowercase()}", style = MaterialTheme.typography.bodyLarge, color = Brand.Ink)
            }
        }
    }
    PrimaryButton("Share with my physio", onClick = onShare, icon = Icons.Filled.Share, modifier = Modifier.fillMaxWidth())
    Text("Your data, your choice: nothing leaves your phone unless you share it.",
        style = MaterialTheme.typography.bodySmall, color = Brand.Stone)
    if (technical) {
        ByCard(color = Brand.Sand, border = null) {
            Eyebrow("Technical details")
            val m = s.summary
            DetailRow("Session counter", m.sessionCounter.toString())
            DetailRow("Seq range", "${m.firstSeq}..${m.lastSeq}")
            DetailRow("Rows (both / thigh / shin)", "${m.completeRows} / ${m.thighOnlyRows} / ${m.shankOnlyRows}")
            DetailRow("Gaps (seqs)", "${m.gapCount} (${m.gapSeqs})")
            DetailRow("Segments thigh / shin", "${m.thighSegments} / ${m.shankSegments}")
            DetailRow("Duplicates dropped", m.duplicates.toString())
        }
    }
    TextButton(onClick = onDelete) { Text("Delete this session", color = Brand.Rust) }
}

private fun SessionMetrics.day(): LocalDate? =
    summary.startUnixMs?.let { Instant.ofEpochMilli(it).atZone(ZoneId.systemDefault()).toLocalDate() }

private fun SessionMetrics.shortDate(): String = day()?.format(DateTimeFormatter.ofPattern("d MMM")) ?: "#$session"

private fun SessionMetrics.longDate(): String =
    summary.startUnixMs?.let {
        Instant.ofEpochMilli(it).atZone(ZoneId.systemDefault()).format(DateTimeFormatter.ofPattern("EEE d MMM, HH:mm"))
    } ?: "Session $session"

private fun durationWords(seconds: Double): String {
    val t = seconds.toLong()
    return if (t >= 60) "${t / 60} min" else "$t s"
}
