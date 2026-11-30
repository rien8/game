// 先遣开拓队实现 (plan §2.6 / design doc §4.3): 组建、行军、遭遇、定居与多聚落调拨。
//
// 抽象遭遇（Q5「日常小接触 → 抽象结算」，不触发战棋）公式见 vanguard.h 头注释：
//   enemy_power = 40 + rng.below(80)              // 40..119
//   party_power = member_count × 30 + supplies_days
//   party_won   = party_power >= enemy_power
//   战败：members_lost = ceil(member_count × 300‰)，口粮 ×2/3，全员/口粮归零则失活。
//
// 数值均为 P1.6 初始平衡值（VanguardRules 默认值），P1.9 扫参。

#include "tribe/vanguard.h"

#include "base/error.h"
#include "base/fixed_types.h"
#include "base/grid.h"
#include "base/rng.h"
#include "data/defs_common.h"
#include "data/scale_defs.h"
#include "data/tech_defs.h"
#include "tribe/policy.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"
#include "world/map_types.h"
#include "world/world_map.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <vector>

namespace core::tribe {
namespace {

using core::data::ResourceAmount;
using core::data::ResourceKind;
using core::data::StarterKitId;
using core::data::Tech;

// 组建消耗（VanguardRules 默认值：粮 200 / 木 100 / 石 50）。
[[nodiscard]] constexpr std::array<ResourceAmount, 3> vanguard_costs(const VanguardRules& rules) noexcept {
	return {{
		ResourceAmount{.kind = ResourceKind::Grain, .amount = rules.cost_grain},
		ResourceAmount{.kind = ResourceKind::Wood, .amount = rules.cost_wood},
		ResourceAmount{.kind = ResourceKind::Stone, .amount = rules.cost_stone},
	}};
}

[[nodiscard]] Vanguard* find_vanguard(VanguardPool& pool, VanguardId id) noexcept {
	if (!id.valid()) {
		return nullptr;
	}
	for (Vanguard& vanguard : pool.vanguards) {
		if (vanguard.id == id) {
			return &vanguard;
		}
	}
	return nullptr;
}

// 大地图移动可行性：越界、水域（Biome::Water）不可进入；DomainLayout 有效时
// 还要求落在其范围内。
[[nodiscard]] bool tile_walkable(
	const WorldMap& map,
	const DomainLayout& layout,
	TilePos pos,
	bool water_travel
) noexcept {
	if (pos.x < 0 || pos.y < 0) {
		return false;
	}
	if (static_cast<uint32_t>(pos.x) >= map.width() || static_cast<uint32_t>(pos.y) >= map.height()) {
		return false;
	}
	if (layout.valid() && !layout.in_bounds(pos)) {
		return false;
	}
	// P1.9：拥有独木舟后先遣队可涉水（大泽域的水网/岛屿地图必需）。
	return water_travel || map.tile_at(pos.x, pos.y).biome != core::world::Biome::Water;
}

[[nodiscard]] constexpr int32_t axis_direction(int32_t remaining) noexcept {
	return remaining > 0 ? 1 : (remaining < 0 ? -1 : 0);
}

// ceil(value × per_mille / 1000)，per_mille ≤ 0 时返回 0。
[[nodiscard]] constexpr uint32_t ceil_per_mille(uint32_t value, core::PerMille per_mille) noexcept {
	if (per_mille <= 0) {
		return 0;
	}
	const int64_t scaled = static_cast<int64_t>(value) * static_cast<int64_t>(per_mille);
	return static_cast<uint32_t>((scaled + core::PER_MILLE_ONE - 1) / core::PER_MILLE_ONE);
}

// 队伍 id 分配：优先用 pool.next_id；否则从现有最大 id + 1 起，并跳过已占用的号。
[[nodiscard]] VanguardId allocate_vanguard_id(VanguardPool& pool) noexcept {
	uint32_t next = pool.next_id.raw();
	if (next == 0) {
		next = 1;
	}
	for (const Vanguard& vanguard : pool.vanguards) {
		if (vanguard.id.valid() && vanguard.id.raw() >= next) {
			next = vanguard.id.raw() + 1;
		}
	}
	pool.next_id = VanguardId::from(next + 1);
	return VanguardId::from(next);
}

// 新聚落 id 分配：settlements 现有最大 id + 1（SettlementId 从 1 开始）。
[[nodiscard]] SettlementId allocate_settlement_id(std::span<const Settlement> settlements) noexcept {
	uint32_t next = 1;
	for (const Settlement& settlement : settlements) {
		if (settlement.id.valid() && settlement.id.raw() >= next) {
			next = settlement.id.raw() + 1;
		}
	}
	return SettlementId::from(next);
}

} // namespace

std::expected<VanguardId, core::Error> form_vanguard(
	VanguardPool& pool,
	Settlement& origin,
	const Tribe& tribe,
	std::span<const HumanId> members,
	TilePos target
) noexcept {
	const VanguardRules rules{};
	if (members.empty() || members.size() > VANGUARD_MEMBER_SLOTS) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (origin.population < rules.min_population) {
		return std::unexpected{core::Error::InsufficientPopulation};
	}
	if (members.size() > static_cast<std::size_t>(origin.population)) {
		return std::unexpected{core::Error::InsufficientPopulation};
	}
	// 交通科技术语：has_tech 是「已点亮」（Q12），木轮推车或独木舟任一即可。
	if (!has_tech(tribe, Tech::Wheelbarrow) && !has_tech(tribe, Tech::DugoutCanoe)) {
		return std::unexpected{core::Error::PrerequisiteMissing};
	}
	const std::array<ResourceAmount, 3> costs = vanguard_costs(rules);
	if (!stock_covers(origin.stock, costs)) {
		return std::unexpected{core::Error::InsufficientResource};
	}

	// 成员必须是合法且互不重复的 HumanId。
	for (std::size_t index = 0; index < members.size(); ++index) {
		if (!members[index].valid()) {
			return std::unexpected{core::Error::InvalidArgument};
		}
		for (std::size_t other = 0; other < index; ++other) {
			if (members[other] == members[index]) {
				return std::unexpected{core::Error::InvalidArgument};
			}
		}
	}
	// 归属校验：tribe 层没有全局人口表，只能在 origin.jobs 有登记时按登记校验；
	// jobs 为空（sim 层尚未同步）时视为调用方已完成归属校验。
	if (!origin.jobs.empty()) {
		for (const HumanId member : members) {
			const auto found = std::find_if(
				origin.jobs.begin(),
				origin.jobs.end(),
				[member](const JobAssignment& job) noexcept { return job.human == member; }
			);
			if (found == origin.jobs.end()) {
				return std::unexpected{core::Error::NotFound};
			}
		}
	}

	// 扣资源 + 扣人口 + 从岗位表移除（保持 jobs.size() == population 的内部口径）。
	stock_spend(origin.stock, costs);
	origin.population = static_cast<uint16_t>(
		origin.population - static_cast<uint16_t>(members.size())
	);
	for (const HumanId member : members) {
		const auto found = std::find_if(
			origin.jobs.begin(),
			origin.jobs.end(),
			[member](const JobAssignment& job) noexcept { return job.human == member; }
		);
		if (found != origin.jobs.end()) {
			origin.jobs.erase(found);
		}
	}

	Vanguard vanguard{};
	vanguard.id = allocate_vanguard_id(pool);
	vanguard.origin = origin.id;
	for (std::size_t index = 0; index < members.size(); ++index) {
		vanguard.members[index] = members[index];
	}
	vanguard.member_count = static_cast<uint8_t>(members.size());
	vanguard.pos = origin.center;
	vanguard.target = target;
	vanguard.supplies_days = rules.default_supplies;
	vanguard.travel_days = 0;
	vanguard.days_since_encounter = 0;
	vanguard.arrived = false;
	vanguard.settled = false;
	vanguard.alive = true;

	const VanguardId assigned_id = vanguard.id;
	pool.vanguards.push_back(vanguard);
	return assigned_id;
}

std::expected<void, core::Error> move_vanguard(
	VanguardPool& pool,
	VanguardId id,
	TilePos target
) noexcept {
	Vanguard* vanguard = find_vanguard(pool, id);
	if (vanguard == nullptr) {
		return std::unexpected{core::Error::NotFound};
	}
	if (vanguard->settled) {
		return std::unexpected{core::Error::InvalidState};
	}
	if (!vanguard->alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	vanguard->target = target;
	vanguard->arrived = vanguard->pos == target;
	return {};
}

VanguardStepResult step_vanguard(
	VanguardPool& pool,
	VanguardId id,
	const WorldMap& map,
	const DomainLayout& layout,
	core::Rng& rng,
	const VanguardRules& rules
) noexcept {
	VanguardStepResult result{};
	Vanguard* vanguard = find_vanguard(pool, id);
	if (vanguard == nullptr) {
		return result;
	}
	result.settled = vanguard->settled;
	if (vanguard->settled || !vanguard->alive) {
		return result;
	}
	if (vanguard->pos == vanguard->target) {
		vanguard->arrived = true;
		result.arrived = true;
		return result;
	}

	// --- 1. 朝目标走 1 格：先 x 后 y，该轴不可走则换另一轴；两轴皆堵原地等待。 ----
	const int32_t dx = vanguard->target.x - vanguard->pos.x;
	const int32_t dy = vanguard->target.y - vanguard->pos.y;
	bool moved = false;
	if (dx != 0) {
		const TilePos candidate{.x = vanguard->pos.x + axis_direction(dx), .y = vanguard->pos.y};
		if (tile_walkable(map, layout, candidate, rules.water_travel)) {
			vanguard->pos = candidate;
			moved = true;
		}
	}
	if (!moved && dy != 0) {
		const TilePos candidate{.x = vanguard->pos.x, .y = vanguard->pos.y + axis_direction(dy)};
		if (tile_walkable(map, layout, candidate, rules.water_travel)) {
			vanguard->pos = candidate;
			moved = true;
		}
	}
	// moved == false：被水/边界挡住，原地等待一天（口粮照常消耗）。

	// --- 2. 行军日推进：travel_days++、supplies_days--。 ------------------------
	if (vanguard->travel_days < 0xFFFFu) {
		++vanguard->travel_days;
	}
	if (vanguard->days_since_encounter < 0xFFu) {
		++vanguard->days_since_encounter;
	}
	if (vanguard->supplies_days > 0) {
		--vanguard->supplies_days;
	}
	if (vanguard->supplies_days == 0) {
		// 口粮归零：队伍失活（plan §2.6「归零则队伍受损」）。
		vanguard->alive = false;
		return result;
	}

	// --- 3. 抵达判定：到达即停，不再消耗口粮、不再掷遭遇。 ----------------------
	if (vanguard->pos == vanguard->target) {
		vanguard->arrived = true;
		result.arrived = true;
		return result;
	}

	// --- 4. 抽象遭遇（Q5 日常小接触）------------------------------------------
	if (!rng.chance_per_mille(rules.encounter_chance_per_mille)) {
		return result;
	}
	VanguardEncounter encounter{};
	encounter.occurred = true;
	encounter.enemy_power = 40u + rng.below(80u);
	const uint32_t party_power =
		static_cast<uint32_t>(vanguard->member_count) * 30u + static_cast<uint32_t>(vanguard->supplies_days);
	encounter.party_won = party_power >= encounter.enemy_power;
	if (!encounter.party_won) {
		const uint32_t lost = ceil_per_mille(
			static_cast<uint32_t>(vanguard->member_count),
			rules.members_lost_on_encounter_per_mille
		);
		const uint8_t lost_clamped = static_cast<uint8_t>(
			lost > static_cast<uint32_t>(vanguard->member_count) ? vanguard->member_count : lost
		);
		encounter.members_lost = lost_clamped;
		vanguard->member_count = static_cast<uint8_t>(vanguard->member_count - lost_clamped);
		vanguard->supplies_days = static_cast<uint8_t>(
			static_cast<uint32_t>(vanguard->supplies_days) * 2u / 3u
		);
		encounter.supplies_lost = true;
		if (vanguard->member_count == 0 || vanguard->supplies_days == 0) {
			vanguard->alive = false;
		}
	}
	vanguard->days_since_encounter = 0;
	result.encounter = encounter;
	return result;
}

std::expected<SettlementId, core::Error> settle_vanguard(
	VanguardPool& pool,
	VanguardId id,
	std::vector<Settlement>& settlements,
	const Tribe& tribe
) noexcept {
	Vanguard* vanguard = find_vanguard(pool, id);
	if (vanguard == nullptr) {
		return std::unexpected{core::Error::NotFound};
	}
	if (vanguard->settled) {
		return std::unexpected{core::Error::AlreadyExists};
	}
	if (!vanguard->alive) {
		return std::unexpected{core::Error::EntityDead};
	}
	if (!vanguard->arrived) {
		return std::unexpected{core::Error::InvalidState};
	}
	for (const Settlement& settlement : settlements) {
		if (settlement.center == vanguard->pos) {
			return std::unexpected{core::Error::AlreadyExists};
		}
	}

	Settlement settlement{};
	settlement.id = allocate_settlement_id(settlements);
	settlement.owner = tribe.id;
	settlement.center = vanguard->pos;
	settlement.territory_radius = 1;
	settlement.population = vanguard->member_count;
	settlement.is_capital = false;

	// 初始建筑包只取「建筑部分」：队伍在行军/遭遇里已经消耗过随队资源，不再重复发放。
	const auto applied = apply_starter_kit(settlement, StarterKitId::SmallClanBrief);
	if (!applied.has_value()) {
		return std::unexpected{applied.error()};
	}
	settlement.stock = Stock{};

	// 幸存成员（members 前 member_count 个）直接按默认政令落到岗位上，新聚落当天可运转。
	const std::span<const HumanId> survivors{
		vanguard->members.data(),
		static_cast<std::size_t>(vanguard->member_count),
	};
	const auto assigned = assign_jobs(settlement, survivors);
	if (!assigned.has_value()) {
		return std::unexpected{assigned.error()};
	}

	const SettlementId new_id = settlement.id;
	settlements.push_back(settlement);
	vanguard->settled = true;
	return new_id;
}

std::expected<void, core::Error> transfer_resources(
	Tribe& tribe,
	Settlement& from,
	Settlement& to,
	core::data::ResourceKind kind,
	uint32_t amount
) noexcept {
	if (static_cast<std::size_t>(kind) >= static_cast<std::size_t>(ResourceKind::Count)) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	if (&from == &to) {
		return std::unexpected{core::Error::InvalidArgument};
	}
	// 驿道商路：跨聚落自动调配的前提（design doc §4.1 城防开拓 T3）。
	if (!has_tech(tribe, Tech::PostRoads)) {
		return std::unexpected{core::Error::PrerequisiteMissing};
	}
	if (amount == 0) {
		return {};
	}
	if (amount > static_cast<uint32_t>(std::numeric_limits<int32_t>::max())) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	// all-or-nothing：先整笔判定，再两边同时记账。
	const int32_t available = stock_amount(from.stock, kind);
	if (available < static_cast<int32_t>(amount)) {
		return std::unexpected{core::Error::InsufficientResource};
	}
	stock_add(from.stock, kind, -static_cast<int32_t>(amount));
	stock_add(to.stock, kind, static_cast<int32_t>(amount));
	return {};
}

uint16_t total_population(const Tribe& tribe, std::span<const Settlement> settlements) noexcept {
	uint32_t total = 0;
	for (const Settlement& settlement : settlements) {
		if (settlement.owner == tribe.id) {
			total += static_cast<uint32_t>(settlement.population);
		}
	}
	return static_cast<uint16_t>(std::min<uint32_t>(total, 0xFFFFu));
}

} // namespace core::tribe
