package io.github.oshrialmog.kismetremote.kismet

import io.github.oshrialmog.kismetremote.AppLog
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response
import okhttp3.WebSocket
import okhttp3.WebSocketListener
import okio.ByteString
import okio.ByteString.Companion.toByteString
import java.net.URLEncoder
import java.util.Base64
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong

/** Where Kismet is, and how to log in: an API key with the datasource role, or a web login. */
data class KismetEndpoint(
    val host: String,
    val port: Int,
    val tls: Boolean = false,
    val apiKey: String? = null,
    val user: String? = null,
    val password: String? = null,
) {
    val url: String
        get() {
            val h = if (host.contains(':') && !host.startsWith("[")) "[$host]" else host
            // Basic ends a user name at its first ':', so such a name goes in the address instead
            val query = if (apiKey.isNullOrEmpty() && user != null && user.contains(':')) {
                "?user=" + URLEncoder.encode(user, "UTF-8") + "&password=" + URLEncoder.encode(password ?: "", "UTF-8")
            } else ""
            return (if (tls) "wss" else "ws") + "://$h:$port$WS_ENDPOINT$query"
        }

    val display: String get() = "$host:$port"

    companion object {
        const val WS_ENDPOINT = "/datasource/remote/remotesource.ws"
    }
}

/**
 * What one source does with the requests of its connection. Called on OkHttp's reader thread,
 * one request at a time, like the Python helper's reader thread.
 */
interface SourceProtocol {
    /** The definition, source type and uuid that NEWSOURCE offers Kismet. */
    val definition: String
    val sourceType: String
    val uuid: String

    fun onOpen(session: KismetSession, seqno: Long, definition: String)
    fun onProbe(session: KismetSession, seqno: Long, definition: String)
    fun onConfigure(session: KismetSession, seqno: Long, request: KismetV3.ConfigRequest)

    /** Every 250 ms while the connection lasts, on the connection's own thread. */
    fun onWatchdog(session: KismetSession) {}

    /** The connection ended: let the hardware go. */
    fun onClosed(session: KismetSession) {}

    /**
     * The source is being stopped from the phone ([SourceRunner.shutdown]), and [session] is
     * still open: what is pending (a decoder's partial counts) can still reach Kismet. Called
     * before the SHUTDOWN; [onClosed] follows when the connection has ended.
     */
    fun onStopping(session: KismetSession) {}

    /**
     * Why the source has stopped for good (a decoder that cannot run on the phone, options it
     * refuses), or null: once it is set, [SourceRunner] does not connect again, so that Kismet is
     * not offered a source that would only fail the same way. A new source (new settings, a new
     * capture) starts afresh.
     */
    val stoppedFor: String? get() = null
}

/**
 * One websocket connection to Kismet for one source: offer the source (NEWSOURCE), answer Kismet
 * until either side gives up. A port of the Python helper's Connection, without the board: the
 * [SourceProtocol] does what is source specific.
 */
