// `sim_cli world_check` - P1.2 spawn-guarantee matrix gate.
//
// Gate (execution_phases P1.2): for 5 domains x 32 seeds, the spawn guarantee
// validator must succeed 100%, with average candidate attempts <= 8 and average
// carves <= 3, and every domain's area share must stay within +/-15% of 20%.

#include "world_check.h"

#include "data/defs_common.h"
#include "data/domain_defs.h"
#include "world/spawn_guarantee.h"
#include "world/world_gen.h"

#include <array>
#include <cstdint>
#include <print>

namespace cli {

namespace {

struct Totals {
	uint32_t runs = 0;
	uint32_t failures = 0;
	uint32_t candidates = 0;
	uint32_t carves = 0;
	uint32_t neighbor_runs = 0;
	uint32_t neighbor_total = 0;
	float min_share = 1.0f;
	float max_share = 0.0f;
};

} // namespace

int run_world_check(uint32_t seeds, uint32_t size) {
	using namespace core::world;

	std::array<Totals, static_cast<std::size_t>(core::data::Domain::Count)> per_domain{};
	Totals overall{};

	for (std::size_t domain_index = 0; domain_index < per_domain.size(); ++domain_index) {
		const auto domain = static_cast<core::data::Domain>(domain_index);
		Totals& totals = per_domain[domain_index];

		for (uint32_t seed_index = 0; seed_index < seeds; ++seed_index) {
			const uint64_t seed = 0x5EED0000ull + static_cast<uint64_t>(domain_index) * 1000ull + seed_index;

			WorldMap map;
			WorldGenConfig config{};
			config.width = size;
			config.height = size;
			config.seed = seed;
			config.player_domain = domain;
			config.neighbor_count = 2;

			const auto result = generate_world(map, config);
			++totals.runs;
			++overall.runs;

			if (!result) {
				++totals.failures;
				++overall.failures;
				std::println(stderr, "  [FAIL] domain={} seed={} generation failed", static_cast<unsigned>(domain), seed);
				continue;
			}

			++totals.neighbor_runs;
			totals.neighbor_total += result->neighbor_count;
			++overall.neighbor_runs;
			overall.neighbor_total += result->neighbor_count;

			totals.candidates += result->spawn_report.candidates_tried;
			totals.carves += result->spawn_report.carves_applied;
			overall.candidates += result->spawn_report.candidates_tried;
			overall.carves += result->spawn_report.carves_applied;

			// Re-validate the final terrain independently of the generator.
			if (!meets_spawn_requirements(map, result->layout, domain, result->player_spawn)) {
				++totals.failures;
				++overall.failures;
				std::println(
					stderr,
					"  [FAIL] domain={} seed={} spawn requirements not met after carving",
					static_cast<unsigned>(domain),
					seed
				);
			}
			if (result->layout.domain_at(result->player_spawn) != domain) {
				++totals.failures;
				++overall.failures;
				std::println(stderr, "  [FAIL] domain={} seed={} spawn outside domain", static_cast<unsigned>(domain), seed);
			}

			const float share_ignored = 0.0f;
			(void)share_ignored;

			for (const DomainRegion& region : result->layout.regions()) {
				const float region_share = static_cast<float>(region.tile_count) /
					static_cast<float>(result->layout.width()) / static_cast<float>(result->layout.height());
				overall.min_share = region_share < overall.min_share ? region_share : overall.min_share;
				overall.max_share = region_share > overall.max_share ? region_share : overall.max_share;
			}
		}

		const double avg_candidates = totals.runs > 0 ? static_cast<double>(totals.candidates) / totals.runs : 0.0;
		const double avg_carves = totals.runs > 0 ? static_cast<double>(totals.carves) / totals.runs : 0.0;
		const double avg_neighbors =
			totals.neighbor_runs > 0 ? static_cast<double>(totals.neighbor_total) / totals.neighbor_runs : 0.0;
		std::println(
			"  [{}] runs={} fail={} avg_candidates={:.2f} avg_carves={:.2f} avg_neighbors={:.2f}",
			core::data::domain_def(domain).name,
			totals.runs,
			totals.failures,
			avg_candidates,
			avg_carves,
			avg_neighbors
		);
	}

	const double avg_candidates = overall.runs > 0 ? static_cast<double>(overall.candidates) / overall.runs : 0.0;
	const double avg_carves = overall.runs > 0 ? static_cast<double>(overall.carves) / overall.runs : 0.0;

	std::println(
		"[world_check] runs={} failures={} avg_candidates={:.2f} avg_carves={:.2f} share=[{:.3f}, {:.3f}]",
		overall.runs,
		overall.failures,
		avg_candidates,
		avg_carves,
		overall.min_share,
		overall.max_share
	);

	bool ok = overall.failures == 0;
	if (avg_candidates > 8.0) {
		std::println(stderr, "[world_check] FAILED: average candidate attempts {:.2f} > 8", avg_candidates);
		ok = false;
	}
	if (avg_carves > 3.0) {
		std::println(stderr, "[world_check] FAILED: average carves {:.2f} > 3", avg_carves);
		ok = false;
	}
	if (overall.min_share < 0.170f || overall.max_share > 0.230f) {
		std::println(
			stderr,
			"[world_check] FAILED: domain share [{:.3f}, {:.3f}] outside +/-15% of 0.2",
			overall.min_share,
			overall.max_share
		);
		ok = false;
	}
	if (!ok) {
		return 1;
	}
	std::println("[world_check] OK");
	return 0;
}

} // namespace cli
