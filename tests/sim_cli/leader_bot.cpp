// 首领机器人：五域保底解脚本 (plan §4.10 / §2.1 破局解法).
//
// 只通过 WorldSim 的公开接口操作；任何指令失败都只统计，不重试到死循环。

#include "leader_bot.h"

#include "data/building_defs.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"
#include "tribe/tribe_types.h"
#include "world/region_types.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace cli {

namespace {

using core::sim::Command;
using core::sim::FormVanguardCmd;
using core::sim::ImproveCmd;
using core::sim::QueueBuildCmd;
using core::sim::SetFocusCmd;
using core::sim::SetLaborPolicyCmd;
using core::sim::SetResearchCmd;
using core::sim::SettleVanguardCmd;
using core::tribe::has_tech;

// 五域开场科研顺序（都从 T1 开始，满足“同主干上一级”前置）。
[[nodiscard]] const std::array<core::data::Tech, 4>& tech_priority(core::data::Domain domain) noexcept {
	using core::data::Tech;
	static const std::array<std::array<Tech, 4>, 5> PRIORITIES = {{
		// 沃野平原：农耕爆铺
		{{Tech::HerbIdentification, Tech::Wheelbarrow, Tech::SlashAndBurn, Tech::Palisade}},
		// 苍莽山林：地形卡位
		{{Tech::FlintKnapping, Tech::Wheelbarrow, Tech::Palisade, Tech::BoneCarving}},
		// 天堑大泽：水战与舟运
		{{Tech::HerbIdentification, Tech::DugoutCanoe, Tech::SlashAndBurn, Tech::Wheelbarrow}},
		// 先天灵脉：速点灵气
		{{Tech::CampfireRitual, Tech::Wheelbarrow, Tech::HerbIdentification, Tech::SpiritCultivation}},
		// 荒原瘴渊：轻装重武器
		{{Tech::FlintKnapping, Tech::Wheelbarrow, Tech::Palisade, Tech::BoneCarving}},
	}};
	return PRIORITIES[static_cast<std::size_t>(domain)];
}

// 五域建造优先级（首轮闭合「粮 + 防御 + 住房」）。
[[nodiscard]] const std::array<core::data::Building, 6>& build_priority(core::data::Domain domain) noexcept {
	using core::data::Building;
	static const std::array<std::array<Building, 6>, 5> PRIORITIES = {{
		// 沃野平原：木石经济 -> 食物 -> 农田 -> 住房 -> 木栅
		{{Building::LumberCamp, Building::Quarry, Building::HunterCamp, Building::Farmland,
		  Building::ThatchHut, Building::WoodenPalisade}},
		// 苍莽山林
		{{Building::LumberCamp, Building::Quarry, Building::HunterCamp, Building::ThatchHut,
		  Building::WoodenPalisade, Building::Watchtower}},
		// 天堑大泽
		{{Building::LumberCamp, Building::Quarry, Building::WoodenPalisade, Building::HunterCamp,
		  Building::ThatchHut, Building::Watchtower}},
		// 先天灵脉：灵田是食物的关键
		{{Building::LumberCamp, Building::Quarry, Building::HunterCamp, Building::ThatchHut,
		  Building::SpiritField, Building::SpiritArrayNode}},
		// 荒原瘴渊：食物最紧缺，猎人营地优先
		{{Building::LumberCamp, Building::Quarry, Building::HunterCamp, Building::ThatchHut,
		  Building::WoodenPalisade, Building::PrimitiveWorkshop}},	}};
	return PRIORITIES[static_cast<std::size_t>(domain)];
}

[[nodiscard]] core::data::DevFocus opening_focus(core::data::Domain domain) noexcept {
	switch (domain) {
		case core::data::Domain::FertilePlains: return core::data::DevFocus::Farming;
		case core::data::Domain::VerdantForest: return core::data::DevFocus::Martial;
		case core::data::Domain::GreatMarsh: return core::data::DevFocus::Farming;
		case core::data::Domain::SpiritVein: return core::data::DevFocus::Shaman;
		case core::data::Domain::BlightWaste: return core::data::DevFocus::Crafting;
		default: return core::data::DevFocus::Farming;
	}
}

[[nodiscard]] std::array<uint16_t, core::tribe::LABOR_CHANNEL_COUNT> opening_labor(
	core::data::Domain domain
) noexcept {
	// {采集, 生产, 科研, 守卫, 狩猎}
	switch (domain) {
		case core::data::Domain::FertilePlains: return {30, 30, 15, 10, 15};
		case core::data::Domain::VerdantForest: return {30, 25, 15, 10, 20};
		case core::data::Domain::GreatMarsh: return {30, 20, 10, 20, 20};
		case core::data::Domain::SpiritVein: return {32, 23, 20, 10, 15};
		case core::data::Domain::BlightWaste: return {33, 25, 10, 12, 20};
		default: return {20, 30, 20, 20, 10};
	}
}

[[nodiscard]] const core::tribe::Settlement* player_capital(const core::sim::WorldSim& sim) noexcept {
	const auto tribes = sim.tribes();
	const auto settlements = sim.settlements();
	if (tribes.empty()) {
		return nullptr;
	}
	const core::TribeId owner = tribes.front().id;
	for (const core::tribe::Settlement& settlement : settlements) {
		if (settlement.owner == owner) {
			return &settlement;
		}
	}
	return nullptr;
}

[[nodiscard]] bool settlement_has_building(
	const core::tribe::Settlement& settlement,
	core::data::Building building
) noexcept {
	for (const core::tribe::TileImprovement& improvement : settlement.improvements) {
		if (improvement.kind == building) {
			return true;
		}
	}
	for (const core::tribe::BuildOrder& order : settlement.build_queue) {
		if (order.building == building && !order.completed) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] uint32_t player_settlement_count(const core::sim::WorldSim& sim) noexcept {
	const auto tribes = sim.tribes();
	if (tribes.empty()) {
		return 0;
	}
	const core::TribeId owner = tribes.front().id;
	uint32_t total = 0;
	for (const core::tribe::Settlement& settlement : sim.settlements()) {
		if (settlement.owner == owner) {
			++total;
		}
	}
	return total;
}

// 在 capital 周围 radius_min..radius_max 的方形环里找一块可通行陆地作为定居目标。
[[nodiscard]] bool pick_settle_target(const core::sim::WorldSim& sim, core::TilePos capital, core::TilePos& out) noexcept {
	const int32_t width = static_cast<int32_t>(sim.map().width());
	const int32_t height = static_cast<int32_t>(sim.map().height());
	for (int32_t radius = 6; radius <= 16; ++radius) {
		for (int32_t dy = -radius; dy <= radius; ++dy) {
			for (int32_t dx = -radius; dx <= radius; ++dx) {
				if (std::max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy) != radius) {
					continue;
				}
				const core::TilePos candidate{.x = capital.x + dx, .y = capital.y + dy};
				if (candidate.x < 2 || candidate.y < 2 || candidate.x >= width - 2 || candidate.y >= height - 2) {
					continue;
				}
				if (sim.map().tile_at(candidate.x, candidate.y).biome == core::world::Biome::Water) {
					continue;
				}
				out = candidate;
				return true;
			}
		}
	}
	return false;
}
// 同类建筑已建 + 在造的数量（AI 需要多座猎人营地/茅草屋来支撑人口增长）。
[[nodiscard]] uint8_t count_building(const core::tribe::Settlement& settlement, core::data::Building building) noexcept {
	uint8_t total = 0;
	for (const core::tribe::TileImprovement& improvement : settlement.improvements) {
		if (improvement.kind == building) {
			++total;
		}
	}
	for (const core::tribe::BuildOrder& order : settlement.build_queue) {
		if (order.building == building && !order.completed) {
			++total;
		}
	}
	return total;
}

// 每类建筑的复制上限（食物/住房要能随人口扩张）。
[[nodiscard]] uint8_t building_copy_cap(core::data::Building building) noexcept {
	using core::data::Building;
	switch (building) {
		case Building::HunterCamp: return 5;
		case Building::ThatchHut: return 8;
		case Building::LumberCamp: return 2;
		case Building::Quarry: return 2;
		case Building::Farmland: return 3;
		case Building::SpiritField: return 3;
		default: return 1;
	}
}
// 科技前置解析：若目标科技的前置未点亮，先研究前置（一层足够：T1 无前置）。
[[nodiscard]] core::data::Tech resolve_prerequisite(
	const core::tribe::Tribe& tribe,
	core::data::Tech tech
) noexcept {
	for (const core::data::TechDef& def : core::data::TECH_DEFS) {
		if (def.id != tech) {
			continue;
		}
		for (std::size_t index = 0; index < core::data::TECH_DEFS.size(); ++index) {
			const uint64_t bit = 1ull << index;
			if ((def.prereq_mask & bit) != 0 && !has_tech(tribe, core::data::TECH_DEFS[index].id)) {
				return core::data::TECH_DEFS[index].id;
			}
		}
		break;
	}
	return tech;
}
} // namespace

