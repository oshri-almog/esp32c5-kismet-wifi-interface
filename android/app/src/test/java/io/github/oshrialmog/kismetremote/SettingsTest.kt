package io.github.oshrialmog.kismetremote

import io.github.oshrialmog.kismetremote.esp.Radio
import org.json.JSONObject
import org.junit.Assert.assertEquals
import org.junit.Test

class SettingsTest {

    @Test fun boardSwitchRoundTrip() {
        val c = EspConfig(Radio.BTLE, enabled = false, channels = "", name = "s10-door")
        assertEquals(c, EspConfig.fromJson(JSONObject(c.toJson().toString())))
    }

    @Test fun v2xRoundTrip() {
        val c = EspConfig(Radio.ITS, enabled = true, channels = "172-184", name = "s10-v2x")
        assertEquals("its", c.toJson().getString("radio"))
        assertEquals(c, EspConfig.fromJson(JSONObject(c.toJson().toString())))
        assertEquals(EspConfig(Radio.ITS, channels = "180"), EspConfig.fromJson(JSONObject("""{"radio":"its","channels":"180"}""")))
    }

    /** Settings stored before the switch: a board that did not capture was radio "off". */
    @Test fun oldStoredSettings() {
        assertEquals(EspConfig(Radio.WIFI, enabled = false), EspConfig.fromJson(JSONObject("""{"radio":"off","channels":"","name":""}""")))
        assertEquals(EspConfig(Radio.BTLE, enabled = true), EspConfig.fromJson(JSONObject("""{"radio":"btle","channels":"","name":""}""")))
        assertEquals(EspConfig(Radio.ZIGBEE, enabled = true, channels = "15"), EspConfig.fromJson(JSONObject("""{"radio":"zigbee","channels":"15"}""")))
        assertEquals(EspConfig(), EspConfig.fromJson(JSONObject("{}")))
    }
}
