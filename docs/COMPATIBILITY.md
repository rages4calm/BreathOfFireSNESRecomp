# What works together

Almost every option can be combined with every other. This page lists the ones that get in each other's way. The
Companion launcher follows the same list (`launcher/Conflicts.cs`): a setting that would do nothing is greyed out, with
the reason under it, and a partial conflict shows a note. Nothing is lost: a greyed-out setting keeps its value and works
again when the other one changes.

## Story and language

One script runs at a time: the original English, the Definitive Edition's rewritten story, or a translation.

| You use | What changes |
|---|---|
| **Rewritten story** | RetroAchievements are off. Definitive item, gear and enemy names are always on, because the story uses them. Shares the normal English saves. Needs your Definitive Edition 4.1 `.ips`. |
| **A translation** | RetroAchievements are off. Definitive names have no effect (English only). Each language keeps its own saves. New gear and spells from Definitive balance keep their English names. |
| **French or Italian** | Also: Definitive art changes sprites and colours, but the portraits stay the original's. Those translations use the memory the portraits need. |

A language or story whose patch is missing does not stop the game: it plays in the original English and the Play page says
what is missing.

## Definitive Edition

| Together with | What happens |
|---|---|
| **Definitive levels** and **Nina's EXP curve** | The levels bring their own EXP table, so Nina's fix has no effect. |
| **Definitive art** and **GBA portraits** | The menus show the GBA faces. The hack's sprites and colours still apply. |
| **Definitive art** and a **palette pack** | A pack recolours only the colours it was made for. Those the art changed stay as the art has them. |
| **Definitive balance** and the **randomizer** or **Archipelago** | Chests and shops that are shuffled keep the shuffled items. The rest gets the hack's stock. |
| **Definitive balance** and **Uncapped damage** | Both work. DEF can then reach 999 instead of 655. |

RetroAchievements stay on with every Definitive part except the rewritten story.

## Randomizer, Archipelago and achievements

| You use | What changes |
|---|---|
| **Randomizer** | RetroAchievements are off. Each seed has its own saves. |
| **Archipelago** | The randomizer and RetroAchievements are off. Each room has its own saves. Tested with the original English story only, not with the rewritten story or a translation. |

## Settings that need another one

| Setting | Needs |
|---|---|
| Battle UI: GBA, Portraits: GBA | Your own Breath of Fire (USA) GBA ROM |
| GBA colours | Battle UI or Portraits set to GBA |
| Widescreen shape, Widescreen battle sides | Widescreen on |
| Stretch to fill the screen | Whole-number scaling off. Turn Widescreen off too, or menus keep their black sides |
| Smooth motion | No shader |
| Colour filter strength | A colour filter |
| Encounter rate | Random battles on |
| Timer start, splits and corner | The speedrun timer |
| Mouse pointer | Mouse in menus |
| Speech rate, Voice | Read dialogue aloud |
| Party rotate keys | Party rotate set to Rotate buttons |
| Hidden spots, Fishing spots, Trapped chests | Randomizer preset Custom |

**Recommended together:** Uncapped damage and the **High ATK damage** fix. Above 655 ATK the original game's sum wraps
around and hits become weak.
