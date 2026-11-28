// SPDX-License-Identifier: GPL-2.0-or-later
/*
    This file is part of Kismet

    Kismet is free software; you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation; either version 2 of the License, or
    (at your option) any later version.

    Kismet is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Kismet; if not, write to the Free Software
    Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*/

/* The ITS-G5 frame decoder; its_decode.h says what it decodes, and why it is plain C.
 *
 * its_decode(), decode_secured(), decode_signer(), the oer_ helpers, signature_is(), the
 * bit reader and its_decode_cam() are its_parse(), its_parse_secured(), its_parse_signer(),
 * its helpers and its_parse_cam() from its_parse.c in esp32-c5-its-rx (the ITS-G5 receiver
 * firmware by the author of this repository), reworked here: the location service headers
 * are decoded too, and so are the common header's flags and hop limits, the SHB's congestion
 * control fields and the GAC/GBC area; a payload length longer than the frame is flagged
 * rather than quietly cut; the station ID is taken from an ITS PDU header only when the
 * header is a plausible one; the CAM keeps its station type, position, heading and speed,
 * and steps over extension additions instead of stopping at them; a certificate signer's
 * certificate is told from the signatures around it by every reading of them, not the first
 * that fits; and it gets its HashedId8 too. its_decode_denm() is decode_denm() from the same
 * project's its_web.py, in C. The EPD framing of 802.11bd (NGV) frames and the NGV signature
 * (its_ngv_signature() and the functions it uses) are new here: the signature is a port of
 * ngv_signature() and rx_plan() from the NGV test tools (MIT) the tests' vectors were made with. */

#include <string.h>

#include "its_decode.h"

/* LLC/SNAP for the GeoNetworking ethertype, 0x8947 */
static const uint8_t llc_snap_gn[8] = { 0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00, 0x89, 0x47 };

static uint16_t be16(const uint8_t *p) {
    return (uint16_t) ((p[0] << 8) | p[1]);
}

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t) p[0] << 24) | ((uint32_t) p[1] << 16) | ((uint32_t) p[2] << 8) | p[3];
}

static uint64_t be64(const uint8_t *p) {
    return ((uint64_t) be32(p) << 32) | be32(p + 4);
}

/* ------------------------------------------------------------------------------------------
 * SHA-256 (FIPS 180-4), for the HashedId8 of a certificate: the last 8 bytes of its hash */

struct sha256 {
    uint32_t h[8];
    uint8_t block[64];
    size_t fill;
    uint64_t total;
};

static const uint32_t sha256_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror32(uint32_t x, unsigned int n) {
    return (x >> n) | (x << (32 - n));
}

