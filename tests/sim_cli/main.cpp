#include "map/map_world.h"
#include "sandbox/sandbox.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <print>
#include <string>

namespace {

struct SeedSummary {
	uint64_t seed = 0;
	uint32_t final_humans = 0;
	uint32_t max_gen = 0;
	uint32_t tech_events = 0;
	uint32_t calamity_events = 0;
	uint32_t yao_born_events = 0;
	uint32_t yao_slain_events = 0;
	uint32_t mutated_humans_seen = 0;
	double ms_per_tick = 0.0;
	bool invariants_ok = true;
};

void print_yearly_summary(
	uint32_t year,
	uint32_t pop,
	uint32_t tribes,
	uint32_t max_gen,
	uint32_t herb,
	uint32_t pred,
	uint32_t yao,
	float essence
) noexcept {
	std::println(
		"[大荒 {:4} 年] 人口: {:4} | 部族: {:2} | 最高代数: {:3} | 异兽: {:3}/{:2}(妖:{}) | 天道本源: {:6.1f}",
		year, pop, tribes, max_gen, herb, pred, yao, essence
	);
	std::fflush(stdout);
}

[[nodiscard]] SeedSummary run_seed_1000_years(uint64_t seed) noexcept {
	SeedSummary sum{.seed = seed};
	core::WorldSim sim;
	auto init_res = sim.init_world(128, 128, seed);
	if (!init_res) {
		std::println("[FAIL] init_world failed for seed {}: {}", seed, core::to_string(init_res.error()));
		sum.invariants_ok = false;
		return sum;
	}

	std::println("\n=== Running 1000-year simulation (360,000 ticks), seed={} ===", seed);

	const auto t_start = std::chrono::steady_clock::now();

	constexpr uint32_t STEP_CHUNK = 360 * 100; // 每 100 年输出一次
	for (uint32_t century = 1; century <= 10; ++century) {
		sim.step(STEP_CHUNK);

		const auto logs = sim.pop_event_logs();
		for (const core::EventLog& ev : logs) {
			switch (ev.type) {
				case core::EventType::TechAwakened: ++sum.tech_events; break;
				case core::EventType::Calamity: ++sum.calamity_events; break;
				case core::EventType::AncientYaoBorn: ++sum.yao_born_events; break;
				case core::EventType::AncientYaoSlain: ++sum.yao_slain_events; break;
				default: break;
			}
		}

		// 检查所有存活实体坐标合法性、水格不变量与预约食物守恒
		const auto tiles = sim.map().tiles();
		const auto res_herb = sim.reserved_herb();
		const auto res_meat = sim.reserved_meat();
		double total_tile_reserved = 0.0;
		for (size_t ti = 0; ti < tiles.size(); ++ti) {
			if (res_herb[ti] < -0.01f || res_meat[ti] < -0.01f) {
				std::println("[FAIL] Negative reserved food ({:.3f}, {:.3f}) at idx {}", res_herb[ti], res_meat[ti], ti);
				sum.invariants_ok = false;
			}
			total_tile_reserved += static_cast<double>(res_herb[ti]) + static_cast<double>(res_meat[ti]);
		}

		double total_human_reserved = 0.0;
		for (const core::Human& hm : sim.humans()) {
			if (!hm.alive) {
				continue;
			}
			total_human_reserved += static_cast<double>(hm.intent.reserved_amount);
			if (hm.traits != core::TraitMask::NONE) {
				++sum.mutated_humans_seen;
			}
			if (!std::isfinite(hm.x) || !std::isfinite(hm.y)
				|| hm.x < 0.0f || hm.y < 0.0f
				|| hm.x >= static_cast<float>(sim.width()) || hm.y >= static_cast<float>(sim.height())) {
				std::println("[FAIL] Invalid human coords ({:.2f}, {:.2f})", hm.x, hm.y);
				sum.invariants_ok = false;
			} else {
				const uint32_t tx = static_cast<uint32_t>(hm.x);
				const uint32_t ty = static_cast<uint32_t>(hm.y);
				if (tiles[static_cast<size_t>(ty) * sim.width() + tx].biome == core::map::Biome::Water) {
					std::println("[FAIL] Human standing on Water at ({}, {})", tx, ty);
					sum.invariants_ok = false;
				}
			}
		}
		if (std::abs(total_tile_reserved - total_human_reserved) > 0.1) {
			std::println(
				"[FAIL] Reservation leak: tile_sum={:.3f} vs human_sum={:.3f}",
				total_tile_reserved,
				total_human_reserved
			);
			sum.invariants_ok = false;
		}

		for (const core::Beast& b : sim.beasts()) {
			if (!b.alive) {
				continue;
			}
			if (!std::isfinite(b.x) || !std::isfinite(b.y)
				|| b.x < 0.0f || b.y < 0.0f
				|| b.x >= static_cast<float>(sim.width()) || b.y >= static_cast<float>(sim.height())) {
				std::println("[FAIL] Invalid beast coords ({:.2f}, {:.2f})", b.x, b.y);
				sum.invariants_ok = false;
			} else {
				const uint32_t tx = static_cast<uint32_t>(b.x);
				const uint32_t ty = static_cast<uint32_t>(b.y);
				if (tiles[static_cast<size_t>(ty) * sim.width() + tx].biome == core::map::Biome::Water) {
					std::println("[FAIL] Beast standing on Water at ({}, {})", tx, ty);
					sum.invariants_ok = false;
				}
			}
		}

		const core::WorldStats st = sim.stats();
		print_yearly_summary(
			st.year - 1u,
			st.alive_humans,
			st.alive_tribes,
			st.max_generation,
			st.alive_herbivores,
			st.alive_predators,
			st.alive_ancient_yao,
			st.heaven_essence
		);

		sum.final_humans = st.alive_humans;
		sum.max_gen = st.max_generation;
	}

	const auto t_end = std::chrono::steady_clock::now();
	const double elapsed_ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
	sum.ms_per_tick = elapsed_ms / 360000.0;

	std::println(
		"  -> Elapsed: {:.2f} ms ({:.5f} ms/tick) | Tech={} | Calamity={} | YaoBorn={} | YaoSlain={} | MutatedSeen={}",
		elapsed_ms, sum.ms_per_tick, sum.tech_events, sum.calamity_events, sum.yao_born_events, sum.yao_slain_events, sum.mutated_humans_seen
	);

	return sum;
}

} // namespace

