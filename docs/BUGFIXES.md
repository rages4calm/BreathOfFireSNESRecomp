# Bug fixes and game-data options

Every change on this page is a separate switch. All of them start **off**, so the game plays exactly as the
original until you turn one on. Each has a row in the Companion launcher and in the in-game settings menu, and
takes effect at once. None of them changes the save format: saves move freely between the original setting and
the changed one.

Addresses are SNES `bank:address` in the USA ROM (1.0). The code is in `src/bof_gamedata.c`; each hook checks
the exact ROM bytes it was written against when the game is generated (`expect_bytes` in `recomp/*.cfg`).

## Fixes

### High ATK damage wraps around (`fix_damage_overflow.txt`, "FIX: HIGH ATK DAMAGE")

**The bug.** A physical hit first multiplies the attacker's ATK by 100 (`$84:DCA2`). The product is 32 bits
wide, but the next step stores the target's DEF over its upper half (`$84:DCBA`) and divides only the lower 16
bits (`$84:DE78`). Anything above 65,535 is lost, so an ATK of 656 or more wraps around: 700 ATK hits as if it
were 44.

**Can it happen?** The stat calculation caps ATK at 511, and ATK-Up adds 20 or 50 once per battle
(`$84:D0CF`, `$84:D0D6`), which tops out at 561: not enough on its own. But turning into a zombie during a
battle doubles the current ATK with no cap (`$84:D4D5`; at night a zombie's ATK drops to 5 instead), so any fighter with 328 ATK or more crosses the line,
and their hits suddenly become very weak.

**The fix.** At the divide call (`$84:DCC0`), if ATK × 100 does not fit in 16 bits, the dividend is set to
65,535 instead of the wrapped remainder. The hit is computed as if ATK were 655. Nothing changes below 656 ATK.

**Default:** off (it changes how hard those hits land).

## Balance options (design choices, not repairs)

### Nina's EXP curve (`nina_exp.txt`, "NINA EXP CURVE": Original / Smooth)

**What is odd.** Nina's row of the EXP table (`$8B:C000`, one row of 98 levels per character) climbs only
7,000-12,000 EXP a level from level 22 to 46, then asks for 513,000 more to reach level 47. After that she is
back in step with everyone else. This is how the game shipped, whether or not it was meant.

**Smooth.** Levels up to 21 and from 47 on keep Nina's own values. Levels 22 to 46 follow the average shape of
Ryu, Bo, Ox, Gobi, Karn and Mogu's curves between those two points, worked out from your ROM when the game
starts. She now levels more slowly in mid-game and hits no wall at 46. **The new numbers are our choice; no
original "intended" table exists.**

All seven places that read the table (`$83:998C`, `$83:D1E1`, `$83:D1EE`, `$83:D1FC`, `$83:D20A`,
`$84:DEFA`, `$84:DF02`) answer Nina's entries from the smooth row. Her EXP is never rewritten. A Nina who is
already past a new threshold levels up after her next battle; one who is below it simply waits until she gets
there. Turning the option off again restores the original thresholds.

### Full bag from the start (`full_bag.txt`, "FULL BAG")

The bag holds 48 items until Ox joins, then 64 (`$80:DBD4`, keyed to the event flag set when he joins). With
this on, it holds 64 from the start. The save always stores 64 slots, so a save made with this on and loaded
with it off keeps every item; the original game just will not add to the last 16 slots until Ox joins.

### Sort items (`bag_sort.txt`, "ITEMS: AUTO-SORT", and "SORT ITEMS NOW")

The original has no sort. SORT ITEMS NOW (Esc menu, while walking or with the menu bar open) puts the bag in
the game's own category order (items, weapons, armour, each by index) and merges stacks exactly where the
game's own merge (`$80:DAD8`) would: items below index `$20`, 9 to a stack. Key items and gear move word for
word; the total of every item is checked before the new bag is written, and only the 48 or 64 slots the game
uses are touched. AUTO-SORT does the same whenever the field menu or a shop opens. Off by default; the save
format is unchanged.

## Gameplay switches (design choices, not repairs)

These change how the game plays. The code is in `src/bof_defx.c`. Like everything on this page they start
off, and with them off the game's memory stays byte for byte what the original makes it.

### Shared EXP (`shared_exp.txt`, "SHARED EXP")

**What the original does.** After a battle (`$83:D0C6`) the EXP total is split evenly between every living
member of the party, the reserve included, rounded up (`$94:E902`); members marked as away (`$48` bit `$40`)
stop the count, and members who are out (`$00` = 0) or whose status bars EXP (`$49` bit 7) get nothing. So nobody in the
reserve falls behind in the original either: everyone gets 1/8 of the total in an eight-member party.

**On.** Every member gets the whole total instead of a share, and the split no longer stops at a member marked
as away. Several levels at once are handled by the game's own victory sequence, which levels each member as
long as their EXP allows (`$83:9957`); level 99 and 9,999,999 EXP stay the caps. Members who are out still get
nothing.

### Uncapped damage and ATK/DEF (`uncap.txt`, "UNCAP DAMAGE AND ATK/DEF")

**What the original does.** A hit can do at most 999 damage (`$84:DE66`, and two other damage paths at
`$84:D33F` and `$84:D985`). ATK and DEF are capped at 511 by the stat calculation (`$80:DE74`, `DE98`, `DF19`,
`E024`) and the equipment screen (`$87:F593`, `F5B7`). HP and AP stop at 999.

**On.** Damage can reach 9,999 and ATK and DEF 999. Because ATK × 100 no longer fits the original 16-bit
step (see the overflow fix above), the ATK/DEF ratio (`$84:DCBA`) is worked out in full and then held to the
routine's own 16-bit result, so high ATK keeps counting. The battle message already draws four digits
(`$80:D6F6`); a 4-digit number is moved one tile right so it keeps its space after "Down". HP and AP stay at
999. STR, INT, ACT, FATE and the other base stats are single bytes in the save, so they cannot go past 255
without changing the save format; they are left alone.

### Party rotate (`party_rotate.txt`, "PARTY ROTATE")

On the field, the **Party rotate** button moves the leader to the back of the front row and the next member steps
up; **Party rotate back** turns the other way. The field sprite and its colours follow the new leader, and so does
everything the game reads from the first party slot, as when the order is changed in the menu. It is the same
exchange the game's own party swap makes (`$80:E3CC`: the character's data moves, each slot keeps its place on the
map) and it only works when you could walk: not in a menu, a message, a battle or a cutscene. It also works in mid-step:
each slot goes on walking the way it did, in the new character's pictures (issue 46).

