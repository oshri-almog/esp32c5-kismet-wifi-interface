# SPDX-License-Identifier: MIT
"""Minimal Word-97 .doc text extractor (CFB + piece table), enough for the 802.11 annex doc."""
import struct, sys

def cfb_streams(data):
    hdr = data[:512]
    assert hdr[:8] == bytes.fromhex('d0cf11e0a1b11ae1')
    sec_shift = struct.unpack_from('<H', hdr, 30)[0]
    mini_shift = struct.unpack_from('<H', hdr, 32)[0]
    ss = 1 << sec_shift; ms = 1 << mini_shift
    n_fat = struct.unpack_from('<I', hdr, 44)[0]
    dir_start = struct.unpack_from('<I', hdr, 48)[0]
    mini_cutoff = struct.unpack_from('<I', hdr, 56)[0]
    minifat_start = struct.unpack_from('<I', hdr, 60)[0]
    difat_start = struct.unpack_from('<I', hdr, 68)[0]
    n_difat = struct.unpack_from('<I', hdr, 72)[0]
    difat = list(struct.unpack_from('<109I', hdr, 76))
    s = difat_start
    for _ in range(n_difat):
        off = 512 + s * ss
        vals = struct.unpack_from('<%dI' % (ss // 4), data, off)
        difat += vals[:-1]; s = vals[-1]
    difat = [x for x in difat if x < 0xFFFFFFFA][:n_fat]
    fat = []
    for sec in difat:
        fat += struct.unpack_from('<%dI' % (ss // 4), data, 512 + sec * ss)
    def chain(start):
        out = []; s = start
        while s < 0xFFFFFFFA:
            out.append(s); s = fat[s]
        return out
    def read(start, size=None):
        b = b''.join(data[512 + s * ss: 512 + (s + 1) * ss] for s in chain(start))
        return b if size is None else b[:size]
    d = read(dir_start)
    entries = []
    for i in range(len(d) // 128):
        e = d[i * 128:(i + 1) * 128]
        nl = struct.unpack_from('<H', e, 64)[0]
        name = e[:max(nl - 2, 0)].decode('utf-16-le', 'replace')
        typ = e[66]; start = struct.unpack_from('<I', e, 116)[0]; size = struct.unpack_from('<I', e, 120)[0]
        entries.append((name, typ, start, size))
    root = entries[0]
    ministream = read(root[2]) if root[2] < 0xFFFFFFFA else b''
    minifat = []
    if minifat_start < 0xFFFFFFFA:
        mf = read(minifat_start)
        minifat = list(struct.unpack('<%dI' % (len(mf) // 4), mf))
    def read_mini(start, size):
        out = []; s = start
        while s < 0xFFFFFFFA:
            out.append(ministream[s * ms:(s + 1) * ms]); s = minifat[s]
        return b''.join(out)[:size]
    streams = {}
    for name, typ, start, size in entries:
        if typ == 2:
            streams[name] = read_mini(start, size) if size < mini_cutoff else read(start, size)
    return streams

def doc_text(path):
    st = cfb_streams(open(path, 'rb').read())
    wd = st['WordDocument']
    flags = struct.unpack_from('<H', wd, 0x0A)[0]
    table = st['1Table' if flags & 0x0200 else '0Table']
    fcClx = struct.unpack_from('<I', wd, 0x01A2)[0]
    lcbClx = struct.unpack_from('<I', wd, 0x01A6)[0]
    clx = table[fcClx:fcClx + lcbClx]
    i = 0
    while clx[i] == 1:
        cb = struct.unpack_from('<H', clx, i + 1)[0]; i += 3 + cb
    assert clx[i] == 2
    lcb = struct.unpack_from('<I', clx, i + 1)[0]; plc = clx[i + 5:i + 5 + lcb]
    n = (lcb - 4) // 12
    cps = struct.unpack_from('<%dI' % (n + 1), plc, 0)
    out = []
    for k in range(n):
        pcd = plc[4 * (n + 1) + 8 * k: 4 * (n + 1) + 8 * (k + 1)]
        fc = struct.unpack_from('<I', pcd, 2)[0]
        cnt = cps[k + 1] - cps[k]
        if fc & 0x40000000:
            off = (fc & ~0x40000000) // 2
            out.append(wd[off:off + cnt].decode('cp1252', 'replace'))
        else:
            out.append(wd[fc:fc + 2 * cnt].decode('utf-16-le', 'replace'))
    return ''.join(out)

if __name__ == '__main__':
    t = doc_text(sys.argv[1])
    t = t.replace('\r', '\n').replace('\x07', '\t')
    open(sys.argv[2], 'w', encoding='utf-8').write(t)
    print(len(t))
