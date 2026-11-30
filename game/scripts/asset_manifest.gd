# 自动生成，勿手改（AUTO-GENERATED — DO NOT EDIT）。
# 由 scripts/prepare_all_assets.py 生成；重跑：python scripts/prepare_all_assets.py

class_name AssetManifest
extends RefCounted

# schema=1 entries=36 found=19 placeholder=17 root=game/assets
#
# 缺素材（placeholder=true）时纹理为品红/黑棋盘格占位；load_texture() 在文件加载失败时
# 也会返回程序化 64x64 品红/黑格 ImageTexture，调用方无需判空。
#
# 用法：
#   var tex := AssetManifest.load_texture("ground_plains")
#   var path := AssetManifest.get_path("ground_plains")
#   for id in AssetManifest.all_ids(): print(id)

const FALLBACK_PATH := "res://assets/map/placeholder.png"

const ENTRIES := {
	"ground_plains": {
		"path": "res://assets/map/ground_plains.png",
		"kind": "ground",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "ae622756571776b7"
	},
	"ground_lush": {
		"path": "res://assets/map/ground_lush.png",
		"kind": "ground",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "a9c3743f7ae1511f"
	},
	"ground_forest": {
		"path": "res://assets/map/ground_forest.png",
		"kind": "ground",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "a963243e9bd1b482"
	},
	"ground_marsh": {
		"path": "res://assets/map/ground_marsh.png",
		"kind": "ground",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "a963243e9bd1b482"
	},
	"ground_vein": {
		"path": "res://assets/map/ground_vein.png",
		"kind": "ground",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "a963243e9bd1b482"
	},
	"ground_blight": {
		"path": "res://assets/map/ground_blight.png",
		"kind": "ground",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "c6143100953b7cd4"
	},
	"ground_water": {
		"path": "res://assets/map/ground_water.png",
		"kind": "ground",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "10f0a7b59152164b"
	},
	"ground_wasteland": {
		"path": "res://assets/map/ground_wasteland.png",
		"kind": "ground",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "12c495a68d8fe47d"
	},
	"prop_forest_a": {
		"path": "res://assets/map/prop_forest_a.png",
		"kind": "prop",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "eec7ced6a0c6bfad"
	},
	"prop_forest_b": {
		"path": "res://assets/map/prop_forest_b.png",
		"kind": "prop",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "953eb8416d0e8b62"
	},
	"prop_mountain_a": {
		"path": "res://assets/map/prop_mountain_a.png",
		"kind": "prop",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "0c1e3423edf31c05"
	},
	"prop_mountain_b": {
		"path": "res://assets/map/prop_mountain_b.png",
		"kind": "prop",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "ea8c48c75e257371"
	},
	"prop_ruins_l": {
		"path": "res://assets/map/prop_ruins_l.png",
		"kind": "prop",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "1d00ea844fc3b884"
	},
	"prop_ruins_s": {
		"path": "res://assets/map/prop_ruins_s.png",
		"kind": "prop",
		"placeholder": false,
		"size": [512, 512],
		"sha256": "0b708de1f10e8a4d"
	},
	"prop_rock_a": {
		"path": "res://assets/map/prop_rock_a.png",
		"kind": "prop",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "58f7ea24876f9f58"
	},
	"prop_tree_dead": {
		"path": "res://assets/map/prop_tree_dead.png",
		"kind": "prop",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "58f7ea24876f9f58"
	},
	"panel_bg": {
		"path": "res://assets/ui/panel_bg.png",
		"kind": "ui",
		"placeholder": false,
		"size": [836, 836],
		"sha256": "f2f64b6568115b29"
	},
	"bar_top_hud": {
		"path": "res://assets/ui/bar_top_hud.png",
		"kind": "ui",
		"placeholder": false,
		"size": [512, 58],
		"sha256": "3e594e2e06968f1b"
	},
	"btn_ink_normal": {
		"path": "res://assets/ui/btn_ink_normal.png",
		"kind": "ui",
		"placeholder": false,
		"size": [180, 78],
		"sha256": "11250cfc1af15921"
	},
	"btn_ink_active": {
		"path": "res://assets/ui/btn_ink_active.png",
		"kind": "ui",
		"placeholder": false,
		"size": [180, 70],
		"sha256": "2dc37815770abf27"
	},
	"icon_grain": {
		"path": "res://assets/ui/icon_grain.png",
		"kind": "ui",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "e45b170d58af3d49"
	},
	"icon_wood": {
		"path": "res://assets/ui/icon_wood.png",
		"kind": "ui",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "e45b170d58af3d49"
	},
	"icon_stone": {
		"path": "res://assets/ui/icon_stone.png",
		"kind": "ui",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "e45b170d58af3d49"
	},
	"icon_qi": {
		"path": "res://assets/ui/icon_qi.png",
		"kind": "ui",
		"placeholder": false,
		"size": [867, 808],
		"sha256": "68dc6467e2c97caf"
	},
	"icon_fame": {
		"path": "res://assets/ui/icon_fame.png",
		"kind": "ui",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "e45b170d58af3d49"
	},
	"deco_gold_divider": {
		"path": "res://assets/ui/deco_gold_divider.png",
		"kind": "ui",
		"placeholder": false,
		"size": [1784, 88],
		"sha256": "c0f66ed8b5e95854"
	},
	"deco_cinnabar_seal": {
		"path": "res://assets/ui/deco_cinnabar_seal.png",
		"kind": "ui",
		"placeholder": false,
		"size": [609, 609],
		"sha256": "f3472536af5b1dc0"
	},
	"human_male": {
		"path": "res://assets/sprites/human_male.png",
		"kind": "sprite",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "d99ba33711967301"
	},
	"human_female": {
		"path": "res://assets/sprites/human_female.png",
		"kind": "sprite",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "d99ba33711967301"
	},
	"beast_small": {
		"path": "res://assets/sprites/beast_small.png",
		"kind": "sprite",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "d99ba33711967301"
	},
	"beast_large": {
		"path": "res://assets/sprites/beast_large.png",
		"kind": "sprite",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "d99ba33711967301"
	},
	"boss": {
		"path": "res://assets/sprites/boss.png",
		"kind": "sprite",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "d99ba33711967301"
	},
	"elder": {
		"path": "res://assets/sprites/elder.png",
		"kind": "sprite",
		"placeholder": true,
		"size": [64, 64],
		"sha256": "d99ba33711967301"
	},
	"ink_ground": {
		"path": "res://shaders/map_ground_ink.gdshader",
		"kind": "shader",
		"placeholder": false,
		"size": null,
		"sha256": "97e857268e00ea19"
	},
	"ink_water": {
		"path": "res://shaders/ink_water.gdshader",
		"kind": "shader",
		"placeholder": true,
		"size": null,
		"sha256": null
	},
	"fog_of_war": {
		"path": "res://shaders/fog_of_war.gdshader",
		"kind": "shader",
		"placeholder": true,
		"size": null,
		"sha256": null
	}
}

