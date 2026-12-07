"""Readers and writers for Crackdown's localized text containers.

GameStrings.str (LSB2, little-endian): a 0x24-byte header, then a string section (size, count, count entries of
u16 id and u32 UTF-16 offset in characters, an 0xFFFF sentinel holding the character total, the UTF-16LE pool and one
more NUL), the
name section (ASCII IDS_ names) and a comment section. Only the string section changes size; the header's offsets of
the two sections after it follow.

XZP (XUIZ, big-endian): a file table (size, offset, UTF-16BE name) and the data. XUS (XUIS, big-endian): value/key
pairs of length-prefixed UTF-16BE strings. Subtitle files are UTF-8 XML with one <dialog> per line.
"""
import hashlib
import re
import struct
from dataclasses import dataclass, field


def fingerprint(text):
    return hashlib.sha256(text.encode('utf-8')).hexdigest()[:16]


# ---- GameStrings.str ----

@dataclass
class StringTable:
    header: bytes
    ids: list
    strings: list
    names: list
    tail: bytes  # name and comment sections, unchanged


def read_str(data):
    if data[:4] != b'LSB2':
        raise ValueError('not an LSB2 string table')
    header = data[:0x24]
    section_a, section_b = struct.unpack_from('<II', data, 0x14)
    if section_a != 0x24:
        raise ValueError('unexpected string section offset')
    size, count = struct.unpack_from('<II', data, section_a)
    if section_a + size != section_b:
        raise ValueError('string section size does not reach the name section')
    entries = [struct.unpack_from('<HI', data, section_a + 8 + i * 6) for i in range(count)]
    sentinel_id, total = struct.unpack_from('<HI', data, section_a + 8 + count * 6)
    if sentinel_id != 0xFFFF:
        raise ValueError('missing sentinel entry')
    pool_start = section_a + 8 + (count + 1) * 6
    pool = data[pool_start:section_b]
    if len(pool) != total * 2 + 2 or pool[-2:] != b'\0\0':
        raise ValueError('pool size does not match the sentinel')
    strings = []
    for _, offset in entries:
        end = offset
        while pool[end * 2:end * 2 + 2] != b'\0\0':
            end += 1
        strings.append(pool[offset * 2:end * 2].decode('utf-16-le'))
    name_size, name_count = struct.unpack_from('<II', data, section_b)
    if name_count != count:
        raise ValueError('name and string counts differ')
    name_entries = [struct.unpack_from('<HHI', data, section_b + 8 + i * 8) for i in range(name_count)]
    name_pool = section_b + 8 + name_count * 8
    names = []
    for index, _, offset in name_entries:
        p = name_pool + offset
        names.append(data[p:data.index(b'\0', p)].decode('ascii'))
    return StringTable(header, [e[0] for e in entries], strings, names, data[section_b:])