LeaderBot::LeaderBot(core::data::Domain domain) noexcept : m_domain(domain) {}

bool LeaderBot::submit(core::sim::WorldSim& sim, const Command& command) noexcept {
	++m_stats.commands_sent;
	const auto result = sim.submit(command);
	if (result) {
		++m_stats.commands_accepted;
		return true;
	}
	++m_stats.commands_rejected;
	return false;
}

void LeaderBot::set_labor(core::sim::WorldSim& sim, const std::array<uint16_t, 5>& weights) noexcept {
	const core::tribe::Settlement* capital = player_capital(sim);
	if (capital == nullptr) {
		return;
	}
	(void)submit(sim, SetLaborPolicyCmd{.settlement = capital->id, .weights = weights});
}

void LeaderBot::apply_opening(core::sim::WorldSim& sim) noexcept {
	set_labor(sim, opening_labor(m_domain));
	(void)submit(sim, SetFocusCmd{.focus = opening_focus(m_domain)});
	choose_research(sim);
	m_opening_done = true;
}

void LeaderBot::choose_research(core::sim::WorldSim& sim) noexcept {
	const auto tribes = sim.tribes();
	if (tribes.empty()) {
		return;
	}
	const core::tribe::Tribe& tribe = tribes.front();
	if (tribe.researching != core::data::Tech::Count) {
		return; // 已有在研科技
	}
	const auto& priority = tech_priority(m_domain);
	for (std::size_t offset = 0; offset < priority.size(); ++offset) {
		const std::size_t index = (m_tech_priority_index + offset) % priority.size();
		const core::data::Tech tech = priority[index];
		if (has_tech(tribe, tech)) {
			continue;
		}
		if (submit(sim, SetResearchCmd{.tech = resolve_prerequisite(tribe, tech)})) {
			m_tech_priority_index = static_cast<uint8_t>((index + 1) % priority.size());
			++m_stats.research_started;
			return;
		}
	}
	// 优先级表点完后，按 TECH_DEFS 顺序继续找可研究的（仍是公开数据）。
	for (const core::data::TechDef& def : core::data::TECH_DEFS) {
		if (has_tech(tribe, def.id)) {
			continue;
		}
		if (submit(sim, SetResearchCmd{.tech = resolve_prerequisite(tribe, def.id)})) {
			++m_stats.research_started;
			return;
		}
	}
}

