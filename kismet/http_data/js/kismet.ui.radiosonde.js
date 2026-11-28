// SPDX-License-Identifier: GPL-2.0-or-later
"use strict";

/* The web UI of the RADIOSONDE phy (phy_radiosonde.h): a cloud icon for each radiosonde, what the
 * sonde says in its device details (each field only when a record had it), its serial as a column
 * the device list search finds, and a Radiosondes tab: a map of where the sondes say they are,
 * with their tracks, next to a table of them. Every string from a record is shown as text. */

var local_uri_prefix = "";
if (typeof(KISMET_URI_PREFIX) !== 'undefined')
    local_uri_prefix = KISMET_URI_PREFIX;

const RADIOSONDE = 'RADIOSONDE';

/* radiosonde.device.have's bits (phy_radiosonde.h, radiosonde_records.h) */
const RS_HAVE = {
    subtype: 1 << 0, decoder: 1 << 1, freq_hz: 1 << 2, snr_db: 1 << 3, frame: 1 << 4,
    datetime: 1 << 5, datetime_ref: 1 << 6, position: 1 << 7, alt: 1 << 8, position_ref: 1 << 9,
    vel_h: 1 << 10, vel_v: 1 << 11, heading: 1 << 12, temp: 1 << 13, humidity: 1 << 14,
    pressure: 1 << 15, sats: 1 << 16, batt: 1 << 17, burst_timer: 1 << 18, encrypted: 1 << 19,
    tx_freq: 1 << 20, serial_derived: 1 << 21,
};

function rsField(data, name) {
    return kismet.ObjectByString(data, 'radiosonde.device/radiosonde.device.' + name);
}

/* Whether any of the sonde's records had a field (its have bit) */
function rsHas(data, bit) {
    return (Number(rsField(data, 'have') || 0) & bit) != 0;
}

/* The text of a string that kismet.sanitizeObject escaped for HTML. A textarea's content is never
 * markup: the entities are decoded, and nothing in it becomes an element. */
function rsText(html) {
    const t = document.createElement('textarea');
    t.innerHTML = html == null ? '' : String(html);
    return t.value;
}

function rsPlural(n, word) {
    return `${n} ${word}${n == 1 ? '' : 's'}`;
}

function rsPosition(lat, lon) {
    return `${Number(lat).toFixed(5)}, ${Number(lon).toFixed(5)} <a target="_new" href="https://www.openstreetmap.org/?mlat=${Number(lat)}&mlon=${Number(lon)}">View on OpenStreetMap</a>`;
}

/* radiosonde_location, from /phy/RADIOSONDE/status.json: "target" or "receiver"; null until known */
var rsLocationMode = null;
var rsStatusAsked = 0;
var rsLocSpans = 0;

function rsLocationText(mode) {
    if (mode === 'receiver')
        return "Where the receiver was when it heard the sonde (radiosonde_location=receiver)";
    if (mode === 'target')
        return "Where the sonde says it is (radiosonde_location=target); a sonde without a position has no location";
    return "<i>Unknown</i>";
}

/* Asks for the status now and then; done() gets it, or null */
function rsStatus(done) {
    $.get(local_uri_prefix + 'phy/RADIOSONDE/status.json')
        .done(function(d) {
            d = kismet.sanitizeObject(d);
            if (d != null && typeof(d) === 'object' && typeof(d['radiosonde.status.location']) === 'string')
                rsLocationMode = d['radiosonde.status.location'];
            if (done)
                done(d);
        })
        .fail(function() {
            if (done)
                done(null);
        });
}

kismet_ui.AddDeviceIcon((row) => {
    if (row['original_data']['kismet.device.base.phyname'] === RADIOSONDE)
        return '<i class="fa fa-cloud"></i>';
});

kismet_ui.AddHiddenDeviceColumn({'field': 'radiosonde.device/radiosonde.device.serial', 'searchable': true});

