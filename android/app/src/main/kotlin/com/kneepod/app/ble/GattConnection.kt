package com.kneepod.app.ble

import android.annotation.SuppressLint
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.Build
import android.util.Log
import androidx.core.content.ContextCompat
import androidx.core.content.IntentCompat
import com.kneepod.protocol.PodUuids
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withTimeout
import kotlinx.coroutines.withTimeoutOrNull
import java.util.UUID

class BleException(message: String) : Exception(message)

/**
 * Coroutine wrapper over one BluetoothGatt link to a knee pod.
 *
 * - Every GATT operation (MTU, discovery, read, write, descriptor write) goes through one mutex:
 *   Android allows only one outstanding operation per link, so they are serialized, each with a
 *   timeout. A disconnect fails the pending operation at once.
 * - Data and status notifications are delivered on the binder thread, in order, to [onData] and
 *   [onStatus]; nothing is re-dispatched (re-dispatching could reorder the record stream).
 * - Security: the pod uses LE Secure Connections with a passkey shown on its serial log. The
 *   system shows the passkey entry dialog; we only start/await the bond.
 *
 * Callers check BLUETOOTH_CONNECT before using this class (MainActivity gates on permissions).
 */
@SuppressLint("MissingPermission")
class GattConnection(private val context: Context, val device: BluetoothDevice) {
    enum class State { DISCONNECTED, CONNECTING, BONDING, DISCOVERING, READY }

    private val _state = MutableStateFlow(State.DISCONNECTED)
    val state: StateFlow<State> = _state.asStateFlow()

    /** Negotiated ATT MTU (23 until requestMtu succeeds). */
    @Volatile
    var mtu: Int = 23
        private set

    /** Data characteristic notifications, called on the binder thread in arrival order. */
    @Volatile
    var onData: ((ByteArray) -> Unit)? = null

    /** Status characteristic notifications (whole only when MTU >= 83). */
    @Volatile
    var onStatus: ((ByteArray) -> Unit)? = null

    /** Called once when an established link drops (not after [close]). */
    @Volatile
    var onDisconnected: ((status: Int) -> Unit)? = null

    private var gatt: BluetoothGatt? = null
    private val opLock = Mutex()
    @Volatile private var pending: CompletableDeferred<OpResult>? = null
    @Volatile private var connectWaiter: CompletableDeferred<Int>? = null
    @Volatile private var closing = false
    private val bondState = MutableStateFlow(device.bondState)

    private class OpResult(val status: Int, val value: ByteArray? = null)

