package org.helloidea.openremoteplay

import android.app.Activity
import android.app.PendingIntent
import android.content.ActivityNotFoundException
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.content.res.Configuration
import android.net.ConnectivityManager
import android.net.Network
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.os.PersistableBundle
import android.text.Editable
import android.text.InputFilter
import android.text.InputType
import android.text.TextWatcher
import android.util.Base64
import android.util.TypedValue
import android.view.Gravity
import android.view.KeyEvent
import android.view.View
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import java.security.SecureRandom
import java.util.UUID
import kotlin.concurrent.thread
import kotlin.math.min
import org.helloidea.openremoteplay.Look.dp

val Context.saved: SharedPreferences get() = getSharedPreferences("console", Context.MODE_PRIVATE)

/** What a picture may cost, and how that's put. */
class Quality(val kbps: Int, val name: Int, val detail: Int)

val qualities = listOf(
    Quality(2000, R.string.quality_least, R.string.quality_least_detail),
    Quality(8000, R.string.quality_saver, R.string.quality_saver_detail),
    Quality(15000, R.string.quality_standard, R.string.quality_standard_detail),
    // Seldom near that much. But the console sends each picture at the rate it may use, so it is here sooner.
    Quality(100000, R.string.quality_high, R.string.quality_high_detail),
)

open class MainActivity : Activity() {
    protected open fun signInPage() = Account.signInPage(device())

