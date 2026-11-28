# SPDX-License-Identifier: MIT
"""MAC side: MPDU delimiter, A-MPDU building/filling/de-aggregation, EPD vs LLC/SNAP, Duration/ID, the
A-MPDU contents of an NGV PPDU (QoS Data / No Ack, one RA/TA/AC), Table 31-1, station identities."""
import json
import os
import struct
import unittest

import numpy as np

import helpers
from ngv import ngv_mac, ngv_phy
from ngv.common import bits_to_int, bytes_to_bits, crc8_ht, fcs_ok


class TestDelimiter(unittest.TestCase):

    def test_layout(self):
        """Figure 9-1329/9-1330: B0 EOF, B1 reserved, B2-B3 Length High, B4-B15 Length Low, B16-B23
        CRC (c7 at B16) over B0-B15, B24-B31 0x4E."""
        for length in (0, 1, 117, 4095, 4096, 7991, 16383):
            for eof in (0, 1):
                with self.subTest(length=length, eof=eof):
                    d = ngv_mac.delimiter(length, eof)
                    b = bytes_to_bits(d)
                    self.assertEqual(b[0], eof)
                    self.assertEqual(b[1], 0)
                    self.assertEqual(bits_to_int(b[2:4]), length >> 12)
                    self.assertEqual(bits_to_int(b[4:16]), length & 0xFFF)
                    self.assertEqual(list(b[16:24]), crc8_ht(b[0:16]))
                    self.assertEqual(d[3], 0x4E)
                    ok, e, L = ngv_mac.parse_delimiter(d)
                    self.assertEqual((ok, e, L), (True, eof, length))
                    for i in range(24):                      # the CRC-8 catches every single-bit error
                        bad = bytearray(d)
                        bad[i // 8] ^= 1 << (i % 8)
                        self.assertFalse(ngv_mac.parse_delimiter(bytes(bad))[0])

    def test_zero_length_delimiter_value(self):
        """The zero-length (EOF 0) delimiter comes out as 00 00 14 4E."""
        self.assertEqual(ngv_mac.delimiter(0).hex(), "0000144e")


class TestAmpdu(unittest.TestCase):

    def test_build_fill_deaggregate(self):
        rng = np.random.default_rng(4)
        for n in (1, 2, 3, 5):
            for rate in (None, 3.25, 39.0, 90.0):
                with self.subTest(n=n, rate=rate):
                    mp = [helpers.POOL[int(i)] for i in rng.integers(0, len(helpers.POOL), n)]
                    a = ngv_mac.build_ampdu(mp, rate)
                    # nonfinal subframes padded to 4 octets, the final one not (9.7.1)
                    expect_min = sum(4 + len(m) + (-(4 + len(m)) % 4) for m in mp[:-1]) + 4 + len(mp[-1])
                    self.assertGreaterEqual(len(a), expect_min)
                    for extra in (0, 1, 3, 4, 9, 40):
                        psdu = ngv_mac.fill_psdu(a, len(a) + extra)
                        self.assertEqual(len(psdu), len(a) + extra)
                        got = ngv_mac.deaggregate(psdu)
                        self.assertEqual([g["mpdu"] for g in got], mp)
                        self.assertTrue(all(g["fcs_ok"] for g in got))

    def test_start_spacing(self):
        """31.2.3 / (10-12): >= 2 us x r / 8 octets between MPDU starts (zero-length delimiters)."""
        tiny = ngv_mac.mpdu(ngv_mac.mac_header(helpers.STA_NGV, qos_tid=3), b"\x89\x47")
        for mcs in (8, 9):
            rate = ngv_phy.mcs_params(20, mcs)["mbps"]
            a = ngv_mac.build_ampdu([tiny, tiny, tiny], rate)
            starts = [g["offset"] + 4 for g in ngv_mac.deaggregate(a)]
            need = ngv_mac.start_spacing_octets(rate)
            with self.subTest(mcs=mcs, need=need):
                self.assertTrue(all(b - a_ >= need for a_, b in zip(starts, starts[1:])))


class TestFraming(unittest.TestCase):

    def test_epd_and_llc(self):
        for kind, f in ngv_mac.VECTORS.items():
            with self.subTest(kind=kind):
                h = ngv_mac.header_length(f)
                self.assertEqual(f[h:h + 8], bytes.fromhex("aaaa030000008947"))
                n = ngv_mac.ngv_mpdu(f)
                hn = ngv_mac.header_length(n)
                self.assertEqual(hn, 26)                                 # QoS Data header
                self.assertTrue(fcs_ok(n))
                self.assertEqual(n[hn:hn + 2], b"\x89\x47")            # EPD: EtherType after header
                self.assertEqual(n[hn + 2:-4], f[h + 8:])
                self.assertEqual(n[2:24], f[2:24])                       # Duration, addresses, SeqCtl
                self.assertEqual(struct.unpack_from("<H", n, 2)[0], 0)
                o = ngv_mac.non_ngv_10_mpdu(f, from_ngv_sta=True)
                self.assertTrue(fcs_ok(o))
                self.assertEqual(struct.unpack_from("<H", o, 2)[0], 2)  # 31.2.1
                self.assertEqual(o[h:h + 8], bytes.fromhex("aaaa030000008947"))
                p = ngv_mac.non_ngv_10_mpdu(f, from_ngv_sta=False)
                self.assertEqual(struct.unpack_from("<H", p, 2)[0], 0)
                self.assertEqual(o[0] & 0x0C, 0x08)                      # Data frame
                self.assertEqual(o[4:10], b"\xff" * 6)                   # group addressed

    def test_station_cam(self):
        f = ngv_mac.its_station_cam(b"\x02\xbd\x00\x00\x00\x07", 0xBD000007, seq=5)
        self.assertEqual(f[10:16], b"\x02\xbd\x00\x00\x00\x07")
        self.assertEqual(f[46:52], b"\x02\xbd\x00\x00\x00\x07")
        self.assertEqual(struct.unpack_from(">I", f, 78)[0], 0xBD000007)
        self.assertEqual(len(f), len(ngv_mac.ITS_CAM))

    def test_station_identity(self):
        """The 802.11 TA and the GeoNetworking source address (GN_ADDR MID of the source position vector)
        name the same station: a DENM gets the MAC in both (offset 50; and GN SN = seq at 44), the signed
        CAM - whose GN header is inside its signature - only exists with its own address."""
        mac = b"\x02\xbd\x00\x00\x00\x0d"
        d = ngv_mac.its_frame("denm", mac, seq=0x1234)
        self.assertEqual(d[10:16], mac)
        self.assertEqual(d[50:56], mac)
        self.assertEqual(d[44:46], b"\x12\x34")
        self.assertEqual(len(d), len(ngv_mac.ITS_DENM))
        s = ngv_mac.its_frame("cam_signed", seq=9)
        self.assertEqual(s[10:16], s[55:61])
        self.assertEqual(s[10:16], ngv_mac.SIGNED_CAM_MAC)
        self.assertEqual(s[24:], ngv_mac.ITS_CAM_SIGNED[24:])                 # signed part untouched
        self.assertEqual(ngv_mac.its_frame("cam_signed", ngv_mac.SIGNED_CAM_MAC), ngv_mac.ITS_CAM_SIGNED)
        with self.assertRaises(ValueError):
            ngv_mac.its_frame("cam_signed", mac)


def _qos(m):
    fi = ngv_mac.frame_info(m)
    return fi, fi["qos"]


class TestNgvAmpduContents(unittest.TestCase):
    """9.7.3: an NGV PPDU carries an A-MPDU; its MPDUs share one RA, one TA and one Duration/ID.  A
    group-addressed NGV A-MPDU is in the "Data Enabled No Immediate Response" context (Table 9-660),
    whose permitted contents (Table 9-662) are QoS Data frames with No Ack ack policy and A-MSDU
    Present = 0; 10.23.2.8 keeps other ACs' frames out of the TXOP (one AC per A-MPDU)."""

    def test_ngv_mpdu_is_qos_data_no_ack(self):
        want_tid = {"cam": 3, "denm": 5, "cam_signed": 3}       # GN TC 2 -> AC_BE -> UP 3; TC 1 -> VI -> 5
        for kind, f in ngv_mac.VECTORS.items():
            with self.subTest(kind=kind):
                n = ngv_mac.ngv_mpdu(f)
                self.assertEqual(n[0], 0x88)                     # Type Data, Subtype 8 (QoS Data)
                self.assertEqual(n[1], 0x00)
                q = struct.unpack_from("<H", n, 24)[0]
                self.assertEqual(q & 0x0F, want_tid[kind])      # TID
                self.assertEqual((q >> 4) & 1, 0)               # B4
                self.assertEqual((q >> 5) & 3, 1)               # Ack Policy: B5 = 1, B6 = 0 = No Ack
                self.assertEqual((q >> 7) & 1, 0)               # A-MSDU Present
                self.assertEqual(q >> 8, 0)                     # TXOP Duration Requested
                self.assertEqual(ngv_mac.UP_TO_AC[q & 0x0F], "AC_VI" if kind == "denm" else "AC_BE")
                ngv_mac.check_ngv_mpdus([n])

    def test_rules_rejected(self):
        a = b"\x02\xbd\x00\x00\x00\x0a"
        cam = ngv_mac.ngv_mpdu(ngv_mac.its_frame("cam", a, 1, seq=1))
        cam2 = ngv_mac.ngv_mpdu(ngv_mac.its_frame("cam", a, 1, seq=2))
        ngv_mac.check_ngv_mpdus([cam, cam2])
        plain = ngv_mac.mpdu(b"", ngv_mac.llc_to_epd(ngv_mac.its_frame("cam", a, 1, seq=3)))
        normal_ack = bytearray(cam)
        normal_ack[24] &= ~0x60 & 0xFF
        amsdu = bytearray(cam)
        amsdu[24] |= 0x80
        other_ta = ngv_mac.ngv_mpdu(ngv_mac.its_frame("cam", b"\x02\xbd\x00\x00\x00\x0b", 1, seq=4))
        other_ra = bytearray(cam)
        other_ra[4:10] = b"\x01\x00\x5e\x00\x00\x01"
        unicast = bytearray(cam)
        unicast[4:10] = b"\x02\x00\x00\x00\x00\x01"
        dur = ngv_mac.set_duration(cam, 2)
        tsid = bytearray(cam)
        tsid[24] = (tsid[24] & 0xF0) | 9
        denm = ngv_mac.ngv_mpdu(ngv_mac.its_frame("denm", a, seq=5))
        for name, mp in (("non-QoS Data", [plain]), ("Normal Ack", [bytes(normal_ack)]),
                         ("A-MSDU Present", [bytes(amsdu)]), ("two TAs", [cam, other_ta]),
                         ("two RAs", [cam, bytes(other_ra)]), ("individually addressed", [bytes(unicast)]),
                         ("two Duration/ID values", [cam, dur]), ("AC_BE + AC_VI", [cam, denm]),
                         ("TID 9 (a TSID)", [bytes(tsid)])):
            with self.subTest(rule=name):
                with self.assertRaises(ValueError):
                    ngv_mac.check_ngv_mpdus(mp)
                with self.assertRaises(ValueError):
                    ngv_mac.build_ampdu(mp)

    def _assert_conformant(self, mpdus):
        infos = [_qos(m) for m in mpdus]
        for fi, q in infos:
            self.assertEqual((fi["type"], fi["subtype"]), (2, 8))
            self.assertEqual((q["ack_policy"], q["amsdu_present"]), (1, 0))
            self.assertTrue(fi["ra"][0] & 1)
        self.assertEqual(len({fi["ra"] for fi, _ in infos}), 1)
        self.assertEqual(len({fi["ta"] for fi, _ in infos}), 1)
        self.assertEqual(len({fi["duration"] for fi, _ in infos}), 1)
        self.assertEqual(len({ngv_mac.UP_TO_AC[q["tid"]] for _, q in infos}), 1)

    def test_fixture_ampdus(self):
        """Every A-MPDU the test fixtures build (all configurations, short and long) is conformant."""
        for bw, mcs, ltf, M in helpers.all_configs():
            for size in ("short", "long"):
                with self.subTest(bw=bw, mcs=mcs, ltf=ltf, M=M, size=size):
                    self._assert_conformant(helpers.mpdus_for(size, bw, mcs, ltf, M))

    def test_output_ampdus(self):
        """The MPDUs inside the NGV PPDUs of NGV_OUT/ngv_as_11p.json and of the IQ files' bursts."""
        path = os.path.join(os.environ.get("NGV_OUT") or os.path.join(helpers.ROOT, "out"), "ngv_as_11p.json")
        if not os.path.exists(path):
            self.skipTest("NGV_OUT not set or not generated")
        for rec in json.load(open(path))["records"]:
            with self.subTest(record=rec["record"]):
                mp = [bytes.fromhex(h) for h in rec["mpdus_in_ngv_ppdu"]]
                self._assert_conformant(mp)
                self.assertTrue(all(fcs_ok(m) for m in mp))
                self.assertEqual(ngv_mac.frame_info(mp[0])["ta"].hex(":"), rec["station"])


class TestMaxMpduLength(unittest.TestCase):
    """31.2.3: an NGV STA shall not transmit an MPDU longer than Table 31-1 allows."""

    @staticmethod
    def _mpdu(n):
        h = ngv_mac.mac_header(helpers.STA_NGV, qos_tid=3)
        return ngv_mac.mpdu(h, ngv_mac.body_epd(bytes(n - len(h) - 2 - 4)))

    def test_table_31_1(self):
        self.assertEqual(ngv_mac.max_mpdu_length(0, 10), 4524)
        self.assertEqual(ngv_mac.max_mpdu_length(15, 10), 2192)
        self.assertEqual(ngv_mac.max_mpdu_length(15, 20), 4386)
        self.assertEqual(ngv_mac.max_mpdu_length(15, 10, 2), 4524)
        self.assertEqual(ngv_mac.max_mpdu_length(8, 10), 7991)
        self.assertIsNone(ngv_mac.max_mpdu_length(9, 10))

    def test_enforced(self):
        rate = ngv_phy.mcs_params(10, 8)["mbps"]
        ok = self._mpdu(7991)
        big = self._mpdu(7992)
        self.assertEqual(len(ok), 7991)
        ngv_mac.build_ampdu([ok], rate, bw=10, mcs=8)
        with self.assertRaises(ValueError):
            ngv_mac.build_ampdu([big], rate, bw=10, mcs=8)
        with self.assertRaises(ValueError):                     # the review's example: 8130 octets
            ngv_mac.build_ampdu([self._mpdu(8130)], rate, bw=10, mcs=8)
        with self.assertRaises(ValueError):                     # 10 MHz NGV-MCS 0: 4524
            ngv_mac.build_ampdu([self._mpdu(4525)], bw=10, mcs=0)
        ngv_phy.NgvPpdu(ngv_mac.build_ampdu([ok], rate), ngv_phy.NgvConfig(bw=10, mcs=8, ltf="1x"))
        for n in (7992, 8130):
            with self.subTest(octets=n):
                with self.assertRaises(ValueError):             # the PHY checks it too
                    ngv_phy.NgvPpdu(ngv_mac.build_ampdu([self._mpdu(n)], rate),
                                    ngv_phy.NgvConfig(bw=10, mcs=8, ltf="1x"))

    def test_ampdu_walk(self):
        mp = helpers.mpdus_for("long", 10, 3, "2x", 8)
        a = ngv_mac.build_ampdu(mp, ngv_phy.mcs_params(10, 3)["mbps"])
        self.assertEqual(ngv_mac.ampdu_mpdu_lengths(a), [len(m) for m in mp])
        with self.assertRaises(ValueError):
            ngv_mac.ampdu_mpdu_lengths(bytes(40))
        with self.assertRaises(ValueError):
            ngv_mac.ampdu_mpdu_lengths(a[:-1])
        with self.assertRaises(ValueError):                     # the PSDU of an NGV PPDU is an A-MPDU
            ngv_phy.NgvPpdu(bytes(range(200)), ngv_phy.NgvConfig())


if __name__ == "__main__":
    unittest.main()
