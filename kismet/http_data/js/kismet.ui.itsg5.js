// SPDX-License-Identifier: GPL-2.0-or-later
"use strict";

/* The web UI of the ITSG5 phy (phy_itsg5.h): an icon for each kind of V2X station, what the
 * station says about itself in its device details, its station ID as a column the device list
 * search finds, and a V2X tab with a map of where the stations say they are -- their reported
 * positions, not where they were heard from, which is the device's location -- next to a table
 * of them. For IEEE 802.11bd (NGV, ITS-G5 Release 2): whether a station is an NGV one (a "Rel. 2"
 * column, and a "Release 2 (802.11bd)" group in its details), and a panel of the NGV PPDUs each
 * source heard, under the table. */

var local_uri_prefix = "";
if (typeof(KISMET_URI_PREFIX) !== 'undefined')
    local_uri_prefix = KISMET_URI_PREFIX;

const ITSG5 = 'ITSG5';

/* A Font Awesome icon for a station type (ETSI TS 102 894-2) */
function stationIcon(stationType) {
    switch (stationType) {
        case 1: return 'fa-street-view';            // pedestrian
        case 2: return 'fa-bicycle';
        case 3:
        case 4: return 'fa-motorcycle';
        case 6: return 'fa-bus';
        case 7:
        case 8:
        case 9: return 'fa-truck';
        case 15: return 'fa-tower-broadcast';       // roadside unit
        default: return 'fa-car';
    }
}

function hex8(v) {
    return ('0000000' + Number(v).toString(16).toUpperCase()).slice(-8);
}

function renderSpeed(mps) {
    return kismet_units.renderSpeed(mps * 3.6, 1);
}

/* Whether a station's heading is known (its itsg5.device record): it gave one with its last
 * reported position, or since. reported_heading is 0, north, for a station that never gave one. */
function headingKnown(its) {
    return its != null && its['itsg5.device.reported_heading_known'] == 1;
}

function plural(n, word) {
    return `${n} ${word}${n == 1 ? '' : 's'}`;
}

/* Whether a station is an IEEE 802.11bd (NGV, ITS-G5 Release 2) one, and why, from its
 * itsg5.device record: the first that applies of Duration/ID 2 in its group-addressed 802.11p
 * frames, Duration/ID 0 (an 802.11p station's value, and an NGV station's in an NGV-format PPDU, which
 * a source that decodes those can deliver), or none of them yet. EPD framing is no sign either way
 * (see the field's help). */
function ngvLine(its) {
    const n = (k) => Number((its || {})['itsg5.device.' + k] || 0);
    const dur2 = n('ngv_dur2_packets'), dur0 = n('ngv_dur0_packets');
    const other = n('ngv_dur_other_packets');

    if (dur2 > 0)
        return `Yes: Duration/ID 2 in ${plural(dur2, 'group-addressed frame')}` +
            (dur0 > 0 ? `; also Duration/ID 0 in ${dur0}` : '');
    if (dur0 > 0)
        return `No sign: Duration/ID 0 in ${plural(dur0, 'group-addressed frame')} (an 802.11p station's value; an NGV station's too in an NGV-format frame)`;
    if (other > 0)
        return 'Unknown: no group-addressed frames with Duration/ID 0 or 2 yet';
    return 'Unknown: no group-addressed frames yet';
}

const NGV_STATION_HELP = "Release 2 (IEEE 802.11bd, NGV) station: Duration/ID 2 in its group-addressed 802.11p frames";

kismet_ui.AddDeviceIcon((row) => {
    if (row['original_data']['kismet.device.base.phyname'] === ITSG5)
        return `<i class="fa ${stationIcon(row['original_data']['itsg5.device.station_type'])}"></i>`;
});

kismet_ui.AddHiddenDeviceColumn({'field': 'itsg5.device/itsg5.device.station_id', 'searchable': true});
kismet_ui.AddHiddenDeviceColumn({'field': 'itsg5.device/itsg5.device.station_type', 'searchable': false});

kismet_ui.AddDeviceRowHighlight({
    name: "V2X (ITS-G5) station",
    description: "Highlight all V2X stations: vehicles and roadside units heard on ITS-G5",
    priority: 100,
    defaultcolor: "#c6dbef",
    defaultenable: false,
    fields: [
        'kismet.device.base.phyname'
    ],
    selector: function(data) {
        return data['kismet.device.base.phyname'] === ITSG5;
    }
});

