"""Generate a crisp monochrome Liquid Glass multi-resolution videsk.ico using only stdlib."""
import math
import os
import struct
import zlib

SIZES = [16, 24, 32, 48, 64, 128, 256]


def clamp(v: float, lo: float = 0.0, hi: float = 1.0) -> float:
    return lo if v < lo else (hi if v > hi else v)


def smoothstep(edge0: float, edge1: float, x: float) -> float:
    t = clamp((x - edge0) / (edge1 - edge0))
    return t * t * (3.0 - 2.0 * t)


def sd_rounded_box(px: float, py: float, bx: float, by: float, r: float) -> float:
    qx = abs(px) - bx + r
    qy = abs(py) - by + r
    dx = max(qx, 0.0)
    dy = max(qy, 0.0)
    return math.hypot(dx, dy) + min(max(qx, qy), 0.0) - r


def sd_segment(px: float, py: float, ax: float, ay: float, bx: float, by: float) -> float:
    pax, pay = px - ax, py - ay
    bax, bay = bx - ax, by - ay
    denom = bax * bax + bay * bay
    h = clamp((pax * bax + pay * bay) / denom) if denom > 0 else 0.0
    return math.hypot(pax - bax * h, pay - bay * h)


def sd_triangle(px: float, py: float, x0: float, y0: float, x1: float, y1: float, x2: float, y2: float) -> float:
    def edge_dist(ax, ay, bx, by):
        ex, ey = bx - ax, by - ay
        wx, wy = px - ax, py - ay
        proj = clamp((wx * ex + wy * ey) / (ex * ex + ey * ey))
        dx, dy = wx - ex * proj, wy - ey * proj
        return dx * dx + dy * dy, ex * wy - ey * wx

    d0, s0 = edge_dist(x0, y0, x1, y1)
    d1, s1 = edge_dist(x1, y1, x2, y2)
    d2, s2 = edge_dist(x2, y2, x0, y0)
    d = math.sqrt(min(d0, d1, d2))
    inside = (s0 >= 0 and s1 >= 0 and s2 >= 0) or (s0 <= 0 and s1 <= 0 and s2 <= 0)
    return -d if inside else d


def blend(dst, src_r, src_g, src_b, src_a):
    sa = clamp(src_a)
    da = dst[3]
    out_a = sa + da * (1.0 - sa)
    if out_a < 1e-6:
        return [0.0, 0.0, 0.0, 0.0]
    r = (src_r * sa + dst[0] * da * (1.0 - sa)) / out_a
    g = (src_g * sa + dst[1] * da * (1.0 - sa)) / out_a
    b = (src_b * sa + dst[2] * da * (1.0 - sa)) / out_a
    return [r, g, b, out_a]


def render_icon(size: int) -> bytes:
    aa = 1.5 / size
    rows = bytearray()
    for y in range(size):
        rows.append(0)  # PNG filter type 0
        ny = (y + 0.5) / size * 2.0 - 1.0
        for x in range(size):
            nx = (x + 0.5) / size * 2.0 - 1.0
            px = [0.0, 0.0, 0.0, 0.0]

            # Outer rounded glass container
            box_d = sd_rounded_box(nx, ny, 0.84, 0.84, 0.34)
            outer_alpha = 1.0 - smoothstep(-aa, aa, box_d)
            if outer_alpha > 0.0:
                # Dark graphite glass gradient
                grad = clamp((ny + 0.84) / 1.68)
                base_v = 0.085 - 0.035 * grad
                # Subtle diagonal sheen
                sheen = math.exp(-((nx + ny + 0.35) ** 2) / 0.45) * 0.055
                v = base_v + sheen
                px = blend(px, v, v, v + 0.008, outer_alpha * 0.96)

                # Top specular inner reflection
                if box_d < 0.0:
                    rim_t = smoothstep(-0.08, -0.005, box_d)
                    top_bias = clamp(0.65 - ny * 0.85)
                    px = blend(px, 1.0, 1.0, 1.0, outer_alpha * rim_t * top_bias * 0.22)

                # Hairline border
                border_d = abs(box_d + 0.018) - 0.018
                border_a = (1.0 - smoothstep(-aa, aa, border_d)) * outer_alpha
                border_bright = 0.36 + 0.42 * clamp(0.45 - ny * 0.75)
                px = blend(px, border_bright, border_bright, border_bright + 0.02, border_a * 0.75)

            # Inner frosted glass frame (layered display frame)
            frame_d = sd_rounded_box(nx, ny, 0.52, 0.38, 0.12)
            frame_fill_a = 1.0 - smoothstep(-aa, aa, frame_d)
            if frame_fill_a > 0.0:
                px = blend(px, 1.0, 1.0, 1.0, frame_fill_a * 0.07)
            frame_stroke_d = abs(frame_d) - 0.024
            frame_stroke_a = 1.0 - smoothstep(-aa, aa, frame_stroke_d)
            if frame_stroke_a > 0.0:
                px = blend(px, 0.92, 0.92, 0.94, frame_stroke_a * 0.62)

            # Crisp white play prism inside the frame
            tri_d = sd_triangle(nx, ny, -0.11, -0.17, -0.11, 0.17, 0.19, 0.0)
            tri_d -= 0.025  # Slightly round corners
            tri_a = 1.0 - smoothstep(-aa, aa, tri_d)
            if tri_a > 0.0:
                px = blend(px, 0.97, 0.97, 0.98, tri_a * 0.96)

            r = int(clamp(px[0]) * 255 + 0.5)
            g = int(clamp(px[1]) * 255 + 0.5)
            b = int(clamp(px[2]) * 255 + 0.5)
            a = int(clamp(px[3]) * 255 + 0.5)
            rows.extend((r, g, b, a))

    def chunk(tag: bytes, data: bytes) -> bytes:
        crc = zlib.crc32(tag + data) & 0xFFFFFFFF
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0)
    idat = zlib.compress(bytes(rows), 9)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", idat) + chunk(b"IEND", b"")


def write_ico(out_path: str) -> None:
    images = [(sz, render_icon(sz)) for sz in SIZES]
    header = struct.pack("<HHH", 0, 1, len(images))
    offset = 6 + 16 * len(images)
    entries = bytearray()
    payload = bytearray()
    for sz, png in images:
        dim = 0 if sz == 256 else sz
        entries.extend(struct.pack("<BBBBHHII", dim, dim, 0, 0, 1, 32, len(png), offset))
        payload.extend(png)
        offset += len(png)
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(header)
        f.write(entries)
        f.write(payload)


if __name__ == "__main__":
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), "videsk.ico")
    write_ico(out)
    print(f"Generated {out} ({os.path.getsize(out)} bytes)")