def write_str(table):
    pool = bytearray()
    offsets = []
    for text in table.strings:
        offsets.append(len(pool) // 2)
        pool += text.encode('utf-16-le') + b'\0\0'
    entries = b''.join(struct.pack('<HI', i, o) for i, o in zip(table.ids, offsets))
    entries += struct.pack('<HI', 0xFFFF, len(pool) // 2)
    pool += b'\0\0'
    section = struct.pack('<II', 8 + len(entries) + len(pool), len(table.ids)) + entries + bytes(pool)
    header = bytearray(table.header)
    old_b, old_c = struct.unpack_from('<II', header, 0x18)
    new_b = 0x24 + len(section)
    struct.pack_into('<II', header, 0x18, new_b, old_c - old_b + new_b)
    return bytes(header) + section + table.tail


# ---- XZP ----

def read_xzp(data):
    if data[:4] != b'XUIZ':
        raise ValueError('not an XUIZ archive')
    version, total, zero, table_size, count = struct.unpack_from('>IIIIH', data, 4)
    p = 0x16
    entries = []
    for _ in range(count):
        size, offset, length = struct.unpack_from('>IIB', data, p)
        p += 9
        name = data[p:p + length * 2].decode('utf-16-be')
        p += length * 2
        entries.append((name, offset, size))
    base = 0x16 + table_size
    files = [(name, data[base + offset:base + offset + size]) for name, offset, size in entries]
    return version, files


def write_xzp(version, files):
    table = bytearray()
    offset = 0
    for name, payload in files:
        encoded = name.encode('utf-16-be')
        table += struct.pack('>IIB', len(payload), offset, len(name)) + encoded
        offset += len(payload)
    body = b''.join(payload for _, payload in files)
    total = 0x16 + len(table) + len(body)
    return b'XUIZ' + struct.pack('>IIIIH', version, total, 0, len(table), len(files)) + bytes(table) + body


# ---- XUS ----

def read_xus(data):
    if data[:4] != b'XUIS':
        raise ValueError('not an XUIS string table')
    version, size, count = struct.unpack_from('>HIH', data, 4)
    p = 12
    pairs = []
    for _ in range(count):
        values = []
        for _ in range(2):
            length = struct.unpack_from('>H', data, p)[0]
            values.append(data[p + 2:p + 2 + length * 2].decode('utf-16-be'))
            p += 2 + length * 2
        pairs.append((values[1], values[0]))  # (key, value)
    return version, pairs


def write_xus(version, pairs):
    body = bytearray()
    for key, value in pairs:
        for text in (value, key):
            body += struct.pack('>H', len(text)) + text.encode('utf-16-be')
    return b'XUIS' + struct.pack('>HIH', version, 12 + len(body), len(pairs)) + bytes(body)


# ---- XDBF achievements (big-endian) ----

def read_xdbf_achievements(image, language=1):
    """[(id, label, description, unachieved, gamerscore)] of the first XDBF in a loaded title image."""
    base = image.find(b'XDBF')
    if base < 0:
        raise ValueError('no XDBF in the image')
    version, table_len, count, free_len, free_count = struct.unpack_from('>IIIII', image, base + 4)
    data_start = base + 24 + table_len * 18 + free_len * 8
    entries = {}
    for i in range(count):
        section, entry_id, offset, size = struct.unpack_from('>HQII', image, base + 24 + i * 18)
        entries[(section, entry_id)] = image[data_start + offset:data_start + offset + size]
    strings = {}
    table = entries.get((3, language))
    if table is None or table[:4] != b'XSTR':
        raise ValueError(f'no string table for language {language}')
    n = struct.unpack_from('>H', table, 12)[0]
    p = 14
    for _ in range(n):
        sid, length = struct.unpack_from('>HH', table, p)
        strings[sid] = table[p + 4:p + 4 + length].decode('utf-8')
        p += 4 + length
    xach = entries.get((1, 0x58414348))
    if xach is None:
        raise ValueError('no achievements')
    n = struct.unpack_from('>H', xach, 12)[0]
    out = []
    for i in range(n):
        aid, label, desc, unach, image_id, score = struct.unpack_from('>HHHHIH', xach, 14 + i * 36)
        out.append((aid, strings.get(label, ''), strings.get(desc, ''), strings.get(unach, ''), score))
    return out


# ---- Subtitle XML ----

DIALOG = re.compile(r'(<dialog\b[^>]*>)((?:<!--.*?-->)?)(.*?)(</dialog>)', re.S)
LOC_ID = re.compile(r'_locID_text="([^"]+)"')


@dataclass
class Dialog:
    key: str
    start: str
    end: str
    text: str


def read_subtitles(data):
    text = data.decode('utf-8-sig')
    dialogs = []
    for n, match in enumerate(DIALOG.finditer(text)):
        loc = LOC_ID.search(match.group(2))
        start = re.search(r'start="([^"]*)"', match.group(1))
        end = re.search(r'end="([^"]*)"', match.group(1))
        dialogs.append(Dialog(loc.group(1) if loc else f'#{n}', start.group(1) if start else '',
                              end.group(1) if end else '', match.group(3)))
    return dialogs


def write_subtitles(data, replacements):
    """`replacements[n]` is the new inner text of the n-th dialog (XML-escaped already), or None to keep it."""
    bom = data.startswith(b'\xef\xbb\xbf')
    text = data.decode('utf-8-sig')
    counter = iter(range(1 << 30))

    def swap(match):
        n = next(counter)
        new = replacements.get(n)
        return match.group(0) if new is None else match.group(1) + match.group(2) + new + match.group(4)

    out = DIALOG.sub(swap, text)
    return (b'\xef\xbb\xbf' if bom else b'') + out.encode('utf-8')
