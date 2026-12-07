#!/usr/bin/env python3
"""Lists the launcher and overlay strings that have no Brazilian Portuguese row in src/launcher_l10n.cpp.

A candidate is a C++ string literal in the files below that reads as player-facing English (a word of two or more
letters), outside log calls, includes, setting keys and identifiers. Adjacent literals are joined, as the compiler joins
them. A review aid, not a gate: product names, file formats, report payloads and diagnostic detail stay English and
are listed too. `--json FILE` writes the list for translation.
"""
import argparse
import json
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
FILES = ['src/launcher.cpp', 'src/launcher_pages.h', 'src/launcher_content_page.cpp', 'src/launcher_achievements_page.cpp',
         'src/launcher_bug_report_ui.h', 'src/launcher_bug_report.cpp', 'src/binding_editor.cpp', 'src/cheats.h',
         'src/cheats.cpp', 'src/cheat_menu_rules.h', 'src/cheat_menu_overlay.cpp', 'src/achievements_overlay.cpp',
         'src/language_setting.h', 'src/game_files.cpp', 'src/content_install.cpp', 'src/dlc.cpp', 'src/title_update.cpp',
         'src/free_aim_rules.h', 'src/getting_busy.h', 'src/aspect_ratio.h', 'src/frame_rate.cpp', 'src/keybinds.h',
         'src/presentation_setting.h', 'src/renderer_setting.h', 'src/multisampling.h', 'src/internal_render_scale.h',
         'src/launcher_startup.h', 'src/launcher_quit.h', 'src/save_generation.cpp', 'src/privacy.cpp',
         'src/graphics_adapters.cpp', 'src/launcher_transition.h', 'src/update_config.cpp']
LITERAL = re.compile(r'(?<![A-Za-z0-9_])(?:u8)?"((?:[^"\\\n]|\\.)*)"')
SKIP_LINE = re.compile(r'REXLOG|#include|REX_SETTING|static_assert|\bCHECK\(|SettingText\(|ImGui::Begin\("|PushID|'
                       r'Get(Bool|Int)?\(k|\bkey\b\s*==|extern "C"')
WORD = re.compile(r'[A-Za-z]{2,}')


def decode(literal):
    out = bytearray()
    i = 0
    raw = literal.encode('utf-8')
    while i < len(raw):
        c = raw[i]
        if c == 0x5C and i + 1 < len(raw):
            n = chr(raw[i + 1])
            if n == 'x':
                j = i + 2
                while j < len(raw) and chr(raw[j]) in '0123456789abcdefABCDEF':
                    j += 1
                out.append(int(raw[i + 2:j], 16) & 0xFF)
                i = j
                continue
            out += {'n': b'\n', 't': b'\t', 'r': b'\r', '"': b'"', '\\': b'\\', "'": b"'"}.get(n, n.encode())
            i += 2
            continue
        out.append(c)
        i += 1
    return out.decode('utf-8', 'replace')


def literals(text):
    """(line, joined literal) for each run of adjacent literals."""
    out = []
    pos = 0
    while True:
        m = LITERAL.search(text, pos)
        if not m:
            return out
        parts = [m.group(1)]
        end = m.end()
        while True:
            nxt = re.match(r'\s*(?:u8)?"((?:[^"\\\n]|\\.)*)"', text[end:])
            if not nxt:
                break
            parts.append(nxt.group(1))
            end += nxt.end()
        line_start = text.rfind('\n', 0, m.start()) + 1
        line_end = text.find('\n', m.start())
        out.append((text[line_start:line_end], ''.join(parts), text.count('\n', 0, m.start()) + 1))
        pos = end


def table_keys():
    text = (REPO / 'src' / 'launcher_l10n.cpp').read_text(encoding='utf-8')
    body = text[text.index('kTable = {'):text.index('return kTable;')]
    keys = set()
    for m in re.finditer(r'\{((?:\s*"(?:[^"\\]|\\.)*")+)\s*,', body):
        keys.add(decode(''.join(re.findall(r'"((?:[^"\\]|\\.)*)"', m.group(1)))))
    return keys


def user_facing(s):
    if not WORD.search(s) or len(s) < 2:
        return False
    if re.fullmatch(r'[a-z0-9_.\-]+', s) or re.fullmatch(r'[A-Za-z0-9_]+\.[a-z]{2,4}', s):
        return False  # setting keys, identifiers, file names
    if '##' in s and not s.split('##')[0].strip():
        return False
    if re.search(r'^[a-z]+_[a-z_]+$|\\\\|^[A-Za-z]:/|https?://|\.(toml|txt|png|dds|exe|zip|log|ini|xex)\b', s):
        return False
    return True


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--json')
    args = parser.parse_args()
    keys = table_keys()
    missing = {}
    for name in FILES:
        path = REPO / name
        if not path.exists():
            continue
        for line, literal, number in literals(path.read_text(encoding='utf-8')):
            if SKIP_LINE.search(line):
                continue
            s = decode(literal)
            if user_facing(s) and s not in keys and s.split('##')[0] not in keys:
                missing.setdefault(s, f'{name}:{number}')
    for s, where in missing.items():
        print(f'{where}\t{s!r}')
    print(f'{len(keys)} rows; {len(missing)} candidate strings without a row')
    if args.json:
        Path(args.json).write_text(json.dumps([{'where': w, 'en': s, 'pt_br': ''} for s, w in missing.items()],
                                              ensure_ascii=False, indent=1), encoding='utf-8')
    return 0


if __name__ == '__main__':
    sys.exit(main())
