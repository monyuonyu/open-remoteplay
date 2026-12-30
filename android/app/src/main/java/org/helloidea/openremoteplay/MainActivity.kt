package org.helloidea.openremoteplay

import android.app.Activity
import android.app.AlertDialog
import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.graphics.Color
import android.os.Bundle
import android.text.InputType
import android.util.Base64
import android.view.Gravity
import android.widget.Button
import android.widget.EditText
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.TextView
import kotlin.concurrent.thread

val Context.saved: SharedPreferences get() = getSharedPreferences("console", Context.MODE_PRIVATE)

class MainActivity : Activity() {
    private lateinit var page: LinearLayout
    private lateinit var status: TextView

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        page = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER
            val space = (24 * resources.displayMetrics.density).toInt()
            setPadding(space, space, space, space)
        }
        setContentView(ScrollView(this).apply {
            isFillViewport = true
            fitsSystemWindows = true
            addView(page)
        })
    }

    // Coming back from a game, with what there is to say about it.
    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
    }

    override fun onResume() {
        super.onResume()
        showHome(intent.getStringExtra("message") ?: "")
        intent.removeExtra("message")
    }

    private fun showHome(message: String) {
        page.removeAllViews()
        page.addView(TextView(this).apply { text = "PS5 リモートプレイ"; textSize = 28f; setTextColor(Color.WHITE); gravity = Gravity.CENTER })
        status = TextView(this).apply { text = message; textSize = 16f; gravity = Gravity.CENTER; setPadding(0, 24, 0, 24) }
        page.addView(status)
        if (saved.contains("session")) {
            choice("${saved.getString("name", "PS5")} で遊ぶ") { startActivity(Intent(this, PlayActivity::class.java)) }
                .requestFocus()
            val rates = listOf(2000 to "最小（2 Mbps まで・30コマ）", 8000 to "通信量を抑える（8 Mbps まで）", 15000 to "標準（15 Mbps まで）", 30000 to "高画質・低遅延（30 Mbps まで）")
            val now = rates.indexOfFirst { it.first == saved.getInt("kbps", 15000) }
            choice("画質：${rates[now].second}") {
                saved.edit().putInt("kbps", rates[(now + 1) % rates.size].first).apply()
                showHome("")
            }
        }
        choice("PS5 を登録する") { if (saved.contains("account")) findConsoles() else askAccount() }
    }

    private fun choice(label: String, action: () -> Unit) = Button(this).apply {
        text = label
        isAllCaps = false
        setOnClickListener { action() }
        page.addView(this, LinearLayout.LayoutParams((340 * resources.displayMetrics.density).toInt(), -2))
    }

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

    private fun askAccount() {
        AlertDialog.Builder(this).setTitle("PSN のアカウント")
            .setMessage("PS5 に登録するには、PSN のアカウントの番号が要ります。ソニーのページでサインインし、" +
                "「redirect」とだけ出たら、その URL を全部コピーして戻ってください。\n\nパスワードはこのアプリには渡りません。番号だけを残します。")
            .setPositiveButton("サインインする") { _, _ ->
                try {
                    startActivity(Intent(Intent.ACTION_VIEW, Account.signInPage))
                } catch (_: ActivityNotFoundException) {
                    status.text = "ブラウザがありません"
                    return@setPositiveButton
                }
                ask("サインイン後の URL", "コピーした URL を貼ってください", InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_VARIATION_URI) { url ->
                    work("確かめています…", { Account.find(url) }) {
                        saved.edit().putString("account", Base64.encodeToString(it, Base64.NO_WRAP)).apply()
                        findConsoles()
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
