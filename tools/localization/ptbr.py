#!/usr/bin/env python3
"""Brazilian Portuguese text for Crackdown Recompiled, written against the English resources of the original game.

Tracked: localization/pt-BR/<kind>.tsv, one row per record: `key<TAB>source<TAB>text`, where source is the first 16
hex digits of the SHA-256 of the English record (UTF-8) and text is the translation (`=` keeps the English on purpose;
escapes \\n \\r \\t \\\\, and \\s for a trailing space). The port embeds these files and applies a row only while its source still matches.
Game text is read from the installed game and written only under out/localization/pt-BR (git-ignored).

    ptbr.py extract              the corpus and the work batches of records without a translation
    ptbr.py check FILE...        a filled batch file against the corpus before merging (--width: long labels)
    ptbr.py merge FILE...        filled batch files (JSON: [{"kind", "key", "pt_br"}]) into the tracked catalogs
    ptbr.py validate             every catalog row against the corpus: source, tokens, glyphs, length; exit 1 on error
    ptbr.py coverage             counts per kind and build
    ptbr.py generate             the translated containers under out/localization/pt-BR/generated, for inspection
"""
import argparse
import json
import re
import struct
import sys
from collections import Counter, OrderedDict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import crackdown_text as ct  # noqa: E402
import xur  # noqa: E402

REPO = Path(__file__).resolve().parents[2]
TRACKED = REPO / 'localization' / 'pt-BR'
WORK = REPO / 'out' / 'localization' / 'pt-BR'
KINDS = ('game_strings', 'game_strings_dlc', 'subtitles', 'scenes', 'dlc_scenes', 'credits', 'achievements')
CONTEXT_LANGUAGES = ('es-ES', 'fr-FR', 'de-DE', 'it-IT')
FFA = 'AA10729E62721B4EAF674486684E31CD9B94AC4F'
PRINTF = re.compile(r'%[A-Za-z_][A-Za-z0-9_]*%|%(?:\d+\$)?[-+ #0]*\d*(?:\.\d+)?[a-zA-Z%]')
BUTTON = re.compile(r'<[A-Z]{1,3}>')
HEADING = re.compile(r'(<b>|<u>)([^<]+)(</b>|</u>)')
EUROPEAN = re.compile(r'\b(ecrã|utilizador\w*|equipa|telemóvel|comboio|autocarro|registo|guarda[r-]? jogo|'
                      r'premir|rato|ficheiro\w*|actualiz\w*|acção|objectivo\w*|facto)\b', re.I)
LETTER = re.compile(r'[A-Za-z]')


def first_existing(*paths):
    for path in paths:
        if path and Path(path).exists():
            return Path(path)
    return None


def default_paths():
    user = first_existing(REPO / 'build' / 'user_data', REPO / 'out' / 'tu6' / 'user_data')
    update = first_existing(REPO / 'build' / 'user_data' / 'title_update' / '4D5307DC',
                            REPO / 'out' / 'tu6' / 'user_data' / 'title_update' / '4D5307DC')
    dlc = first_existing(REPO / 'build' / 'user_data' / '0000000000000000' / '4D5307DC' / '00000002' / FFA)
    return {
        'game': REPO / 'game' / 'assets',
        'update': update,
        'dlc': dlc,
        'base_image': first_existing(REPO / 'out' / 'tu6' / 'tu0_image.bin'),
        'tu6_image': first_existing(REPO / 'out' / 'tu6' / 'default_image.bin'),
        'user': user,
    }


def escape(text):
    text = text.replace('\\', '\\\\').replace('\t', '\\t').replace('\r', '\\r').replace('\n', '\\n')
    # Trailing spaces are written as \s so the tracked files hold no trailing whitespace.
    stripped = text.rstrip(' ')
    return stripped + '\\s' * (len(text) - len(stripped))


def unescape(text):
    out = []
    i = 0
    while i < len(text):
        c = text[i]
        if c == '\\' and i + 1 < len(text):
            nxt = text[i + 1]
            out.append({'n': '\n', 'r': '\r', 't': '\t', 's': ' ', '\\': '\\'}.get(nxt, '\\' + nxt))
            i += 2
            continue
        out.append(c)
        i += 1
    return ''.join(out)


# ---- corpus ----