static void sha256_block(struct sha256 *s, const uint8_t *p) {
    uint32_t w[64], a, b, c, d, e, f, g, h, t1, t2;
    unsigned int i;

    for (i = 0; i < 16; i++)
        w[i] = be32(p + 4 * i);
    for (i = 16; i < 64; i++)
        w[i] = w[i - 16] + (ror32(w[i - 15], 7) ^ ror32(w[i - 15], 18) ^ (w[i - 15] >> 3)) +
            w[i - 7] + (ror32(w[i - 2], 17) ^ ror32(w[i - 2], 19) ^ (w[i - 2] >> 10));

    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3];
    e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (ror32(e, 6) ^ ror32(e, 11) ^ ror32(e, 25)) + ((e & f) ^ (~e & g)) +
            sha256_k[i] + w[i];
        t2 = (ror32(a, 2) ^ ror32(a, 13) ^ ror32(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d;
    s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha256_init(struct sha256 *s) {
    static const uint32_t h0[8] = {
        0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
    };

    memcpy(s->h, h0, sizeof(h0));
    s->fill = 0;
    s->total = 0;
}

static void sha256_update(struct sha256 *s, const uint8_t *p, size_t len) {
    s->total += len;
    while (len > 0) {
        size_t n = 64 - s->fill < len ? 64 - s->fill : len;

        memcpy(s->block + s->fill, p, n);
        s->fill += n;
        p += n;
        len -= n;
        if (s->fill == 64) {
            sha256_block(s, s->block);
            s->fill = 0;
        }
    }
}

static void sha256_final(struct sha256 *s, uint8_t out[32]) {
    uint64_t bits = s->total * 8;
    uint8_t pad = 0x80, zero = 0, len[8];
    unsigned int i;

    sha256_update(s, &pad, 1);
    while (s->fill != 56)
        sha256_update(s, &zero, 1);
    for (i = 0; i < 8; i++)
        len[i] = (uint8_t) (bits >> (56 - 8 * i));
    sha256_update(s, len, 8);
    for (i = 0; i < 32; i++)
        out[i] = (uint8_t) (s->h[i / 4] >> (24 - 8 * (i % 4)));
}

/* ------------------------------------------------------------------------------------------
 * IEEE 1609.2 (C-OER) */

/* An OER length determinant: a byte below 128, or 0x80 and the number of bytes that follow,
 * at most 3 (nothing in a frame comes near 16 MB) */
static bool oer_length(const uint8_t **p, const uint8_t *end, size_t *len) {
    uint8_t b, n;
    size_t v = 0;

    if (*p >= end)
        return false;
    b = *(*p)++;
    if (!(b & 0x80)) {
        *len = b;
        return true;
    }
    n = b & 0x7f;
    if (n < 1 || n > 3 || end - *p < n)
        return false;
    while (n--)
        v = (v << 8) | *(*p)++;
    *len = v;
    return true;
}

static bool oer_skip(const uint8_t **p, const uint8_t *end, size_t n) {
    if ((size_t) (end - *p) < n)
        return false;
    *p += n;
    return true;
}

/* A SEQUENCE's extension additions: a bit map of the ones present, in an open type, then
 * an open type (a length and the contents) for each one present */
static bool oer_skip_extensions(const uint8_t **p, const uint8_t *end) {
    const uint8_t *bitmap;
    size_t len, bits, i;

    if (!oer_length(p, end, &len) || len < 2 || (size_t) (end - *p) < len)
        return false;
    bitmap = *p;
    *p += len;
    /* the first byte is the number of unused bits at the end of the map */
    if (bitmap[0] > 7)
        return false;
    bits = (len - 1) * 8 - bitmap[0];
    for (i = 0; i < bits; i++) {
        size_t open_len;

        if ((bitmap[1 + i / 8] & (0x80 >> (i % 8))) &&
                (!oer_length(p, end, &open_len) || !oer_skip(p, end, open_len)))
            return false;
    }
    return true;
}

/* The lengths of the signatures recognised: a signed packet's signature is the last thing in
 * it, and a certificate's the last thing in the certificate, so the signer's certificate ends
 * where the packet's signature starts. Each is told by its first bytes alone, which can also be
 * the bytes inside a signature of another length: certificate_signature_len() and
 * certificate_end() try them all and weigh what each would leave before it. */
static const size_t signature_lens[3] = { 99, 98, 66 };

/* Whether a signature of len bytes, one of signature_lens, ends at end */
static bool signature_is(const uint8_t *start, const uint8_t *end, size_t len) {
    if ((size_t) (end - start) < len)
        return false;
    switch (len) {
        /* ecdsaBrainpoolP384r1Signature or ecdsaNistP384Signature, extensions in an open type
         * of 97 bytes: rSig 1 + 48, sSig 48 */
        case 99:
            return (end[-99] == 0x82 || end[-99] == 0x83) && end[-98] == 97 &&
                (end[-97] == 0x80 || end[-97] == 0x82 || end[-97] == 0x83);
        /* ecdsaNistP256Signature or ecdsaBrainpoolP256r1Signature, rSig uncompressed: 1 + 64,
         * sSig 32 */
        case 98:
            return (end[-98] == 0x80 || end[-98] == 0x81) && end[-97] == 0x84;
        /* the same, rSig x-only or compressed: 1 + 32, sSig 32 */
        case 66:
            return (end[-66] == 0x80 || end[-66] == 0x81) &&
                (end[-65] == 0x80 || end[-65] == 0x82 || end[-65] == 0x83);
    }
    return false;
}

/* Whether a certificate's verification key ends at p, as it ends a ToBeSignedCertificate with
 * no extension additions, right before the certificate's signature: verifyKeyIndicator's
 * verificationKey (0x80) with a P-256 key (0x80 NIST, 0x81 Brainpool), compressed or
 * uncompressed, or a P-384 one (0x82 Brainpool, 0x83 NIST, in an open type) */
static bool key_ends_at(const uint8_t *start, const uint8_t *p) {
    size_t n = (size_t) (p - start);

    if (n >= 35 && p[-35] == 0x80 && (p[-34] == 0x80 || p[-34] == 0x81) &&
            (p[-33] == 0x82 || p[-33] == 0x83))
        return true;
    if (n >= 67 && p[-67] == 0x80 && (p[-66] == 0x80 || p[-66] == 0x81) && p[-65] == 0x84)
        return true;
    if (n >= 52 && p[-52] == 0x80 && (p[-51] == 0x82 || p[-51] == 0x83) && p[-50] == 49 &&
            (p[-49] == 0x82 || p[-49] == 0x83))
        return true;
    return n >= 100 && p[-100] == 0x80 && (p[-99] == 0x82 || p[-99] == 0x83) && p[-98] == 97 &&
        p[-97] == 0x84;
}

/* The length of the certificate's own signature, which ends it at end, 0 when none is
 * recognised there. One that comes right after the verification key is taken over one that
 * does not (*keyed says which it was), and of two alike, the first in signature_lens. */
static size_t certificate_signature_len(const uint8_t *cert, const uint8_t *end, bool *keyed) {
    size_t i, found = 0;

    *keyed = false;
    for (i = 0; i < 3; i++) {
        if (!signature_is(cert, end, signature_lens[i]))
            continue;
        if (key_ends_at(cert, end - signature_lens[i])) {
            *keyed = true;
            return signature_lens[i];
        }
        if (found == 0)
            found = signature_lens[i];
    }
    return found;
}

/* Where the certificate that starts at cert ends, in a packet that ends at end: where the
 * packet's signature starts. Some senders put zero bytes after the signature (ETSI's sample
 * captures have one), so up to 3 of them are left out too. Every signature length is tried at
 * every such end, and the end taken is the one that leaves the likeliest certificate: one whose
 * own signature follows its verification key, then one with a signature of its own, then any
 * that starts as one; of two as likely, the one with more zero bytes left out. NULL when there
 * is none. */
static const uint8_t *certificate_end(const uint8_t *cert, const uint8_t *end) {
    const uint8_t *best = NULL;
    unsigned int best_score = 0, best_pad = 0, pad;
    size_t i;

    if (end - cert < 4 || cert[0] != 0x80 || cert[1] != 0x03)
        return NULL;
    for (pad = 0; pad <= 3; pad++) {
        const uint8_t *e = end - pad;

        /* the byte this pad leaves out */
        if (pad > 0 && (e - cert < 4 || *e != 0))
            break;
        for (i = 0; i < 3; i++) {
            const uint8_t *cert_end;
            unsigned int score = 1;
            bool keyed;

            if (!signature_is(cert, e, signature_lens[i]))
                continue;
            cert_end = e - signature_lens[i];
            if (cert_end - cert < 4)
                continue;
            if (certificate_signature_len(cert, cert_end, &keyed) != 0)
                score = keyed ? 3 : 2;
            if (score > best_score || (score == best_score && pad > best_pad)) {
                best = cert_end;
                best_score = score;
                best_pad = pad;
            }
        }
    }
    return best;
}

/* A certificate's HashedId8 (IEEE 1609.2 6.4.3): the last 8 bytes of its hash, taken over its
 * encoding with the signature's r in its x-only form, whatever form it was sent in. Only
 * SHA-256 is done: a certificate whose issuer hashes with SHA-384 has no ID here, and neither
 * has one whose own signature is not recognised. */
static bool certificate_id(const uint8_t *cert, size_t len, uint8_t id[8]) {
    const uint8_t *end = cert + len, *sig;
    bool keyed;
    size_t sig_len = certificate_signature_len(cert, end, &keyed);
    uint8_t x_only = 0x80, hash[32];
    struct sha256 s;

    /* CertificateBase: the preamble (a signature present), version 3, the type, and then the
     * issuer: 0x80 sha256AndDigest, 0x81 self with its hash algorithm, 0x82 sha384AndDigest */
    if (sig_len == 0 || len < sig_len + 5 || cert[0] != 0x80 || cert[1] != 0x03)
        return false;
    if (!(cert[3] == 0x80 || (cert[3] == 0x81 && cert[4] == 0x00)))
        return false;

    sig = end - sig_len;
    sha256_init(&s);
    if (sig_len == 99) {
        /* the P-384 signature's open type: the algorithm and the length stay, rSig's form
         * becomes x-only */
        sha256_update(&s, cert, (size_t) (sig + 2 - cert));
        sha256_update(&s, &x_only, 1);
        sha256_update(&s, sig + 3, 96);
    } else {
        sha256_update(&s, cert, (size_t) (sig + 1 - cert));
        sha256_update(&s, &x_only, 1);
        /* x, and then s; an uncompressed r's y is left out */
        sha256_update(&s, sig + 2, 32);
        sha256_update(&s, sig + (sig_len == 98 ? 66 : 34), 32);
    }
    sha256_final(&s, hash);
    memcpy(id, hash + 24, 8);
    return true;
}

/* What follows the payload of a signed packet: the rest of its SignedDataPayload, its
 * HeaderInfo (the ITS-AID, the generation time), its SignerIdentifier and its signature. As
 * much as can be read is kept. */
static void decode_signer(const uint8_t *q, const uint8_t *end, uint8_t payload_preamble,
        struct its_frame *f) {
    uint8_t header_preamble;
    size_t psid_len, i;
    uint32_t psid = 0;

    /* extDataHash, a SHA-256 hash, and the payload's extension additions */
    if ((payload_preamble & 0x20) && (q >= end || *q != 0x80 || !oer_skip(&q, end, 33)))
        return;
    if ((payload_preamble & 0x80) && !oer_skip_extensions(&q, end))
        return;

    /* HeaderInfo */
    if (q >= end)
        return;
    header_preamble = *q++;
    if (!oer_length(&q, end, &psid_len) || psid_len < 1 || psid_len > 4 ||
            (size_t) (end - q) < psid_len)
        return;
    for (i = 0; i < psid_len; i++)
        psid = (psid << 8) | *q++;
    f->its_aid = psid;
    f->have |= ITS_HAVE_ITS_AID;

    if (header_preamble & 0x40) {               /* generationTime */
        if (end - q < 8)
            return;
        f->generation_time = be64(q);
        f->have |= ITS_HAVE_GEN_TIME;
        q += 8;
    }
    if ((header_preamble & 0x20) && !oer_skip(&q, end, 8))      /* expiryTime */
        return;
    if ((header_preamble & 0x10) && !oer_skip(&q, end, 10))     /* generationLocation */
        return;
    if ((header_preamble & 0x08) && !oer_skip(&q, end, 3))      /* p2pcdLearningRequest */
        return;
    if (header_preamble & 0x04) {               /* missingCrlIdentifier */
        uint8_t crl_preamble;

        if (q >= end)
            return;
        crl_preamble = *q++;
        if (!oer_skip(&q, end, 5) || ((crl_preamble & 0x80) && !oer_skip_extensions(&q, end)))
            return;
    }
    /* encryptionKey: an open choice of keys, not decoded, and what follows it with it */
    if (header_preamble & 0x02)
        return;
    if ((header_preamble & 0x80) && !oer_skip_extensions(&q, end))
        return;

    /* SignerIdentifier */
    if (q >= end)
        return;
    switch (*q++) {
        case 0x80:      /* digest: the signing certificate's HashedId8 */
            if (end - q < 8)
                return;
            memcpy(f->signer_id, q, 8);
            f->signer = ITS_SIGNER_DIGEST;
            f->have |= ITS_HAVE_SIGNER | ITS_HAVE_SIGNER_ID;
            break;

        case 0x81: {    /* certificate: a SEQUENCE OF one, up to the packet's signature */
            size_t quantity_len;
            const uint8_t *cert_end;

            if (!oer_length(&q, end, &quantity_len) || quantity_len < 1 || quantity_len > 2 ||
                    !oer_skip(&q, end, quantity_len))
                return;
            cert_end = certificate_end(q, end);
            if (cert_end == NULL)
                return;
            f->certificate = q;
            f->certificate_len = (size_t) (cert_end - q);
            f->signer = ITS_SIGNER_CERTIFICATE;
            f->have |= ITS_HAVE_SIGNER;
            if (certificate_id(f->certificate, f->certificate_len, f->signer_id))
                f->have |= ITS_HAVE_SIGNER_ID;
            break;
        }

        case 0x82:      /* self */
            f->signer = ITS_SIGNER_SELF;
            f->have |= ITS_HAVE_SIGNER;
            break;
    }
}

/* A secured packet (the basic header's next header 2): an Ieee1609Dot2Data of protocol
 * version 3 holding signed data -- with a hash algorithm known, SHA-256 or SHA-384 -- whose
 * payload is unsecured data of version 3, the GeoNetworking packet from its common header on.
 * *p and *n are moved to that packet, and the signer is decoded. False for anything else: an
 * encrypted packet, or signed data that is not carried in the packet. */
static bool decode_secured(const uint8_t **p, size_t *n, struct its_frame *f) {
    const uint8_t *s = *p;
    size_t hdr_len = 7, len;

    if (*n < 7 || s[0] != 0x03 || s[1] != 0x81 || s[2] > 1 || !(s[3] & 0x40) ||
            s[4] != 0x03 || s[5] != 0x80)
        return false;

    len = s[6];
    if (len & 0x80) {
        size_t len_len = len & 0x7f;

        if (len_len < 1 || len_len > 2 || *n < 7 + len_len)
            return false;
        len = len_len == 1 ? s[7] : be16(s + 7);
        hdr_len += len_len;
    }

    if (*n < hdr_len + len) {
        /* Cut short: the signer is lost with the end, but the packet's start is there */
        f->truncated = true;
        len = *n - hdr_len;
    } else {
        /* the signer's certificate, if it sends one, is found by the signature at the end */
        decode_signer(s + hdr_len + len, s + *n, s[3], f);
    }

    *p = s + hdr_len;
    *n = len;
    return true;
}

/* The position vector a GeoNetworking extended header starts its sender's part with */
static void decode_position(const uint8_t *pv, struct its_frame *f) {
    uint16_t speed = be16(pv + 20) & 0x7fff;

    memcpy(f->gn_address, pv, 8);
    f->manual = (pv[0] & 0x80) != 0;
    f->station_type = (pv[0] >> 2) & 0x1f;
    memcpy(f->mid, pv + 2, 6);
    f->timestamp = be32(pv + 8);
    f->latitude = (int32_t) be32(pv + 12);
    f->longitude = (int32_t) be32(pv + 16);
    f->position_accurate = (pv[20] & 0x80) != 0;
    /* 15 bits, signed */
    f->speed = (int16_t) (speed & 0x4000 ? (int32_t) speed - 0x8000 : (int32_t) speed);
    f->heading = be16(pv + 22);
    f->have |= ITS_HAVE_POSITION;
}

/* The wildcard BSSID, which an OCB station puts in address 3 (IEEE 802.11-2024 11.18) */
static const uint8_t wildcard_bssid[6] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };

bool its_decode(const uint8_t *frame, size_t len, struct its_frame *f) {
    static const uint32_t lifetime_base_ms[4] = { 50, 1000, 10000, 100000 };
    const uint8_t *p, *pv;
    size_t pos, n, ext_len, pv_at, qos_at = 0;
    uint8_t fc0, fc1, framing;
    bool qos;

    memset(f, 0, sizeof(*f));

    /* 802.11: version 0, a data or QoS data frame (subtype 0 or 8), not protected */
    if (frame == NULL || len < 24)
        return false;
    fc0 = frame[0];
    fc1 = frame[1];
    if ((fc0 & 0x0f) != 0x08 || (fc0 & 0x70) != 0 || (fc1 & 0x40))
        return false;
    qos = (fc0 & 0x80) != 0;

    pos = 24;
    if ((fc1 & 0x03) == 0x03)       /* ToDS and FromDS: address 4 */
        pos += 6;
    if (qos) {                      /* QoS control, and HT control when the order bit is set */
        qos_at = pos;
        pos += 2;
        if (fc1 & 0x80)
            pos += 4;
    }

    /* The shortest that can follow: the EPD ethertype and the basic header */
    if (len < pos + 2 + 4)
        return false;
    /* An A-MSDU (QoS control bit 7) holds subframes, each with a header of its own, not the
     * packet itself */
    if (qos && (frame[qos_at] & 0x80))
        return false;

    if (len >= pos + sizeof(llc_snap_gn) + 4 &&
            memcmp(frame + pos, llc_snap_gn, sizeof(llc_snap_gn)) == 0) {
        framing = ITS_FRAMING_LLC_SNAP;
        pos += sizeof(llc_snap_gn);
    } else if (frame[pos] == 0x89 && frame[pos + 1] == 0x47 && (fc1 & 0x03) == 0 &&
            memcmp(frame + 16, wildcard_bssid, 6) == 0 && (qos || !(fc1 & 0x80))) {
        /* EPD (ETSI EN 303 797 4.5; IEEE 802.11-2024 Annex E.2.3 and E.2.4), in the OCB form alone */
        framing = ITS_FRAMING_EPD;
        pos += 2;
    } else {
        return false;
    }

    /* GeoNetworking basic header: version | next header, reserved, lifetime, RHL */
    f->version = frame[pos] >> 4;
    f->basic_next_header = frame[pos] & 0x0f;
    if (f->version > 1 || (f->basic_next_header != 1 && f->basic_next_header != 2)) {
        memset(f, 0, sizeof(*f));
        return false;
    }
    f->lifetime_ms = (uint32_t) (frame[pos + 2] >> 2) * lifetime_base_ms[frame[pos + 2] & 0x03];
    f->remaining_hops = frame[pos + 3];
    pos += 4;

    memcpy(f->receiver, frame + 4, 6);
    memcpy(f->transmitter, frame + 10, 6);
    memcpy(f->bssid, frame + 16, 6);
    f->qos = qos;
    f->duration_id = (uint16_t) (frame[2] | (frame[3] << 8));
    f->group_addressed = (frame[4] & 0x01) != 0;
    f->framing = framing;

    /* From here on it is an ITS-G5 frame, whatever else can be read of it */
    p = frame + pos;
    n = len - pos;

    if (f->basic_next_header == 2) {
        f->secured = true;
        if (!decode_secured(&p, &n, f))
            return true;
    }

    /* Common header: next header | reserved, HT | HST, traffic class, flags, PL, MHL,
     * reserved */
    if (n < 8) {
        f->truncated = true;
        return true;
    }
    f->next_header = p[0] >> 4;
    f->header_type = p[1];
    f->traffic_class = p[2];
    f->mobile = (p[3] & 0x80) != 0;
    f->payload_length = be16(p + 4);
    f->max_hops = p[6];
    /* A single-hop packet is never forwarded, whatever MHL a sender put in it */
    f->forwarded = f->remaining_hops < f->max_hops && f->header_type != ITS_HT_BEACON &&
        f->header_type != ITS_HT_SHB;
    f->have |= ITS_HAVE_COMMON;
    p += 8;
    n -= 8;

    /* Extended header: its length, and where the source position vector is in it (after a
     * sequence number and 2 reserved bytes, in all but beacons and SHB) */
    switch (f->header_type) {
        case ITS_HT_BEACON:
            ext_len = 24;
            pv_at = 0;
            break;
        case ITS_HT_GUC:            /* + the destination's short position vector */
        case ITS_HT_LS_REPLY:
            ext_len = 48;
            pv_at = 4;
            break;
        case ITS_HT_GAC_CIRCLE:     /* + the destination area */
        case ITS_HT_GAC_RECT:
        case ITS_HT_GAC_ELLIPSE:
        case ITS_HT_GBC_CIRCLE:
        case ITS_HT_GBC_RECT:
        case ITS_HT_GBC_ELLIPSE:
            ext_len = 44;
            pv_at = 4;
            break;
        case ITS_HT_SHB:            /* + the congestion control fields */
            ext_len = 28;
            pv_at = 0;
            break;
        case ITS_HT_TSB:
            ext_len = 28;
            pv_at = 4;
            break;
        case ITS_HT_LS_REQUEST:     /* + the GeoNetworking address asked for */
            ext_len = 36;
            pv_at = 4;
            break;
        default:                    /* any, or a type unknown: nothing to read further */
            return true;
    }
    if (n < ext_len) {
        f->truncated = true;
        return true;
    }

    if (pv_at != 0) {
        f->sequence_number = be16(p);
        f->have |= ITS_HAVE_SEQUENCE;
    }
    pv = p + pv_at;
    decode_position(pv, f);

    if ((f->header_type >> 4) == 3 || (f->header_type >> 4) == 4) {
        const uint8_t *area = pv + 24;

        f->area_latitude = (int32_t) be32(area);
        f->area_longitude = (int32_t) be32(area + 4);
        f->area_a = be16(area + 8);
        f->area_b = be16(area + 10);
        f->area_angle = be16(area + 12);
        f->have |= ITS_HAVE_AREA;
    } else if (f->header_type == ITS_HT_SHB) {
        f->cbr_l0 = pv[24];
        f->cbr_l1 = pv[25];
        f->tx_power = pv[26] >> 3;
        f->have |= ITS_HAVE_DCC;
    }

    p += ext_len;
    n -= ext_len;
    if (f->payload_length > n)
        f->truncated = true;
    else
        n = f->payload_length;

    /* BTP-A (destination port, source port) or BTP-B (destination port, its info) */
    if ((f->next_header != ITS_NH_BTP_A && f->next_header != ITS_NH_BTP_B) || n < 4)
        return true;
    f->btp_port = be16(p);
    f->btp_info = be16(p + 2);
    f->pdu = p + 4;
    f->pdu_len = n - 4;
    f->have |= ITS_HAVE_BTP;

    /* ITS PDU header: protocol version, message ID, station ID. Anything can follow BTP, so
     * only a header that looks like one, on a port that carries ITS messages with it, is
     * taken for one: a version of 0 (an EVCSN's) to 3 and a message ID that exists. */
    if (f->pdu_len >= 6 && f->pdu[0] <= 3 &&
            f->pdu[1] >= 1 && f->pdu[1] <= ITS_MSG_LAST &&
            ((f->btp_port >= ITS_PORT_CAM && f->btp_port <= ITS_PORT_RTCMEM) ||
             f->btp_port == ITS_PORT_VAM)) {
        f->protocol_version = f->pdu[0];
        f->message_id = f->pdu[1];
        f->station_id = be32(f->pdu + 2);
        f->have |= ITS_HAVE_PDU_HEADER;
    }

    return true;
}

uint8_t its_message_type(const struct its_frame *f) {
    if (f->have & ITS_HAVE_PDU_HEADER)
        return f->message_id;
    if (!(f->have & ITS_HAVE_BTP))
        return ITS_MSG_NONE;

    switch (f->btp_port) {
        case ITS_PORT_CAM:      return ITS_MSG_CAM;
        case ITS_PORT_DENM:     return ITS_MSG_DENM;
        case ITS_PORT_MAPEM:    return ITS_MSG_MAPEM;
        case ITS_PORT_SPATEM:   return ITS_MSG_SPATEM;
        case ITS_PORT_SAEM:     return ITS_MSG_SAEM;
        case ITS_PORT_IVIM:     return ITS_MSG_IVIM;
        case ITS_PORT_SREM:     return ITS_MSG_SREM;
        case ITS_PORT_SSEM:     return ITS_MSG_SSEM;
        case ITS_PORT_CPM:      return ITS_MSG_CPM;
        case ITS_PORT_EVCSN:    return ITS_MSG_EVCSN;
        case ITS_PORT_TPG:      return ITS_MSG_TISTPG;
        case ITS_PORT_EVRSR:    return ITS_MSG_EVRSR;
        case ITS_PORT_RTCMEM:   return ITS_MSG_RTCMEM;
        case ITS_PORT_VAM:      return ITS_MSG_VAM;
    }
    return ITS_MSG_NONE;
}

bool its_position_valid(int32_t latitude, int32_t longitude) {
    return latitude >= -900000000 && latitude <= 900000000 &&
        longitude >= -1800000000 && longitude <= 1800000000 &&
        (latitude != 0 || longitude != 0);
}

const char *its_message_name(uint8_t message_type) {
    static const char *const names[ITS_MSG_LAST + 1] = {
        NULL, "DENM", "CAM", "POIM", "SPATEM", "MAPEM", "IVIM", "EV-RSR", "TISTPG", "SREM",
        "SSEM", "EVCSN", "SAEM", "RTCMEM", "CPM", "IMZM", "VAM", "DSM", "PCIM", "PCVM", "MCM",
        "PAM",
    };

    return message_type <= ITS_MSG_LAST ? names[message_type] : NULL;
}

const char *its_station_type_name(uint8_t station_type) {
    static const char *const names[16] = {
        "unknown", "pedestrian", "cyclist", "moped", "motorcycle", "passengerCar", "bus",
        "lightTruck", "heavyTruck", "trailer", "specialVehicle", "tram", "lightVruVehicle",
        "animal", "agricultural", "roadSideUnit",
    };

    return station_type < 16 ? names[station_type] : NULL;
}

const char *its_header_type_name(uint8_t header_type) {
    switch (header_type) {
        case ITS_HT_BEACON:         return "BEACON";
        case ITS_HT_GUC:            return "GUC";
        case ITS_HT_GAC_CIRCLE:
        case ITS_HT_GAC_RECT:
        case ITS_HT_GAC_ELLIPSE:    return "GAC";
        case ITS_HT_GBC_CIRCLE:
        case ITS_HT_GBC_RECT:
        case ITS_HT_GBC_ELLIPSE:    return "GBC";
        case ITS_HT_SHB:            return "SHB";
        case ITS_HT_TSB:            return "TSB";
        case ITS_HT_LS_REQUEST:     return "LS request";
        case ITS_HT_LS_REPLY:       return "LS reply";
    }
    return NULL;
}

/* ETSI TS 102 894-2 CauseCodeType: its_web.py's table, with the two it lacks (28 and 100) */
const char *its_cause_name(uint8_t cause) {
    switch (cause) {
        case 0:     return "reserved";
        case 1:     return "trafficCondition";
        case 2:     return "accident";
        case 3:     return "roadworks";
        case 5:     return "impassability";
        case 6:     return "adverseWeatherCondition-Adhesion";
        case 7:     return "aquaplaning";
        case 9:     return "hazardousLocation-SurfaceCondition";
        case 10:    return "hazardousLocation-ObstacleOnTheRoad";
        case 11:    return "hazardousLocation-AnimalOnTheRoad";
        case 12:    return "humanPresenceOnTheRoad";
        case 14:    return "wrongWayDriving";
        case 15:    return "rescueAndRecoveryWorkInProgress";
        case 17:    return "adverseWeatherCondition-ExtremeWeatherCondition";
        case 18:    return "adverseWeatherCondition-Visibility";
        case 19:    return "adverseWeatherCondition-Precipitation";
        case 20:    return "violence";
        case 26:    return "slowVehicle";
        case 27:    return "dangerousEndOfQueue";
        case 28:    return "publicTransportVehicleApproaching";
        case 91:    return "vehicleBreakdown";
        case 92:    return "postCrash";
        case 93:    return "humanProblem";
        case 94:    return "stationaryVehicle";
        case 95:    return "emergencyVehicleApproaching";
        case 96:    return "hazardousLocation-DangerousCurve";
        case 97:    return "collisionRisk";
        case 98:    return "signalViolation";
        case 99:    return "dangerousSituation";
        case 100:   return "railwayLevelCrossing";
    }
    return NULL;
}

/* ------------------------------------------------------------------------------------------
 * ASN.1 unaligned PER, which the ITS messages are in: a bit reader whose error sticks, so that
 * a run of reads is checked once at its end, and reads nothing past the end of the message */

struct bits {
    const uint8_t *data;
    size_t len;     /* bits */
    size_t pos;     /* bits */
    bool err;
};

static uint64_t bits(struct bits *b, unsigned int n) {
    uint64_t v = 0;
    unsigned int i;

    if (b->err || n > 64 || n > b->len - b->pos) {
        b->err = true;
        return 0;
    }
    for (i = 0; i < n; i++, b->pos++)
        v = (v << 1) | ((b->data[b->pos >> 3] >> (7 - (b->pos & 7))) & 1);
    return v;
}

/* A constrained whole number of n bits whose lowest value is min */
static int32_t bits_int(struct bits *b, unsigned int n, int32_t min) {
    return (int32_t) ((int64_t) bits(b, n) + min);
}

/* A BIT STRING of a fixed size: its first bit (named bit 0) becomes bit 0 */
static uint8_t bits_string(struct bits *b, unsigned int n) {
    uint32_t v = (uint32_t) bits(b, n);
    uint8_t r = 0;
    unsigned int i;

    for (i = 0; i < n; i++)
        if (v & (1u << (n - 1 - i)))
            r |= (uint8_t) (1u << i);
    return r;
}

/* An unconstrained length determinant, below 16K: the fragmented form is not for messages
 * this size */
static size_t bits_length(struct bits *b) {
    if (!bits(b, 1))
        return (size_t) bits(b, 7);
    if (!bits(b, 1))
        return (size_t) bits(b, 14);
    b->err = true;
    return 0;
}

/* A SEQUENCE's extension additions, after its root components, when its extension bit was
 * set: how many there are (a normally small number), a bit for each one present, and an open
 * type, a length and its octets, for each present */
static void bits_skip_extensions(struct bits *b) {
    uint64_t present;
    size_t n, i;

    n = bits(b, 1) ? bits_length(b) : (size_t) bits(b, 6) + 1;
    if (n == 0 || n > 64) {
        b->err = true;
        return;
    }
    present = bits(b, (unsigned int) n);
    for (i = 0; i < n && !b->err; i++) {
        if (present & ((uint64_t) 1 << (n - 1 - i))) {
            size_t octets = bits_length(b);

            if (b->err || octets > (b->len - b->pos) / 8) {
                b->err = true;
                return;
            }
            b->pos += octets * 8;
        }
    }
}

bool its_decode_cam(const uint8_t *pdu, size_t len, struct its_cam *cam) {
    struct bits b;
    bool lf, basic_ext;
    uint8_t opt, flags = 0;

    memset(cam, 0, sizeof(*cam));

    if (pdu == NULL || len < 6 || (pdu[0] != 1 && pdu[0] != 2) || pdu[1] != ITS_MSG_CAM)
        return false;
    cam->protocol_version = pdu[0];
    cam->station_id = be32(pdu + 2);

    /* after the ITS PDU header */
    b.data = pdu;
    b.len = len * 8;
    b.pos = 6 * 8;
    b.err = false;

    cam->generation_delta_time = (uint16_t) bits(&b, 16);
    bits(&b, 1);                        /* CamParameters' extension bit (after the containers) */
    lf = bits(&b, 1) != 0;              /* lowFrequencyContainer present */
    bits(&b, 1);                        /* specialVehicleContainer present */

    /* BasicContainer: station type, reference position */
    basic_ext = bits(&b, 1) != 0;
    cam->station_type = (uint8_t) bits(&b, 8);
    cam->latitude = bits_int(&b, 31, -900000000);
    cam->longitude = bits_int(&b, 32, -1800000000);
    bits(&b, 12 + 12 + 12);             /* positionConfidenceEllipse */
    cam->altitude = bits_int(&b, 20, -100000);
    bits(&b, 4);                        /* altitudeConfidence */
    if (basic_ext)
        bits_skip_extensions(&b);
    if (b.err)
        return false;
    cam->flags |= ITS_CAM_BASIC;

    /* HighFrequencyContainer, a choice with an extension bit: a vehicle's, or an RSU's (with
     * nothing in it that is decoded here, and nothing after it that is reached) */
    if (bits(&b, 1))
        return true;
    if (bits(&b, 1)) {
        if (!b.err)
            cam->flags |= ITS_CAM_RSU;
        return true;
    }

    opt = (uint8_t) bits(&b, 7);        /* accelerationControl .. cenDsrcTollingZone present */
    cam->heading = (uint16_t) bits(&b, 12);
    bits(&b, 7);                        /* headingConfidence */
    cam->speed = (uint16_t) bits(&b, 14);
    bits(&b, 7);                        /* speedConfidence */
    cam->drive_direction = (uint8_t) bits(&b, 2);
    cam->vehicle_length = (uint16_t) bits_int(&b, 10, 1);
    bits(&b, 3);                        /* vehicleLengthConfidenceIndication */
    cam->vehicle_width = (uint8_t) bits_int(&b, 6, 1);
    cam->longitudinal_acceleration = (int16_t) bits_int(&b, 9, -160);
    bits(&b, 7);                        /* accelerationConfidence */
    /* CurvatureValue: -30000..30001 in a version 1 CAM (CDD TS 102 894-2 V1.2.1), -1023..1023
     * in version 2 (V1.3.1). Read at the other's width, everything after it would be read 5 bits
     * off, the vehicle role and exterior lights among it. */
    if (cam->protocol_version == 1)
        cam->curvature = (int16_t) bits_int(&b, 16, -30000);
    else
        cam->curvature = (int16_t) bits_int(&b, 11, -1023);
    bits(&b, 3);                        /* curvatureConfidence */
    if (bits(&b, 1))                    /* curvatureCalculationMode, an extension value */
        bits(&b, 7);
    else
        bits(&b, 2);
    cam->yaw_rate = (int16_t) bits_int(&b, 16, -32766);
    bits(&b, 4);                        /* yawRateConfidence */
    if (b.err)
        return true;
    cam->flags |= ITS_CAM_HF;

    if (opt & 0x40) {
        cam->acceleration_control = bits_string(&b, 7);
        flags |= ITS_CAM_ACC_CTRL;
    }
    if (opt & 0x20) {
        cam->lane_position = (int8_t) bits_int(&b, 4, -1);
        flags |= ITS_CAM_LANE;
    }
    if (opt & 0x10) {
        cam->steering_wheel_angle = (int16_t) bits_int(&b, 10, -511);
        bits(&b, 7);                    /* steeringWheelAngleConfidence */
        flags |= ITS_CAM_STEERING;
    }
    if (opt & 0x08) {
        cam->lateral_acceleration = (int16_t) bits_int(&b, 9, -160);
        bits(&b, 7);                    /* accelerationConfidence */
        flags |= ITS_CAM_LAT_ACC;
    }
    if (opt & 0x04)
        bits(&b, 9 + 7);                /* verticalAcceleration */
    if (opt & 0x02)
        bits(&b, 3);                    /* performanceClass */
    if (opt & 0x01) {                   /* cenDsrcTollingZone */
        bool ext = bits(&b, 1) != 0, zone_id = bits(&b, 1) != 0;

        bits(&b, 31 + 32);              /* protectedZoneLatitude, protectedZoneLongitude */
        if (zone_id)
            bits(&b, 27);               /* cenDsrcTollingZoneID */
        if (ext)
            bits_skip_extensions(&b);
    }
    if (b.err)
        return true;
    cam->flags |= flags;

    /* LowFrequencyContainer: a choice with an extension bit and one alternative, which takes
     * no bits to pick */
    if (lf && !bits(&b, 1)) {
        cam->vehicle_role = (uint8_t) bits(&b, 4);
        cam->exterior_lights = bits_string(&b, 8);
        if (!b.err)
            cam->flags |= ITS_CAM_LF;
    }

    return true;
}

/* A CauseCode: an extension bit, the cause, the sub cause, and the extension additions */
static void denm_cause(struct bits *b, uint8_t *cause, uint8_t *sub_cause) {
    bool ext = bits(b, 1) != 0;

    *cause = (uint8_t) bits(b, 8);
    *sub_cause = (uint8_t) bits(b, 8);
    if (ext)
        bits_skip_extensions(b);
}

bool its_decode_denm(const uint8_t *pdu, size_t len, struct its_denm *denm) {
    struct bits b;
    bool situation, m_ext, has_termination, has_distance, has_direction, has_validity;
    bool has_interval;

    memset(denm, 0, sizeof(*denm));

    if (pdu == NULL || len < 6 || (pdu[0] != 1 && pdu[0] != 2) || pdu[1] != ITS_MSG_DENM)
        return false;
    denm->station_id = be32(pdu + 2);

    b.data = pdu;
    b.len = len * 8;
    b.pos = 6 * 8;
    b.err = false;

    situation = bits(&b, 1) != 0;       /* situation, location, alacarte present */
    bits(&b, 2);

    /* ManagementContainer */
    m_ext = bits(&b, 1) != 0;
    has_termination = bits(&b, 1) != 0;
    has_distance = bits(&b, 1) != 0;
    has_direction = bits(&b, 1) != 0;
    has_validity = bits(&b, 1) != 0;
    has_interval = bits(&b, 1) != 0;
    denm->originating_station_id = (uint32_t) bits(&b, 32);     /* actionID */
    denm->sequence_number = (uint16_t) bits(&b, 16);
    denm->detection_time = bits(&b, 42);
    denm->reference_time = bits(&b, 42);
    if (has_termination)
        denm->termination = (uint8_t) (1 + bits(&b, 1));
    denm->latitude = bits_int(&b, 31, -900000000);              /* eventPosition */
    denm->longitude = bits_int(&b, 32, -1800000000);
    bits(&b, 12 + 12 + 12);             /* positionConfidenceEllipse */
    denm->altitude = bits_int(&b, 20, -100000);
    bits(&b, 4);                        /* altitudeConfidence */
    if (has_distance)
        bits(&b, 3);                    /* relevanceDistance */
    if (has_direction)
        bits(&b, 2);                    /* relevanceTrafficDirection */
    denm->validity_duration = has_validity ? (uint32_t) bits(&b, 17) : 600;
    if (has_interval)
        bits(&b, 14);                   /* transmissionInterval */
    denm->station_type = (uint8_t) bits(&b, 8);
    if (m_ext)
        bits_skip_extensions(&b);
    if (b.err)
        return false;
    denm->flags |= ITS_DENM_MANAGEMENT;

    /* SituationContainer: an extension bit, linkedCause and eventHistory present, the
     * information quality, the event's cause, and a linked cause */
    if (situation) {
        bool linked;

        bits(&b, 1);
        linked = bits(&b, 1) != 0;
        bits(&b, 1);
        denm->information_quality = (uint8_t) bits(&b, 3);
        denm_cause(&b, &denm->cause, &denm->sub_cause);
        if (b.err)
            return true;
        denm->flags |= ITS_DENM_SITUATION;

        if (linked) {
            denm_cause(&b, &denm->linked_cause, &denm->linked_sub_cause);
            if (!b.err)
                denm->flags |= ITS_DENM_LINKED;
        }
    }

    return true;
}

/* ------------------------------------------------------------------------------------------
 * 802.11bd (NGV) PPDUs, as an 802.11p receiver hears them: its_decode.h says how. Every bit array
 * here holds one bit a byte, in the order it is sent; the clause numbers are IEEE 802.11-2024's. */

/* The L-SIG of a 3 Mb/s frame of length octets (17.3.4, 32.3.8.5): RATE 1101, a reserved 0, the
 * LENGTH from its lowest bit, even parity over the 17 bits before it, and 6 tail bits of 0 */
static void ngv_lsig(size_t length, uint8_t b[24]) {
    static const uint8_t rate_3mbps[4] = { 1, 1, 0, 1 };
    unsigned int i, parity = 0;

    memset(b, 0, 24);
    memcpy(b, rate_3mbps, 4);
    for (i = 0; i < 12; i++)
        b[5 + i] = (uint8_t) ((length >> i) & 1);
    for (i = 0; i < 17; i++)
        parity ^= b[i];
    b[17] = (uint8_t) parity;
}

/* The CRC of an NGV-SIG (27.3.11.7.3, as Table 32-10 has it): the 8-bit CRC of the HT-SIG
 * (19.3.9.4.4: D^8 + D^2 + D + 1, preset to ones, sent inverted, its highest bit first) over
 * B0-B13, of which the first 4 bits sent are kept. Bit k of the result is the k-th sent. */
static unsigned int ngv_crc4(uint32_t sig) {
    unsigned int reg = 0xff, i, crc = 0;

    for (i = 0; i < 14; i++) {
        unsigned int fb = ((sig >> i) & 1) ^ ((reg >> 7) & 1);

        reg = ((reg << 1) & 0xff) ^ (fb ? 0x07 : 0x00);
    }
    for (i = 0; i < 4; i++)
        crc |= (((reg >> (7 - i)) & 1) ^ 1) << i;
    return crc;
}

/* Floor division by a positive d, which C's / is not for a negative n */
static long floor_div(long n, long d) {
    long q = n / d;

    return (n % d != 0 && n < 0) ? q - 1 : q;
}

bool its_ngv_parse_sig(uint32_t sig, struct its_ngv_sig *out) {
    static const uint8_t midambles[4] = { 4, 8, 16, 0 };
    struct its_ngv_sig s;
    bool mcs_ok, mode_ok;

    memset(&s, 0, sizeof(s));
    sig &= 0xffffff;
    s.sig = sig;
    s.phy_version = (uint8_t) (sig & 3);
    s.bw_mhz = (sig >> 2) & 1 ? 20 : 10;
    s.mcs = (uint8_t) ((sig >> 3) & 15);
    s.nss = (uint8_t) (((sig >> 7) & 1) + 1);
    s.midamble_code = (uint8_t) ((sig >> 8) & 3);
    s.midamble = midambles[s.midamble_code];
    s.b10 = (uint8_t) ((sig >> 10) & 1);
    s.ldpc_extra = (uint8_t) ((sig >> 11) & 1);
    s.ltf_rep = (uint8_t) ((sig >> 12) & 1);
    s.b13 = (uint8_t) ((sig >> 13) & 1);
    /* 2x with repetition is the format of 10 MHz BPSK-DCM with one stream, B10 then being
     * reserved (32.3.8.10, Table 32-10) */
    if (s.bw_mhz == 10 && s.mcs == 15 && s.nss == 1)
        s.ltf = ITS_NGV_LTF_2X_REP;
    else
        s.ltf = s.b10 ? ITS_NGV_LTF_1X : ITS_NGV_LTF_2X;
    s.n_ltf = (uint8_t) (s.nss * (s.ltf_rep + 1));          /* Table 32-11 */
    s.crc_ok = ngv_crc4(sig) == ((sig >> 14) & 15);
    s.tail_ok = (sig >> 18) == 0;

    /* A mode of clause 32 (32.3.14): an NGV-MCS of the bandwidth's (15 not with 2 streams), B10
     * set with 2x-rep, two streams with 2x, and LTF repetition only in an NGV ranging NDP (NGV-MCS
     * 0, 2x, no LDPC extra symbol: 32.3.16); B13 set and midamble code 3 unused (Table 32-10) */
    mcs_ok = (s.mcs <= (s.bw_mhz == 10 ? 8 : 9) || s.mcs == 15) && !(s.nss == 2 && s.mcs == 15);
    mode_ok = !(s.ltf == ITS_NGV_LTF_2X_REP && s.b10 != 1) && !(s.nss == 2 && s.b10 == 1) &&
        !(s.ltf_rep == 1 && (s.mcs != 0 || s.b10 != 0 || s.ldpc_extra != 0));
    s.reserved = !(s.b13 == 1 && s.midamble_code != 3 && mcs_ok && mode_ok);
    s.filtered = s.phy_version != 0;
    s.valid = s.crc_ok && s.tail_ok && !s.reserved && !s.filtered;

    if (out != NULL)
        *out = s;
    return s.valid;
}

/* An NGV-LTF symbol, in 0.1 us (Table 32-6), by ITS_NGV_LTF_* */
static const long ngv_ltf_100ns[3] = { 80, 48, 144 };

/* The coded and the data bits of a data symbol of s's NGV-MCS (32.3.5, Tables 32-21 to 32-24),
 * and its code rate, num / den. False for an NGV-MCS that has none. */
static bool ngv_mcs(const struct its_ngv_sig *s, long *ncbps, long *ndbps, long *num, long *den) {
    /* NGV-MCS 0-9: the bits a subcarrier carries, and the code rate */
    static const uint8_t bpscs[10] = { 1, 2, 2, 4, 4, 6, 6, 6, 8, 8 };
    static const uint8_t rate_num[10] = { 1, 1, 3, 1, 3, 2, 3, 5, 3, 5 };
    static const uint8_t rate_den[10] = { 2, 2, 4, 2, 4, 3, 4, 6, 4, 6 };
    long nsd = s->bw_mhz == 10 ? 52 : 108, bits;

    if (s->mcs == 15) {
        /* BPSK-DCM: every bit on two subcarriers, so half as many data subcarriers */
        nsd /= 2;
        bits = 1;
        *num = 1;
        *den = 2;
    } else if (s->mcs <= 9) {
        bits = bpscs[s->mcs];
        *num = rate_num[s->mcs];
        *den = rate_den[s->mcs];
    } else {
        return false;
    }
    *ncbps = nsd * bits * s->nss;
    *ndbps = *ncbps * *num / *den;
    return true;
}

/* The LDPC encoding of a data field of nsi symbols before any extra one (19.3.11.7.5 a) to e), as
 * 21.3.10.5.4 runs it, which clause 32 uses): whether it adds the extra symbol, and the PSDU_LENGTH
 * the nsi symbols carry (32-43). With the code rate R = num / den, everything is in whole numbers:
 * each comparison is multiplied out by den, and by 10 or 5 for the tenths and fifths. */
static void ngv_ldpc(long nsi, long ncbps, long ndbps, long num, long den, long *extra,
        long *psdu_length) {
    long npld = nsi * ndbps, navbits = nsi * ncbps, q = den - num, ncw, lldpc, nshrt, npunc;

    /* the number of codewords and their length (Table 19-16) */
    if (navbits <= 648) {
        ncw = 1;
        lldpc = navbits * den >= npld * den + 912 * q ? 1296 : 648;
    } else if (navbits <= 1296) {
        ncw = 1;
        lldpc = navbits * den >= npld * den + 1464 * q ? 1944 : 1296;
    } else if (navbits <= 1944) {
        ncw = 1;
        lldpc = 1944;
    } else if (navbits <= 2592) {
        ncw = 2;
        lldpc = navbits * den >= npld * den + 2916 * q ? 1944 : 1296;
    } else {
        ncw = (npld * den + 1944 * num - 1) / (1944 * num);
        lldpc = 1944;
    }
    /* the shortening and puncturing bits (19-37), (19-38), and whether so much would be
     * punctured that a symbol is added (19-39) */
    nshrt = ncw * (lldpc * num / den) - npld;
    if (nshrt < 0)
        nshrt = 0;
    npunc = ncw * lldpc - navbits - nshrt;
    if (npunc < 0)
        npunc = 0;
    *extra = ((10 * den * npunc > ncw * lldpc * q && 5 * q * nshrt < 6 * npunc * num) ||
            10 * den * npunc > 3 * ncw * lldpc * q) ? 1 : 0;
    *psdu_length = floor_div(npld - 16, 8);
}

/* Whether a transmitter that follows clause 32 can send a data PPDU of LENGTH l with the NGV-SIG s
 * and the n_sym data symbols the receiver counts: the PPDU carries at least one octet (32-43, with
 * Table 32-1's APEP_LENGTH of 1 or more), B11 is what the LDPC encoding of n_sym - B11 symbols gives
 * (Table 32-10, 21.3.10.5.4), and the LENGTH is what (32-8) makes of the TXTIME (32-42) of n_sym
 * symbols with their midambles (32-36). Of the (NGV-SIG, LENGTH) pairs the symbol count allows, more
 * than half fail it. */
static bool ngv_conformant(size_t l, const struct its_ngv_sig *s, long n_sym, long n_sym_init) {
    long ncbps, ndbps, num, den, extra, psdu_length, n_ma, ltf_time, txtime;

    if (!ngv_mcs(s, &ncbps, &ndbps, &num, &den))
        return false;
    ngv_ldpc(n_sym_init, ncbps, ndbps, num, den, &extra, &psdu_length);
    if (psdu_length < 1 || extra != s->ldpc_extra)
        return false;
    n_ma = (n_sym - 1) / s->midamble;
    ltf_time = (long) s->n_ltf * ngv_ltf_100ns[s->ltf] * (1 + n_ma);
    txtime = 72 + n_sym * 8 + 8 * ((ltf_time + 79) / 80);
    return (txtime - 40) / 8 * 3 - 3 == (long) l;
}

/* What follows the RNGV-SIG of a PPDU of LENGTH l with the valid NGV-SIG s: an NGV ranging NDP
 * (32.3.16: no data field, so a LENGTH of exactly 9 + 3 x the NGV-LTFs), or data symbols, at
 * least one, as many as the receiver counts from the LENGTH (the receive procedure of 32.3.14:
 * the time after the NGV-LTFs, less a midamble of the NGV-LTFs' length after every
 * s->midamble data symbols), in a PPDU a conformant transmitter can send (ngv_conformant()).
 * False when the LENGTH fits neither. */
static bool ngv_rx_plan(size_t l, struct its_ngv_sig *s) {
    long tl, t_pre, total, num, n_ma, n_sym, n_sym_init;
    bool ndp_shape = s->mcs == 0 && s->b10 == 0 && s->ldpc_extra == 0;
    bool ndp_length = l == 9 + 3 * (size_t) s->n_ltf;

    if (s->ltf_rep) {
        if (!(ndp_shape && ndp_length))
            return false;
        s->ndp = true;
        return true;
    }

    /* In 0.1 us: the PPDU after the L-SIG, (LENGTH + 3) x 8 / 3 us; before the data, the
     * RL-SIG, NGV-SIG, RNGV-SIG and NGV-STF (32 us) and the NGV-LTFs */
    tl = (long) s->n_ltf * ngv_ltf_100ns[s->ltf];
    t_pre = 320 + tl;
    total = ((long) l + 3) * 80 / 3;
    num = total - t_pre - 80;
    n_ma = num < 0 ? 0 : num / (tl + (long) s->midamble * 80);
    n_sym = floor_div(total - t_pre - n_ma * tl, 80);
    n_sym_init = n_sym - s->ldpc_extra;

    if (n_sym == 0 && ndp_shape && ndp_length) {
        s->ndp = true;
        return true;
    }
    if (n_sym < 1 || n_sym_init < 1 || !ngv_conformant(l, s, n_sym, n_sym_init))
        return false;
    s->n_sym = (uint16_t) n_sym;
    s->n_sym_init = (uint16_t) n_sym_init;
    s->n_ma = (uint16_t) n_ma;
    return true;
}

bool its_ngv_signature(const uint8_t *psdu, size_t avail, size_t length, unsigned int rate_500kbps,
        bool strict, struct its_ngv_sig *out) {
    uint8_t lsig[24], t[56];
    struct its_ngv_sig s;
    unsigned int state = 0, i;
    uint32_t sig = 0, rsig = 0;

    memset(&s, 0, sizeof(s));
    if (out != NULL)
        memset(out, 0, sizeof(*out));
    if (psdu == NULL || (rate_500kbps != 0 && rate_500kbps != 6))
        return false;
    if (avail < 7 || avail > length || length < 7 || length % 3 != 0 || length > 4095)
        return false;

    /* The receiver's descrambler starts from the first 7 bits it decoded, which are the L-SIG's
     * B0-B6 (17.3.5.5), the first in its highest bit, and what it puts out from the 8th bit on is
     * what it took off the octets. t: the octets' bits, scrambled again -- what the receiver
     * decoded from its 17th bit on, after the 16 of the SERVICE field, the L-SIG's first 16. */
    ngv_lsig(length, lsig);
    for (i = 0; i < 7; i++)
        state |= (unsigned int) lsig[i] << (6 - i);
    for (i = 7; i < 72; i++) {
        unsigned int fb = ((state >> 6) ^ (state >> 3)) & 1;

        state = ((state << 1) & 0x7e) | fb;
        if (i >= 16)
            t[i - 16] = (uint8_t) (((psdu[(i - 16) / 8] >> ((i - 16) % 8)) & 1) ^ fb);
    }

    /* the L-SIG's B16-B23: LENGTH bit 11, the parity, the tail */
    if (memcmp(t, lsig + 16, 8) != 0)
        return false;
    for (i = 0; i < 24; i++) {
        sig |= (uint32_t) t[8 + i] << i;
        rsig |= (uint32_t) t[32 + i] << i;
    }
    /* the RNGV-SIG repeats the NGV-SIG (32.3.8.8) */
    if ((sig & 0xffff) != (rsig & 0xffff) || (strict && sig != rsig))
        return false;
    if (!its_ngv_parse_sig(sig, &s))
        return false;
    if (!ngv_rx_plan(length, &s))
        return false;
    s.l_length = (uint16_t) length;
    s.txtime_us = (uint32_t) ((length + 3) / 3 * 8 + 40);
    s.octet6_ok = sig == rsig;

    if (out != NULL)
        *out = s;
    return true;
}

static bool ngv_length_fits(size_t l) {
    return l >= 7 && l <= 4095 && l % 3 == 0;
}

size_t its_ngv_length(size_t avail, bool fcs_included, bool *alternate) {
    size_t primary = fcs_included ? avail : avail + 4;
    size_t other = fcs_included ? avail + 4 : avail;

    if (alternate != NULL)
        *alternate = false;
    if (avail < 7)
        return 0;
    if (ngv_length_fits(primary))
        return primary;
    if (ngv_length_fits(other)) {
        if (alternate != NULL)
            *alternate = true;
        return other;
    }
    return 0;
}

const char *its_ngv_ltf_name(uint8_t ltf) {
    switch (ltf) {
        case ITS_NGV_LTF_2X:        return "2x";
        case ITS_NGV_LTF_1X:        return "1x";
        case ITS_NGV_LTF_2X_REP:    return "2x-rep";
    }
    return NULL;
}
