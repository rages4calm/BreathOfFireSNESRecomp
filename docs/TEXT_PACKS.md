# Text packs (trial)

The game's own font has room for 256 letters, which is not enough for Chinese, Japanese or Korean. A text pack gives the
game dialogue from a plain text file, drawn with a normal computer font. **This is a trial for story dialogue only.**

No pack and no font come with the game. Your ROM is never changed.

## Using a pack

1. Put two files in the `languages` folder of your data folder (beside your saves):
   - the pack, for example `zh-CN.tsv`
   - a font, `zh-CN.ttf` (`.otf` and `.ttc` work too). With another name, the first font in the folder is used.
2. Choose it in Breath of Fire Companion under **Text pack (trial)**, or in the in-game settings under
   **TEXT PACK (TRIAL)**. The Language must be English. It works from
   the next page of dialogue.

Use a font from a source you trust: a damaged or harmful font file could crash the game. For Chinese,
[Fusion Pixel Font](https://github.com/TakWolf/fusion-pixel-font) (12px, SIL Open Font License) suits the game's look.

## The file

UTF-8 text, one page of dialogue per line, three columns with a **tab** between them:

    # size: 12
    $0C:8073<tab>We must go!<tab>我们必须快走！

| Column | What it is |
|---|---|
| 1 | Where the page starts in the USA ROM, as `$bank:address`. A page is what one window shows until a button is pressed. |
| 2 | The original English. The game compares it with its own text, so a wrong address is noticed. May be left out, together with its tab. |
| 3 | The translation. |

- `\n` starts a new line. A page has three lines at most. All lines start at the same place.
- `[05]` switches the colour for names on, and off again. Other codes, such as `[08][66]` for a Yes/No choice, are the
  game's own business and are ignored.
- Two or more spaces in a row start a new piece, which goes where the matching piece of the English line is. This keeps
  the answers of a Yes/No question beside the game's cursor.
- `# size: 12` is the font's height in the game's pixels, 8 to 16. A pixel font looks sharp only at its own size. Other
  lines that start with `#` are notes.

A line that cannot be used stays English, and the newest file in the `logs` folder of your data folder names
every such line and why.

## What the trial does not do

- Menus, battle text, item names, shops and name entry stay English.
- Pages where the game fills in a name or a number are left out for now.
- Long lines are cut off at the window's edge; they are not wrapped. At size 12, 16 Chinese characters fit on a line.
- Pictures you save with the game's own screenshot key, and problem reports, may show the window empty.
- A save state made while a translated page is on the screen shows an empty window when it is loaded with the pack off,
  until the next page.
- **Read dialogue aloud** still reads the English.
