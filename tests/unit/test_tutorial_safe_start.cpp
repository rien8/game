// 新手保底开局与里程碑事件单元测试（Step 1 验收）.

#include "test_framework.h"

#include "agent/beast.h"
#include "agent/human.h"
#include "base/grid.h"
#include "base/ids.h"
#include "data/defs_common.h"
#include "data/tech_defs.h"
#include "sim/commands.h"
#include "sim/events.h"
#include "sim/start_config.h"
#include "sim/world_sim.h"
#include "tribe/settlement.h"
#include "tribe/tribe_types.h"

#include <array>
#include <cstdint>
#include <span>
#include <utility>

namespace {

namespace agent = core::agent;
namespace data = core::data;
namespace sim = core::sim;
namespace tribe = core::tribe;

using core::HumanId;
using core::SettlementId;
using core::TilePos;
using core::TribeId;
using core::sim::Event;
using core::sim::EventKind;
using core::sim::StartConfig;
using core::sim::TutorialStateSnapshot;
using core::sim::WorldSim;

[[nodiscard]] StartConfig make_tutorial_config(
	data::Domain domain,
	uint64_t seed,
	bool safe_start
) noexcept {
	StartConfig config = sim::make_start_config(domain, data::Scale::SmallClan, seed);
	config.width = 96;
	config.height = 96;
	config.tutorial_safe_start = safe_start;
	return config;
}

[[nodiscard]] const agent::Beast* find_beast(
	const WorldSim& world,
	core::BeastId id
) noexcept {
	for (const agent::Beast& beast : world.beasts()) {
		if (beast.id == id) {
			return &beast;
		}
	}
	return nullptr;
}

[[nodiscard]] TilePos adjacent_land(const WorldSim& world, TilePos center) noexcept {
	for (const TilePos& delta : core::TILE_CARDINALS) {
		const TilePos candidate = core::tile_add(center, delta);
		if (core::tile_in_bounds(
				candidate,
				static_cast<int32_t>(world.map().width()),
				static_cast<int32_t>(world.map().height())
			) &&
			world.map().tile_at(candidate.x, candidate.y).biome != core::world::Biome::Water) {
			return candidate;
		}
	}
	return center;
}

} // namespace

TEST_CASE(tutorial, safe_start_spawns_first_hunt_beast_across_domains) {
	for (uint8_t dom = 0; dom < static_cast<uint8_t>(data::Domain::Count); ++dom) {
		const StartConfig cfg = make_tutorial_config(
			static_cast<data::Domain>(dom),
			4200ull + static_cast<uint64_t>(dom) * 37ull,
			true
		);
		auto created = WorldSim::create(cfg);
		ASSERT_TRUE(created.has_value());
		WorldSim sim = std::move(*created);

		sim.step(15);
		const TutorialStateSnapshot snap = sim.tutorial_state();
		ASSERT_TRUE(snap.tutorial_beast.valid());
		ASSERT_TRUE(snap.tutorial_beast_alive);
		const int32_t dist = core::tile_chebyshev(snap.tutorial_beast_pos, sim.player_spawn());
		ASSERT_TRUE(dist <= 8);

		const agent::Beast* beast = find_beast(sim, snap.tutorial_beast);
		ASSERT_TRUE(beast != nullptr);
		ASSERT_TRUE(beast->hp_max < agent::beast_max_hp(beast->species));
	}
}

TEST_CASE(tutorial, safe_start_first_surge_is_near_and_emits_milestone_once) {
	const StartConfig cfg = make_tutorial_config(data::Domain::FertilePlains, 7777ull, true);
	auto created = WorldSim::create(cfg);
	ASSERT_TRUE(created.has_value());
	WorldSim sim = std::move(*created);

	uint32_t milestone_count = 0;
	TilePos milestone_pos{};
	for (uint32_t day = 0; day < 45; ++day) {
		sim.step(1);
		for (const Event& ev : sim.events().events()) {
			if (ev.kind == EventKind::MilestoneFirstSpiritGather) {
				++milestone_count;
				milestone_pos = ev.pos;
			}
		}
	}
	ASSERT_EQ(milestone_count, 1u);
	const int32_t dist = core::tile_chebyshev(milestone_pos, sim.player_spawn());
	ASSERT_TRUE(dist <= 20);
}

