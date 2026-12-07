"""The English Text of XUR v5 scene elements, for scenes whose English string table ships empty.

An element starts with its class (index into STRN), a flags byte with bit 0 set, the property count and a block of
XuiElement properties (bit 0: Id). A control or text element follows with its own block, whose Text property is an
STRN index. Validated against the base game's en-US XUS tables: 1202 of 1216 Text records agree; the rest are numeric
placeholders and the three skin_default menu bar labels, which the caller takes from the base table.
"""
import struct

ELEMENT = {0: 2, 1: 4, 2: 4, 3: 4, 4: 4, 5: 4, 6: 4, 7: 4, 8: 4, 9: 1, 10: 4, 11: 1, 12: 1, 13: 4, 14: 1}
CONTROL = {0: 2, 1: 2, 2: 1, 3: 1, 4: 2, 5: 2, 6: 2, 7: 2, 8: 2, 9: 2}
TEXT = {0: 2, 1: 4, 2: 4, 3: 4, 4: 2, 5: 4, 6: 4}
NON_CONTROL = {'XuiText', 'XuiImage', 'XuiFigure', 'XuiCanvas', 'XuiVisual', 'XuiGroup', 'XuiSound', 'XuiSoundXAudio',
               'XuiVideo', 'XuiTextPresenter', 'XuiImagePresenter', 'XuiNineGrid', 'XuiHtmlPresenter'}


class Element:
    def __init__(self, cls, ident, width, height, text):
        self.cls, self.id, self.width, self.height, self.text = cls, ident, width, height, text


def sections(xur):
    if xur[:4] != b'XUIB':
        raise ValueError('not a XUR scene')
    count = struct.unpack_from('>H', xur, 0x12)[0]
    flags = struct.unpack_from('>I', xur, 8)[0]
    table = 0x14 + (0x28 if flags & 1 else 0)
    out = {}
    for i in range(count):
        tag, offset, size = struct.unpack_from('>4sII', xur, table + i * 12)
        out[tag] = (offset, size)
    return out


def strings(xur, secs):
    offset, size = secs[b'STRN']
    p, out = offset, ['']
    while p < offset + size:
        n = struct.unpack_from('>H', xur, p)[0]
        out.append(xur[p + 2:p + 2 + n * 2].decode('utf-16-be'))
        p += 2 + n * 2
    return out


def _block(data, p, sizes):
    head = data[p]
    if head == 0:
        return p + 1, 0, {}
    n = head & 7
    count = (head >> 3) + 1
    mask = int.from_bytes(data[p + 1:p + 1 + n], 'big')
    if bin(mask).count('1') != count:
        return None
    p += 1 + n
    values = {}
    for bit in range(n * 8):
        if mask >> bit & 1:
            size = sizes.get(bit)
            if size is None:
                return None
            values[bit] = data[p:p + size]
            p += size
    return p, count, values


def elements(xur):
    secs = sections(xur)
    strs = strings(xur, secs)
    offset, size = secs[b'DATA']
    data = xur[offset:offset + size]
    out = []
    for p in range(0, len(data) - 8):
        cls = struct.unpack_from('>H', data, p)[0]
        if not 0 < cls < len(strs) or data[p + 2] & 1 == 0 or data[p + 2] > 7:
            continue
        total = struct.unpack_from('>H', data, p + 3)[0]
        if not 0 < total < 64:
            continue
        found = _block(data, p + 5, ELEMENT)
        if not found or 0 not in found[2]:
            continue
        q, used, values = found
        ident = struct.unpack('>H', values[0])[0]
        if not 0 < ident < len(strs):
            continue
        width = struct.unpack('>f', values[1])[0] if 1 in values else None
        height = struct.unpack('>f', values[2])[0] if 2 in values else None
        name = strs[cls]
        sizes = TEXT if name in NON_CONTROL or name.startswith('XuiText') else CONTROL
        bit = 0 if sizes is TEXT else 8
        text = None
        if used < total:
            found = _block(data, q, sizes)
            if found and bit in found[2]:
                index = struct.unpack('>H', found[2][bit])[0]
                if index < len(strs):
                    text = strs[index]
        out.append(Element(name, strs[ident], width, height, text))
    return out


def texts_by_key(xur, keys):
    """Element for each `A.B.C.Text` key: the path's ids matched in document order. None when unresolved."""
    elems = elements(xur)
    result = {}
    for key in keys:
        if not key.endswith('.Text'):
            continue
        i, found = 0, None
        for part in key[:-5].split('.'):
            while i < len(elems) and elems[i].id != part:
                i += 1
            if i == len(elems):
                found = None
                break
            found = elems[i]
            i += 1
        result[key] = found
    return result


def string_table(xur):
    return set(strings(xur, sections(xur)))
