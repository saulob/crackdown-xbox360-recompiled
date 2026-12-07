"""Text-fit audit of the Brazilian Portuguese scene text against the XUR element widths.

The XUI labels use Arial Unicode (vfs://xarialuni.ttf); its advance widths come from the installed ARIALUNI.TTF. The
point size is not in the scene (it is in the skin), so it is estimated from the element height and capped so the
English text fits, as it does in the shipped game. A translation is reported when, at that size, it is wider than its
element on one line, or (for a multi-line element) when one of its words is.

    python tools/localization/text_fit.py --game game/assets [--dlc <Free-For-All folder>] --font <ARIALUNI.TTF>
        --out out/localization/pt-BR/text_fit.json
"""
import argparse
import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import crackdown_text as ct  # noqa: E402
import xur  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
CATALOG = os.path.join(HERE, '..', '..', 'localization', 'pt-BR')


class Font:
    def __init__(self, path):
        data = open(path, 'rb').read()
        count = struct.unpack_from('>H', data, 4)[0]
        tables = {}
        for i in range(count):
            tag, _, offset, length = struct.unpack_from('>4sIII', data, 12 + 16 * i)
            tables[tag] = (offset, length)
        head = tables[b'head'][0]
        self.units = struct.unpack_from('>H', data, head + 18)[0]
        hhea = tables[b'hhea'][0]
        metrics = struct.unpack_from('>H', data, hhea + 34)[0]
        hmtx = tables[b'hmtx'][0]
        self.advance = [struct.unpack_from('>H', data, hmtx + 4 * i)[0] for i in range(metrics)]
        self.cmap = self._cmap(data, tables[b'cmap'][0])

    @staticmethod
    def _cmap(data, base):
        count = struct.unpack_from('>H', data, base + 2)[0]
        for i in range(count):
            platform, encoding, offset = struct.unpack_from('>HHI', data, base + 4 + 8 * i)
            if (platform, encoding) in ((3, 1), (0, 3)):
                sub = base + offset
                if struct.unpack_from('>H', data, sub)[0] == 4:
                    return Font._format4(data, sub)
        raise ValueError('no format 4 Unicode cmap')

    @staticmethod
    def _format4(data, sub):
        segments = struct.unpack_from('>H', data, sub + 6)[0] // 2
        ends = struct.unpack_from(f'>{segments}H', data, sub + 14)
        starts = struct.unpack_from(f'>{segments}H', data, sub + 16 + 2 * segments)
        deltas = struct.unpack_from(f'>{segments}h', data, sub + 16 + 4 * segments)
        range_at = sub + 16 + 6 * segments
        ranges = struct.unpack_from(f'>{segments}H', data, range_at)
        table = {}
        for s in range(segments):
            for code in range(starts[s], ends[s] + 1):
                if code == 0xFFFF:
                    continue
                if ranges[s] == 0:
                    glyph = (code + deltas[s]) & 0xFFFF
                else:
                    at = range_at + 2 * s + ranges[s] + 2 * (code - starts[s])
                    glyph = struct.unpack_from('>H', data, at)[0]
                    if glyph:
                        glyph = (glyph + deltas[s]) & 0xFFFF
                table[code] = glyph
        return table

    def width(self, text, size):
        total = 0
        for ch in text:
            glyph = self.cmap.get(ord(ch), 0)
            total += self.advance[min(glyph, len(self.advance) - 1)]
        return total * size / self.units


