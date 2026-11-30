#pragma once

// sim_cli subcommands - world generation gates (P1.2).

#include <cstdint>

namespace cli {

// `sim_cli world_check [--seeds=N] [--size=N]`
// Generates the overworld for all five domains x N seeds and verifies the spawn
// guarantee gate: 100% valid spawns, bounded retries/carves, balanced domain shares.
[[nodiscard]] int run_world_check(uint32_t seeds, uint32_t size);

// `sim_cli world_dump [--seed=N] [--size=N] [--domain=D]`
// Renders one generated world as ASCII (domain map + biome map) and prints
// per-domain statistics plus the validated spawn points. For humans, not gates.
[[nodiscard]] int run_world_dump(uint64_t seed, uint32_t size, uint32_t domain_index);

} // namespace cli
