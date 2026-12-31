package org.helloidea.openremoteplay

import android.app.Activity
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
import java.util.concurrent.CountDownLatch
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import kotlin.math.abs
import kotlin.math.min
import kotlin.math.roundToInt

/** One try at connecting. Whatever still comes from an earlier one counts for nothing. */
class Attempt {
    private val end = CountDownLatch(1)
    val over get() = end.count == 0L
    fun cancel() = end.countDown()
    /** False when it was cancelled meanwhile. */
    fun sleep(ms: Long) = !end.await(ms, TimeUnit.MILLISECONDS)
}

open class PlayActivity : Activity(), SurfaceHolder.Callback {
    private val main = Handler(Looper.getMainLooper())
    private lateinit var steps: StepsView
    private lateinit var picture: SurfaceView
    private lateinit var controls: TouchControls
    private lateinit var badge: LineBadge
    private lateinit var panel: LinePanel
    private lateinit var meter: TextView
    private var attempt = Attempt().apply { cancel() }
    private var playing = false  // there's a picture
    private var player = 0L  // set by the worker, under the lock
    private val lock = Any()
    @Volatile private var far: Psn.Call? = null  // while the console isn't at home
    @Volatile private var retries = 0

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        speak()
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        picture = SurfaceView(this)
        picture.holder.addCallback(this)
        // Captured, the touchpad only tells the view that has the focus. A touch on the screen takes
        // it from any view that isn't focusable in touch mode, and then nobody hears of the fingers.
        picture.isFocusable = true
        picture.isFocusableInTouchMode = true
        picture.defaultFocusHighlightEnabled = false  // it would lie over the game like a white veil
        picture.setOnCapturedPointerListener { _, e -> onTouchpad(e) }
        controls = TouchControls(this, { showControls(false) }, { showPanel() }) { touched = it; send() }
        // A TV has no use for them, nor has a phone with a controller.
        showControls(!hasController())
        getSystemService(InputManager::class.java).registerInputDeviceListener(devices, main)
        badge = LineBadge(this)
        panel = LinePanel(this, saved.getBoolean("meter", false), ::change, { on ->
            saved.edit().putBoolean("meter", on).apply()
            meter.visibility = if (on) View.VISIBLE else View.GONE
            measure()
        }, ::finish) {
            synchronized(lock) { if (player != 0L) Native.rest(player) }
            finish()
        }
        panel.onGone = {
            releaseAll()  // what was held on the panel isn't for the game
            picture.requestFocus()
            picture.requestPointerCapture()
        }
        meter = Look.text(this, "", 11f, Color.argb(210, 255, 255, 255)).apply {
            setShadowLayer(3f, 0f, 0f, Color.BLACK)  // to be read on a bright picture, too
            visibility = if (saved.getBoolean("meter", false)) View.VISIBLE else View.GONE
        }
        steps = StepsView(this, { retries = 0; start() }, ::finish)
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
            // What had it may be gone, like the steps when the picture comes.
            viewTreeObserver.addOnGlobalFocusChangeListener { _, now -> if (now == null) picture.post { focusPicture() } }
        })
        picture.requestFocus()
    }

    private fun focusPicture() {
        if (currentFocus == null && !isFinishing) picture.requestFocus()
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
            View.SYSTEM_UI_FLAG_FULLSCREEN or View.SYSTEM_UI_FLAG_HIDE_NAVIGATION or View.SYSTEM_UI_FLAG_LAYOUT_STABLE or
            View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN or View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
        else releaseAll()
        if (focused) {
            focusPicture()
            picture.requestPointerCapture()
        }
    }

    /**
     * To save power, Wi-Fi sleeps between looking for what has come in. That made some pictures
     * a tenth of a second late and more, so it's kept awake for as long as there's a game.
     */
    private val awake: WifiManager.WifiLock? by lazy {
        @Suppress("DEPRECATION")  // what replaced it begins with Android 10
        // A TV that only knows cables has no such service.
        (applicationContext.getSystemService(WifiManager::class.java) as WifiManager?)?.createWifiLock(
            if (Build.VERSION.SDK_INT >= 29) WifiManager.WIFI_MODE_FULL_LOW_LATENCY else WifiManager.WIFI_MODE_FULL_HIGH_PERF,
            "open-remoteplay")?.apply { setReferenceCounted(false) }
    }

    private var surface = false

    override fun surfaceCreated(holder: SurfaceHolder) {
        surface = true
        awake?.acquire()
        retries = 0
        start()
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) = Unit

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        surface = false
        attempt.cancel()
        still()
        // The decoder must be off the surface before this returns. The goodbye can take seconds, which the screen can't wait.
        synchronized(lock) { if (player != 0L) Native.letGo(player) }
        worker.execute(::disconnect)
        awake?.release()
    }

    override fun onDestroy() {
        super.onDestroy()
        attempt.cancel()
        main.removeCallbacksAndMessages(null)
        getSystemService(InputManager::class.java).unregisterInputDeviceListener(devices)
    }

    /** Only while [a] is what's going on. */
    protected fun show(a: Attempt, change: StepsView.() -> Unit) = main.post { if (!a.over) steps.change() }

    protected fun fail(a: Attempt, why: String) {
        main.post {
            if (a.over) return@post
            a.cancel()
            still()
            panel.hide()
            badge.hide()
            steps.fail(why, hasController())
            // The console is told at once, so that it's free for the next try.
            worker.execute(::disconnect)
        }
    }

    /** Nothing goes to the game any more, and nothing is asked about it. */
    private fun still() {
        releaseAll()
        playing = false
        main.removeCallbacks(watch)
        main.removeCallbacks(louder)
    }

    /**
     * Connects, or connects anew. [quietly] leaves the last picture where it is meanwhile. The old
     * connection ends first, whatever it was doing; [after] gives the console time to notice.
     */
    private fun start(quietly: Boolean = false, after: Long = 0) {
        attempt.cancel()
        still()
        if (!surface) return
        val a = Attempt()
        attempt = a
        steps.quiet = quietly
        if (!quietly) {
            panel.hide()
            badge.hide()
        }
        steps.begin(getString(if (retries > 0) R.string.reconnecting else R.string.connecting),
            listOf(R.string.step_find, R.string.step_connect, R.string.step_picture).map(::getString))
        if (quietly) main.postDelayed(louder, 12000)
        worker.execute {
            disconnect()
            if (a.sleep(after)) reach(a)
        }
    }

    private val louder = Runnable {
        badge.hide()
        steps.loud()
    }

    protected open fun reach(a: Attempt) {
        // On its way from one network to another, a phone has none for a moment.
        val network = getSystemService(ConnectivityManager::class.java)
        for (i in 1..if (retries > 0) 40 else 6) if (network.activeNetwork != null || !a.sleep(500)) break
        val key = saved.getString("key", "")!!
        val id = saved.getString("id", "")
        var address = saved.getString("address", "")!!
        var woken = false
        var missed = 0
        val end = System.nanoTime() + 60_000_000_000L
        // On a mobile network alone there's no use in looking around at home.
        var home = canBeAtHome()
        while (!a.over && home) {
            val c = Native.search(address, 2000).map(::Found).firstOrNull { it.id == id }
                ?: Native.search("", 2000).map(::Found).firstOrNull { it.id == id }
            if (c != null && c.address != address) {
                address = c.address
                saved.edit().putString("address", address).apply()
            }
            if (c?.awake == true) break
            // It was there a moment ago, when this isn't the first try.
            if (c == null && !woken && ++missed >= (if (retries > 0) 3 else 1) || System.nanoTime() > end) {
                home = false
                break
            }
            if (c != null) {
                show(a) { go(0, getString(R.string.step_wake)) }
                Native.wake(address, key)
                woken = true
            }
            if (!a.sleep(1000)) return
        }
        if (a.over) return
        if (!home && !saved.contains("refresh")) return fail(a, getString(if (woken) R.string.not_woken else R.string.not_found))
        if (home && woken && !a.sleep(2000)) return
        val paths = if (home) null else try {
            callFromAfar(a)
        } catch (e: Exception) {
            // Its text stays out of the log: it may quote what PSN sent.
            Log.i("RemotePlay", "PSN: ${e.javaClass.simpleName}")
            return fail(a, e.words(this))
        }
        far = paths
        if (a.over) return disconnect()
        if (home) show(a) { go(1) }
        began = bitRate()
        val started = Native.start(picture.holder.surface, address, key, saved.getString("session", "")!!,
            bitRate(), thrifty(), saved.getInt("enough", 0), hardwareDecoder(), { what, detail -> onEvent(a, what, detail) }, paths)
        if (started == 0L) return fail(a, getString(R.string.not_started))
        synchronized(lock) { player = started }
        // Cancelled in between, nobody else knows of it yet.
        if (a.over) disconnect()
    }

    protected fun showWayFromAfar(a: Attempt) = show(a) {
        instead(getString(R.string.connecting_away), getString(R.string.step_not_home), AWAY.map(::getString))
    }

    /** The console isn't here: PSN introduces us to it, and then the two talk directly. */
    private fun callFromAfar(a: Attempt): Psn.Call {
        showWayFromAfar(a)
        val (token, refresh) = try {
            Account.renew(saved.getString("refresh", "")!!)
        } catch (_: Account.Expired) {
            // Without it, the first screen offers to sign in again.
            saved.edit().remove("refresh").apply()
            throw Trouble(R.string.psn_sign_in_again)
        }
        if (refresh != saved.getString("refresh", "")) saved.edit().putString("refresh", refresh).apply()
        if (a.over) throw IOException("cancelled")
        val name = saved.getString("name", "")
        // Each as "number name".
        val known = saved.getString("consoles", "")!!.lines().filter { ' ' in it }.map { it.substringAfter(' ') to it.substringBefore(' ') }
            .ifEmpty { Psn.consoles(token) }
        val console = known.firstOrNull { it.first == name } ?: known.singleOrNull()
            ?: throw Trouble(R.string.psn_unknown_console)
        // The last call has to be over: the console takes one at a time.
        goodbye?.join(3000)
        if (a.over) throw IOException("cancelled")
        return Psn.Call(this, token, console.second) { step -> show(a) { go(1 + step.ordinal) } }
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
        val chosen = saved.getInt("kbps", 15000)
        if (chosen == qualities.last().kbps && line[5] != 0 && line[5] != saved.getInt("reach", MOST)) {
            saved.edit().putInt("reach", line[5]).apply()
            Log.i("RemotePlay", "next time from ${line[5]} kbit/s")
        }
        if (chosen != qualities[0].kbps || line[3] == 0) return
        val new = line[3]
        if (new != saved.getInt("enough", 0)) saved.edit().putInt("enough", new).apply()
        val at = System.nanoTime()
        if (line[4] == 0 || at - renewed < 120_000_000_000L) return
        renewed = at
        Log.i("RemotePlay", "too little data for this scene; starting again from $new")
        badge.translationY = belowTouchpad()
        badge.hold(away(), getString(R.string.adjusting_quality))
        start(quietly = true)
    }
    private var renewed = 0L

    /** A mobile network rarely holds more, and slowing down takes the console a few seconds. */
    private fun bitRate(): Int {
        val chosen = saved.getInt("kbps", 15000)
        val wanted = when {
            chosen != qualities.last().kbps -> chosen
            far != null -> 30000  // the internet isn't for bursts like that
            else -> saved.getInt("reach", MOST)  // the most at first, then what the line has taken
        }
        return if (getSystemService(ConnectivityManager::class.java).isActiveNetworkMetered) min(wanted, 8000) else wanted
    }

    private fun disconnect() {
        val old = synchronized(lock) {
            player.also {
                if (it != 0L) Native.letGo(it)  // under the lock, so that nobody takes the surface for free too early
                player = 0L
            }
        }
        if (old != 0L) Native.stop(old)
        // Its goodbye goes over the network, which the next try needn't wait for at home.
        far?.let { call -> goodbye = thread(name = "psn-goodbye") { call.close() } }
        far = null
    }

    /** Called on the session's own thread, which [disconnect] waits for. */
    protected fun onEvent(a: Attempt, what: Int, detail: String) {
        if (what == Native.RUMBLE) return rumble(detail.toInt())
        main.post {
            if (a.over) return@post
            when {
                what == Native.PLAYING -> {
                    main.removeCallbacks(louder)
                    steps.finish()
                    retries = 0
                    playing = true
                    send()
                    showLine()
                    watchLine()
                    measure()
                }
                what == Native.CONNECTED -> steps.go(if (far == null) 2 else 5)
                // Just after the last connection the console still takes us for in use.
                what == Native.RETRY && retries++ < 12 -> start(quietly = steps.quiet, after = 2500)
                else -> fail(a, far?.trouble?.words(this) ?: detail)
            }
        }
    }

    // --- How it's connected --------------------------------------------------

    protected open fun line(): IntArray? = synchronized(lock) { if (player == 0L) null else Native.line(player) }

    /** Only for a moment, and when there's something to say: a game needs its whole picture. */
    private fun showLine() {
        val line = line() ?: return
        // In the middle at the top, or below the touchpad while that's drawn there.
        if (panel.visibility == View.VISIBLE) return
        badge.translationY = belowTouchpad()
        badge.show(away(), narrow(line))
    }

    protected open fun away(): Boolean {
        if (far != null) return true
        val manager = getSystemService(ConnectivityManager::class.java)
        val now = manager.getNetworkCapabilities(manager.activeNetwork) ?: return false
        // An ad blocker is a VPN as well, so that alone says nothing.
        return !now.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && !now.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)
    }

    /** The console has come down to less than half of what it was allowed. */
    private fun narrow(line: IntArray) = thrifty() == 0 && line[1] in 1 until min(bitRate(), 30000) / 2

    private var began = 0  // the bit rate this session was started with, which it can't go beyond
    private var before = 0  // kilobytes in this session, when last looked at
    private var beforeAt = 0L
    private var earlier = 0  // kilobytes in the sessions before this one, as when the quality was changed
    private var latest = 0  // and in this one
    private var measuring = false

    /** [grab] when a controller or a remote control asks for it, which then moves on it instead of playing. */
    private fun showPanel(grab: Boolean = false) {
        if (!playing) return
        badge.hide()
        if (grab) releaseAll()
        panel.translationY = belowTouchpad()
        panel.show(saved.getInt("kbps", 15000), grab)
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
            val line = line()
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
            if (now >= 0) meter.text = getString(R.string.line_state, LinePanel.speed(now), LinePanel.amount(total))
            main.postDelayed(this, 1000)
        }
    }

    /** Less mostly goes on without a break. For more the console has to be asked anew, which takes a moment. */
    private fun change(q: Quality) {
        val old = saved.getInt("kbps", 15000)
        if (q.kbps == old) return
        val held = bitRate()
        saved.edit().putInt("kbps", q.kbps).apply()
        panel.mark(q.kbps)
        // On a mobile network both can come to the same.
        if (bitRate() == held) return
        // The least needs fewer pictures and smaller packets as well, which only a new start brings.
        // As they are they'd never fit, and hardly any would arrive.
        if (q.kbps < old && q !== qualities[0]) {
            synchronized(lock) { if (player != 0L) Native.limit(player, bitRate()) }
        } else {
            panel.hide()
            badge.translationY = belowTouchpad()
            badge.hold(away(), getString(R.string.changing_quality))
            retries = 0
            start(quietly = true)
        }
    }

    private var wasNarrow = false
    private val watch = object : Runnable {
        override fun run() {
            val line = line() ?: return
            val now = narrow(line)
            if (now != wasNarrow) showLine()
            wasNarrow = now
            total(line)
            main.postDelayed(this, 2000)
            learn(line)  // last: a new start takes this off again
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
        // What's pressed before there's a picture would all be played back once there is.
        if (playing && player != 0L) Native.setPad(player, both.buttons or hat, both.l2, both.r2, both.sticks, both.fingers)
    }

    /** With a controller in hand, the buttons on the screen only get in the way. */
    private fun useController(device: InputDevice?) {
        controller = device
        showControls(false)
    }

    private fun showControls(wanted: Boolean) {
        val show = wanted && hasTouch()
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

    /** Without a finger to touch the screen with, the panel and the steps are for the controller, too. */
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val button = BUTTONS[event.keyCode]
        val byController = isController(event.source) || event.device?.sources?.let(::isController) == true
        val up = event.action == KeyEvent.ACTION_UP
        if (event.keyCode == KeyEvent.KEYCODE_BACK ||
            event.keyCode == KeyEvent.KEYCODE_BUTTON_B && (panel.grabbed || steps.failed || steps.connecting)) {
            if (up && !event.isCanceled) if (panel.grabbed) panel.hide() else finish()
            return true
        }
        if (panel.grabbed) panel.stay()
        if (steps.failed && currentFocus === picture) steps.takeFocus()
        if (panel.grabbed || steps.failed) return choose(event) || super.dispatchKeyEvent(event)
        if (button == null || !byController) {
            if (!byController && event.keyCode in OPENS_PANEL && playing) {
                if (up) showPanel(grab = true)
                return true
            }
            return super.dispatchKeyEvent(event)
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
        if (playing && held.buttons and PANEL == PANEL) {
            showPanel(grab = true)
            return true
        }
        send()
        if (held.buttons and LEAVE == LEAVE) finish()
        return true
    }

    private fun hasTrigger(d: InputDevice) =
        d.getMotionRange(MotionEvent.AXIS_LTRIGGER) != null || d.getMotionRange(MotionEvent.AXIS_BRAKE) != null

    override fun dispatchGenericMotionEvent(e: MotionEvent): Boolean {
        if (steps.failed || panel.grabbed || e.source and InputDevice.SOURCE_JOYSTICK != InputDevice.SOURCE_JOYSTICK || e.action != MotionEvent.ACTION_MOVE)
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

    companion object {
        fun hasController() =
            InputDevice.getDeviceIds().any { id -> InputDevice.getDevice(id)?.let { isController(it.sources) } == true }

        private fun isController(source: Int) =
            source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
                source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK

        private const val L2 = -1
        private const val R2 = -2
        private const val MOST = 240000  // as in core/src/reach.h
        private const val LEAVE = Pad.L1 or Pad.R1 or Pad.OPTIONS
        private const val PANEL = Pad.L1 or Pad.R1 or Pad.CREATE
        /** On a remote control, which has nothing to do in a game. */
        private val OPENS_PANEL = setOf(KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_MENU)
        private val AWAY = listOf(R.string.step_sign_in, R.string.step_call, R.string.step_control_path, R.string.step_stream_path, R.string.step_picture)
        /**
         * Everything slow happens here, one thing after another. There's one for all: opened again right
         * away, the game has to wait for the last connection to end.
         */
        private val worker: ExecutorService = Executors.newSingleThreadExecutor()
        @Volatile private var goodbye: Thread? = null
        private val AXES = intArrayOf(MotionEvent.AXIS_X, MotionEvent.AXIS_Y, MotionEvent.AXIS_Z, MotionEvent.AXIS_RZ)
        private val BUTTONS = mapOf(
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