kismet_ui.AddDeviceDetail("radiosonde", "Radiosonde", 0, {
    filter: function(data) {
        return data['kismet.device.base.phyname'] === RADIOSONDE;
    },
    draw: function(data, target) {
        const bit = (b) => (opts) => rsHas(opts['data'], b);
        target.devicedata(data, {
            "id": "radiosondeData",
            "fields": [
            {
                field: "radiosonde.device/radiosonde.device.serial",
                title: "Serial",
                liveupdate: true,
                help: "The sonde's serial in its last record, as the app's decoder gave it.",
            },
            {
                field: "radiosonde.device/radiosonde.device.serial_key",
                title: "Device of",
                liveupdate: true,
                filter: function(opts) {
                    return rsField(opts['data'], 'serial_key') !== rsField(opts['data'], 'serial');
                },
                help: "The serial this device is keyed by (its MAC address is made of it). An iMet-4 sends no serial: the app names it by its frequency and the time it was switched on, and names that are one sonde's are kept on the device of the first. A name of the frequency alone stands for any iMet-4 near it.",
            },
            {
                field: "radiosonde.device/radiosonde.device.serial_derived",
                title: "Serial from",
                liveupdate: true,
                filter: bit(RS_HAVE.serial_derived),
                draw: function(opts) {
                    return opts['value'] ? "The app's name for it (the sonde sends none)" : "The sonde";
                },
            },
            {
                field: "radiosonde.device/radiosonde.device.type",
                title: "Type",
                liveupdate: true,
            },
            {
                field: "radiosonde.device/radiosonde.device.subtype",
                title: "Model",
                liveupdate: true,
                filter: bit(RS_HAVE.subtype),
            },
            {
                field: "radiosonde.device/radiosonde.device.decoder",
                title: "Decoder",
                liveupdate: true,
                filter: bit(RS_HAVE.decoder),
            },
            {
                field: "radiosonde.device/radiosonde.device.freq_hz",
                title: "Frequency",
                liveupdate: true,
                filter: bit(RS_HAVE.freq_hz),
                draw: function(opts) {
                    return `${(opts['value'] / 1e6).toFixed(4)} MHz`;
                },
                help: "Where the app heard it: its channel's centre, measured anew at each detection.",
            },
            {
                field: "radiosonde.device/radiosonde.device.tx_freq_khz",
                title: "Set to send on",
                liveupdate: true,
                filter: bit(RS_HAVE.tx_freq),
                draw: function(opts) {
                    return `${(opts['value'] / 1000).toFixed(3)} MHz`;
                },
            },
            {
                field: "radiosonde.device/radiosonde.device.snr_db",
                title: "SNR",
                liveupdate: true,
                filter: bit(RS_HAVE.snr_db),
                draw: function(opts) {
                    return `${opts['value'].toFixed(1)} dB`;
                },
            },
            {
                field: "radiosonde.device/radiosonde.device.frame",
                title: "Frame",
                liveupdate: true,
                filter: bit(RS_HAVE.frame),
                help: "The decoder's own frame number: a counter for most sondes (an RS41's frame, a DFM's GPS seconds, an M10's or M20's GPS count), but an iMet-54's UTC time of day in seconds, which goes back to 0 at midnight.",
            },
            {
                field: "radiosonde.device/radiosonde.device.frames",
                id: "radiosonde_frames",
                title: "Records",
                liveupdate: true,
            },
            {
                field: "radiosonde.device/radiosonde.device.datetime",
                title: "Sonde's time",
                liveupdate: true,
                filter: bit(RS_HAVE.datetime),
                draw: function(opts) {
                    const ref = rsField(opts['data'], 'datetime_ref');
                    return rsHas(opts['data'], RS_HAVE.datetime_ref) ? `${opts['value']} (${ref})` : opts['value'];
                },
                help: "The sonde's own time, in the time scale given: GPS time runs 18 s ahead of UTC.",
            },
            {
                field: "radiosonde.device/radiosonde.device.reported_time",
                groupTitle: "Reported position",
                filterOnZero: true,
                id: "radiosonde_reported",
                fields: [
                {
                    field: "radiosonde.device/radiosonde.device.reported_lat",
                    title: "Position",
                    liveupdate: true,
                    draw: function(opts) {
                        return rsPosition(opts['value'], rsField(opts['data'], 'reported_lon'));
                    },
                    help: "Where the sonde says it is.",
                },
                {
                    field: "radiosonde.device/radiosonde.device.reported_alt",
                    title: "Altitude",
                    liveupdate: true,
                    filter: bit(RS_HAVE.alt),
                    draw: function(opts) {
                        const ref = rsField(opts['data'], 'position_ref');
                        const what = !rsHas(opts['data'], RS_HAVE.position_ref) ? '' :
                            ref === 'MSL' ? ' above mean sea level' : ' above the WGS-84 ellipsoid';
                        return kismet_units.renderHeightDistance(opts['value'], 0, true) + what;
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.vel_h",
                    title: "Speed",
                    liveupdate: true,
                    filter: bit(RS_HAVE.vel_h),
                    draw: function(opts) {
                        return `${opts['value'].toFixed(1)} m/s (${kismet_units.renderSpeed(opts['value'] * 3.6, 0)})`;
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.vel_v",
                    title: "Vertical speed",
                    liveupdate: true,
                    filter: bit(RS_HAVE.vel_v),
                    draw: function(opts) {
                        const v = opts['value'];
                        return `${v > 0 ? '+' : ''}${v.toFixed(1)} m/s (${v >= 0 ? 'ascending' : 'descending'})`;
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.heading",
                    title: "Heading",
                    liveupdate: true,
                    filter: bit(RS_HAVE.heading),
                    draw: function(opts) {
                        return `${opts['value'].toFixed(0)}&deg; <i class="fa fa-location-arrow" style="transform: rotate(${opts['value'] - 45}deg)"></i>`;
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.sats",
                    title: "Satellites",
                    liveupdate: true,
                    filter: bit(RS_HAVE.sats),
                },
                {
                    field: "radiosonde.device/radiosonde.device.reported_time",
                    title: "Reported",
                    liveupdate: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                {
                    field: "radiosonde.device/radiosonde.device.max_alt",
                    title: "Highest",
                    liveupdate: true,
                    filter: function(opts) {
                        return rsField(opts['data'], 'max_alt_time') > 0;
                    },
                    draw: function(opts) {
                        const when = kismet_ui.RenderTrimmedTime({ value: rsField(opts['data'], 'max_alt_time') });
                        return `${kismet_units.renderHeightDistance(opts['value'], 0, true)} at ${when}`;
                    },
                    help: "The highest altitude the sonde reported with a position: where it burst, once it comes down.",
                },
                {
                    field: "radiosonde.device/radiosonde.device.track",
                    title: "Track",
                    liveupdate: true,
                    draw: function(opts) {
                        const n = Array.isArray(opts['value']) ? opts['value'].length : 0;
                        return `${rsPlural(n, 'point')} (the last 60 at most), on the Radiosondes tab's map`;
                    },
                },
                ],
            },
            {
                field: "radiosonde.device/radiosonde.device.weather_time",
                groupTitle: "Weather",
                filterOnZero: true,
                id: "radiosonde_weather",
                fields: [
                {
                    field: "radiosonde.device/radiosonde.device.temp",
                    title: "Temperature",
                    liveupdate: true,
                    filter: bit(RS_HAVE.temp),
                    draw: function(opts) {
                        return kismet_units.renderTemperature(opts['value'], 1);
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.humidity",
                    title: "Humidity",
                    liveupdate: true,
                    filter: bit(RS_HAVE.humidity),
                    draw: function(opts) {
                        return `${opts['value'].toFixed(1)} %`;
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.pressure",
                    title: "Pressure",
                    liveupdate: true,
                    filter: bit(RS_HAVE.pressure),
                    draw: function(opts) {
                        return `${opts['value'].toFixed(1)} hPa`;
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.weather_time",
                    title: "Measured",
                    liveupdate: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                ],
            },
            {
                field: "radiosonde.device/radiosonde.device.frames",
                groupTitle: "Sonde",
                id: "radiosonde_sonde",
                fields: [
                {
                    field: "radiosonde.device/radiosonde.device.batt",
                    title: "Battery",
                    liveupdate: true,
                    filter: bit(RS_HAVE.batt),
                    draw: function(opts) {
                        return `${opts['value'].toFixed(2)} V`;
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.burst_timer",
                    title: "Burst timer",
                    liveupdate: true,
                    filter: bit(RS_HAVE.burst_timer),
                    draw: function(opts) {
                        const at = rsField(opts['data'], 'burst_timer_time');
                        /* Kismet's clock (from its status poll), so a skewed browser clock does
                         * not move the count-down; the browser's only before the first poll */
                        const now = Number(kismet.timestamp_sec) > 0 ? Number(kismet.timestamp_sec) : Date.now() / 1000;
                        const left = opts['value'] - Math.max(0, now - at);
                        const hms = (s) => `${Math.floor(s / 3600)}:${String(Math.floor(s / 60) % 60).padStart(2, '0')}:${String(Math.floor(s) % 60).padStart(2, '0')}`;
                        return left > 0 ? `${hms(left)} left (${hms(opts['value'])} at ${kismet_ui.RenderTrimmedTime({ value: at })})` :
                            `run out (${hms(opts['value'])} at ${kismet_ui.RenderTrimmedTime({ value: at })})`;
                    },
                    help: "An RS41's burst or kill timer: the time left when it was last received, run on by Kismet's clock.",
                },
                {
                    field: "radiosonde.device/radiosonde.device.encrypted",
                    title: "Encrypted",
                    liveupdate: true,
                    filter: bit(RS_HAVE.encrypted),
                    draw: function(opts) {
                        return opts['value'] ? "Yes: an RS41-SGM that sends no position anyone can read" : "No";
                    },
                },
                ],
            },
            {
                field: "radiosonde.device/radiosonde.device.receiver_time",
                groupTitle: "Receiver",
                filterOnZero: true,
                id: "radiosonde_receiver",
                fields: [
                {
                    field: "radiosonde.device/radiosonde.device.receiver_lat",
                    title: "Position",
                    liveupdate: true,
                    draw: function(opts) {
                        return rsPosition(opts['value'], rsField(opts['data'], 'receiver_lon'));
                    },
                    help: "Where the receiver (the phone) was when it heard the sonde last: the GPS of the packet.",
                },
                {
                    field: "radiosonde.device/radiosonde.device.receiver_alt",
                    title: "Altitude",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: function(opts) {
                        return kismet_units.renderHeightDistance(opts['value'], 0, true);
                    },
                },
                {
                    field: "radiosonde.device/radiosonde.device.receiver_time",
                    title: "At",
                    liveupdate: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                ],
            },
            {
                field: "radiosonde.device/radiosonde.device.frames",
                id: "radiosonde_locmode",
                title: "Device location",
                draw: function(opts) {
                    const id = 'radiosonde-locmode-' + (++rsLocSpans);
                    if (rsLocationMode == null) {
                        rsStatus(function() {
                            $('#' + id).html(rsLocationText(rsLocationMode));
                        });
                    }
                    return `<span id="${id}">${rsLocationText(rsLocationMode)}</span>`;
                },
                help: "Where Kismet puts a radiosonde's device: radiosonde_location in the Kismet config, target (the default) or receiver.",
            },
            ],
        });
    },
});

/* The Radiosondes tab: a map of the sondes' reported positions and tracks, and a table of them */

const RS_WINDOW = 10800;   // the last 3 hours, by Kismet's clock
const RS_FIELDS = [
    'kismet.device.base.key',
    'kismet.device.base.macaddr',
    'kismet.device.base.commonname',
    'kismet.device.base.last_time',
    'radiosonde.device',
];

var rsMap = null;
var rsMarkers = {};
var rsTracks = {};
var rsTable = null;
var rsTimer = -1;
var rsMapsOk = false;

/* Leaflet comes with Kismet, and the ADS-B or V2X module may have loaded it already */
if (typeof(L) === 'undefined' && $('script[src$="js/leaflet.js"]').length === 0) {
    $('<script>')
        .attr({ src: "js/leaflet.js" })
        .appendTo('head');
}
if ($('link[href$="css/leaflet.css"]').length === 0) {
    $('<link>')
        .attr({ type: 'text/css', rel: 'stylesheet', href: local_uri_prefix + 'css/leaflet.css' })
        .appendTo('head');
}

$('<style>')
    .text(`
:root { --radiosonde-panel-background: white; }
[data-theme="dark"] {
    --radiosonde-panel-background: #222;
    --radiosonde-map-tiles-filter: brightness(0.6) invert(1) contrast(3) hue-rotate(200deg) saturate(0.3) brightness(0.7);
}
.radiosonde-map-tiles { filter: var(--radiosonde-map-tiles-filter, none); }
#radiosondes { overflow: hidden !important; }
#radiosonde-holder { isolation: isolate; }
.radiosonde-panel { position: absolute; z-index: 500; padding: 10px; border: 1px solid black; background: var(--radiosonde-panel-background); }
`)
    .appendTo('head');

kismet_ui_tabpane.AddTab({
    id: 'radiosondes',
    tabTitle: 'Radiosondes',
    expandable: false,
    // The content is made at once, not on document ready: the tab pane activates the tab it
    // remembers, which can be this one, as soon as it has made them all
    createCallback: function(div) {
        div.html(`
<div id="radiosonde-holder" style="height: 100%; width: 100%; position: relative;">
    <div id="radiosonde-warning" class="radiosonde-panel" style="top: 10%; left: 3%; right: 70%;">
        <p><b>Warning!</b>
        <p>The map loads its tiles from the OpenStreetMap servers: your browser connects to them, and the area it asks for says where the radiosondes, and so this receiver, are.
        <p><input id="radiosonde-dontwarn" type="checkbox"> Don't warn me again
        <p><button id="radiosonde-continue">Show the map</button>
    </div>
    <div id="radiosonde-map" style="position: absolute; top: 0; bottom: 0; left: 0; right: 67%;"></div>
    <div style="position: absolute; top: 0; bottom: 0; right: 0; width: 67%; display: flex; flex-direction: column; padding-left: 5px;">
        <div style="padding: 5px;" title="The radiosondes heard in the last 3 hours, by Kismet's clock, and where Kismet puts their devices (radiosonde_location)"><i class="fa fa-cloud"></i> <span id="radiosonde-summary">No radiosondes heard in the last 3 hours</span></div>
        <div id="radiosonde-table" style="flex: 1; font-size: 80%;"></div>
    </div>
</div>`);
    },
    activateCallback: function() {
        activateRadiosondes();
        // Leaflet measures its container when the window is resized, and a hidden one is 0x0
        if (rsMap != null)
            rsMap.invalidateSize();
    },
    priority: -89,
}, 'center');

/* A text cell: the text as text, all of it in the browser's own tooltip */
function rsTextCell(cell) {
    const text = cell.getValue() == null ? '' : String(cell.getValue());
    cell.getElement().title = text;
    return document.createTextNode(text);
}

/* A number cell to a number of decimals; '' when the sonde never gave it */
function rsNumCell(decimals) {
    return (cell) => {
        const v = cell.getValue();
        return document.createTextNode(v == null ? '' : Number(v).toFixed(decimals));
    };
}

function activateRadiosondes() {
    if (rsTable != null)
        return;

    const tips = {};
    const num = (field, title, width, decimals, tip) => {
        tips[field] = tip;
        return { field: field, title: title, headerSort: true, sorter: 'number', hozAlign: 'right',
            width: width, formatter: rsNumCell(decimals) };
    };

    rsTable = new Tabulator('#radiosonde-table', {
        layout: 'fitColumns',
        movableColumns: false,
        dataLoader: false,
        sortMode: "local",
        pagination: true,
        paginationMode: "local",
        selectableRows: 1,
        placeholder: 'No radiosondes heard in the last 3 hours',
        // Text columns sort as text: a serial such as 12345678 would otherwise sort as a number
        columns: [
            { field: 'serial', title: 'Serial', headerSort: true, sorter: 'string', minWidth: 100, widthGrow: 3,
                formatter: rsTextCell },
            { field: 'type', title: 'Type', headerSort: true, sorter: 'string', width: 58, formatter: rsTextCell },
            { field: 'subtype', title: 'Model', headerSort: true, sorter: 'string', minWidth: 70, widthGrow: 2,
                formatter: rsTextCell },
            num('mhz', 'MHz', 68, 3, 'Frequency the app heard it on, MHz'),
            { field: 'last', title: 'Last', headerSort: true, sorter: 'number', width: 70,
                formatter: (c) => document.createTextNode(c.getValue() > 0 ?
                    kismet_ui.RenderTrimmedTime({ value: c.getValue() }).substring(11).trim() : '') },
            num('alt', 'Alt m', 62, 0, 'Altitude the sonde reports, m'),
            num('max_alt', 'Max m', 66, 0, 'Highest altitude it reported, m'),
            num('vel_v', 'V m/s', 62, 1, 'Vertical speed, m/s, + up'),
            num('temp', '\u00b0C', 50, 1, 'Temperature, \u00b0C'),
            num('humidity', 'RH %', 60, 0, 'Relative humidity, %'),
            num('pressure', 'hPa', 56, 1, 'Pressure, hPa'),
            num('batt', 'Batt', 56, 1, 'Battery, V'),
            num('sats', 'Sats', 54, 0, 'GPS satellites'),
            num('frames', 'Frames', 66, 0, 'Records taken'),
        ],
    });

    // The browser's own tooltip on the column headers (Tabulator's stays after the mouse leaves)
    rsTable.on('tableBuilt', () => {
        for (const [field, tip] of Object.entries(tips)) {
            const h = document.querySelector(`#radiosonde-table .tabulator-col[tabulator-field="${field}"]`);
            if (h != null)
                h.title = tip;
        }
    });

    rsTable.on("rowClick", (e, row) => {
        const d = row.getData();
        const m = rsMarkers[d['id']];
        if (m != null && rsMap != null) {
            rsMap.panTo(m.getLatLng());
            m.openPopup();
        }
        kismet_ui.DeviceDetailWindow(d['key']);
    });

    rsMapsOk = kismet.getStorage('kismet.radiosonde.maps_ok', false);
    if (rsMapsOk)
        $('#radiosonde-warning').hide();

    $('#radiosonde-continue').on('click', function() {
        if ($('#radiosonde-dontwarn').is(":checked"))
            kismet.putStorage('kismet.radiosonde.maps_ok', true);
        $('#radiosonde-warning').hide();
        rsMapsOk = true;
        pollRadiosondes();
    });

    pollRadiosondes();
}

function scheduleRadiosondes(delay) {
    if (rsTimer != -1)
        clearTimeout(rsTimer);
    rsTimer = setTimeout(pollRadiosondes, delay);
}

/* Every 2 s while the tab is shown; the status (the location mode) every 30 s */
function pollRadiosondes() {
    if (!kismet_ui.window_visible || $('#radiosonde-holder').is(':hidden')) {
        scheduleRadiosondes(2000);
        return;
    }

    if (Date.now() - rsStatusAsked > 30000) {
        rsStatusAsked = Date.now();
        rsStatus(null);
    }

    $.post(local_uri_prefix + `devices/views/phy-${RADIOSONDE}/last-time/-${RS_WINDOW}/devices.json`,
            { json: JSON.stringify({ fields: RS_FIELDS }) })
        .done(function(d) {
            try {
                updateRadiosondes(kismet.sanitizeObject(d));
            } catch (e) {
                console.log("radiosonde tab", e);
            }
        })
        .always(function() {
            scheduleRadiosondes(2000);
        });
}

function updateRadiosondes(devices) {
    if (!Array.isArray(devices))
        return;

    const rows = [];
    const placed = [];
    const val = (rs, name, bit) => bit == 0 || (Number(rs['radiosonde.device.have'] || 0) & bit) ?
        rs['radiosonde.device.' + name] : null;

    for (const dev of devices) {
        const rs = dev['radiosonde.device'];
        if (rs == null || typeof(rs) !== 'object')
            continue;

        const key = kismet.sanitizeId(dev['kismet.device.base.key']);
        const positioned = rs['radiosonde.device.reported_time'] > 0;
        const freq = val(rs, 'freq_hz', RS_HAVE.freq_hz);

        rows.push({
            id: key,
            key: dev['kismet.device.base.key'],
            serial: rsText(kismet.censorString(rs['radiosonde.device.serial'] || '')),
            type: rsText(rs['radiosonde.device.type'] || ''),
            subtype: rsText(val(rs, 'subtype', RS_HAVE.subtype) || ''),
            mhz: freq == null ? null : freq / 1e6,
            last: dev['kismet.device.base.last_time'] || 0,
            alt: positioned ? val(rs, 'reported_alt', RS_HAVE.alt) : null,
            max_alt: rs['radiosonde.device.max_alt_time'] > 0 ? rs['radiosonde.device.max_alt'] : null,
            vel_v: val(rs, 'vel_v', RS_HAVE.vel_v),
            temp: val(rs, 'temp', RS_HAVE.temp),
            humidity: val(rs, 'humidity', RS_HAVE.humidity),
            pressure: val(rs, 'pressure', RS_HAVE.pressure),
            batt: val(rs, 'batt', RS_HAVE.batt),
            sats: val(rs, 'sats', RS_HAVE.sats),
            frames: rs['radiosonde.device.frames'],
        });

        if (positioned)
            placed.push({ key: key, rs: rs, name: kismet.censorString(rs['radiosonde.device.serial'] || '') });
    }

    const mode = rsLocationMode != null ? ` \u00b7 location: ${rsLocationMode}` : '';
    $('#radiosonde-summary').text(rows.length === 0 ? `No radiosondes heard in the last 3 hours${mode}` :
        `${rsPlural(rows.length, 'radiosonde')} heard in the last 3 hours, ${placed.length} with a reported position${mode}`);

    // The map is made once there is something to show on it, the tiles may be fetched, and it can
    // be measured: a map made at 0x0 is fitted at the wrong zoom, which it keeps
    if (rsMap == null && rsMapsOk && placed.length > 0 && typeof(L) !== 'undefined' &&
            $('#radiosonde-map').is(':visible')) {
        rsMap = L.map('radiosonde-map');
        L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
            maxZoom: 19,
            attribution: '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a>',
            className: 'radiosonde-map-tiles',
        }).addTo(rsMap);
        rsMap.fitBounds(placed.map((p) => [p.rs['radiosonde.device.reported_lat'], p.rs['radiosonde.device.reported_lon']]),
            { maxZoom: 12, padding: [30, 30] });
    }

    if (rsMap != null) {
        const seen = {};

        for (const p of placed) {
            const rs = p.rs;
            const lat = rs['radiosonde.device.reported_lat'];
            const lon = rs['radiosonde.device.reported_lon'];
            const alt = val(rs, 'reported_alt', RS_HAVE.alt);
            const vel = val(rs, 'vel_v', RS_HAVE.vel_v);
            // Strings in the popup are sanitizeObject's: escaped for HTML
            const popup = `<b>${p.name}</b><br>
                ${rs['radiosonde.device.type'] || ''}${val(rs, 'subtype', RS_HAVE.subtype) ? ' ' + rs['radiosonde.device.subtype'] : ''}<br>
                ${alt != null ? kismet_units.renderHeightDistance(alt, 0, true) : 'altitude unknown'}${vel != null ? `, ${vel > 0 ? '+' : ''}${vel.toFixed(1)} m/s` : ''}<br>
                Position at ${kismet_ui.RenderTrimmedTime({ value: rs['radiosonde.device.reported_time'] })}`;
            const track = Array.isArray(rs['radiosonde.device.track']) ?
                rs['radiosonde.device.track'].map((t) => [t['radiosonde.track.lat'], t['radiosonde.track.lon']]) : [];

            seen[p.key] = true;
            if (p.key in rsMarkers) {
                rsMarkers[p.key].setLatLng([lat, lon]);
                rsMarkers[p.key].setPopupContent(popup);
                rsTracks[p.key].setLatLngs(track);
            } else {
                rsTracks[p.key] = L.polyline(track, { color: '#2c7fb8', weight: 2, opacity: 0.7 }).addTo(rsMap);
                rsMarkers[p.key] = L.circleMarker([lat, lon], { radius: 7, color: '#08519c', weight: 2,
                    fillColor: '#6baed6', fillOpacity: 0.9 }).addTo(rsMap).bindPopup(popup);
                rsMarkers[p.key].on('click', () => {
                    rsTable.deselectRow();
                    rsTable.setPageToRow(p.key).then(() => rsTable.selectRow(p.key)).catch(() => {});
                });
            }
        }

        for (const k in rsMarkers) {
            if (!(k in seen)) {
                rsMap.removeLayer(rsMarkers[k]);
                rsMap.removeLayer(rsTracks[k]);
                delete rsMarkers[k];
                delete rsTracks[k];
            }
        }
    }

    const selected = rsTable.getSelectedRows().map((r) => r.getIndex());
    rsTable.replaceData(rows)
        .then(() => {
            for (const i of selected)
                rsTable.selectRow(i);
        })
        .catch(() => {});
}
