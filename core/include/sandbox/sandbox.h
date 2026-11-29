#pragma once

#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>
#include <vector>
#include <version>

#if defined(__cpp_lib_mdspan) && __cpp_lib_mdspan >= 202207L
#include <mdspan>
#endif

namespace core {

// ============================================================================
// 1. 基础枚举与位掩码常量
// ============================================================================

inline constexpr uint32_t TICKS_PER_SOLAR_TERM = 15;
inline constexpr uint32_t SOLAR_TERMS_PER_YEAR = 24;
inline constexpr uint32_t TICKS_PER_YEAR = TICKS_PER_SOLAR_TERM * SOLAR_TERMS_PER_YEAR; // 360

enum class Error : uint8_t {
	InvalidDimensions = 0,
	OutOfBounds,
	UnknownPower,
	InsufficientEssence,
	PowerOnCooldown,
	NoTargetTribe,
	InvalidTargetTerrain,
};

[[nodiscard]] std::string_view to_string(Error error) noexcept;

enum class Terrain : uint8_t {
	Wasteland = 0,  // 荒原：通行快，基础灵气低
	Forest = 1,     // 山林：通行略慢，富产食物
	Water = 2,      // 水域：不可通行天然屏障
	SpiritVein = 3, // 灵脉：极高灵气与食物上限，排斥煞气
};

enum class Sex : uint8_t {
	Male = 0,
	Female = 1,
};

enum class HumanState : uint8_t {
	Wander = 0,    // 游荡 / 探索
	Forage = 1,    // 寻食采摘
	Flee = 2,      // 遇险逃跑
	Worship = 3,   // 绕图腾祭祀
	Combat = 4,    // 结阵围猎异兽
	Reproduce = 5, // 繁衍后代 / 求偶靠拢
};

enum class ActionType : uint8_t {
	Wander = 0,    // 漫游/探索
	Forage = 1,    // 觅食
	Flee = 2,      // 逃离凶兽或高煞气
	Reproduce = 3, // 繁衍后代
	Ritual = 4,    // 祭祀图腾/回应天道神迹
	Combat = 5,    // 结阵围猎凶兽
};

struct ActionIntent {
	ActionType type = ActionType::Wander;
	int16_t target_tx = -1;       // 目标格子 X (-1 表示无有效目标)
	int16_t target_ty = -1;       // 目标格子 Y
	uint16_t commit_ticks = 0;    // 动作最小承诺剩余时间（防抖动）
	uint16_t timeout_ticks = 0;   // 动作超时熔断倒计时（防卡死）
	float reserved_amount = 0.0f; // 已在目标格子预约的食物量
	int32_t last_failed_tile = -1;// 最近一次失败的目标格索引（临时黑名单）
	uint8_t blacklist_ticks = 0;  // 黑名单剩余冷却时间
};

enum class BeastSpecies : uint8_t {
	Herbivore = 0, // 食草异兽（鹿蜀、羬羊等）
	Predator = 1,  // 掠食凶兽（穷奇、狰、蛊雕等）
};

enum class BeastState : uint8_t {
	Patrol = 0, // 领地巡游
	Graze = 1,  // 觅食（食草兽吃草 / 凶兽猎食）
	Hunt = 2,   // 追击猎物或响应兽潮
	Flee = 3,   // 重伤退避（火焰威慑或濒死）
};

enum class Facing : uint8_t {
	Down = 0,
	Left = 1,
	Right = 2,
	Up = 3,
};

// 人族血脉特质位掩码 (Human::traits)
namespace TraitMask {
	inline constexpr uint32_t NONE = 0u;
	inline constexpr uint32_t BLIGHT_RESIST = 1u << 0; // 0x01 耐瘴：大幅减免煞气伤害
	inline constexpr uint32_t DIVINE_MIGHT = 1u << 1;  // 0x02 神力：提升生命上限与围猎伤害
	inline constexpr uint32_t LONGEVITY = 1u << 2;     // 0x04 长寿：寿命上限提升约 50%
	inline constexpr uint32_t FIRE_MASTERY = 1u << 3;  // 0x08 御火：攻击附带灼烧并震慑凶兽
}

// 部族传承技艺位掩码 (Tribe::tech_mask)
namespace TechMask {
	inline constexpr uint32_t NONE = 0u;
	inline constexpr uint32_t FIRECRAFT = 1u << 0;   // 0x01 钻木取火：降低饥饿消耗、提高进食效率与火攻加成
	inline constexpr uint32_t HUNTING = 1u << 1;     // 0x02 狩猎：允许族人主动集结围猎凶兽并获兽肉饱腹
	inline constexpr uint32_t HERBOLOGY = 1u << 2;   // 0x04 抗瘴草药：全族减免煞气伤害并加快生命恢复
	inline constexpr uint32_t ALL = FIRECRAFT | HUNTING | HERBOLOGY;
}

// 图腾崇拜类型 (Tribe::totem)
enum class TotemType : uint8_t {
	Ancestor = 0,     // 祖灵（默认初始图腾）
	Thunder = 1,      // 雷霆（目睹天雷神迹改奉，小幅提升移速与战意）
	SpiritSpring = 2, // 灵泉（沐浴聚灵神迹改奉，提升香火产出）
	BeastSlayer = 3,  // 戮妖（讨伐千年老妖改奉，提升对异兽伤害）
};

// 天道权柄类型
enum class PowerId : uint8_t {
	GatherQi = 0,      // 聚灵
	HeavenThunder = 1, // 天雷
	Enlighten = 2,     // 启迪
};

// 《大荒纪事》事件类型
enum class EventType : uint8_t {
	TribeFounded = 0,    // 部族建立（初始立族或人口繁盛分家开拓）
	TechAwakened = 1,    // 技艺觉醒（自发顿悟或天道启迪）
	GenMilestone = 2,    // 代际更替里程碑（某氏族繁衍至第 5/10/15... 代）
	DivineMiracle = 3,   // 天道神迹降临（聚灵成脉、天雷诛邪、天机启迪）
	Calamity = 4,        // 兽潮或煞潮大劫爆发
	AncientYaoBorn = 5,  // 凶兽晋升名号老妖
	AncientYaoKill = 6,  // 名号老妖屠戮聚落惨案
	AncientYaoSlain = 7, // 人族跨代讨伐诛杀老妖
	TribeMerged = 8,     // 孤寡残部并入邻近氏族
	TribeExtinct = 9,    // 氏族覆灭绝嗣
	HumanityExtinct = 10,// 大荒人族全灭（触发天道纪终）
};

enum class OverlayMode : uint8_t {
	Combined = 0, // 综合视图（青绿灵气 + 暗紫煞气 + 金黄富食点）
	Qi = 1,       // 纯灵气热力图
	Blight = 2,   // 纯煞气热力图
	Food = 3,     // 纯食物储量热力图
};

enum class EntityKind : uint8_t {
	None = 0,
	Human = 1,
	Beast = 2,
	TribeTotem = 3,
};

// ============================================================================
// 2. 全局平衡配置表
// ============================================================================

struct SimConfig {
	uint32_t default_width = 128;
	uint32_t default_height = 128;
	uint32_t max_humans = 1000;
	uint32_t max_herbivores = 120;
	uint32_t max_predators = 28;
	uint32_t max_ancient_yao = 5;

