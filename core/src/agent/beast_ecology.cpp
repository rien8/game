// 异兽生态与兽袭实现（P1.3）。行为与数值语义见 agent/beast_ecology.h 顶部注释。

#include "agent/beast_ecology.h"

#include "data/domain_defs.h"
#include "data/species_defs.h"
#include "world/map_types.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace core::agent {

namespace {

inline constexpr std::size_t SPECIES_TOTAL = static_cast<std::size_t>(core::data::Species::Count);
inline constexpr std::size_t DOMAIN_TOTAL = static_cast<std::size_t>(core::data::Domain::Count);

// 随机取陆地格的尝试次数（水域占比约 11%，8 次几乎必然命中）。
inline constexpr uint32_t LAND_PROBE_ATTEMPTS = 8;
// 初始铺种群 / 缓慢补种时"选格-选种"的整轮尝试次数。
inline constexpr uint32_t WILDLIFE_SPAWN_ATTEMPTS = 32;
// 兽袭落点：目标周围环带的 Chebyshev 半径范围。
inline constexpr int32_t RAID_RING_MIN = 6;
inline constexpr int32_t RAID_RING_MAX = 10;
inline constexpr uint32_t RAID_PLACEMENT_ATTEMPTS = 24;

// 生态层每 tick 行为参数。
inline constexpr int32_t WANDER_PER_MILLE = 250; // 25% 概率游荡一格
inline constexpr uint32_t REGEN_DIVISOR = 50;    // 每 tick 回血 = hp_max / 50
inline constexpr std::size_t DEAD_COMPACT_FACTOR = 4; // 死体 >= 总数 1/4 时压缩一次

// 兽袭规模公式参数（见 compute_raid_size）。
inline constexpr uint32_t RAID_BASE_CONSTANT = 2;
inline constexpr uint32_t RAID_POP_DIVISOR = 5;
inline constexpr Ticks RAID_GROWTH_PERIOD_TICKS = 60;
inline constexpr int64_t RAID_GROWTH_MAX = 8;

struct Placement {
	TilePos pos{};
	bool valid = false;
};

struct SpeciesPick {
	core::data::Species species{};
	bool valid = false;
};

[[nodiscard]] uint32_t scaled_hp_max(core::data::Species species, PerMille power_mul) noexcept {
	const int64_t scaled = apply_per_mille(static_cast<int64_t>(beast_max_hp(species)), power_mul);
	return scaled <= 0 ? 1u : static_cast<uint32_t>(scaled);
}

[[nodiscard]] bool passable_at(const WorldMap& map, TilePos pos) noexcept {
	const int32_t width = static_cast<int32_t>(map.width());
	const int32_t height = static_cast<int32_t>(map.height());
	if (!tile_in_bounds(pos, width, height)) {
		return false;
	}
	return map.tile_at(pos.x, pos.y).biome != core::world::Biome::Water;
}

[[nodiscard]] Placement pick_random_land_tile(const WorldMap& map, Rng& rng) noexcept {
	const uint32_t width = map.width();
	const uint32_t height = map.height();
	if (width == 0 || height == 0) {
		return {};
	}
	for (uint32_t attempt = 0; attempt < LAND_PROBE_ATTEMPTS; ++attempt) {
		const TilePos pos{
			.x = static_cast<int32_t>(rng.below(width)),
			.y = static_cast<int32_t>(rng.below(height)),
		};
		if (passable_at(map, pos)) {
			return Placement{.pos = pos, .valid = true};
		}
	}
	return {};
}

[[nodiscard]] bool needs_yao_keep_out(core::data::Species species) noexcept {
	const core::data::BeastTier tier = core::data::species_def(species).tier;
	return tier == core::data::BeastTier::YaoKing || tier == core::data::BeastTier::Calamity;
}

[[nodiscard]] bool inside_yao_keep_out(TilePos pos, TilePos player_spawn) noexcept {
	return tile_chebyshev(pos, player_spawn) < static_cast<int32_t>(core::world::YAO_KEEP_OUT_RADIUS);
}

// 按该域 fauna 权重抽一个物种（weight 已在 validate_domain_defs() 里保证非零）。
[[nodiscard]] SpeciesPick pick_domain_species(core::data::Domain domain, Rng& rng) noexcept {
	const core::data::DomainDef& def = core::data::domain_def(domain);
	uint32_t total_weight = 0;
	for (uint8_t slot = 0; slot < def.fauna_count; ++slot) {
		total_weight += def.fauna[slot].weight;
	}
	if (total_weight == 0) {
		return {};
	}
	uint32_t roll = rng.below(total_weight);
	for (uint8_t slot = 0; slot < def.fauna_count; ++slot) {
		const core::data::SpeciesWeight& entry = def.fauna[slot];
		if (roll < entry.weight) {
			return SpeciesPick{.species = entry.species, .valid = true};
		}
		roll -= entry.weight;
	}
	return {};
}

// 兽袭兵种：优先该域 fauna 里的凶兽（掠食者）；退化到全图凶兽，再退化到任意凶兽。
[[nodiscard]] SpeciesPick pick_predator_species(core::data::Domain domain, Rng& rng) noexcept {
	const core::data::DomainDef& def = core::data::domain_def(domain);
	uint32_t total_weight = 0;
	for (uint8_t slot = 0; slot < def.fauna_count; ++slot) {
		const core::data::SpeciesWeight& entry = def.fauna[slot];
		if (core::data::species_def(entry.species).tier == core::data::BeastTier::Fierce) {
			total_weight += entry.weight;
		}
	}
	if (total_weight > 0) {
		uint32_t roll = rng.below(total_weight);
		for (uint8_t slot = 0; slot < def.fauna_count; ++slot) {
			const core::data::SpeciesWeight& entry = def.fauna[slot];
			if (core::data::species_def(entry.species).tier != core::data::BeastTier::Fierce) {
				continue;
			}
			if (roll < entry.weight) {
				return SpeciesPick{.species = entry.species, .valid = true};
			}
			roll -= entry.weight;
		}
	}

	std::array<core::data::Species, 16> candidates{};
	std::size_t count = 0;
	for (std::size_t i = 0; i < SPECIES_TOTAL; ++i) {
		const core::data::Species species = static_cast<core::data::Species>(i);
		if (core::data::species_def(species).tier != core::data::BeastTier::Fierce) {
			continue;
		}
		if (count >= candidates.size()) {
			break;
		}
		if (core::data::species_lives_in(species, domain)) {
			candidates[count] = species;
			++count;
		}
	}
	if (count == 0) {
		// 最后兜底：任何凶兽都可以作为兽潮兵种（数据完整性由 data 层保证至少 8 种）。
		for (std::size_t i = 0; i < SPECIES_TOTAL; ++i) {
			const core::data::Species species = static_cast<core::data::Species>(i);
			if (core::data::species_def(species).tier != core::data::BeastTier::Fierce) {
				continue;
			}
			candidates[count] = species;
			++count;
			if (count >= candidates.size()) {
				break;
			}
		}
	}
	if (count == 0) {
		return {};
	}
	const uint32_t index = rng.below(static_cast<uint32_t>(count));
	return SpeciesPick{.species = candidates[static_cast<std::size_t>(index)], .valid = true};
}

void append_beast(BeastPool& pool, core::data::Species species, TilePos pos, Rng& rng, PerMille power_mul) noexcept {
	if (!pool.next_id.valid()) {
		pool.next_id = BeastId::from(1u);
	}
	const uint32_t hp_max = scaled_hp_max(species, power_mul);
	const uint16_t lifespan = core::data::species_def(species).lifespan_years;
	const uint16_t age = static_cast<uint16_t>(rng.range(0, static_cast<int32_t>(lifespan / 2u)));
	pool.beasts.push_back(Beast{
		.id = pool.next_id,
		.species = species,
		.pos = pos,
		.territory_center = pos,
		.territory_radius = static_cast<uint8_t>(rng.range(1, 6)),
		.hp = hp_max,
		.hp_max = hp_max,
		.age_years = age,
		.kills = 0,
		.mutation_mask = 0,
		.alive = true,
	});
	pool.next_id = BeastId::from(pool.next_id.raw() + 1u);
}

void count_species_by_domain(
	const BeastPool& pool,
	const DomainLayout& layout,
	std::array<std::array<uint16_t, DOMAIN_TOTAL>, SPECIES_TOTAL>& counts
) noexcept {
	for (const Beast& beast : pool.beasts) {
		if (!beast.alive) {
			continue;
		}
		const std::size_t domain_index = static_cast<std::size_t>(layout.domain_at(beast.pos));
		if (domain_index >= DOMAIN_TOTAL) {
			continue;
		}
		uint16_t& count = counts[static_cast<std::size_t>(beast.species)][domain_index];
		if (count < std::numeric_limits<uint16_t>::max()) {
			++count;
		}
	}
}

// 补 1 只：随机陆地格 → 该域的 fauna 抽样 → 校验单域单物种上限与妖王禁入半径。
[[nodiscard]] bool spawn_one_beast(
	BeastPool& pool,
	const WorldMap& map,
	const DomainLayout& layout,
	Rng& rng,
	const BeastEcologyConfig& config
) noexcept {
	std::array<std::array<uint16_t, DOMAIN_TOTAL>, SPECIES_TOTAL> counts{};
	count_species_by_domain(pool, layout, counts);

	for (uint32_t attempt = 0; attempt < WILDLIFE_SPAWN_ATTEMPTS; ++attempt) {
		const Placement spot = pick_random_land_tile(map, rng);
		if (!spot.valid) {
			continue;
		}
		const core::data::Domain domain = layout.domain_at(spot.pos);
		const std::size_t domain_index = static_cast<std::size_t>(domain);
		if (domain_index >= DOMAIN_TOTAL) {
			continue;
		}
		const SpeciesPick pick = pick_domain_species(domain, rng);
		if (!pick.valid) {
			continue;
		}
		const core::data::SpeciesDef& def = core::data::species_def(pick.species);
		if (counts[static_cast<std::size_t>(pick.species)][domain_index] >= def.max_population) {
			continue; // 该域该物种已到生态上限
		}
		if (needs_yao_keep_out(pick.species) && inside_yao_keep_out(spot.pos, config.player_spawn)) {
			continue; // 妖王不得进入出生点保护圈
		}
		append_beast(pool, pick.species, spot.pos, rng, config.difficulty_beast_power);
		return true;
	}
	return false;
}

} // namespace

