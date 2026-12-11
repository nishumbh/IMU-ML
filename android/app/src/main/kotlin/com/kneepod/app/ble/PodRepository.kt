package com.kneepod.app.ble

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothManager
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.location.LocationManager
import android.os.Build
import android.os.ParcelUuid
import android.util.Log
import androidx.core.content.ContextCompat
import androidx.core.location.LocationManagerCompat
import com.kneepod.app.data.AppPrefs
import com.kneepod.app.data.PasskeyStore
import com.kneepod.protocol.PodStatus
import com.kneepod.protocol.PodUuids
import com.kneepod.protocol.Role
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeoutOrNull

/** What the UI shows for one pod. */
data class PodState(
    val role: Role,
    val address: String? = null,
    val name: String? = null,
    val rssi: Int? = null,
    val link: GattConnection.State = GattConnection.State.DISCONNECTED,
    val status: PodStatus? = null,
    val error: String? = null,
)

/** Runtime permissions this Android version needs for BLE. */
object BlePermissions {
    val required: Array<String> =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        } else {
            arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)
        }

    fun granted(context: Context) = required.all {
        ContextCompat.checkSelfPermission(context, it) == PackageManager.PERMISSION_GRANTED
    }

    /** Android 10-11 return no scan results while system Location is off. */
    fun locationServicesNeeded(context: Context): Boolean {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) return false
        val lm = context.getSystemService(LocationManager::class.java) ?: return false
        return !LocationManagerCompat.isLocationEnabled(lm)
    }
}

/**
 * Finds the two pods (scan filtered by the service UUID; the role comes from the name
 * "KneePod-T...." / "KneePod-S...." in the scan response), keeps one [PodClient] per role and
 * reconnects a pod whose link dropped while it was wanted.
 */
@SuppressLint("MissingPermission")
class PodRepository(private val context: Context, private val prefs: AppPrefs, private val scope: CoroutineScope, private val passkeys: PasskeyStore) {
    private val adapter: BluetoothAdapter? = context.getSystemService(BluetoothManager::class.java)?.adapter

    private val _pods = MutableStateFlow(Role.entries.associateWith { PodState(it, address = prefs.address(it)) })
    val pods: StateFlow<Map<Role, PodState>> = _pods.asStateFlow()

    private val _scanning = MutableStateFlow(false)
    val scanning: StateFlow<Boolean> = _scanning.asStateFlow()

    private val clients = HashMap<Role, PodClient>()
    private val wanted = HashSet<Role>()
    private val locks = Role.entries.associateWith { Mutex() }
    private val statusJobs = HashMap<Role, Job>()

    val bluetoothOn: Boolean get() = adapter?.isEnabled == true

    private fun update(role: Role, f: (PodState) -> PodState) = _pods.update { it + (role to f(it.getValue(role))) }