def record(kind, key, en, build, context=None, invariant=False):
    return {'kind': kind, 'key': key, 'en': en, 'source': ct.fingerprint(en), 'build': build,
            'context': context or {}, 'invariant': invariant}


def translatable(en):
    return bool(LETTER.search(en))


def same_everywhere(en, others):
    return bool(others) and all(other == en for other in others.values())


def string_records(kind, folder, filename, build):
    if folder is None or not (folder / 'Local' / 'en-US' / filename).exists():
        return []
    english = ct.read_str((folder / 'Local' / 'en-US' / filename).read_bytes())
    others = {}
    for language in CONTEXT_LANGUAGES:
        path = folder / 'Local' / language / filename
        if path.exists():
            table = ct.read_str(path.read_bytes())
            others[language] = dict(zip(table.names, table.strings))
    out = []
    for name, en in zip(english.names, english.strings):
        if not translatable(en):
            continue
        ctx = {language: table.get(name, '') for language, table in others.items()}
        out.append(record(kind, name, en, build, ctx, same_everywhere(en, ctx)))
    return out


def subtitle_records(game):
    def dialogs(language):
        path = game / 'Local' / language / 'Subtitle.xzp'
        if not path.exists():
            return {}
        _, files = ct.read_xzp(path.read_bytes())
        return {name: ct.read_subtitles(payload) for name, payload in files}

    english = dialogs('en-US')
    others = {language: dialogs(language) for language in ('es-ES', 'fr-FR')}
    out = []
    for name, items in english.items():
        for n, dialog in enumerate(items):
            if not translatable(dialog.text):
                continue
            ctx = {'time': f'{dialog.start}-{dialog.end}'}
            for language, files in others.items():
                theirs = files.get(name, [])
                if n < len(theirs):
                    ctx[language] = theirs[n].text
            out.append(record('subtitles', f'{name}|{dialog.key}|{n}', unxml(dialog.text), 'base', ctx))
    return out


def unxml(text):
    return text.replace('&lt;', '<').replace('&gt;', '>').replace('&quot;', '"').replace('&apos;', "'").replace(
        '&amp;', '&')


def toxml(text):
    return text.replace('&', '&amp;').replace('<', '&lt;').replace('>', '&gt;')


def scene_pairs(path):
    _, files = ct.read_xzp(path.read_bytes())
    out = OrderedDict()
    for name, payload in files:
        if name.lower().endswith('.xus'):
            for key, value in ct.read_xus(payload)[1]:
                out[f'{name}|{key}'] = value
    return out


def scene_records(game):
    english = scene_pairs(game / 'Local' / 'en-US' / 'XUIFrontEnd' / 'Scene.xzp')
    others = {}
    for language in CONTEXT_LANGUAGES:
        path = game / 'Local' / language / 'XUIFrontEnd' / 'Scene.xzp'
        if path.exists():
            others[language] = scene_pairs(path)
    out = []
    for key, en in english.items():
        if not (key.endswith('.Text') or key.endswith('.ItemsText')) or not translatable(en):
            continue
        ctx = {language: pairs.get(key, '') for language, pairs in others.items()}
        out.append(record('scenes', key, en, 'base', ctx, same_everywhere(en, ctx)))
    return out


def dlc_scene_records(game, dlc):
    """Free-For-All's scenes: its en-US string tables are empty, so the English is the Text the XUR itself holds and the
    keys are the ones every other language's table carries."""
    if dlc is None or not (dlc / 'XUIFrontEnd' / 'Scene_CommonDLC.xzp').exists():
        return []
    _, files = ct.read_xzp((dlc / 'XUIFrontEnd' / 'Scene_CommonDLC.xzp').read_bytes())
    scenes = {name.lower(): payload for name, payload in files}
    base = scene_pairs(game / 'Local' / 'en-US' / 'XUIFrontEnd' / 'Scene.xzp')
    others = {}
    for language in CONTEXT_LANGUAGES:
        path = dlc / 'Local' / language / 'XUIFrontEnd' / 'Scene_CommonDLC.xzp'
        if path.exists():
            others[language] = scene_pairs(path)
    keys = OrderedDict()
    for pairs in others.values():
        for key in pairs:
            keys.setdefault(key, None)
    out = []
    for key in keys:
        name, element = key.split('|', 1)
        if not element.endswith('.Text'):
            continue
        scene = scenes.get(name[:-4].lower() + '.xur')
        if scene is None:
            continue
        found = xur.texts_by_key(scene, [element])[element]
        en = found.text if found else None
        if en is None and base.get(key) and base[key] in xur.string_table(scene):
            en = base[key]
        if not en or not translatable(en):
            continue
        ctx = {language: pairs.get(key, '') for language, pairs in others.items()}
        if found and found.width:
            ctx['width'] = f'{found.width:g}'
        out.append(record('dlc_scenes', key, en, 'dlc', ctx, same_everywhere(en, {k: v for k, v in ctx.items() if '-' in k})))
    return out