void spawn_initial_fauna(
	BeastPool& pool,
	const WorldMap& map,
	const DomainLayout& layout,
	Rng& rng,
	const BeastEcologyConfig& config
) noexcept {
	pool.beasts.clear();
	pool.next_id = BeastId::from(1u);
	if (config.target_beasts == 0 || map.width() == 0 || map.height() == 0) {
		return;
	}

	std::array<std::array<uint16_t, DOMAIN_TOTAL>, SPECIES_TOTAL> placed{};
	uint32_t spawned = 0;
	uint32_t attempts = 0;
	const uint32_t max_attempts = config.target_beasts * 8u + 32u;

	while (spawned < config.target_beasts && attempts < max_attempts) {
		++attempts;
		const Placement spot = pick_random_land_tile(map, rng);
		if (!spot.valid) {
			continue;
		}
		const core::data::Domain domain = layout.domain_at(spot.pos);
		const std::size_t domain_index = static_cast<std::size_t>(domain);
		if (domain_index >= DOMAIN_TOTAL) {
			continue;
		}
		const SpeciesPick pick = pick_domain_species(domain, rng);
		if (!pick.valid) {
			continue;
		}
		const core::data::SpeciesDef& def = core::data::species_def(pick.species);
		const std::size_t species_index = static_cast<std::size_t>(pick.species);
		if (placed[species_index][domain_index] >= def.max_population) {
			continue;
		}
		if (needs_yao_keep_out(pick.species) && inside_yao_keep_out(spot.pos, config.player_spawn)) {
			continue;
		}
		append_beast(pool, pick.species, spot.pos, rng, config.difficulty_beast_power);
		++placed[species_index][domain_index];
		++spawned;
	}
}

