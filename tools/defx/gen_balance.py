"""gen_balance.py ROM DE_IPS OUT.c : the battle and gear data of Breath of Fire Definitive Edition 4.1, as C tables.

Reads the USA ROM and the player's own Definitive Edition 4.1 IPS (neither is changed or copied) and writes what the
"Definitive balance" switch (src/bof_debalance.c) needs. Nothing is typed in by hand: every value is read from the
patched image, and every place it comes from is checked against the original first (opcode and original operand
for the immediates, the record layout for the tables), so a different patch or ROM stops the script.

  kBofDeOverlay   byte runs written over the loaded cartridge image while the switch is on (originals kept):
                  enemy records $8B:A000 + 31n (+$08..+$1E; +$08 keeps the original type nibble, see below),
                  spell records $8B:900C + 17n (+$08..+$10), the spell lists ($8B:AF80 pointers, lists repacked where
                  the original's lists are), the physical chapter divisors $81:F3B1 (5 bytes), weapon / armour /
                  item records (+$08..+$0F, items +$08..+$0D), dragon and fusion records ($8B:9706 + 15n,
                  $8B:97BD + 15n; +$08..+$0E, not the names) and the field menu's dragon AP column $87:C887.
  kBofDeOps       the Definitive value of each immediate operand the switch sets (snes_mod_operand_set).
  kBofDeEnemyElement / kBofDePartyElement   the element tables the hack adds ($B4:A280, $B4:A680).
  kBofDeShop      shop list bytes that differ ($A7:F964 + 9 * shop + row).
  kBofDeFlea      flea market words that differ ($81:FD04 stage 3, $81:FD20 stage 2, $81:FD3C stage 1).
  kBofDeChest     chests whose item differs, keyed by the record offset the chest hook sees ($8A:A000 + X + 4).
  kBofDeKaiserField / kBofDeKaiserBattle   Ryu's two palettes the hack recolours for its Kaiser form (gold hair):
                  the field one ($8F:8000 + the word at $81:F416, read at $84:EAD5) and the battle one ($8F:DE00 +
                  id * 32, $83:B478). In the original both are the grey "zombie" status palettes; the "Continue after
                  the ending" switch (src/bof_definitive.c) uses them for Ryu without the status.

Enemy +$08: the hack makes the enemy's id its element row and stops using the type (low nibble); the original's
armour guard ($90:FD5E) still reads the type, so the type nibble is kept and only the flags nibble is taken.
Spell lists: Gobi's (his fish forms cast as spells) keeps the original "none" entry, because the original already has a
command for those forms; Ryu (field only), Bo, Nina, Ox, Mogu and Deis get the hack's lists.

  kBofDeLevels    "Definitive levels": the EXP table and the growth per level ($8B:C000-$CA9F) and the join records
                  ($81:9608 + 48n, not the names). The hack joins members with 0 EXP and lets its EXP pool fill it in;
                  here a member joins with the EXP their level needs on the hack's table.
  kBofDeField     "Definitive field changes": Prima's torch objects and the desert's bad tiles."""
import sys

rom = bytearray(open(sys.argv[1], 'rb').read()); van = bytes(rom)
p = open(sys.argv[2], 'rb').read(); assert p[:5] == b'PATCH'; i = 5
while p[i:i + 3] != b'EOF':
    o = int.from_bytes(p[i:i + 3], 'big'); n = int.from_bytes(p[i + 3:i + 5], 'big'); i += 5
    if n == 0: data = bytes([p[i + 2]]) * int.from_bytes(p[i:i + 2], 'big'); i += 3
    else: data = p[i:i + n]; i += n
    if o + len(data) > len(rom): rom.extend(b'\0' * (o + len(data) - len(rom)))
    rom[o:o + len(data)] = data
de = bytes(rom)
off = lambda a: ((a >> 16) & 0x7F) * 0x8000 + (a & 0x7FFF)
def rd(img, a, n=1): return img[off(a):off(a) + n]
def w16(img, a): return img[off(a)] | img[off(a) + 1] << 8

overlay = {}                                   # pc24 -> byte, merged into runs below
def put(a, b):
    if van[off(a)] != b: overlay[a] = b

# ---- enemy records: +$08..+$1E (names are the names switch's) -------------------------------------------------
for e in range(128):
    a = 0x8BA000 + 31 * e
    for k in range(8, 31):
        v, d = van[off(a + k)], de[off(a + k)]
        if k == 8: d = (d & 0xF0) | (v & 0x0F)
        put(a + k, d)

# ---- spell records +$08..+$10 -----------------------------------------------------------------------------------
for s in range(0x50):
    a = 0x8B900C + 17 * s
    for k in range(8, 17): put(a + k, de[off(a + k)])
