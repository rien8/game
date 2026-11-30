# 接口冻结点登记

> 规则见 `execution_phases.md` §14.2：冻结点之后，公开头**只允许增字段/增枚举值/增函数**；改语义必须同步改设计基线并 bump `DATA_VERSION`。

## 冻结点 ① — P1.1 出口（base + data）

| 项 | 值 |
| --- | --- |
| 日期 | 2026-12-01 |
| gate tag | `p1.1-gate` |
| `DATA_VERSION` | 1 |

### 冻结的公开头

```text
core/include/base/
  error.h        ids.h        fixed_types.h
  rng.h          hex.h        grid.h        hash.h
core/include/data/
  defs_common.h     domain_defs.h   scale_defs.h     difficulty_defs.h
  species_defs.h    weapon_defs.h   skill_defs.h     item_defs.h
  tech_defs.h       building_defs.h loot_defs.h
```

### 表规模快照（供后续门禁比对）

| 表 | 条数 | 备注 |
| --- | --- | --- |
| `SPECIES_DEFS` | 24 | 祥 6 / 凶 8 / 妖王 6 / 灾厄 4 |
| `LOOT_TABLES` | 24 | 共 81 条掉落；妖王必含 Core 且带部位破坏 |
| `DOMAIN_DEFS` | 5 | 星级 1–5 唯一对应；灵气/煞气按基线 |
| `SPAWN_TEMPLATES` | 5 | 每条对应一个域的硬校验条件 |
| `SCALE_DEFS` / `STARTER_KITS` | 4 / 4 | 气运 0(退40)/40/80/100 |
| `DIFFICULTY_DEFS` | 3 | 仅洪荒永久死亡 |
| `TECH_DEFS` | 18 | 四主干 × 四时代 + 2 条交通支线（Q02） |
| `BUILDING_DEFS` | 21 | 含 3 座聚落核心 |
| `SKILL_DEFS` | 48 | 普攻 1 + 四定位 + 神兵绝技 |
| `WEAPON_DEFS` | 36 | 11 类全覆盖，每类 ≥2 |
| `ITEM_DEFS` | 19 | 前 7 项与 `LootKind` 同序 |
| `FATE_OPTION_DEFS` | 8 | 3 词条 / 3 遗物 / 2 灵兽 |

### 冻结点生效的验证证据

- 编译期：每个表 `consteval validate_*()` + `static_assert`（id == 下标、区间、引用完整性）。
- 运行期：`sim_cli data_check` → **878 项检查通过**（门禁 G3）。
- 单测：`unit_tests` 51 条全绿，其中 `data.*` 18 条覆盖跨表关系（栖息位掩码 ↔ 域动物群、掉落 ↔ 物种、科技前置 DAG 无环、武器 ↔ 战技、规模 ↔ 初始建筑包）。
- 确定性：`base/rng.h` 分流独立、`base/hash.h` FNV-1a 固定；瓦片 golden 8/8 未受影响。

## 冻结点 ② — P1.3 出口（agent）

- `core/include/agent/attributes.h`（Attr/Attrs/派生数值）、`equipment.h`、`intent.h`、
  `human.h`、`beast.h`、`utility_ai.h`、`beast_ecology.h` 结构定型。
- P1.9 只改数值（出生率、饥荒致死、兽袭权重），未改结构。

## 冻结点 ③ — P1.7 出口（sim）

- `core/include/sim/{world_sim,commands,events,snapshot,start_config,combat_resolver}.h`
  结构定型：13 条指令、7 步 tick、SoA 快照、`StartConfig` 字段。
- P1.9 增补（只增不改）：
  - `StartConfig::tuning`（`sim/balance.h`，14 个平衡参数）
  - `StartConfig::extra_population`（A7 基准注入，正常开局恒 0）
  - `tribe::VanguardRules::water_travel`（独木舟涉水，默认 false）
- **平衡基线 v2（数值改动，结构未动）**：采石场造价、猎人营地粮产、`FORAGE` 6000、
  `BIRTH_PER_MILLE_PER_PERSON` 3、`STARVATION_DEATH_PER_MILLE` 6、`BASE_CAMP_CAPACITY` 8、
  `RAID_ENEMY_POWER_PER_BEAST` 42、守卫/建筑减伤、先遣队口粮 40 天、天罚阈值 68。
  详见 `balance_report.md` §1；任何回退都会让 A2/A3/A4 失败。
