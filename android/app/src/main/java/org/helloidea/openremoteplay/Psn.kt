package org.helloidea.openremoteplay

import android.content.Context
import android.util.Base64
import android.util.Log
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.KeyStore
import java.security.SecureRandom
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate
import java.util.UUID
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import javax.net.ssl.HttpsURLConnection
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLSocket
import javax.net.ssl.TrustManagerFactory
import javax.net.ssl.X509TrustManager
import kotlin.concurrent.thread

private const val WEB = "https://web.np.playstation.com/api"
private const val PUSH = "https://mobile-pushcl.np.communication.playstation.net/np/serveraddr" +
    "?version=2.1&fields=keepAliveStatus&keepAliveStatusType=3"
private val random = SecureRandom()
private fun randomBytes(n: Int) = ByteArray(n).also(random::nextBytes)
private fun base64(b: ByteArray) = Base64.encodeToString(b, Base64.NO_WRAP)

/** Sony's servers, for a console that isn't at home. docs/01-from-anywhere.md tells how it goes. */
object Psn {
    fun fetch(url: String, token: String, body: JSONObject? = null, method: String? = null, room: String? = null): JSONObject {
        val c = URL(url).openConnection() as HttpURLConnection
        try {
            c.connectTimeout = 15000
            c.readTimeout = 15000
            c.setRequestProperty("Authorization", "Bearer $token")
            c.setRequestProperty("User-Agent", "RpNetHttpUtilImpl")
            room?.let { c.setRequestProperty("X-PSN-SESSION-MANAGER-SESSION-IDS", it) }
            method?.let { c.requestMethod = it }
            if (body != null) {
                c.doOutput = true
                c.setRequestProperty("Content-Type", "application/json; charset=utf-8")
                // Sony's side can't do with the slashes that this escapes.
                c.outputStream.use { it.write(body.toString().replace("\\/", "/").toByteArray()) }
            }
            if (c.responseCode !in 200..299) throw Trouble(R.string.psn_refused, c.responseCode)
            val text = c.inputStream.bufferedReader().use { it.readText() }
            return if (text.isBlank()) JSONObject() else JSONObject(text)
        } finally {
            c.disconnect()
        }
    }

    /** The consoles of the account that may be played from afar, as name and number. */
    fun consoles(token: String): List<Pair<String, String>> {
        val list = fetch("$WEB/cloudAssistedNavigation/v2/users/me/clients?platform=PS5&includeFields=device&limit=10&offset=0", token)
            .getJSONArray("clients")
        return (0 until list.length()).map(list::getJSONObject).filter {
            "remotePlay" in (it.getJSONObject("device").optJSONArray("enabledFeatures") ?: JSONArray()).toString()
        }.map { it.getJSONObject("device").getString("name") to it.getString("duid") }
    }

    /** The WebSocket over which PSN tells what happens. Just what's needed of one. */
    class Notices(context: Context, token: String) {
        private val socket: SSLSocket
        private lateinit var input: BufferedInputStream
        private val waiting = LinkedBlockingQueue<JSONObject>()
        private val text = java.io.ByteArrayOutputStream()  // before the thread that uses it begins
        @Volatile private var closed = false

        init {
            val host = fetch(PUSH, token).getString("fqdn")
            socket = trusting(context).socketFactory.createSocket() as SSLSocket
            // Nobody else could close it if this doesn't work out.
            try { greet(host, token) } catch (e: Exception) { close(); throw e }
            thread(name = "psn-notices") {
                runCatching { while (!closed) read() }
                close()
            }
            thread(name = "psn-pings") {
                runCatching {
                    while (!closed) {
                        Thread.sleep(5000)
                        frame(9, ByteArray(0))
                    }
                }
            }
        }

        private fun greet(host: String, token: String) {
            socket.connect(java.net.InetSocketAddress(host, 443), 15000)
            socket.soTimeout = 15000
            // A bare socket doesn't look at the name in the certificate unless it's told to.
            socket.sslParameters = socket.sslParameters.apply {
                endpointIdentificationAlgorithm = "HTTPS"
                serverNames = listOf(javax.net.ssl.SNIHostName(host))
            }
            socket.startHandshake()
            if (!HttpsURLConnection.getDefaultHostnameVerifier().verify(host, socket.session)) throw IOException("the certificate is for another name")
            input = BufferedInputStream(socket.inputStream)
            send(listOf("GET /np/pushNotification HTTP/1.1", "Host: $host", "Accept: */*", "Upgrade: websocket", "Connection: Upgrade",
                "Sec-WebSocket-Version: 13", "Sec-WebSocket-Key: ${base64(randomBytes(16))}", "Sec-WebSocket-Protocol: np-pushpacket",
                "Authorization: Bearer $token", "User-Agent: WebSocket++/0.8.2", "X-PSN-APP-TYPE: REMOTE_PLAY",
                "X-PSN-APP-VER: RemotePlay/1.0", "X-PSN-KEEP-ALIVE-STATUS-TYPE: 3", "X-PSN-OS-VER: Windows/10.0",
                "X-PSN-PROTOCOL-VERSION: 2.1", "X-PSN-RECONNECTION: false", "", "").joinToString("\r\n").toByteArray())
            val head = StringBuilder()
            while (!head.endsWith("\r\n\r\n")) head.append(byte().toChar())
            if (" 101 " !in head.lineSequence().first()) throw Trouble(R.string.psn_notices_closed)
            socket.soTimeout = 0
        }

