package com.kneepod.app.ui

import com.kneepod.app.ble.GattConnection
import com.kneepod.app.ble.PodState
import com.kneepod.app.ui.components.Tone
import com.kneepod.protocol.Role

/**
 * Plain words for pod states and errors (docs/APP_UX_PLAN.md, section 7). Patients never see
 * MAC addresses, status codes or exception class names here.
 */
data class Friendly(val text: String, val tone: Tone, val busy: Boolean = false)

fun podName(role: Role) = if (role == Role.THIGH) "Thigh pod" else "Shin pod"
fun podLetter(role: Role) = if (role == Role.THIGH) "T" else "S"

/** Battery in words; the pods report 0 mV when they cannot measure (no sensor fitted). */
fun batteryWords(mv: Int): String? = when {
    mv <= 0 -> null
    mv >= 3900 -> "Battery good"
    mv >= 3600 -> "Battery fine"
    mv >= 3500 -> "Charge soon"
    else -> "Please charge"
}

/** One pod, for its card. */
fun podWords(p: PodState, thighRecording: Boolean): Friendly {
    val st = p.status
    return when (p.link) {
        GattConnection.State.CONNECTING, GattConnection.State.DISCOVERING -> Friendly("Connecting…", Tone.INFO, busy = true)
        GattConnection.State.BONDING -> Friendly("Enter the code from your kit card", Tone.NOTICE)
        GattConnection.State.READY -> when {
            st == null -> Friendly("Connected", Tone.GOOD)
            !st.imuOk -> Friendly("Needs a check", Tone.WARM)
            !st.configOk -> Friendly("Not set up yet", Tone.NOTICE)
            st.batteryMv in 1 until 3500 -> Friendly("Please charge", Tone.NOTICE)
            st.recording -> Friendly("Ready · recording", Tone.GOOD)
            else -> Friendly("Ready", Tone.GOOD)
        }
        GattConnection.State.DISCONNECTED -> when {
            p.address == null -> Friendly("Not found yet", Tone.NEUTRAL)
            // A recording shin pod keeps Bluetooth off on purpose and talks through the thigh pod.
            p.role == Role.SHANK && thighRecording -> Friendly("Working via the thigh pod", Tone.GOOD)
            else -> Friendly("Not connected", Tone.NEUTRAL)
        }
    }
}

/** Both pods, for the chip at the top of Today. */
fun podsHeadline(pods: Map<Role, PodState>): Friendly {
    val t = pods.getValue(Role.THIGH)
    val s = pods.getValue(Role.SHANK)
    val connecting = listOf(t, s).any {
        it.link == GattConnection.State.CONNECTING || it.link == GattConnection.State.DISCOVERING
    }
    return when {
        t.address == null && s.address == null -> Friendly("Set up your pods", Tone.WARM)
        listOf(t, s).any { it.link == GattConnection.State.BONDING } -> Friendly("Enter the code from your kit card", Tone.NOTICE)
        connecting -> Friendly("Connecting to your pods…", Tone.INFO, busy = true)
        t.link != GattConnection.State.READY -> Friendly("Tap to connect your pods", Tone.NOTICE)
        listOf(t, s).any { it.status?.imuOk == false } -> Friendly("A pod needs a check", Tone.WARM)
        listOf(t, s).any { (it.status?.batteryMv ?: 0) in 1 until 3500 } -> Friendly("Charge your pods soon", Tone.NOTICE)
        else -> Friendly("Pods ready", Tone.GOOD)
    }
}

/** Turns an exception message from the BLE / pod layer into something calm and useful. */
fun friendlyError(raw: String?): String {
    val m = raw?.lowercase() ?: return "Something went wrong. Please try again."
    return when {
        "battery" in m -> "Please charge your pods, then try again."
        "bluetooth is off" in m -> "Bluetooth is off. Turn it on to reach your pods."
        "no thigh pod found" in m || "no shank pod found" in m || "not advertising" in m ->
            "We can't find your pods. Make sure both are switched on and close by."
        "link lost" in m || "disconnect" in m || "status 8" in m || "status 19" in m ->
            "Lost the connection for a moment. Keep the phone close; we'll reconnect."
        "timeout" in m || "timed out" in m -> "Your pods took too long to answer. Please try again."
        "not provisioned" in m || "unprovisioned" in m -> "Your pods aren't set up yet. Run setup from the Me tab."
        "recording" in m -> "Your pods are busy recording. Finish the exercise first."
        "left the composition" in m || "cancel" in m -> "That was interrupted. Please try again."
        "bond" in m || "pair" in m -> "Pairing didn't finish. Try again and enter the code from your kit card."
        else -> "Something went wrong (${raw.take(60)}). Please try again."
    }
}
