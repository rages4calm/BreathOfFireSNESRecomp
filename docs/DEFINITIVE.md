# Definitive Edition switches

The Breath of Fire Definitive Edition fan hack (version 4.1) changed some of the game's rules. This port
reimplements those rules on the original game as separate switches. Two things are the hack authors' own work, its
rewritten script and its art: they are optional too, and are read from your own copy of the hack's `.ips`. Nothing of
either ships with this project. Everything else works without the patch.

**The quick way:** in the Companion open **Definitive Edition** and press **Set up Definitive Edition**. It asks for your
4.1 `.ips` file once, then turns on every part below. **Only the gameplay, keep the original story** does the same
without the story and needs no file. **Back to the original game** turns it all off. What gets in the way of what is in
[COMPATIBILITY.md](COMPATIBILITY.md).

- Every switch starts **off**. With all of them off, the game plays exactly as the original.
- None of them changes the story text. The rewritten script is a **Language** choice (below); with it off, dialogue,
  place names and character names stay as they are. Item, gear and
  enemy names have their own switch (`de_names.txt`, see the launcher).
  With that switch on, the item names the story text spells out also change (the GnPwdr, the WtrJr, the Remedy,
  the B.Rang, Wisdon's Statue, the thief's Book, the Fruit); only the name changes, and a line that no longer
  fits is wrapped. Three lines have no room to wrap and keep the old name: "the WtrJr. It will hold", "trade?
  GnPwdr for G.Bar?" and "recorded in this Book."
- None of them changes the save format. Saves move freely between on and off.
- Each switch has a row in the Companion launcher (page **Definitive Edition**) and in the in-game settings menu (Esc), and
  takes effect at once.

Item, gear and enemy names, the balance gear records and the fusion order are data in the cartridge image. They
are changed through the engine's guarded image edit (`src/bof_romedit.c`), one edit for all three, so the engine
knows the image differs from the generated code. Since snesrecomp `52ebe0c3` an edit that changes only data keeps
every compiled body native: with all of these switches on, the boot report says `excluded=0` (before, 526 of
11,260 bodies fell back to the interpreter). With all of them off again the image is byte for byte the original
(the same fingerprint).

Addresses are SNES `bank:address` in the USA ROM (1.0). The code is in `src/bof_definitive.c`,
`src/bof_defx.c` and `src/bof_debalance.c`. Each hook checks the exact ROM bytes it was written against when the game is generated
(`expect_bytes` in `recomp/*.cfg`).

## The rewritten script (Language: "English, Definitive Edition script")

The hack replaces the game's English text with a new script (from the *War of the Goddess* hack). To play with it:
press **Set up Definitive Edition** as above, or add the hack's version 4.1 `.ips` on the **Language** page and turn on
**Rewritten story** (the same as the language **English, Definitive Edition script**). Turn it off to go back.

- It brings all the messages, menus, spell, place and character names, and the letters and icons the script uses.
  Item, gear and enemy names follow it too.
- It uses the normal English saves. A game can be played with either script. Ryu keeps the name you gave him; a member
  who already joined keeps the name from the script that was running when they joined.
- RetroAchievements are off while it runs, because the achievements are made for the original text.
- The credits and the title screen stay the original's.
- How it works is in [LANGUAGES.md](LANGUAGES.md#the-definitive-edition-script).

## Definitive art (`de_art.txt`, "DEFINITIVE ART")

On shows the hack's character portraits (Karn's is redrawn, the others are close to the original), its sprite
touch-ups and its colours, such as the brighter blue menu windows. They are read from your own version 4.1
`.ips` in the `languages` folder (the same file as the script). Without the file the original art stays, and the
in-game row says "NO .IPS FOUND". With the French or Italian translation the portraits stay the original's, because
those translations use the same extra memory.

## Definitive levels (`de_levels.txt`, "DEFINITIVE LEVELS")

- **EXP.** The hack's EXP table (`$8B:C000`). The first levels cost about the same; high levels come much sooner (Ryu
  reaches level 30 with 66,077 EXP instead of 218,000).
- **Growth.** What each level adds to a member's stats (`$8B:C930`).
- **Join levels.** Members who join later start higher (Bo at 12 instead of 8, Ox at 21 instead of 16, Mogu at 49 instead of
  22), with the hack's HP and stats (`$81:9608`). The hack joins them with 0 EXP and lets its shared pool lift them.
  Here they get the EXP their level needs, so the switch also works without the pool.
