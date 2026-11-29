#!/usr/bin/env python3
"""
Preprocess doc/google-driver/images/pcg_map/ into standardized Godot-ready
seamless ground tiles (512x512) and alpha-feathered 2.5D prop atlas (1536x1536, 3x3)
under game/assets/map/.
"""

from collections import deque
from pathlib import Path
from PIL import Image, ImageFilter

ROOT = Path(__file__).resolve().parent.parent
SRC_DIR = ROOT / "doc" / "google-driver" / "images" / "pcg_map"
DST_DIR = ROOT / "game" / "assets" / "map"

GROUND_MAP = {
    "ground_water.png": "tile_ground_water_01.jpeg",
    "ground_wasteland.png": "tile_ground_huangmo.jpeg",
    "ground_plains.png": "tile_ground_plains.png",
    "ground_lush.png": "tile_ground_fu_rao_cao_di.jpeg",
    "ground_blight.png": "tile_ground_xieqi.jpeg",
}

# Order must match core::map::PropKind (0..8)
PROP_LIST = [
    ("prop_mountain_a.png", "tile_ground_shan.jpeg", True),
    ("prop_mountain_b.png", "prop_mountain_cluster.png", False),
    ("prop_forest_a.png", "prop_forest_trees.png", False),
    ("prop_forest_b.png", "tile_ground_forest_01.jpeg", True),
    ("prop_spirit_vein.png", "tile_ground_lingmai.jpeg", True),
    ("prop_settlement_s.png", "prop_tribe_settlement.png", False),
    ("prop_settlement_l.png", "prop_tribe_settlement_01.jpeg", True),
    ("prop_ruins_s.png", "prop_tribe_settlement_ruined.jpg", True),
    ("prop_ruins_l.png", "prop_tribe_settlement_ruined_01.jpg", True),
]


def remove_white_bg_floodfill(img: Image.Image) -> Image.Image:
    rgba = img.convert("RGBA")
    w, h = rgba.size
    px = rgba.load()

    def is_bg_candidate(r: int, g: int, b: int, a: int) -> bool:
        if a < 16:
            return True
        max_c = max(r, g, b)
        min_c = min(r, g, b)
        # Near-white and low-saturation background pixels
        return min_c >= 224 and (max_c - min_c) <= 28

    visited = bytearray(w * h)
    q: deque[tuple[int, int]] = deque()

    # Seed from all 4 image borders
    for x in range(w):
        for y in (0, h - 1):
            r, g, b, a = px[x, y]
            if is_bg_candidate(r, g, b, a):
                idx = y * w + x
                if not visited[idx]:
                    visited[idx] = 1
                    q.append((x, y))
    for y in range(h):
        for x in (0, w - 1):
            r, g, b, a = px[x, y]
            if is_bg_candidate(r, g, b, a):
                idx = y * w + x
                if not visited[idx]:
                    visited[idx] = 1
                    q.append((x, y))

    while q:
        cx, cy = q.popleft()
        px[cx, cy] = (px[cx, cy][0], px[cx, cy][1], px[cx, cy][2], 0)
        for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
            if 0 <= nx < w and 0 <= ny < h:
                idx = ny * w + nx
                if not visited[idx]:
                    r, g, b, a = px[nx, ny]
                    if is_bg_candidate(r, g, b, a):
                        visited[idx] = 1
                        q.append((nx, ny))

    # Feather alpha slightly to eliminate white halo fringes
    alpha = rgba.getchannel("A")
    alpha = alpha.filter(ImageFilter.MinFilter(3))
    alpha = alpha.filter(ImageFilter.GaussianBlur(0.6))
    rgba.putalpha(alpha)
    return rgba


def normalize_prop_cell(rgba: Image.Image, cell_size: int = 512) -> Image.Image:
    bbox = rgba.getbbox()
    if bbox is None:
        return Image.new("RGBA", (cell_size, cell_size), (0, 0, 0, 0))
    cropped = rgba.crop(bbox)
    cw, ch = cropped.size
    max_dim = int(cell_size * 0.90)
    scale = min(max_dim / max(1, cw), max_dim / max(1, ch))
    nw = max(1, int(round(cw * scale)))
    nh = max(1, int(round(ch * scale)))
    resized = cropped.resize((nw, nh), Image.Resampling.LANCZOS)

    out = Image.new("RGBA", (cell_size, cell_size), (0, 0, 0, 0))
    # Bottom-center aligned so world_y acts as ground anchor
    ox = (cell_size - nw) // 2
    oy = cell_size - nh - int(cell_size * 0.04)
    out.paste(resized, (ox, max(0, oy)), resized)
    return out


def main() -> None:
    DST_DIR.mkdir(parents=True, exist_ok=True)

    for out_name, src_name in GROUND_MAP.items():
        src_path = SRC_DIR / src_name
        img = Image.open(src_path).convert("RGBA")
        if img.size != (512, 512):
            img = img.resize((512, 512), Image.Resampling.LANCZOS)
        img.save(DST_DIR / out_name, "PNG")
        print(f"[Ground] {src_name} -> {out_name}")

    atlas = Image.new("RGBA", (512 * 3, 512 * 3), (0, 0, 0, 0))
    for idx, (out_name, src_name, needs_bg_removal) in enumerate(PROP_LIST):
        src_path = SRC_DIR / src_name
        img = Image.open(src_path).convert("RGBA")
        if needs_bg_removal:
            img = remove_white_bg_floodfill(img)
        cell = normalize_prop_cell(img, 512)
        cell.save(DST_DIR / out_name, "PNG")
        col = idx % 3
        row = idx // 3
        atlas.paste(cell, (col * 512, row * 512), cell)
        print(f"[Prop {idx}] {src_name} -> {out_name}")

    atlas.save(DST_DIR / "props_atlas.png", "PNG")
    print(f"[Atlas] Saved {DST_DIR / 'props_atlas.png'} (1536x1536)")


if __name__ == "__main__":
    main()