	// 初始世界投放
	uint32_t initial_tribes = 3;
	uint32_t initial_humans_per_tribe = 14; // 7 男 + 7 女
	uint32_t initial_herbivores = 36;
	uint32_t initial_predators = 8;
	uint32_t initial_blight_rifts = 3;
	float initial_essence = 100.0f;
	float max_essence = 300.0f;

	// 环境参数
	float food_growth_per_qi = 0.00038f;
	float food_blight_penalty = 0.0012f;
	float blight_diffusion_rate = 0.012f;
	float blight_natural_decay = 0.035f;
	float rift_blight_output = 0.65f;
	uint32_t calamity_min_years = 35;
	uint32_t calamity_max_years = 45;

	// 人族参数
	uint32_t human_adult_years = 16;
	uint32_t human_fertile_max_years = 45;
	uint32_t human_min_lifespan_years = 52;
	uint32_t human_max_lifespan_years = 68;
	uint32_t human_repro_cooldown_years = 7;
	float human_base_speed = 0.22f;
	float human_hunger_decay = 0.54f;
	float human_blight_damage_threshold = 25.0f;
	uint32_t tribe_split_population = 44;

	// 天道权柄参数
	float power_gather_qi_cost = 30.0f;
	float power_gather_qi_radius = 6.0f;
	uint32_t power_gather_qi_cd_ticks = 30;