        private fun byte() = input.read().also { if (it < 0) throw Trouble(R.string.psn_notices_closed) }
        private fun bytes(n: Int): ByteArray {
            val b = ByteArray(n)
            var at = 0
            while (at < n) at += input.read(b, at, n - at).also { if (it < 0) throw Trouble(R.string.psn_notices_closed) }
            return b
        }
        private fun send(b: ByteArray) = synchronized(socket) { socket.outputStream.run { write(b); flush() } }
        private fun frame(kind: Int, body: ByteArray) {
            val mask = randomBytes(4)
            send(byteArrayOf((0x80 or kind).toByte(), (0x80 or body.size).toByte()) + mask +
                ByteArray(body.size) { (body[it].toInt() xor mask[it % 4].toInt()).toByte() })
        }

        private fun read() {
            val first = byte()
            var size = (byte() and 127).toLong()
            if (size >= 126) size = bytes(if (size == 126L) 2 else 8).fold(0L) { n, b -> n shl 8 or (b.toLong() and 255) }
            if (size !in 0..(1 shl 22)) throw IOException("too long a notice")
            val body = bytes(size.toInt())
            when (first and 15) {
                0, 1, 2 -> {
                    text.write(body)
                    if (first and 128 == 0) return
                    val whole = text.toString("UTF-8")
                    text.reset()
                    runCatching { JSONObject(whole) }.onSuccess(waiting::put)
                }
                8 -> throw Trouble(R.string.psn_notices_closed)
                9 -> frame(10, body.copyOf(minOf(body.size, 125)))
            }
        }

        /** The next one, or null when the time is up. */
        fun next(ms: Long): JSONObject? {
            if (closed && waiting.isEmpty()) throw Trouble(R.string.psn_notices_closed)
            return waiting.poll(ms, TimeUnit.MILLISECONDS)
        }

        fun close() {
            closed = true
            runCatching { socket.close() }
        }

