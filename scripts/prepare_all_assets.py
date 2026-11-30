#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""P4.0 素材管线（《大荒天道》Godot 4 工程）。

固定清单（真相源）: scripts/asset_manifest.json
Godot 侧副本:        <root>/manifest.json          （默认 game/assets/manifest.json）
GDScript 只读清单:   game/scripts/asset_manifest.gd

用法:
    python scripts/prepare_all_assets.py               # 生成/刷新素材与清单
    python scripts/prepare_all_assets.py --check       # 只校验清单+文件，不写盘
    python scripts/prepare_all_assets.py --root game/assets
    python scripts/prepare_all_assets.py --check --root game/assets
    python scripts/prepare_all_assets.py --force       # 强制重规范化并覆盖已有产物

来源优先级（对每个条目的候选文件名）:
    1. assert/assets_raw/   （本地原始素材，gitignored，可能不存在）
    2. assert/              （本地透明素材包，gitignored，可能不存在）
    3. <root>               （已入库的 game/assets 产物，作为最后兜底）

缺素材降级:
    - 图片来源缺失 -> 生成 64x64、按 kind 上色 + 品红中心十字的占位 PNGo
    - 着色器缺失   -> 不落盘，仅 manifest 标记 placeholder=true
    - Pillow 不可用 -> 真实素材只做 PNG 直通（无法解码/缩放），占位图仍用标准库
      zlib+struct 生成，管线不会因此失败。

幂等:
    - 输出与清单均"内容未变则不写盘"，连跑第二次应全部 skip；
    - 输出路径已在目标位置且为合规 PNG(<=2048) 的旧素材不再重新编码；
    - **默认保护已入库产物**：目标文件已是真实 PNG(<=2048) 时不再覆盖（旧 MVP 素材 /
      已生成产物不因来源分辨率不同而被改写）；需要重规范化时显式加 --force；
    - 已有真实产物但本轮找不到来源时保留文件（避免干净工作区把已入库素材降级）。

退出码:
    0 正常（含占位降级成功）
    1 清单自身损坏 / --check 发现缺失
