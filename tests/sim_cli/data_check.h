#pragma once

// sim_cli subcommands.

namespace cli {

// `sim_cli data_check [--dump]`
// Validates the constexpr data layer at runtime (gate G3). `--dump` prints a
// human-readable catalog summary after validation.
[[nodiscard]] int run_data_check(bool dump);

} // namespace cli