	float power_thunder_cost = 45.0f;
	float power_thunder_outer_radius = 5.0f;
	float power_thunder_inner_radius = 1.8f;
	uint32_t power_thunder_cd_ticks = 50;

	float power_enlighten_cost = 60.0f;
	float power_enlighten_radius = 8.0f;
	uint32_t power_enlighten_cd_ticks = 80;
};

// ============================================================================
// 3. 核心紧凑实体与网格数据结构
// ============================================================================

struct Tile {
	Terrain terrain = Terrain::Wasteland;
	bool is_blight_rift = false;
	uint16_t rift_suppressed_ticks = 0;
	float qi = 20.0f;
	float blight = 0.0f;
	float food = 20.0f;
	float reserved_food = 0.0f; // 已被角色预约但尚未消耗的食物量
};

struct Human {
	uint32_t id = 0;
	uint32_t tribe_id = 0;
	float x = 0.0f;
	float y = 0.0f;
	float prev_x = 0.0f;
	float prev_y = 0.0f;
	float target_x = 0.0f;
	float target_y = 0.0f;
	float hp = 100.0f;
	float max_hp = 100.0f;
	float hunger = 85.0f;
	uint32_t age = 0;
	uint32_t max_age = 21600;
	uint16_t repro_cooldown = 0;
	uint16_t action_timer = 0;
	uint16_t miracle_witness_ticks = 0;
	uint16_t generation = 1;
	uint16_t given_name_id = 0;
	uint32_t traits = TraitMask::NONE;
	uint32_t target_entity_id = 0;
	Sex sex = Sex::Male;
	HumanState state = HumanState::Wander;
	Facing facing = Facing::Down;
	ActionIntent intent{};
	bool alive = true;
};

struct Beast {
	uint32_t id = 0;
	float x = 0.0f;
	float y = 0.0f;
	float prev_x = 0.0f;
	float prev_y = 0.0f;
	float home_x = 0.0f;
	float home_y = 0.0f;
	float target_x = 0.0f;
	float target_y = 0.0f;
	float hp = 120.0f;
	float max_hp = 120.0f;
	float hunger = 80.0f;
	uint32_t age = 0;
	uint32_t max_age = 180000;
	uint16_t repro_cooldown = 0;
	uint16_t attack_cooldown = 0;
	uint16_t action_timer = 0;
	uint16_t kills = 0;
	uint16_t recent_kills_in_raid = 0;
	uint16_t yao_prefix_id = 0;
	uint8_t species_name_id = 0;
	BeastSpecies species = BeastSpecies::Herbivore;
	BeastState state = BeastState::Patrol;
	Facing facing = Facing::Down;
	bool is_ancient_yao = false;
	bool raid_active = false;
	bool alive = true;
};

struct Tribe {
	uint32_t id = 0;
	uint16_t surname_id = 0;
	uint16_t color_id = 0;
	float camp_x = 0.0f;
	float camp_y = 0.0f;
	uint32_t tech_mask = TechMask::NONE;
	TotemType totem = TotemType::Ancestor;
	float faith = 0.0f;
	uint16_t blessed_births_left = 0;
	uint16_t beast_kills = 0;
	uint16_t blight_survivor_births = 0;
	uint16_t highest_gen_logged = 1;
	uint16_t member_count = 0;
	uint16_t male_count = 0;
	uint16_t female_count = 0;
	uint16_t lonely_ticks = 0;
	bool alive = true;
};

struct EventLog {
	uint64_t tick = 0;
	uint32_t year = 1;
	EventType type = EventType::TribeFounded;
	uint32_t subject_id = 0;
	uint32_t secondary_id = 0;
	uint32_t param_a = 0;
	uint32_t param_b = 0;
	uint16_t tile_x = 0;
	uint16_t tile_y = 0;
};

// ============================================================================
// 4. 命名查询与操作结果结构体（严格禁止 pair / tuple 返回值）
// ============================================================================

struct WorldStats {
	uint64_t total_ticks = 0;
	uint32_t year = 1;
	uint32_t solar_term = 0;
	uint32_t alive_humans = 0;
	uint32_t alive_tribes = 0;
	uint32_t max_generation = 0;
	uint32_t alive_herbivores = 0;
	uint32_t alive_predators = 0;
	uint32_t alive_ancient_yao = 0;
	uint32_t total_tribes_founded = 0;
	uint32_t ancient_yao_slain_count = 0;
	float heaven_essence = 0.0f;
	float max_essence = 300.0f;
	uint32_t power_cd_gather_qi = 0;
	uint32_t power_cd_thunder = 0;
	uint32_t power_cd_enlighten = 0;
	uint32_t next_calamity_year = 0;
	bool humanity_ever_existed = false;
	bool extinction_triggered = false;
};

struct CastOutcome {
	PowerId power = PowerId::GatherQi;
	float essence_spent = 0.0f;
	uint32_t affected_humans = 0;
	uint32_t affected_beasts = 0;
	uint32_t target_tribe_id = 0;
	uint32_t unlocked_tech = 0;
	bool spirit_vein_created = false;
};

struct PickedTarget {
	EntityKind kind = EntityKind::None;
	uint32_t id = 0;
	float distance = 0.0f;
};

// ============================================================================
// 5. WorldSim 模拟主类接口
// ============================================================================

#if defined(__cpp_lib_mdspan) && __cpp_lib_mdspan >= 202207L
template <typename T>
using GridSpan2D = std::mdspan<T, std::dextents<size_t, 2>>;
#else
template <typename T>
struct GridSpan2D {
	T* ptr = nullptr;
	size_t rows = 0;
	size_t cols = 0;

