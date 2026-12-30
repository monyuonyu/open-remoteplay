package org.helloidea.openremoteplay

import android.view.Surface

/** The C++ side: src/main/cpp/jni.cpp. All but [setPad] can take seconds. */
object Native {
    init { System.loadLibrary("remoteplay") }

    fun interface Listener { fun onEvent(what: Int, detail: String) }
    const val PLAYING = 0
    const val ENDED = 1
    const val RETRY = 2
    const val RUMBLE = 3

    external fun search(address: String, ms: Int): Array<String>
    external fun wake(address: String, key: String)
    external fun register(address: String, account: ByteArray, pin: String): String
    external fun start(surface: Surface, address: String, key: String, session: String, kbps: Int, listener: Listener): Long
    external fun stop(player: Long)
    external fun setPad(player: Long, buttons: Int, l2: Int, r2: Int, sticks: IntArray, fingers: IntArray)
}

class Found(line: String) {
    private val parts = line.split("\n", limit = 4)
    val address = parts[0]
    val awake = parts[1] == "ready"
    val id = parts[2]
    val name = parts[3]
}
