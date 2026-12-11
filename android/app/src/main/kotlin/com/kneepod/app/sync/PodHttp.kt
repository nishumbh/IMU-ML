package com.kneepod.app.sync

import android.content.Context
import android.net.ConnectivityManager
import android.net.Network
import android.net.NetworkCapabilities
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.os.Build
import com.kneepod.protocol.HttpReply
import com.kneepod.protocol.WifiCrypto
import com.kneepod.protocol.WifiTransport
import com.kneepod.protocol.WifiUrls
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withTimeoutOrNull
import java.net.HttpURLConnection
import java.net.Inet4Address
import java.net.InetAddress
import java.net.URL
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.coroutines.resume

/**
 * Plain HTTP to the thigh on the LAN (firmware README "HTTP API"). Every request goes out on its
 * own connection (Connection: close, like ble_share's http.client), so nothing is ever re-sent on a
 * pooled socket with an already used counter. Headers are kept short (the pod's esp_http_server
 * keeps the IDF default header buffer). Bodies are sealed by the pod (AES-256-GCM), requests carry
 * an HMAC: see [com.kneepod.protocol.WifiSession].
 *
 * Only private / link-local IPv4 literals are accepted as the host ([isPodAddress]): the network
 * security config has to allow cleartext app-wide (it cannot express "any LAN address"), so this is
 * where cleartext is scoped to the pod.
 */
class PodHttpTransport(private val network: Network?, host: String, port: Int) : WifiTransport {
    var host: String = host
        set(value) {
            require(isPodAddress(value)) { "not a LAN address: $value" }
            field = value
        }
    var port: Int = port
        set(value) {
            require(value in 1..65535) { "bad port" }
            field = value
        }

    init {
        this.host = host
        this.port = port
    }

    override fun exchange(method: String, target: String, authHeader: String, body: ByteArray): HttpReply {
        val url = URL("http", host, port, target)
        val conn = (network?.openConnection(url) ?: url.openConnection()) as HttpURLConnection
        try {
            conn.connectTimeout = CONNECT_TIMEOUT_MS
            conn.readTimeout = READ_TIMEOUT_MS
            conn.instanceFollowRedirects = false
            conn.useCaches = false
            conn.requestMethod = method
            conn.setRequestProperty(WifiCrypto.AUTH_HEADER, authHeader)
            conn.setRequestProperty("Connection", "close")
            conn.setRequestProperty("User-Agent", "KneePod")
            conn.setRequestProperty("Accept-Encoding", "identity")
            if (method == "POST") {
                conn.doOutput = true
                conn.setFixedLengthStreamingMode(body.size) // Content-Length, never a chunked request
                conn.outputStream.use { it.write(body) }
            }
            val code = conn.responseCode
            if (code != 200) {
                runCatching { conn.errorStream?.use { it.readBytes() } }
                return HttpReply(code, ByteArray(0))
            }
            // A cut chunked body (flash read error on the pod) throws an IOException here: retried.
            return HttpReply(code, conn.inputStream.use { it.readBytes() })
        } finally {
            conn.disconnect()
        }
    }

    companion object {
        const val CONNECT_TIMEOUT_MS = 5_000
        const val READ_TIMEOUT_MS = 20_000

        private val IPV4 = Regex("""(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})""")

        /** True for an IPv4 literal in 10/8, 172.16/12, 192.168/16 or 169.254/16 (no DNS lookup). */
        fun isPodAddress(host: String): Boolean {
            val m = IPV4.matchEntire(host) ?: return false
            val b = m.groupValues.drop(1).map { it.toInt() }
            if (b.any { it > 255 }) return false
            val a = InetAddress.getByAddress(ByteArray(4) { b[it].toByte() })
            return a.isSiteLocalAddress || a.isLinkLocalAddress
        }
    }
}

/** The phone's Wi-Fi network (even when it is not the default network, e.g. no internet on it). */
fun findWifiNetwork(context: Context): Network? {
    val cm = context.getSystemService(ConnectivityManager::class.java) ?: return null
    fun isWifi(n: Network) = cm.getNetworkCapabilities(n)?.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) == true
    cm.activeNetwork?.let { if (isWifi(it)) return it }
    @Suppress("DEPRECATION") // getAllNetworks: the callback API needs a registration for a one-off lookup
    return cm.allNetworks.firstOrNull(::isWifi)
}

/**
 * mDNS lookup of the thigh (`KneePod-T<mac4>._kneepod._tcp`) with NsdManager, when the WIFI record
 * carries no usable IP or the IP does not answer. Returns (IPv4, port) or null after [timeoutMs].
 * NsdManager needs no runtime permission at targetSdk 35 (NEARBY_WIFI_DEVICES covers Wi-Fi
 * Aware / P2P / hotspot APIs, not NSD).
 */
suspend fun discoverThigh(context: Context, timeoutMs: Long = 8_000): Pair<String, Int>? {
    val nsd = context.getSystemService(NsdManager::class.java) ?: return null
    return withTimeoutOrNull(timeoutMs) {
        suspendCancellableCoroutine { cont ->
            val finished = AtomicBoolean(false)
            val resolving = AtomicBoolean(false)
            lateinit var discovery: NsdManager.DiscoveryListener

            fun finish(result: Pair<String, Int>?) {
                if (!finished.compareAndSet(false, true)) return
                runCatching { nsd.stopServiceDiscovery(discovery) }
                cont.resume(result)
            }

            val resolver = object : NsdManager.ResolveListener {
                override fun onResolveFailed(info: NsdServiceInfo, errorCode: Int) {
                    resolving.set(false)
                }

                override fun onServiceResolved(info: NsdServiceInfo) {
                    val addr: InetAddress? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.UPSIDE_DOWN_CAKE) {
                        info.hostAddresses.firstOrNull { it is Inet4Address }
                    } else {
                        @Suppress("DEPRECATION")
                        info.host
                    }
                    val host = (addr as? Inet4Address)?.hostAddress
                    if (host != null && PodHttpTransport.isPodAddress(host)) {
                        finish(host to (info.port.takeIf { it > 0 } ?: WifiUrls.HTTP_PORT))
                    } else {
                        resolving.set(false)
                    }
                }
            }

            discovery = object : NsdManager.DiscoveryListener {
                override fun onDiscoveryStarted(serviceType: String) = Unit
                override fun onDiscoveryStopped(serviceType: String) = Unit
                override fun onServiceLost(info: NsdServiceInfo) = Unit
                override fun onStartDiscoveryFailed(serviceType: String, errorCode: Int) = finish(null)
                override fun onStopDiscoveryFailed(serviceType: String, errorCode: Int) = Unit

                override fun onServiceFound(info: NsdServiceInfo) {
                    if (!info.serviceName.startsWith("KneePod-T")) return
                    // The legacy resolver takes one request at a time.
                    if (!resolving.compareAndSet(false, true)) return
                    @Suppress("DEPRECATION")
                    nsd.resolveService(info, resolver)
                }
            }

            cont.invokeOnCancellation {
                if (finished.compareAndSet(false, true)) runCatching { nsd.stopServiceDiscovery(discovery) }
            }
            nsd.discoverServices(WifiUrls.MDNS_SERVICE, NsdManager.PROTOCOL_DNS_SD, discovery)
        }
    }
}