TEST_CASE(tutorial, commands_update_snapshot_and_emit_battle_and_subtribe_milestones) {
	const StartConfig cfg = make_tutorial_config(data::Domain::FertilePlains, 8888ull, true);
	auto created = WorldSim::create(cfg);
	ASSERT_TRUE(created.has_value());
	WorldSim sim = std::move(*created);

	sim.step(10);
	TutorialStateSnapshot snap = sim.tutorial_state();
	ASSERT_FALSE(snap.has_selected_focus);
	ASSERT_TRUE(snap.tutorial_beast.valid());
	ASSERT_TRUE(snap.capital_id.valid());

	// 1) SetFocusCmd
	const auto focus_ack = sim.submit(sim::SetFocusCmd{.focus = data::DevFocus::Martial});
	ASSERT_TRUE(focus_ack.has_value());
	snap = sim.tutorial_state();
	ASSERT_TRUE(snap.has_selected_focus);

	// 2) StartHuntCmd against tutorial beast
	std::array<HumanId, 5> party{};
	uint8_t party_count = 0;
	for (const agent::Human& human : sim.humans()) {
		if (human.alive && human.settlement == snap.capital_id && party_count < 4) {
			party[party_count] = human.id;
			++party_count;
		}
	}
	ASSERT_TRUE(party_count >= 1);
	const auto hunt_ack = sim.submit(sim::StartHuntCmd{
		.origin = snap.capital_id,
		.target = snap.tutorial_beast,
		.members = party,
		.member_count = party_count,
		.auto_resolve = true,
	});
	ASSERT_TRUE(hunt_ack.has_value());
	ASSERT_TRUE(sim.events().has(EventKind::MilestoneFirstBattleWin));
	snap = sim.tutorial_state();
	ASSERT_TRUE(snap.battles_won >= 1u);

	// 3) Vanguard settle -> MilestoneFirstSubTribeBuilt
	// Inject population/stock/tech so FormVanguard succeeds deterministically.
	const std::span<const tribe::Settlement> settlements = sim.settlements();
	for (std::size_t i = 0; i < settlements.size(); ++i) {
		if (settlements[i].id == snap.capital_id) {
			auto* mutable_cap = const_cast<tribe::Settlement*>(&settlements[i]);
			mutable_cap->population = 20;
			tribe::stock_add(mutable_cap->stock, data::ResourceKind::Grain, 300);
			tribe::stock_add(mutable_cap->stock, data::ResourceKind::Wood, 200);
			tribe::stock_add(mutable_cap->stock, data::ResourceKind::Stone, 100);
			break;
		}
	}
	const std::span<const tribe::Tribe> tribes = sim.tribes();
	for (std::size_t i = 0; i < tribes.size(); ++i) {
		if (tribes[i].is_player) {
			auto* mutable_tribe = const_cast<tribe::Tribe*>(&tribes[i]);
			mutable_tribe->tech_mask |= data::bit_of(data::index_of(data::Tech::Wheelbarrow));
			break;
		}
	}

	const TilePos target = adjacent_land(sim, snap.capital_pos);
	std::array<HumanId, 5> vanguard_members{};
	vanguard_members[0] = party[0];
	const auto form_ack = sim.submit(sim::FormVanguardCmd{
		.origin = snap.capital_id,
		.target = target,
		.members = vanguard_members,
		.member_count = 1,
	});
	ASSERT_TRUE(form_ack.has_value());
	const core::VanguardId vid = core::VanguardId::from(form_ack->entity.index);

	// Step until vanguard arrives
	for (uint32_t d = 0; d < 5; ++d) {
		sim.step(1);
	}
	const auto settle_ack = sim.submit(sim::SettleVanguardCmd{.vanguard = vid});
	ASSERT_TRUE(settle_ack.has_value());
	ASSERT_TRUE(sim.events().has(EventKind::MilestoneFirstSubTribeBuilt));
	snap = sim.tutorial_state();
	ASSERT_EQ(snap.sub_tribe_count, 1u);
}

TEST_CASE(tutorial, tribulation_emits_first_warn_milestone) {
	const StartConfig cfg = make_tutorial_config(data::Domain::FertilePlains, 9999ull, true);
	auto created = WorldSim::create(cfg);
	ASSERT_TRUE(created.has_value());
	WorldSim sim = std::move(*created);

	// Boost one alive player human's attribute above stat_threshold (68) so next scan triggers tribulation.
	const std::span<const agent::Human> humans = sim.humans();
	for (std::size_t i = 0; i < humans.size(); ++i) {
		if (humans[i].alive && humans[i].tribe == TribeId::from(1u)) {
			auto* mutable_human = const_cast<agent::Human*>(&humans[i]);
			mutable_human->attrs.values[0] = 95;
			break;
		}
	}

	bool found_milestone = false;
	for (uint32_t day = 0; day < 35; ++day) {
		sim.step(1);
		for (const Event& ev : sim.events().events()) {
			if (ev.kind == EventKind::MilestoneFirstTribulationWarn) {
				found_milestone = true;
				ASSERT_EQ(ev.value, static_cast<int32_t>(core::EntityKind::Human));
			}
		}
	}
	ASSERT_TRUE(found_milestone);
}

TEST_CASE(tutorial, safe_start_false_does_not_spawn_tutorial_beast) {
	const StartConfig cfg = make_tutorial_config(data::Domain::FertilePlains, 12345ull, false);
	auto created = WorldSim::create(cfg);
	ASSERT_TRUE(created.has_value());
	WorldSim sim = std::move(*created);

	sim.step(15);
	const TutorialStateSnapshot snap = sim.tutorial_state();
	ASSERT_FALSE(snap.tutorial_beast.valid());
	ASSERT_FALSE(snap.tutorial_beast_alive);
}
