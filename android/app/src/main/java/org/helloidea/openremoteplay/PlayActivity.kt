package org.helloidea.openremoteplay

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.VibrationEffect
import android.view.Gravity
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.TextView
import java.util.concurrent.Executors
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt

class PlayActivity : Activity(), SurfaceHolder.Callback {
    // Everything slow happens here, one thing after another.
    private val worker = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    private lateinit var status: TextView
    private lateinit var picture: SurfaceView
    @Volatile private var wanted = false
    private var player = 0L  // set by the worker, under the lock
    private val lock = Any()
    private var retries = 0

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        picture = SurfaceView(this)
        picture.holder.addCallback(this)
        status = TextView(this).apply { textSize = 20f; gravity = Gravity.CENTER }
        setContentView(FrameLayout(this).apply {
            addView(picture, FrameLayout.LayoutParams(-1, -1, Gravity.CENTER))
            addView(status, FrameLayout.LayoutParams(-1, -1))
            addOnLayoutChangeListener { _, l, t, r, b, _, _, _, _ -> fit(r - l, b - t) }
        })
    }

    /** The largest 16:9 there's room for. */
    private fun fit(width: Int, height: Int) {
        val w = min(width, height * 16 / 9)
        val p = picture.layoutParams
        if (p.width == w) return
        p.width = w
        p.height = w * 9 / 16
        picture.post { picture.layoutParams = p }
    }

    @Suppress("DEPRECATION")
    override fun onWindowFocusChanged(focused: Boolean) {
        super.onWindowFocusChanged(focused)
        if (focused) window.decorView.systemUiVisibility = View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY or
            View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE
        else releaseAll()
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        wanted = true
        worker.execute(::connect)
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) = Unit

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        // The decoder must be off the surface before this returns.
        wanted = false
        worker.submit(::disconnect).get()
    }

    override fun onDestroy() {
        super.onDestroy()
        worker.shutdown()
    }

    private fun say(text: String) = main.post { status.text = text }

    private fun leave(message: String) = main.post {
        if (isFinishing) return@post
        startActivity(Intent(this, MainActivity::class.java).putExtra("message", message)
            .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP))
        finish()
    }

    private fun connect() {
        if (!wanted || player != 0L) return
        val key = saved.getString("key", "")!!
        val id = saved.getString("id", "")
        var address = saved.getString("address", "")!!
        say("PS5 を探しています…")
        var woken = false
        val end = System.nanoTime() + 60_000_000_000L
        while (wanted) {
            val c = Native.search(address, 500).map(::Found).firstOrNull { it.id == id }
                ?: Native.search("", 2000).map(::Found).firstOrNull { it.id == id }
            if (c != null && c.address != address) {
                address = c.address
                saved.edit().putString("address", address).apply()
            }
            if (c?.awake == true) break
            if (c == null && !woken || System.nanoTime() > end) {
                leave("PS5 が見つかりません")
                return
            }
            if (c != null) {
                say("PS5 を起こしています…")
                Native.wake(address, key)
                woken = true
            }
            Thread.sleep(1000)
        }
        if (!wanted) return
        if (woken) Thread.sleep(2000)
        say("接続しています…")
        val started = Native.start(picture.holder.surface, address, key, saved.getString("session", "")!!,
            saved.getInt("kbps", 15000), ::onEvent)
        if (started == 0L) {
            leave("接続を始められませんでした")
            return
        }
        synchronized(lock) { player = started }
    }

    private fun disconnect() {
        val old = synchronized(lock) { player.also { player = 0L } }
        if (old != 0L) Native.stop(old)
    }

    /** Called on the session's own thread, which [disconnect] waits for. */
    private fun onEvent(what: Int, detail: String) {
        if (what == Native.RUMBLE) return rumble(detail.toInt())
        main.post {
            when {
                what == Native.PLAYING -> { status.text = ""; retries = 0 }
                what == Native.RETRY && retries++ < 12 -> {
                    status.text = "つなぎ直しています…"
                    if (!worker.isShutdown) worker.execute {
                        disconnect()
                        Thread.sleep(2500)
                        connect()
                    }
                }
                else -> leave(detail)
            }
        }
    }

    // --- The controller ---------------------------------------------------

    private var buttons = 0
    private var hat = 0
    private var l2 = 0
    private var r2 = 0
    private val sticks = IntArray(4)
    @Volatile private var controller: InputDevice? = null

    private fun send() = synchronized(lock) {
        if (player != 0L) Native.setPad(player, buttons or hat, l2, r2, sticks[0], sticks[1], sticks[2], sticks[3])
    }

    @Suppress("DEPRECATION")  // what replaced it begins with Android 12
    private fun rumble(strength: Int) {
        val motor = controller?.vibrator?.takeIf { it.hasVibrator() } ?: return
        if (strength == 0) return motor.cancel()
        val amount = if (motor.hasAmplitudeControl()) strength else VibrationEffect.DEFAULT_AMPLITUDE
        // The console says when to stop; the time is in case that gets lost.
        motor.vibrate(VibrationEffect.createOneShot(2000, amount))
    }

    private fun releaseAll() {
        buttons = 0; hat = 0; l2 = 0; r2 = 0
        sticks.fill(0)
        send()
    }

    private fun isController(source: Int) =
        source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
            source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val button = BUTTONS[event.keyCode]
        if (button == null || !isController(event.source) && !(event.device?.sources?.let(::isController) ?: false)) {
            if (event.keyCode == KeyEvent.KEYCODE_BACK && event.action == KeyEvent.ACTION_UP) leave("")
            return if (event.keyCode == KeyEvent.KEYCODE_BACK) true else super.dispatchKeyEvent(event)
        }
        controller = event.device
        val down = event.action == KeyEvent.ACTION_DOWN
        if (event.repeatCount > 0) return true
        when (button) {
            // Triggers that tell how far they are come as motion, too.
            L2 -> if (event.device?.let { hasTrigger(it) } != true) l2 = if (down) 255 else 0
            R2 -> if (event.device?.let { hasTrigger(it) } != true) r2 = if (down) 255 else 0
            else -> buttons = if (down) buttons or button else buttons and button.inv()
        }
        send()
        if (buttons and LEAVE == LEAVE) leave("")
        return true
    }

    private fun hasTrigger(d: InputDevice) =
        d.getMotionRange(MotionEvent.AXIS_LTRIGGER) != null || d.getMotionRange(MotionEvent.AXIS_BRAKE) != null

    override fun dispatchGenericMotionEvent(e: MotionEvent): Boolean {
        if (e.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK || e.action != MotionEvent.ACTION_MOVE)
            return super.dispatchGenericMotionEvent(e)
        AXES.forEachIndexed { i, axis ->
            val v = e.getAxisValue(axis)
            val still = e.device?.getMotionRange(axis, e.source)?.flat ?: 0f
            sticks[i] = if (abs(v) <= still) 0 else (v * 32767).roundToInt().coerceIn(-32767, 32767)
        }
        if (e.device?.let(::hasTrigger) == true) {
            fun pull(a: Int, b: Int) = (maxOf(e.getAxisValue(a), e.getAxisValue(b)) * 255).roundToInt().coerceIn(0, 255)
            l2 = pull(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE)
            r2 = pull(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS)
        }
        val x = e.getAxisValue(MotionEvent.AXIS_HAT_X)
        val y = e.getAxisValue(MotionEvent.AXIS_HAT_Y)
        hat = (if (x < -.5f) LEFT else 0) or (if (x > .5f) RIGHT else 0) or
            (if (y < -.5f) UP else 0) or (if (y > .5f) DOWN else 0)
        send()
        return true
    }

    private companion object {
        // As in core/include/rp/session.h
        const val LEFT = 1 shl 4
        const val RIGHT = 1 shl 5
        const val UP = 1 shl 6
        const val DOWN = 1 shl 7
        const val L1 = 1 shl 8
        const val R1 = 1 shl 9
        const val OPTIONS = 1 shl 12
        const val L2 = -1
        const val R2 = -2
        const val LEAVE = L1 or R1 or OPTIONS
        val AXES = intArrayOf(MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ)
        val BUTTONS = mapOf(
            KeyEvent.KEYCODE_BUTTON_A to 1, KeyEvent.KEYCODE_BUTTON_B to 2,
            KeyEvent.KEYCODE_BUTTON_X to 4, KeyEvent.KEYCODE_BUTTON_Y to 8,
            KeyEvent.KEYCODE_DPAD_LEFT to LEFT, KeyEvent.KEYCODE_DPAD_RIGHT to RIGHT,
            KeyEvent.KEYCODE_DPAD_UP to UP, KeyEvent.KEYCODE_DPAD_DOWN to DOWN,
            KeyEvent.KEYCODE_BUTTON_L1 to L1, KeyEvent.KEYCODE_BUTTON_R1 to R1,
            KeyEvent.KEYCODE_BUTTON_L2 to L2, KeyEvent.KEYCODE_BUTTON_R2 to R2,
            KeyEvent.KEYCODE_BUTTON_THUMBL to (1 shl 10), KeyEvent.KEYCODE_BUTTON_THUMBR to (1 shl 11),
            KeyEvent.KEYCODE_BUTTON_START to OPTIONS, KeyEvent.KEYCODE_BUTTON_SELECT to (1 shl 13),
            KeyEvent.KEYCODE_BUTTON_1 to (1 shl 14), KeyEvent.KEYCODE_BUTTON_MODE to (1 shl 15),
        )
    }
}