- Levels and stats you already have stay. **Nina EXP curve** has no effect while this is on.
- Goes well with **Shared EXP: Definitive pool**, which is how the hack uses it.

## Definitive field changes (`de_field.txt`, "DEFINITIVE FIELD CHANGES")

On changes eight small things in the field.

- **Warp to Prima.** The Warp list shows the towns you have visited. Each town sets a flag when you enter it
  (`$80:D450`, list `$81:90B9`). The list's sixteenth entry is Romero House Basement, which sets a flag that no
  menu shows.
  - With the switch on, entering Prima sets that flag instead.
  - The Warp menu gets a sixth row with Prima in it (`$87:CE3B`, `$87:C7F3`).
  - Picking Prima takes you to Prima's Dragon Shrine.
  - The field guide's list of places includes Prima too.
  - **Old saves:** a save that has already visited Romero House Basement has the flag set, so Prima shows in the
    list at once. This is accepted, and the help text says so.
- **Warp underwater.** The spell normally works only on the world map (`$87:C9D2`). With the switch on, it also
  works on the Ocean Floor.
- **Woods.** Karn leading the party can normally walk through woods only as Shin (`$8F:EB14`). With the switch on,
  any fusion that has Bo in it can: Shin, Doof and Puka.
  - The hack's readme says the same, but its code also lets Debo through. Debo is Gobi and Ox, with no Bo, so
    that part is treated as a bug and left out.
- **Underwater ripple.** Prima and the Ocean Floor ripple like water (`$8B:F96A`). With the switch on, Arad and
  Prima's buildings ripple too.
- **Camlon exit.** Ten pieces of rubble (object type `$59`, records `$8A:B20E`-`$8A:B23B`) block the middle of
  Camlon castle's ground floor until the story clears them.
  - With the switch on, the first event flag set after a certain moment also sets object flag `$59`, which
    clears the rubble. That moment is when exactly Sara's stone scene, the frog's defeat and the intro chest are
    done (byte `$5484` = `$92`). After the frog you can then walk straight out.
- **Scande shortcut.** After Nina rejoins as an adult (flag `$1D`), the D.Heart and B.Parts normally need a trip
  back to Scande. With the switch on, a check runs whenever an event flag is set (`$80:CE25`): if the G.Bar has
  been traded for the Icicle and nothing after it is done, it also marks the broken elevator as examined and Jade
  as asked. You can then get both parts without going back.

- **Prima's torches** are gone (object records `$8A:B343`, `$8A:B347`, `$8A:BF1C`).
- **Desert tiles.** Wrong tile attributes in the desert are corrected (`$AC:CE82`-`$AC:CEDF`).

## Karn fusion order (`de_fusion.txt`, "KARN FUSION ORDER")

**Definitive** swaps Karn's first two fusions. The first one he learns is Debo (Karn, Ox and Gobi), and the
second is Shin (Karn, Bo and Gobi). Each fusion keeps its own name, looks, members and abilities, in the field
and in battle.

The fusion number in `$7E:5030` stays the same. Everything that looks a fusion up by that number switches
together:
- the names (`$8B:97BD`, `$8B:97CC`);
- the members each fusion takes in battle (`$81:EFF6`);
- the battle tables `$81:F05B`, `$81:F063` (sprite), `$81:F0CE`, `$81:F0D5` and `$81:F0F7`;
- the field palettes (`$81:F40E`) and sprite sets (`$81:F43F`);
- the event scripts' fusion masks (`$81:F821`), which the hack forgot;
- Shin's and Debo's field actions (`$87:8C38`, `$87:A630`, `$84:FF79`; the hack missed the last one);
- `$87:CA79`;
- which followers hide (`$8A:E262`, `$8A:E272`);
- which members the field check needs (`$8A:E2B0`);
- the woods test;
- the fused attacker's damage multipliers (`$81:F3B6`, read at `$84:DDF8`): Shin keeps x1.7 (`$01B4`) and Debo
  x2 (`$0200`) under either order;
- with the Definitive balance on, the element row a fused Karn uses (`$84:D2C1`).