def credit_headings(path):
    _, files = ct.read_xzp(path.read_bytes())
    out = []
    for name, payload in files:
        if name.lower().endswith('.html'):
            out += [(name, m.group(2)) for m in HEADING.finditer(payload.decode('utf-8-sig'))]
    return out


def credit_records(game, dlc):
    sources = [('base', game / 'Local' / 'en-US' / 'XUIFrontEnd' / 'Scene.xzp', game / 'Local')]
    if dlc:
        sources.append(('dlc', dlc / 'Local' / 'en-US' / 'XUIFrontEnd' / 'Scene_CommonDLC.xzp', dlc / 'Local'))
    out = OrderedDict()
    for build, path, local in sources:
        if not path.exists():
            continue
        english = credit_headings(path)
        others = {}
        for language in CONTEXT_LANGUAGES:
            other = local / language / 'XUIFrontEnd' / path.name
            if other.exists():
                others[language] = credit_headings(other)
        for n, (name, heading) in enumerate(english):
            heading = heading.strip()
            if not translatable(heading) or heading in out:
                continue
            ctx = {}
            for language, items in others.items():
                if n < len(items) and items[n][0] == name:
                    ctx[language] = items[n][1].strip()
            out[heading] = record('credits', heading, heading, build, ctx, same_everywhere(heading, ctx))
    return list(out.values())


TAG = re.compile(r'<[^>]*>')


def credit_text(html):
    """The paragraph text of a credits page: everything outside tags, headings included."""
    return TAG.sub('\n', html)


def word_char(c):
    return not c.isascii() or c.isalpha()


def apply_phrases(text, phrases):
    """Longest catalog phrase at each word start, case-sensitive; what the port does to credits paragraphs."""
    ordered = sorted(phrases, key=lambda en: (-len(en.encode('utf-8')), en))
    out, i, count = [], 0, 0
    while i < len(text):
        if i == 0 or not word_char(text[i - 1]):
            for en in ordered:
                end = i + len(en)
                if text.startswith(en, i) and (end == len(text) or not word_char(text[end])):
                    out.append(phrases[en])
                    i = end
                    count += 1
                    break
            else:
                out.append(text[i])
                i += 1
            continue
        out.append(text[i])
        i += 1
    return ''.join(out), count


def credit_phrase_records(game, dlc):
    phrases = [key[len('phrase|'):] for key in read_catalog('credits') if key.startswith('phrase|')]
    pages = [game / 'Local' / 'en-US' / 'XUIFrontEnd' / 'Scene.xzp']
    if dlc:
        pages.append(dlc / 'Local' / 'en-US' / 'XUIFrontEnd' / 'Scene_CommonDLC.xzp')
    text = ''
    for path in pages:
        if path.exists():
            for name, payload in ct.read_xzp(path.read_bytes())[1]:
                if name.lower().endswith('.html'):
                    text += credit_text(payload.decode('utf-8-sig')) + '\n'
    out = []
    for en in phrases:
        uses = apply_phrases(text, {en: en})[1]
        if uses:
            out.append(record('credits', 'phrase|' + en, en, 'base', {'uses': str(uses)}))
    return out


def achievement_records(base_image, tu6_image):
    out = OrderedDict()
    for build, path in (('base', base_image), ('tu6', tu6_image)):
        if not path:
            continue
        for aid, label, desc, unach, score in ct.read_xdbf_achievements(path.read_bytes()):
            for field, text in (('label', label), ('description', desc), ('unachieved', unach)):
                key = f'{aid}|{field}'
                if text and key not in out:
                    out[key] = record('achievements', key, text, build, {'gamerscore': str(score)})
    return list(out.values())


