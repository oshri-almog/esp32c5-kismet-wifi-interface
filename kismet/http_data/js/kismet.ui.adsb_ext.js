// SPDX-License-Identifier: GPL-2.0-or-later
"use strict";

/* The web UI of the ADS-B phy's extension (phy_adsb_ext.h): a "Heard via" column in the device
 * list (the links an aircraft was heard on: 1090 MHz, UAT, TIS-B, ADS-R, FLARM, OGN, ADS-L, VDL2,
 * ACARS, HFDL, SATCOM), and an "Aircraft: heard via" group in an aircraft's details, after the
 * ADS-B phy's own: how it was heard, what kind of address it has, where its position came from,
 * and what its UAT, FLARM-band and datalink records said of the link (never of a message: the
 * extension keeps no text), with the newest position it reported over a datalink, which never
 * moves the device. An HFDL ground station has an "HFDL ground station" group of its own. The
 * ADS-B tab is the phy's own and is not changed. */

/* The text of a string that may have been escaped for HTML already (Kismet's sanitizeObject does
 * that to device data) as HTML again, escaped once: whatever came, nothing in it becomes markup */
function adsbExtText(v) {
    if (v == null)
        return '';
    const t = document.createElement('textarea');
    t.innerHTML = String(v);
    return t.value.replace(/[&<>"'`=\/]/g, (c) => `&#${c.charCodeAt(0)};`);
}

function adsbExtHave(data, bit) {
    const have = Number(kismet.ObjectByString(data, 'adsb.ext/adsb.ext.uat/adsb.uat.have') || 0);
    return Math.floor(have / Math.pow(2, bit)) % 2 == 1;
}

/* adsb_ext_records.h's bits of adsb.uat.have */
const ADSB_UAT_HAVE = {
    payload_type: 0, rs_errors: 1, position: 2, nic: 3, alt_baro_ft: 4, alt_geo_ft: 5,
    airground: 6, ns_vel_kt: 7, ew_vel_kt: 8, gs_kt: 9, track_deg: 10, heading_deg: 11,
    heading_ref: 12, vert_rate_fpm: 13, vert_rate_src: 14, length_m: 15, width_m: 16,
    position_offset: 17, tisb_site_id: 18, utc_coupled: 19, emitter_category: 20, callsign: 21,
    squawk: 22, emergency: 23, uat_version: 24, sil: 25, transmit_mso: 26, nac_p: 27, nac_v: 28,
    nic_baro: 29, cdti: 30, acas: 31, acas_ra_active: 32, ident: 33, atc_services: 34,
    ms_heading_ref: 35, alt_secondary_baro_ft: 36, alt_secondary_geo_ft: 37, uat_in: 38,
    es_in: 39,
};

/* adsb.ext.address_namespace in words */
function adsbExtNamespace(ns, data) {
    switch (adsbExtText(ns)) {
        case 'icao': return 'ICAO';
        case 'uat_other': return 'self-assigned or anonymous (UAT qualifier 1)';
        case 'uat_tisb_trackfile': {
            const site = adsbExtHave(data, ADSB_UAT_HAVE.tisb_site_id) ?
                `, site ${Number(kismet.ObjectByString(data, 'adsb.ext/adsb.ext.uat/adsb.uat.tisb_site_id'))}` : '';
            return `TIS-B track file (UAT qualifier 3)${site}`;
        }
        case 'uat_vehicle': return 'surface vehicle (UAT qualifier 4)';
        case 'uat_fixed_beacon': return 'fixed beacon (UAT qualifier 5)';
        case 'uat_adsr_other': return 'ADS-R of an address that is not an ICAO one (UAT qualifier 6)';
        case 'uat_reserved': return 'reserved (UAT qualifier 7)';
        case 'flarm': return 'FLARM ID';
        case 'flarm_random': return 'FLARM random (privacy) address';
        case 'flarm_anonymous': return 'FLARM anonymous address';
        case 'ogn': return 'OGN ID';
        case 'ogn_random': return 'OGN random address';
        case 'adsl_random': return 'ADS-L random address (AMT 0)';
        case 'adsl_reserved': return 'ADS-L reserved address type (AMT 1-4)';
        case 'fanet': return 'FANET address (ADS-L AMT 8)';
        case 'adsl_manufacturer': return 'ADS-L manufacturer address (AMT 9-63)';
        case 'datalink': return 'VDL2 address that is not an ICAO one';
        case 'hfdl_link': return 'HFDL link (ground station, frequency and aircraft id; no ICAO address heard)';
        case 'registration': return 'registration (ACARS or Iridium, no ICAO address): a hash of it';
        default: return adsbExtText(ns);
    }
}

kismet_ui.AddDeviceColumn('adsb_heard_via', {
    title: 'Heard via',
    description: 'Aircraft: the links Kismet heard it on (1090 MHz, UAT, TIS-B, ADS-R, FLARM, OGN, ADS-L, VDL2, ACARS, HFDL, SATCOM)',
    field: 'adsb.ext/adsb.ext.heard_via_names',
    sortable: true,
    render: (data, row, cell, onrender, aux) => {
        return typeof(data) === 'string' ? adsbExtText(data) : '';
    },
});

/* A row of the UAT group: the field, shown only when a record had it */
function adsbUatRow(name, title, draw, help) {
    const row = {
        field: `adsb.ext/adsb.ext.uat/adsb.uat.${name}`,
        title: title,
        liveupdate: true,
        filter: (opts) => adsbExtHave(opts['data'], ADSB_UAT_HAVE[name]),
        draw: draw || ((opts) => adsbExtText(opts['value'])),
    };
    if (help)
        row.help = help;
    return row;
}

function adsbExtFeet(opts) {
    const ft = Number(opts['value']);
    return `${ft} ft (${kismet_units.renderHeightDistance(ft * 0.3048, 0)})`;
}

function adsbExtKnots(opts) {
    return `${Number(opts['value'])} kt`;
}

function adsbExtYesNo(opts) {
    return opts['value'] ? 'Yes' : 'No';
}

kismet_ui.AddDeviceDetail('adsb_ext', 'Aircraft: heard via', 1, {
    filter: function(data) {
        return data['kismet.device.base.phyname'] === 'ADSB' && data['adsb.ext'] != null &&
            typeof(data['adsb.ext']) === 'object';
    },
    draw: function(data, target) {
        target.devicedata(data, {
            id: 'adsbExtData',
            fields: [
            {
                field: 'adsb.ext/adsb.ext.heard_via_names',
                title: 'Heard via',
                liveupdate: true,
                draw: (opts) => adsbExtText(opts['value']),
                help: 'The links Kismet heard the aircraft on: 1090 MHz Mode S (ADS-B), UAT on 978 MHz (the aircraft itself), the ground stations\' rebroadcasts on UAT: TIS-B (radar targets) and ADS-R (1090 MHz aircraft), which UAT\'s address qualifier 2 does not tell apart (TIS-B/ADS-R); FLARM, OGN and ADS-L (the aircraft\'s own broadcasts on the 868/915 MHz band); and the datalinks VDL2, ACARS, HFDL and SATCOM (Inmarsat Aero, Iridium), whose positions are the aircraft\'s reports, kept apart and never its location.',
            },
            {
                field: 'adsb.ext/adsb.ext.last_via',
                title: 'Last heard via',
                liveupdate: true,
                filterOnEmpty: true,
                draw: (opts) => adsbExtText(opts['value']),
            },
            {
                field: 'adsb.ext/adsb.ext.address',
                title: 'Address',
                liveupdate: true,
                draw: (opts) => {
                    const icao = kismet.ObjectByString(opts['data'], 'adsb.ext/adsb.ext.icao') == 1;
                    const ns = kismet.ObjectByString(opts['data'], 'adsb.ext/adsb.ext.address_namespace');
                    return `${icao ? '' : '~'}${adsbExtText(opts['value'])}: ${adsbExtNamespace(ns, opts['data'])}`;
                },
                help: 'The 24-bit address, and what kind it is. An ICAO address is the aircraft\'s own, the same device on every link, and looked up in Kismet\'s ICAO database; any other kind (written with a ~) is a device of its own, never looked up.',
            },
            {
                field: 'adsb.ext/adsb.ext.registration',
                title: 'Registration',
                liveupdate: true,
                filterOnEmpty: true,
                draw: (opts) => adsbExtText(opts['value']),
                help: 'The registration its datalink records gave. On an ICAO device only when the pair passed the check of the FAA\'s privacy ICAO address programme (an N-number with its own address; the ICAO database\'s registration when it has one): a pair that fails it is never shown or learned.',
            },
            {
                field: 'adsb.ext/adsb.ext.now_icao',
                title: 'Now on ICAO device',
                liveupdate: true,
                filterOnEmpty: true,
                draw: (opts) => adsbExtText(opts['value']),
                help: 'This registration device\'s registration was later heard with this ICAO address (VDL2, Inmarsat Aero): its new records go to that aircraft\'s device. This one stays, as its history.',
            },
            {
                field: 'adsb.ext/adsb.ext.position_via',
                title: 'Position from',
                liveupdate: true,
                draw: (opts) => opts['value'] ? adsbExtText(opts['value']) : '<i>1090 MHz, or none</i>',
                help: 'The link of the last position the aircraft\'s device took, when it is not 1090 MHz.  A relayed position (TIS-B, ADS-R) is not taken within 10 s of a position the aircraft gave directly (1090 MHz, UAT); an aircraft heard directly without a position (Mode S replies alone) takes it.',
            },
            {
                field: 'adsb.ext/adsb.ext.last_direct_time',
                title: 'Last heard directly',
                liveupdate: true,
                filterOnZero: true,
                draw: kismet_ui.RenderTrimmedTime,
            },
            {
                field: 'adsb.ext/adsb.ext.last_relayed_time',
                title: 'Last relayed',
                liveupdate: true,
                filterOnZero: true,
                draw: kismet_ui.RenderTrimmedTime,
            },
            {
                field: 'adsb.ext/adsb.ext.uat/adsb.uat.packets',
                groupTitle: 'UAT 978 MHz',
                id: 'adsb_ext_uat',
                filterOnZero: true,
                fields: [
                {
                    // Made from the qualifier, which every record has: no have bit
                    field: 'adsb.ext/adsb.ext.uat/adsb.uat.address_type',
                    title: 'Address type',
                    liveupdate: true,
                    filterOnEmpty: true,
                    draw: (opts) => adsbExtText(opts['value']),
                    help: 'The DO-282B address qualifier\'s name: adsb_icao, adsb_other (self-assigned), tisb_icao, tisb_trackfile, vehicle, fixed_beacon, adsr_other, reserved.',
                },
                {
                    field: 'adsb.ext/adsb.ext.uat/adsb.uat.relay',
                    title: 'Relay',
                    liveupdate: true,
                    draw: (opts) => {
                        const r = adsbExtText(opts['value']);
                        return r === 'none' ? 'None: the aircraft itself' : r;
                    },
                },
                adsbUatRow('emitter_category', 'Emitter category', (opts) => {
                    const code = kismet.ObjectByString(opts['data'], 'adsb.ext/adsb.ext.uat/adsb.uat.emitter_category_code');
                    return `${Number(opts['value'])}${code ? ` (${adsbExtText(code)})` : ''}`;
                }),
                adsbUatRow('callsign', 'Callsign'),
                adsbUatRow('squawk', 'Squawk'),
                adsbUatRow('emergency', 'Emergency/priority'),
                adsbUatRow('nic', 'NIC'),
                adsbUatRow('nac_p', 'NACp'),
                adsbUatRow('nac_v', 'NACv'),
                adsbUatRow('sil', 'SIL'),
                adsbUatRow('nic_baro', 'NIC baro'),
                adsbUatRow('airground', 'Air/ground'),
                adsbUatRow('alt_baro_ft', 'Pressure altitude', adsbExtFeet),
                adsbUatRow('alt_geo_ft', 'Geometric altitude', adsbExtFeet),
                adsbUatRow('alt_secondary_baro_ft', 'Secondary pressure altitude', adsbExtFeet),
                adsbUatRow('alt_secondary_geo_ft', 'Secondary geometric altitude', adsbExtFeet),
                adsbUatRow('vert_rate_fpm', 'Vertical rate', (opts) => {
                    const src = adsbExtHave(opts['data'], ADSB_UAT_HAVE.vert_rate_src) ?
                        ` (${adsbExtText(kismet.ObjectByString(opts['data'], 'adsb.ext/adsb.ext.uat/adsb.uat.vert_rate_src'))})` : '';
                    return `${Number(opts['value'])} ft/min${src}`;
                }),
                adsbUatRow('gs_kt', 'Ground speed', adsbExtKnots),
                adsbUatRow('ns_vel_kt', 'North/south velocity', adsbExtKnots),
                adsbUatRow('ew_vel_kt', 'East/west velocity', adsbExtKnots),
                adsbUatRow('track_deg', 'Track', (opts) => `${Number(opts['value'])}&deg; true`),
                adsbUatRow('heading_deg', 'Heading', (opts) => {
                    const ref = adsbExtHave(opts['data'], ADSB_UAT_HAVE.heading_ref) ?
                        ` ${adsbExtText(kismet.ObjectByString(opts['data'], 'adsb.ext/adsb.ext.uat/adsb.uat.heading_ref'))}` : '';
                    return `${Number(opts['value'])}&deg;${ref}`;
                }),
                adsbUatRow('length_m', 'Size', (opts) => {
                    const w = adsbExtHave(opts['data'], ADSB_UAT_HAVE.width_m) ?
                        ` x ${Number(kismet.ObjectByString(opts['data'], 'adsb.ext/adsb.ext.uat/adsb.uat.width_m'))} m` : '';
                    return `${Number(opts['value'])} m${w}`;
                }, 'Length and width, as the size category gives them (on the ground).'),
                adsbUatRow('position_offset', 'GPS antenna offset applied', adsbExtYesNo),
                adsbUatRow('tisb_site_id', 'TIS-B/ADS-R site'),
                adsbUatRow('utc_coupled', 'UTC coupled', adsbExtYesNo),
                adsbUatRow('cdti', 'CDTI', adsbExtYesNo,
                    'A traffic display (CDTI), in the mode status of MOPS versions 0 and 1.'),
                adsbUatRow('uat_in', 'UAT IN', adsbExtYesNo,
                    'The aircraft receives UAT ADS-B, in the mode status of MOPS version 2 and later.'),
                adsbUatRow('es_in', '1090ES IN', adsbExtYesNo,
                    'The aircraft receives 1090 MHz ADS-B, in the mode status of MOPS version 2 and later.'),
                adsbUatRow('acas', 'TCAS/ACAS', adsbExtYesNo,
                    'TCAS/ACAS installed and operational.'),
                adsbUatRow('acas_ra_active', 'ACAS RA active', adsbExtYesNo),
                adsbUatRow('ident', 'IDENT', adsbExtYesNo),
                adsbUatRow('atc_services', 'ATC services', adsbExtYesNo),
                adsbUatRow('ms_heading_ref', 'Heading reference (mode status)'),
                adsbUatRow('uat_version', 'UAT version'),
                adsbUatRow('transmit_mso', 'Transmit MSO'),
                adsbUatRow('payload_type', 'Payload type'),
                adsbUatRow('rs_errors', 'RS errors', null,
                    'Symbol errors Reed-Solomon corrected in the last frame.'),
                {
                    field: 'adsb.ext/adsb.ext.uat/adsb.uat.packets',
                    title: 'UAT records',
                    liveupdate: true,
                },
                {
                    field: 'adsb.ext/adsb.ext.uat/adsb.uat.last_time',
                    title: 'Last heard on UAT',
                    liveupdate: true,
                    draw: kismet_ui.RenderTrimmedTime,
                },
                ],
            },
            adsbFlarmGroup(),
            adsbDatalinkGroup('vdl2', 'VDL2'),
            adsbDatalinkGroup('acars', 'VHF ACARS'),
            adsbDatalinkGroup('hfdl', 'HFDL'),
            adsbDatalinkGroup('satcom', 'SATCOM'),
            adsbDatalinkPositionGroup(),
            ],
        });
    },
});

/* A row of a sub-record's group: shown when not empty or 0 */
function adsbSubRow(path, title, draw, help, zero) {
    const row = {
        field: path,
        title: title,
        liveupdate: true,
        draw: draw || ((opts) => adsbExtText(opts['value'])),
    };
    if (zero)
        row.filterOnZero = true;
    else
        row.filterOnEmpty = true;
    if (help)
        row.help = help;
    return row;
}

function adsbExtNumber(unit) {
    return (opts) => `${Number(opts['value'])}${unit ? ' ' + unit : ''}`;
}

/* The FLARM band (ADS-L, OGN, FLARM): the last record's values */
function adsbFlarmGroup() {
    const f = (n) => `adsb.ext/adsb.ext.flarm/adsb.flarm.${n}`;
    return {
        field: f('packets'),
        groupTitle: 'FLARM band (ADS-L, OGN, FLARM)',
        id: 'adsb_ext_flarm',
        filterOnZero: true,
        fields: [
            adsbSubRow(f('protocol'), 'Last protocol', (opts) => adsbExtText(opts['value']).toUpperCase()),
            adsbSubRow(f('address_type'), 'Address type', null,
                'A random, anonymous or other non-ICAO address is a device of its own, never linked to any other address or identity.'),
            {
                field: f('stealth'),
                title: 'Stealth',
                liveupdate: true,
                draw: adsbExtYesNo,
                help: 'The sender\'s stealth bit (OGN, FLARM): an OGN stealth sender\'s position is never sent. A FLARM record never has a position: FLARM\'s payload is never decrypted, and NoTrack senders are never sent at all.',
            },
            adsbSubRow(f('aircraft_type_name'), 'OGN aircraft type'),
            adsbSubRow(f('flight_state'), 'ADS-L flight state'),
            adsbSubRow(f('aircraft_category'), 'ADS-L aircraft category', null, null, true),
            adsbSubRow(f('alt_m'), 'Altitude', (opts) => `${Number(opts['value'])} m`, null, true),
            adsbSubRow(f('gs_ms'), 'Ground speed', adsbExtNumber('m/s'), null, true),
            adsbSubRow(f('track_deg'), 'Track', (opts) => `${Number(opts['value'])}&deg;`, null, true),
            adsbSubRow(f('vert_rate_ms'), 'Vertical rate', adsbExtNumber('m/s'), null, true),
            adsbSubRow(f('freq_khz'), 'Channel', adsbExtNumber('kHz'), null, true),
            adsbSubRow(f('level_dbfs'), 'Level', adsbExtNumber('dBFS'), null, true),
            adsbSubRow(f('snr_db'), 'SNR', adsbExtNumber('dB'), null, true),
            adsbSubRow(f('packets'), 'FLARM-band records', null, null, true),
            {
                field: f('last_time'),
                title: 'Last heard on the FLARM band',
                liveupdate: true,
                draw: kismet_ui.RenderTrimmedTime,
            },
        ],
    };
}

/* A datalink's link fields (never a message's content) */
function adsbDatalinkGroup(key, title) {
    const f = (n) => `adsb.ext/adsb.ext.${key}/adsb.datalink.${n}`;
    return {
        field: f('packets'),
        groupTitle: title,
        id: `adsb_ext_${key}`,
        filterOnZero: true,
        fields: [
            adsbSubRow(f('link'), 'Link'),
            adsbSubRow(f('direction'), 'Last direction'),
            adsbSubRow(f('registration'), 'Registration'),
            adsbSubRow(f('flight'), 'Flight'),
            adsbSubRow(f('label'), 'ACARS label', null,
                'The kind of message, not its content: Kismet never keeps a message\'s text.'),
            adsbSubRow(f('block_id'), 'Block id'),
            adsbSubRow(f('mode'), 'Mode'),
            adsbSubRow(f('ack'), 'Acknowledgement'),
            adsbSubRow(f('frame_type'), 'AVLC frame type'),
            adsbSubRow(f('command'), 'Command'),
            adsbSubRow(f('xid_type'), 'XID'),
            adsbSubRow(f('gs_address'), 'Ground station address'),
            adsbSubRow(f('gs_id'), 'Ground station', (opts) => {
                const n = kismet.ObjectByString(opts['data'], f('gs_name'));
                return `${Number(opts['value'])}${n ? ' ' + adsbExtText(n) : ''}`;
            }, null, true),
            adsbSubRow(f('ac_id'), 'HFDL aircraft id', null, null, true),
            adsbSubRow(f('link_id'), 'HFDL link id'),
            adsbSubRow(f('lpdu_type'), 'LPDU'),
            adsbSubRow(f('hfnpdu_type'), 'HFNPDU'),
            adsbSubRow(f('icao_source'), 'ICAO address from', null,
                'pdu: the PDU carried it; cache: the decoder learned the aircraft id from a logon it heard, which can be wrong after an unheard logoff.'),
            adsbSubRow(f('kind'), 'Kind'),
            adsbSubRow(f('ges'), 'Ground earth station', null, null, true),
            adsbSubRow(f('bps'), 'Bit rate', adsbExtNumber('bps'), null, true),
            adsbSubRow(f('bit_rate'), 'Bit rate', adsbExtNumber('bps'), null, true),
            adsbSubRow(f('freq_khz'), 'Frequency', adsbExtNumber('kHz'), null, true),
            adsbSubRow(f('level_db'), 'Level', adsbExtNumber('dB'), 'The decoder\'s own scale, not dBm.', true),
            adsbSubRow(f('snr_db'), 'SNR', adsbExtNumber('dB'), null, true),
            adsbSubRow(f('packets'), 'Records', null, null, true),
            {
                field: f('last_time'),
                title: `Last heard on ${title}`,
                liveupdate: true,
                draw: kismet_ui.RenderTrimmedTime,
            },
        ],
    };
}

/* The newest position the aircraft reported over a datalink */
function adsbDatalinkPositionGroup() {
    const f = (n) => `adsb.ext/adsb.ext.datalink_position/adsb.datalink_position.${n}`;
    return {
        field: f('positions'),
        groupTitle: 'Datalink position (reported, not the device\'s location)',
        id: 'adsb_ext_dlpos',
        filterOnZero: true,
        fields: [
            {
                field: f('lat'),
                title: 'Position',
                liveupdate: true,
                draw: (opts) => {
                    const lon = Number(kismet.ObjectByString(opts['data'], f('lon')));
                    const alt = kismet.ObjectByString(opts['data'], f('has_alt')) ?
                        `, ${Number(kismet.ObjectByString(opts['data'], f('alt_ft')))} ft` : '';
                    return `${Number(opts['value']).toFixed(4)}, ${lon.toFixed(4)}${alt}`;
                },
                help: 'Where the aircraft said it was, over a datalink (VDL2 XID or ADS-C, ACARS ADS-C, HFDL performance or frequency data): minutes old at worst, and an XID\'s is rounded to 0.1 degree. It never moves the device: the device\'s location stays what 1090 MHz, UAT and the FLARM band make it.',
            },
            adsbSubRow(f('source'), 'Source'),
            adsbSubRow(f('via'), 'Via'),
            {
                field: f('time'),
                title: 'Reported for',
                liveupdate: true,
                draw: (opts) => {
                    const own = kismet.ObjectByString(opts['data'], f('own_time')) ? '' : ' (reception)';
                    return `${kismet_ui.RenderTrimmedTime({ value: Math.floor(Number(opts['value'])) })}${own}`;
                },
            },
            adsbSubRow(f('positions'), 'Datalink positions', null, null, true),
        ],
    };
}

/* An HFDL ground station (a device of the ADSB phy, not an aircraft) */
kismet_ui.AddDeviceDetail('adsb_hfdl_gs', 'HFDL ground station', 1, {
    filter: function(data) {
        return data['kismet.device.base.phyname'] === 'ADSB' && data['adsb.hfdl_gs'] != null &&
            typeof(data['adsb.hfdl_gs']) === 'object';
    },
    draw: function(data, target) {
        const f = (n) => `adsb.hfdl_gs/adsb.hfdl_gs.${n}`;
        target.devicedata(data, {
            id: 'adsbHfdlGsData',
            fields: [
                adsbSubRow(f('gs_id'), 'Station id', null, null, true),
                adsbSubRow(f('gs_name'), 'Name'),
                adsbSubRow(f('heard_via'), 'Last heard by'),
                adsbSubRow(f('freq_khz'), 'Last frequency', adsbExtNumber('kHz'), null, true),
                {
                    field: f('freq_last_time'),
                    title: 'Frequencies heard',
                    liveupdate: true,
                    draw: (opts) => {
                        const m = opts['value'] || {};
                        return Object.keys(m).sort((a, b) => Number(a) - Number(b))
                            .map((k) => `${Number(k)} kHz`).join(', ');
                    },
                },
                {
                    field: f('active_freqs_khz'),
                    title: 'Frequencies in use (its squitter)',
                    liveupdate: true,
                    draw: (opts) => (opts['value'] || []).map((k) => `${Number(k)} kHz`).join(', '),
                },
                {
                    field: f('utc_sync'),
                    title: 'UTC synchronised',
                    liveupdate: true,
                    draw: (opts) => ['No', 'Yes', 'unknown'][Number(opts['value'])] || 'unknown',
                },
                {
                    field: f('systable_version'),
                    title: 'System table version',
                    liveupdate: true,
                    draw: (opts) => Number(opts['value']) < 0 ? 'unknown' : `${Number(opts['value'])}`,
                },
                adsbSubRow(f('snr_db'), 'SNR', adsbExtNumber('dB'), null, true),
                {
                    field: f('located'),
                    title: 'Location',
                    liveupdate: true,
                    draw: (opts) => opts['value'] ? 'its published location (system table)' : 'none: never the receiver\'s',
                },
                adsbSubRow(f('squitters'), 'Squitters', null, null, true),
                adsbSubRow(f('uplinks'), 'Uplinks', null, null, true),
            ],
        });
    },
});