void step_beast_ecology(
	BeastPool& pool,
	const WorldMap& map,
	const DomainLayout& layout,
	Rng& rng,
	Ticks /*tick*/,
	const BeastEcologyConfig& config
) noexcept {
	if (map.width() == 0 || map.height() == 0) {
		return;
	}

	// 1) 领地游荡 + 自然回血（生态层只改 pos / hp，不做战斗与死亡判定）。
	for (Beast& beast : pool.beasts) {
		if (!beast.alive) {
			continue;
		}
		if (beast.hp < beast.hp_max) {
			uint32_t regen = beast.hp_max / REGEN_DIVISOR;
			if (regen == 0) {
				regen = 1;
			}
			const uint32_t missing = beast.hp_max - beast.hp;
			beast.hp = missing <= regen ? beast.hp_max : beast.hp + regen;
		}
		if (!rng.chance_per_mille(WANDER_PER_MILLE)) {
			continue;
		}
		const std::size_t direction_index =
			static_cast<std::size_t>(rng.below(static_cast<uint32_t>(TILE_NEIGHBORS8.size())));
		const TilePos next = tile_add(beast.pos, TILE_NEIGHBORS8[direction_index]);
		if (!passable_at(map, next)) {
			continue;
		}
		if (tile_chebyshev(next, beast.territory_center) > static_cast<int32_t>(beast.territory_radius)) {
			continue; // 不离领地：妖王/凶兽的行为边界
		}
		beast.pos = next;
	}

	// 2) 死体压缩：战斗层（Phase 2）会把 alive 置 false；超过 1/4 时一次性搬移。
	uint32_t alive_count = 0;
	uint32_t dead_count = 0;
	for (const Beast& beast : pool.beasts) {
		if (beast.alive) {
			++alive_count;
		} else {
			++dead_count;
		}
	}
	if (dead_count > 0 && static_cast<std::size_t>(dead_count) * DEAD_COMPACT_FACTOR >= pool.beasts.size()) {
		std::size_t write = 0;
		for (std::size_t read = 0; read < pool.beasts.size(); ++read) {
			if (!pool.beasts[read].alive) {
				continue;
			}
			if (write != read) {
				pool.beasts[write] = pool.beasts[read];
			}
			++write;
		}
		pool.beasts.resize(write);
	}

	// 3) 数量补足：每 tick 至多 1 只，避免兽群在几年内触顶（"缓慢补足"）。
	if (alive_count < config.target_beasts) {
		(void)spawn_one_beast(pool, map, layout, rng, config);
	}
}