kismet_ui.AddDeviceDetail("itsg5", "V2X (ITS-G5)", 0, {
    filter: function(data) {
        return data['kismet.device.base.phyname'] === ITSG5;
    },
    draw: function(data, target) {
        // A field's own text comes from its draw: devicedata writes the raw value over what a
        // render alone makes, at once and at every live update
        target.devicedata(data, {
            "id": "itsg5Data",
            "fields": [
            {
                field: "itsg5.device/itsg5.device.station_id",
                title: "Station ID",
                liveupdate: true,
                filter: function(opts) {
                    return kismet.ObjectByString(opts['data'], "itsg5.device/itsg5.device.has_station_id") == 1;
                },
                draw: function(opts) {
                    return `${opts['value']} (${hex8(opts['value'])})`;
                },
                help: "The ITS station ID, from the header of the messages the station sends.  A station that changes its pseudonym changes its ID, its MAC address and its certificate together, and shows up as a new device.",
            },
            {
                field: "itsg5.device/itsg5.device.station_type_name",
                title: "Station type",
                liveupdate: true,
                empty: "<i>Unknown</i>",
                help: "What the station says it is: a passenger car, a bus, a roadside unit... from its CAMs, or else from its GeoNetworking address.",
            },
            {
                field: "itsg5.device/itsg5.device.gn_address",
                title: "GeoNetworking address",
                liveupdate: true,
                filterOnEmpty: true,
                help: "The station's GeoNetworking address: a manual flag, the station type and its MAC address (MID).",
            },
            {
                field: "itsg5.device/itsg5.device.mobile",
                title: "Mobile",
                liveupdate: true,
                draw: function(opts) {
                    return opts['value'] ? "Yes" : "No (a fixed station)";
                },
                help: "The GeoNetworking mobility flag: the station moves.  Roadside units do not.",
            },
            {
                field: "itsg5.device/itsg5.device.reported_time",
                groupTitle: "Reported position",
                filterOnZero: true,
                id: "itsg5_reported",
                fields: [
                {
                    field: "itsg5.device/itsg5.device.reported_lat",
                    title: "Position",
                    liveupdate: true,
                    draw: function(opts) {
                        const lat = opts['value'];
                        const lon = kismet.ObjectByString(opts['data'], "itsg5.device/itsg5.device.reported_lon");
                        return `${lat.toFixed(6)}, ${lon.toFixed(6)} <a target="_new" href="https://www.openstreetmap.org/?mlat=${lat}&mlon=${lon}">View on OpenStreetMap</a>`;
                    },
                    help: "Where the station says it is, from its CAMs or else from the position in its GeoNetworking header.  The device's own location is where it was heard from: the receiver's GPS position.",
                },
                {
                    field: "itsg5.device/itsg5.device.reported_alt",
                    title: "Altitude",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: function(opts) {
                        return kismet_units.renderHeightDistance(opts['value'], 1);
                    },
                },
                {
                    field: "itsg5.device/itsg5.device.reported_speed",
                    title: "Speed",
                    liveupdate: true,
                    draw: function(opts) {
                        return renderSpeed(opts['value']);
                    },
                },
                {
                    field: "itsg5.device/itsg5.device.reported_heading",
                    title: "Heading",
                    liveupdate: true,
                    draw: function(opts) {
                        if (!headingKnown(kismet.ObjectByString(opts['data'], "itsg5.device")))
                            return "<i>Unknown</i>";
                        return `${opts['value'].toFixed(1)}&deg; <i class="fa fa-location-arrow" style="transform: rotate(${opts['value'] - 45}deg)"></i>`;
                    },
                    help: "The heading the station reports, in degrees from north.  Unknown when its last reported position came with none.",
                },
                {
                    field: "itsg5.device/itsg5.device.reported_time",
                    title: "Reported",
                    liveupdate: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                ],
            },
            {
                field: "itsg5.device/itsg5.device.vehicle_length",
                groupTitle: "Vehicle",
                filterOnZero: true,
                id: "itsg5_vehicle",
                fields: [
                {
                    field: "itsg5.device/itsg5.device.vehicle_length",
                    title: "Length",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: function(opts) {
                        return opts['value'].toFixed(1) + " m";
                    },
                },
                {
                    field: "itsg5.device/itsg5.device.vehicle_width",
                    title: "Width",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: function(opts) {
                        return opts['value'].toFixed(1) + " m";
                    },
                },
                {
                    field: "itsg5.device/itsg5.device.vehicle_role",
                    title: "Role",
                    liveupdate: true,
                    filterOnEmpty: true,
                    help: "The vehicle's role, from its CAMs' low frequency container: default, public transport, rescue, emergency...",
                },
                ],
            },
            {
                field: "itsg5.device/itsg5.device.last_message_time",
                groupTitle: "Messages",
                id: "itsg5_messages",
                fields: [
                {
                    field: "itsg5.device/itsg5.device.last_message",
                    title: "Last message",
                    liveupdate: true,
                    draw: function(opts) {
                        const header = kismet.ObjectByString(opts['data'], "itsg5.device/itsg5.device.last_header_type");
                        return header ? `${opts['value']} (${header})` : opts['value'];
                    },
                    help: "The kind of the last message, and the GeoNetworking header it came in: SHB (single hop), TSB (topological), GBC (to an area), GUC (to a station)...",
                },
                {
                    field: "itsg5.device/itsg5.device.last_message_time",
                    title: "Last packet",
                    liveupdate: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                { field: "itsg5.device/itsg5.device.cam_packets", title: "CAMs", liveupdate: true, filterOnZero: true },
                { field: "itsg5.device/itsg5.device.denm_packets", title: "DENMs", liveupdate: true, filterOnZero: true },
                { field: "itsg5.device/itsg5.device.spatem_packets", title: "SPATEMs", liveupdate: true, filterOnZero: true },
                { field: "itsg5.device/itsg5.device.mapem_packets", title: "MAPEMs", liveupdate: true, filterOnZero: true },
                { field: "itsg5.device/itsg5.device.ivim_packets", title: "IVIMs", liveupdate: true, filterOnZero: true },
                { field: "itsg5.device/itsg5.device.cpm_packets", title: "CPMs", liveupdate: true, filterOnZero: true },
                { field: "itsg5.device/itsg5.device.vam_packets", title: "VAMs", liveupdate: true, filterOnZero: true },
                {
                    field: "itsg5.device/itsg5.device.other_packets",
                    title: "Other",
                    liveupdate: true,
                    filterOnZero: true,
                    help: "Packets with another kind of message, or none (GeoNetworking beacons)",
                },
                {
                    field: "itsg5.device/itsg5.device.forwarded_packets",
                    title: "Forwarded",
                    liveupdate: true,
                    filterOnZero: true,
                    help: "Packets this station forwarded for other stations (fewer hops left than they started with).  What they say is the other stations', and is not shown here.",
                },
                ],
            },
            {
                field: "itsg5.device/itsg5.device.ngv_capable",
                groupTitle: "Release 2 (802.11bd)",
                id: "itsg5_ngv",
                fields: [
                {
                    field: "itsg5.device/itsg5.device.ngv_capable",
                    title: "NGV capable",
                    liveupdate: true,
                    draw: function(opts) {
                        return ngvLine(kismet.ObjectByString(opts['data'], "itsg5.device"));
                    },
                    help: "Whether the station is an IEEE 802.11bd (NGV, ITS-G5 Release 2) one.  An NGV station sets the Duration/ID of the group-addressed frames it sends in 802.11p-format PPDUs to 2 (IEEE 802.11-2024 31.2.1), and an 802.11p station to 0 (9.2.5, with the TXOP limit of 0 of 10.23.2.9).  In an NGV-format PPDU an NGV station sends 0 too, so a station heard only in those, from a source that decodes them, is not marked.  Once seen to be one, a station stays one.",
                },
                {
                    field: "itsg5.device/itsg5.device.ngv_epd_packets",
                    title: "EPD frames",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: function(opts) {
                        return `${plural(opts['value'], 'frame')} in EPD framing`;
                    },
                    help: "Frames with the GeoNetworking EtherType right after the 802.11 header (EPD), not in LLC/SNAP.  No sign of an NGV station: ETSI EN 303 797 keeps EPD for NGV-format PPDUs, but IEEE 802.11-2024 (Annex E.2.3, E.2.4) asks for it on every MSDU in the 5.9 GHz band, and an 802.11p receiver hears only 802.11p-format PPDUs.",
                },
                {
                    field: "itsg5.device/itsg5.device.ngv_dur_other_packets",
                    title: "Other Duration/ID",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: function(opts) {
                        const last = kismet.ObjectByString(opts['data'], "itsg5.device/itsg5.device.ngv_last_duration");
                        return `${plural(opts['value'], 'frame')} (last ${last})`;
                    },
                    help: "Group-addressed frames with a Duration/ID other than 0 or 2, and the Duration/ID of the last group-addressed frame.  An NGV station's repeated copies of a frame (NON_NGV_10 repetition) may carry any.",
                },
                {
                    field: "itsg5.device/itsg5.device.ngv_first_time",
                    title: "First NGV sign",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                {
                    field: "itsg5.device/itsg5.device.ngv_last_time",
                    title: "Last NGV sign",
                    liveupdate: true,
                    filterOnZero: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                ],
            },
            {
                field: "itsg5.device/itsg5.device.secured_packets",
                groupTitle: "Security",
                filterOnZero: true,
                id: "itsg5_security",
                fields: [
                { field: "itsg5.device/itsg5.device.secured_packets", title: "Signed packets", liveupdate: true },
                {
                    field: "itsg5.device/itsg5.device.its_aid",
                    title: "ITS-AID",
                    liveupdate: true,
                    filterOnZero: true,
                    help: "The application the last signed packet was signed for (its PSID): 36 cooperative awareness, 37 decentralized notification, 137 SPAT, 138 MAP...",
                },
                { field: "itsg5.device/itsg5.device.signer", title: "Signer", liveupdate: true, filterOnEmpty: true },
                {
                    field: "itsg5.device/itsg5.device.signer_id",
                    title: "Certificate",
                    liveupdate: true,
                    filterOnEmpty: true,
                    help: "The HashedId8 of the certificate the station signs with: the last 8 bytes of its SHA-256 hash.  Stations send it in place of the whole certificate most of the time.",
                },
                ],
            },
            {
                field: "itsg5.device/itsg5.device.denm_time",
                groupTitle: "Last DENM",
                filterOnZero: true,
                id: "itsg5_denm",
                fields: [
                {
                    field: "itsg5.device/itsg5.device.denm_cause_name",
                    title: "Cause",
                    liveupdate: true,
                    draw: function(opts) {
                        const cause = kismet.ObjectByString(opts['data'], "itsg5.device/itsg5.device.denm_cause");
                        const sub = kismet.ObjectByString(opts['data'], "itsg5.device/itsg5.device.denm_sub_cause");
                        return `${opts['value']} (${cause}/${sub})`;
                    },
                    help: "What the station's last DENM warned about, and its cause and sub cause codes (ETSI TS 102 894-2).",
                },
                {
                    field: "itsg5.device/itsg5.device.denm_time",
                    title: "Received",
                    liveupdate: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                ],
            },
            ],
        });
    },
});

/* The V2X tab: a map of the stations' reported positions and a table of the stations */

/* Only the stations heard in the last 10 minutes, by Kismet's clock, are shown. A V2X station
 * changes its pseudonym -- its MAC address, station ID and certificate together -- every few
 * minutes and is a new device each time, so the others are stations gone, or heard under another
 * name since; a station that drops out of the window drops off the map. When none were heard in
 * the last 10 minutes -- a pcap replayed with its own times, or a receiver that has heard nothing
 * since -- the stations heard in the 10 minutes up to the last one heard are shown instead,
 * dimmed, and the tab says when that was. A packet from a remote source takes the time it reached
 * Kismet, unless the source keeps its own times (timestamp=false in its definition, or
 * override_remote_timestamp=false in Kismet's config, which makes that every remote source's
 * default). One from a local board has the board's time: the Kismet machine's time at the
 * source's last START, run on by the board's own clock, and moved by the helper by as much as the
 * machine's clock has been set since (a Raspberry Pi without a real-time clock that gets NTP or
 * GPS time after Kismet started). What is not followed is the board's crystal running a few parts
 * per million off, about a second a day for as long as the source stays open. A source whose
 * times are off, either way, keeps its stations on longer (ahead) or drops them sooner (behind). */
const V2X_WINDOW = 600;
const V2X_FIELDS = [
    'kismet.device.base.key',
    'kismet.device.base.macaddr',
    'kismet.device.base.commonname',
    'kismet.device.base.username',
    'kismet.device.base.type',
    'kismet.device.base.last_time',
    'kismet.device.base.packets.total',
    'itsg5.device',
];

var v2xMap = null;
var v2xMarkers = {};
var v2xTable = null;
var v2xTimer = -1;
var v2xMapsOk = false;
// When the last station was heard, once none has been in the last 10 minutes; 0 until it is known
var v2xNewest = 0;
// The poll running was sent at once, not 2 s after the last one (pollV2xLast allows one a round)
var v2xAtOnce = false;

/* Leaflet comes with Kismet, and the ADS-B module may have loaded it already */
if (typeof(L) === 'undefined') {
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
:root { --itsg5-panel-background: white; }
[data-theme="dark"] {
    --itsg5-panel-background: #222;
    --itsg5-map-tiles-filter: brightness(0.6) invert(1) contrast(3) hue-rotate(200deg) saturate(0.3) brightness(0.7);
}
.itsg5-map-tiles { filter: var(--itsg5-map-tiles-filter, none); }
#itsg5_v2x { overflow: hidden !important; }
#itsg5-holder { isolation: isolate; }
.itsg5-panel { position: absolute; z-index: 500; padding: 10px; border: 1px solid black; background: var(--itsg5-panel-background); }
.itsg5-ngv { flex: 0 0 auto; max-height: 40%; overflow: auto; margin-top: 5px; border-top: 1px solid #888; }
`)
    .appendTo('head');

/* The 802.11bd (NGV) activity panel, under the stations: what each source heard of NGV PPDUs on
 * each frequency, from /phy/ITSG5/ngv_activity.json (phy_itsg5.h) */
const NGV_PANEL_HELP = "An ESP32-C5 cannot decode 802.11bd (NGV) PPDUs, but it hears their 802.11p-style preamble. With ngv=on the board passes on frames it received with a bad FCS, and Kismet recognises an NGV PPDU by the RL-SIG, NGV-SIG and RNGV-SIG an 802.11p receiver decodes as the first 7 octets (IEEE 802.11-2024 clause 32). The sender's address is in the part the board cannot decode, so no station is known.";
const NGV_EMPTY = "No FCS-failed frames from an ITS-G5 source. The NGV detector is off unless a source has ngv=on (or ngv=all) in its definition, and Kismet's itsg5_ngv_detect is true (the default).";
const NGV_NO_MATCH = "FCS-failed frames arrive, but none is an 802.11bd (NGV) PPDU.";
const NGV_ERROR = "NGV activity is not available from this Kismet server.";
const NGV_POLL_MS = 5000;

kismet_ui_tabpane.AddTab({
    id: 'itsg5_v2x',
    tabTitle: 'V2X',
    expandable: false,
    // The content is made at once, not on document ready: the tab pane activates the tab it
    // remembers, which can be this one, as soon as it has made them all, before any ready
    // callback has run
    createCallback: function(div) {
        div.html(`
<div id="itsg5-holder" style="height: 100%; width: 100%; position: relative;">
    <div id="itsg5-warning" class="itsg5-panel" style="top: 10%; left: 20%; right: 45%;">
        <p><b>Warning!</b>
        <p>The map loads its tiles from the OpenStreetMap servers: your browser connects to them, and the area it asks for says where the V2X stations, and so this receiver, are.
        <p><input id="itsg5-dontwarn" type="checkbox"> Don't warn me again
        <p><button id="itsg5-continue">Show the map</button>
    </div>
    <div id="itsg5-map" style="position: absolute; top: 0; bottom: 0; left: 0; right: 40%;"></div>
    <div style="position: absolute; top: 0; bottom: 0; right: 0; width: 40%; display: flex; flex-direction: column; padding-left: 5px;">
        <div style="padding: 5px;" title="The stations heard in the last 10 minutes, by Kismet's clock. When there are none -- a pcap replayed with its own times, or a receiver that has heard nothing since -- the stations heard in the 10 minutes up to the last one heard, dimmed on the map."><i class="fa fa-car"></i> <span id="itsg5-summary">No V2X stations heard in the last 10 minutes</span></div>
        <div id="itsg5-stations" style="flex: 1; font-size: 80%;"></div>
        <div id="itsg5-ngv-panel" class="itsg5-ngv">
            <div id="itsg5-ngv-title" style="padding: 5px;"><i class="fa fa-wave-square"></i> <b>802.11bd (NGV) activity</b></div>
            <div id="itsg5-ngv-state" style="padding: 0 5px 5px 5px; font-size: 80%;"></div>
            <div id="itsg5-ngv" style="font-size: 80%;"></div>
        </div>
    </div>
</div>`);
        $('#itsg5-ngv-title').attr('title', NGV_PANEL_HELP);
    },
    activateCallback: function() {
        activateV2x();
        // Leaflet measures its container when the window is resized, and a hidden one is 0x0
        if (v2xMap != null)
            v2xMap.invalidateSize();
    },
    priority: -90,
}, 'center');

/* The text of a string that kismet.sanitizeObject escaped for HTML. A textarea's content is never
 * markup: the entities are decoded, and nothing in it becomes an element. */
function v2xText(html) {
    const t = document.createElement('textarea');
    t.innerHTML = html == null ? '' : String(html);
    return t.value;
}

/* The browser's own tooltip on column headers, set once the table is made: Tabulator's headerTooltip
 * stays after the mouse leaves, as its cell tooltips did */
function v2xHeaderTitles(table, sel, titles) {
    table.on('tableBuilt', () => {
        for (const [field, title] of Object.entries(titles)) {
            const h = document.querySelector(`${sel} .tabulator-col[tabulator-field="${field}"]`);
            if (h != null)
                h.title = title;
        }
    });
}

/* A text column's cell: its text as text (Tabulator's own plaintext formatter would escape the
 * text again), and all of it in the browser's own tooltip, which goes when the mouse leaves the
 * cell (Tabulator's stays until a click, over the row below) */
function v2xTextCell(cell) {
    const text = cell.getValue() == null ? '' : String(cell.getValue());
    cell.getElement().title = text;
    return document.createTextNode(text);
}

function activateV2x() {
    if (v2xTable != null)
        return;

    v2xTable = new Tabulator('#itsg5-stations', {
        layout: 'fitColumns',
        movableColumns: false,
        dataLoader: false,
        sortMode: "local",
        pagination: true,
        paginationMode: "local",
        selectableRows: 1,
        // The short columns get a fixed width, and the station and its type share the rest: six
        // equal columns cut the station ID, the one thing that tells the rows apart. The text
        // columns sort as text: left to Tabulator, the sorter is picked from the first row's value
        // at the first sort, and a station ID such as 12345678 or 12E45678 would make it numbers.
        columns: [
            { field: 'name', title: 'Station', headerSort: true, sorter: 'string', minWidth: 90,
                widthGrow: 2, formatter: v2xTextCell },
            { field: 'type', title: 'Type', headerSort: true, sorter: 'string', minWidth: 60,
                widthGrow: 2, formatter: v2xTextCell },
            { field: 'speed', title: 'km/h', headerSort: true, hozAlign: 'right', width: 60,
                formatter: (c) => c.getValue() === null ? '' : (c.getValue() * 3.6).toFixed(0) },
            { field: 'heading', title: 'Hdg', headerSort: false, hozAlign: 'right', width: 50,
                formatter: (c) => c.getValue() === null ? '' : c.getValue().toFixed(0) },
            { field: 'last', title: 'Last', headerSort: true, sorter: 'string', width: 65,
                formatter: v2xTextCell },
            { field: 'packets', title: 'Pkts', headerSort: true, hozAlign: 'right', width: 65 },
            // 802.11bd: yes, or nothing; the cell's title says why, and the header's what it is. Wide
            // enough for its title beside the sort arrow.
            { field: 'rel2', title: 'Rel. 2', width: 64, hozAlign: 'center', headerSort: true,
                sorter: 'number',
                formatter: (c) => {
                    c.getElement().title = c.getRow().getData().rel2_why || '';
                    return document.createTextNode(c.getValue() ? 'yes' : '');
                } },
        ],
    });

    v2xHeaderTitles(v2xTable, '#itsg5-stations', { rel2: NGV_STATION_HELP });

    v2xTable.on("rowClick", (e, row) => {
        const m = v2xMarkers[row.getData()['id']];
        if (m != null && v2xMap != null) {
            v2xMap.panTo(m.getLatLng());
            m.openPopup();
        }
    });

    v2xMapsOk = kismet.getStorage('kismet.itsg5.maps_ok', false);
    if (v2xMapsOk)
        $('#itsg5-warning').hide();

    $('#itsg5-continue').on('click', function() {
        if ($('#itsg5-dontwarn').is(":checked"))
            kismet.putStorage('kismet.itsg5.maps_ok', true);
        $('#itsg5-warning').hide();
        v2xMapsOk = true;
    });

    pollV2x();
    activateNgv();
}

/* The 802.11bd (NGV) activity panel */

var ngvTable = null;
var ngvTimer = -1;

function activateNgv() {
    if (ngvTable != null)
        return;

    ngvTable = new Tabulator('#itsg5-ngv', {
        layout: 'fitColumns',
        movableColumns: false,
        dataLoader: false,
        sortMode: "local",
        placeholder: '',
        columns: [
            { field: 'source', title: 'Source', headerSort: true, sorter: 'string', minWidth: 70,
                widthGrow: 2, formatter: v2xTextCell },
            { field: 'channel', title: 'Ch', headerSort: true, sorter: 'number', width: 50,
                formatter: v2xTextCell },
            { field: 'fcs_failed', title: 'FCS-failed', headerSort: true, sorter: 'number', hozAlign: 'right',
                width: 95,
                formatter: (c) => {
                    c.getElement().title = c.getRow().getData().fcs_why;
                    return document.createTextNode(String(c.getValue()));
                } },
            { field: 'matches', title: 'NGV PPDUs', headerSort: true, sorter: 'number', hozAlign: 'right',
                width: 100,
                formatter: (c) => {
                    c.getElement().title = c.getRow().getData().match_why;
                    return document.createTextNode(String(c.getValue()));
                } },
            { field: 'sig', title: 'Last NGV-SIG', headerSort: false, minWidth: 90, widthGrow: 3,
                formatter: v2xTextCell },
            // By the time, not by its text (which starts with the month's name)
            { field: 'last', title: 'Last seen', headerSort: true, width: 115,
                sorter: (a, b, ra, rb) => ra.getData().last_ts - rb.getData().last_ts,
                formatter: v2xTextCell },
        ],
    });
    v2xHeaderTitles(ngvTable, '#itsg5-ngv', {
        fcs_failed: 'Frames the source passed on with a bad FCS',
        matches: "Of them, 802.11bd (NGV) PPDUs; the cell's title says how many were strict matches (the RNGV-SIG repeats all of the NGV-SIG)",
    });
    pollNgv();
}

function scheduleNgv(delay) {
    if (ngvTimer != -1)
        clearTimeout(ngvTimer);
    ngvTimer = setTimeout(pollNgv, delay);
}

/* Every 5 s while the tab is shown */
function pollNgv() {
    if (!kismet_ui.window_visible || $('#itsg5-holder').is(':hidden')) {
        scheduleNgv(NGV_POLL_MS);
        return;
    }

    $.get(local_uri_prefix + 'phy/ITSG5/ngv_activity.json')
        .done(function(d) {
            try {
                updateNgv(kismet.sanitizeObject(d));
            } catch (e) {
                console.log("itsg5 ngv", e);
            }
        })
        .fail(function() {
            ngvState(NGV_ERROR, []);
        })
        .always(function() {
            scheduleNgv(NGV_POLL_MS);
        });
}

function ngvState(text, rows) {
    const shown = $('#itsg5-ngv').is(':visible');

    $('#itsg5-ngv-state').text(text).toggle(text !== '');
    $('#itsg5-ngv').toggle(rows.length > 0);
    if (ngvTable == null)
        return;
    ngvTable.replaceData(rows)
        .then(() => {
            // A table made or filled while hidden is measured again once it shows
            if (!shown && rows.length > 0)
                ngvTable.redraw(true);
        })
        .catch(() => {});
}

/* A time in seconds, as the rest of the tab shows them; '' for none */
function ngvTime(t) {
    return t > 0 ? kismet_ui.RenderTrimmedTime({ value: t }).trim() : '';
}

/* The last NGV-SIG: "10 MHz, NGV-MCS 3, LTF 2x, midamble 8" */
function ngvSig(r) {
    const k = (n) => r['itsg5.ngv.' + n];

    if (!(k('matches') > 0))
        return '';
    let s = k('last_ndp') ? `${k('last_bw')} MHz, NGV ranging NDP, ${plural(k('last_n_ltf'), 'NGV-LTF')}` :
        `${k('last_bw')} MHz, NGV-MCS ${k('last_mcs')}, LTF ${v2xText(k('last_ltf'))}, midamble ${k('last_midamble')}`;
    if (k('last_nss') > 1)
        s += `, ${k('last_nss')} streams`;
    // A 10 MHz receiver hears one half of a 20 MHz PPDU, whose legacy preamble each half repeats
    if (k('last_bw') == 20)
        s += '; seen through one 10 MHz half';
    return s;
}

function updateNgv(list) {
    if (!Array.isArray(list)) {
        ngvState(NGV_ERROR, []);
        return;
    }

    let matched = false;
    const rows = list.map((r) => {
        const k = (n) => r['itsg5.ngv.' + n];
        const last_ts = Number((k('matches') > 0 ? k('last_time') : k('last_fcs_failed_time')) || 0);

        matched = matched || k('matches') > 0;
        return {
            id: `${k('datasource')}/${k('frequency')}`,
            source: v2xText(k('datasource_name') || k('datasource')),
            channel: v2xText(k('channel')),
            fcs_failed: k('fcs_failed'),
            fcs_why: `${k('short')} too short (or metadata only), ${k('other_rate')} at a rate other than 3 Mb/s, ${k('bad_length')} of a length no NGV PPDU has, ${k('candidates')} tried for one; the last at ${ngvTime(k('last_fcs_failed_time'))}`,
            matches: k('matches'),
            match_why: `${plural(k('matches'), 'NGV PPDU')}, ${k('strict_matches')} strict (the RNGV-SIG repeats all of the NGV-SIG), ${k('alt_length_matches')} with the other LENGTH, ${plural(k('ndp_matches'), 'ranging NDP')}, ${k('cut_matches') || 0} in frames cut short` +
                (k('matches') > 0 ? `; the last at ${k('last_signal')} dBm, ${k('last_l_length')} octets, ${k('last_txtime')} us, NGV-SIG ${v2xText(k('last_sig'))}` : ''),
            sig: ngvSig(r),
            last: ngvTime(last_ts),
            last_ts: last_ts,
        };
    });

    if (rows.length === 0)
        ngvState(NGV_EMPTY, rows);
    else
        ngvState(matched ? '' : NGV_NO_MATCH, rows);
}

function scheduleV2x(delay) {
    if (v2xTimer != -1)
        clearTimeout(v2xTimer);
    v2xAtOnce = delay == 0;
    v2xTimer = setTimeout(pollV2x, delay);
}

function pollV2x() {
    if (!kismet_ui.window_visible || $('#itsg5-holder').is(':hidden')) {
        scheduleV2x(2000);
        return;
    }

    // The stations heard in the last 10 minutes: a negative time is relative to Kismet's clock
    v2xDevices(-V2X_WINDOW, V2X_FIELDS)
        .done(function(d) {
            let none = false;

            try {
                d = kismet.sanitizeObject(d);
                none = d.length === 0;
                if (!none) {
                    v2xNewest = 0;
                    updateV2x(d, 0);
                }
            } catch (e) {
                console.log("itsg5 map", e);
            }

            if (none)
                pollV2xLast();
            else
                scheduleV2x(2000);
        })
        .fail(function() {
            scheduleV2x(2000);
        });
}

/* None heard in the last 10 minutes: the stations heard in the 10 minutes up to the last one
 * heard. Until that is known (v2xNewest 0), only the times are asked for, of all the stations. */
function pollV2xLast() {
    const timesOnly = v2xNewest == 0;
    const before = v2xNewest;
    // Never below 0, which Kismet would take as relative to its clock (a pcap stamped near 1970)
    const since = timesOnly ? 0 : Math.max(0, v2xNewest - V2X_WINDOW);
    let again = false;

    v2xDevices(since, timesOnly ? ['kismet.device.base.last_time'] : V2X_FIELDS)
        .done(function(d) {
            try {
                d = kismet.sanitizeObject(d);
                for (const dev of d)
                    v2xNewest = Math.max(v2xNewest, dev['kismet.device.base.last_time'] || 0);
                // None in the window, which the last one heard always is in, unless it has gone
                // since (Kismet restarted, say): it is looked for again. No stations at all, and
                // the tab says so.
                if (!timesOnly && d.length === 0)
                    v2xNewest = 0;
                // Straight on to the stations once the last one heard is known. And again at once,
                // not drawn, when one was heard more than 10 minutes after the last one known: it
                // may have been heard in the last 10 minutes, after they were asked for. Once a
                // round only: a replay that jumps on at every answer would never be drawn, and
                // the stations of the window asked for hold all of the window up to v2xNewest.
                again = timesOnly ? v2xNewest > 0 : !v2xAtOnce && v2xNewest > before + V2X_WINDOW;
                if (!again)
                    updateV2x(d, v2xNewest);
            } catch (e) {
                console.log("itsg5 map", e);
            }
        })
        .always(function() {
            scheduleV2x(again ? 0 : 2000);
        });
}

function v2xDevices(since, fields) {
    return $.post(local_uri_prefix + `devices/views/phy-${ITSG5}/last-time/${since}/devices.json`,
        { json: JSON.stringify({ fields: fields }) });
}

/* Shows the stations of the window: the last 10 minutes (newest 0), or the 10 minutes up to
 * newest, when the last station was heard. The stations from before that are left out: they come
 * when the window asked for started 10 minutes before an earlier newest. */
function updateV2x(devices, newest) {
    const rows = [];
    const placed = [];

    for (const dev of devices) {
        const its = dev['itsg5.device'];
        if (its == null || typeof(its) !== 'object')
            continue;
        if (newest > 0 && (dev['kismet.device.base.last_time'] || 0) < newest - V2X_WINDOW)
            continue;

        const key = kismet.sanitizeId(dev['kismet.device.base.key']);
        const positioned = its['itsg5.device.reported_time'] > 0;
        const headed = positioned && headingKnown(its);
        const mac = kismet.censorMAC(dev['kismet.device.base.macaddr']);
        const name = kismet.censorString(dev['kismet.device.base.commonname']) || mac;
        const type = its['itsg5.device.station_type_name'] || '';
        // The name the user gave the device, which Kismet also makes its common name; 0, not a
        // string, when there is none
        const user = dev['kismet.device.base.username'];
        const named = typeof(user) === 'string' && user !== '';

        rows.push({
            id: key,
            // Kismet names a station by its type and its station ID, or by its type alone without
            // one: the type has a column of its own, so the table shows the ID, or the MAC address.
            // A name the user gave it is kept whole. The map's popup has the whole name. The table
            // holds text, not the HTML that sanitizeObject made of it (its cells show it as text).
            name: v2xText(type === '' || named ? name : name === type ? mac :
                name.startsWith(type + ' ') ? name.slice(type.length + 1) : name),
            type: v2xText(type),
            speed: positioned ? its['itsg5.device.reported_speed'] : null,
            heading: headed ? its['itsg5.device.reported_heading'] : null,
            last: v2xText(its['itsg5.device.last_message'] || ''),
            packets: dev['kismet.device.base.packets.total'],
            rel2: its['itsg5.device.ngv_capable'] == 1 ? 1 : 0,
            rel2_why: ngvLine(its),
        });

        if (positioned)
            placed.push({ key: key, name: name, its: its, headed: headed });
    }

    const stations = `${rows.length} V2X station${rows.length == 1 ? '' : 's'}`;
    // RenderTrimmedTime keeps the space after the seconds
    const heard = newest > 0 ?
        `None heard in the last 10 minutes. ${stations} heard in the 10 minutes up to ${kismet_ui.RenderTrimmedTime({ value: newest }).trim()}, when the last was heard` :
        `${stations} heard in the last 10 minutes`;
    $('#itsg5-summary').html(`${heard}, ${placed.length} with a reported position`);
    // Stations not heard in the last 10 minutes are dimmed
    const opacity = newest > 0 ? 0.5 : 1;

    // The map is made once there is something to show on it, the tiles may be fetched, and it can
    // be measured: an answer can land after the user left the tab, and a map made at 0x0 is
    // fitted at the wrong zoom, which it keeps
    if (v2xMap == null && v2xMapsOk && placed.length > 0 && $('#itsg5-map').is(':visible')) {
        v2xMap = L.map('itsg5-map');
        L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
            maxZoom: 19,
            attribution: '&copy; <a href="https://www.openstreetmap.org/copyright">OpenStreetMap</a>',
            className: 'itsg5-map-tiles',
        }).addTo(v2xMap);
        v2xMap.fitBounds(placed.map((p) => [p.its['itsg5.device.reported_lat'], p.its['itsg5.device.reported_lon']]),
            { maxZoom: 16, padding: [20, 20] });
    }

    if (v2xMap != null) {
        const seen = {};

        for (const p of placed) {
            const its = p.its;
            const lat = its['itsg5.device.reported_lat'];
            const lon = its['itsg5.device.reported_lon'];
            const st = its['itsg5.device.station_type'];
            // A moving station with a known heading is an arrow along it, the rest the icon of
            // their kind
            const html = st != 15 && its['itsg5.device.mobile'] && p.headed ?
                `<i class="fa fa-location-arrow" style="font-size: 18px; color: #2c7fb8; transform: rotate(${its['itsg5.device.reported_heading'] - 45}deg);"></i>` :
                `<i class="fa ${stationIcon(st)}" style="font-size: 18px; color: #2c7fb8;"></i>`;
            const icon = L.divIcon({ className: '', html: html, iconAnchor: [9, 9] });
            // The last message at its own time, as in the device's details, and the position's
            // time when that is older: the station's last packets gave none (no fix), and the
            // marker stays where it last said it was
            const lastTime = its['itsg5.device.last_message_time'];
            const placedTime = its['itsg5.device.reported_time'];
            const popup = `<b>${p.name}</b><br>
                ${its['itsg5.device.station_type_name'] || 'unknown'}<br>
                ${renderSpeed(its['itsg5.device.reported_speed'])}${p.headed ? `, ${its['itsg5.device.reported_heading'].toFixed(1)}&deg;` : ''}<br>
                Last: ${its['itsg5.device.last_message'] || ''}, ${kismet_ui.RenderTrimmedTime({ value: lastTime })}${placedTime < lastTime ? `<br>
                Position at ${kismet_ui.RenderTrimmedTime({ value: placedTime })}` : ''}`;

            seen[p.key] = true;
            if (p.key in v2xMarkers) {
                v2xMarkers[p.key].setLatLng([lat, lon]);
                v2xMarkers[p.key].setIcon(icon);
                v2xMarkers[p.key].setPopupContent(popup);
                v2xMarkers[p.key].setOpacity(opacity);
            } else {
                v2xMarkers[p.key] = L.marker([lat, lon], { icon: icon, opacity: opacity }).addTo(v2xMap).bindPopup(popup);
                v2xMarkers[p.key].on('click', () => {
                    v2xTable.deselectRow();
                    v2xTable.setPageToRow(p.key).then(() => v2xTable.selectRow(p.key)).catch(() => {});
                });
            }
        }

        for (const k in v2xMarkers) {
            if (!(k in seen)) {
                v2xMap.removeLayer(v2xMarkers[k]);
                delete v2xMarkers[k];
            }
        }
    }

    const selected = v2xTable.getSelectedRows().map((r) => r.getIndex());
    v2xTable.replaceData(rows)
        .then(() => {
            for (const i of selected)
                v2xTable.selectRow(i);
        })
        .catch(() => {});
}
