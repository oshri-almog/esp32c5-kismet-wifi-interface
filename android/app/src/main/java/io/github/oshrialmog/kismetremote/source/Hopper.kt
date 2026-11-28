package io.github.oshrialmog.kismetremote.source

/**
 * Walks a hop list the way capture_framework.c's cf_int_chanhop_thread() does, calling tune(channel):
 * it sleeps first and tunes after, every 1/rate seconds but never faster than 50 ms, from the offset
 * Kismet gives, by the skip with shuffle, one further along on each lap. The Python helper's Hopper.
 * Kismet does not hop a remote source itself: it hands over the list and the rate.
 */
class Hopper(
    channels: List<String>,
    val rate: Double,
    shuffle: Boolean,
    skip: Int,
    val offset: Int,
    private val tune: (String) -> Unit,
) : Thread("hopper") {
    val channels = channels.toList()
    val shuffle = shuffle
    val skip: Int = run {
        var s = maxOf(skip, 1)  // the C would divide by zero on 0
        if (shuffle && s >= channels.size) s = 1  // cf_handler_assign_hop_channels()
        s
    }
    private var pos = offset
    private var laps = 0
    @Volatile private var cancelled = false
    private val lock = Object()

    init { isDaemon = true }

    fun intervalMs(): Long {
        // wait_usec = 1000000L / rate, kept as an unsigned int, and at least 50 ms
        val us = if (rate > 0) minOf((1_000_000 / rate).toLong(), 0xFFFFFFFFL) else 0L
        return maxOf(us, HOP_MIN_INTERVAL_US) / 1000
    }

    fun nextChannel(): String {
        val n = channels.size
        val channel = channels[pos % n]
        pos += if (shuffle) skip else 1
        if (pos >= n) {
            laps++
            pos = (laps % skip) % n
        }
        return channel
    }

    fun report() = io.github.oshrialmog.kismetremote.kismet.KismetV3.Hop(channels, rate, shuffle, offset, skip)

    override fun run() {
        // a rate of 0 means not hopping at all; the C thread exits on it too
        while (rate > 0 && !cancelled) {
            synchronized(lock) {
                if (!cancelled) lock.wait(intervalMs())
            }
            if (cancelled) break
            tune(nextChannel())
        }
    }

    fun cancel() {
        cancelled = true
        synchronized(lock) { lock.notifyAll() }
    }

    companion object {
        const val HOP_MIN_INTERVAL_US = 50_000L
        const val HOP_SHUFFLE_SPACING = 4
    }
}
