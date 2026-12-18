# The bundled faces

The program's own two faces, Cairo and Inter, are cut from the variable
originals the shop's site serves. Qt loads TrueType, not woff2 and not the
variable source, so each file is a static instance of the original and then
subsetted to the characters this program can actually draw.

Three Poppins files are here too, for the dashboard design preview only. They
are the full files from Google Fonts, not subsetted, and they carry no Arabic at
all.

| File | Family | Bytes | Was | Glyphs | Characters kept | Source |
| --- | --- | ---: | ---: | ---: | ---: | --- |
| `Cairo-Regular.ttf` | Cairo Regular | 48,836 | 599,548 | 455 (was 1,956) | 180 | https://dawak-test.pages.dev/assets/fonts/Cairo.ttf |
| `Inter-Regular.ttf` | Inter Regular | 69,636 | 876,576 | 544 (was 2,933) | 113 | https://dawak-test.pages.dev/assets/fonts/Inter.ttf |

**Cairo and Inter: 118,472 bytes (116 KB).** The two originals are 1,476,124
bytes, so the pair on disk is 1,357,652 bytes smaller - about 8% of the source
files. The three Poppins files add 476,204 bytes (465 KB).

## Poppins, for the design preview

| File | Family | Bytes | Source |
| --- | --- | ---: | --- |
| `Poppins-Regular.ttf` | Poppins Regular | 160,316 | https://github.com/google/fonts/raw/main/ofl/poppins/Poppins-Regular.ttf |
| `Poppins-Medium.ttf` | Poppins Medium | 158,576 | https://github.com/google/fonts/raw/main/ofl/poppins/Poppins-Medium.ttf |
| `Poppins-SemiBold.ttf` | Poppins SemiBold | 157,312 | https://github.com/google/fonts/raw/main/ofl/poppins/Poppins-SemiBold.ttf |

These three are the upstream static files unchanged. Poppins is SIL Open Font
License 1.1 and the licence text is `OFL-Poppins.txt`, beside the files it
covers. Poppins carries Latin and no Arabic, so the Arabic words on any screen
drawn in this face fall back to Cairo: that is why the preview capture is
English only. Only the dashboard preview asks for this family; every other
screen keeps Cairo and Inter.

## What was cut, and how

One weight of each face, frozen from the variable original: Cairo at `wght` 400,
`slnt` 0; Inter at `wght` 400, `opsz` 14. A heading that asks for bold is drawn
by the rasteriser from the same file rather than shipped as a second one, and
the headings are set in the body face.

The character set is built from the real data, not from the UI strings:

1. every character in every text column of all 25,069 catalogue medicines - the
   Arabic name, the Latin name, the sale unit, the barcode;
2. every non-ASCII character in the program's own source, which is where the
   Arabic and English interface strings live;
3. printable ASCII, so digits, punctuation and the Latin the shop types are all
   there;
4. the marks a shaped Arabic line needs even where no string holds one: the
   harakat and tanween, the hamza forms, tatweel, the Arabic comma, semicolon,
   question mark and percent, the currency signs, the multiplication and minus
   signs, and the Arabic-Indic digits in case a field is ever typed with them.

That is 186 characters. The subsetter kept 180 of them in Cairo and 113 in
Inter; the six Cairo does not carry are two Quranic marks, the two joiners
(ZWNJ, ZWJ) and the two direction marks (LRM, RLM), which are controls rather
than glyphs and are never drawn. Inter carries no Arabic at all, which is why
its cut is the Latin set alone: Arabic falls back to Cairo.

No OpenType layout feature is dropped - the subset keeps `*` - so the Arabic
joining, the ligatures and the contextual forms are the original font's own,
not rebuilt.

## Licence

Both are SIL Open Font License 1.1; the license text is `OFL.txt`. Neither
license header carries a Reserved Font Name, so the subsets keep their family
names and are not renamed. The copyright lines are in `OFL.txt`.

## How they are used

- **Arabic** in Cairo, **Latin** in Inter. Each window sets a family list rather
  than one family, so a label that mixes a Latin figure with Arabic takes both
  faces per character and no label needs a rule of its own.
- **Figures that must stay Latin inside an Arabic line** - prices, dates, batch
  numbers, the sale number on the slip - are set in Inter by name.

## If a character is ever missing

The set is derived from the catalogue, so a medicine added later with a
character outside it would draw a box. `tools/subset-fonts.py` in the repository
rebuilds both files from the catalogue and refuses to write them if any
character in the catalogue is missing from the result.