	[[nodiscard]] constexpr T& operator[](size_t y, size_t x) const noexcept {
		return ptr[y * cols + x];
	}
	[[nodiscard]] constexpr size_t extent(size_t dim) const noexcept {
		return dim == 0 ? rows : cols;
	}
};
#endif

class WorldSim {
public:
	using TileGrid = GridSpan2D<Tile>;
	using ConstTileGrid = GridSpan2D<const Tile>;

	WorldSim() noexcept = default;

	[[nodiscard]] std::expected<void, Error> init_world(
		uint32_t width,
		uint32_t height,
		uint64_t seed,
		const SimConfig& config = SimConfig{}
	) noexcept;

	void step(uint32_t steps = 1) noexcept;

	[[nodiscard]] std::expected<CastOutcome, Error> cast_power(
		PowerId power,
		int32_t tile_x,
		int32_t tile_y
	) noexcept;

	[[nodiscard]] uint32_t width() const noexcept { return m_width; }
	[[nodiscard]] uint32_t height() const noexcept { return m_height; }
	[[nodiscard]] uint64_t seed() const noexcept { return m_seed; }
	[[nodiscard]] WorldStats stats() const noexcept;

	[[nodiscard]] TileGrid grid() noexcept {
		return TileGrid{m_tiles.data(), static_cast<size_t>(m_height), static_cast<size_t>(m_width)};
	}
	[[nodiscard]] ConstTileGrid grid() const noexcept {
		return ConstTileGrid{m_tiles.data(), static_cast<size_t>(m_height), static_cast<size_t>(m_width)};
	}

