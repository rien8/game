#include "sandbox.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>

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

[[nodiscard]] SeedSummary run_seed_1000_years(uint64_t seed) noexcept {
	SeedSummary sum{.seed = seed};
	core::WorldSim sim;
	auto init_res = sim.init_world(128, 128, seed);
	if (!init_res) {
		std::printf("[FAIL] init_world failed for seed %llu: %s\n",
			static_cast<unsigned long long>(seed),
			std::string(core::to_string(init_res.error())).c_str());
		sum.invariants_ok = false;
		return sum;
	}

	std::printf("\n=== Running 1000-year simulation (360,000 ticks), seed=%llu ===\n",
		static_cast<unsigned long long>(seed));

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

		// 检查所有存活实体坐标合法性与水格不变量
		const auto tiles = sim.tiles();
		for (const core::Human& hm : sim.humans()) {
			if (!hm.alive) {
				continue;
			}
			if (hm.traits != core::TraitMask::NONE) {
				++sum.mutated_humans_seen;
			}
			if (!std::isfinite(hm.x) || !std::isfinite(hm.y)
				|| hm.x < 0.0f || hm.y < 0.0f
				|| hm.x >= static_cast<float>(sim.width()) || hm.y >= static_cast<float>(sim.height())) {
				std::printf("[FAIL] Invalid human coords (%.2f, %.2f)\n", hm.x, hm.y);
				sum.invariants_ok = false;
			} else {
				const uint32_t tx = static_cast<uint32_t>(hm.x);
				const uint32_t ty = static_cast<uint32_t>(hm.y);
				if (tiles[static_cast<size_t>(ty) * sim.width() + tx].terrain == core::Terrain::Water) {
					std::printf("[FAIL] Human standing on Water at (%u, %u)\n", tx, ty);
					sum.invariants_ok = false;
				}
			}
		}
		for (const core::Beast& b : sim.beasts()) {
			if (!b.alive) {
				continue;
			}
			if (!std::isfinite(b.x) || !std::isfinite(b.y)
				|| b.x < 0.0f || b.y < 0.0f
				|| b.x >= static_cast<float>(sim.width()) || b.y >= static_cast<float>(sim.height())) {
				std::printf("[FAIL] Invalid beast coords (%.2f, %.2f)\n", b.x, b.y);
				sum.invariants_ok = false;
			} else {
				const uint32_t tx = static_cast<uint32_t>(b.x);
				const uint32_t ty = static_cast<uint32_t>(b.y);
				if (tiles[static_cast<size_t>(ty) * sim.width() + tx].terrain == core::Terrain::Water) {
					std::printf("[FAIL] Beast standing on Water at (%u, %u)\n", tx, ty);
					sum.invariants_ok = false;
				}
			}
		}

		const core::WorldStats st = sim.stats();
		std::printf("  Year %4u | Humans=%4u | Tribes=%2u | MaxGen=%3u | Herb=%3u | Pred=%2u (Yao=%u) | Essence=%.1f\n",
			st.year - 1u, st.alive_humans, st.alive_tribes, st.max_generation,
			st.alive_herbivores, st.alive_predators, st.alive_ancient_yao, st.heaven_essence);
		std::fflush(stdout);

		sum.final_humans = st.alive_humans;
		sum.max_gen = st.max_generation;
	}

	const auto t_end = std::chrono::steady_clock::now();
	const double elapsed_ms = std::chrono::duration<double, std::milli>(t_end - t_start).count();
	sum.ms_per_tick = elapsed_ms / 360000.0;

	std::printf("  -> Elapsed: %.2f ms (%.5f ms/tick) | Tech=%u | Calamity=%u | YaoBorn=%u | YaoSlain=%u | MutatedSeen=%u\n",
		elapsed_ms, sum.ms_per_tick, sum.tech_events, sum.calamity_events, sum.yao_born_events, sum.yao_slain_events, sum.mutated_humans_seen);

	return sum;
}

} // namespace

int main() {
	constexpr uint64_t SEEDS[3] = {42ull, 2026ull, 9527ull};
	uint32_t healthy_seeds = 0;

	for (uint64_t seed : SEEDS) {
		const SeedSummary s = run_seed_1000_years(seed);
		if (!s.invariants_ok) {
			std::printf("[ERROR] Invariant failure on seed %llu\n", static_cast<unsigned long long>(seed));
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

	std::printf("\nHealthy ecological seeds: %u / 3\n", healthy_seeds);
	if (healthy_seeds < 2u) {
		std::printf("[ERROR] Fewer than 2 seeds maintained healthy 1000-year ecosystem.\n");
		return 2;
	}

	std::printf("[PASS] Phase 1 1000-year ecosystem validation succeeded!\n");
	return 0;
}
