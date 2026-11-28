package io.github.oshrialmog.kismetremote.flash

import android.content.Context
import android.net.Uri
import io.github.oshrialmog.kismetremote.kismet.KismetHttp
import okhttp3.HttpUrl.Companion.toHttpUrl
import okhttp3.Request
import org.json.JSONObject
import java.io.IOException
import java.security.MessageDigest

/** What goes where in flash. */
class FirmwarePart(val offset: Int, val data: ByteArray, val name: String)

/** One firmware build for one chip: the parts and where they came from. */
class FirmwareImage(val chip: Chip, val label: String, val parts: List<FirmwarePart>) {
    val size: Int get() = parts.sumOf { it.data.size }
}

/** The builds of one firmware, one per chip, as an ESP Web Tools manifest lists them. */
class FirmwareSet(val name: String, val version: String, val builds: Map<Chip, () -> FirmwareImage>)

/**
 * Where firmware comes from: the build bundled with the app, the project's web flasher (whose
 * manifest is ESP Web Tools', the same format as the bundled one), or a file picked on the phone.
 */
object Firmware {
    const val DEFAULT_MANIFEST_URL = "https://oshri-almog.github.io/esp32c5-kismet-wifi-interface/manifest.json"
    private const val ASSET_DIR = "firmware"

    /**
     * Parses an ESP Web Tools manifest; [read] fetches a part by its path as the manifest writes
     * it. A path's "?sha256=<hex>" (the web flasher's cache key) is checked against the part.
     */
    fun parseManifest(text: String, read: (String) -> ByteArray): FirmwareSet {
        val o = JSONObject(text)
        val name = o.optString("name", "firmware")
        val version = o.optString("version", "")
        val builds = LinkedHashMap<Chip, () -> FirmwareImage>()
        val arr = o.getJSONArray("builds")
        for (i in 0 until arr.length()) {
            val b = arr.getJSONObject(i)
            val chip = Chip.byFamily(b.getString("chipFamily")) ?: continue
            val parts = b.getJSONArray("parts")
            val specs = (0 until parts.length()).map { parts.getJSONObject(it) }.map { it.getString("path") to it.getInt("offset") }
            builds[chip] = {
                FirmwareImage(chip, "$name $version".trim(), specs.map { (path, offset) ->
                    val data = read(path.substringBefore('?'))
                    val want = Regex("[?&]sha256=([0-9a-fA-F]{64})").find(path)?.groupValues?.get(1)?.lowercase()
                    if (want != null && sha256(data) != want) throw IOException("${path.substringBefore('?')} does not match its SHA-256")
                    FirmwarePart(offset, data, path.substringBefore('?').substringAfterLast('/'))
                })
            }
        }
        return FirmwareSet(name, version, builds)
    }

    /** The firmware bundled with the app (build-env/bundle-firmware.sh), or null when it has none. */
    fun bundled(context: Context): FirmwareSet? {
        val text = try {
            context.assets.open("$ASSET_DIR/manifest.json").bufferedReader().readText()
        } catch (_: IOException) {
            return null
        }
        return parseManifest(text) { path -> context.assets.open("$ASSET_DIR/$path").use { it.readBytes() } }
    }

    /** The firmware of an ESP Web Tools manifest on the web; its parts' paths are relative to it. Not on the main thread. */
    fun online(url: String): FirmwareSet {
        val base = url.toHttpUrl()
        fun get(u: String): ByteArray {
            KismetHttp.client.newCall(Request.Builder().url(u).build()).execute().use { r ->
                if (!r.isSuccessful) throw IOException("$u: HTTP ${r.code}")
                return r.body?.bytes() ?: throw IOException("$u: empty")
            }
        }
        val text = String(get(url), Charsets.UTF_8)
        return parseManifest(text) { path ->
            get(base.resolve(path)?.toString() ?: throw IOException("bad path $path in the manifest"))
        }
    }

    /**
     * A single image picked on the phone, written at [offset] (0 for a merged image). Its chip is
     * read from its own image header: where that chip's bootloader goes, or at its start.
     */
    fun fromFile(context: Context, uri: Uri, offset: Int): FirmwareImage {
        val data = context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
            ?: throw IOException("cannot read $uri")
        val name = uri.lastPathSegment?.substringAfterLast('/') ?: "image"
        val chip = chipOf(data, offset) ?: throw IOException("$name holds no ESP32-C5 or ESP32-S3 image header")
        return FirmwareImage(chip, name, listOf(FirmwarePart(offset, data, name)))
    }

    /** The chip an image written at [offset] is built for, from its ESP image header; null if none is found. */
    fun chipOf(data: ByteArray, offset: Int): Chip? {
        fun idAt(i: Int): Int? {
            if (i < 0 || i + 16 > data.size || (data[i].toInt() and 0xFF) != 0xE9) return null
            return (data[i + 12].toInt() and 0xFF) or ((data[i + 13].toInt() and 0xFF) shl 8)
        }
        for (c in Chip.entries) if (idAt(c.bootloaderOffset - offset) == c.chipId) return c
        return idAt(0)?.let { Chip.byId(it) }
    }

    /**
     * Refuses an image built for another chip: the ESP image header (magic 0xE9) where the
     * bootloader and the app go has the chip's id at byte 12. A part that holds no header where
     * one would be is not checked.
     */
    fun checkChip(image: FirmwareImage, chip: Chip) {
        var headers = 0
        for (at in listOf(chip.bootloaderOffset, 0x10000)) {
            for (p in image.parts) {
                val i = at - p.offset
                if (i < 0 || i + 16 > p.data.size) continue
                if ((p.data[i].toInt() and 0xFF) != 0xE9) continue
                headers++
                val id = (p.data[i + 12].toInt() and 0xFF) or ((p.data[i + 13].toInt() and 0xFF) shl 8)
                if (id != chip.chipId) {
                    val other = Chip.byId(id)?.label ?: "chip id $id"
                    throw IOException("this image is built for $other, and the board is an ${chip.label}")
                }
            }
        }
        if (headers == 0) {
            throw IOException(
                "no ESP image header where the ${chip.label}'s bootloader (0x%x) or app (0x10000) goes; ".format(chip.bootloaderOffset) +
                    "is this a merged image for offset 0x0?",
            )
        }
    }

    fun sha256(data: ByteArray): String = MessageDigest.getInstance("SHA-256").digest(data).joinToString("") { "%02x".format(it) }
    fun md5(data: ByteArray): String = MessageDigest.getInstance("MD5").digest(data).joinToString("") { "%02x".format(it) }
}
