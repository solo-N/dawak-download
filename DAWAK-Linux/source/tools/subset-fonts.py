# Rebuilds assets/Cairo-Regular.ttf and assets/Inter-Regular.ttf from the site's
# variable originals and the shop's own catalogue.
#
#   python3 tools/subset-fonts.py --catalogue /path/to/dawak.db --fonts /path/to/site/fonts
#
# The character set comes from the real data: every character in every text
# column of the catalogue, every non-ASCII character in the program's source,
# printable ASCII, and the marks a shaped Arabic line needs. If a character in
# the catalogue is missing from a finished subset the script stops without
# writing the file, because a missing glyph is a box drawn on a medicine name.
import os, re, sqlite3, subprocess, sys
from fontTools.ttLib import TTFont

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DB = '/tmp/cap/real/dawak.db'
SRC = '/downloads/sitefonts'
for arg, name in ((sys.argv[1:2], '--catalogue'), (sys.argv[3:4], '--fonts')):
    if arg:
        if name == '--catalogue':
            DB = arg[0]
        else:
            SRC = arg[0]

chars = set()
# 1. what the program draws, from the real catalogue: every character of every
#    name, unit, barcode and batch the shop has.
db = sqlite3.connect(DB)
cols = []
for table in ('medicines',):
    cur = db.execute(f'PRAGMA table_info({table})')
    cols += [(table, r[1], r[2]) for r in cur.fetchall()]
text_cols = [(t, c) for t, c, ty in cols if ty.upper() in ('TEXT', 'VARCHAR', '')]
for t, c in text_cols:
    for (v,) in db.execute(f'SELECT {c} FROM {t}'):
        if v:
            chars.update(str(v))
db.close()

# 2. what the program's own strings draw, from the source: every non-ASCII
#    character in it, plus the printable ASCII the program prints.
for root, dirs, files in os.walk(REPO):
    if 'build-linux' in root or '/.git' in root:
        continue
    for f in files:
        if f.endswith(('.cpp', '.h', '.md')):
            try:
                text = open(os.path.join(root, f), encoding='utf-8').read()
            except UnicodeDecodeError:
                continue
            for ch in text:
                if ord(ch) > 0x7F:
                    chars.add(ch)

chars.update(chr(c) for c in range(0x20, 0x7F))

# 3. the characters a shaped Arabic line needs even when no string holds them:
#    the harakat, the tanween, the hamza forms, the joiners, the Arabic
#    punctuation and the currency, and the Arabic-Indic digits in case a field
#    is ever typed with them.
extra = ('\u060C\u061B\u061F\u066A\u066B\u066C\u066D\u0640\u064B\u064C\u064D\u064E'
         '\u064F\u0650\u0651\u0652\u0653\u0654\u0655\u0670\u0671\u06D6\u06DD'
         '\u200C\u200D\u200E\u200F\u2018\u2019\u201C\u201D\u2026\u2013\u2014\u2022'
         '\u00D7\u00F7\u2212\u2264\u2265\u00B0\u00A0\u00A3\u20AC\u0660\u0661\u0662'
         '\u0663\u0664\u0665\u0666\u0667\u0668\u0669')
chars.update(extra)

# drop the format characters no font draws: the isolates and embeddings the
# window uses to keep a Latin run left to right are controls, not glyphs.
chars = {c for c in chars if ord(c) not in (0x202A, 0x202B, 0x202C, 0x202D, 0x202E,
                                            0x2066, 0x2067, 0x2068, 0x2069, 0x200B)}
# What the shop's own data and the program's own strings need. A character here
# missing from the finished face is a box drawn on a medicine or a customer,
# and the script refuses to write such a face.
must_have = set(chars)
text = ''.join(sorted(must_have))

# 4. and everything a person can type into the forms that the corpus has never
#    held: a customer's name, an address, a note, a supplier typed on Joa's own
#    machine. A subset cut to the catalogue is a subset cut to the 25,069 names
#    it already has; the next name typed is the one that would come out as a
#    box. So the Arabic blocks are asked for whole, and so is the Latin a name
#    or an address may arrive in. What the face itself does not draw cannot be
#    asked of it, and the run says so by name.
LATIN = [(0x00A0, 0x0180),   # Latin-1 Supplement and Latin Extended-A
         (0x2000, 0x2070),   # General Punctuation
         (0x20A0, 0x20C0)]   # Currency Symbols
ARABIC = [(0x0600, 0x0700),  # Arabic
          (0x0750, 0x0780),  # Arabic Supplement
          (0x08A0, 0x0900),  # Arabic Extended-A
          (0xFB50, 0xFE00),  # Arabic Presentation Forms-A
          (0xFE70, 0xFF00)]  # Arabic Presentation Forms-B


