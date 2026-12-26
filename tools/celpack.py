#!/usr/bin/env python3
"""Packed CEL bitstream decoder (matches opera MADAM behavior).

Each row begins with a u16 (u8 for <8bpp) word offset to the next row
(actual byte delta = (offset + 2) * 4), followed by packet bitstream:
  2-bit type: 0=EOL 1=LITERAL 2=TRANSPARENT 3=REPEAT
  6-bit count-1
  LITERAL: count * bpp bits   REPEAT: one bpp-bit value
"""

class BitReader:
    def __init__(self, data, bitpos=0):
        self.d = data
        self.p = bitpos

    def read(self, n):
        v = 0
        d = self.d
        p = self.p
        for _ in range(n):
            b = d[p >> 3]
            v = (v << 1) | ((b >> (7 - (p & 7))) & 1)
            p += 1
        self.p = p
        return v


def decode_packed(pdat, width, height, bpp):
    """Decode packed cel pixel data to [height][width] lists.

    Transparent positions hold None.
    """
    out = [[None] * width for _ in range(height)]
    offbits = 16 if bpp >= 8 else 8
    br = BitReader(pdat)
    for row in range(height):
        row_start_byte = br.p >> 3
        offset = br.read(offbits)
        last_byte = row_start_byte + ((offset + 2) << 2)
        x = 0
        while br.p >> 3 < last_byte:
            t = br.read(2)
            if t == 0:
                break
            cnt = br.read(6) + 1
            if t == 1:
                for _ in range(cnt):
                    px = br.read(bpp)
                    if x < width:
                        out[row][x] = px
                    x += 1
            elif t == 2:
                x += cnt
            else:
                px = br.read(bpp)
                for _ in range(cnt):
                    if x < width:
                        out[row][x] = px
                    x += 1
        br.p = last_byte << 3
    return out
