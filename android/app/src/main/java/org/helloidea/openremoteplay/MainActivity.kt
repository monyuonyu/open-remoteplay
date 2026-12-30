package org.helloidea.openremoteplay

import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.content.res.Configuration
import android.net.ConnectivityManager
import android.net.Network
import android.os.Bundle
import android.text.InputType
import android.util.Base64
import android.view.Gravity
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import kotlin.concurrent.thread
import kotlin.math.min
import org.helloidea.openremoteplay.Look.dp

val Context.saved: SharedPreferences get() = getSharedPreferences("console", Context.MODE_PRIVATE)

/** What a picture may cost, and how that's put. */
private class Quality(val kbps: Int, val name: String, val detail: String)

private val qualities = listOf(
    Quality(2000, "最小", "2 Mbps まで・30コマ。通信量を気にするとき"),
    Quality(8000, "節約", "8 Mbps まで・60コマ"),
    Quality(15000, "標準", "15 Mbps まで・60コマ"),
    Quality(30000, "高画質", "30 Mbps まで・60コマ。家の中向き"),
)

class MainActivity : Activity() {
    private lateinit var page: LinearLayout
    private lateinit var status: TextView
    private var message = ""
    private var shown = false
    private var visit = 0  // so that an answer from before doesn't change a newer page

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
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