def catalog(name):
    rows = {}
    with open(os.path.join(CATALOG, name), encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            key, _, value = line.split('\t')
            rows[key] = value
    return rows


def unescape(text):
    return text.replace('\\r\\n', '\n').replace('\\n', '\n').replace('\r\n', '\n')


def archive_xurs(path):
    version, files = ct.read_xzp(open(path, 'rb').read())
    items = files.items() if isinstance(files, dict) else files
    return {str(n).replace('\\', '/').split('/')[-1].lower(): b for n, b in items if str(n).lower().endswith('.xur')}


def audit(font, xurs, rows, english, source):
    results = []
    by_scene = {}
    for key in rows:
        scene, _, path = key.partition('|')
        by_scene.setdefault(scene, []).append(path)
    for scene, paths in sorted(by_scene.items()):
        data = xurs.get(scene.replace('\\', '/').split('/')[-1].lower().replace('.xus', '.xur'))
        if data is None:
            for path in paths:
                results.append({'source': source, 'key': f'{scene}|{path}', 'status': 'no_scene'})
            continue
        found = xur.texts_by_key(data, paths)
        for path in paths:
            key = f'{scene}|{path}'
            pt = rows[key]
            en = english.get(key)
            if pt == '=' or en is None:
                continue
            element = found.get(path)
            if element is None or not element.width:
                results.append({'source': source, 'key': key, 'status': 'no_element'})
                continue
            width, height = element.width, element.height or 0.0
            en_lines = unescape(en).split('\n')
            pt_lines = unescape(pt).split('\n')
            size = max(12.0, min(28.0, height * 0.6 / max(1, len(en_lines)))) if height else 20.0
            en_wide = max(font.width(line, size) for line in en_lines)
            if en_wide > width * 0.98:
                size *= width * 0.98 / en_wide
                en_wide = max(font.width(line, size) for line in en_lines)
            multiline = height >= size * 2.4 * max(1, len(en_lines))
            if multiline:
                measured = max(font.width(word, size) for line in pt_lines for word in line.split() or [''])
            else:
                measured = max(font.width(line, size) for line in pt_lines)
            results.append({
                'source': source, 'key': key, 'class': element.cls, 'width': round(width, 1),
                'height': round(height, 1), 'size': round(size, 1), 'multiline': multiline,
                'english_fill': round(en_wide / width, 3), 'portuguese_fill': round(measured / width, 3),
                'status': 'overflow' if measured > width else 'fits', 'en': en, 'pt': pt})
    return results


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--game', required=True)
    parser.add_argument('--dlc')
    parser.add_argument('--font', required=True)
    parser.add_argument('--corpus', default=os.path.join(HERE, '..', '..', 'out', 'localization', 'pt-BR', 'corpus.json'))
    parser.add_argument('--out', required=True)
    args = parser.parse_args()
    font = Font(args.font)
    corpus = json.load(open(args.corpus, encoding='utf-8'))
    records = corpus if isinstance(corpus, list) else corpus.get('records', [])
    english = {(r['kind'], r['key']): r['en'] for r in records if isinstance(r, dict)}
    results = []
    base = archive_xurs(os.path.join(args.game, 'XUIFrontEnd', 'Scene.xzp'))
    rows = catalog('scenes.tsv')
    results += audit(font, base, rows, {k: v for (kind, k), v in english.items() if kind == 'scenes'}, 'base')
    if args.dlc:
        dlc = archive_xurs(os.path.join(args.dlc, 'XUIFrontEnd', 'Scene_CommonDLC.xzp'))
        rows = catalog('dlc_scenes.tsv')
        results += audit(font, dlc, rows, {k: v for (kind, k), v in english.items() if kind == 'dlc_scenes'},
                         'free_for_all')
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, 'w', encoding='utf-8') as f:
        json.dump(results, f, ensure_ascii=False, indent=1)
    counts = {}
    for r in results:
        counts[r['status']] = counts.get(r['status'], 0) + 1
    print(json.dumps(counts))
    for r in sorted((r for r in results if r['status'] == 'overflow'), key=lambda r: -r['portuguese_fill']):
        print(f"{r['portuguese_fill']:.2f} (en {r['english_fill']:.2f}) {r['key']} [{r['class']} {r['width']}x{r['height']}"
              f" ~{r['size']}px] {r['pt']!r}")


if __name__ == '__main__':
    main()
