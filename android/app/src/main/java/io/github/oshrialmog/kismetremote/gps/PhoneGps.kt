package io.github.oshrialmog.kismetremote.gps

import android.annotation.SuppressLint
import android.content.Context
import android.content.pm.PackageManager
import android.location.GnssStatus
import android.location.Location
import android.location.LocationListener
import android.location.LocationManager
import android.os.Bundle
import android.os.Looper
import androidx.core.content.ContextCompat
import io.github.oshrialmog.kismetremote.AppLog
import io.github.oshrialmog.kismetremote.kismet.KismetV3
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

/**
 * The phone's own GPS, for the GPS block of every packet the app sends: Kismet then puts each
 * device where the phone was when it heard it, as it does with a GPS on the Kismet machine. A
 * fix older than [MAX_AGE_MS] is not sent, and Kismet places the packet by its own GPS, if any.
 */
object PhoneGps {
    private const val MAX_AGE_MS = 10_000L

    data class Status(val running: Boolean, val location: Location?, val satellitesUsed: Int, val satellitesSeen: Int, val note: String)

    private val _status = MutableStateFlow(Status(false, null, 0, 0, "off"))
    val status: StateFlow<Status> = _status

    @Volatile private var last: Location? = null
    @Volatile var gpsName: String = "phone"
    private var manager: LocationManager? = null
    private var gnss: GnssStatus.Callback? = null

    private val listener = object : LocationListener {
        override fun onLocationChanged(location: Location) {
            last = location
            _status.value = _status.value.copy(location = location, note = "fix")
        }

        override fun onProviderDisabled(provider: String) {
            _status.value = _status.value.copy(note = "GPS is switched off in the phone's settings")
        }

        override fun onProviderEnabled(provider: String) {
            _status.value = _status.value.copy(note = "waiting for a fix")
        }

        @Deprecated("Deprecated in Java")
        override fun onStatusChanged(provider: String?, status: Int, extras: Bundle?) {}
    }

    fun hasPermission(context: Context) =
        ContextCompat.checkSelfPermission(context, android.Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED

    @SuppressLint("MissingPermission")
    fun start(context: Context) {
        if (manager != null) return
        if (!hasPermission(context)) {
            _status.value = Status(false, null, 0, 0, "no location permission")
            return
        }
        val m = context.getSystemService(Context.LOCATION_SERVICE) as LocationManager
        manager = m
        try {
            m.requestLocationUpdates(LocationManager.GPS_PROVIDER, 1000L, 0f, listener, Looper.getMainLooper())
            val cb = object : GnssStatus.Callback() {
                override fun onSatelliteStatusChanged(status: GnssStatus) {
                    var used = 0
                    for (i in 0 until status.satelliteCount) if (status.usedInFix(i)) used++
                    _status.value = _status.value.copy(satellitesUsed = used, satellitesSeen = status.satelliteCount)
                }
            }
            m.registerGnssStatusCallback(ContextCompat.getMainExecutor(context), cb)
            gnss = cb
            last = m.getLastKnownLocation(LocationManager.GPS_PROVIDER)
            val enabled = m.isProviderEnabled(LocationManager.GPS_PROVIDER)
            _status.value = Status(true, last, 0, 0, if (enabled) "waiting for a fix" else "GPS is switched off in the phone's settings")
        } catch (e: Exception) {
            AppLog.e("GPS", e)
            _status.value = Status(false, null, 0, 0, "GPS failed: ${e.message}")
        }
    }

    fun stop() {
        val m = manager ?: return
        m.removeUpdates(listener)
        gnss?.let { m.unregisterGnssStatusCallback(it) }
        gnss = null
        manager = null
        _status.value = Status(false, null, 0, 0, "off")
    }

    /** The phone's position for a packet heard now, or null when there is no recent fix. */
    fun current(): KismetV3.GpsFix? {
        val l = last ?: return null
        if (manager == null || System.currentTimeMillis() - l.time > MAX_AGE_MS) return null
        return KismetV3.GpsFix(
            lat = l.latitude,
            lon = l.longitude,
            alt = if (l.hasAltitude()) l.altitude.toFloat() else 0f,
            fix = if (l.hasAltitude()) 3 else 2,
            speed = if (l.hasSpeed()) l.speed else 0f,
            heading = if (l.hasBearing()) l.bearing else 0f,
            precision = if (l.hasAccuracy()) l.accuracy else 0f,
            tsSec = l.time / 1000,
            tsUsec = (l.time % 1000) * 1000,
            name = gpsName,
        )
    }
}