The AP costs and the levels at which fusions are learned stay with the order.

The hack also moves the fused party's battle positions (`$81:F083`-`$81:F091`). Those are new numbers, not a
swap, so they are left as they are.

Change this setting while Karn is not fused.

## Continue after the ending (`de_ngplus.txt`, "CONTINUE AFTER THE ENDING")

<p align="center">
  <img src="images/kaiser-drogen.png" alt="Kaiser Ryu with gold hair in Drogen after the ending" width="49%">
  <img src="images/battle-kaiser-damage.png" alt="Kaiser Ryu, gold-haired, hits a D-Flea for 1302 damage" width="49%">
</p>

A New Game+ of sorts: the game goes on after the credits, with Ryu in his Kaiser form (gold hair in the field and in
battle). The battle shot has the stat and damage uncap on, and Ryu's ATK raised for the picture.

The ending's last step (`$85:FD94`, cutscene `$1C` state `$0E`) normally goes to the title screen. With the switch
on, it puts you in Drogen instead (map `$01`, `$0E88`,`$C4BC`) with your party, levels, items and gold. You can
walk, fight and save as usual. Nothing is saved for you.

As in the hack, the switch also:
- sets the event flags `$40`-`$47` to `$7B`;
- sets flags `$C6`, `$C9` and `$CA`;
- brings back every member who was away from the party.

It differs from the hack in three ways:
- The hack *toggles* flags `$C6`, `$C9` and `$CA`. Here they are set.
- The hack's cleanup loop runs one party block past the end of the party. Here it covers the party only. It also
  clears the leader's scene offset (`+$83`), which the ending leaves set; otherwise the leader cannot move.
- **Kaiser** (see below) is kept in its own byte instead of the hack's status bit, so none of that status's side
  effects come with it.

