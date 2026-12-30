package org.helloidea.openremoteplay

import android.app.Activity
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.hardware.input.InputManager
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.VibrationEffect
import android.util.Log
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
import java.io.IOException
import java.util.concurrent.Executors
import kotlin.concurrent.thread
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt

class PlayActivity : Activity(), SurfaceHolder.Callback {
    // Everything slow happens here, one thing after another.
    private val worker = Executors.newSingleThreadExecutor()
    private val main = Handler(Looper.getMainLooper())
    private lateinit var steps: StepsView
    private lateinit var picture: SurfaceView
    private lateinit var controls: TouchControls
    private lateinit var badge: LineBadge
    private lateinit var panel: LinePanel
    private lateinit var meter: TextView
    @Volatile private var wanted = false
    private var player = 0L  // set by the worker, under the lock
    private val lock = Any()
    @Volatile private var far: Psn.Call? = null  // while the console isn't at home
    private var retries = 0

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        picture = SurfaceView(this)
        picture.holder.addCallback(this)
        picture.isFocusable = true
        picture.setOnCapturedPointerListener { _, e -> onTouchpad(e) }
        controls = TouchControls(this, { showControls(false) }, ::showPanel) { touched = it; send() }
        // A TV has no use for them, nor has a phone with a controller.
        showControls(!hasController())
        getSystemService(InputManager::class.java).registerInputDeviceListener(devices, main)
        badge = LineBadge(this)
        panel = LinePanel(this, saved.getBoolean("meter", false), ::change) { on ->
            saved.edit().putBoolean("meter", on).apply()
            meter.visibility = if (on) View.VISIBLE else View.GONE
            measure()
        }
        meter = Look.text(this, "", 11f, Color.argb(210, 255, 255, 255)).apply {
            setShadowLayer(3f, 0f, 0f, Color.BLACK)  // to be read on a bright picture, too
            visibility = if (saved.getBoolean("meter", false)) View.VISIBLE else View.GONE
        }
        steps = StepsView(this, ::again) { leave("") }
        setContentView(FrameLayout(this).apply {
            addView(picture, FrameLayout.LayoutParams(-1, -1, Gravity.CENTER))
            addView(controls, FrameLayout.LayoutParams(-1, -1))
            val gap = (12 * resources.displayMetrics.density).toInt()
            addView(meter, FrameLayout.LayoutParams(-2, -2, Gravity.TOP or Gravity.START).apply { setMargins(gap, gap / 4, 0, 0) })
            addView(panel, FrameLayout.LayoutParams((400 * resources.displayMetrics.density).toInt(), -2,
                Gravity.TOP or Gravity.CENTER_HORIZONTAL).apply { topMargin = gap })
            addView(steps, FrameLayout.LayoutParams(-1, -1))
            addView(badge, FrameLayout.LayoutParams(-2, -2, Gravity.TOP or Gravity.CENTER_HORIZONTAL).apply { topMargin = gap })
            // While they're hidden, a touch brings them back.
            setOnTouchListener { v, e ->
                if (e.actionMasked == MotionEvent.ACTION_UP) v.performClick()
                true
            }
            setOnClickListener { showControls(true); showPanel() }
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
        if (focused) picture.requestPointerCapture()
    }

    /**
     * To save power, Wi-Fi sleeps between looking for what has come in. That made some pictures
     * a tenth of a second late and more, so it's kept awake for as long as there's a game.
     */
    private val awake by lazy {
        @Suppress("DEPRECATION")  // what replaced it begins with Android 10
        applicationContext.getSystemService(WifiManager::class.java).createWifiLock(
            if (Build.VERSION.SDK_INT >= 29) WifiManager.WIFI_MODE_FULL_LOW_LATENCY else WifiManager.WIFI_MODE_FULL_HIGH_PERF,
            "open-remoteplay").apply { setReferenceCounted(false) }
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        wanted = true
        awake.acquire()
        worker.execute(::connect)
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) = Unit

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        // The decoder must be off the surface before this returns.
        wanted = false
        worker.submit(::disconnect).get()
        awake.release()
    }

    override fun onDestroy() {
        super.onDestroy()
        main.removeCallbacks(ticking)
        main.removeCallbacks(watch)
        getSystemService(InputManager::class.java).unregisterInputDeviceListener(devices)
        worker.shutdown()
    }

    private fun show(change: StepsView.() -> Unit) = main.post { if (!isFinishing) steps.change() }