uint32_t compute_raid_size(uint32_t population, const BeastEcologyConfig& config, Ticks tick) noexcept {
	if (population == 0) {
		return 0;
	}
	if (tick < config.no_raid_until_tick) {
		return 0; // 开局保护：前 no_raid_until_tick 天不刷掠食兽潮
	}

	// 基础规模 = 人口 / 5 + 2（约 20% 人口，至少 2 只）。
	int64_t size = static_cast<int64_t>(RAID_BASE_CONSTANT) + static_cast<int64_t>(population) / RAID_POP_DIVISOR;
	// 难度频率系数与"盛世招妖"都会放大兽潮规模（整数 per-mille，单调非减）。
	size = apply_per_mille(size, config.difficulty_raid_freq);
	size = apply_per_mille(size, config.scale_threat_attraction);
	// 时间成长：保护期结束后每 2 个月 +1，最多 +8。
	const int64_t growth = static_cast<int64_t>((tick - config.no_raid_until_tick) / RAID_GROWTH_PERIOD_TICKS);
	size += growth > RAID_GROWTH_MAX ? RAID_GROWTH_MAX : growth;

	// 首次兽袭窗口：保护期结束后 FIRST_RAID_WINDOW_TICKS 天内规模受人口封顶。
	if (tick < config.no_raid_until_tick + FIRST_RAID_WINDOW_TICKS) {
		const int64_t cap = static_cast<int64_t>(config.first_raid_pop_cap);
		size = size > cap ? cap : size;
	}

	if (size < 0) {
		size = 0;
	}
	if (size > static_cast<int64_t>(RAID_HARD_CAP)) {
		size = static_cast<int64_t>(RAID_HARD_CAP);
	}
	return static_cast<uint32_t>(size);
}

std::expected<BeastId, core::Error> spawn_raid(
	BeastPool& pool,
	const WorldMap& map,
	const DomainLayout& layout,
	Rng& rng,
	TilePos target,
	uint32_t size,
	const BeastEcologyConfig& config
) noexcept {
	if (size == 0) {
		return std::unexpected(core::Error::InvalidArgument);
	}
	const uint32_t width = map.width();
	const uint32_t height = map.height();
	if (width == 0 || height == 0) {
		return std::unexpected(core::Error::InvalidArgument);
	}
	if (!tile_in_bounds(target, static_cast<int32_t>(width), static_cast<int32_t>(height))) {
		return std::unexpected(core::Error::OutOfBounds);
	}

	const core::data::Domain domain = layout.domain_at(target);
	BeastId leader{};
	for (uint32_t i = 0; i < size; ++i) {
		const SpeciesPick pick = pick_predator_species(domain, rng);
		if (!pick.valid) {
			break;
		}
		TilePos spot{};
		bool placed = false;
		for (uint32_t attempt = 0; attempt < RAID_PLACEMENT_ATTEMPTS; ++attempt) {
			const int32_t radius = rng.range(RAID_RING_MIN, RAID_RING_MAX);
			const std::size_t direction_index =
				static_cast<std::size_t>(rng.below(static_cast<uint32_t>(TILE_NEIGHBORS8.size())));
			const TilePos candidate = tile_add(target, tile_scale(TILE_NEIGHBORS8[direction_index], radius));
			if (!passable_at(map, candidate)) {
				continue; // 落在水里就换个环带位置
			}
			spot = candidate;
			placed = true;
			break;
		}
		if (!placed) {
			continue; // 该只放不下：跳过，允许部分成功
		}
		append_beast(pool, pick.species, spot, rng, config.difficulty_beast_power);
		if (!leader.valid()) {
			leader = pool.beasts.back().id;
		}
	}

	if (!leader.valid()) {
		return std::unexpected(core::Error::GenerationFailed);
	}
	return leader;
}

} // namespace core::agent