def build_corpus(paths):
    corpus = []
    corpus += string_records('game_strings', paths['game'], 'GameStrings.str', 'base')
    corpus += string_records('game_strings_dlc', paths['update'], 'GameStrings_DLC.str', 'tu6')
    corpus += subtitle_records(paths['game'])
    corpus += scene_records(paths['game'])
    corpus += dlc_scene_records(paths['game'], paths['dlc'])
    corpus += credit_records(paths['game'], paths['dlc'])
    corpus += credit_phrase_records(paths['game'], paths['dlc'])
    corpus += achievement_records(paths['base_image'], paths['tu6_image'])
    return corpus


# ---- catalogs ----

def catalog_path(kind):
    return TRACKED / f'{kind}.tsv'


def read_catalog(kind):
    rows = OrderedDict()
    path = catalog_path(kind)
    if not path.exists():
        return rows
    for number, line in enumerate(path.read_text(encoding='utf-8').split('\n'), 1):
        if not line or line.startswith('#'):
            continue
        parts = line.split('\t')
        if len(parts) != 3:
            raise ValueError(f'{path.name}:{number}: expected key, source and text')
        rows[parts[0]] = (parts[1], unescape(parts[2]))
    return rows


def write_catalog(kind, rows, order):
    lines = [f'# {kind}: key, SHA-256 prefix of the English record, Brazilian Portuguese ("=" keeps the English)']
    rank = {key: n for n, key in enumerate(order)}
    for key in sorted(rows, key=lambda k: (rank.get(k, 1 << 30), k)):
        source, text = rows[key]
        lines.append(f'{key}\t{source}\t{"=" if text == "=" else escape(text)}')
    catalog_path(kind).parent.mkdir(parents=True, exist_ok=True)
    catalog_path(kind).write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')


def load_corpus():
    path = WORK / 'corpus.json'
    if not path.exists():
        sys.exit('run `ptbr.py extract` first')
    return json.loads(path.read_text(encoding='utf-8'))


# ---- commands ----

def cmd_extract(args):
    paths = default_paths()
    for name in ('game', 'update', 'dlc', 'base_image', 'tu6_image'):
        value = getattr(args, name, None)
        if value:
            paths[name] = Path(value)
    corpus = build_corpus(paths)
    WORK.mkdir(parents=True, exist_ok=True)
    (WORK / 'corpus.json').write_text(json.dumps(corpus, ensure_ascii=False, indent=0), encoding='utf-8')
    batches = WORK / 'batches'
    batches.mkdir(exist_ok=True)
    for old in batches.glob('*.json'):
        old.unlink()
    pending = []
    seen = set()
    catalogs = {kind: read_catalog(kind) for kind in KINDS}
    known = {}
    for kind, rows in catalogs.items():
        for key, (source, text) in rows.items():
            known[(kind, key)] = (source, text)
    for rec in corpus:
        row = known.get((rec['kind'], rec['key']))
        if row and row[0] == rec['source']:
            continue
        dedupe = (rec['kind'] if rec['kind'] != 'game_strings_dlc' else 'game_strings', rec['en'])
        if dedupe in seen:
            continue
        seen.add(dedupe)
        pending.append(rec)
    size = args.batch_chars
    batch, chars, index = [], 0, 0

    def flush():
        nonlocal batch, chars, index
        if batch:
            index += 1
            items = [{'kind': r['kind'], 'key': r['key'], 'en': r['en'], 'context': r['context'], 'pt_br': ''}
                     for r in batch]
            (batches / f'batch-{index:03d}.json').write_text(json.dumps(items, ensure_ascii=False, indent=1),
                                                            encoding='utf-8')
        batch, chars = [], 0

    last_kind = None
    for rec in pending:
        if (chars + len(rec['en']) > size or rec['kind'] != last_kind) and batch:
            flush()
        last_kind = rec['kind']
        batch.append(rec)
        chars += len(rec['en'])
    flush()
    print(f'corpus: {len(corpus)} records; pending unique texts: {len(pending)} in {index} batches under {batches}')