**Kaiser.** The hack's ending sets `$1049` bit 6, Ryu's status bit 6 (the original's "zombie"), and the hack turns
that status into Ryu's Kaiser form. It is not a new dragon or a new sprite: "Kaiser" and "Infinity" are only the
hack's names for the Rudra and Agni dragons. What the hack changes for Ryu with the bit set:
- **Stats.** The zombie step of the stat recalculation (`$80:DFF6`) becomes INT 255, ACT 255, ATK and DEF doubled
  (cap 999), with no night penalty. MAG follows (253).
- **Colours.** Ryu's two status palettes are recoloured: gold hair in the field (`$8F:DB40`) and in battle
  (`$8F:DE00`), instead of the original's grey zombie palettes.
- **Sleep and silence** do not land on him (`$84:D040` and `$84:D06E` call `$B4:9E90`/`$B4:9EA0`).
- **It stays:** the inn, the cure items and the Light bangle keep the bit.

Everything else that reads the bit is the original's zombie code, which the hack leaves alone. So in the hack Kaiser
Ryu also has a red name in battle, his whole dragon list is greyed out and cannot be chosen, Fort and Protect skip
him, and a Remedy, a revive or the zombie cure removes Kaiser.

Here, with the switch on, the ending writes `$7E:53C0` = `$4B` ('K') instead of the status bit. That byte sits in
the game block between the member records and `$53F2`. Nothing in the game reads or writes it, a new game clears
it, and it travels with the battery save and save states. With the switch on and the byte set, Ryu gets the stats
(`$80:DFEF`), the gold palettes (`$84:EB0E` field, `$83:B4B1` battle, and the party rotate) and the sleep and
silence immunity. None of the zombie side effects come with it: his name stays white, his dragons stay usable, and
no item or spell can remove Kaiser. With the switch off the byte is ignored and Ryu's stats are the original's.

Checked headless (Kaiser set, chapter-5 party): after the ending's warp Ryu has ATK 226 / DEF 218 (x2), INT 255,
ACT 255 and MAG 253, with gold hair in Drogen. In battle he has gold hair, a white name and the full dragon list
(SnoDr chosen). Switch off: blue hair and ATK 113 / DEF 109. Over 30,000 frames of auto-battle against enemies
that silence, Ryu was silenced 0 times with Kaiser and 5 times without it (the other members 1-6 times each, in
both runs).

Checked again with the guarded image edit (2026-12-20): Kaiser earned, saved at the Dragon Lord to the battery
save, the game closed, a new process started and Save1 loaded: `$53C0` = `$4B`, INT 255 / ACT 255 and the gold field
palette. Deis's Sleep forced at Ryu 30 times from one battle state: asleep
0 times with the switch on and 27 times with it off (balance on or off made no difference). Turning the switch
on or off while Kaiser is earned recolours Ryu at once, in the field (the palette is reloaded the way the game
loads it, unless a menu is open, then it waits) and in battle (when his palette is the plain or the gold one;
a dragon form or a status colour is left to the game's next load).

**Stats:** the playtime statistics keep counting the same game, because no new game starts. A new game is only
counted when the title screen clears the game block.

## Definitive balance (`de_balance.txt`, "DEFINITIVE BALANCE")

On gives the game the hack's battle and gear balance. Off, none of it runs: every hook returns at once, every
patched constant is the original, and the cartridge image holds the original bytes.

**Where the numbers come from.** `tools/defx/gen_balance.py` reads your own ROM and the hack's patch, applies the
patch in memory and writes every value that differs into `src/bof_debalance_data.c`. Nothing is typed by hand. The
patch and the ROM stay on your machine; only the tables are in the repository. With the switch on, the tables are
written over the loaded cartridge image (the game reads them from there each time), and the original bytes go
back when it is turned off.

### Battle math
- **Physical hits** use ATK x 65 (was x 100, `$84:DCAC`), and the chapter divisors become 5/4/3/2/1 (were
  10/8/6/4/2). Together a hit is about x1.3 the original. The damage-overflow fix and the uncap read the live
  multiplier, so they stay right.
- **Elements.** The original has no per-enemy elements, only a x1.5 "slayer" bonus (`$84:DE9A`). The hack gives
  each enemy a row of eight element codes: null (no damage), absorb, x1.5, x2, x3, x0.75, x0.5 and x0.25. The
  element of a weapon or spell is the lowest bit set in its element byte. Party members, dragons and fusions get
  rows for the spells that hit them (`$84:D2C1`). An enemy's type is not changed; its row is found from its id.
  - **Absorb heals.** Checked: a Flame on Blaze (fire code: absorb, x0.5) took the 43 damage to 21 and the
    enemy's HP went *up* by 21.
  - The armour guard against enemy physical hits stays the original's: the hack points it at the enemy's id by
    mistake.
- **Battle EXP cap 19,999** (was 9,999, `$83:D04F/D054`). Gold keeps its 9,999 cap. The victory message's number
  converter keeps four digits, so the hack shows 12,000 EP as "2000"; here a total of 10,000 or more is printed
  whole (`BofDefxRewardDigits` at `$83:D07E`; checked: "19999 EP and 754 GP acquired." fits the window). The EXP
  multiplier caps at the same 19,999 while the switch is on.
- **Undead** (Banish, Expel, Kyrie) is a bit in the enemy's row instead of its type (`$84:D13E`).
- **Wisdom.** Every spell and breath is multiplied by about 1 + 0.625 x INT / 256 of the caster (`$84:D1F1`), and
  every magic hit takes the x220/256 cut that the original gives only to a defending target (`$84:D21D`).
- **Spells.** The hack's AP costs, learn levels, elements and effects. Kyrie becomes a holy attack on undead.
  Might and the ATK items add 50% / 25% of ATK (cap 999), zombies included. Mogu's battle slot is Magic, not Dig. Exalt, AP drain and Combust use the
  hack's amounts, and status spells land twice as often.
- **Spell lists.** Bo, Nina, Ox, Mogu and Deis get the hack's lists (they fit the original's space at
  `$8B:AF90`-`$AFD9`). Bo and Ox learn their spells by level instead of knowing them from the start, and the
  level-up message names the spell learned (`$83:D4A1`). The battle Magic command and the field Magic menu read
  the same lists. Spell names stay the original's.
- **Enemies.** 19 enemy records take the hack's numbers (early enemies trade ATK for DEF, bosses gain ATK).

### Gear
- Weapon, armour and item records take the hack's numbers. The gear slots that only the hack fills get its names
  (with the icon when the Definitive names switch is on).
- **Caps.** ATK can reach 999 and DEF 655. With the stat uncap switch on as well, its 999 DEF wins. The equipment
  notes (compare, effect lines) follow the same caps.
- **Effects:** the Aries shield adds ATK +10 (`$80:DE6C`); the Wisdom rings add INT +30; the Royal sword, Firangi,
  Scramsax, Twin bow and Flame sword act twice (every other action: the turn is repeated once; the state is kept
  in the port, not in saved RAM); the Spirit ring halves AP costs, rounding up, in either slot (all six places
  the game reads a cost); the Ivory charm halves magic damage and blocks instant death; the Life armour, Ivory
  charm and Cupid lyre each heal 1 HP a step and stack (`$87:A71A`); the Light bangle cures its wearer's status
  in every battle frame, for every member who wears one.
- The Star shield keeps its death immunity. The hack compares the wrong slot and loses it; that is treated as a
  bug.
- Every member's stats (ATK, DEF, INT, ACT, FATE, weight) are recalculated, all eight members, as soon as the
  switch is turned on or off and whenever a game is loaded, before the next frame outside a battle. The port runs
  the game's own recalculation (`$80:DDB8`, as at the end of a battle) in C. On a vanilla save loaded with the
  switch off this changes nothing; a save made with the switch on comes back to the original numbers.

### Ryu's field spells and Gobi's sea abilities
- **Ryu** gets the hack's five white spells: Heal, Purify (cures poison), Raise Dead, Smoke (keeps enemies away for a
  while) and Vitalize (150 HP to everyone). They work only outside battle, and he learns them by level. His Magic menu
  in the field lists them instead of his dragons, as in the hack; in battle his dragons are where they were
  (`$87:C890`, `$87:C987`, `$87:CC0D`, `$87:CD36`, `$94:F5B8`).