"""

from __future__ import annotations

import argparse
import hashlib
import io
import json
import struct
import sys
import zlib
from pathlib import Path

# ---------------------------------------------------------------------------
# 路径与常量
# ---------------------------------------------------------------------------

REPO_ROOT = Path(__file__).resolve().parents[1]
GAME_DIR = REPO_ROOT / "game"
DEFAULT_ROOT = GAME_DIR / "assets"
SCRIPTS_DIR = REPO_ROOT / "scripts"
TRUTH_MANIFEST = SCRIPTS_DIR / "asset_manifest.json"
ASSERT_DIR = REPO_ROOT / "assert"
ASSERT_RAW_DIR = ASSERT_DIR / "assets_raw"

SCHEMA_VERSION = 1
MAX_EDGE = 2048
PLACEHOLDER_SIZE = 64
CHECKER_CELL = 8

RES_ASSETS_PREFIX = "res://assets/"
RES_SHADERS_PREFIX = "res://shaders/"
FALLBACK_RES = "res://assets/map/placeholder.png"
PLACEHOLDER_STEM = "placeholder"
GENERATOR = "scripts/prepare_all_assets.py"

# 占位图配色：按 kind 区分底色（纯色 + 中心品红十字，无字体依赖）
KIND_BG = {
    "ground": (46, 58, 46, 255),
    "prop": (78, 68, 46, 255),
    "ui": (30, 34, 40, 255),
    "sprite": (58, 66, 78, 255),
    "shader": (40, 34, 46, 255),
}
CROSS_COLOR = (255, 0, 255, 255)
CHECKER_A = (255, 0, 255, 255)  # 品红
CHECKER_B = (0, 0, 0, 255)      # 黑

KNOWN_KINDS = ("ground", "prop", "ui", "sprite", "shader")
REQUIRED_FIELDS = ("id", "kind", "path", "source", "placeholder", "size", "sha256")

# ---------------------------------------------------------------------------
# Pillow 探测（不可用时降级，不失败）
# ---------------------------------------------------------------------------

PIL_AVAILABLE = False
PIL_VERSION = "unavailable"
try:  # pragma: no cover - 环境相关
    import PIL
    from PIL import Image

    PIL_AVAILABLE = True
    PIL_VERSION = getattr(PIL, "__version__", "unknown")
except Exception:  # noqa: BLE001 - 任何导入失败都按不可用处理
    Image = None  # type: ignore[assignment]

# ---------------------------------------------------------------------------
# 固定清单定义
# ---------------------------------------------------------------------------

GROUND_NAMES = ("plains", "lush", "forest", "marsh", "vein", "blight", "water", "wasteland")
PROP_NAMES = ("forest_a", "forest_b", "mountain_a", "mountain_b", "ruins_l", "ruins_s", "rock_a", "tree_dead")
SPRITE_NAMES = ("human_male", "human_female", "beast_small", "beast_large", "boss", "elder")

# UI: (清单 id, 可接受的现有素材名)。现有素材名用于兼容旧 MVP 命名。
UI_SPECS = (
    ("panel_bg", ("panel_nine_slice_ink",)),
    ("bar_top_hud", ("bar_top_hud",)),
    ("btn_ink_normal", ("btn_ink_normal",)),
    ("btn_ink_active", ("btn_ink_active",)),
    ("icon_grain", ()),
    ("icon_wood", ()),
    ("icon_stone", ()),
    ("icon_qi", ("icon_power_gather_qi",)),
    ("icon_fame", ()),
    ("deco_gold_divider", ("deco_gold_divider",)),
    ("deco_cinnabar_seal", ("deco_cinnabar_seal",)),
)

# 着色器: (id, 候选文件名)。game/shaders/ 下按顺序探测，全缺则 placeholder=true。
SHADER_SPECS = (
    ("ink_ground", ("ink_ground.gdshader", "map_ground_ink.gdshader")),
    ("ink_water", ("ink_water.gdshader", "map_water_ink.gdshader")),
    ("fog_of_war", ("fog_of_war.gdshader", "map_fog_of_war.gdshader")),
)


def _entry(entry_id: str, name: str, kind: str, out: str, candidates: list[str]) -> dict:
    return {"id": entry_id, "name": name, "kind": kind, "out": out, "candidates": list(candidates)}


def build_default_spec() -> list[dict]:
    """内置固定清单（首次运行、scripts/asset_manifest.json 不存在时用于 bootstrap）。"""
    entries: list[dict] = []
    for name in GROUND_NAMES:
        entries.append(
            _entry(
                f"ground_{name}",
                name,
                "ground",
                f"map/ground_{name}.png",
                [f"ground_{name}.png", f"{name}.png"],
            )
        )
    for name in PROP_NAMES:
        entries.append(
            _entry(
                f"prop_{name}",
                name,
                "prop",
                f"map/prop_{name}.png",
                [f"prop_{name}.png", f"{name}.png"],
            )
        )
    for name, aliases in UI_SPECS:
        candidates: list[str] = []
        # 优先透明去底素材；raw 为纯黑底原图，仅作次选（祖先目录优先级仍按 root 顺序）
        for alias in aliases:
            candidates.append(f"assets_transparent_png/{alias}.png")
        for alias in aliases:
            candidates.append(f"assets_raw/{alias}.png")
        for alias in aliases:
            candidates.append(f"{alias}.png")
        if name not in aliases:
            candidates.append(f"{name}.png")
        entries.append(_entry(name, name, "ui", f"ui/{name}.png", candidates))
    for name in SPRITE_NAMES:
        entries.append(_entry(name, name, "sprite", f"sprites/{name}.png", [f"{name}.png"]))
    for name, candidates in SHADER_SPECS:
        entries.append(_entry(name, name, "shader", f"shaders/{name}.gdshader", candidates))
    return entries


DEFAULT_SPEC = build_default_spec()
DEFAULT_SPEC_BY_ID = {entry["id"]: entry for entry in DEFAULT_SPEC}
DEFAULT_SPEC_ORDER = [entry["id"] for entry in DEFAULT_SPEC]

# ---------------------------------------------------------------------------
# 通用工具
# ---------------------------------------------------------------------------


def _sha16(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()[:16]


def sha_file(path: Path) -> str:
    try:
        return _sha16(path.read_bytes())
    except OSError:
        return ""


def warn(message: str) -> None:
    print(f"[WARN] {message}")


def rel_path(path: Path) -> str:
    """优先返回仓库相对路径（POSIX 风格），外部路径返回绝对路径。"""
    try:
        return path.resolve().relative_to(REPO_ROOT).as_posix()
    except ValueError:
        return path.resolve().as_posix()


def write_if_changed(path: Path, data: bytes) -> bool:
    """内容相同则不写盘（幂等），返回是否实际写入。"""
    try:
        if path.is_file() and path.read_bytes() == data:
            return False
    except OSError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return True


# ---------------------------------------------------------------------------
# 标准库 PNG 写入 / 读取（占位图与 Pillow 缺失时的兜底）
# ---------------------------------------------------------------------------

_PNG_SIG = b"\x89PNG\r\n\x1a\n"
_PNG_CACHE: dict[tuple, bytes] = {}


def _png_chunk(tag: bytes, payload: bytes) -> bytes:
    return (
        struct.pack(">I", len(payload))
        + tag
        + payload
        + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
    )


def encode_png(width: int, height: int, rgba: bytes) -> bytes:
    """把 RGBA 像素写成 PNG（标准库 zlib+struct，跨环境字节确定）。"""
    if len(rgba) != width * height * 4:
        raise ValueError(f"RGBA 长度不符: {len(rgba)} != {width}x{height}x4")
    raw = bytearray()
    stride = width * 4
    for y in range(height):
        raw.append(0)  # filter type 0
        raw += rgba[y * stride : (y + 1) * stride]
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (
        _PNG_SIG
        + _png_chunk(b"IHDR", ihdr)
        + _png_chunk(b"IDAT", zlib.compress(bytes(raw), 9))
        + _png_chunk(b"IEND", b"")
    )


def png_size(path: Path) -> tuple[int, int] | None:
    """只读 IHDR 取 PNG 尺寸；非 PNG 返回 None。"""
    try:
        with open(path, "rb") as handle:
            head = handle.read(24)
    except OSError:
        return None
    if len(head) < 24 or head[:8] != _PNG_SIG or head[12:16] != b"IHDR":
        return None
    return struct.unpack(">II", head[16:24])


def placeholder_png(kind: str) -> bytes:
    """64x64 占位图：kind 底色 + 品红中心十字。"""
    key = ("placeholder", kind)
    cached = _PNG_CACHE.get(key)
    if cached is not None:
        return cached
    size = PLACEHOLDER_SIZE
    bg = KIND_BG.get(kind, (40, 40, 40, 255))
    px = bytearray(size * size * 4)
    mid = size // 2
    for y in range(size):
        for x in range(size):
            offset = (y * size + x) * 4
            if x in (mid - 1, mid) or y in (mid - 1, mid):
                px[offset : offset + 4] = bytes(CROSS_COLOR)
            else:
                px[offset : offset + 4] = bytes(bg)
    data = encode_png(size, size, bytes(px))
    _PNG_CACHE[key] = data
    return data


def checkerboard_png() -> bytes:
    """64x64 品红/黑棋盘格（game/assets/placeholder.png 与 GDScript 兜底纹理同款）。"""
    cached = _PNG_CACHE.get(("checker",))
    if cached is not None:
        return cached
    size = PLACEHOLDER_SIZE
    cell = CHECKER_CELL
    px = bytearray(size * size * 4)
    for y in range(size):
        for x in range(size):
            light = ((x // cell) + (y // cell)) % 2 == 0
            offset = (y * size + x) * 4
            px[offset : offset + 4] = bytes(CHECKER_A if light else CHECKER_B)
    data = encode_png(size, size, bytes(px))
    _PNG_CACHE[("checker",)] = data
    return data


def _placeholder_shas() -> set[str]:
    """所有占位图的 sha 短哈希集合（用于识别"上一轮生成的占位文件"）。"""
    shas = {_sha16(placeholder_png(kind)) for kind in KNOWN_KINDS}
    shas.add(_sha16(checkerboard_png()))
    return shas


PLACEHOLDER_SHAS = _placeholder_shas()


def is_placeholder_file(path: Path) -> bool:
    return path.is_file() and sha_file(path) in PLACEHOLDER_SHAS


# ---------------------------------------------------------------------------
# 来源索引与解析
# ---------------------------------------------------------------------------


class SourceIndex:
    """对某个来源根建立文件名索引（只读）。"""

    def __init__(self, root: Path) -> None:
        self.root = root
        self._by_name: dict[str, list[Path]] | None = None

    def _build(self) -> None:
        by_name: dict[str, list[Path]] = {}
        if self.root.is_dir():
            for path in self.root.rglob("*"):
                if path.is_file():
                    by_name.setdefault(path.name, []).append(path)
        for hits in by_name.values():
            hits.sort(key=lambda p: (len(p.parts), p.as_posix().lower()))
        self._by_name = by_name

    def find(self, candidate: str):
        """候选名可以是文件名（递归按名查找）或相对 root 的路径。"""
        if not self.root.is_dir():
            return None
        if "/" in candidate or "\\" in candidate:
            direct = self.root / candidate
            return direct if direct.is_file() else None
        if self._by_name is None:
            self._build()
        hits = (self._by_name or {}).get(candidate)
        return hits[0] if hits else None


def resolve_source(entry: dict, indexes: list[SourceIndex]) -> Path | None:
    """按候选顺序 x 来源根优先级查找图片源文件。"""
    for candidate in entry["candidates"]:
        for index in indexes:
            hit = index.find(candidate)
            if hit is not None:
                return hit
    return None


def resolve_shader(entry: dict, shaders_dir: Path) -> Path | None:
    if not shaders_dir.is_dir():
        return None
    for candidate in entry["candidates"]:
        path = shaders_dir / candidate
        if path.is_file():
            return path
    return None


# ---------------------------------------------------------------------------
# 规范化
# ---------------------------------------------------------------------------


def normalize_image(source: Path) -> tuple[bytes, list[int]] | None:
    """转 RGBA PNG、最大边 <=2048、保留 alpha。失败返回 None。"""
    if PIL_AVAILABLE:
        try:
            with Image.open(source) as image:
                rgba = image.convert("RGBA")
                width, height = rgba.size
                if max(width, height) > MAX_EDGE:
                    scale = MAX_EDGE / float(max(width, height))
                    new_size = (max(1, round(width * scale)), max(1, round(height * scale)))
                    rgba = rgba.resize(new_size, Image.Resampling.LANCZOS)
                buffer = io.BytesIO()
                rgba.save(buffer, format="PNG")
                return buffer.getvalue(), [rgba.size[0], rgba.size[1]]
        except Exception as exc:  # noqa: BLE001 - 坏图按缺失降级
            warn(f"无法规范化来源 {rel_path(source)}: {exc}")
            return None
    # 无 Pillow：仅 PNG 直通，无法缩放
    size = png_size(source)
    if size is None:
        warn(f"无 Pillow 且来源非 PNG，跳过: {rel_path(source)}")
        return None
    if max(size) > MAX_EDGE:
        warn(f"无 Pillow 且来源超过 {MAX_EDGE}px，跳过: {rel_path(source)} {size}")
        return None
    return source.read_bytes(), list(size)


def _same_pixels(png_data: bytes, dest: Path) -> bool:
    """像素级相同（编码可能不同）时返回 True，用于避免无意义重编码。"""
    if not PIL_AVAILABLE or not dest.is_file():
        return False
    try:
        with Image.open(io.BytesIO(png_data)) as a, Image.open(dest) as b:
            if a.size != b.size:
                return False
            return a.convert("RGBA").tobytes() == b.convert("RGBA").tobytes()
    except Exception:  # noqa: BLE001
        return False


# ---------------------------------------------------------------------------
# 条目处理
# ---------------------------------------------------------------------------


def _image_record(
    entry: dict,
    path: str,
    source: Path | None,
    placeholder: bool,
    size: list[int] | None,
    sha: str | None,
) -> dict:
    return {
        "id": entry["id"],
        "name": entry["name"],
        "kind": entry["kind"],
        "path": path,
        "source": rel_path(source) if source is not None else None,
        "placeholder": placeholder,
        "size": size,
        "sha256": sha,
        "candidates": list(entry["candidates"]),
    }


def _shader_record(entry: dict, source: Path | None) -> dict:
    if source is None:
        return _image_record(entry, f"{RES_SHADERS_PREFIX}{entry['id']}.gdshader", None, True, None, None)
    return _image_record(entry, f"{RES_SHADERS_PREFIX}{source.name}", source, False, None, sha_file(source))


def process_image_entry(entry: dict, root: Path, indexes: list[SourceIndex], stats: dict, force: bool) -> dict:
    dest = root / entry["out"]
    dest.parent.mkdir(parents=True, exist_ok=True)
    source = resolve_source(entry, indexes)

    # 屏蔽"上一轮自己生成的占位图"被当成来源
    if source is not None and source.resolve() == dest.resolve() and is_placeholder_file(dest):
        source = None

    if source is None:
        # 已有真实产物（非占位图）则保留，避免干净工作区把已入库素材降级
        if dest.is_file() and not is_placeholder_file(dest):
            size = png_size(dest)
            stats["kept"] += 1
            stats["missing"] += 1
            stats["skipped"] += 1
            return _image_record(entry, f"{RES_ASSETS_PREFIX}{entry['out']}", None, False, list(size) if size else None, sha_file(dest))
        placeholder = placeholder_png(entry["kind"])
        written = write_if_changed(dest, placeholder)
        stats["missing"] += 1
        stats["placeholder"] += 1
        stats["written" if written else "skipped"] += 1
        if written:
            warn(f"缺原始素材，已生成占位图: {entry['id']} -> {rel_path(dest)}")
        return _image_record(entry, f"{RES_ASSETS_PREFIX}{entry['out']}", None, True, [PLACEHOLDER_SIZE, PLACEHOLDER_SIZE], _sha16(placeholder))

    # 来源存在
    source_size = png_size(source)
    dest_size = png_size(dest) if dest.is_file() else None
    dest_is_real_png = (
        dest_size is not None and max(dest_size) <= MAX_EDGE and dest.is_file() and not is_placeholder_file(dest)
    )
    if dest_is_real_png and not force:
        # 默认保护已入库产物：不因来源分辨率/编码不同而改写既有真实素材
        stats["found"] += 1
        stats["preserved"] += 1
        stats["skipped"] += 1
        return _image_record(
            entry,
            f"{RES_ASSETS_PREFIX}{entry['out']}",
            source,
            False,
            list(dest_size),
            sha_file(dest),
        )
    if source.resolve() == dest.resolve() and source_size is not None and max(source_size) <= MAX_EDGE:        # 已在目标位置且是合规 PNG：不再重编码（避免无意义改动已入库文件）
        data, size = source.read_bytes(), list(source_size)
    else:
        normalized = normalize_image(source)
        if normalized is None:
            placeholder = placeholder_png(entry["kind"])
            written = write_if_changed(dest, placeholder)
            stats["missing"] += 1
            stats["placeholder"] += 1
            stats["written" if written else "skipped"] += 1
            return _image_record(entry, f"{RES_ASSETS_PREFIX}{entry['out']}", None, True, [PLACEHOLDER_SIZE, PLACEHOLDER_SIZE], _sha16(placeholder))
        data, size = normalized

    stats["found"] += 1
    data_sha = _sha16(data)
    existing_sha = sha_file(dest) if dest.is_file() else ""
    if existing_sha and existing_sha == data_sha:
        stats["skipped"] += 1
        return _image_record(entry, f"{RES_ASSETS_PREFIX}{entry['out']}", source, False, size, existing_sha)
    if existing_sha and _same_pixels(data, dest):
        # 像素一致、编码不同：保留磁盘现有字节，视为无需改动
        stats["skipped"] += 1
        dest_size = png_size(dest)
        return _image_record(
            entry,
            f"{RES_ASSETS_PREFIX}{entry['out']}",
            source,
            False,
            list(dest_size) if dest_size else size,
            existing_sha,
        )
    write_if_changed(dest, data)
    stats["written"] += 1
    return _image_record(entry, f"{RES_ASSETS_PREFIX}{entry['out']}", source, False, size, data_sha)


def process_shader_entry(entry: dict, shaders_dir: Path, stats: dict) -> dict:
    source = resolve_shader(entry, shaders_dir)
    if source is None:
        stats["missing"] += 1
        stats["placeholder"] += 1
        stats["skipped"] += 1
        return _shader_record(entry, None)
    stats["found"] += 1
    stats["skipped"] += 1
    return _shader_record(entry, source)


# ---------------------------------------------------------------------------
# 清单读写与校验
# ---------------------------------------------------------------------------


def validate_manifest(entries: object, label: str) -> list[str]:
    """校验清单结构完整性（不读素材文件），返回问题列表。"""
    issues: list[str] = []
    if not isinstance(entries, list):
        return [f"{label}: entries 不是数组"]
    by_id: dict[str, dict] = {}
    for index, record in enumerate(entries):
        if not isinstance(record, dict):
            issues.append(f"{label}: entries[{index}] 不是对象")
            continue
        for field in REQUIRED_FIELDS:
            if field not in record:
                issues.append(f"{label}: entries[{index}] 缺字段 {field}")
        entry_id = record.get("id")
        if not isinstance(entry_id, str) or not entry_id:
            issues.append(f"{label}: entries[{index}] id 非法")
            continue
        if entry_id in by_id:
            issues.append(f"{label}: id 重复 {entry_id}")
        by_id[entry_id] = record
        kind = record.get("kind")
        if kind not in KNOWN_KINDS:
            issues.append(f"{label}: {entry_id} kind 非法: {kind!r}")
        path = record.get("path")
        if not isinstance(path, str) or not path.startswith("res://"):
            issues.append(f"{label}: {entry_id} path 非法: {path!r}")
        else:
            expected = DEFAULT_SPEC_BY_ID.get(entry_id)
            if expected is not None:
                if kind == "shader":
                    if not path.startswith(RES_SHADERS_PREFIX) or not path.endswith(".gdshader"):
                        issues.append(f"{label}: {entry_id} shader path 非法: {path}")
                elif path != f"{RES_ASSETS_PREFIX}{expected['out']}":
                    issues.append(f"{label}: {entry_id} path 应为 {RES_ASSETS_PREFIX}{expected['out']}，实际 {path}")
        if not isinstance(record.get("placeholder"), bool):
            issues.append(f"{label}: {entry_id} placeholder 非 bool")
        size = record.get("size")
        if size is not None and (
            not isinstance(size, list)
            or len(size) != 2
            or not all(isinstance(v, int) and v > 0 for v in size)
        ):
            issues.append(f"{label}: {entry_id} size 非法: {size!r}")
        sha = record.get("sha256")
        if sha is not None:
            if not isinstance(sha, str) or len(sha) != 16 or any(c not in "0123456789abcdef" for c in sha):
                issues.append(f"{label}: {entry_id} sha256 非法: {sha!r}")
    expected_ids = set(DEFAULT_SPEC_ORDER)
    missing = [entry_id for entry_id in DEFAULT_SPEC_ORDER if entry_id not in by_id]
    unknown = [entry_id for entry_id in by_id if entry_id not in expected_ids]
    if missing:
        issues.append(f"{label}: 缺条目 {len(missing)} 个: {', '.join(missing[:8])}")
    if unknown:
        issues.append(f"{label}: 未知条目 {len(unknown)} 个: {', '.join(unknown[:8])}")
    return issues


def load_spec() -> list[dict]:
    """读取真相源清单中的期望条目；清单不存在时用内置固定清单 bootstrap。"""
    if not TRUTH_MANIFEST.is_file():
        print(f"[P4.0] 真相源清单不存在，使用内置固定清单 bootstrap: {rel_path(TRUTH_MANIFEST)}")
        return [dict(entry) for entry in DEFAULT_SPEC]
    try:
        data = json.loads(TRUTH_MANIFEST.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"[ERROR] 真相源清单损坏（JSON 解析失败）: {rel_path(TRUTH_MANIFEST)}: {exc}")
        raise SystemExit(1)
    issues = validate_manifest(data.get("entries"), rel_path(TRUTH_MANIFEST))
    if issues:
        print(f"[ERROR] 真相源清单损坏，共 {len(issues)} 处问题:")
        for issue in issues:
            print(f"  - {issue}")
        raise SystemExit(1)
    # 以清单为准读取期望条目；非法/缺失的 candidates 回落到内置定义
    spec: list[dict] = []
    stored = {record["id"]: record for record in data["entries"]}
    for expected in DEFAULT_SPEC:
        merged = dict(expected)
        record = stored.get(expected["id"])
        if record is not None:
            candidates = record.get("candidates")
            if isinstance(candidates, list) and candidates and all(isinstance(c, str) and c for c in candidates):
                merged["candidates"] = list(candidates)
            if isinstance(record.get("name"), str) and record["name"]:
                merged["name"] = record["name"]
        spec.append(merged)
    print(f"[P4.0] 已读取真相源清单: {rel_path(TRUTH_MANIFEST)}（{len(spec)} 条）")
    return spec


def build_manifest(root: Path, records: list[dict], stats: dict) -> dict:
    kinds = {kind: 0 for kind in KNOWN_KINDS}
    for record in records:
        kinds[record["kind"]] = kinds.get(record["kind"], 0) + 1
    return {
        "schema": SCHEMA_VERSION,
        "generator": GENERATOR,
        "note": "P4.0 素材清单真相源：由 scripts/prepare_all_assets.py 生成/回写；placeholder=true 表示缺原始素材、输出为占位降级资源。",
        "root": rel_path(root),
        "max_edge": MAX_EDGE,
        "fallback": FALLBACK_RES,
        "counts": {
            "total": len(records),
            "found": stats["found"],
            "missing": stats["missing"],
            "placeholder": stats["placeholder"],
            "by_kind": kinds,
        },
        "entries": records,
    }


def dump_json(data: dict) -> bytes:
    return (json.dumps(data, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


# ---------------------------------------------------------------------------
# GDScript 清单生成
# ---------------------------------------------------------------------------


def _gd_literal(record: dict) -> str:
    size = record["size"]
    size_literal = f"[{size[0]}, {size[1]}]" if isinstance(size, list) else "null"
    sha = record["sha256"]
    sha_literal = f'"{sha}"' if isinstance(sha, str) else "null"
    placeholder_literal = "true" if record["placeholder"] else "false"
    return (
        '\t"%s": {\n'
        '\t\t"path": "%s",\n'
        '\t\t"kind": "%s",\n'
        '\t\t"placeholder": %s,\n'
        '\t\t"size": %s,\n'
        '\t\t"sha256": %s\n'
        "\t}"
    ) % (record["id"], record["path"], record["kind"], placeholder_literal, size_literal, sha_literal)


def render_gdscript(manifest: dict, aliases: dict[str, str]) -> str:
    counts = manifest["counts"]
    lines: list[str] = [
        "# 自动生成，勿手改（AUTO-GENERATED — DO NOT EDIT）。",
        f"# 由 {GENERATOR} 生成；重跑：python scripts/prepare_all_assets.py",
        "",
        "class_name AssetManifest",
        "extends RefCounted",
        "",
        f'# schema={manifest["schema"]} entries={counts["total"]} found={counts["found"]} placeholder={counts["placeholder"]} root={manifest["root"]}',
        "#",
        "# 缺素材（placeholder=true）时纹理为品红/黑棋盘格占位；load_texture() 在文件加载失败时",
        "# 也会返回程序化 64x64 品红/黑格 ImageTexture，调用方无需判空。",
        "#",
        "# 用法：",
        '#   var tex := AssetManifest.load_texture("ground_plains")',
        '#   var path := AssetManifest.get_path("ground_plains")',
        "#   for id in AssetManifest.all_ids(): print(id)",
        "",
        f'const FALLBACK_PATH := "{FALLBACK_RES}"',
        "",
        "const ENTRIES := {",
    ]
    literals: list[str] = []
    for record in manifest["entries"]:
        literals.append(_gd_literal(record))
    lines.append(",\n".join(literals))
    lines.append("}")
    lines.append("")
    lines.append("## 短名别名 -> 规范 id（兼容需求中的简称，如 plains / forest_a）")
    if aliases:
        lines.append("const ALIASES := {")
        alias_literals = [f'\t"{short_name}": "{entry_id}"' for short_name, entry_id in aliases.items()]
        lines.append(",\n".join(alias_literals))
        lines.append("}")
    else:
        lines.append("const ALIASES := {}")
    lines.extend(
        [
            "",
            "static var _fallback_texture_cache: Texture2D = null",
            "",
            "",
            "## 解析短名/规范 id，未知返回空串。",
            "static func _canonical_id(id: String) -> String:",
            "\tif ENTRIES.has(id):",
            "\t\treturn id",
            "\tif ALIASES.has(id):",
            "\t\treturn String(ALIASES[id])",
            '\treturn ""',
            "",
            "",
            "## 取素材路径；未知 id 返回兜底占位图路径。",
            "static func get_path(id: String) -> String:",
            "\tvar key := _canonical_id(id)",
            "\tif key.is_empty():",
            "\t\treturn FALLBACK_PATH",
            '\treturn String(ENTRIES[key]["path"])',
            "",
            "",
            "## 是否为缺素材降级占位（未知 id 视为占位）。",
            "static func is_placeholder(id: String) -> bool:",
            "\tvar key := _canonical_id(id)",
            "\tif key.is_empty():",
            "\t\treturn true",
            '\treturn bool(ENTRIES[key]["placeholder"])',
            "",
            "",
            "## 加载纹理；文件缺失/损坏时返回程序化 64x64 品红/黑棋盘格纹理。",
            "static func load_texture(id: String) -> Texture2D:",
            "\tvar path := get_path(id)",
            "\tif not path.is_empty() and ResourceLoader.exists(path):",
            "\t\tvar resource = load(path)",
            "\t\tif resource is Texture2D:",
            "\t\t\treturn resource",
            "\treturn _make_fallback_texture()",
            "",
            "",
            "## 全部规范 id（按清单顺序）。",
            "static func all_ids() -> PackedStringArray:",
            "\treturn PackedStringArray(ENTRIES.keys())",
            "",
            "",
            "## 程序化兜底纹理：64x64 品红/黑 8px 棋盘格。",
            "static func _make_fallback_texture() -> Texture2D:",
            "\tif _fallback_texture_cache != null:",
            "\t\treturn _fallback_texture_cache",
            "\tvar image := Image.create(64, 64, false, Image.FORMAT_RGBA8)",
            "\tfor y in range(64):",
            "\t\tfor x in range(64):",
            "\t\t\tvar light := (((x >> 3) + (y >> 3)) & 1) == 0",
            "\t\t\timage.set_pixel(",
            "\t\t\t\tx,",
            "\t\t\t\ty,",
            "\t\t\t\tColor(1.0, 0.0, 1.0, 1.0) if light else Color(0.0, 0.0, 0.0, 1.0)",
            "\t\t\t)",
            "\t_fallback_texture_cache = ImageTexture.create_from_image(image)",
            "\treturn _fallback_texture_cache",
            "",
        ]
    )
    return "\n".join(lines)


def write_gdscript(root: Path, manifest: dict) -> bool:
    """只有 Godot 工程（<root>/../project.godot）才生成 GDScript 清单。"""
    project_dir = root.parent
    if not (project_dir / "project.godot").is_file():
        print(f"[P4.0] 非 Godot 工程根（无 project.godot），跳过 GDScript 生成: {rel_path(project_dir)}")
        return False
    aliases = {entry["name"]: entry["id"] for entry in DEFAULT_SPEC if entry["name"] != entry["id"]}
    gd_path = project_dir / "scripts" / "asset_manifest.gd"
    changed = write_if_changed(gd_path, render_gdscript(manifest, aliases).encode("utf-8"))
    print(f"[P4.0] GDScript 清单: {rel_path(gd_path)}（{len(manifest['entries'])} 条，{'已更新' if changed else '未变化'}）")
    return changed


# ---------------------------------------------------------------------------
# --check 模式
# ---------------------------------------------------------------------------


def _resolve_res_path(path: str, root: Path, project_dir: Path) -> Path | None:
    if path.startswith(RES_ASSETS_PREFIX):
        return root / path[len(RES_ASSETS_PREFIX) :]
    if path.startswith(RES_SHADERS_PREFIX):
        return project_dir / "shaders" / path[len(RES_SHADERS_PREFIX) :]
    return None


def run_check(root: Path) -> int:
    manifest_path = root / "manifest.json"
    if not manifest_path.is_file():
        if TRUTH_MANIFEST.is_file() and root.resolve() == DEFAULT_ROOT.resolve():
            manifest_path = TRUTH_MANIFEST
        else:
            print(f"[ERROR] --check 找不到清单: {rel_path(manifest_path)}")
            print("        请先运行: python scripts/prepare_all_assets.py")
            return 1
    try:
        data = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as exc:
        print(f"[ERROR] 清单损坏（JSON 解析失败）: {rel_path(manifest_path)}: {exc}")
        return 1
    label = rel_path(manifest_path)
    issues = validate_manifest(data.get("entries"), label)
    if issues:
        print(f"[ERROR] 清单自身损坏，共 {len(issues)} 处问题:")
        for issue in issues:
            print(f"  - {issue}")
        return 1

    project_dir = root.parent
    entries = data["entries"]
    missing_files: list[str] = []
    stale_files: list[str] = []
    placeholder_ok = 0
    for record in entries:
        target = _resolve_res_path(record["path"], root, project_dir)
        if target is None:
            missing_files.append(f"{record['id']}: 非 res:// 路径 {record['path']}")
            continue
        if not target.is_file():
            if record["placeholder"]:
                placeholder_ok += 1  # 占位条目视为合格（着色器占位不落盘）
                continue
            missing_files.append(f"{record['id']}: 缺文件 {rel_path(target)}")
            continue
        expected_sha = record["sha256"]
        if isinstance(expected_sha, str) and sha_file(target) != expected_sha:
            stale_files.append(f"{record['id']}: sha256 不匹配 {rel_path(target)}（素材已变，请重跑管线）")
    if missing_files or stale_files:
        print(f"[ERROR] --check 失败: 缺文件 {len(missing_files)} 个，哈希不一致 {len(stale_files)} 个")
        for item in missing_files:
            print(f"  - [MISS] {item}")
        for item in stale_files:
            print(f"  - [STALE] {item}")
        return 1
    counts = data.get("counts", {})
    print(
        f'[P4.0] check: OK | manifest={label} entries={len(entries)} '
        f'found={counts.get("found", "?")} placeholder={counts.get("placeholder", "?")} '
        f"inline_placeholder_ok={placeholder_ok}"
    )
    return 0


# ---------------------------------------------------------------------------
# 主流程
# ---------------------------------------------------------------------------


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="P4.0 素材管线：规范化素材、生成占位降级图与 inventory 清单（幂等）。",
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--check", action="store_true", help="只校验清单完整性与文件存在，不写盘")
    parser.add_argument(
        "--root",
        default="game/assets",
        help="素材输出根目录（默认 game/assets，相对仓库根）",
    )
    parser.add_argument(
        "--force",
        action="store_true",
        help="强制重规范化并覆盖已入库产物（默认保护已有真实 PNG 不被改写）",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    root = Path(args.root)
    if not root.is_absolute():
        root = (REPO_ROOT / root).resolve()
    else:
        root = root.resolve()
    project_dir = root.parent
    shaders_dir = project_dir / "shaders"

    print("=" * 78)
    print(f"[P4.0] 素材管线 | root={rel_path(root)} | python={sys.version.split()[0]} | Pillow={PIL_VERSION}")
    print("=" * 78)

    if args.check:
        return run_check(root)

    spec = load_spec()
    root.mkdir(parents=True, exist_ok=True)

    # 来源根（按优先级；可能因全新工作区而缺失）
    roots: list[Path] = []
    if ASSERT_RAW_DIR.is_dir():
        roots.append(ASSERT_RAW_DIR)
        print(f"[P4.0] 来源根[1]: {rel_path(ASSERT_RAW_DIR)}（存在）")
    else:
        print("[P4.0] 来源根[1]: assert/assets_raw（缺失，跳过）")
    if ASSERT_DIR.is_dir():
        roots.append(ASSERT_DIR)
        print(f"[P4.0] 来源根[2]: {rel_path(ASSERT_DIR)}（存在）")
    else:
        print("[P4.0] 来源根[2]: assert（缺失，跳过）")
    roots.append(root)
    print(f"[P4.0] 来源根[3]: {rel_path(root)}（{'存在' if root.is_dir() else '不存在'}，兜底）")
    indexes = [SourceIndex(path) for path in roots]

    stats = {"found": 0, "missing": 0, "placeholder": 0, "kept": 0, "preserved": 0, "written": 0, "skipped": 0}
    records: list[dict] = []
    for entry in spec:
        if entry["kind"] == "shader":
            records.append(process_shader_entry(entry, shaders_dir, stats))
        else:
            records.append(process_image_entry(entry, root, indexes, stats, force=args.force))

    manifest = build_manifest(root, records, stats)

    # 兜底占位图（GDScript FALLBACK_PATH 指向 map/placeholder.png；另在 assets 根留一份）
    checker = checkerboard_png()
    ph_root = root / f"{PLACEHOLDER_STEM}.png"
    ph_map = root / "map" / f"{PLACEHOLDER_STEM}.png"
    ph_written = write_if_changed(ph_root, checker)
    ph_written = write_if_changed(ph_map, checker) or ph_written
    print(
        f"[P4.0] 兜底占位图: {rel_path(ph_root)} / {rel_path(ph_map)}"
        f"（{'已写入' if ph_written else '未变化'}）"
    )

    # Godot 侧副本（入 git）
    manifest_bytes = dump_json(manifest)
    manifest_copy = root / "manifest.json"
    copy_written = write_if_changed(manifest_copy, manifest_bytes)
    print(f"[P4.0] 清单副本: {rel_path(manifest_copy)}（{len(records)} 条，{'已更新' if copy_written else '未变化'}）")

    # 真相源清单（只在默认 root 下回写，避免 --root 临时目录污染）
    truth_written = False
    if root.resolve() == DEFAULT_ROOT.resolve():
        truth_written = write_if_changed(TRUTH_MANIFEST, manifest_bytes)
        print(f"[P4.0] 真相源清单: {rel_path(TRUTH_MANIFEST)}（{'已更新' if truth_written else '未变化'}）")
    else:
        print(f"[P4.0] 非默认 root，跳过真相源清单回写: {rel_path(TRUTH_MANIFEST)}")

    # GDScript 只读清单（只有 Godot 工程才生成）
    gd_written = write_gdscript(root, manifest)

    counts = manifest["counts"]
    by_kind = " ".join(f"{kind}={counts['by_kind'].get(kind, 0)}" for kind in KNOWN_KINDS)
    print("-" * 78)
    print(f"[P4.0] 条目: total={counts['total']} | {by_kind}")
    print(
        f"[P4.0] found={counts['found']} missing={counts['missing']} "
        f"placeholder={counts['placeholder']} total={counts['total']} | "
        f"written={stats['written']} skipped={stats['skipped']} preserved={stats['preserved']} kept={stats['kept']}"
    )
    if not (stats["written"] or ph_written or copy_written or truth_written or gd_written):
        print("[P4.0] 全部 skip：第二次运行没有任何写盘（幂等）")
    print("=" * 78)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