void LeaderBot::try_build(core::sim::WorldSim& sim, uint32_t day) noexcept {
	// 每 2 天尝试一次，避免每 tick 刷指令。
	if (day < m_last_build_day + 2) {
		return;
	}
	m_last_build_day = day;
	// P1.9：只有人口达标（>=15，能组建先遣队）后才暂停建造攒资源；
	// 人口不足时继续造住房/食物，否则小型氏族会永远卡在 14 人。
	const core::tribe::Settlement* saving_capital = player_capital(sim);
	if (day >= 70 && player_settlement_count(sim) < 2 && saving_capital != nullptr &&
		saving_capital->population >= 15) {
		return;
	}
	const core::tribe::Settlement* capital = player_capital(sim);
	if (capital == nullptr || capital->build_queue.size() >= 2) {
		return;
	}
	const auto& priority = build_priority(m_domain);
	for (std::size_t offset = 0; offset < priority.size(); ++offset) {
		// 固定优先级顺序（不再轮转）：先伐木场把木料经济跑起来，再谈其它。
		const core::data::Building building = priority[offset % priority.size()];
		if (count_building(*capital, building) >= building_copy_cap(building)) {
			continue;
		}
		if (submit(sim, QueueBuildCmd{.settlement = capital->id, .building = building})) {
			++m_stats.buildings_queued;
			return;
		}
	}
}