        /** The server leaves out the certificate between its own and the root. It's brought along; the check up to the root stays. */
        private fun trusting(context: Context): SSLContext {
            val between = context.resources.openRawResource(R.raw.psn_intermediate).use {
                CertificateFactory.getInstance("X.509").generateCertificate(it) as X509Certificate
            }
            val system = TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm()).run {
                init(null as KeyStore?)
                trustManagers.first { it is X509TrustManager } as X509TrustManager
            }
            val manager = object : X509TrustManager {
                override fun getAcceptedIssuers(): Array<X509Certificate> = system.acceptedIssuers
                override fun checkClientTrusted(chain: Array<X509Certificate>, type: String) = system.checkClientTrusted(chain, type)
                override fun checkServerTrusted(chain: Array<X509Certificate>, type: String) =
                    system.checkServerTrusted(if (between in chain) chain else chain + between, type)
            }
            return SSLContext.getInstance("TLS").apply { init(null, arrayOf(manager), null) }
        }
    }

    enum class Step { SIGN_IN, CALL, CONTROL_PATH, STREAM_PATH }

    /** Calls the console into a room at PSN, and opens the two paths that a session asks for. */
    class Call(private val context: Context, private val token: String, private val console: String,
               private val step: (Step) -> Unit) : Native.Paths {
        private class Message(val action: String, val number: Int, val request: JSONObject)
        private class Offer(val number: Int, val name: ByteArray, val id: Int, val places: List<JSONObject>)

        private val notices = Notices(context, token)
        private var room = ""
        private var account = 0L
        private val ours = randomBytes(16)
        private val ours2 = randomBytes(16)
        private var theirs: ByteArray? = null
        private val name = randomBytes(20)
        private val number = random.nextInt(0x7fff) + 1  // the same for both paths
        private val messages = ArrayList<Message>()
        private val used = HashSet<String>()
        private var sent = 0
        @Volatile private var stopped = false
        /** What went wrong on the way, of which the session only knows that it did. */
        @Volatile var trouble: Exception? = null
            private set

        private fun <T> telling(job: () -> T): T = try {
            job()
        } catch (e: Exception) {
            trouble = e
            throw e
        }

        override fun control(): Long = telling(::call)

        private fun call(): Long {
            step(Step.CALL)
            val me = JSONObject().put("accountId", "me").put("deviceUniqueId", "me").put("platform", "me")
                .put("pushContexts", JSONArray().put(JSONObject().put("pushContextId", UUID.randomUUID().toString())))
            val made = fetch("$WEB/sessionManager/v1/remotePlaySessions", token, JSONObject().put("remotePlaySessions",
                JSONArray().put(JSONObject().put("members", JSONArray().put(me))))).getJSONArray("remotePlaySessions").getJSONObject(0)
            room = made.getString("sessionId")
            account = made.getJSONArray("members").getJSONObject(0).getString("accountId").toULong().toLong()
            val first = JSONObject().put("accountId", account).put("roomId", 0).put("sessionId", room).put("clientType", "Windows")
                .put("data1", base64(ours)).put("data2", base64(ours2)).toString().replace("\\/", "/")
            fetch("$WEB/cloudAssistedNavigation/v2/users/me/commands", token, JSONObject().put("commandDetail", JSONObject()
                .put("commandType", "remotePlay").put("duid", console).put("messageDestination", "SQS")
                .put("parameters", JSONObject().put("initialParams", first)).put("platform", "PS5")))
            if (stopped) throw IOException("stopped")
            var joined = false
            var offer: Offer? = null
            wait(40) {
                val n = it ?: return@wait false
                val data = n.optJSONObject("body")?.optJSONObject("data") ?: JSONObject()
                when (n.optString("dataType").substringAfter("sys:")) {
                    "rps:members:created" -> if (console.lowercase() in data.toString().lowercase()) joined = true
                    "rps:customData1:updated" -> theirs = Base64.decode(Base64.decode(data.getString("customData1"), 0), 0).copyOf(16)
                }
                if (offer == null) offer = newOffer()
                joined && theirs != null && offer != null
            }
            if (!joined) throw Trouble(R.string.psn_no_answer)
            return open(offer ?: throw Trouble(R.string.psn_no_address))
        }

        override fun secrets(): ByteArray {
            val id = java.nio.ByteBuffer.allocate(8).order(java.nio.ByteOrder.LITTLE_ENDIAN).putLong(account).array()
            return id + ours + ours2 + theirs!!
        }

        override fun stream(): Long = telling {
            var offer = newOffer()
            if (offer == null) wait(20) { offer = newOffer(); offer != null }
            open(offer ?: throw Trouble(R.string.psn_no_stream))
        }

        override fun stop() {
            stopped = true
        }

        /** Leaving without a word, the console would turn away everybody for some minutes. */
        fun close() {
            stopped = true
            // Always both, whatever the first one comes to: only leaving frees the console.
            if (room.isNotEmpty()) {
                runCatching { send("TERMINATE", ++sent, JSONObject()) }
                runCatching { fetch("$WEB/sessionManager/v1/remotePlaySessions/$room/members/me", token, method = "DELETE", room = room) }
            }
            notices.close()
        }

        /** Goes through the notices until [done], which also gets null now and then. */
        private fun wait(seconds: Int, done: (JSONObject?) -> Boolean): Boolean {
            val end = System.nanoTime() + seconds * 1_000_000_000L
            while (!stopped && System.nanoTime() < end) {
                val n = notices.next(200)
                if (n != null) keep(n)
                if (done(n)) return true
            }
            return false
        }

        private fun keep(n: JSONObject) {
            if (!n.optString("dataType").endsWith("rps:sessionMessage:created")) return
            // One that can't be read is left alone: the console repeats what matters.
            runCatching {
                val payload = n.getJSONObject("body").getJSONObject("data").getJSONObject("sessionMessage").getString("payload")
                // When there's nothing to say for this field, not even a value is given.
                val body = JSONObject(payload.substringAfter("body=").replace(Regex("\"localPeerAddr\":(?=[,}])"), "\"localPeerAddr\":{}"))
                messages += Message(body.getString("action"), body.getInt("reqId"), body.optJSONObject("connRequest") ?: JSONObject())
            }
        }

        private fun take(action: String) = messages.firstOrNull { it.action == action }?.also(messages::remove)

        /** The console repeats its offers. One that was used is only acknowledged. */
        private fun newOffer(): Offer? {
            while (true) {
                val m = take("OFFER") ?: return null
                val list = m.request.getJSONArray("candidate")
                val places = (0 until list.length()).map(list::getJSONObject).filter { ':' !in it.getString("addr") }
                val mark = "${m.request.getLong("sid")} " + places.map { "${it.getString("addr")}:${it.getInt("port")}" }.sorted()
                if (used.add(mark)) return Offer(m.number, Base64.decode(m.request.getString("localHashedId"), 0),
                    m.request.getLong("sid").toInt(), places)
                send("RESULT", m.number, JSONObject())
            }
        }

        private fun send(action: String, number: Int, request: JSONObject) {
            val body = JSONObject().put("action", action).put("reqId", number).put("error", 0).put("connRequest", request)
                .toString().replace("\\/", "/")
            fetch("$WEB/sessionManager/v1/remotePlaySessions/$room/sessionMessage", token, JSONObject().put("channel", "remote_play:1")
                .put("payload", "ver=1.0, type=text, body=$body").put("to", JSONArray().put(JSONObject()
                    .put("accountId", account.toULong().toString()).put("deviceUniqueId", console).put("platform", "PS5"))))
        }

        private fun place(type: String, at: String) = JSONObject().put("type", type).put("addr", at.substringBefore(':'))
            .put("mappedAddr", "0.0.0.0").put("port", at.substringAfter(':').toInt()).put("mappedPort", 0)

        private fun request(offer: Offer, nat: Int, places: List<JSONObject>, name: String) = JSONObject().put("sid", number)
            .put("peerSid", offer.id).put("skey", base64(ByteArray(16))).put("natType", nat).put("candidate", JSONArray(places))
            .put("defaultRouteMacAddr", "").put("localPeerAddr", JSONObject().put("accountId", account.toULong().toString())
                .put("platform", "REMOTE_PLAY")).put("localHashedId", name)

        private fun open(offer: Offer): Long {
            step(if (used.size < 2) Step.CONTROL_PATH else Step.STREAM_PATH)
            val socket = Native.openSocket()
            if (socket < 0) return -1
            try {
                send("RESULT", offer.number, JSONObject())
                val outside = Native.outside(socket)
                val home = Native.home(socket)
                // Without the addresses: how the ports go tells what kind of router is in between.
                val own = home.substringAfter(':').toInt()
                Log.i("RemotePlay", "path ${used.size}: ports outside, compared with ours: " +
                    outside.joinToString(" ") { (it.substringAfter(':').toInt() - own).toString() }.ifEmpty { "none" })
                send("OFFER", ++sent, request(offer, 2, outside.mapIndexed { i, at -> place(if (i == 0) "STATIC" else "STUN", at) } +
                    place("LOCAL", home), base64(name)))
                // A knock that comes before the console has knocked itself can make the router
                // at its home give it another port than the one it told us.
                val asked = sent
                val heard = wait(5) { messages.removeAll { it.action == "RESULT" && it.number == asked } }
                Thread.sleep(400)
                Log.i("RemotePlay", "path ${used.size}: the console ${if (heard) "has" else "may not have"} our addresses")
                val began = System.nanoTime()
                val path = Native.findPath(socket, name, number, offer.name, offer.id,
                    offer.places.map { "${it.getString("addr")}:${it.getInt("port")}" }.toTypedArray())
                Log.i("RemotePlay", "path ${used.size}: ${if (path.isEmpty()) "nobody answered" else "open"} after " +
                    "${(System.nanoTime() - began) / 1_000_000} ms, console offered " +
                    offer.places.joinToString(" ") { it.getString("type") })
                if (path.isEmpty() || stopped) throw Trouble(R.string.psn_no_path)
                val known = offer.places.firstOrNull { "${it.getString("addr")}:${it.getInt("port")}" == path }
                // It has to hear which of our addresses it will be talking to.
                val near = known?.getString("type") == "LOCAL" || path.startsWith("192.168.") || path.startsWith("10.")
                val ours = if (near || outside.isEmpty()) home else outside[0]
                send("ACCEPT", ++sent, request(offer, 0, listOf((known?.let { JSONObject(it.toString()) } ?: place("STATIC", path))
                    .put("mappedAddr", ours.substringBefore(':')).put("mappedPort", ours.substringAfter(':').toInt())), ""))
                if (!Native.settle(socket, name, number, offer.name, offer.id, path, 700)) throw Trouble(R.string.psn_path_closed)
                var accepted: Message? = take("ACCEPT")
                if (accepted == null) wait(10) { accepted = take("ACCEPT"); accepted != null }
                send("RESULT", (accepted ?: throw Trouble(R.string.psn_not_accepted)).number, JSONObject())
                return socket
            } catch (e: Exception) {
                Native.closeSocket(socket)
                throw e
            }
        }
    }
}