    private val bondReceiver = object : BroadcastReceiver() {
        override fun onReceive(ctx: Context, intent: Intent) {
            val d = IntentCompat.getParcelableExtra(intent, BluetoothDevice.EXTRA_DEVICE, BluetoothDevice::class.java)
            if (d?.address == device.address) {
                bondState.value = intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, BluetoothDevice.BOND_NONE)
            }
        }
    }

    private val callback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(g: BluetoothGatt, status: Int, newState: Int) {
            Log.d(TAG, "${device.address} state $newState status $status")
            if (newState == BluetoothProfile.STATE_CONNECTED && status == BluetoothGatt.GATT_SUCCESS) {
                connectWaiter?.complete(status)
            } else if (newState == BluetoothProfile.STATE_DISCONNECTED) {
                connectWaiter?.complete(if (status == BluetoothGatt.GATT_SUCCESS) -1 else status)
                pending?.completeExceptionally(BleException("disconnected (status $status)"))
                val wasUp = _state.value == State.READY
                _state.value = State.DISCONNECTED
                g.close()
                if (gatt === g) gatt = null
                if (wasUp && !closing) onDisconnected?.invoke(status)
            }
        }

        override fun onServicesDiscovered(g: BluetoothGatt, status: Int) {
            pending?.complete(OpResult(status))
        }

        override fun onMtuChanged(g: BluetoothGatt, newMtu: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) mtu = newMtu
            pending?.complete(OpResult(status))
        }

        override fun onCharacteristicWrite(g: BluetoothGatt, ch: BluetoothGattCharacteristic, status: Int) {
            pending?.complete(OpResult(status))
        }

        override fun onDescriptorWrite(g: BluetoothGatt, d: BluetoothGattDescriptor, status: Int) {
            pending?.complete(OpResult(status))
        }

        // API 33+: the value comes as an argument.
        override fun onCharacteristicRead(g: BluetoothGatt, ch: BluetoothGattCharacteristic, value: ByteArray, status: Int) {
            pending?.complete(OpResult(status, value))
        }

        @Deprecated("Used below API 33 only")
        override fun onCharacteristicRead(g: BluetoothGatt, ch: BluetoothGattCharacteristic, status: Int) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) return
            @Suppress("DEPRECATION")
            pending?.complete(OpResult(status, ch.value?.copyOf()))
        }

        // API 33+. The deprecated variant below returns early on 33+ so a value is never fed twice.
        override fun onCharacteristicChanged(g: BluetoothGatt, ch: BluetoothGattCharacteristic, value: ByteArray) {
            dispatch(ch.uuid, value)
        }

        @Deprecated("Used below API 33 only")
        override fun onCharacteristicChanged(g: BluetoothGatt, ch: BluetoothGattCharacteristic) {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) return
            @Suppress("DEPRECATION")
            ch.value?.copyOf()?.let { dispatch(ch.uuid, it) }
        }
    }

    private fun dispatch(uuid: UUID, value: ByteArray) {
        when (uuid) {
            PodUuids.DATA -> onData?.invoke(value)
            PodUuids.STATUS -> onStatus?.invoke(value)
        }
    }

    /**
     * Connect, bond (passkey dialog by the system), MTU 247, discover, subscribe to data and status.
     * [bondTimeoutMs] is long because the user is typing the passkey from the pod's serial log.
     */
    suspend fun connect(bondTimeoutMs: Long = 120_000) {
        closing = false
        ContextCompat.registerReceiver(context, bondReceiver, IntentFilter(BluetoothDevice.ACTION_BOND_STATE_CHANGED),
            ContextCompat.RECEIVER_NOT_EXPORTED)
        try {
            connectLink()
            ensureBonded(bondTimeoutMs)
            _state.value = State.DISCOVERING
            requestMtu(247)
            discover()
            enableNotify(PodUuids.DATA)
            enableNotify(PodUuids.STATUS)
            _state.value = State.READY
        } catch (e: Exception) {
            close()
            throw e
        }
    }

    private suspend fun connectLink() {
        var lastStatus = 0
        repeat(3) { attempt ->
            _state.value = State.CONNECTING
            val waiter = CompletableDeferred<Int>()
            connectWaiter = waiter
            val g = device.connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE)
                ?: throw BleException("connectGatt returned null")
            gatt = g
            val status = withTimeoutOrNull(15_000) { waiter.await() }
            if (status == BluetoothGatt.GATT_SUCCESS) return
            lastStatus = status ?: -2
            Log.w(TAG, "connect attempt ${attempt + 1} failed: status $lastStatus")
            g.disconnect()
            g.close()
            gatt = null
            delay(500L * (attempt + 1)) // status 133 is often transient
        }
        _state.value = State.DISCONNECTED
        throw BleException("could not connect (status $lastStatus). Is the pod on and advertising?")
    }

    private suspend fun ensureBonded(timeoutMs: Long) {
        bondState.value = device.bondState
        if (bondState.value == BluetoothDevice.BOND_BONDED) return
        _state.value = State.BONDING
        // The pod requests security as soon as we connect, so Android may start bonding by itself.
        // TODO(hardware): check whether calling createBond() here ever races that security request.
        val started = withTimeoutOrNull(2_000) { bondState.first { it != BluetoothDevice.BOND_NONE } }
        if (started == null && !device.createBond()) throw BleException("could not start pairing")
        val result = try {
            withTimeout(timeoutMs) {
                var seenBonding = false
                bondState.first {
                    if (it == BluetoothDevice.BOND_BONDING) seenBonding = true
                    it == BluetoothDevice.BOND_BONDED || (seenBonding && it == BluetoothDevice.BOND_NONE)
                }
            }
        } catch (e: TimeoutCancellationException) {
            throw BleException("pairing timed out")
        }
        if (result != BluetoothDevice.BOND_BONDED) {
            throw BleException("pairing failed or was cancelled (wrong passkey?)")
        }
    }

    private fun requireGatt(): BluetoothGatt = gatt ?: throw BleException("not connected")

    private suspend fun op(what: String, timeoutMs: Long = 10_000, start: (BluetoothGatt) -> Boolean): OpResult =
        opLock.withLock {
            val g = requireGatt()
            val d = CompletableDeferred<OpResult>()
            pending = d
            try {
                if (!start(g)) throw BleException("$what could not be started")
                val r = try {
                    withTimeout(timeoutMs) { d.await() }
                } catch (e: TimeoutCancellationException) {
                    throw BleException("$what timed out")
                }
                if (r.status != BluetoothGatt.GATT_SUCCESS) throw BleException("$what failed (GATT status ${r.status})")
                r
            } finally {
                pending = null
            }
        }

    private suspend fun requestMtu(want: Int) {
        try {
            op("MTU request") { it.requestMtu(want) }
        } catch (e: BleException) {
            Log.w(TAG, "MTU request failed, keeping $mtu: ${e.message}")
        }
    }

    private suspend fun discover() {
        op("service discovery", 20_000) { it.discoverServices() }
        if (requireGatt().getService(PodUuids.SERVICE) == null) {
            throw BleException("no knee pod service on this device (old firmware?)")
        }
    }

    private fun characteristic(uuid: UUID): BluetoothGattCharacteristic =
        requireGatt().getService(PodUuids.SERVICE)?.getCharacteristic(uuid)
            ?: throw BleException("characteristic $uuid missing")

    private suspend fun enableNotify(uuid: UUID) {
        val ch = characteristic(uuid)
        val g = requireGatt()
        if (!g.setCharacteristicNotification(ch, true)) throw BleException("cannot enable notifications")
        val cccd = ch.getDescriptor(PodUuids.CCCD) ?: throw BleException("CCCD missing on $uuid")
        val value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
        op("subscribe") { gg ->
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                gg.writeDescriptor(cccd, value) == BluetoothStatusCodes.SUCCESS
            } else {
                @Suppress("DEPRECATION")
                cccd.value = value
                @Suppress("DEPRECATION")
                gg.writeDescriptor(cccd)
            }
        }
    }

    /**
     * Asks Android for the short connection interval (7.5-15 ms) while [high], else the balanced
     * default. Used around firmware updates: about 4x more round trips per second.
     */
    fun setHighPriority(high: Boolean) {
        runCatching {
            gatt?.requestConnectionPriority(
                if (high) BluetoothGatt.CONNECTION_PRIORITY_HIGH else BluetoothGatt.CONNECTION_PRIORITY_BALANCED,
            )
        }
    }

    /** Write with response to the control characteristic. Long values use a prepared write. */
    suspend fun writeControl(value: ByteArray) {
        val ch = characteristic(PodUuids.CONTROL)
        op("control write") { g ->
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                g.writeCharacteristic(ch, value, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) == BluetoothStatusCodes.SUCCESS
            } else {
                @Suppress("DEPRECATION")
                ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                @Suppress("DEPRECATION")
                ch.value = value
                @Suppress("DEPRECATION")
                g.writeCharacteristic(ch)
            }
        }
    }

    /** Reads the status characteristic (long read: whole 80 bytes at any MTU). */
    suspend fun readStatus(): ByteArray {
        val ch = characteristic(PodUuids.STATUS)
        return op("status read") { it.readCharacteristic(ch) }.value ?: ByteArray(0)
    }

    fun close() {
        closing = true
        connectWaiter?.cancel()
        pending?.completeExceptionally(BleException("closed"))
        gatt?.let {
            it.disconnect()
            it.close()
        }
        gatt = null
        _state.value = State.DISCONNECTED
        try {
            context.unregisterReceiver(bondReceiver)
        } catch (_: IllegalArgumentException) {
            // not registered
        }
    }

    companion object {
        private const val TAG = "GattConnection"
    }
}