	[[nodiscard]] std::span<const Tile> tiles() const noexcept { return m_tiles; }
	[[nodiscard]] std::span<const Human> humans() const noexcept { return m_humans; }
	[[nodiscard]] std::span<const Beast> beasts() const noexcept { return m_beasts; }
	[[nodiscard]] std::span<const Tribe> tribes() const noexcept { return m_tribes; }

	[[nodiscard]] std::optional<Human> find_human(uint32_t id) const noexcept;
	[[nodiscard]] std::optional<Beast> find_beast(uint32_t id) const noexcept;
	[[nodiscard]] std::optional<Tribe> find_tribe(uint32_t id) const noexcept;

	[[nodiscard]] PickedTarget pick_nearest(float world_x, float world_y, float max_radius) const noexcept;

	[[nodiscard]] std::vector<EventLog> pop_event_logs() noexcept;

	[[nodiscard]] static std::string_view tribe_surname(uint16_t surname_id) noexcept;
	[[nodiscard]] static std::string_view human_given_name(Sex sex, uint16_t name_id) noexcept;
	[[nodiscard]] static std::string_view yao_prefix(uint16_t prefix_id) noexcept;
	[[nodiscard]] static std::string_view beast_species_name(BeastSpecies species, uint8_t name_id) noexcept;
	[[nodiscard]] static std::string_view solar_term_name(uint32_t term_index) noexcept;

private:
	void rebuild_spatial_grids() noexcept;
	void step_environment() noexcept;
	void step_humans_and_tribes() noexcept;
	void step_beasts() noexcept;
	void step_economy_and_checks() noexcept;
	void compact_dead_entities() noexcept;
	void release_human_reservation(Human& hm) noexcept;
	void kill_human(Human& hm) noexcept;
	void push_event(
		EventType type,
		uint32_t subject_id,
		uint32_t secondary_id,
		uint32_t param_a,
		uint32_t param_b,
		float wx,
		float wy
	) noexcept;

	uint32_t m_width = 0;
	uint32_t m_height = 0;
	uint64_t m_seed = 0;
	uint64_t m_rng_state[4]{};
	uint64_t m_tick_count = 0;
	SimConfig m_cfg{};

	float m_heaven_essence = 100.0f;
	uint32_t m_cd_gather_qi = 0;
	uint32_t m_cd_thunder = 0;
	uint32_t m_cd_enlighten = 0;
	uint64_t m_next_calamity_tick = 0;
	uint32_t m_calamity_count = 0;
	uint32_t m_next_human_id = 1;
	uint32_t m_next_beast_id = 1;
	uint32_t m_next_tribe_id = 1;
	uint32_t m_ancient_yao_slain_count = 0;
	bool m_humanity_ever_existed = false;
	bool m_extinction_logged = false;

	std::vector<Tile> m_tiles;
	std::vector<Human> m_humans;
	std::vector<Beast> m_beasts;
	std::vector<Tribe> m_tribes;
	std::vector<EventLog> m_event_logs;

	// 内部平面网格索引缓冲（避免每帧堆分配）
	std::vector<int32_t> m_human_grid_head;
	std::vector<int32_t> m_human_grid_next;
	std::vector<int32_t> m_beast_grid_head;
	std::vector<int32_t> m_beast_grid_next;
	std::vector<float> m_blight_scratch;
	std::vector<uint8_t> m_main_land_mask;
	std::vector<Human> m_newborn_buffer;
};

} // namespace core