class KismetSession(
    private val client: OkHttpClient,
    private val endpoint: KismetEndpoint,
    private val protocol: SourceProtocol,
    private val logName: String,
) {
    @Volatile private var ws: WebSocket? = null
    private val closedLatch = CountDownLatch(1)
    private val openLatch = CountDownLatch(1)
    /** Counted down when the websocket is gone: closed both ways, or failed */
    private val goneLatch = CountDownLatch(1)
    @Volatile var reason: String? = null
        private set
    @Volatile private var openFailure: String? = null
    private val seq = AtomicLong(1)
    @Volatile private var lastPing = System.nanoTime()

    /** Data reports not sent because the websocket's queue was full: a slow uplink. */
    val dropped = AtomicLong()
    val sent = AtomicLong()

    val isClosed: Boolean get() = closedLatch.count == 0L

    fun nextSeqno(): Long {
        while (true) {
            val cur = seq.get()
            val next = (cur + 1) and 0xFFFFFFFFL
            val use = if (next == 0L) 1L else next  // cf_get_next_seqno(): never 0
            if (seq.compareAndSet(cur, use)) return use
        }
    }

    /** Sends a frame. A packet that would overfill the queue is dropped rather than queued. */
    fun send(frame: ByteArray) {
        if (isClosed) return
        val socket = ws ?: return
        val type = KismetV3.typeOf(frame)
        if (type == KismetV3.KDS_PACKET) {
            if (socket.queueSize() > MAX_QUEUED_PACKET_BYTES) {
                dropped.incrementAndGet()
                return
            }
            sent.incrementAndGet()
        } else if (type != KismetV3.CMD_PONG) {
            AppLog.d("$logName -> ${KismetV3.PACKET_NAMES[type] ?: type}, ${frame.size} bytes")
        }
        if (!socket.send(frame.toByteString())) {
            close("sending to Kismet failed: the websocket is closing")
        }
    }

    fun message(text: String, level: Int = KismetV3.MSG_INFO) = send(KismetV3.message(nextSeqno(), text, level))

    fun close(why: String) {
        if (!isClosed) {
            reason = why
            closedLatch.countDown()
            openLatch.countDown()
        }
    }

    /**
     * Gives the source up with a reason: ERROR as capture_framework.c's cf_send_error() sends it,
     * then SHUTDOWN, which is what puts the source into error with this reason in Kismet.
     */
    fun fail(why: String) {
        AppLog.e(why)
        send(KismetV3.error(0, why))
        send(KismetV3.shutdown(nextSeqno(), why))
        close(why)
    }

    /**
     * Ends the connection on purpose, saying why: SHUTDOWN with the reason, which Kismet shows as
     * the source's error ("turned off on the phone") instead of a bare "websocket connection
     * closed". OkHttp sends what is queued before it closes.
     */
    fun stop(why: String) {
        send(KismetV3.shutdown(nextSeqno(), why))
        close(why)
    }

    /** Connects, serves until the connection ends, and returns why it ended. */
    fun serve(stopped: () -> Boolean): String {
        // Stopped before it began: no websocket, and nothing offered to Kismet
        if (isClosed) return reason ?: "closed"
        val builder = Request.Builder().url(endpoint.url)
            // The C tools (libwebsockets) ask for this subprotocol; Kismet never echoes it
            .header("Sec-WebSocket-Protocol", "kismet-remote")
        if (!endpoint.apiKey.isNullOrEmpty()) {
            // The cookie Kismet keeps its session in, which it reads before anything else; percent-
            // encoded, as Kismet decodes the whole Cookie header
            builder.header("Cookie", "KISMET=" + URLEncoder.encode(endpoint.apiKey, "UTF-8"))
        } else if (endpoint.user != null && !endpoint.user.contains(':')) {
            val login = "${endpoint.user}:${endpoint.password ?: ""}".toByteArray(Charsets.UTF_8)
            builder.header("Authorization", "Basic " + Base64.getEncoder().encodeToString(login))
        }
        val socket = client.newWebSocket(builder.build(), Listener())
        ws = socket
        try {
            if (!openLatch.await(CONNECT_TIMEOUT_S, TimeUnit.SECONDS)) {
                close("no answer from Kismet at ${endpoint.display} in $CONNECT_TIMEOUT_S s")
            }
            openFailure?.let { close(it) }
            if (stopped()) close("stopped")  // a source stopped while it connected is not offered
            if (!isClosed) {
                lastPing = System.nanoTime()
                send(KismetV3.newsource(nextSeqno(), protocol.definition, protocol.sourceType, protocol.uuid))
                while (!closedLatch.await(250, TimeUnit.MILLISECONDS)) {
                    if (stopped()) {
                        close("stopped")
                        break
                    }
                    if (System.nanoTime() - lastPing > TimeUnit.SECONDS.toNanos(PING_TIMEOUT_S)) {
                        close("no PING from Kismet for $PING_TIMEOUT_S seconds")
                        break
                    }
                    try {
                        protocol.onWatchdog(this)
                    } catch (e: Exception) {
                        AppLog.e("$logName: ${e.message}", e)
                    }
                }
            }
        } finally {
            close("internal error")  // only if nothing closed it before
            try {
                protocol.onClosed(this)
            } catch (e: Exception) {
                AppLog.e("$logName: stopping: ${e.message}", e)
            }
            // The websocket goes, and is waited for, a while: a source switched on again right away
            // then does not meet its old connection in Kismet. Queued frames, the SHUTDOWN among
            // them, go out first, unless a slow uplink has a backlog of packets, which is not worth
            // the wait: that socket is cut off, and Kismet sees it close without the reason.
            if (socket.queueSize() > CLOSE_DRAIN_MAX_BYTES || !socket.close(1000, null)) {
                socket.cancel()
            } else if (!goneLatch.await(CLOSE_WAIT_S, TimeUnit.SECONDS)) {
                socket.cancel()
            }
        }
        return reason ?: "closed"
    }

    private fun dispatch(fr: KismetV3.Frame) {
        if (fr.type != KismetV3.CMD_PING && fr.type != KismetV3.CMD_PONG) {
            AppLog.d("$logName <- ${fr.name} seqno ${fr.seqno}")
        }
        when (fr.type) {
            KismetV3.CMD_PING -> {
                lastPing = System.nanoTime()
                send(KismetV3.pong(fr.seqno))
            }
            KismetV3.CMD_PONG -> {}
            KismetV3.KDS_OPENREQ -> protocol.onOpen(this, fr.seqno, KismetV3.parseDefinition(fr))
            KismetV3.KDS_PROBEREQ -> protocol.onProbe(this, fr.seqno, KismetV3.parseDefinition(fr))
            KismetV3.KDS_CONFIGREQ -> KismetV3.parseConfigreq(fr)?.let { protocol.onConfigure(this, fr.seqno, it) }
            KismetV3.CMD_SHUTDOWN ->
                close("Kismet shut the source down: " + KismetV3.parseText(fr, KismetV3.SHUTDOWN_FIELD_REASON))
            KismetV3.CMD_MESSAGE ->
                AppLog.i("$logName: Kismet: " + KismetV3.parseText(fr, KismetV3.MESSAGE_FIELD_STRING).oneLine())
            KismetV3.CMD_ERROR ->
                AppLog.w("$logName: Kismet: " + KismetV3.parseText(fr, KismetV3.ERROR_FIELD_STRING).oneLine())
            // capture_framework.c's answer to anything it does not know
            else -> send(KismetV3.probereport(fr.seqno, false, "Unsupported request"))
        }
    }

    private inner class Listener : WebSocketListener() {
        override fun onOpen(webSocket: WebSocket, response: Response) {
            openLatch.countDown()
        }

        override fun onMessage(webSocket: WebSocket, bytes: ByteString) {
            // OkHttp delivers what Kismet sent until its close frame arrives: a request that comes
            // after this side closed (an OPENREQ for a source just switched off) is not acted on
            if (isClosed) return
            try {
                dispatch(KismetV3.decode(bytes.toByteArray()))
            } catch (e: KismetV3.ProtocolError) {
                close(e.message ?: "protocol error")
            } catch (e: Throwable) {
                // Errors too (a native library that does not load, say): this connection ends, the
                // app and the other sources go on, rather than the thread taking the process down
                AppLog.e("$logName: handling a request from Kismet", e)
                close(e.message ?: e.javaClass.simpleName)
            }
        }

        override fun onMessage(webSocket: WebSocket, text: String) {
            close("unexpected text message on the websocket")
        }

        override fun onClosing(webSocket: WebSocket, code: Int, reason: String) {
            close("Kismet closed the websocket" + if (reason.isNotEmpty()) ": $reason" else "")
            webSocket.close(1000, null)
        }

        override fun onClosed(webSocket: WebSocket, code: Int, reason: String) {
            close("Kismet closed the websocket")
            goneLatch.countDown()
        }

        override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
            val why = when {
                response != null && response.code == 401 ->
                    "Kismet refused the websocket: 401 Unauthorized (check the login or the API key; the key needs the datasource role)"
                response != null && response.code in 300..399 ->
                    "the websocket was answered with a redirect (HTTP ${response.code}), which is not followed"
                response != null -> "Kismet refused the websocket: ${response.code} ${response.message}"
                else -> (t.message ?: t.javaClass.simpleName).oneLine()
            }
            if (openLatch.count > 0) openFailure = why
            close(why)
            goneLatch.countDown()
        }
    }

    companion object {
        const val CONNECT_TIMEOUT_S = 15L
        const val PING_TIMEOUT_S = 15L
        /** How long the end of a connection waits for the websocket to be gone */
        const val CLOSE_WAIT_S = 3L
        /** A queue longer than this is not drained at the end: the socket is cut off */
        const val CLOSE_DRAIN_MAX_BYTES = 256L shl 10

        /** A connection whose queue holds more than this drops packets instead (OkHttp closes at 16 MiB). */
        const val MAX_QUEUED_PACKET_BYTES = 4L shl 20
    }
}