- **Gobi** can use his sea abilities (Ebb, Eco and their all-enemy versions) in any battle. The original allows them only under water (`$83:CBD1`). The hack does it
  with a spell list; here the original's own command does it.
- The **Slab** heals 100 HP (was 60).

### Dragons
- Breaths cost AP (3 to 26) and breaths of the same level have the same power (125 / 250 / 375). HolyLite hits
  every enemy. The dragon forms' AP costs drop (7/10/12/20/27/30/40/50/60 become 5/5/5/13/13/13/13/24/52), and
  Puka's goes from 40 to 45.
- A dragon that has too little AP for its breath still breathes that turn, then turns back into Ryu
  (`$84:D79B`). The hack's routine leaves 1 AP; the turn-back step that follows takes it, so Ryu ends with 0.

### Shops, flea market and chests
- 27 shop rows in 17 shops sell the hack's stock (`$87:F637`, `$87:F753`), the flea market sells its stock in
  all three stages (stage 3 has the ultimate weapons; `$87:ED24`), and five chests hold its items (Tock's top
  holds Oroboros; `$87:940F`).
- **Randomizer.** With the randomizer on, it wins for whatever it shuffles: a randomized chest or a shuffled shop
  keeps the randomizer's item. Shops it does not shuffle and chests it leaves alone get the hack's stock.

### How it was checked
Headless runs from a chapter-5 party, the switch off and on:
- A physical hit at ATK 200 on DEF 20 (chapter 2 divisor): 150/166/183 off, 195/216/238 on (x1.3).
- An IcyDR hit on a Blurb (ice x3): 216 became 648. Bleu's Frost on a Blurb: 66 became 198, and its HP dropped by
  198. Wisdom: Flame's base 40 became 51 at INT 120, Frost's 60 became 77.
- Spirit ring: two Frosts (hack cost 4) took 8 AP without it and 4 with it; off, the ring changed nothing.
- Flame sword: 11 hits by Ryu in 6 turns on, 6 off.
- Ivory charm: Blaze's fire spell did 32/30/35 to the party without it and 16/15/17 with it; off, no change.
- Walking 10 steps at 50 HP: Life armour or Ivory charm +10 (as the original), Cupid lyre +10 (original: 0),
  Life armour and Ivory together +20 (original: +10).
- Light bangle: two wearers' status bytes cleared in battle, a member without one kept them.
- Bleu's and Ox's battle spell lists show the hack's lists; Sap shows the hack's AP 5. Bo's battle list is
  Cura, Ag-Up, Flame, Fry, Frost, Rub. In the field Magic menu Nina and Bo show the hack's lists and costs (Cura
  3 AP off, 4 on).
