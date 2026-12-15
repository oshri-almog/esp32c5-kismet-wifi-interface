// SPDX-License-Identifier: GPL-2.0-or-later
"use strict";

/* The web UI of the IRIDIUM phy (phy_iridium.h): a satellite's and a receiving source's Iridium
 * activity in their device details, and an Iridium tab with a table of the satellites heard
 * (id, beams, last seen, last position) and one of the receiving sources' activity (bursts per
 * minute up and down, ring alerts, broadcasts, ACARS blocks). Aircraft heard over Iridium are on
 * the ADS-B tab (heard via SATCOM). Every string from a record is shown as text. */

var local_uri_prefix = "";
if (typeof(KISMET_URI_PREFIX) !== 'undefined')
    local_uri_prefix = KISMET_URI_PREFIX;

const IRIDIUM = 'IRIDIUM';
const IRIDIUM_WINDOW = 3600;    // the last hour, by Kismet's clock

/* The text of a string that kismet.sanitizeObject escaped for HTML, escaped once for HTML again */
function iridiumText(v) {
    return iridiumPlain(v).replace(/[&<>"'`=\/]/g, (c) => `&#${c.charCodeAt(0)};`);
}

function iridiumRow(path, title, draw, help) {
    const row = { field: path, title: title, liveupdate: true,
        draw: draw || ((opts) => iridiumText(opts['value'])) };
    if (help)
        row.help = help;
    return row;
}

kismet_ui.AddDeviceDetail('iridium_satellite', 'Iridium satellite', 0, {
    filter: function(data) {
        return data['kismet.device.base.phyname'] === IRIDIUM && data['iridium.satellite'] != null &&
            typeof(data['iridium.satellite']) === 'object';
    },
    draw: function(data, target) {
        const f = (n) => `iridium.satellite/iridium.satellite.${n}`;
        target.devicedata(data, {
            id: 'iridiumSatData',
            fields: [
                iridiumRow(f('sat_id'), 'Satellite id', null,
                    'The id the frames name: Iridium\'s own numbering, not a NORAD catalogue number.'),
                iridiumRow(f('beam_id'), 'Last beam'),
                iridiumRow(f('beams'), 'Beams heard', (opts) =>
                    Object.keys(opts['value'] || {}).map(Number).sort((a, b) => a - b).join(', ')),
                iridiumRow(f('source'), 'Last heard in', (opts) =>
                    iridiumText(opts['value']) === 'ira' ? 'ring alerts (IRA)' : 'broadcasts (IBC)'),
                iridiumRow(f('freq_khz'), 'Last frequency', (opts) => `${Number(opts['value'])} kHz`),
                iridiumRow(f('level_db'), 'Last level', (opts) => `${Number(opts['value'])} dB (relative)`),
                iridiumRow(f('frames'), 'Frames'),
                {
                    field: f('alt_km'),
                    title: 'Position',
                    liveupdate: true,
                    filterOnZero: true,
                    draw: (opts) => {
                        const lat = Number(kismet.ObjectByString(opts['data'], f('lat')));
                        const lon = Number(kismet.ObjectByString(opts['data'], f('lon')));
                        const t = Number(kismet.ObjectByString(opts['data'], f('position_time')));
                        const old = Date.now() / 1000 - t > 60 ? ' <i>(over 60 s old: it has moved on)</i>' : '';
                        return `${lat.toFixed(2)}, ${lon.toFixed(2)}, ${Number(opts['value'])} km${old}`;
                    },
                    help: 'The sub-satellite point its last ring alert gave: the satellite\'s own position, never the receiver\'s. A satellite moves about 7 km/s.',
                },
                iridiumRow(f('last_time'), 'Last heard', kismet_ui.RenderTrimmedTime),
            ],
        });
    },
});

kismet_ui.AddDeviceDetail('iridium_activity', 'Iridium activity', 0, {
    filter: function(data) {
        return data['kismet.device.base.phyname'] === IRIDIUM && data['iridium.activity'] != null &&
            typeof(data['iridium.activity']) === 'object';
    },
    draw: function(data, target) {
        const f = (n) => `iridium.activity/iridium.activity.${n}`;
        const n = (opts) => `${Number(opts['value'])}`;
        target.devicedata(data, {
            id: 'iridiumActivityData',
            fields: [
                iridiumRow(f('source_name'), 'Source'),
                iridiumRow(f('source_uuid'), 'Source UUID'),
                iridiumRow(f('interval_s'), 'Last interval', (opts) => `${Number(opts['value'])} s`),
                iridiumRow(f('bursts_dl'), 'Downlink bursts', n,
                    'Bursts from satellites in the last interval. Nothing of any one burst is kept.'),
                iridiumRow(f('bursts_ul'), 'Uplink bursts', n,
                    'Bursts from handsets and aircraft in the last interval: counted only, nothing of any one handset is kept.'),
                iridiumRow(f('bursts_other'), 'Other bursts', n),
                iridiumRow(f('ira'), 'Ring alerts', n),
                iridiumRow(f('ibc'), 'Broadcasts', n),
                iridiumRow(f('acars'), 'ACARS blocks', n),
                iridiumRow(f('satellites'), 'Satellites', n),
                iridiumRow(f('total_bursts_ul'), 'Uplink bursts since start', n),
                iridiumRow(f('total_bursts_dl'), 'Downlink bursts since start', n),
                iridiumRow(f('last_time'), 'Last record', kismet_ui.RenderTrimmedTime),
            ],
        });
    },
});

/* The Iridium tab */
var iridiumSatTable = null;
var iridiumActTable = null;
var iridiumTimer = -1;

/* The tab's data went through kismet.sanitizeObject, which writes & < > " ' ` = / as HTML
 * entities: decoded here into the text they stand for, which a text node shows as text */
function iridiumPlain(v) {
    if (v == null)
        return '';
    const t = document.createElement('textarea');
    t.innerHTML = String(v);
    return t.value;
}

function iridiumTextCell(cell) {
    const text = iridiumPlain(cell.getValue());
    cell.getElement().title = text;
    return document.createTextNode(text);
}

kismet_ui_tabpane.AddTab({
    id: 'iridium',
    tabTitle: 'Iridium',
    expandable: false,
    createCallback: function(div) {
        div.html(`
<div id="iridium-holder" style="height: 100%; width: 100%; display: flex; flex-direction: column; font-size: 80%;">
    <div style="padding: 5px;"><b>Satellites</b> heard in the last hour (positions from ring alerts: the satellite's own, never the receiver's)</div>
    <div id="iridium-sat-table" style="flex: 3;"></div>
    <div style="padding: 5px;"><b>Receiving sources</b>: what each heard of the band, per minute (counts only: nothing of any one handset)</div>
    <div id="iridium-act-table" style="flex: 2;"></div>
</div>`);
    },
    activateCallback: function() {
        activateIridium();
    },
    priority: -88,
}, 'center');

function activateIridium() {
    if (iridiumSatTable != null)
        return;
    const num = (field, title, decimals) => ({ field: field, title: title, headerSort: true,
        sorter: 'number', hozAlign: 'right',
        formatter: (c) => document.createTextNode(c.getValue() == null ? '' :
            Number(c.getValue()).toFixed(decimals)) });
    const time = { headerSort: true, sorter: 'number',
        formatter: (c) => document.createTextNode(c.getValue() > 0 ?
            kismet_ui.RenderTrimmedTime({ value: c.getValue() }) : '') };

    iridiumSatTable = new Tabulator('#iridium-sat-table', {
        layout: 'fitColumns', dataLoader: false, sortMode: 'local', pagination: true,
        paginationMode: 'local', placeholder: 'No Iridium satellites heard in the last hour',
        columns: [
            num('id', 'Satellite', 0),
            { field: 'beams', title: 'Beams heard', headerSort: false, formatter: iridiumTextCell },
            { field: 'last', title: 'Last seen', ...time },
            num('lat', 'Lat', 2),
            num('lon', 'Lon', 2),
            num('alt', 'Alt km', 0),
            { field: 'pos_time', title: 'Position at', ...time },
            num('frames', 'Frames', 0),
        ],
    });
    iridiumActTable = new Tabulator('#iridium-act-table', {
        layout: 'fitColumns', dataLoader: false, sortMode: 'local',
        placeholder: 'No Iridium activity in the last hour',
        columns: [
            { field: 'source', title: 'Source', headerSort: true, formatter: iridiumTextCell },
            num('ul', 'Up / min', 1),
            num('dl', 'Down / min', 1),
            num('ira', 'Ring alerts', 0),
            num('ibc', 'Broadcasts', 0),
            num('acars', 'ACARS', 0),
            num('sats', 'Satellites', 0),
            { field: 'last', title: 'Last', ...time },
        ],
    });
    pollIridium();
}

function pollIridium() {
    if (iridiumTimer != -1)
        clearTimeout(iridiumTimer);
    if (!kismet_ui.window_visible || $('#iridium-holder').is(':hidden')) {
        iridiumTimer = setTimeout(pollIridium, 2000);
        return;
    }
    $.post(local_uri_prefix + `devices/views/phy-${IRIDIUM}/last-time/-${IRIDIUM_WINDOW}/devices.json`,
            { json: JSON.stringify({ fields: [ 'kismet.device.base.key', 'kismet.device.base.last_time',
                'iridium.satellite', 'iridium.activity' ] }) })
        .done(function(d) {
            try {
                updateIridium(kismet.sanitizeObject(d));
            } catch (e) {
                console.log('iridium tab', e);
            }
        })
        .always(function() {
            iridiumTimer = setTimeout(pollIridium, 5000);
        });
}

function updateIridium(devices) {
    if (!Array.isArray(devices))
        return;
    const sats = [], acts = [];
    for (const d of devices) {
        const s = d['iridium.satellite'];
        const a = d['iridium.activity'];
        if (s != null && typeof(s) === 'object') {
            const hasPos = Number(s['iridium.satellite.alt_km'] || 0) > 0;
            sats.push({
                id: s['iridium.satellite.sat_id'],
                beams: Object.keys(s['iridium.satellite.beams'] || {}).map(Number)
                    .sort((x, y) => x - y).join(', '),
                last: s['iridium.satellite.last_time'],
                lat: hasPos ? s['iridium.satellite.lat'] : null,
                lon: hasPos ? s['iridium.satellite.lon'] : null,
                alt: hasPos ? s['iridium.satellite.alt_km'] : null,
                pos_time: hasPos ? s['iridium.satellite.position_time'] : 0,
                frames: s['iridium.satellite.frames'],
            });
        }
        if (a != null && typeof(a) === 'object') {
            const iv = Math.max(1, Number(a['iridium.activity.interval_s'] || 0));
            acts.push({
                source: a['iridium.activity.source_name'],
                ul: Number(a['iridium.activity.bursts_ul'] || 0) * 60 / iv,
                dl: Number(a['iridium.activity.bursts_dl'] || 0) * 60 / iv,
                ira: a['iridium.activity.ira'],
                ibc: a['iridium.activity.ibc'],
                acars: a['iridium.activity.acars'],
                sats: a['iridium.activity.satellites'],
                last: a['iridium.activity.last_time'],
            });
        }
    }
    iridiumSatTable.replaceData(sats);
    iridiumActTable.replaceData(acts);
}
