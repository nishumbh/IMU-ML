package com.kneepod.app.data

import android.content.Context
import android.security.keystore.KeyGenParameterSpec
import android.security.keystore.KeyProperties
import android.util.Base64
import com.kneepod.protocol.Provisioning
import java.security.KeyStore
import javax.crypto.Cipher
import javax.crypto.KeyGenerator
import javax.crypto.SecretKey
import javax.crypto.spec.GCMParameterSpec

/**
 * Holds the ESP-NOW PMK/LMK only while a provisioning run is in progress, so the thigh can be
 * re-sent the same blob if it failed after the shank already took the new keys (the only reason
 * to persist them). Encrypted with an AES-GCM key that never leaves the Android Keystore.
 * Cleared as soon as both pods answered OK. Keys are never logged or shown.
 * (androidx.security:security-crypto is deprecated, so the Keystore is used directly.)
 */
class SecretStore(context: Context) {
    private val prefs = context.getSharedPreferences("kp_secret", Context.MODE_PRIVATE)
    private val box = KeystoreBox(ALIAS)

    fun saveKeys(keys: Provisioning.Keys) {
        val plain = keys.pmk + keys.lmk
        try {
            val (iv, ct) = box.encrypt(plain)
            prefs.edit().putString("iv", iv).putString("ct", ct).apply()
        } finally {
            plain.fill(0)
        }
    }

    fun loadKeys(): Provisioning.Keys? {
        val iv = prefs.getString("iv", null) ?: return null
        val ct = prefs.getString("ct", null) ?: return null
        val plain = box.decrypt(iv, ct) ?: run { clear(); return null }
        val keys = Provisioning.Keys(plain.copyOfRange(0, 16), plain.copyOfRange(16, 32))
        plain.fill(0)
        return keys
    }

    fun hasKeys(): Boolean = prefs.contains("ct")

    fun clear() {
        prefs.edit().clear().apply()
    }

    private companion object {
        const val ALIAS = "kneepod_provisioning"
    }
}

/**
 * The thigh's Wi-Fi sync key (32 bytes, generated here and sent in WIFI_SET). It decrypts the
 * synced data and authenticates the phone to the pod, so it is kept for as long as the thigh holds
 * the credentials: encrypted with its own Keystore AES-GCM key, in its own prefs file (not
 * [SecretStore]'s, which is cleared after provisioning). Bound to the thigh's BLE address. The SSID
 * is stored in plain text for display; the Wi-Fi password is never stored. Nothing here is logged.
 */
class WifiKeyStore(context: Context) {
    private val prefs = context.getSharedPreferences("kp_wifi", Context.MODE_PRIVATE)
    private val box = KeystoreBox(ALIAS)

    fun save(address: String, ssid: String, key: ByteArray) {
        val (iv, ct) = box.encrypt(key)
        prefs.edit().clear().putString("address", address).putString("ssid", ssid)
            .putString("iv", iv).putString("ct", ct).apply()
    }

    /** The sync key for the thigh at [address], or null. Wipe it after use. */
    fun load(address: String): ByteArray? {
        if (prefs.getString("address", null) != address) return null
        val iv = prefs.getString("iv", null) ?: return null
        val ct = prefs.getString("ct", null) ?: return null
        return box.decrypt(iv, ct)?.takeIf { it.size == 32 } ?: run { clear(); null }
    }

    fun ssid(): String? = prefs.getString("ssid", null)
    fun address(): String? = prefs.getString("address", null)

    fun clear() {
        prefs.edit().clear().apply()
    }

    private companion object {
        const val ALIAS = "kneepod_wifi_sync"
    }
}

/** AES-256-GCM with a key that never leaves the Android Keystore. Values are Base64 (iv, ct). */
internal class KeystoreBox(private val alias: String) {
    private fun key(): SecretKey {
        val ks = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
        (ks.getKey(alias, null) as? SecretKey)?.let { return it }
        val gen = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore")
        gen.init(
            KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build(),
        )
        return gen.generateKey()
    }

    fun encrypt(plain: ByteArray): Pair<String, String> {
        val cipher = Cipher.getInstance(TRANSFORM)
        cipher.init(Cipher.ENCRYPT_MODE, key())
        val ct = cipher.doFinal(plain)
        return Base64.encodeToString(cipher.iv, Base64.NO_WRAP) to Base64.encodeToString(ct, Base64.NO_WRAP)
    }

    /** Null when the value cannot be decrypted (Keystore key lost, data corrupted). */
    fun decrypt(iv: String, ct: String): ByteArray? = try {
        val cipher = Cipher.getInstance(TRANSFORM)
        cipher.init(Cipher.DECRYPT_MODE, key(), GCMParameterSpec(128, Base64.decode(iv, Base64.NO_WRAP)))
        cipher.doFinal(Base64.decode(ct, Base64.NO_WRAP))
    } catch (e: Exception) {
        null
    }

    private companion object {
        const val TRANSFORM = "AES/GCM/NoPadding"
    }
}