# Three of Ryu's field spells: the original's names for these slots are "MP MAX", "Bomb" and "Cura3".
for s, name in ((0x33, 'Purify'), (0x4F, 'Smoke'), (0x09, 'Vitalize')):
    enc = bytes((0xC1 + ord(c) - 65) if c.isupper() else (0x81 + ord(c) - 97) for c in name).ljust(8, b'\0')
    for k in range(8): put(0x8B900C + 17 * s + k, enc[k])

# ---- spell lists: the hack's lists, in the original layout ------------------------------------------------------
# Readers ($83:F2F8): X = low byte of the word at $8B:AF80 + 2*id, minus $80; count at $8B:AF7F + X, list after it.
# The original's lists sit at $8B:AF96..$AFD8; $AFD9 is the "none" count ($FF) the empty ids point past.
NONE = 0xAFDA
assert w16(van, 0x8BAF80) == NONE and van[off(0x8BAFD9)] == 0xFF
lists = {}
for c in range(8):
    x = de[off(0xAF9EF0 + 2 * c)]                  # the hack's readers: X = low byte of $AF:9EF0[c]
    n = de[off(0xAF9EFF + x)]
    lists[c] = list(de[off(0xAF9F00 + x):off(0xAF9F00 + x) + n])
cur = 0xAF96
for c in range(8):
    if c == 4 or not lists[c]: ptr = NONE                         # Gobi, Karn: the original "none"
    else:
        put(0x8B0000 | cur, len(lists[c]))
        for k, s in enumerate(lists[c]): put(0x8B0000 | (cur + 1 + k), s)
        ptr = cur + 1
        cur += 1 + len(lists[c])
    put(0x8BAF80 + 2 * c, ptr & 0xFF); put(0x8BAF81 + 2 * c, ptr >> 8)
assert cur <= 0xAFD9, "spell lists do not fit the original's space"

# ---- physical chapter divisors $81:F3B1 (the fusion multipliers after them stay with the fusion order) -----------
for k in range(5): put(0x81F3B1 + k, de[off(0x81F3B1 + k)])

# ---- gear: weapons $A7:E200 + 16n, armour $A7:E800 + 16n, items $A7:F200 + 14n ---------------------------------
for base, stride, cnt, hi in ((0xA7E200, 16, 96, 16), (0xA7E800, 16, 160, 16), (0xA7F200, 14, 128, 14)):
    for n in range(cnt):
        a = base + stride * n
        for k in range(8, hi): put(a + k, de[off(a + k)])

# ---- dragon forms ($8B:9706 + 15n, n < 9) and Karn's fusions ($8B:97BD + 15n, n < 4): the bytes after the name ---
for base, cnt in ((0x8B9706, 9), (0x8B97BD, 4)):
    for n in range(cnt):
        a = base + 15 * n
        for k in range(8, 15): put(a + k, de[off(a + k)])
# the field magic menu's dragon AP column (9 bytes, read with LDA $C887,X)
assert rd(van, 0x87C887, 9) == bytes([7, 10, 12, 20, 27, 30, 40, 50, 60])
for k in range(9): put(0x87C887 + k, de[off(0x87C887 + k)])

def as_runs(bytes_at):
    out = []
    for a in sorted(bytes_at):
        if out and out[-1][0] + len(out[-1][1]) == a and len(out[-1][1]) < 16: out[-1][1].append(bytes_at[a])
        else: out.append([a, [bytes_at[a]]])
    return out
runs = as_runs(overlay)

# ---- levels: EXP table, growth, join records --------------------------------------------------------------------
levels = {}
for a in range(0x8BC000, 0x8BCAA0):
    if van[off(a)] != de[off(a)]: levels[a] = de[off(a)]
assert van[off(0x8BCAA0)] == de[off(0x8BCAA0)]
for n in range(13):
    a = 0x819608 + 48 * n
    lv = de[off(a + 0x0A)]
    who = {11: 2, 12: 7}.get(n, n)                # 11 and 12 are Nina and Deis at Lv 99
    for k in range(8, 48):
        d = de[off(a + k)]
        if k in (0x14, 0x15, 0x16):               # EXP: what this level needs, on the hack's table
            need = int.from_bytes(rd(de, 0x8BC000 + who * 0x126 + 3 * (lv - 2), 3), 'little') if who < 8 and lv > 1 else 0
            d = need >> 8 * (k - 0x14) & 0xFF
        if van[off(a + k)] != d: levels[a + k] = d
level_runs = as_runs(levels)

