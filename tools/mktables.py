#!/usr/bin/env python3
# frank-video — the video decoder's code tables (src/mpeg/mpv_tables.h), made
# out of pl_mpeg's bit trees: a code is found with one look-up.
#   tools/mktables.py path/to/pl_mpeg.h > src/mpeg/mpv_tables.h
#
# Copyright (c) 2026 Mikhail Matveev <xtreme@rh1.tech>
# SPDX-License-Identifier: GPL-3.0-or-later
import re, sys
src = open(sys.argv[1]).read()

def body(name):
    m = re.search(name + r'\[\]\s*=\s*\{(.*?)\n\};', src, re.S)
    return re.sub(r'//.*', '', m.group(1))
def tree(name):
    return [(eval(a), eval(b)) for a, b in re.findall(r'\{\s*([^,{}]+),\s*([^,{}]+)\}', body(name))]
def codes(name):   # [(bits, length, value)]
    t, out = tree(name), []
    def walk(i, bits, n):
        for b in (0, 1):
            nxt, val = t[i + b]
            if nxt > 0: walk(nxt, bits << 1 | b, n + 1)
            elif nxt == 0: out.append((bits << 1 | b, n + 1, val))
    walk(0, 0, 0)
    return out
def flat(cs, width, enc, lo=0, size=None):
    t = [0] * (1 << width)
    for bits, n, v in cs:
        if n > width: continue
        for k in range(1 << (width - n)): t[bits << (width - n) | k] = enc(v, n)
    return t[lo:size]
def emit(ctype, name, t, note):
    print('/* %s */\nstatic const %s MPV_TABLE %s[%d] = {' % (note, ctype, name, len(t)))
    for i in range(0, len(t), 16): print('    ' + ', '.join('%d' % v for v in t[i:i + 16]) + ',')
    print('};\n')

print('''/*
 * frank-video — the MPEG-1 video codes as look-up tables, made by
 * tools/mktables.py out of pl_mpeg's trees. Do not edit.
 *
 * pl_mpeg: Copyright (c) 2019 Dominic Szablewski, SPDX-License-Identifier: MIT
 */
#pragma once
''')
for name, out, note in (('MACROBLOCK_ADDRESS_INCREMENT', 'mba', "macroblock address increment"), ('PLM_VIDEO_MOTION', 'motion', 'motion codes')):
    cs = codes(name)
    enc = lambda v, n: (v & 0xFFF) << 4 | n if v >= 0 else ((v + 64) & 0x7F) << 4 | n | 0x800
    enc = lambda v, n: (v + 32) << 4 | n
    short, long_ = [c for c in cs if c[1] <= 5], [c for c in cs if c[1] > 5]
    assert all(b >> (n - 4) == 0 for b, n, v in long_) and all(n <= 11 for b, n, v in cs), name
    emit('uint16_t', out + '_short', flat(short, 5, enc), note + ', by 5 bits: (value + 32) << 4 | length')
    emit('uint16_t', out + '_long', flat(long_, 11, enc, 0, 128), 'the longer ones, by 11 bits (the first 4 are 0)')
for name, out in (('MACROBLOCK_TYPE_INTRA', 'type_i'), ('MACROBLOCK_TYPE_PREDICTIVE', 'type_p'), ('MACROBLOCK_TYPE_B', 'type_b')):
    emit('uint8_t', out, flat(codes(name), 6, lambda v, n: v << 3 | n), 'macroblock types, by 6 bits: flags << 3 | length')
emit('uint16_t', 'cbp', flat(codes('CODE_BLOCK_PATTERN'), 9, lambda v, n: v << 4 | n), 'coded block pattern, by 9 bits: pattern << 4 | length')
emit('uint8_t', 'dcsize_y', flat(codes('DCT_SIZE_LUMINANCE'), 8, lambda v, n: v << 4 | n), 'DC size, luminance, by 8 bits: size << 4 | length')
emit('uint8_t', 'dcsize_c', flat(codes('DCT_SIZE_CHROMINANCE'), 8, lambda v, n: v << 4 | n), 'DC size, chrominance')
# coefficients: the leading zeros choose 32 entries, the 5 bits after the first 1 one of them
t = [0] * (12 * 32)
for bits, n, v in codes('PLM_VIDEO_DCT_COEFF'):
    if v == 0xffff: run, level = 63, 0        # escape
    else: run, level = v >> 8, v & 0xff
    lz = n - bits.bit_length()
    rest = n - lz - 1
    assert rest <= 5 and lz < 12
    e = run << 10 | level << 4 | 0
    # the length with the sign bit: n + 1 (escape: n)
    ln = n + (0 if level == 0 else 1)
    low = bits & ((1 << rest) - 1)
    for k in range(1 << (5 - rest)):
        t[lz * 32 + (low << (5 - rest) | k)] = run << 10 | level << 4 | (ln - lz)   # length after the zeros
emit('uint16_t', 'coef', t, 'coefficients, by leading zeros * 32 + the 5 bits after the first 1:\n   run << 10 | level << 4 | length less the zeros, the sign with it; level 0: an escape')
