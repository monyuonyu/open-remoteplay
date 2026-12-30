package org.helloidea.openremoteplay

import android.net.Uri
import android.util.Base64
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.nio.ByteBuffer
import java.nio.ByteOrder

/** Finds the number of a PSN account, the way Sony's own client for Windows does. */
object Account {
    private const val CLIENT = "ba495a24-818c-472b-b12d-ff231c1b5745"
    private const val SECRET = "mvaiZkRsAsI1IBkY"
    private const val REDIRECT = "https://remoteplay.dl.playstation.net/remoteplay/redirect"
    private const val AUTH = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth"

    val signInPage: Uri = Uri.parse("$AUTH/authorize").buildUpon()
        .appendQueryParameter("service_entity", "urn:service-entity:psn")
        .appendQueryParameter("response_type", "code")
        .appendQueryParameter("client_id", CLIENT)
        .appendQueryParameter("redirect_uri", REDIRECT)
        .appendQueryParameter("scope", "psn:clientapp")
        .appendQueryParameter("ui", "pr").appendQueryParameter("service_logo", "ps")
        .appendQueryParameter("layout_type", "popup").appendQueryParameter("smcid", "remoteplay")
        .appendQueryParameter("prompt", "always").appendQueryParameter("PlatformPrivacyWs1", "minimal").build()

    /** [address] is that of the page after signing in. Nothing but the number is kept. */
    fun find(address: String): ByteArray {
        val uri = Uri.parse(address.trim())
        val code = if (address.trim().startsWith(REDIRECT)) uri.getQueryParameter("code") else null
        requireNotNull(code) { "サインイン後のページの URL ではないようです" }
        val form = "grant_type=authorization_code&code=${Uri.encode(code)}&redirect_uri=${Uri.encode(REDIRECT)}"
        val token = fetch("$AUTH/token", form).getString("access_token")
        val id = fetch("$AUTH/token/${Uri.encode(token)}", null).getString("user_id").toULong().toLong()
        return ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(id).array()
    }

    private fun fetch(url: String, form: String?): JSONObject {
        val c = URL(url).openConnection() as HttpURLConnection
        try {
            c.connectTimeout = 15000
            c.readTimeout = 15000
            c.setRequestProperty("Authorization",
                "Basic " + Base64.encodeToString("$CLIENT:$SECRET".toByteArray(), Base64.NO_WRAP))
            if (form != null) {
                c.doOutput = true
                c.outputStream.use { it.write(form.toByteArray()) }
            }
            check(c.responseCode == 200) { "ソニー側で断られました（${c.responseCode}）。サインインからやり直してください" }
            return JSONObject(c.inputStream.bufferedReader().use { it.readText() })
        } finally {
            c.disconnect()
        }
    }
}
