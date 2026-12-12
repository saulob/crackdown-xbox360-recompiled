"""Writes packaging/fonts/NotoSansCJKjp-Regular-Subset.otf from the upstream Noto Sans CJK JP 2.004 Regular.

The overlays (online notices, achievement toasts) need Japanese, Korean and Traditional Chinese text on every platform.
The subset keeps Latin, kana, the JIS X 0208 kanji and the rest of Dear ImGui's Japanese set, the Big5 level 1
characters, the KS X 1001 Hangul and every character of src/online_refusal_text.cpp. Needs fontTools.

  python tools/make-cjk-font.py <path to NotoSansCJKjp-Regular.otf>

Source: https://github.com/notofonts/noto-cjk/raw/Sans2.004/Sans/OTF/Japanese/NotoSansCJKjp-Regular.otf
"""
import hashlib
import pathlib
import re
import sys
import urllib.parse

from fontTools import subset

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOURCE_SHA256 = '68a3fc98800b2a27b371f2fb79991daf3633bd89309d4ffaa6946fd587f375b5'
OUTPUT = ROOT / 'packaging' / 'fonts' / 'NotoSansCJKjp-Regular-Subset.otf'
RANGES = [
    (0x0020, 0x007E), (0x00A0, 0x024F), (0x2000, 0x206F), (0x20A0, 0x20CF), (0x2100, 0x218F), (0x2190, 0x21FF),
    (0x2460, 0x24FF), (0x25A0, 0x25FF), (0x3000, 0x30FF), (0x3130, 0x318F), (0x31F0, 0x31FF), (0xF900, 0xFAFF),
    (0xFF00, 0xFFEF),
]
# Kanji of Dear ImGui's Japanese set (what the overlays drew with MS Gothic on Windows) outside JIS X 0208.
IMGUI_JAPANESE_EXTRA = [0x537D, 0x5861, 0x7DD6, 0x90DE, 0x985A]


def double_byte_set(codec: str, leads: range, trails: range) -> set[str]:
    chars = set()
    for lead in leads:
        for trail in trails:
            try:
                chars.update(bytes([lead, trail]).decode(codec))
            except UnicodeDecodeError:
                pass
    return chars


def notice_characters() -> set[str]:
    source = (ROOT / 'src' / 'online_refusal_text.cpp').read_text(encoding='utf-8')
    chars = set()
    for literal in re.findall(r'"((?:[^"\\]|\\.)*)"', source):
        quoted = re.sub(r'\\x([0-9A-Fa-f]{2})', lambda m: '%' + m.group(1), literal)
        try:
            chars.update(urllib.parse.unquote(quoted, encoding='utf-8', errors='strict'))
        except UnicodeDecodeError:
            pass
    return {c for c in chars if ord(c) > 0xFF}


def unicodes() -> list[int]:
    chars = {chr(c) for first, last in RANGES for c in range(first, last + 1)}
    chars |= double_byte_set('euc_jp', range(0xB0, 0xF5), range(0xA1, 0xFF))
    chars |= double_byte_set('big5', range(0xA4, 0xC7), range(0x40, 0xFF))
    chars |= {c for c in double_byte_set('euc_kr', range(0xB0, 0xC9), range(0xA1, 0xFF)) if 0xAC00 <= ord(c) <= 0xD7A3}
    chars |= {chr(c) for c in IMGUI_JAPANESE_EXTRA}
    chars |= notice_characters()
    return sorted(ord(c) for c in chars)


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    source = pathlib.Path(sys.argv[1])
    digest = hashlib.sha256(source.read_bytes()).hexdigest()
    if digest != SOURCE_SHA256:
        print(f'{source} is not Noto Sans CJK JP 2.004 Regular (SHA-256 {digest})')
        return 1
    options = subset.Options()
    options.name_IDs = ['*']
    options.notdef_outline = True
    font = subset.load_font(str(source), options)
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=unicodes())
    subsetter.subset(font)
    OUTPUT.parent.mkdir(parents=True, exist_ok=True)
    subset.save_font(font, str(OUTPUT), options)
    print(f'{OUTPUT} ({OUTPUT.stat().st_size} bytes)')
    return 0


if __name__ == '__main__':
    sys.exit(main())