    private fun fail(why: String) = main.post {
        main.removeCallbacks(watch)
        panel.hide()
        badge.animate().cancel()
        badge.alpha = 0f
        steps.fail(why)
        // The console is told at once, so that it's free for the next try.
        if (!worker.isShutdown) worker.execute(::disconnect)
    }

    private fun again() {
        retries = 0
        worker.execute {
            disconnect()
            connect()
        }
    }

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
        show { begin("PS5 につないでいます", listOf("家の中で PS5 を探す", "接続する", "映像を受け取る")) }
        var woken = false
        val end = System.nanoTime() + 60_000_000_000L
        // On a mobile network alone there's no use in looking around at home.
        var home = canBeAtHome()
        while (wanted && home) {
            val c = Native.search(address, 500).map(::Found).firstOrNull { it.id == id }
                ?: Native.search("", 2000).map(::Found).firstOrNull { it.id == id }
            if (c != null && c.address != address) {
                address = c.address
                saved.edit().putString("address", address).apply()
            }
            if (c?.awake == true) break
            if (c == null && !woken || System.nanoTime() > end) {
                home = false
                break
            }
            if (c != null) {
                show { go(0, "PS5 を起こす") }
                Native.wake(address, key)
                woken = true
            }
            Thread.sleep(1000)
        }
        if (!wanted) return
        if (!home && !saved.contains("refresh")) {
            fail("PS5 が見つかりません。電源と Wi-Fi を確かめてください。")
            return
        }
        if (home && woken) Thread.sleep(2000)
        val paths = if (home) null else try {
            callFromAfar()
        } catch (e: Exception) {
            fail(e.message ?: "PSN につながりません")
            return
        }
        far = paths
        if (home) show { go(1) }
        began = bitRate()
        val started = Native.start(picture.holder.surface, address, key, saved.getString("session", "")!!,
            bitRate(), thrifty(), saved.getInt("enough", 0), hardwareDecoder(), ::onEvent, paths)
        if (started == 0L) {
            fail("接続を始められませんでした")
            return
        }
        synchronized(lock) { player = started }
    }

    /** The console isn't here: PSN introduces us to it, and then the two talk directly. */
    private fun callFromAfar(): Psn.Call {
        show {
            instead("外から PS5 につないでいます", "家の中にはいません",
                listOf("PSN にサインインする", "PS5 を呼び出す", "操作の道を開ける", "映像の道を開ける", "映像を受け取る"))
        }
        val (token, refresh) = Account.renew(saved.getString("refresh", "")!!)
        if (refresh != saved.getString("refresh", "")) saved.edit().putString("refresh", refresh).apply()
        val name = saved.getString("name", "")
        // Each as "number name".
        val known = saved.getString("consoles", "")!!.lines().filter { ' ' in it }.map { it.substringAfter(' ') to it.substringBefore(' ') }
            .ifEmpty { Psn.consoles(token) }
        val console = known.firstOrNull { it.first == name } ?: known.singleOrNull()
            ?: throw IOException("PSN に、この PS5 が見つかりません")
        return Psn.Call(this, token, console.second) { step -> show { go(1 + step.ordinal) } }
    }

    private fun canBeAtHome(): Boolean {
        val manager = getSystemService(ConnectivityManager::class.java)
        val now = manager.getNetworkCapabilities(manager.activeNetwork) ?: return true
        return !now.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) || now.hasTransport(NetworkCapabilities.TRANSPORT_VPN) ||
            now.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)
    }

    /** Where to begin looking for the least data: a little above what was enough the last time. 0 for the other qualities. */
    private fun thrifty(): Int {
        if (saved.getInt("kbps", 15000) != qualities[0].kbps) return 0
        val enough = saved.getInt("enough", 0)
        return if (enough == 0) 2500 else (enough * 23 / 20).coerceIn(1200, 3500)
    }

    /** What was enough goes on to the next time. Now and then a scene wants more than the console gives by itself. */
    private fun learn(line: IntArray) {
        if (saved.getInt("kbps", 15000) != qualities[0].kbps || line[3] == 0) return
        val new = line[3]
        if (new != saved.getInt("enough", 0)) saved.edit().putInt("enough", new).apply()
        val at = System.nanoTime()
        if (line[4] == 0 || at - renewed < 120_000_000_000L) return
        renewed = at
        Log.i("RemotePlay", "too little data for this scene; starting again from $new")
        steps.quiet = true
        badge.translationY = belowTouchpad()
        badge.hold(away(), "画質を整えています…")
        again()
    }
    private var renewed = 0L

    /** A mobile network rarely holds more, and slowing down takes the console a few seconds. */
    private fun bitRate(): Int {
        val wanted = saved.getInt("kbps", 15000)
        return if (getSystemService(ConnectivityManager::class.java).isActiveNetworkMetered) min(wanted, 8000) else wanted
    }

    private fun disconnect() {
        val old = synchronized(lock) { player.also { player = 0L } }
        if (old != 0L) Native.stop(old)
        // Its goodbye goes over the network, which the screen mustn't wait for.
        far?.let { call -> thread(name = "psn-goodbye") { call.close() } }
        far = null
    }

    /** Called on the session's own thread, which [disconnect] waits for. */
    private fun onEvent(what: Int, detail: String) {
        if (what == Native.RUMBLE) return rumble(detail.toInt())
        main.post {
            when {
                what == Native.PLAYING -> { steps.finish(); retries = 0; showLine(); watchLine(); measure() }
                what == Native.CONNECTED -> steps.go(if (far == null) 2 else 5)
                what == Native.RETRY && retries++ < 12 -> {
                    main.removeCallbacks(watch)
                    if (!worker.isShutdown) worker.execute {
                        disconnect()
                        Thread.sleep(2500)
                        connect()
                    }
                }
                else -> fail(far?.trouble ?: detail)
            }
        }
    }

    // --- How it's connected --------------------------------------------------

    /** Only for a moment, and when there's something to say: a game needs its whole picture. */
    private fun showLine() {
        val line = synchronized(lock) { if (player == 0L) null else Native.line(player) } ?: return
        // In the middle at the top, or below the touchpad while that's drawn there.
        if (panel.visibility == View.VISIBLE) return
        badge.translationY = belowTouchpad()
        badge.show(away(), narrow(line))
    }

    private fun away(): Boolean {
        if (far != null) return true
        val manager = getSystemService(ConnectivityManager::class.java)
        val now = manager.getNetworkCapabilities(manager.activeNetwork) ?: return false
        // An ad blocker is a VPN as well, so that alone says nothing.
        return !now.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && !now.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
    }

    /** The console has come down to less than half of what it was allowed. */
    private fun narrow(line: IntArray) = thrifty() == 0 && line[1] in 1 until bitRate() / 2

    private var began = 0  // the bit rate this session was started with, which it can't go beyond
    private var before = 0  // kilobytes in this session, when last looked at
    private var beforeAt = 0L
    private var earlier = 0  // kilobytes in the sessions before this one, as when the quality was changed
    private var latest = 0  // and in this one
    private var measuring = false

    private fun showPanel() {
        badge.animate().cancel()
        badge.alpha = 0f
        panel.translationY = belowTouchpad()
        panel.show(bitRate())
        measure()
    }

    /** Measured on the whole screen: the controls themselves have no size yet when they're shown for the first time. */
    private fun belowTouchpad(): Float {
        val screen = controls.parent as View
        return if (controls.visibility == View.VISIBLE) min(screen.height.toFloat(), screen.width / 1.9f) * .2f else 0f
    }

    /** All the kilobytes since the game was opened. To be asked now and then, or it misses a session. */
    private fun total(line: IntArray): Int {
        if (line[2] < latest) earlier += latest
        latest = line[2]
        return earlier + latest
    }

    private fun measure() {
        if (measuring) return
        measuring = true
        beforeAt = 0
        ticking.run()
    }

    /** Once a second, as long as somebody looks. */
    private val ticking = object : Runnable {
        override fun run() {
            val line = synchronized(lock) { if (player == 0L) null else Native.line(player) }
            if (line == null || panel.visibility != View.VISIBLE && meter.visibility != View.VISIBLE) {
                measuring = false
                if (line == null) panel.hide()
                return
            }
            val total = total(line)
            if (line[2] < before) beforeAt = 0  // another session has begun
            val at = System.nanoTime()
            val now = if (beforeAt == 0L) -1 else ((line[2] - before) * 8 / ((at - beforeAt) / 1e9)).toInt()
            before = line[2]
            beforeAt = at
            panel.tell(away(), narrow(line), now, total)
            if (now >= 0) meter.text = "${LinePanel.speed(now)} ・ ${LinePanel.amount(total)}"
            main.postDelayed(this, 1000)
        }
    }

    /** Less mostly goes on without a break. For more the console has to be asked anew, which takes a moment. */
    private fun change(q: Quality) {
        val old = saved.getInt("kbps", 15000)
        if (q.kbps == old) return
        saved.edit().putInt("kbps", q.kbps).apply()
        panel.mark(q.kbps)
        // The least needs fewer pictures and smaller packets as well, which only a new start brings.
        // As they are they'd never fit, and hardly any would arrive.
        if (q.kbps < old && q !== qualities[0]) {
            synchronized(lock) { if (player != 0L) Native.limit(player, bitRate()) }
        } else {
            // The last picture stays where it is meanwhile.
            panel.hide()
            steps.quiet = true
            badge.translationY = belowTouchpad()
            badge.hold(away(), "画質を切り替えています…")
            again()
        }
    }

    private var wasNarrow = false
    private val watch = object : Runnable {
        override fun run() {
            val line = synchronized(lock) { if (player == 0L) null else Native.line(player) } ?: return
            val now = narrow(line)
            if (now != wasNarrow) showLine()
            wasNarrow = now
            total(line)
            learn(line)
            main.postDelayed(this, 2000)
        }
    }

    private fun watchLine() {
        wasNarrow = false
        main.removeCallbacks(watch)
        main.postDelayed(watch, 2000)
    }

    // --- The controller ---------------------------------------------------

    private val held = Pad()  // by the controller
    private var hat = 0
    private var touched = Pad()  // on the screen
    private val both = Pad()
    @Volatile private var controller: InputDevice? = null

    private fun send() = synchronized(lock) {
        Pad.merge(held, touched, both)
        if (player != 0L) Native.setPad(player, both.buttons or hat, both.l2, both.r2, both.sticks, both.fingers)
    }

    /** With a controller in hand, the buttons on the screen only get in the way. */
    private fun useController(device: InputDevice?) {
        controller = device
        showControls(false)
    }

    private fun hasController() =
        InputDevice.getDeviceIds().any { id -> InputDevice.getDevice(id)?.let { isController(it.sources) } == true }

    private fun showControls(wanted: Boolean) {
        val show = wanted && packageManager.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN)
        if (show == (controls.visibility == View.VISIBLE)) return
        controls.reset()
        controls.visibility = if (show) View.VISIBLE else View.GONE
    }

    /** They go as soon as a controller is there, and come back when the last one leaves. */
    private val devices = object : InputManager.InputDeviceListener {
        private var had = hasController()
        override fun onInputDeviceAdded(id: Int) = check()
        override fun onInputDeviceRemoved(id: Int) = check()
        override fun onInputDeviceChanged(id: Int) = check()
        private fun check() {
            val has = hasController()
            if (has == had) return
            had = has
            if (!has) {
                held.clear()
                hat = 0
                controller = null
                send()
            }
            showControls(!has)
        }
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
        held.clear()
        hat = 0
        controls.reset()
    }

    /**
     * The touchpad of Sony's controllers is a pointer of its own. Captured, it tells
     * where the fingers are instead of moving a cursor around.
     */
    private fun onTouchpad(e: MotionEvent): Boolean {
        val device = e.device ?: return false
        if (e.source and InputDevice.SOURCE_TOUCHPAD != InputDevice.SOURCE_TOUCHPAD) return false
        val x = device.getMotionRange(MotionEvent.AXIS_X, e.source) ?: return false
        val y = device.getMotionRange(MotionEvent.AXIS_Y, e.source) ?: return false
        held.fingers.fill(-1)
        val lifted = when (e.actionMasked) {
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL, MotionEvent.ACTION_POINTER_UP -> e.actionIndex
            else -> -1
        }
        for (i in 0 until e.pointerCount) {
            val id = e.getPointerId(i)
            if (i != lifted && id < 2)
                held.fingers[id] = Pad.finger((e.getX(i) - x.min) / x.range, (e.getY(i) - y.min) / y.range)
        }
        held.buttons = if (e.buttonState and MotionEvent.BUTTON_PRIMARY != 0) held.buttons or Pad.TOUCHPAD
        else held.buttons and Pad.TOUCHPAD.inv()
        send()
        return true
    }

    private fun isController(source: Int) =
        source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
            source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (steps.failed && event.keyCode != KeyEvent.KEYCODE_BACK) return super.dispatchKeyEvent(event)
        val button = BUTTONS[event.keyCode]
        if (button == null || !isController(event.source) && !(event.device?.sources?.let(::isController) ?: false)) {
            if (event.keyCode == KeyEvent.KEYCODE_BACK && event.action == KeyEvent.ACTION_UP) leave("")
            return if (event.keyCode == KeyEvent.KEYCODE_BACK) true else super.dispatchKeyEvent(event)
        }
        useController(event.device)
        val down = event.action == KeyEvent.ACTION_DOWN
        if (event.repeatCount > 0) return true
        when (button) {
            // Triggers that tell how far they are come as motion, too.
            L2 -> if (event.device?.let { hasTrigger(it) } != true) held.l2 = if (down) 255 else 0
            R2 -> if (event.device?.let { hasTrigger(it) } != true) held.r2 = if (down) 255 else 0
            else -> held.buttons = if (down) held.buttons or button else held.buttons and button.inv()
        }
        send()
        if (held.buttons and LEAVE == LEAVE) leave("")
        return true
    }

    private fun hasTrigger(d: InputDevice) =
        d.getMotionRange(MotionEvent.AXIS_LTRIGGER) != null || d.getMotionRange(MotionEvent.AXIS_BRAKE) != null

    override fun dispatchGenericMotionEvent(e: MotionEvent): Boolean {
        if (steps.failed || e.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK || e.action != MotionEvent.ACTION_MOVE)
            return super.dispatchGenericMotionEvent(e)
        // Resting sticks still send a little: only a real push counts as using it.
        if (AXES.any { abs(e.getAxisValue(it)) > .4f }) useController(e.device)
        AXES.forEachIndexed { i, axis ->
            val v = e.getAxisValue(axis)
            val still = e.device?.getMotionRange(axis, e.source)?.flat ?: 0f
            held.sticks[i] = if (abs(v) <= still) 0 else (v * 32767).roundToInt().coerceIn(-32767, 32767)
        }
        if (e.device?.let(::hasTrigger) == true) {
            fun pull(a: Int, b: Int) = (maxOf(e.getAxisValue(a), e.getAxisValue(b)) * 255).roundToInt().coerceIn(0, 255)
            held.l2 = pull(MotionEvent.AXIS_LTRIGGER, MotionEvent.AXIS_BRAKE)
            held.r2 = pull(MotionEvent.AXIS_RTRIGGER, MotionEvent.AXIS_GAS)
        }
        val x = e.getAxisValue(MotionEvent.AXIS_HAT_X)
        val y = e.getAxisValue(MotionEvent.AXIS_HAT_Y)
        hat = (if (x < -.5f) Pad.LEFT else 0) or (if (x > .5f) Pad.RIGHT else 0) or
            (if (y < -.5f) Pad.UP else 0) or (if (y > .5f) Pad.DOWN else 0)
        send()
        return true
    }

    private companion object {
        const val L2 = -1
        const val R2 = -2
        const val LEAVE = Pad.L1 or Pad.R1 or Pad.OPTIONS
        val AXES = intArrayOf(MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ)
        val BUTTONS = mapOf(
            KeyEvent.KEYCODE_BUTTON_A to Pad.CROSS, KeyEvent.KEYCODE_BUTTON_B to Pad.CIRCLE,
            KeyEvent.KEYCODE_BUTTON_X to Pad.SQUARE, KeyEvent.KEYCODE_BUTTON_Y to Pad.TRIANGLE,
            KeyEvent.KEYCODE_DPAD_LEFT to Pad.LEFT, KeyEvent.KEYCODE_DPAD_RIGHT to Pad.RIGHT,
            KeyEvent.KEYCODE_DPAD_UP to Pad.UP, KeyEvent.KEYCODE_DPAD_DOWN to Pad.DOWN,
            KeyEvent.KEYCODE_BUTTON_L1 to Pad.L1, KeyEvent.KEYCODE_BUTTON_R1 to Pad.R1,
            KeyEvent.KEYCODE_BUTTON_L2 to L2, KeyEvent.KEYCODE_BUTTON_R2 to R2,
            KeyEvent.KEYCODE_BUTTON_THUMBL to Pad.L3, KeyEvent.KEYCODE_BUTTON_THUMBR to Pad.R3,
            KeyEvent.KEYCODE_BUTTON_START to Pad.OPTIONS, KeyEvent.KEYCODE_BUTTON_SELECT to Pad.CREATE,
            KeyEvent.KEYCODE_BUTTON_1 to Pad.TOUCHPAD, KeyEvent.KEYCODE_BUTTON_MODE to Pad.HOME,
        )
    }
}
