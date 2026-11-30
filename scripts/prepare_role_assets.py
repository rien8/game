#!/usr/bin/env python3
"""
Preprocess doc/google-driver/images/roles/ into Godot-ready assets under game/assets/sprites/:
- portrait_human_chieftain.png (448x600)
- portrait_human_shamaness.png (448x600)
- human_4x4_sheet.png (1024x1024 RGBA, per-row background flood-fill removal)
"""

from collections import deque
from pathlib import Path
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "doc" / "google-driver" / "images" / "roles"
DST_DIR = ROOT / "game" / "assets" / "sprites"


def remove_bg_floodfill_cell(cell: Image.Image, mode: str) -> Image.Image:
    rgba = cell.convert("RGBA")
    w, h = rgba.size
    px = rgba.load()

    if mode == "keep":
        return rgba

    corner = px[2, 2]
    cr, cg, cb = corner[0], corner[1], corner[2]

    def is_bg(r: int, g: int, b: int, a: int) -> bool:
        if a < 16:
            return True
        if mode == "white":
            return min(r, g, b) >= 232 and (max(r, g, b) - min(r, g, b)) <= 24
        if mode == "dark1":
            return max(r, g, b) <= 24 and max(abs(r - cr), abs(g - cg), abs(b - cb)) <= 5
        return max(abs(r - cr), abs(g - cg), abs(b - cb)) <= 20

    visited = bytearray(w * h)
    q: deque[tuple[int, int]] = deque()

    for x in range(w):
        for y in (0, h - 1):
            r, g, b, a = px[x, y]
            if is_bg(r, g, b, a):
                idx = y * w + x
                if not visited[idx]:
                    visited[idx] = 1
                    q.append((x, y))
    for y in range(h):
        for x in (0, w - 1):
            r, g, b, a = px[x, y]
            if is_bg(r, g, b, a):
                idx = y * w + x
                if not visited[idx]:
                    visited[idx] = 1
                    q.append((x, y))

    while q:
        cx, cy = q.popleft()
        r, g, b, _ = px[cx, cy]
        px[cx, cy] = (r, g, b, 0)
        for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
            if 0 <= nx < w and 0 <= ny < h:
                idx = ny * w + nx
                if not visited[idx]:
                    nr, ng, nb, na = px[nx, ny]
                    if is_bg(nr, ng, nb, na):
                        visited[idx] = 1
                        q.append((nx, ny))

    alpha = rgba.getchannel("A")
    alpha = alpha.filter(ImageFilter.MinFilter(3))
    alpha = alpha.filter(ImageFilter.GaussianBlur(0.6))
    rgba.putalpha(alpha)
    return rgba


def main() -> None:
    DST_DIR.mkdir(parents=True, exist_ok=True)

    # 1. Portraits (448x600)
    for src_name, dst_name in (
        ("portrait_human_chieftain.jpg", "portrait_human_chieftain.png"),
        ("portrait_human_shamaness.jpg", "portrait_human_shamaness.png"),
    ):
        im = Image.open(SRC_DIR / src_name).convert("RGBA")
        im = im.resize((448, 600), Image.Resampling.LANCZOS)
        im.save(DST_DIR / dst_name)
        print(f"Saved {dst_name}: {im.size}")

    # 2. 4x4 Sprite Sheet (1024x1024, 256x256 per cell)
    sheet = Image.open(SRC_DIR / "sprite_human_4x4_sheet_top_cut.png").convert("RGBA")
    sw, sh = sheet.size
    cw, ch = sw // 4, sh // 4
    out_sheet = Image.new("RGBA", (sw, sh), (0, 0, 0, 0))
    row_modes = ["keep", "dark1", "dark2", "white"]

    for row in range(4):
        mode = row_modes[row]
        for col in range(4):
            box = (col * cw, row * ch, (col + 1) * cw, (row + 1) * ch)
            cell = sheet.crop(box)
            cleaned = remove_bg_floodfill_cell(cell, mode)
            out_sheet.paste(cleaned, (col * cw, row * ch))

    out_path = DST_DIR / "human_4x4_sheet.png"
    out_sheet.save(out_path)
    print(f"Saved {out_path.name}: {out_sheet.size}")


if __name__ == "__main__":
    main()