def cmd_merge(args):
    corpus = load_corpus()
    by_text = {}
    for rec in corpus:
        group = 'game_strings' if rec['kind'] == 'game_strings_dlc' else rec['kind']
        by_text.setdefault((group, rec['en']), []).append(rec)
    catalogs = {kind: read_catalog(kind) for kind in KINDS}
    merged = 0
    for file in args.files:
        for item in json.loads(Path(file).read_text(encoding='utf-8')):
            text = item.get('pt_br', '')
            if not text:
                continue
            target = next((r for r in corpus if r['kind'] == item['kind'] and r['key'] == item['key']), None)
            if target is None:
                print(f'skip unknown record {item["kind"]} {item["key"]}')
                continue
            group = 'game_strings' if target['kind'] == 'game_strings_dlc' else target['kind']
            for rec in by_text[(group, target['en'])]:
                existing = catalogs[rec['kind']].get(rec['key'])
                if existing and existing[0] == rec['source'] and rec is not target and not args.overwrite:
                    continue
                catalogs[rec['kind']][rec['key']] = (rec['source'], text)
                merged += 1
    order = {kind: [r['key'] for r in corpus if r['kind'] == kind] for kind in KINDS}
    for kind in KINDS:
        if catalogs[kind]:
            write_catalog(kind, catalogs[kind], order[kind])
    print(f'merged {merged} rows')


def font_chars(game):
    data = (game / 'Local' / 'en-US' / 'Crackdown_Font.abc').read_bytes()
    max_char = struct.unpack_from('>H', data, 20)[0]
    table = struct.unpack_from('>%dH' % (max_char + 1), data, 22)
    return {chr(c) for c in range(max_char + 1) if table[c]} | {'\n', '\r', ' '}


def tokens(text):
    """Positional printf conversions in order; named %tokens% and button tokens in any order."""
    found = PRINTF.findall(text)
    positional = [t for t in found if not t.endswith('%') or t == '%%']
    named = sorted(t for t in found if t.endswith('%') and t != '%%')
    return positional, named, sorted(BUTTON.findall(text))


def check_row(rec, text, glyphs):
    problems = []
    if text == '=':
        return problems
    if tokens(rec['en']) != tokens(text):
        problems.append(f'tokens {tokens(rec["en"])} -> {tokens(text)}')
    if rec['en'].count('\n') != text.count('\n') and rec['kind'] in ('subtitles', 'achievements'):
        problems.append('line breaks differ')
    if rec['kind'] in ('scenes', 'dlc_scenes', 'game_strings', 'game_strings_dlc') and rec['en'].count('\r\n') and not text.count('\n'):
        problems.append('line breaks dropped')
    if rec['en'][:1].isspace() != text[:1].isspace() or rec['en'][-1:].isspace() != text[-1:].isspace():
        problems.append('leading or trailing space differs')
    missing = {c for c in text if c not in glyphs}
    if missing:
        problems.append('no glyph for ' + ''.join(sorted(missing)))
    if EUROPEAN.search(text):
        problems.append(f'European Portuguese wording: {EUROPEAN.search(text).group(0)}')
    if rec['kind'] == 'achievements' and len(text.encode('utf-8')) > 200:
        problems.append('achievement text too long')
    return problems


def width_warning(rec, text):
    if text == '=' or rec['kind'] == 'subtitles':
        return None
    longest = max([len(rec['en'])] + [len(v) for k, v in rec['context'].items() if '-' in k and v])
    if len(rec['en']) <= 40 and len(text) > max(longest, 6) * 1.25 + 2:
        return f'{len(text)} chars vs longest shipped {longest}'
    return None


def cmd_check(args):
    """A filled batch file against the corpus, before it is merged."""
    corpus = load_corpus()
    glyphs = font_chars(default_paths()['game'])
    index = {(r['kind'], r['key']): r for r in corpus}
    errors = 0
    for file in args.files:
        items = json.loads(Path(file).read_text(encoding='utf-8'))
        for item in items:
            rec = index.get((item.get('kind'), item.get('key')))
            text = item.get('pt_br', '')
            if rec is None:
                print(f'ERROR {file}: unknown record {item.get("kind")} {item.get("key")}')
                errors += 1
                continue
            if not text:
                print(f'ERROR {item["key"]}: empty translation')
                errors += 1
                continue
            for problem in check_row(rec, text, glyphs):
                print(f'ERROR {item["key"]}: {problem}')
                errors += 1
            if args.width and (warning := width_warning(rec, text)):
                print(f'WIDTH {item["key"]}: {warning}: {text!r}')
    print(f'check: {errors} errors')
    return 1 if errors else 0


