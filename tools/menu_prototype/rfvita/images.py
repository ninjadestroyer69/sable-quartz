# SPDX-License-Identifier: GPL-3.0-or-later
"""Decode the BMP and TGA files stored in rFactor UI archives."""

from __future__ import annotations

import struct
import zlib


class Image:
    def __init__(self, width: int, height: int, rgba: bytes) -> None:
        self.width = width
        self.height = height
        self.rgba = rgba

    def pixel(self, x: int, y: int) -> tuple[int, int, int, int]:
        i = (y * self.width + x) * 4
        p = self.rgba
        return p[i], p[i + 1], p[i + 2], p[i + 3]


def decode_image(name: str, data: bytes) -> Image | None:
    lower = name.lower()
    if lower.endswith(".bmp") or data[:2] == b"BM":
        return decode_bmp(data)
    if lower.endswith(".tga"):
        return decode_tga(data)
    return None


def decode_bmp(data: bytes) -> Image:
    if data[:2] != b"BM":
        raise ValueError("not a BMP")
    pixel_offset = struct.unpack_from("<I", data, 10)[0]
    width = struct.unpack_from("<i", data, 18)[0]
    height_raw = struct.unpack_from("<i", data, 22)[0]
    bpp = struct.unpack_from("<H", data, 28)[0]
    top_down = height_raw < 0
    height = abs(height_raw)
    if bpp not in (24, 32):
        raise ValueError(f"unsupported BMP depth {bpp}")
    stride = ((width * (bpp // 8) + 3) & ~3)
    out = bytearray(width * height * 4)
    step = bpp // 8
    for y in range(height):
        src_y = y if top_down else height - 1 - y
        row = pixel_offset + src_y * stride
        dst = y * width * 4
        for x in range(width):
            i = row + x * step
            b, g, r = data[i], data[i + 1], data[i + 2]
            a = data[i + 3] if bpp == 32 else 255
            if r > 250 and g < 8 and b > 250:
                a = 0
            out[dst : dst + 4] = bytes((r, g, b, a))
            dst += 4
    return Image(width, height, bytes(out))


def decode_tga(data: bytes) -> Image:
    id_len = data[0]
    image_type = data[2]
    width = struct.unpack_from("<H", data, 12)[0]
    height = struct.unpack_from("<H", data, 14)[0]
    bpp = data[16]
    descriptor = data[17]
    if image_type not in (2, 10) or bpp not in (24, 32):
        raise ValueError(f"unsupported TGA type {image_type} bpp {bpp}")
    start = 18 + id_len
    step = bpp // 8
    count = width * height
    if image_type == 2:
        raw = data[start : start + count * step]
    else:
        raw = _decode_rle(data[start:], count, step)
    out = bytearray(count * 4)
    for i in range(count):
        s = i * step
        b, g, r = raw[s], raw[s + 1], raw[s + 2]
        a = raw[s + 3] if bpp == 32 else 255
        if r > 250 and g < 8 and b > 250:
            a = 0
        d = i * 4
        out[d : d + 4] = bytes((r, g, b, a))
    if (descriptor & 0x20) == 0:
        out = _flip_vertical(out, width, height)
    return Image(width, height, bytes(out))


def _decode_rle(data: bytes, count: int, step: int) -> bytes:
    out = bytearray(count * step)
    src = 0
    dst = 0
    written = 0
    while written < count:
        header = data[src]
        src += 1
        run = (header & 0x7F) + 1
        if header & 0x80:
            pixel = data[src : src + step]
            src += step
            for _ in range(run):
                out[dst : dst + step] = pixel
                dst += step
                written += 1
        else:
            nbytes = run * step
            out[dst : dst + nbytes] = data[src : src + nbytes]
            src += nbytes
            dst += nbytes
            written += run
    return bytes(out)


def _flip_vertical(pixels: bytearray, width: int, height: int) -> bytearray:
    stride = width * 4
    out = bytearray(len(pixels))
    for y in range(height):
        src = y * stride
        dst = (height - 1 - y) * stride
        out[dst : dst + stride] = pixels[src : src + stride]
    return out


def encode_png(image: Image) -> bytes:
    def chunk(tag: bytes, payload: bytes) -> bytes:
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)

    raw = bytearray()
    stride = image.width * 4
    pixels = image.rgba
    for y in range(image.height):
        raw.append(0)
        raw.extend(pixels[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", image.width, image.height, 8, 6, 0, 0, 0)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 9)) + chunk(b"IEND", b"")