    // Coming back from a game, with what there is to say about it.
    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
    }

    // What was found on one network says nothing on another.
    private val network = object : ConnectivityManager.NetworkCallback() {
        override fun onAvailable(network: Network) = again()
        override fun onLost(network: Network) = again()
        private fun again() = runOnUiThread { if (shown && saved.contains("session") && ::power.isInitialized) { ++visit; look(power) } }
    }
    private lateinit var power: TextView

    override fun onPause() {
        super.onPause()
        shown = false
        getSystemService(ConnectivityManager::class.java).unregisterNetworkCallback(network)
    }

    override fun onResume() {
        super.onResume()
        shown = true
        getSystemService(ConnectivityManager::class.java).registerDefaultNetworkCallback(network)
        showHome(intent.getStringExtra("message") ?: "")
        intent.removeExtra("message")
    }

    private fun showHome(text: String) {
        message = text
        ++visit
        page.removeAllViews()
        val wide = resources.configuration.orientation == Configuration.ORIENTATION_LANDSCAPE
        val card = LinearLayout(this).apply {
            orientation = if (wide) LinearLayout.HORIZONTAL else LinearLayout.VERTICAL
            background = Look.card(this@MainActivity)
            setPadding(dp(28), dp(26), dp(28), dp(26))
            // The rings and the growing of what a remote control is on need room.
            clipChildren = false
            clipToPadding = false
        }
        page.clipChildren = false
        page.addView(card, LinearLayout.LayoutParams(min(dp(if (wide) 760 else 420), resources.displayMetrics.widthPixels - dp(48)), -2))
        if (saved.contains("session")) {
            val left = column()
            console(left)
            val right = column()
            quality(right)
            if (wide) {
                card.addView(left, LinearLayout.LayoutParams(0, -2, 1f))
                card.addView(right, LinearLayout.LayoutParams(0, -2, 1f).apply { marginStart = dp(32) })
            } else {
                card.addView(left, LinearLayout.LayoutParams(-1, -2))
                card.addView(right, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(26) })
            }
        } else {
            val first = column()
            welcome(first)
            card.addView(first, LinearLayout.LayoutParams(-1, -2))
        }
        status = Look.text(this, message, 15f, Look.soft).apply { gravity = Gravity.CENTER }
        page.addView(status, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(18) })
    }

    private fun column() = LinearLayout(this).apply {
        orientation = LinearLayout.VERTICAL
        clipChildren = false
    }

    private fun console(to: LinearLayout) {
        to.addView(Look.text(this, saved.getString("name", "PS5")!!, 30f, bold = true))
        val state = Look.text(this, "", 15f, Look.soft).apply { compoundDrawablePadding = dp(8) }
        to.addView(state, LinearLayout.LayoutParams(-2, -2).apply { topMargin = dp(6) })
        val play = Look.button(this, "遊ぶ", 19f, Look.primary(this)) { startActivity(Intent(this, PlayActivity::class.java)) }.apply {
            // Together in the middle: the icon belongs to the word.
            gravity = Gravity.CENTER_VERTICAL
            setCompoundDrawablesRelativeWithIntrinsicBounds(Look.Play(dp(18)), null, null, null)
            compoundDrawablePadding = dp(10)
            contentDescription = "${saved.getString("name", "PS5")} で遊ぶ"
            addOnLayoutChangeListener { v, l, _, r, _, _, _, _, _ ->
                val inside = paint.measureText("遊ぶ") + dp(28)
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
        if (!again) say(Look.missing, "確かめています…")
        val now = visit
        val id = saved.getString("id", "")
        val address = saved.getString("address", "")!!
        thread {
            val found = Native.search(address, 700).map(::Found).firstOrNull { it.id == id }
                ?: Native.search("", 2000).map(::Found).firstOrNull { it.id == id }
            runOnUiThread {
                if (isDestroyed || now != visit) return@runOnUiThread
                when {
                    found == null && saved.contains("refresh") -> say(Look.missing, "家の中にいません・遊ぶと外からつなぎます")
                    found == null -> say(Look.missing, "家の中に見つかりません")
                    found.awake -> say(Look.good, "起動中")
                    else -> say(Look.asleep, "スタンバイ・遊ぶと起こします")
                }
                state.postDelayed({ if (now == visit && shown) look(state, again = true) }, 8000)
            }
        }
    }

    private fun quality(to: LinearLayout) {
        to.addView(Look.text(this, "画質", 15f, Look.soft))
        val track = LinearLayout(this).apply {
            background = Look.track(this@MainActivity)
            setPadding(dp(3), dp(3), dp(3), dp(3))
            clipChildren = false
        }
        val detail = Look.text(this, "", 13f, Look.soft)
        val buttons = ArrayList<TextView>()
        fun mark() {
            val now = qualities.firstOrNull { it.kbps == saved.getInt("kbps", 15000) } ?: qualities[2]
            detail.text = now.detail
            qualities.forEachIndexed { i, q ->
                buttons[i].background = Look.segment(this, q === now)
                buttons[i].setTextColor(if (q === now) Look.ink else Look.soft)
                buttons[i].isSelected = q === now
            }
        }
        for (q in qualities) {
            val b = Look.button(this, q.name, 15f, Look.segment(this, false)) {
                saved.edit().putInt("kbps", q.kbps).apply()
                mark()
            }.apply { maxLines = 1 }
            buttons += b
            track.addView(b, LinearLayout.LayoutParams(0, dp(44), 1f))
        }
        to.addView(track, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(10) })
        to.addView(detail, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(10) })
        if (!saved.contains("refresh")) to.addView(Look.button(this, "外でも遊べるようにする", 14f, Look.quiet(this), ::askAccount),
            LinearLayout.LayoutParams(-1, dp(44)).apply { topMargin = dp(10) })
        to.addView(Look.button(this, "PS5 を登録し直す", 14f, Look.quiet(this), ::begin).apply { setTextColor(Look.soft) },
            LinearLayout.LayoutParams(-1, dp(44)).apply { topMargin = dp(if (saved.contains("refresh")) 14 else 0) })
        mark()
    }

    private fun welcome(to: LinearLayout) {
        to.addView(Look.text(this, "PS5 を、この画面で。", 28f, bold = true))
        to.addView(Look.text(this, "はじめに、家の PS5 を登録します。PS5 の電源を入れて、同じ Wi-Fi につないでください。", 15f, Look.soft).apply {
            setLineSpacing(0f, 1.25f)
        }, LinearLayout.LayoutParams(-1, -2).apply { topMargin = dp(10) })
        val go = Look.button(this, "PS5 を登録する", 18f, Look.primary(this), ::begin)
        to.addView(go, LinearLayout.LayoutParams(-1, dp(60)).apply { topMargin = dp(24) })
        go.requestFocus()
    }

    private fun begin() = if (saved.contains("account")) findConsoles() else askAccount()

    private fun <T> work(message: String, job: () -> T, done: (T) -> Unit) {
        status.text = message
        thread {
            val result = runCatching(job)
            runOnUiThread {
                if (isDestroyed) return@runOnUiThread
                result.onSuccess { status.text = ""; done(it) }.onFailure { status.text = it.message }
            }
        }
    }

    private fun ask(title: String, message: String, type: Int, done: (String) -> Unit) {
        val field = EditText(this).apply { inputType = type }
        AlertDialog.Builder(this).setTitle(title).setMessage(message).setView(field)
            .setPositiveButton("OK") { _, _ -> done(field.text.toString()) }
            .setNegativeButton("やめる", null).show()
    }

    /** This device's number at PSN: made once, and the same from then on. */
    private fun device() = saved.getString("device", null) ?: ("0000000700410080" +
        ByteArray(16).also { java.security.SecureRandom().nextBytes(it) }.joinToString("") { "%02x".format(it) })
        .also { saved.edit().putString("device", it).apply() }

    private fun askAccount() {
        AlertDialog.Builder(this).setTitle("PSN のアカウント")
            .setMessage("PS5 に登録するには、PSN のアカウントの番号が要ります。ソニーのページでサインインし、" +
                "「redirect」とだけ出たら、その URL を全部コピーして戻ってください。\n\nパスワードはこのアプリには渡りません。" +
                "番号と、外から PS5 を呼ぶための鍵を、この端末の中だけに残します。")
            .setPositiveButton("サインインする") { _, _ ->
                try {
                    startActivity(Intent(Intent.ACTION_VIEW, Account.signInPage(device())))
                } catch (_: ActivityNotFoundException) {
                    status.text = "ブラウザがありません"
                    return@setPositiveButton
                }
                ask("サインイン後の URL", "コピーした URL を貼ってください", InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI) { url ->
                    work("確かめています…", { Account.find(url).let { it to runCatching { Psn.consoles(it.token) }.getOrDefault(emptyList()) } }) { (who, far) ->
                        saved.edit().putString("account", Base64.encodeToString(who.id, Base64.NO_WRAP)).putString("refresh", who.refresh)
                            .putString("consoles", far.joinToString("\n") { "${it.second} ${it.first}" }).apply()
                        if (saved.contains("session")) showHome("外でも遊べるようになりました") else findConsoles()
                    }
                }
            }.setNegativeButton("やめる", null).show()
    }

    private fun findConsoles() = work("PS5 を探しています…", { Native.search("", 3000).map(::Found) }) { found ->
        if (found.isEmpty()) {
            status.text = "PS5 が見つかりません。電源と Wi-Fi を確かめてください"
            return@work
        }
        AlertDialog.Builder(this).setTitle("登録する PS5")
            .setItems(found.map { it.name }.toTypedArray()) { _, i -> register(found[i]) }.show()
    }

    private fun register(console: Found) = ask("PS5 に出ている8桁の番号",
        "PS5 の 設定 → システム → リモートプレイ → 機器をペアリング", InputType.TYPE_CLASS_NUMBER) { pin ->
        val account = Base64.decode(saved.getString("account", ""), Base64.NO_WRAP)
        work("登録しています…", { Native.register(console.address, account, pin) }) { reply ->
            val parts = reply.split("\n")
            if (parts[0] != "ok") {
                status.text = reply
                return@work
            }
            saved.edit().putString("address", console.address).putString("name", console.name).putString("id", console.id)
                .putString("key", parts[1]).putString("session", parts[2]).apply()
            showHome("${console.name} を登録しました")
        }
    }
}
