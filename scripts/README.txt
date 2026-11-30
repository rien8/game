P4.0 素材管线说明（《大荒天道》Godot 4）
=========================================

本文件由 P4.0 追加；旧脚本 prepare_map_assets.py / prepare_role_assets.py 保持只读未改动。

一、入口
  python scripts/prepare_all_assets.py                 # 生成/刷新素材与清单（幂等）
  python scripts/prepare_all_assets.py --check         # 只校验清单完整性与文件存在，不写盘
  python scripts/prepare_all_assets.py --root game/assets
  python scripts/prepare_all_assets.py --force         # 强制重规范化并覆盖已入库产物

  退出码：0 = 成功（含占位降级成功）；1 = 清单自身损坏 / --check 发现缺失。
  环境：python 3.10+；Pillow 可选（可用则做真实素材规范化；不可用时仅 PNG 直通，
  占位图始终由标准库 zlib+struct 生成，不会失败）。

二、清单（真相源）
  scripts/asset_manifest.json          固定清单真相源（入 git，脚本读取并回写）
  game/assets/manifest.json            Godot 侧副本（入 git，与真相源内容一致）
  game/scripts/asset_manifest.gd       GDScript 只读清单（自动生成，勿手改）
  条目字段：id / kind(ground|prop|ui|sprite|shader) / path(res://) / source(实际来源文件或 null)
            / placeholder(bool) / size([w,h] 或 null) / sha256(短 16 位) / name(简称) / candidates(候选来源名)

三、来源优先级（对每个条目的候选文件名依次探测）
  1. assert/assets_raw/     本地原始素材（gitignored，可能不存在）
  2. assert/                本地透明素材包（gitignored，可能不存在）
  3. <root>（默认 game/assets）已入库产物，最后兜底
  UI 条目优先取 assert/assets_transparent_png/（已去黑底、带 alpha），其次 assets_raw/，
  再退到旧 MVP 命名（如 panel_nine_slice_ink -> panel_bg、icon_power_gather_qi -> icon_qi）。

四、降级与写盘规则
  - 缺图片来源 -> 生成 64x64 占位图（按 kind 上色 + 品红中心十字），manifest 标记 placeholder=true；
    缺着色器 -> 不落盘，manifest 标记 placeholder=true。
  - 规范化：统一 RGBA PNG、最大边 <=2048、保留 alpha；真实来源写回 manifest 记录的 res:// 路径。
  - 默认保护已入库产物：目标已是真实 PNG(<=2048) 时不再覆盖（避免旧 MVP 素材/已生成产物
    因来源分辨率不同被改写）；需要重规范化时显式 --force。
  - 输出、清单、GDScript 一律"内容未变则不写盘"，连跑第二次全部 skip（幂等）。
  - 已有真实产物但本轮找不到来源时保留文件，不降级成占位（干净工作区安全）。
  - 兜底占位图：game/assets/placeholder.png 与 game/assets/map/placeholder.png（64x64 品红/黑棋盘格，
    与 AssetManifest.load_texture() 的程序化兜底纹理同款）。

五、GDScript 用法（class_name AssetManifest）
  AssetManifest.get_path("ground_plains")      # 未知 id -> res://assets/map/placeholder.png
  AssetManifest.is_placeholder("ink_water")    # 缺素材标记
  AssetManifest.load_texture("ui_panel_bg")    # 文件缺失时返回程序化 64x64 品红/黑格 ImageTexture
  AssetManifest.all_ids()                      # PackedStringArray，全部规范 id
  短名也接受：plains / forest_a / panel_bg 等会解析到对应规范 id。
