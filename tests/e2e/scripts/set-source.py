# set-source.py in.xml out.xml serial mode frequency gain extraArgs useGps(true|false)
#
# Conducted-test only: never transmit over the air.
#
# Rewrites the Kismet Remote app's shared_prefs/settings.xml so that one RTL-SDR
# dongle (by serial) is enabled with the given mode, centre frequency, gain and
# extra arguments; turns every ESP32-C5 board off, so the dongle under test is
# the only source; and sets useGps. Reads in.xml, writes out.xml. set-source.sh
# pulls the live settings.xml off the phone, calls this, and pushes it back.
import sys, json, html, re

src, dst, serial, mode, freq, gain, extra, gps = sys.argv[1:9]
x = open(src, encoding='utf-8').read()

m = re.search(r'<string name="rtl">(.*?)</string>', x, re.S)
rtl = json.loads(html.unescape(m.group(1)))
c = rtl[serial]
c.update(enabled=True, mode=mode, frequency=freq, gain=gain, extraArgs=extra, playback="")
x = x.replace(m.group(0), '<string name="rtl">' + html.escape(json.dumps(rtl, separators=(',', ':')), quote=True) + '</string>')

# Turn the ESP32-C5 boards off: only the dongle under test should be a source.
m = re.search(r'<string name="esp">(.*?)</string>', x, re.S)
if m:
    esp = json.loads(html.unescape(m.group(1)))
    for v in esp.values():
        v['enabled'] = False
    x = x.replace(m.group(0), '<string name="esp">' + html.escape(json.dumps(esp, separators=(',', ':')), quote=True) + '</string>')

x, n = re.subn(r'<boolean name="useGps" value="(true|false)" />', '<boolean name="useGps" value="%s" />' % gps, x)
if n == 0:
    x = x.replace('</map>', '    <boolean name="useGps" value="%s" />\n</map>' % gps)

open(dst, 'w', encoding='utf-8', newline='\n').write(x)
print(json.dumps(c), 'useGps', gps)