    // ---- scan ----

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val name = result.scanRecord?.deviceName ?: result.device.name
            val role = Role.fromAdvertisedName(name) ?: return
            update(role) { it.copy(address = result.device.address, name = name, rssi = result.rssi, error = null) }
        }

        override fun onScanFailed(errorCode: Int) {
            Log.w(TAG, "scan failed $errorCode")
            _scanning.value = false
        }
    }

    fun startScan() {
        val scanner = adapter?.bluetoothLeScanner ?: return
        if (_scanning.value) return
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(PodUuids.SERVICE)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        scanner.startScan(listOf(filter), settings, scanCallback)
        _scanning.value = true
    }

    fun stopScan() {
        if (!_scanning.value) return
        adapter?.bluetoothLeScanner?.stopScan(scanCallback)
        _scanning.value = false
    }

    /** Scans until a pod of [role] advertises (a fresh advertisement, not a remembered address). */
    suspend fun scanFor(role: Role, timeoutMs: Long = 20_000): Boolean {
        update(role) { it.copy(rssi = null) }
        startScan()
        val found = withTimeoutOrNull(timeoutMs) { pods.first { it.getValue(role).rssi != null } } != null
        stopScan()
        return found
    }

    // ---- connections ----

    fun client(role: Role): PodClient? = clients[role]?.takeIf { it.conn.state.value == GattConnection.State.READY }

    /**
     * Starts [connect] in the app-wide scope, for UI buttons: the connection and its pairing
     * outlive the screen that asked for it (a screen's composition scope is cancelled when
     * the screen leaves, which aborted pairing with "The coroutine scope left the composition").
     * Errors land in [PodState.error].
     */
    fun connectInBackground(role: Role) {
        scope.launch { runCatching { connect(role) } }
    }

    /** [forget] in the app-wide scope, for UI buttons (see [connectInBackground]). */
    fun forgetInBackground(role: Role) {
        scope.launch { runCatching { forget(role) } }
    }

    /** Returns a ready client, connecting (and pairing) when needed. */
    suspend fun connect(role: Role): PodClient = locks.getValue(role).withLock {
        client(role)?.let { return@withLock it }
        val adapter = adapter ?: throw BleException("this phone has no Bluetooth adapter")
        if (!adapter.isEnabled) throw BleException("Bluetooth is off")
        var address = _pods.value.getValue(role).address
        if (address == null) {
            if (!scanFor(role)) throw BleException("no ${role.name.lowercase()} pod found. Is it on and advertising?")
            address = _pods.value.getValue(role).address!!
        }
        stopScan()
        clients.remove(role)?.conn?.close()
        val conn = GattConnection(context, adapter.getRemoteDevice(address))
        val client = PodClient(role, conn)
        clients[role] = client
        wanted += role
        val stateJob = scope.launch { conn.state.collect { s -> update(role) { it.copy(link = s) } } }
        try {
            conn.connect()
            prefs.setAddress(role, address)
            val st = client.refreshStatus()
            if (st.role != role) throw BleException("this device reports role ${st.role}, expected $role")
            update(role) { it.copy(address = address, status = st, error = null) }
        } catch (e: Exception) {
            stateJob.cancel()
            clients.remove(role)
            conn.close()
            // A cancelled caller is not a pod error: do not show its message.
            val msg = if (e is CancellationException) null else e.message
            update(role) { it.copy(error = msg, link = GattConnection.State.DISCONNECTED) }
            throw e
        }
        conn.onDisconnected = { status -> onLinkLost(role, status) }
        watchStatus(role, client)
        client
    }

    private fun watchStatus(role: Role, client: PodClient) {
        statusJobs.remove(role)?.cancel()
        statusJobs[role] = scope.launch {
            launch { client.status.collect { st -> if (st != null) update(role) { it.copy(status = st) } } }
            // Whole status notifications need MTU >= 83; otherwise poll with a (long) read.
            if (!client.wholeStatusNotifications) {
                while (isActive && client.conn.state.value == GattConnection.State.READY) {
                    delay(2_000)
                    runCatching { client.refreshStatus() }
                }
            }
        }
    }

    private fun onLinkLost(role: Role, status: Int) {
        statusJobs.remove(role)?.cancel()
        // The shin pod closes BLE on purpose while the thigh records (it logs and answers the
        // thigh only). That drop is expected: do not report it or chase it with reconnects,
        // which only produced a connect/timeout loop every 15 s. Its data reaches the phone
        // through the thigh; sync and calibration open its BLE via SHANK_SYNC when needed.
        if (role == Role.SHANK && _pods.value.getValue(Role.THIGH).status?.recording == true) {
            wanted -= role
            clients.remove(role)?.conn?.close()
            update(role) { it.copy(error = null, link = GattConnection.State.DISCONNECTED) }
            Log.i(TAG, "shank BLE closed while the thigh records: expected, not reconnecting")
            return
        }
        update(role) { it.copy(error = "link lost (status $status)") }
        if (role !in wanted) return
        scope.launch {
            for (attempt in 1..3) {
                delay(2_000L * attempt)
                if (role !in wanted) return@launch
                if (role == Role.SHANK && _pods.value.getValue(Role.THIGH).status?.recording == true) {
                    wanted -= role
                    return@launch
                }
                try {
                    connect(role)
                    return@launch
                } catch (e: Exception) {
                    Log.w(TAG, "reconnect $role attempt $attempt: ${e.message}")
                }
            }
        }
    }

    fun disconnect(role: Role) {
        wanted -= role
        statusJobs.remove(role)?.cancel()
        clients.remove(role)?.conn?.close()
        update(role) { it.copy(link = GattConnection.State.DISCONNECTED) }
    }

    /** Forget the address (e.g. a replaced pod). The Android bond stays in system settings. */
    suspend fun forget(role: Role) {
        val client = clients[role]
        if (client != null) {
            try {
                client.clearBonds()
            } catch (e: Exception) {
                // Ignore: bond clearing may fail if not bonded or link issues
            }
        }
        disconnect(role)
        prefs.setAddress(role, null)
        passkeys.clear(role)
        _pods.update { it + (role to PodState(role)) }
    }

    companion object {
        private const val TAG = "PodRepository"
    }
}