## 短名别名 -> 规范 id（兼容需求中的简称，如 plains / forest_a）
const ALIASES := {
	"plains": "ground_plains",
	"lush": "ground_lush",
	"forest": "ground_forest",
	"marsh": "ground_marsh",
	"vein": "ground_vein",
	"blight": "ground_blight",
	"water": "ground_water",
	"wasteland": "ground_wasteland",
	"forest_a": "prop_forest_a",
	"forest_b": "prop_forest_b",
	"mountain_a": "prop_mountain_a",
	"mountain_b": "prop_mountain_b",
	"ruins_l": "prop_ruins_l",
	"ruins_s": "prop_ruins_s",
	"rock_a": "prop_rock_a",
	"tree_dead": "prop_tree_dead"
}

static var _fallback_texture_cache: Texture2D = null


## 解析短名/规范 id，未知返回空串。
static func _canonical_id(id: String) -> String:
	if ENTRIES.has(id):
		return id
	if ALIASES.has(id):
		return String(ALIASES[id])
	return ""


## 取素材路径；未知 id 返回兜底占位图路径。
static func get_path(id: String) -> String:
	var key := _canonical_id(id)
	if key.is_empty():
		return FALLBACK_PATH
	return String(ENTRIES[key]["path"])


## 是否为缺素材降级占位（未知 id 视为占位）。
static func is_placeholder(id: String) -> bool:
	var key := _canonical_id(id)
	if key.is_empty():
		return true
	return bool(ENTRIES[key]["placeholder"])


## 加载纹理；文件缺失/损坏时返回程序化 64x64 品红/黑棋盘格纹理。
static func load_texture(id: String) -> Texture2D:
	var path := get_path(id)
	if not path.is_empty() and ResourceLoader.exists(path):
		var resource = load(path)
		if resource is Texture2D:
			return resource
	return _make_fallback_texture()


## 全部规范 id（按清单顺序）。
static func all_ids() -> PackedStringArray:
	return PackedStringArray(ENTRIES.keys())


## 程序化兜底纹理：64x64 品红/黑 8px 棋盘格。
static func _make_fallback_texture() -> Texture2D:
	if _fallback_texture_cache != null:
		return _fallback_texture_cache
	var image := Image.create(64, 64, false, Image.FORMAT_RGBA8)
	for y in range(64):
		for x in range(64):
			var light := (((x >> 3) + (y >> 3)) & 1) == 0
			image.set_pixel(
				x,
				y,
				Color(1.0, 0.0, 1.0, 1.0) if light else Color(0.0, 0.0, 0.0, 1.0)
			)
	_fallback_texture_cache = ImageTexture.create_from_image(image)
	return _fallback_texture_cache
