package io.github.oshrialmog.kismetremote.source

import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.update

/** How one source is doing, for the screen. */
data class SourceStatus(
    val id: String,
    val title: String,
    /** what Kismet's side is doing: connecting, open, disconnected ... */
    val kismet: String = "starting",
    /** what the hardware is doing, in the helpers' words */
    val device: String = "",
    val channel: String = "",
    val packets: Long = 0,
    val dropped: Long = 0,
    val lastPacketAt: Long = 0,
    /** Something the user should change, such as a gain that makes the signal clip; empty if none */
    val warning: String = "",
    /**
     * The source the card belongs to; null for the service's own cards ("not started", "waiting
     * for ..."). A source that ends after a newer one took its device's card leaves that card alone.
     */
    val owner: Any? = null,
) {
    /** A device that is on but whose source did not start, or waits for the flasher or for its old source */
    val notRunning: Boolean get() = kismet.startsWith(NOT_STARTED) || kismet.startsWith(WAITING)

    companion object {
        const val NOT_STARTED = "not started"
        const val WAITING = "waiting for"
    }
}

/** What the capture service is doing, which the screens watch. */
object CaptureState {
    private val _running = MutableStateFlow(false)
    val running: StateFlow<Boolean> = _running
    private val _sources = MutableStateFlow<Map<String, SourceStatus>>(emptyMap())
    val sources: StateFlow<Map<String, SourceStatus>> = _sources
    /** The capture is stopping: its sources are letting their devices go */
    private val _stopping = MutableStateFlow(false)
    val stopping: StateFlow<Boolean> = _stopping
    /**
     * The devices a source holds now ("esp:<MAC>", "rtl:<serial>"), from its start until it has let
     * the device go: what the flasher must wait for, not just a switch turned off.
     */
    private val _held = MutableStateFlow<Set<String>>(emptySet())
    val held: StateFlow<Set<String>> = _held
    /** How many sources hold each device: an old source still letting it go and a new one can overlap */
    private val holds = HashMap<String, Int>()
    /** Devices whose start waited for an old source to let them go: started again when it has */
    private val deferred = HashSet<String>()

    fun setRunning(on: Boolean) {
        _running.value = on
        if (!on) _sources.value = emptyMap()
    }

    fun setStopping(on: Boolean) {
        _stopping.value = on
    }

    @Synchronized fun hold(id: String) {
        holds[id] = (holds[id] ?: 0) + 1
        _held.value = holds.keys.toSet()
    }

    @Synchronized fun release(id: String) {
        val n = (holds[id] ?: 0) - 1
        if (n > 0) holds[id] = n else holds.remove(id)
        _held.value = holds.keys.toSet()
    }

    /** A device's start that waits for [release]: true when it was not waiting already. */
    @Synchronized fun defer(id: String): Boolean = deferred.add(id)

    /** Whether a start waited for this device (and no longer does). */
    @Synchronized fun takeDeferred(id: String): Boolean = deferred.remove(id)

    fun put(s: SourceStatus) = _sources.update { it + (s.id to s) }

    /** Changes a card; with an [owner], only the card that source put, not a newer source's. */
    fun edit(id: String, owner: Any? = null, f: (SourceStatus) -> SourceStatus) = _sources.update { m ->
        val s = m[id]
        if (s == null || (owner != null && s.owner !== owner)) m else m + (id to f(s))
    }

    /** Removes a card; with an [owner], only the card that source put. */
    fun remove(id: String, owner: Any? = null) = _sources.update { m ->
        val s = m[id]
        if (s == null || (owner != null && s.owner !== owner)) m else m - id
    }
}