def cmd_validate(args):
    corpus = load_corpus()
    glyphs = font_chars(default_paths()['game'])
    index = {(r['kind'], r['key']): r for r in corpus}
    errors = warnings = 0
    for kind in KINDS:
        for key, (source, text) in read_catalog(kind).items():
            rec = index.get((kind, key))
            if rec is None:
                print(f'WARN {kind} {key}: not in the installed corpus')
                warnings += 1
                continue
            if rec['source'] != source:
                print(f'ERROR {kind} {key}: stale source {source}, English is now {rec["source"]}')
                errors += 1
                continue
            for problem in check_row(rec, text, glyphs):
                print(f'ERROR {kind} {key}: {problem}')
                errors += 1
            if args.width and (warning := width_warning(rec, text)):
                print(f'WIDTH {kind} {key}: {warning}: {text!r}')
                warnings += 1
    print(f'validate: {errors} errors, {warnings} warnings')
    return 1 if errors else 0


def coverage(corpus):
    catalogs = {kind: read_catalog(kind) for kind in KINDS}
    table = OrderedDict()
    for rec in corpus:
        row = table.setdefault((rec['kind'], rec['build']), Counter())
        row['records'] += 1
        entry = catalogs[rec['kind']].get(rec['key'])
        if entry is None:
            row['invariant' if rec['invariant'] else 'missing'] += 1
        elif entry[0] != rec['source']:
            row['stale'] += 1
        elif entry[1] == '=':
            row['kept'] += 1
        else:
            row['translated'] += 1
    return table


def cmd_coverage(args):
    corpus = load_corpus()
    total = Counter()
    print(f'{"kind":18} {"build":5} {"records":>7} {"translated":>10} {"kept":>5} {"invariant":>9} {"missing":>7} '
          f'{"stale":>5} {"done":>6}')
    for (kind, build), row in coverage(corpus).items():
        total.update(row)
        done = (row['translated'] + row['kept'] + row['invariant']) / row['records'] * 100
        print(f'{kind:18} {build:5} {row["records"]:7} {row["translated"]:10} {row["kept"]:5} {row["invariant"]:9} '
              f'{row["missing"]:7} {row["stale"]:5} {done:5.1f}%')
    done = (total['translated'] + total['kept'] + total['invariant']) / max(1, total['records']) * 100
    print(f'{"total":24} {total["records"]:7} {total["translated"]:10} {total["kept"]:5} {total["invariant"]:9} '
          f'{total["missing"]:7} {total["stale"]:5} {done:5.1f}%')
    if args.json:
        write_inventory(Path(args.json), corpus)
    return 1 if args.strict and (total['missing'] or total['stale']) else 0


# How each catalog reaches the player, and how far that is proven without running the game. "headless" means a test
# reads the delivered file through the same code the port runs; "runtime" needs the manual session.
DELIVERY = {
    'game_strings': ('GameStrings.str in the pt-BR game folder linked over Local\\en-US', 'headless'),
    'game_strings_dlc': ('GameStrings_DLC.str in the pt-BR update folder linked over update:\\Local\\en-US', 'headless'),
    'subtitles': ('Subtitle.xzp in the pt-BR game folder', 'headless'),
    'scenes': ('XUIFrontEnd\\Scene.xzp in the pt-BR game folder (base scenes, string tables)', 'headless'),
    'dlc_scenes': ('Free-For-All Local\\en-US\\XUIFrontEnd\\Scene_CommonDLC.xzp served on the package device by the DLC '
                   'check hook, with a Digest2.txt carrying its MD5', 'headless'),
    'credits': ('credits_*.html in both Scene.xzp copies; music legal phrases replaced word-bounded', 'headless'),
    'achievements': ('runtime achievement catalog translated in place on the first language query (title list, '
                     'notification label, overlay); launcher reads the XDBF and translates', 'runtime'),
    'glossary': ('terminology reference, not delivered', 'n/a'),
}
SURFACES = [
    {'surface': 'achievement notification heading', 'source': 'SDK patch 0180 SetAchievementToastHeading',
     'status': 'implemented; runtime unbuilt'},
    {'surface': 'subtitles default', 'source': 'guest default flag is 0 (on) because XGetGameRegion is 0xFFFF; a saved '
     'profile choice wins', 'status': 'no change needed (static analysis, TU6)'},
    {'surface': 'images with English text (DLC logos, menu art)', 'source': 'not translated', 'status': 'English'},
    {'surface': 'voices', 'source': 'original English voices by design', 'status': 'English'},
    {'surface': 'titles in the Zeroes typeface', 'source': 'scene string tables', 'status': 'width not audited (font '
     'not available)'},
]


