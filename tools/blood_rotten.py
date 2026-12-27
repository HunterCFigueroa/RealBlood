# Makes the draugr's rotten blood (dark brown, nearly black, dull) versions of Real Blood's world art and drop
# model, and adds their texture sets 81C..820 to Real Blood.esp (stain 0-2, pool, wall run).
# Run after blood_kinds.py (it needs Runs/wallrun.dds). Without this the plugin draws draugr's floor and wall
# blood with the oil textures, and their drops (bDropModels=1 only) with the oil drop's model.
# usage: python -I blood_rotten.py <Real Blood mod folder> <output folder>
# (output may be the mod folder itself: the esp is then rewritten in place, so keep a copy)
import os, struct, sys
src, out = sys.argv[1], sys.argv[2]
T = 'textures/RealBlood/'
# colour of a texel whose red blood brightness is 1: dark brown, little red left in it
ROTTEN = (0.58, 0.42, 0.20)

def rd(p): return open(os.path.join(src, p), 'rb').read()
def wr(p, b):
    q = os.path.join(out, p); os.makedirs(os.path.dirname(q), exist_ok=True); open(q, 'wb').write(b); print(p, len(b))
def parts(d):
    assert d[:4] == b'DDS '
    h, w = struct.unpack_from('<II', d, 12); m = max(1, struct.unpack_from('<I', d, 28)[0]); o = 128
    if d[84:88] == b'DX10':
        f, = struct.unpack_from('<I', d, 128); assert f in (28, 29, 87, 91), f; bgra = f in (87, 91); o = 148
    else:
        assert struct.unpack_from('<I', d, 88)[0] == 32; bgra = struct.unpack_from('<I', d, 92)[0] == 0xFF0000
    return w, h, m, o, bgra
def recolour(d, c):
    w, h, m, o, bgra = parts(d); b = bytearray(d)
    for i in range(o, len(b) - 3, 4):
        l = max(b[i], b[i + 1], b[i + 2])
        r, g, bl = (min(255, int(l * k + 0.5)) for k in c)
        b[i], b[i + 1], b[i + 2] = (bl, g, r) if bgra else (r, g, bl)
    return bytes(b)

for i in range(3): wr(T + f'Stains/stain{i}_rotten.dds', recolour(rd(T + f'Stains/stain{i}.dds'), ROTTEN))
wr(T + 'Pools/pool_rotten.dds', recolour(rd(T + 'Pools/pool.dds'), ROTTEN))
wr(T + 'Runs/wallrun_rotten.dds', recolour(rd(T + 'Runs/wallrun.dds'), ROTTEN))
# drop: a grey texture of its own (the plugin sets the colour), so its material is never shared with another kind's
nif = rd('meshes/RealBlood/drop.nif'); name = b'textures\\RealBlood\\Drop\\drop.dds'; assert nif.count(name) == 1
wr(T + 'Drop/dro3.dds', recolour(rd(T + 'Drop/drop.dds'), (1, 1, 1)))
wr('meshes/RealBlood/drop3.nif', nif.replace(name, name.replace(b'drop.dds', b'dro3.dds')))

# the plugin: texture sets 81C..820
esp = bytearray(rd('Real Blood.esp')); o = 24 + struct.unpack_from('<I', esp, 4)[0]
assert esp[o:o + 4] == b'GRUP' and esp[o + 8:o + 12] == b'TXST'
gs, = struct.unpack_from('<I', esp, o + 4); recs = {}; p = o + 24
while p < o + gs:
    s, = struct.unpack_from('<I', esp, p + 4); f, = struct.unpack_from('<I', esp, p + 12); recs[f & 0xFFFFFF] = bytes(esp[p:p + 24 + s]); p += 24 + s
assert 0x81B in recs, 'run blood_kinds.py first'
if 0x81C in recs:
    print('texture sets 81C.. already in the plugin: not changed'); sys.exit(0)
assert not any(0x81C <= f <= 0x820 for f in recs)
def sub(k, v): return k + struct.pack('<H', len(v)) + v
def clone(base, fid, edid, tx0, tx1):
    r = recs[base]; q = 24; body = b''
    while q < len(r):
        k = r[q:q + 4]; n, = struct.unpack_from('<H', r, q + 4); v = r[q + 6:q + 6 + n]; q += 6 + n
        if k == b'EDID': v = edid.encode() + b'\0'
        if k == b'TX00': v = tx0.encode() + b'\0'
        if k == b'TX01': v = tx1.encode() + b'\0'
        body += sub(k, v)
    return b'TXST' + struct.pack('<III', len(body), struct.unpack_from('<I', r, 8)[0], (struct.unpack_from('<I', r, 12)[0] & 0xFF000000) | fid) + r[16:24] + body
# the oil sets (815..818, 81B) already carry the right decal settings: copy those, new pictures
new = []
for i in range(3): new.append(clone(0x815 + i, 0x81C + i, f'RB_Stain{i}_Rotten_TS', f'RealBlood\\Stains\\stain{i}_rotten.dds', f'RealBlood\\Stains\\stain{i}_n.dds'))
new.append(clone(0x818, 0x81F, 'RB_BloodPool_Rotten_TS', 'RealBlood\\Pools\\pool_rotten.dds', 'RealBlood\\Pools\\pool_n.dds'))
new.append(clone(0x81B, 0x820, 'RB_WallRun_Rotten_TS', 'RealBlood\\Runs\\wallrun_rotten.dds', 'RealBlood\\Runs\\run_n.dds'))
add = b''.join(new); esp[o + gs:o + gs] = add; struct.pack_into('<I', esp, o + 4, gs + len(add))
assert esp[24:28] == b'HEDR'; n, nxt = struct.unpack_from('<II', esp, 34)
struct.pack_into('<II', esp, 34, n + len(new), max(nxt, 0x821))
wr('Real Blood.esp', bytes(esp)); print('records', n, '->', n + len(new))