[[nodiscard]] bool verify_pcg_map_suite() noexcept {
	std::println("=== Running PCG Map 20-Seed Contiguity & Resource Verification ===");
	for (uint64_t i = 0; i < 20; ++i) {
		const uint64_t seed = 100ull + i * 7919ull;
		core::map::MapWorld world;
		const auto gen_res = world.generate(128, 128, seed);
		if (!gen_res) {
			std::println("[FAIL] MapWorld::generate failed for seed {}", seed);
			return false;
		}
		const core::map::MapSummaryStats st = world.summary_stats();
		const uint32_t land_total = st.wasteland_tiles + st.plains_tiles + st.lush_tiles + st.forest_tiles + st.mountain_tiles;
		if (land_total == 0) {
			std::println("[FAIL] Zero land tiles on seed {}", seed);
			return false;
		}
		const float mtn_share = static_cast<float>(st.mountain_tiles) / static_cast<float>(land_total);
		const float wst_share = static_cast<float>(st.wasteland_tiles) / static_cast<float>(land_total);
		const float fst_share = static_cast<float>(st.forest_tiles) / static_cast<float>(land_total);
		const float grs_share = static_cast<float>(st.plains_tiles + st.lush_tiles) / static_cast<float>(land_total);

		if (mtn_share < 0.12f || wst_share < 0.12f || fst_share < 0.12f || grs_share < 0.12f) {
			std::println(
				"[FAIL] Seed {} biome share too low: mtn={:.2f} wst={:.2f} fst={:.2f} grs={:.2f}",
				seed, mtn_share, wst_share, fst_share, grs_share
			);
			return false;
		}
		if (st.min_land_patch_tiles < 20u) {
			std::println("[FAIL] Seed {} has tiny isolated land patch: {} tiles", seed, st.min_land_patch_tiles);
			return false;
		}
		if (st.main_land_ratio < 0.65f) {
			std::println("[FAIL] Seed {} main land ratio too fragmented: {:.2f}", seed, st.main_land_ratio);
			return false;
		}

		// 检查荒地与水域无食物产出，森林肉类 > 草原肉类，富饶草地草类 > 山脉草类
		double forest_meat = 0.0;
		double plains_meat = 0.0;
		double lush_herb = 0.0;
		double mtn_herb = 0.0;
		for (const core::map::MapTile& t : world.tiles()) {
			if ((t.biome == core::map::Biome::Wasteland || t.biome == core::map::Biome::Water)
				&& (t.herb_food > 0.0f || t.meat_food > 0.0f)) {
				std::println("[FAIL] Seed {} Wasteland/Water has non-zero food!", seed);
				return false;
			}
			if (t.biome == core::map::Biome::Forest) {
				forest_meat += t.meat_food;
			} else if (t.biome == core::map::Biome::Plains) {
				plains_meat += t.meat_food;
			} else if (t.biome == core::map::Biome::LushGrassland) {
				lush_herb += t.herb_food;
			} else if (t.biome == core::map::Biome::Mountain) {
				mtn_herb += t.herb_food;
			}
		}
		const double avg_forest_meat = forest_meat / static_cast<double>(std::max(1u, st.forest_tiles));
		const double avg_plains_meat = plains_meat / static_cast<double>(std::max(1u, st.plains_tiles));
		const double avg_lush_herb = lush_herb / static_cast<double>(std::max(1u, st.lush_tiles));
		const double avg_mtn_herb = mtn_herb / static_cast<double>(std::max(1u, st.mountain_tiles));
		if (avg_forest_meat <= avg_plains_meat || avg_lush_herb <= avg_mtn_herb) {
			std::println("[FAIL] Seed {} food gradient mismatch", seed);
			return false;
		}
	}

	// 验证动态演化：聚落建立->升级->灭绝破败->风化归还自然，以及活动/天道/灾异/百年自然演化
	core::map::MapWorld evo;
	if (!evo.generate(128, 128, 42ull)) {
		return false;
	}
	int32_t sx = -1;
	int32_t sy = -1;
	for (uint32_t y = 16; y < 112 && sx < 0; ++y) {
		for (uint32_t x = 16; x < 112; ++x) {
			const auto& t = evo.tiles()[static_cast<size_t>(y) * 128u + x];
			if (t.biome == core::map::Biome::Plains || t.biome == core::map::Biome::LushGrassland) {
				sx = static_cast<int32_t>(x);
				sy = static_cast<int32_t>(y);
				break;
			}
		}
	}
	if (sx < 0) {
		std::println("[FAIL] No suitable plains tile found for settlement test");
		return false;
	}

	const auto rev0 = evo.revisions();
	if (!evo.place_settlement(sx, sy, false) || !evo.upgrade_settlement(sx, sy) || !evo.mark_settlement_extinct(sx, sy)) {
		std::println("[FAIL] Settlement lifecycle transitions failed");
		return false;
	}
	if (evo.tiles()[static_cast<size_t>(sy) * 128u + static_cast<size_t>(sx)].settlement != core::map::SettlementState::LargeRuined) {
		std::println("[FAIL] Expected LargeRuined after extinction");
		return false;
	}

	// 推进 38 年（38 * 360 ticks）等待废墟风化并被周边地形同化
	evo.step(38u * core::map::TICKS_PER_YEAR);
	if (evo.tiles()[static_cast<size_t>(sy) * 128u + static_cast<size_t>(sx)].settlement != core::map::SettlementState::None) {
		std::println("[FAIL] Ruined settlement did not assimilate after 38 years");
		return false;
	}

	// 触发活动、天道、灾异并再推进 100 年验证修订号递增且无碎裂
	(void)evo.apply_activity_pressure(core::map::ActivityKind::Deforest, 64, 64, 5.0f, 1.5f);
	(void)evo.apply_divine_intervention(core::map::DivineMapPower::GatherQi, 40, 40);
	(void)evo.trigger_calamity(core::map::MapCalamityKind::GreatDrought, 80, 80, 7.0f);
	evo.step(100u * core::map::TICKS_PER_YEAR);

	const auto rev1 = evo.revisions();
	const auto logs = evo.pop_change_logs();
	if (rev1.terrain_revision <= rev0.terrain_revision || rev1.prop_revision <= rev0.prop_revision) {
		std::println("[FAIL] Map revisions did not advance after evolution");
		return false;
	}
	std::println(
		"[PASS] PCG Map 20-seed & 138-year evolution verified (terrain_rev={}, prop_rev={}, change_logs={})",
		rev1.terrain_revision, rev1.prop_revision, logs.size()
	);
	std::fflush(stdout);
	return true;
}

int main() {
	if (!verify_pcg_map_suite()) {
		return 3;
	}

	constexpr uint64_t SEEDS[3] = {42ull, 2026ull, 9527ull};
	uint32_t healthy_seeds = 0;

	for (uint64_t seed : SEEDS) {
		const SeedSummary s = run_seed_1000_years(seed);
		if (!s.invariants_ok) {
			std::println("[ERROR] Invariant failure on seed {}", seed);
			return 1;
		}
		if (s.final_humans >= 40u && s.final_humans <= 1000u
			&& s.max_gen >= 25u
			&& s.calamity_events >= 1u
			&& s.yao_born_events >= 1u
			&& s.mutated_humans_seen >= 1u) {
			++healthy_seeds;
		}
	}

	std::println("\nHealthy ecological seeds: {} / 3", healthy_seeds);
	if (healthy_seeds < 2u) {
		std::println("[ERROR] Fewer than 2 seeds maintained healthy 1000-year ecosystem.");
		return 2;
	}

	std::println("[PASS] Phase 1 1000-year ecosystem validation succeeded!");
	return 0;
}