# ---- field: Prima's torches, the desert's tile attributes -------------------------------------------------------
field = {}
for lo, hi in ((0x8AB343, 0x8AB348), (0x8ABF1C, 0x8ABF1D), (0xACCE82, 0xACCE87), (0xACCED3, 0xACCEE0)):
    assert rd(van, lo - 1) == rd(de, lo - 1) and rd(van, hi) == rd(de, hi)
    for a in range(lo, hi):
        if van[off(a)] != de[off(a)]: field[a] = de[off(a)]
field_runs = as_runs(field)

# ---- immediate operands -----------------------------------------------------------------------------------------
# (pc, opcode, width, what): the original's opcode is checked, and the hack's byte(s) at the same place are taken.
OPS = [
    (0x84DCAC, 0xA9, 1, 'physical damage: ATK x 100 -> x 65'),
    (0x84D0C5, 0x69, 1, 'Exalt: FATE +20 -> +200'),
    (0x84D13B, 0xA2, 2, 'Kyrie (ZomX): power 200 -> 300'),
    (0x84D437, 0xA9, 2, 'AP drain: a result of 30 or more becomes this'),
    (0x84D53F, 0xA2, 2, 'Combust / Firewind power'),
    (0x84D5A5, 0xC9, 1, 'status spell hit: rand & 15 below this'),
    (0x84D5CE, 0xC9, 1, 'status spell hit on a resistant target'),
    (0x84D4F1, 0xA2, 2, 'breath power: Ice1'), (0x84D4F6, 0xA2, 2, 'Fire1'), (0x84D4FB, 0xA2, 2, 'Bolt1'),
    (0x84D500, 0xA2, 2, 'Ice4'), (0x84D505, 0xA2, 2, 'Fire5'), (0x84D50A, 0xA2, 2, 'Bolt4'),
    (0x84D50F, 0xA2, 2, 'Meteor'),
    (0x80DF72, 0xA9, 1, 'Wisdom ring (MagicRG): INT +8 -> +30'), (0x80DF7A, 0xA9, 1, 'Wisdom ring (SmartRG)'),
    (0x80E0BD, 0xC9, 1, 'field spell list: Bo skips the level test -> nobody'), (0x80E0C1, 0xC9, 1, 'Ox'),
    (0x83CAA9, 0xC9, 1, 'battle spell list: Bo'), (0x83CAAD, 0xC9, 1, 'Ox'),
    (0x87CBA0, 0xC9, 1, 'field magic menu: Bo'), (0x87CBA4, 0xC9, 1, 'Ox'),
    (0x83D04F, 0xE0, 2, 'battle EXP total cap 9,999'), (0x83D054, 0xA2, 2, 'battle EXP total cap value'),
    (0x80DF19, 0xC9, 2, 'DEF cap 511 (compare)'), (0x80DF1E, 0xA9, 2, 'DEF cap 511 (value)'),
]
ops = []
for pc, opc, wd, what in OPS:
    assert van[off(pc)] == opc and de[off(pc)] == opc, '$%06X is not the expected instruction' % pc
    v = int.from_bytes(van[off(pc) + 1:off(pc) + 1 + wd], 'little')
    d = int.from_bytes(de[off(pc) + 1:off(pc) + 1 + wd], 'little')
    assert v != d, '$%06X: the hack does not change it' % pc
    ops.append((pc, d, v, what))
# The Slab (item effect $0B): the hack re-points its table entry ($84:CC9B) from the 60 HP heal to the 100 HP one.
assert w16(van, 0x84CC9B) == 0xCD4E and w16(de, 0x84CC9B) == 0xCF35 and rd(van, 0x84CD4E, 3) == b'\xA2\x3C\0' and rd(de, 0x84CF35, 3) == b'\xA2\x64\0'
ops.append((0x84CD4E, 0x64, 0x3C, 'Slab: heals 60 -> 100'))

# ---- element tables ($B4:A280 enemies by id, $B4:A680 party rows) -----------------------------------------------
enemy_el = [list(rd(de, 0xB4A280 + 8 * e, 8)) for e in range(128)]
party_el = [list(rd(de, 0xB4A680 + 8 * r, 8)) for r in range(24)]

# ---- shops, flea market, chests ---------------------------------------------------------------------------------
shops = [(k, de[off(0xA7F964 + k)]) for k in range(36 * 9) if k % 9 != 8 and van[off(0xA7F964 + k)] != de[off(0xA7F964 + k)]]
flea = [(0xFD04 + k, w16(de, 0x81FD04 + k)) for k in range(0, 3 * 28, 2) if w16(van, 0x81FD04 + k) != w16(de, 0x81FD04 + k)]
chests, seen = [], set()
for m in range(0x1F0):
    pt = w16(van, 0x8AA000 + 2 * m)
    if not pt or pt in seen: continue
    seen.add(pt)
    q = 0xA000 + pt + 1
    for e in range(8):
        x = w16(van, 0x8A0000 | q)
        if w16(van, 0x8A0000 | (q + 4)) != w16(de, 0x8A0000 | (q + 4)):
            chests.append((q - 0xA000, w16(de, 0x8A0000 | (q + 4)), w16(van, 0x8A0000 | (q + 4)), m))
        q += 6
        if x & 1: break