void LeaderBot::try_vanguard(core::sim::WorldSim& sim, uint32_t day) noexcept {
	// A2 要求 5 年内出分聚落；每 20 天评估一次。
	if (day < 45 || day < m_last_vanguard_day + 15) {
		return;
	}
	m_last_vanguard_day = day;

	const auto tribes = sim.tribes();
	if (tribes.empty() || player_settlement_count(sim) >= 2) {
		return;
	}
	const core::tribe::Tribe& tribe = tribes.front();
	const bool has_transport =
		has_tech(tribe, core::data::Tech::Wheelbarrow) || has_tech(tribe, core::data::Tech::DugoutCanoe);
	if (!has_transport) {
		return;
	}
	const core::tribe::Settlement* capital = player_capital(sim);
	if (capital == nullptr || capital->population < 15) {
		return;
	}

	// 目标：capital 附近 6~16 格环带上的可通行陆地（同域分聚落也算 A2）。
	core::TilePos target{};
	if (!pick_settle_target(sim, capital->center, target)) {
		return;
	}

	// 成员：聚落岗位表里的前 5 个活人 id。
	FormVanguardCmd form{};
	form.origin = capital->id;
	form.target = target;
	uint8_t count = 0;
	for (const core::tribe::JobAssignment& job : capital->jobs) {
		if (count >= form.members.size()) {
			break;
		}
		form.members[count++] = job.human;
	}
	if (count == 0) {
		return;
	}
	form.member_count = count;
	const auto formed = sim.submit(form);
	if (formed) {
		++m_stats.vanguards_formed;
	} else {
		m_stats.last_vanguard_error = formed.error();
	}

	// 已抵达的先遣队立即定居。
	for (const core::tribe::Vanguard& vanguard : sim.vanguards()) {
		if (vanguard.alive && vanguard.arrived && !vanguard.settled) {
			if (submit(sim, SettleVanguardCmd{.vanguard = vanguard.id})) {
				++m_stats.vanguards_settled;
			}
		}
	}
}

void LeaderBot::tick(core::sim::WorldSim& sim, uint32_t day) noexcept {
	if (!m_opening_done) {
		apply_opening(sim);
	}
	if (day % 10 == 0) {
		set_labor(sim, opening_labor(m_domain));
		choose_research(sim);
	}
	try_build(sim, day);
	try_vanguard(sim, day);

	// 抵达即定居（独立于 20 天节流）。
	if (day % 5 == 0) {
		for (const core::tribe::Vanguard& vanguard : sim.vanguards()) {
			if (vanguard.alive && vanguard.arrived && !vanguard.settled) {
				if (submit(sim, SettleVanguardCmd{.vanguard = vanguard.id})) {
					++m_stats.vanguards_settled;
				}
			}
		}
	}
}

} // namespace cli
