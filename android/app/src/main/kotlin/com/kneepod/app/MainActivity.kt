package com.kneepod.app

import android.content.Intent
import android.os.Bundle
import android.provider.Settings
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.DateRange
import androidx.compose.material.icons.filled.Home
import androidx.compose.material.icons.filled.Person
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.navigation.NavGraph.Companion.findStartDestination
import androidx.navigation.NavHostController
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.currentBackStackEntryAsState
import androidx.navigation.compose.rememberNavController
import com.kneepod.app.ble.BlePermissions
import com.kneepod.app.data.Move
import com.kneepod.app.ui.ExerciseScreen
import com.kneepod.app.ui.LiveDataScreen
import com.kneepod.app.ui.PodUpdatesScreen
import com.kneepod.app.ui.RecalibrateScreen
import com.kneepod.app.ui.PodsScreen
import com.kneepod.app.ui.ProgressScreen
import com.kneepod.app.ui.SetupScreen
import com.kneepod.app.ui.SyncScreen
import com.kneepod.app.ui.WelcomeScreen
import com.kneepod.app.ui.brand.BrandLogo
import com.kneepod.app.ui.brand.KneeMark
import com.kneepod.app.ui.brand.PastelBackground
import com.kneepod.app.ui.components.PrimaryButton
import com.kneepod.app.ui.components.SecondaryButton
import com.kneepod.app.ui.me.MeScreen
import com.kneepod.app.ui.theme.Brand
import com.kneepod.app.ui.theme.BraceTheme
import com.kneepod.app.ui.today.TodayScreen

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // Light theme only: dark status/navigation icons even when the phone is in dark mode.
        enableEdgeToEdge(
            statusBarStyle = SystemBarStyle.light(android.graphics.Color.TRANSPARENT, android.graphics.Color.TRANSPARENT),
            navigationBarStyle = SystemBarStyle.light(android.graphics.Color.TRANSPARENT, android.graphics.Color.TRANSPARENT),
        )
        val container = (application as KneePodApp).container
        setContent {
            BraceTheme {
                PastelBackground(watermark = true) {
                    PermissionGate { AppNav(container) }
                }
            }
        }
    }
}

private data class Tab(val route: String, val label: String, val icon: ImageVector)

private val TABS = listOf(
    Tab("today", "Today", Icons.Filled.Home),
    Tab("exercise", "Exercise", Icons.Filled.PlayArrow),
    Tab("progress", "Progress", Icons.Filled.DateRange),
    Tab("me", "Me", Icons.Filled.Person),
)

private fun NavHostController.goTab(route: String) = navigate(route) {
    popUpTo(graph.findStartDestination().id) { saveState = true }
    launchSingleTop = true
    restoreState = true
}

@Composable
private fun AppNav(container: AppContainer) {
    val nav = rememberNavController()
    val entry by nav.currentBackStackEntryAsState()
    val current = entry?.destination?.route
    var pendingMove by remember { mutableStateOf<Move?>(null) }
    val start = if (container.prefs.welcomeSeen || container.prefs.setupDone) "today" else "welcome"
    Scaffold(
        containerColor = Color.Transparent,
        bottomBar = {
            if (current in TABS.map { it.route }) {
                NavigationBar(containerColor = Brand.White, tonalElevation = 0.dp) {
                    for (t in TABS) {
                        NavigationBarItem(
                            selected = current == t.route,
                            onClick = { nav.goTab(t.route) },
                            icon = { Icon(t.icon, contentDescription = null) },
                            label = { Text(t.label, style = MaterialTheme.typography.labelLarge) },
                            colors = NavigationBarItemDefaults.colors(
                                selectedIconColor = Brand.ForestDeep, selectedTextColor = Brand.ForestDeep,
                                indicatorColor = Brand.Mint, unselectedIconColor = Brand.Stone, unselectedTextColor = Brand.Stone,
                            ),
                        )
                    }
                }
            }
        },
    ) { padding ->
        NavHost(nav, startDestination = start, modifier = Modifier.padding(padding)) {
            composable("welcome") {
                WelcomeScreen(container,
                    onSetup = { nav.navigate("setup") { popUpTo("welcome") { inclusive = true } } },
                    onSkip = { nav.navigate("today") { popUpTo("welcome") { inclusive = true } } })
            }
            composable("setup") {
                SetupScreen(container, onDone = {
                    nav.navigate("today") { popUpTo(nav.graph.id) { inclusive = true } }
                })
            }
            composable("today") {
                TodayScreen(
                    container,
                    onStart = { m -> pendingMove = m; nav.goTab("exercise") },
                    onOpenMe = { nav.goTab("me") },
                    onSetup = { nav.navigate("setup") },
                    onLiveData = { nav.navigate("live") },
                )
            }
            composable("live") {
                LiveDataScreen(container, onBack = { nav.popBackStack() }, onRecalibrate = { nav.navigate("recalibrate") })
            }
            composable("exercise") { ExerciseScreen(container, pendingMove, onPreselectUsed = { pendingMove = null }) }
            composable("progress") { ProgressScreen(container) }
            composable("me") {
                MeScreen(
                    container,
                    onSetup = { nav.navigate("setup") },
                    onPodDetails = { nav.navigate("pods") },
                    onSyncDetails = { nav.navigate("sync") },
                    onLiveData = { nav.navigate("live") },
                    onRecalibrate = { nav.navigate("recalibrate") },
                    onPodUpdates = { nav.navigate("pod_updates") },
                )
            }
            composable("pod_updates") { PodUpdatesScreen(container, onBack = { nav.popBackStack() }) }
            composable("recalibrate") { RecalibrateScreen(container, onBack = { nav.popBackStack() }) }
            // Technical pages (Me -> "Details for your physio or technician").
            composable("pods") { PodsScreen(container, onSetup = { nav.navigate("setup") }) }
            composable("sync") { SyncScreen(container) }
        }
    }
}

/** Asks for the BLE runtime permissions (Android 12+: SCAN/CONNECT; 10-11: fine location). */
@Composable
private fun PermissionGate(content: @Composable () -> Unit) {
    val context = LocalContext.current
    var granted by remember { mutableStateOf(BlePermissions.granted(context)) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        granted = BlePermissions.granted(context)
    }
    if (granted) {
        content()
        return
    }
    Column(Modifier.fillMaxSize().padding(horizontal = 24.dp, vertical = 40.dp), verticalArrangement = Arrangement.spacedBy(18.dp)) {
        BrandLogo(height = 36.dp)
        KneeMark(Modifier.size(120.dp), color = Brand.Forest, strokeWidth = 5.dp)
        Text("Let's reach your pods", style = MaterialTheme.typography.headlineMedium, color = Brand.Ink)
        Text(
            "Your pods talk to this phone over Bluetooth. Android needs your OK for the app to find them and connect." +
                if (android.os.Build.VERSION.SDK_INT < android.os.Build.VERSION_CODES.S) {
                    " On this Android version that permission is called \"location\". We never use your location."
                } else "",
            style = MaterialTheme.typography.bodyLarge, color = Brand.Ink,
        )
        PrimaryButton("Allow Bluetooth", onClick = { launcher.launch(BlePermissions.required) }, modifier = Modifier.fillMaxWidth())
        SecondaryButton("Open app settings", onClick = {
            context.startActivity(Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS,
                android.net.Uri.fromParts("package", context.packageName, null)))
        }, modifier = Modifier.fillMaxWidth())
    }
}