fun String.oneLine(): String = replace(Regex("\\s*[\\r\\n]+\\s*"), " ").trim()

/** A shared OkHttp client: no redirects followed, as a login would go along to wherever they point. */
object KismetHttp {
    val client: OkHttpClient by lazy {
        OkHttpClient.Builder()
            .followRedirects(false)
            .followSslRedirects(false)
            .connectTimeout(10, TimeUnit.SECONDS)
            .readTimeout(30, TimeUnit.SECONDS)
            .writeTimeout(30, TimeUnit.SECONDS)
            .build()
    }
}

/**
 * One source, offered to Kismet again and again: connect, serve, and after anything goes wrong
 * wait [RECONNECT_BACKOFF_MS] and offer it again under the same uuid, until [stop]. RemoteSource in
 * the Python helper.
 */
class SourceRunner(
    val sourceName: String,
    private val endpoint: () -> KismetEndpoint,
    private val protocol: SourceProtocol,
    private val onState: (String) -> Unit,
) : Thread("source-$sourceName") {
    @Volatile private var stopping = false
    @Volatile var session: KismetSession? = null
        private set
    private val lock = Object()

    init { isDaemon = true }

    override fun run() {
        while (!stopping) {
            val ep = endpoint()
            onState("connecting to Kismet at ${ep.display}")
            val s = KismetSession(KismetHttp.client, ep, protocol, sourceName)
            // Published under the lock that shutdown() takes: either shutdown sees this session and
            // stops it, or this sees stopping and does not start it
            val go = synchronized(lock) {
                if (stopping) false else {
                    session = s
                    true
                }
            }
            if (!go) break
            val reason = try {
                s.serve { stopping }
            } catch (e: Exception) {
                AppLog.e("$sourceName: connection failed", e)
                "internal error: ${e.message}"
            }
            AppLog.i("$sourceName: connection ended: $reason")
            if (stopping) break
            protocol.stoppedFor?.let {
                AppLog.w("$sourceName: not connecting again: $it")
                onState("stopped: $it")
                return
            }
            onState("disconnected: $reason; retrying in ${RECONNECT_BACKOFF_MS / 1000} s")
            synchronized(lock) { if (!stopping) lock.wait(RECONNECT_BACKOFF_MS) }
        }
        onState("stopped")
    }

    /**
     * Stops the source for good, telling Kismet [why]. The connection is told before the flag is
     * set, so that its own loop does not close it first without a word.
     */
    fun shutdown(why: String = "stopped") {
        // What the source has pending goes first, while the connection is open; outside the lock,
        // as it may stop a decoder program
        session?.let { s ->
            if (!s.isClosed) {
                try {
                    protocol.onStopping(s)
                } catch (e: Exception) {
                    AppLog.e("$sourceName: sending what was pending failed", e)
                }
            }
        }
        // session.stop only queues the SHUTDOWN and counts latches down: safe under the lock
        synchronized(lock) {
            session?.stop(why)
            stopping = true
            lock.notifyAll()
        }
    }

    companion object {
        const val RECONNECT_BACKOFF_MS = 5000L
    }
}
