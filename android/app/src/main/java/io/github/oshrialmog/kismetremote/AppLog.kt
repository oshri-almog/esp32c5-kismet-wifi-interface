package io.github.oshrialmog.kismetremote

import android.util.Log
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import java.text.SimpleDateFormat
import java.util.ArrayDeque
import java.util.Date
import java.util.Locale

/** The app's log: to logcat, and the last lines for the Log screen. */
object AppLog {
    private const val TAG = "KismetRemote"
    private const val KEEP = 500

    data class Line(val time: Long, val level: Char, val text: String) {
        override fun toString(): String = "${FORMAT.get()!!.format(Date(time))} $level $text"
    }

    private val FORMAT = ThreadLocal.withInitial { SimpleDateFormat("HH:mm:ss.SSS", Locale.US) }
    private val lines = ArrayDeque<Line>()
    private val _flow = MutableStateFlow<List<Line>>(emptyList())
    val flow: StateFlow<List<Line>> = _flow

    @Volatile var debug = false

    private fun add(level: Char, text: String) {
        synchronized(lines) {
            lines.addLast(Line(System.currentTimeMillis(), level, text))
            while (lines.size > KEEP) lines.removeFirst()
            _flow.value = lines.toList()
        }
    }

    fun d(text: String) {
        Log.d(TAG, text)
        if (debug) add('D', text)
    }

    fun i(text: String) {
        Log.i(TAG, text)
        add('I', text)
    }

    fun w(text: String) {
        Log.w(TAG, text)
        add('W', text)
    }

    fun e(text: String, t: Throwable? = null) {
        Log.e(TAG, text, t)
        add('E', if (t != null && t.message != null && !text.contains(t.message!!)) "$text: ${t.message}" else text)
    }

    fun clear() = synchronized(lines) {
        lines.clear()
        _flow.value = emptyList()
    }
}
