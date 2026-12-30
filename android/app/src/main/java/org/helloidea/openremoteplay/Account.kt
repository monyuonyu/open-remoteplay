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

    private const val SCOPE = "psn:clientapp referenceDataService:countryConfig.read pushNotification:webSocket.desktop.connect" +
        " sessionManager:remotePlaySession.system.update"

    /** Who signed in, and the key to act for them again later. */
    class Signed(val id: ByteArray, val refresh: String, val token: String)

    /** [device] is this device's own number. Without it, PSN later refuses to help with playing from afar. */
    fun signInPage(device: String): Uri = Uri.parse("$AUTH/authorize").buildUpon()
        .appendQueryParameter("service_entity", "urn:service-entity:psn")
        .appendQueryParameter("response_type", "code")
        .appendQueryParameter("client_id", CLIENT)
        .appendQueryParameter("redirect_uri", REDIRECT)
        .appendQueryParameter("scope", SCOPE)
        .appendQueryParameter("ui", "pr").appendQueryParameter("service_logo", "ps")
        .appendQueryParameter("layout_type", "popup").appendQueryParameter("smcid", "remoteplay")
        .appendQueryParameter("prompt", "always").appendQueryParameter("PlatformPrivacyWs1", "minimal")
        .appendQueryParameter("duid", device).build()

    fun isAfterSigningIn(address: String) = address.trim().startsWith("$REDIRECT?") && "code=" in address

    /** The number of an account as it's written down: the 8 bytes in base64, or as a plain number. */
    fun number(written: String): ByteArray? {
        val text = written.trim()
        text.toULongOrNull()?.let { return bytes(it.toLong()) }
        if (!text.matches(Regex("[A-Za-z0-9+/]{11}="))) return null
        return Base64.decode(text, Base64.NO_WRAP)
    }
    private fun bytes(id: Long) = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putLong(id).array()

    /** As the Fire TV app asks for it: without a sign, however large. */
    fun written(account: ByteArray): String = ByteBuffer.wrap(account).order(ByteOrder.LITTLE_ENDIAN).getLong().toULong().toString()

    /** [address] is that of the page after signing in. */
    fun find(address: String): Signed {
        val uri = Uri.parse(address.trim())
        val code = if (address.trim().startsWith(REDIRECT)) uri.getQueryParameter("code") else null
        if (code.isNullOrEmpty()) throw Trouble(R.string.not_that_page)
        val form = "grant_type=authorization_code&code=${Uri.encode(code)}&redirect_uri=${Uri.encode(REDIRECT)}&scope=${Uri.encode(SCOPE)}"
        val given = fetch("$AUTH/token", form)
        val token = given.getString("access_token")
        val id = fetch("$AUTH/token/${Uri.encode(token)}", null).getString("user_id").toULong().toLong()
        return Signed(bytes(id), given.getString("refresh_token"), token)
    }

    /** The key to act for the account is no longer good for that. */
    class Expired : Exception()

    /** A key for the next hour, and the one to get another with after that. */
    fun renew(refresh: String): Pair<String, String> {
        val given = fetch("$AUTH/token", "grant_type=refresh_token&refresh_token=${Uri.encode(refresh)}&scope=${Uri.encode(SCOPE)}" +
            "&redirect_uri=${Uri.encode(REDIRECT)}") { code -> if (code == 400 || code == 401) throw Expired() }
        return given.getString("access_token") to given.optString("refresh_token", refresh)
    }

    private fun fetch(url: String, form: String?, refused: (Int) -> Unit = {}): JSONObject {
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
            val code = c.responseCode
            if (code != 200) {
                refused(code)
                throw Trouble(R.string.sony_refused, code)
            }
            return JSONObject(c.inputStream.bufferedReader().use { it.readText() })
        } finally {
            c.disconnect()
        }
    }
}