def write_inventory(path, corpus):
    catalogs = {kind: read_catalog(kind) for kind in KINDS}
    kinds = OrderedDict()
    kept = []
    for (kind, build), row in coverage(corpus).items():
        entry = kinds.setdefault(kind, {'delivery': DELIVERY.get(kind, ('', 'unknown'))[0],
                                        'verified': DELIVERY.get(kind, ('', 'unknown'))[1], 'builds': {}})
        entry['builds'][build] = dict(row)
    for rec in corpus:
        found = catalogs[rec['kind']].get(rec['key'])
        if found and found[0] == rec['source'] and found[1] == '=':
            kept.append({'kind': rec['kind'], 'key': rec['key'], 'en': rec['en']})
    fit_path = WORK / 'text_fit.json'
    fit = None
    if fit_path.exists():
        rows = json.loads(fit_path.read_text(encoding='utf-8'))
        fit = dict(Counter(r['status'] for r in rows))
        fit['overflow_keys'] = sorted({r['key'] for r in rows if r['status'] == 'overflow'})
    inventory = {'catalogs': kinds, 'kept': kept, 'text_fit': fit, 'surfaces': SURFACES}
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(inventory, ensure_ascii=False, indent=1), encoding='utf-8')
    print(f'inventory: {path} ({len(kept)} kept records)')


def applied(kind, rec_key, source, catalogs):
    entry = catalogs[kind].get(rec_key)
    if entry and entry[0] == source and entry[1] != '=':
        return entry[1]
    return None


def cmd_generate(args):
    paths = default_paths()
    catalogs = {kind: read_catalog(kind) for kind in KINDS}
    out = WORK / 'generated'
    out.mkdir(parents=True, exist_ok=True)
    for kind, folder, name in (('game_strings', paths['game'], 'GameStrings.str'),
                               ('game_strings_dlc', paths['update'], 'GameStrings_DLC.str')):
        if folder is None:
            continue
        table = ct.read_str((folder / 'Local' / 'en-US' / name).read_bytes())
        table.strings = [applied(kind, n, ct.fingerprint(s), catalogs) or s for n, s in zip(table.names, table.strings)]
        (out / name).write_bytes(ct.write_str(table))
    version, files = ct.read_xzp((paths['game'] / 'Local' / 'en-US' / 'Subtitle.xzp').read_bytes())
    new_files = []
    for name, payload in files:
        replacements = {}
        for n, dialog in enumerate(ct.read_subtitles(payload)):
            en = unxml(dialog.text)
            text = applied('subtitles', f'{name}|{dialog.key}|{n}', ct.fingerprint(en), catalogs)
            if text is not None:
                replacements[n] = toxml(text)
        new_files.append((name, ct.write_subtitles(payload, replacements)))
    (out / 'Subtitle.xzp').write_bytes(ct.write_xzp(version, new_files))
    print(f'generated under {out}')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='command', required=True)
    extract = sub.add_parser('extract')
    for name in ('game', 'update', 'dlc', 'base_image', 'tu6_image'):
        extract.add_argument('--' + name.replace('_', '-'), dest=name)
    extract.add_argument('--batch-chars', type=int, default=6000)
    merge = sub.add_parser('merge')
    merge.add_argument('files', nargs='+')
    merge.add_argument('--overwrite', action='store_true')
    validate = sub.add_parser('validate')
    validate.add_argument('--width', action='store_true')
    cov = sub.add_parser('coverage')
    cov.add_argument('--strict', action='store_true')
    cov.add_argument('--json', help='also write the machine-readable inventory to this path')
    sub.add_parser('generate')
    check = sub.add_parser('check')
    check.add_argument('files', nargs='+')
    check.add_argument('--width', action='store_true')
    args = parser.parse_args()
    handler = {'extract': cmd_extract, 'merge': cmd_merge, 'check': cmd_check, 'validate': cmd_validate, 'coverage': cmd_coverage,
               'generate': cmd_generate}[args.command]
    sys.exit(handler(args) or 0)


if __name__ == '__main__':
    main()