def widen(base, ranges):
    out = set(base)
    for lo, hi in ranges:
        out.update(chr(c) for c in range(lo, hi))
    return {c for c in out if ord(c) not in (0x202A, 0x202B, 0x202C, 0x202D, 0x202E,
                                             0x2066, 0x2067, 0x2068, 0x2069, 0x200B)}


print('characters the data and the strings need:', len(text),
      'of which non-ASCII:', sum(1 for c in text if ord(c) > 0x7F))

jobs = [('Cairo.ttf', 'Cairo-Regular.ttf', {'wght': 400, 'slnt': 0}, LATIN + ARABIC),
        ('Inter.ttf', 'Inter-Regular.ttf', {'wght': 400, 'opsz': 14}, LATIN)]

from fontTools.varLib.instancer import instantiateVariableFont

def names_of(font):
    n = font['name']
    return {i: (n.getDebugName(i) or '') for i in (0, 1, 2, 4, 6, 13, 14, 16)}

def set_name(font, family, subfamily, full, ps):
    name = font['name']
    for rec in list(name.names):
        if rec.nameID in (1, 2, 3, 4, 6, 16, 17):
            name.names.remove(rec)
    for platform, encoding, lang in ((3, 1, 0x409), (1, 0, 0)):
        name.setName(family, 1, platform, encoding, lang)
        name.setName(subfamily, 2, platform, encoding, lang)
        name.setName(f'{ps};subset', 3, platform, encoding, lang)
        name.setName(full, 4, platform, encoding, lang)
        name.setName(ps, 6, platform, encoding, lang)

for src, out_name, axes, ranges in jobs:
    original = os.path.join(SRC, src)
    wanted = widen(must_have, ranges)
    wanted_text = ''.join(sorted(wanted))
    open('/tmp/cap/subset-chars.txt', 'w', encoding='utf-8').write(wanted_text)
    print('\n==', src, '| asked for', len(wanted_text), 'characters')
    inst = instantiateVariableFont(TTFont(original), axes, updateFontNames=False)
    inst.save('/tmp/cap/inst.ttf')
    subprocess.run(['fonttools', 'subset', '/tmp/cap/inst.ttf',
                    '--text-file=/tmp/cap/subset-chars.txt',
                    '--layout-features=*',
                    '--name-IDs=0,1,2,3,4,5,6,13,14',
                    '--name-legacy',
                    '--recalc-bounds',
                    f'--output-file=/tmp/cap/sub.ttf'], check=True)
    sub = TTFont('/tmp/cap/sub.ttf')
    n = names_of(sub)
    print('\n==', src)
    print('  family:', n[1], '| sub:', n[2], '| ps:', n[6])
    print('  license header:', n[13][:400].replace('\n', ' '))
    # Reserved Font Name check, in the copyright line and the license text.
    rfn = [w for w in re.findall(r'Reserved Font Name[s]?[^.\n]*', n[0] + ' ' + n[13])]
    print('  RFN:', rfn if rfn else 'none declared')
    # Coverage: every character we asked for has to be in the subset.
    cmap = sub.getBestCmap()
    missing = [c for c in must_have if ord(c) not in cmap]
    print('  characters in subset cmap:', len(cmap), '| of the data missing:',
          [(hex(ord(c)), c) for c in missing][:20], 'count', len(missing))
    print('  glyphs:', len(sub.getGlyphOrder()), '| bytes:', os.path.getsize('/tmp/cap/sub.ttf'),
          '| before subset:', os.path.getsize(original))
    # What the source face itself does not carry. A range asked for and not in
    # the face is not a box the subsetter made; it is a glyph the type designer
    # never drew, and the only honest thing to do is say so.
    src_cmap = TTFont(os.path.join(SRC, src)).getBestCmap()
    asked_missing = [c for c in wanted_text if ord(c) not in src_cmap]
    print('  asked for but not in the source face:', len(asked_missing),
          [(hex(ord(c)), c) for c in asked_missing][:10])
    # Refuse to write a font the catalogue would draw a box with. This is the
    # check that matters: every character the shop's own data holds must be in
    # the face we ship.
    catalogue_missing = [c for c in must_have if ord(c) > 0x7F and ord(c) not in cmap
                         and ord(c) not in (0x200C, 0x200D, 0x200E, 0x200F, 0x06D6, 0x06DD)
                         and not (0x0590 <= ord(c) <= 0x08FF and out_name.startswith('Inter'))]
    if catalogue_missing:
        print('  REFUSED:', [(hex(ord(c)), c) for c in catalogue_missing][:10])
        continue
    open(os.path.join(REPO, 'assets', out_name), 'wb').write(open('/tmp/cap/sub.ttf', 'rb').read())
