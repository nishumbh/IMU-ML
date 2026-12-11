package com.kneepod.app.data

import android.content.Context
import com.kneepod.protocol.Role

/**
 * Each pod's BLE passkey, remembered in-app so re-pairing after unbonding needs no USB/serial
 * log: the code is typed once from the label printed at bench setup. Stored as a String
 * (leading zeros are significant) encrypted with its own Keystore AES-GCM key in its own
 * prefs file, the same pattern as WifiKeyStore in SecretStore.kt. One entry per role, under
 * prefs keys passkey_THIGH / passkey_SHANK (each with _iv / _ct companions).
 * Nothing here is logged.
 */
class PasskeyStore(context: Context) {
    private val prefs = context.getSharedPreferences("kp_passkey", Context.MODE_PRIVATE)
    private val box = KeystoreBox(ALIAS)

    fun save(role: Role, code: String) {
        require(code.length == 6 && code.all { it.isDigit() }) { "passkey must be exactly 6 digits" }
        val plain = code.toByteArray(Charsets.UTF_8)
        try {
            val (iv, ct) = box.encrypt(plain)
            prefs.edit()
                .putString(ivKey(role), iv)
                .putString(ctKey(role), ct)
                .apply()
        } finally {
            plain.fill(0)
        }
    }

    fun load(role: Role): String? {
        val iv = prefs.getString(ivKey(role), null) ?: return null
        val ct = prefs.getString(ctKey(role), null) ?: return null
        val plain = box.decrypt(iv, ct) ?: run { clear(role); return null }
        val code = String(plain, Charsets.UTF_8)
        plain.fill(0)
        return code.takeIf { it.length == 6 && it.all { c -> c.isDigit() } } ?: run { clear(role); null }
    }

    fun clear(role: Role) {
        prefs.edit().remove(ivKey(role)).remove(ctKey(role)).apply()
    }

    private fun ivKey(role: Role) = "passkey_${role.name}_iv"
    private fun ctKey(role: Role) = "passkey_${role.name}_ct"

    private companion object {
        const val ALIAS = "kneepod_passkey"
    }
}