# ---- Kaiser palettes (Ryu, id 0): the code that picks them is the original's, only the colours change ---------------
assert rd(van, 0x84EAD5, 3) == bytes.fromhex('BD16F4') and rd(van, 0x83B478, 3) == bytes.fromhex('69005E')
assert rd(de, 0x84EAD5, 3) == rd(van, 0x84EAD5, 3) and rd(de, 0x83B478, 3) == rd(van, 0x83B478, 3)
assert w16(van, 0x81F416) == w16(de, 0x81F416) == 0x5B40
kaiser = [rd(de, 0x8F8000 + 0x5B40, 32), rd(de, 0x8FDE00, 32)]
assert all(k != rd(van, a, 32) for k, a in zip(kaiser, (0x8F8000 + 0x5B40, 0x8FDE00))), 'the hack does not recolour them'

with open(sys.argv[3], 'w', newline='\n') as f:
    W = f.write
    W('/* Generated by tools/defx/gen_balance.py from the Definitive Edition 4.1 patch. Do not edit. */\n')
    W('#include "bof_debalance_data.h"\n\nconst BofDeBytes kBofDeOverlay[] = {\n')
    def table(rr):
        for a, b in rr: W('    { 0x%06X, %d, { %s } },\n' % (a, len(b), ', '.join('0x%02X' % x for x in b)))
    table(runs)
    W('};\nconst int kBofDeOverlayCount = %d;\n\nconst BofDeOp kBofDeOps[] = {\n' % len(runs))
    for pc, d, v, what in ops: W('    { 0x%06X, 0x%04X },   /* %s (was 0x%X) */\n' % (pc, d, what, v))
    W('};\nconst int kBofDeOpCount = %d;\n\n' % len(ops))
    W('/* Row = enemy id; column = the lowest set bit of the element byte (0 earth, 1 wind, 2 dragon, 3 slayer, 4 thunder,\n'
      ' * 5 ice, 6 fire, 7 holy). Code: $80 null, $40 absorb flag, low 5 bits 1 x1.5, 2 x2, 3 x3, 4 x0.75, 5 x0.5, 6 x0.25;\n'
      ' * $20 in column 7 = undead. */\nconst uint8_t kBofDeEnemyElement[128][8] = {\n')
    for e, r in enumerate(enemy_el): W('    { %s },  /* %02X */\n' % (', '.join('0x%02X' % x for x in r), e))
    W('};\n/* Rows 0-7 = character id; 11 + form = Ryu as a dragon; 20 + form = Karn fused. */\n'
      'const uint8_t kBofDePartyElement[24][8] = {\n')
    for r, row in enumerate(party_el): W('    { %s },  /* %d */\n' % (', '.join('0x%02X' % x for x in row), r))
    W('};\n\nconst BofDeShopRow kBofDeShop[] = {\n')
    for k, b in shops: W('    { %d, 0x%02X },   /* shop %d row %d */\n' % (k, b, k // 9, k % 9))
    W('};\nconst int kBofDeShopCount = %d;\n\nconst BofDeWord kBofDeFlea[] = {\n' % len(shops))
    for a, w in flea: W('    { 0x%04X, 0x%04X },\n' % (a, w))
    W('};\nconst int kBofDeFleaCount = %d;\n\nconst BofDeWord kBofDeChest[] = {\n' % len(flea))
    for x, w, v, m in chests: W('    { 0x%04X, 0x%04X },   /* map %03X (was %04X) */\n' % (x, w, m, v))
    W('};\nconst int kBofDeChestCount = %d;\n' % len(chests))
    W('\n/* Ryu as Kaiser: field palette ($8F:DB40 in the hack) and battle palette ($8F:DE00), 16 colours each. */\n')
    for name, k in zip(('kBofDeKaiserField', 'kBofDeKaiserBattle'), kaiser):
        W('const uint8_t %s[32] = { %s };\n' % (name, ', '.join('0x%02X' % x for x in k)))
    for name, rr in (('kBofDeLevels', level_runs), ('kBofDeField', field_runs)):
        W('\nconst BofDeBytes %s[] = {\n' % name); table(rr)
        W('};\nconst int %sCount = %d;\n' % (name, len(rr)))
print(len(levels), 'level bytes;', len(field), 'field bytes;', len(overlay), 'bytes in', len(runs), 'runs;', len(ops), 'operands;', len(shops), 'shop rows;', len(flea), 'flea words;', len(chests), 'chests')