    private lateinit var page: LinearLayout
    private lateinit var status: TextView
    private enum class At { HOME, SIGN_IN, PICK, PIN, NUMBER }
    private var at = At.HOME
    private var message = ""
    private var working: Any? = null  // the job whose answer is awaited
    private var signing: String? = null  // known only to the browser's button, while signing in
    private var thenRegister = true  // or it's only for playing away
    private var found = emptyList<Found>()
    private var chosen: Found? = null
    private var typed = ""  // so far, on this page
    private var shown = false
    private var visit = 0  // so that an answer from before doesn't change a newer page

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        if (saved.getInt("kbps", 0) == 30000) saved.edit().putInt("kbps", 100000).apply()  // what "High" used to be
        speak()
        // The browser needs so much room that this may have been closed meanwhile.
        state?.getString("signing")?.let {
            signing = it
            thenRegister = state.getBoolean("thenRegister")
            at = At.SIGN_IN
        }
        page = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            setPadding(dp(24), dp(20), dp(24), dp(20))
        }
        window.setBackgroundDrawable(Look.Backdrop())
        setContentView(ScrollView(this).apply {
            isFillViewport = true
            fitsSystemWindows = true
            isVerticalScrollBarEnabled = false
            addView(page)
        })
    }

    override fun onSaveInstanceState(state: Bundle) {
        super.onSaveInstanceState(state)
        if (at == At.SIGN_IN) signing?.let { state.putString("signing", it) }
        state.putBoolean("thenRegister", thenRegister)
    }

    // The browser's button was pressed.
    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
    }

    override fun onConfigurationChanged(new: Configuration) {
        super.onConfigurationChanged(new)
        render()
    }

    /** Without a sign from the browser, the address may have been copied. Only looked at while signing in. */
    override fun onWindowFocusChanged(focused: Boolean) {
        super.onWindowFocusChanged(focused)
        if (focused && at == At.SIGN_IN && signing != null && working == null) copied()?.takeIf(Account::isAfterSigningIn)?.let(::signedIn)
    }

    // What was found on one network says nothing on another.
    private val network = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) = again(network)
        override fun onLost(network: Network) = again(null)
        private fun again(network: Network?) = runOnUiThread {
            if (network == known) return@runOnUiThread
            known = network
            power?.let { if (shown) { ++visit; look(it) } }
        }
    }
    private var known: Network? = null
    private var power: TextView? = null  // on the page now

    override fun onPause() {
        super.onPause()
        shown = false
        getSystemService(ConnectivityManager::class.java).unregisterNetworkCallback(network)
        if (at == At.NUMBER) at = At.HOME
        if (working == null) message = ""
    }

    override fun onResume() {
        super.onResume()
        shown = true
        val manager = getSystemService(ConnectivityManager::class.java)
        known = manager.activeNetwork
        manager.registerDefaultNetworkCallback(network)
        render()
        val address = intent.dataString
        if (address != null && signing != null && intent.getStringExtra("signing") == signing) {
            setIntent(Intent(this, javaClass))
            if (Account.isAfterSigningIn(address)) signedIn(address) else say(getString(R.string.not_that_page))
        }
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        if (at != At.HOME) go(At.HOME)
        else @Suppress("DEPRECATION") super.onBackPressed()
    }

    override fun dispatchKeyEvent(event: KeyEvent) = choose(event) || super.dispatchKeyEvent(event)

    /** What the last page was waiting for no longer matters. */
    private fun go(to: At, message: String = "") {
        working = null
        at = to
        if (to == At.HOME) signing = null
        this.message = message
        typed = ""
        getSystemService(InputMethodManager::class.java).hideSoftInputFromWindow(page.windowToken, 0)
        render()
    }

    private fun say(words: String) {
        message = words
        status.text = words
        status.visibility = if (words.isEmpty() && at != At.HOME) View.GONE else View.VISIBLE
    }

    private fun render() {
        ++visit
        power = null
        page.removeAllViews()
        val wide = resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        val card = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            background = Look.card(this@MainActivity)
            setPadding(dp(28), dp(26), dp(28), dp(26))
            // The rings and the growing of what a remote control is on need room.
            clipChildren = false
            clipToPadding = false
        }
        page.clipChildren = false
        val screen = (resources.configuration.screenWidthDp * resources.displayMetrics.density).toInt()
        page.addView(card, LinearLayout.LayoutParams(min(dp(if (!wide) 420 else if (at == At.HOME) 760 else 600), screen - dp(48)), -2))
        status = Look.text(this, message, 15f, Look.soft).apply {
            gravity = Gravity.CENTER
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
        }
        when (at) {
            At.SIGN_IN -> signIn(card)
            At.PICK -> pick(card)
            At.PIN -> pin(card)
            At.NUMBER -> number(card)
            At.HOME -> if (saved.contains("session")) {
                val left = column()
                console(left)
                val right = column()
                quality(right)
                card.orientation = if (wide) LinearLayout.HORIZONTAL else LinearLayout.VERTICAL
                if (wide) {
                    card.addView(left, LinearLayout.LayoutParams(0, -2, 1f))
                    card.addView(right, LinearLayout.LayoutParams(0, -2, 1f).apply { marginStart = dp(32) })
                } else {
                    card.addView(left, LinearLayout.LayoutParams(-1, -2))
                    card.addView(right, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(26) })
                }
            } else welcome(card)
        }
        // On the other pages it's in the card, near what it's about.
        if (status.parent == null) page.addView(status, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(18) })
        say(message)
    }

    // --- Parts of the pages ----------------------------------------------------

    private fun LinearLayout.heading(words: String, size: Float = 24f) = addView(Look.text(context, words, size, bold = true))
    private fun LinearLayout.note(words: String, size: Float = 15f, gap: Int = 10) =
        Look.text(context, words, size, Look.soft).also { v ->
            v.setLineSpacing(0f, 1.2f)
            addView(v, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(gap) })
        }
    private fun LinearLayout.primary(words: String, gap: Int = 18, action: () -> Unit) =
        Look.button(context, words, 18f, Look.primary(context), action = action).also { v ->
            addView(v, LinearLayout.LayoutParams(-1, dp(56)).apply { topMargin = dp(gap) })
        }
    private fun LinearLayout.quiet(words: String, gap: Int = 0, colour: Int = Look.ink, action: () -> Unit) =
        Look.button(context, words, 14f, Look.quiet(context), action = action).also { v ->
            v.setTextColor(colour)
            addView(v, LinearLayout.LayoutParams(-1, dp(44)).apply { topMargin = dp(gap) })
        }
    private fun LinearLayout.news() = addView(status, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(12) })
    private fun LinearLayout.field(hint: String, type: Int, done: () -> Unit) = Look.field(context, hint, type).also { v ->
        v.setText(typed)
        v.maxLines = 1
        v.imeOptions = EditorInfo.IME_ACTION_DONE
        v.setOnEditorActionListener { _, action, key ->
            val enter = key?.action == KeyEvent.ACTION_DOWN && key.repeatCount == 0  // on a real keyboard
            if (action == EditorInfo.IME_ACTION_DONE || enter) done()
            true
        }
        v.addTextChangedListener(object : TextWatcher {
            override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) = Unit
            override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) = Unit
            override fun afterTextChanged(s: Editable?) { typed = s.toString() }
        })
        addView(v, LinearLayout.LayoutParams(-1, dp(52)).apply { topMargin = dp(16) })
    }

    private fun column() = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        clipChildren = false
    }

    private fun console(to: LinearLayout) {
        to.addView(Look.text(this, saved.getString("name", null)?.ifEmpty { null } ?: "PS5", 30f, bold = true))
        val state = Look.text(this, "", 15f, Look.soft).apply { compoundDrawablePadding = dp(8) }
        to.addView(state, LinearLayout.LayoutParams(-2, -2).apply { topMargin = dp(6) })
        val play = Look.button(this, getString(R.string.play), 19f, Look.primary(this), shrink = false) { startActivity(Intent(this, PlayActivity::class.java)) }.apply {
            // Together in the middle: the icon belongs to the word.
            gravity = Gravity.CENTER_VERTICAL
            setCompoundDrawablesRelativeWithIntrinsicBounds(Look.Play(dp(18)), null, null, null)
            compoundDrawablePadding = dp(10)
            contentDescription = getString(R.string.play_console, saved.getString("name", "PS5"))
            addOnLayoutChangeListener { v, l, _, r, _, _, _, _, _ ->
                val inside = paint.measureText(getString(R.string.play)) + dp(28)
                val side = ((r - l - inside) / 2).toInt()
                if (v.paddingStart != side) v.post { v.setPaddingRelative(side, 0, 0, 0) }
            }
        }
        to.addView(play, LinearLayout.LayoutParams(-1, dp(60)).apply { topMargin = dp(22) })
        play.requestFocus()
        power = state
        look(state)
    }

    /** Asks around whether the console is on, without waking it. */
    private fun look(state: TextView, again: Boolean = false) {
        fun say(colour: Int, words: String) {
            state.text = words
            state.setCompoundDrawablesRelativeWithIntrinsicBounds(Look.Dot(dp(9), colour), null, null, null)
        }
        if (!again) say(Look.missing, getString(R.string.state_looking))
        val now = visit
        val id = saved.getString("id", "")
        val address = saved.getString("address", "")!!
        thread {
            val found = Native.search(address, 1500).map(::Found).firstOrNull { it.id == id }
                ?: Native.search("", 2000).map(::Found).firstOrNull { it.id == id }
            runOnUiThread {
                if (isDestroyed || now != visit) return@runOnUiThread
                when {
                    found == null && saved.contains("refresh") -> say(Look.missing, getString(R.string.state_away))
                    found == null -> say(Look.missing, getString(R.string.state_missing))
                    found.awake -> say(Look.good, getString(R.string.state_on))
                    else -> say(Look.asleep, getString(R.string.state_resting))
                }
                state.postDelayed({ if (now == visit && shown) look(state, again = true) }, 8000)
            }
        }
    }

    private fun quality(to: LinearLayout) {
        to.addView(Look.text(this, getString(R.string.quality), 15f, Look.soft))
        val track = LinearLayout(this).apply {
            background = Look.track(this@MainActivity)
            isBaselineAligned = false  // a word that had to shrink would pull its button down
            setPadding(dp(3), dp(3), dp(3), dp(3))
            clipChildren = false
        }
        val detail = Look.text(this, "", 13f, Look.soft)
        val buttons = ArrayList<TextView>()
        fun mark() {
            val now = qualities.firstOrNull { it.kbps == saved.getInt("kbps", 15000) } ?: qualities[2]
            detail.setText(now.detail)
            qualities.forEachIndexed { i, q ->
                buttons[i].background = Look.segment(this, q === now)
                buttons[i].setTextColor(if (q === now) Look.ink else Look.soft)
                buttons[i].isSelected = q === now
            }
        }
        for (q in qualities) {
            val b = Look.button(this, getString(q.name), 15f, Look.segment(this, false)) {
                saved.edit().putInt("kbps", q.kbps).apply()
                mark()
            }
            buttons += b
            track.addView(b, LinearLayout.LayoutParams(0, dp(44), 1f))
        }
        to.addView(track, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(10) })
        to.addView(detail, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(10) })
        if (!saved.contains("refresh")) to.quiet(getString(R.string.play_away), 10) { askAccount(register = false) }
        to.quiet(getString(R.string.set_up_again), if (saved.contains("refresh")) 14 else 0, Look.soft, ::begin)
        if (saved.contains("account")) to.quiet(getString(R.string.account_number), 0, Look.soft) { go(At.NUMBER) }
        if (!hasTouch() || PlayActivity.hasController()) to.note(getString(R.string.controller_hint), 13f, 8)
        mark()
    }

    private fun welcome(to: LinearLayout) {
        to.heading(getString(R.string.welcome), 28f)
        to.note(getString(R.string.welcome_detail))
        to.primary(getString(R.string.set_up), 24, ::begin).requestFocus()
    }

    // --- Setting up --------------------------------------------------------------

    private fun begin() = if (saved.contains("account")) findConsoles() else askAccount(register = true)

    /** One at a time: pressed twice, it isn't done twice. */
    private fun <T> work(message: Int, job: () -> T, done: (T) -> Unit) {
        if (working != null) return
        val me = Any()
        working = me
        say(getString(message))
        thread {
            val result = runCatching(job)
            runOnUiThread {
                if (isDestroyed || working !== me) return@runOnUiThread
                working = null
                result.onSuccess { say(""); done(it) }.onFailure { say(it.words(this)) }
            }
        }
    }

    /** This device's number at PSN: made once, and the same from then on. */
    private fun device() = saved.getString("device", null) ?: ("0000000700410080" +
        ByteArray(16).also { SecureRandom().nextBytes(it) }.joinToString("") { "%02x".format(it) })
        .also { saved.edit().putString("device", it).apply() }

    private fun askAccount(register: Boolean) {
        thenRegister = register
        go(At.SIGN_IN)
    }

    private fun signIn(to: LinearLayout) {
        to.heading(getString(R.string.sign_in_title))
        to.note(getString(R.string.sign_in_steps))
        val open = to.primary(getString(R.string.sign_in_open)) {
            val mark = signing ?: UUID.randomUUID().toString().also { signing = it }
            if (!openTab(signInPage(), mark)) say(getString(R.string.no_browser))
        }
        to.news()
        to.note(getString(R.string.sign_in_privacy), 13f, 12)
        val go = {
            val text = typed.ifBlank { copied() ?: "" }
            val number = Account.number(text)
            when {
                Account.isAfterSigningIn(text) -> signedIn(text)
                // It's all that registering needs. Playing away needs the key as well.
                number != null && thenRegister -> {
                    keep(number, null, emptyList())
                    findConsoles()
                }
                else -> say(getString(if (text.isBlank()) R.string.nothing_to_paste else R.string.not_that_page))
            }
        }
        to.field(getString(R.string.sign_in_field), InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI, go)
        if (thenRegister && !hasTouch()) to.note(getString(R.string.sign_in_number), 13f, 8)
        // Side by side: with one more line this wouldn't fit on a TV.
        val row = LinearLayout(this).apply { clipChildren = false }
        row.addView(Look.button(this, getString(R.string.cancel), 14f, Look.quiet(this)) { go(At.HOME) }.apply { setTextColor(Look.soft) },
            LinearLayout.LayoutParams(0, dp(44), 1f))
        row.addView(Look.button(this, getString(R.string.go_on), 14f, Look.quiet(this), action = go), LinearLayout.LayoutParams(0, dp(44), 1f))
        to.addView(row, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(8) })
        open.requestFocus()
    }

    /** In a tab of the browser over this app, with a button that hands the address of the page over. */
    private fun openTab(address: Uri, mark: String): Boolean {
        val back = PendingIntent.getActivity(this, 0, Intent(this, javaClass).putExtra("signing", mark)
            .addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_SINGLE_TOP),
            // The browser fills in the address.
            PendingIntent.FLAG_UPDATE_CURRENT or if (Build.VERSION.SDK_INT >= 31) PendingIntent.FLAG_MUTABLE else 0)
        val name = getString(R.string.sign_in_done)
        val tab = "android.support.customtabs"
        val extras = Bundle().apply {
            putBinder("$tab.extra.SESSION", null)  // makes it such a tab; browsers that don't know them open a usual one
            putBundle("$tab.extra.ACTION_BUTTON_BUNDLE", Bundle().apply {
                putInt("$tab.customaction.ID", 0)
                putParcelable("$tab.customaction.ICON", Look.check(this@MainActivity))
                putString("$tab.customaction.DESCRIPTION", name)
                putParcelable("$tab.customaction.PENDING_INTENT", back)
            })
            putBoolean("$tab.extra.TINT_ACTION_BUTTON", true)
            putParcelableArrayList("$tab.extra.MENU_ITEMS", arrayListOf(Bundle().apply {
                putString("$tab.customaction.MENU_ITEM_TITLE", name)
                putParcelable("$tab.customaction.PENDING_INTENT", back)
            }))
        }
        return try {
            startActivity(Intent(Intent.ACTION_VIEW, address).putExtras(extras))
            true
        } catch (_: ActivityNotFoundException) {
            false
        }
    }

    private fun copied(): String? = try {
        getSystemService(ClipboardManager::class.java).primaryClip?.takeIf { it.itemCount > 0 }?.getItemAt(0)?.text?.toString()
    } catch (_: SecurityException) {
        null
    }

    private fun signedIn(address: String) {
        // What's in it works only once, and is nobody else's business.
        if (copied()?.let(Account::isAfterSigningIn) == true) getSystemService(ClipboardManager::class.java).let {
            if (Build.VERSION.SDK_INT >= 28) it.clearPrimaryClip() else it.setPrimaryClip(ClipData.newPlainText("", ""))
        }
        work(R.string.checking, {
            Account.find(address).let { it to runCatching { Psn.consoles(it.token) }.getOrDefault(emptyList()) }
        }) { (who, consoles) ->
            keep(who.id, who.refresh, consoles)
            if (thenRegister) findConsoles() else go(At.HOME, getString(R.string.can_play_away))
        }
    }

    private fun keep(account: ByteArray, refresh: String?, consoles: List<Pair<String, String>>) {
        saved.edit().putString("account", Base64.encodeToString(account, Base64.NO_WRAP)).apply {
            if (refresh == null) remove("refresh") else putString("refresh", refresh)
        }.putString("consoles", consoles.joinToString("\n") { "${it.second} ${it.first}" }).apply()
    }

    private fun findConsoles() {
        signing = null
        found = emptyList()
        go(At.PICK)
        work(R.string.searching, { Native.search("", 3000).map(::Found) }) {
            found = it
            if (it.size == 1) return@work choose(it[0])
            if (it.isEmpty()) message = getString(R.string.none_found)
            render()
        }
    }

    private fun pick(to: LinearLayout) {
        to.heading(getString(R.string.pick_title))
        to.news()
        found.forEachIndexed { i, c ->
            val state = getString(if (c.awake) R.string.state_on else R.string.state_resting_short)
            val b = to.primary(getString(R.string.console_and_state, c.name, state), 12) { choose(c) }
            if (i == 0) b.requestFocus()
        }
        to.quiet(getString(R.string.search_again), 12) { if (working == null) findConsoles() }.also { if (found.isEmpty()) it.requestFocus() }
        to.quiet(getString(R.string.another_account), 0, Look.soft) { askAccount(register = true) }
        to.quiet(getString(R.string.cancel), 0, Look.soft) { go(At.HOME) }
    }

    private fun choose(console: Found) {
        chosen = console
        go(At.PIN)
    }

    private fun pin(to: LinearLayout) {
        val console = chosen ?: return
        val register = {
            val account = Base64.decode(saved.getString("account", ""), Base64.NO_WRAP)
            val pin = typed
            work(R.string.registering, { Native.register(console.address, account, pin) }) { registered(console, it) }
        }
        to.heading(getString(R.string.pin_title))
        to.note(getString(R.string.pin_detail, console.name))
        val field = to.field(getString(R.string.pin_field), InputType.TYPE_CLASS_NUMBER, register)
        field.filters = arrayOf(InputFilter.LengthFilter(8))
        field.textSize = 22f
        field.gravity = Gravity.CENTER
        to.news()
        to.primary(getString(R.string.pin_go), 14, register)
        to.quiet(getString(R.string.another_account), 8, Look.soft) { askAccount(register = true) }
        to.quiet(getString(R.string.cancel), 0, Look.soft) { go(At.HOME) }
        field.requestFocus()
    }

    private fun registered(console: Found, reply: String) {
        val parts = reply.split("\n")
        if (parts[0] != "ok") return say(reply)
        saved.edit().putString("address", console.address).putString("name", console.name).putString("id", console.id)
            .putString("key", parts[1]).putString("session", parts[2]).apply()
        go(At.HOME, getString(R.string.registered, console.name))
    }

    /** Only after asking for it, and gone again as soon as something else is on the screen. */
    private fun number(to: LinearLayout) {
        val account = Base64.decode(saved.getString("account", ""), Base64.NO_WRAP)
        if (account.size != 8) return
        val number = Account.written(account)
        to.heading(getString(R.string.account_number))
        to.note(getString(R.string.account_number_detail))
        to.addView(Look.text(this, number, 22f, bold = true).apply {
            gravity = Gravity.CENTER
            maxLines = 1
            setAutoSizeTextTypeUniformWithConfiguration(12, 24, 1, TypedValue.COMPLEX_UNIT_SP)
        }, LinearLayout.LayoutParams(-1, dp(48)).apply { topMargin = dp(12) })
        to.news()
        to.primary(getString(R.string.copy), 12) {
            val clip = ClipData.newPlainText("", number)
            // Android 13 shows what was copied, unless it's told not to.
            clip.description.extras = PersistableBundle().apply { putBoolean("android.content.extra.IS_SENSITIVE", true) }
            getSystemService(ClipboardManager::class.java).setPrimaryClip(clip)
            say(getString(R.string.copied))
        }.requestFocus()
        to.quiet(getString(R.string.back), 8, Look.soft) { go(At.HOME) }
    }
}
