#!/usr/bin/env python3
"""Generates TT远程's temporary application icon in every packaged format.

The design is a rounded blue square with a white "TT". It only uses the
Python standard library. Replace the outputs when the final logo exists:

    python3 apps/desktop/scripts/brand/generate_temporary_icon.py

Writes:
  apps/desktop/resources/linux/crossdesk_<n>x<n>.png  (window, tray, .deb)
  apps/desktop/resources/windows/crossdesk.ico        (executables, privacy cover)
  apps/desktop/resources/macos/crossdesk.icns         (app bundle, tray)
  apps/desktop/resources/macos/status_item.svg        (menu bar template)
  apps/desktop/resources/brand/ttremote_1024.png      (master raster)
  apps/desktop/resources/brand/ttremote.svg           (master vector)
File names keep their historical "crossdesk" prefix so build rules, packaging
scripts and resource scripts need no changes.
"""
import math
import pathlib
import struct
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[4]
RESOURCES = ROOT / "apps" / "desktop" / "resources"

# Geometry in a 1024 x 1024 design space.
BACKGROUND = (80, 80, 944, 944, 196)          # x0, y0, x1, y1, corner radius
LETTERS = [                                    # rounded rectangles of "TT"
    (210, 287, 500, 383, 14), (307, 287, 403, 737, 14),
    (524, 287, 814, 383, 14), (621, 287, 717, 737, 14),
]
TOP_LEFT = (0x4B, 0x7B, 0xF5)
BOTTOM_RIGHT = (0x1F, 0x45, 0xB5)


def rounded_rect_distance(px, py, rect):
    x0, y0, x1, y1, radius = rect
    cx, cy = (x0 + x1) / 2, (y0 + y1) / 2
    hx, hy = (x1 - x0) / 2 - radius, (y1 - y0) / 2 - radius
    qx, qy = abs(px - cx) - hx, abs(py - cy) - hy
    outside = math.hypot(max(qx, 0.0), max(qy, 0.0))
    return outside + min(max(qx, qy), 0.0) - radius


def coverage(distance, pixel):
    # Signed distance in design units -> anti-aliased coverage of one pixel.
    return min(1.0, max(0.0, 0.5 - distance / pixel))


def render(size):
    pixel = 1024 / size
    rows = []
    for y in range(size):
        row = bytearray()
        dy = (y + 0.5) * pixel
        for x in range(size):
            dx = (x + 0.5) * pixel
            background = coverage(rounded_rect_distance(dx, dy, BACKGROUND), pixel)
            if background <= 0:
                row += b"\0\0\0\0"
                continue
            t = min(1.0, max(0.0, (dx + dy - 160) / 1728))
            color = [a + (b - a) * t for a, b in zip(TOP_LEFT, BOTTOM_RIGHT)]
            letter = max(coverage(rounded_rect_distance(dx, dy, r), pixel) for r in LETTERS)
            color = [c + (255 - c) * letter for c in color]
            row += bytes(int(round(c)) for c in color) + bytes([int(round(255 * background))])
        rows.append(bytes(row))
    return rows


def png(size, rows):
    raw = b"".join(b"\0" + row for row in rows)

    def chunk(kind, data):
        return (struct.pack(">I", len(data)) + kind + data +
                struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))

    return (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def ico(images):
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries, data = b"", b""
    for size, blob in images:
        entries += struct.pack("<BBBBHHII", size % 256, size % 256, 0, 0, 1, 32,
                               len(blob), offset + len(data))
        data += blob
    return header + entries + data


def icns(entries):
    body = b"".join(kind + struct.pack(">I", 8 + len(blob)) + blob for kind, blob in entries)
    return b"icns" + struct.pack(">I", 8 + len(body)) + body


def svg(fill_background=True):
    parts = []
    if fill_background:
        x0, y0, x1, y1, r = BACKGROUND
        parts.append(
            '<defs><linearGradient id="g" x1="0" y1="0" x2="1" y2="1">'
            '<stop offset="0" stop-color="#4b7bf5"/><stop offset="1" stop-color="#1f45b5"/>'
            '</linearGradient></defs>'
            f'<rect x="{x0}" y="{y0}" width="{x1 - x0}" height="{y1 - y0}" rx="{r}" fill="url(#g)"/>')
    fill = ' fill="#fff"' if fill_background else ""
    for x0, y0, x1, y1, r in LETTERS:
        parts.append(f'<rect x="{x0}" y="{y0}" width="{x1 - x0}" height="{y1 - y0}" rx="{r}"{fill}/>')
    return parts


def main():
    cache = {}

    def image(size):
        if size not in cache:
            cache[size] = png(size, render(size))
        return cache[size]

    for size in (16, 24, 32, 48, 64, 96, 128, 256, 512):
        (RESOURCES / "linux" / f"crossdesk_{size}x{size}.png").write_bytes(image(size))
    (RESOURCES / "windows" / "crossdesk.ico").write_bytes(
        ico([(s, image(s)) for s in (16, 24, 32, 48, 64, 96, 128, 256)]))
    (RESOURCES / "macos" / "crossdesk.icns").write_bytes(icns([
        (b"icp4", image(16)), (b"icp5", image(32)), (b"ic11", image(32)),
        (b"ic12", image(64)), (b"ic07", image(128)), (b"ic13", image(256)),
        (b"ic08", image(256)), (b"ic14", image(512)), (b"ic09", image(512)),
        (b"ic10", image(1024)),
    ]))
    # Menu bar template: black letters only; macOS tints it for the theme.
    letters = "".join(svg(fill_background=False))
    (RESOURCES / "macos" / "status_item.svg").write_text(
        '<svg xmlns="http://www.w3.org/2000/svg" width="18" height="18" viewBox="160 160 704 704">\n'
        f'  {letters}\n</svg>\n')
    brand = RESOURCES / "brand"
    brand.mkdir(exist_ok=True)
    (brand / "ttremote_1024.png").write_bytes(image(1024))
    (brand / "ttremote.svg").write_text(
        '<svg xmlns="http://www.w3.org/2000/svg" width="1024" height="1024" viewBox="0 0 1024 1024">\n'
        f'  {"".join(svg())}\n</svg>\n')


if __name__ == "__main__":
    main()