- Stats: with the switch on, a game loaded, the switch flipped on, and flipped off all give exactly what the
  game's own end-of-battle recalculation gives, for all eight members. The Aries shield: Ryu's ATK 112 became
  122 (off: no change). A Wisdom ring: Nina's INT 125 became 155 (off: 133, the original +8). Lk-Up / Exalt:
  FATE 86 became 106 off and 255 on (+200, capped).
- Shops: Winlan's item shop shows a Vitamin for 100G in row 3 on (T.Drop off); shop 14 shows MultiVit, Slam,
  Coach, ThiefArm and WisFruit on. Shop 32 (forced, at Winlan's weapon shop) shows Sheer, Mind and Cupid on;
  buying two Cupids took 2 x 12000G and put `2144` in the bag, shown as Cupid with its icon in the item list
  and the equip screen.
- Flea market (opened at chapter 5, 4 and 3): the offers show the hack's stock on (stage 3: Aries, Dragon,
  Avenger, Nothung; stage 2: Flame sword, Buster; stage 1: Firebow, Shooter) and the original's off. An Aries
  bought for 15000GP lands in the bag as `210D`.
- Chests: Tock's top gives MystSD off and Oroboros on; the 1st Dragon Temple chest gives Melon off and Light
  (`216B`) on; Pagoda 1F gives FlameHR off and Ivory (`2141`) on.
- Dragons (learned by setting their flags): SnoDr costs 7 AP off, 5 on; IceDgn 20 / 13; Rudra 50 / 24 (the
  field menu shows the same). Breaths: SnoDr 0 AP and 100 damage off, 3 AP and 126 on; IceDgn 0 / 190 off, 6 /
  253 on (all enemies); Rudra 0 / 320 off, 12 / 380 on. With 4 AP, one SnoDr breath left 1 AP, the next turned
  Ryu back (AP 0); off, the AP did not move.

- **Might.** The hack points Mogu's entry in the battle ability table (`$83:CB8B`, entry 6) at the magic command,
  so Mogu casts from his new list (Flee, ATK-Up, 9.5) instead of digging. The port does the same (`$83:CBF3`):
  on, his slot opens the list; off, it is Dig. Mogu's ATK-Up on Ryu: ATK 112 became 168 (x1.5), and 800 became
  999 (cap); Mogu's AP went 68 to 62.
- **Ivory charm and instant death.** Deis's Rub (Shock) aimed at Ryu, 40 casts each: on, 0 deaths with the charm
  and 32 without it; off, 23 deaths with the charm and 23 without it.
- **Level-up spell message.** Ox (who never gets one in the original) levelled 4 to 5: on, "Heal, has been
  learned!"; off, no message.

## New choices of existing options

- **Shared EXP** (`shared_exp.txt`) has three choices:
  - **Off:** the original.
  - **Whole amount:** every member gets the whole amount.
  - **Definitive pool** (`pool`): after each battle, every member, reserve included, ends with the party's highest
    EXP plus this battle's share. The game then applies level-ups in its own way (`$83:D124`, `$83:D181`).
- **Party rotate** (`party_rotate.txt`) has three choices:
  - **Off:** the original.
  - **Rotate buttons** (`on`): the port's own Party rotate buttons (R3 / L3, E / Q by default; see
    [BUGFIXES.md](BUGFIXES.md)). No SNES button changes meaning.
  - **L and R** (`lr`), as in the hack and the GBA version: R rotates forward and L rotates back. Those two
    buttons then no longer open their menu pages. Your button setup is never rewritten.

## Left out

- The hack's credits text and title screen.
- A flash and sound it plays after every action instead of with two weapons only (`$83:AA19`). It looks like a leftover.
- An item effect it re-points that no item uses (`$84:CCE1`).
- The zombie stats and immunities it uses for Kaiser: the ending's own Kaiser mark does that here (see above).
- New battle positions for the fused party (`$81:F083`).

The hack's readme speaks of three weapons for Ryu and weapons at dig spots. Those are the original's own hidden
weapons (Tri-Rang, the Royal and Gooking swords, HeroBow and MystCW), renamed and made stronger: **Definitive
balance** and **Definitive names** cover them.