The two buttons are the port's own, never the SNES pad's: R3 and L3 (the stick clicks) on a controller and E and Q
on the keyboard by default. Change them in the launcher (the Controllers page and Keyboard) or in the in-game
controls settings. No game button changes meaning: Start still opens the scroll map on the world map, and L and R
still open their menu pages. (The first version used Start, which clashed with that map.)

The **L and R** choice does it as the Definitive Edition hack and the GBA version do: R rotates forward and L back,
and those two buttons then no longer open their menu pages (the button layout at `$7E:500C`).

### Looked into, nothing to switch

| Request | What the code does |
|---|---|
| Two-hit weapons should always hit twice | No weapon in this version is marked to hit twice. A party attack strikes once (`$83:A874`); the only multi-hit weapons are the boomerangs (`$5D`-`$5F` in the weapon list), which fly through every enemy in turn (`$83:A7EE`-`A836`) and stop when the targets run out. Nothing skips a second hit. |
| The Spirit Ring's AP effect should work in the second slot | No accessory touches AP. Every accessory test reads both slots (`$44` and `$46`), every AP cost path (`$87:CBB5` on the field, `$84:D784` in battle) was checked, and the only gear that gives AP is the LoyalRP and EvilCN weapons (+3 per hit, `$84:DE14`). There is no accessory named Spirit Ring in this version's list. |
| The Wisdom Ring should give its full +30 | See below: it adds 8 INT, in the USA and the Japanese ROM alike. Nothing truncates a 30. |

## Checked, not changed

| Report | What the code does |
|---|---|
| Dragon weapons do no extra damage to dragons | The ×1.5 "slayer" bonus (`$84:DE9A`) compares weapon bits with a table of ten enemy types. There is no dragon type: the DragonSD's bits hit spirits and undead, plus the last two bosses (whose entries match any weapon with bonus bits). Works as coded. |
| The Wisdom Ring should add 30 | It adds 8 INT (`$80:DF77`), the same as the Magic Ring. Nothing in the ROM says 30. |
| FirDgn is a holy dragon | Its record does carry a holy bit next to fire, like the other top-tier forms, but we found no code that reads that byte of any dragon record (every other field has readers), so it appears to have no effect either way. Nothing to fix. |
| Bag of 48 until Ox joins | Deliberate; offered above as "Full bag from the start". |
| ATK-Up can overflow | It cannot on its own (511 + 50 at most); see the damage fix above for the case that does. |
| Storage keeps 127 items but fills only 126 | True: the keeper's empty-slot search (`$87:F24F`) stops one short, so slot 127 is only used when an item there is stacked onto. Not switched yet, because it has not been tested at a storage keeper. |

Accessory effects named in later releases of the game (halved AP cost, status protection) are not covered:
those items have not yet been matched to this version's item list, so nothing about them is changed.
