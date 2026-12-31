package org.helloidea.openremoteplay

import android.content.Context
import android.content.pm.PackageManager
import android.media.MediaCodecInfo
import android.media.MediaCodecList
import android.os.Build
import android.view.Surface

/** The C++ side: src/main/cpp/jni.cpp. [setPad], [line], [limit] and [letGo] are quick; the others can take seconds. */
object Native {
    init { System.loadLibrary("remoteplay") }

    fun interface Listener { fun onEvent(what: Int, detail: String) }
    const val PLAYING = 0
    const val ENDED = 1
    const val RETRY = 2
    const val RUMBLE = 3
    const val CONNECTED = 4  // all but the picture

    /** What the messages from there are in. */
    external fun speak(language: String)
    /** The PS5s that answer. */
    external fun search(address: String, ms: Int): Array<String>
    external fun wake(address: String, key: String)
    external fun register(address: String, account: ByteArray, pin: String): String
    external fun start(surface: Surface, address: String, key: String, session: String, kbps: Int, thrifty: Int, enough: Int, decoder: String, listener: Listener, paths: Paths?): Long

    /** Opens paths to a console that's far away. Each may take long, is called on a thread of its own, and gives a socket or -1. */
    interface Paths {
        fun control(): Long
        fun secrets(): ByteArray
        fun stream(): Long
        fun stop()
    }
    external fun openSocket(): Long
    external fun closeSocket(socket: Long)
    external fun home(socket: Long): String  // "address:port", like all the places here
    external fun outside(socket: Long): Array<String>  // the likeliest first
    external fun findPath(socket: Long, name: ByteArray, id: Int, peer: ByteArray, peerId: Int, places: Array<String>): String
    external fun settle(socket: Long, name: ByteArray, id: Int, peer: ByteArray, peerId: Int, path: String, ms: Int): Boolean
    external fun line(player: Long): IntArray
    external fun limit(player: Long, kbps: Int)  // only downwards
    /** Takes the picture off its surface, which is about to go. Quick, unlike [stop], which still has to come. */
    external fun letGo(player: Long)
    external fun rest(player: Long)
    external fun stop(player: Long)
    external fun setPad(player: Long, buttons: Int, l2: Int, r2: Int, sticks: IntArray, fingers: IntArray)
}

/** A TV's remote control can pass for a touch screen. */
fun Context.hasTouch() = packageManager.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN) &&
    !packageManager.hasSystemFeature(PackageManager.FEATURE_LEANBACK)

/** The messages from C++ in the language that this app's own are in. */
fun Context.speak() = Native.speak(getString(R.string.language))

/** The device's own HEVC decoder. Asked for just any, Android can pick one that runs on the processor. */
fun hardwareDecoder(): String {
    fun isHardware(c: MediaCodecInfo) = if (Build.VERSION.SDK_INT >= 29) c.isHardwareAccelerated
    else !c.name.startsWith("OMX.google.") && !c.name.startsWith("c2.android.")
    val found = MediaCodecList(MediaCodecList.REGULAR_CODECS).codecInfos.filter { c ->
        !c.isEncoder && isHardware(c) && c.supportedTypes.any { it.equals("video/hevc", true) }
    }
    // Some come twice, once for each way of not holding pictures back.
    return (found.firstOrNull { "low_latency" in it.name } ?: found.firstOrNull())?.name ?: ""
}

class Found(line: String) {
    private val parts = line.split("\n", limit = 4)
    val address = parts[0]
    val awake = parts[1] == "ready"
    val id = parts[2]
    val name = parts[3]
}
