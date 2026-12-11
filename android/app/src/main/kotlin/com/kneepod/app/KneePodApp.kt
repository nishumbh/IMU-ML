package com.kneepod.app

import android.app.Application
import com.kneepod.app.ble.PodRepository
import com.kneepod.app.data.AppPrefs
import com.kneepod.app.data.PasskeyStore
import com.kneepod.app.data.SecretStore
import com.kneepod.app.data.SessionStore
import com.kneepod.app.data.WifiKeyStore
import com.kneepod.app.sync.PodOps
import com.kneepod.app.sync.SyncEngine
import com.kneepod.app.sync.WifiSync
import com.kneepod.app.sync.WifiSyncEngine
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob

/** Manual dependency container: one instance per process, built lazily. */
class AppContainer(app: Application) {
    val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    val prefs = AppPrefs(app)
    val secrets = SecretStore(app)
    val passkeys = PasskeyStore(app)
    val store = SessionStore(app)
    val pods = PodRepository(app, prefs, scope, passkeys)
    val ops = PodOps(pods)
    val sync = SyncEngine(pods, ops, store, prefs)
    val wifiKeys = WifiKeyStore(app)
    val wifiSync: WifiSync = WifiSyncEngine(app, pods, sync, store, wifiKeys)
}

class KneePodApp : Application() {
    val container: AppContainer by lazy { AppContainer(this) }
}
