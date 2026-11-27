外部美术贴图槽位规范（《大荒天道》）
====================================

可在 Godot 编辑器中选中 Main -> WorldViewport -> HumanMultiMesh / BeastMultiMesh，
在 EntityRenderer 脚本的 "External SpriteSheet Slots (Optional)" 中拖入自定义图集：

1. human_spritesheet（人族图集）：
   - 横向 4 列（第 0 列为待机帧，0~3 列为行走/动作循环帧）
   - 纵向 8 行：
     - 第 0~3 行：男性族人 [下, 左, 右, 上]
     - 第 4~7 行：女性族人 [下, 左, 右, 上]
   - 建议白模灰阶底色，程序会自动叠染所属氏族代表色。

2. beast_spritesheet（异兽图集）：
   - 横向 4 列
   - 纵向 12 行：
     - 第 0~3 行：食草异兽 [下, 左, 右, 上]
     - 第 4~7 行：掠食凶兽 [下, 左, 右, 上]
     - 第 8~11 行：千年老妖 [下, 左, 右, 上]
