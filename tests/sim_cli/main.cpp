// sim_cli - native validation / balancing entry point for the chieftain rewrite.
//
// Phase 0 (P0.2) only exposes the commands needed to pin the map golden hashes:
//   version
//   dump-tiles [--seeds=N] [--size=N] [--write-golden] [--check-golden] [--golden-dir=<path>]
//
// Later phases extend this file with run/matrix/bench/idle/data_check (P1.8).

#include "base/hash.h"
#include "data_check.h"
#include "run.h"
#include "world_check.h"
#include "world/world_map.h"

#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <print>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view CLI_VERSION = "0.3.0-p1.1";

[[nodiscard]] uint64_t hash_map(const core::world::WorldMap& world) noexcept {
	core::StableHash hasher;
	hasher.u64(static_cast<uint64_t>(world.width()));
	hasher.u64(static_cast<uint64_t>(world.height()));
	hasher.u64(world.seed());

	const auto tiles = world.tiles();
	hasher.u64(static_cast<uint64_t>(tiles.size()));
	for (const core::world::MapTile& tile : tiles) {
		hasher.value(static_cast<uint8_t>(tile.biome));
		hasher.value(static_cast<uint8_t>(tile.settlement));
		hasher.value(tile.surface_flags);
		hasher.value(static_cast<uint8_t>(tile.target_biome));
		hasher.value(std::bit_cast<uint32_t>(tile.elevation));
		hasher.value(std::bit_cast<uint32_t>(tile.moisture));
		hasher.value(std::bit_cast<uint32_t>(tile.qi));
		hasher.value(std::bit_cast<uint32_t>(tile.blight));
		hasher.value(std::bit_cast<uint32_t>(tile.herb_food));
		hasher.value(std::bit_cast<uint32_t>(tile.meat_food));
		hasher.value(std::bit_cast<uint32_t>(tile.succession_progress));
		hasher.value(std::bit_cast<uint32_t>(tile.settlement_decay));
		hasher.value(tile.rift_suppress_ticks);
		hasher.value(tile.owner_settlement_id);
	}

	const auto props = world.props();
	hasher.u64(static_cast<uint64_t>(props.size()));
	for (const core::world::MapPropInstance& prop : props) {
		hasher.value(static_cast<uint8_t>(prop.kind));
		hasher.value(prop.anchor_tx);
		hasher.value(prop.anchor_ty);
		hasher.value(std::bit_cast<uint32_t>(prop.scale));
		hasher.value(static_cast<uint8_t>(prop.flip_x ? 1u : 0u));
		hasher.value(std::bit_cast<uint32_t>(prop.world_x));
		hasher.value(std::bit_cast<uint32_t>(prop.world_y));
	}

	const auto land = world.main_land_mask();
	hasher.u64(static_cast<uint64_t>(land.size()));
	hasher.bytes(land.data(), land.size());

	return hasher.digest();
}

[[nodiscard]] bool parse_uint(std::string_view text, uint64_t& out) noexcept {
	const auto* first = text.data();
	const auto* last = text.data() + text.size();
	const auto result = std::from_chars(first, last, out);
	return result.ec == std::errc{} && result.ptr == last;
}

[[nodiscard]] bool parse_arg(std::string_view arg, std::string_view name, std::string_view& value) noexcept {
	if (arg.size() <= name.size() + 1 || arg.substr(0, name.size()) != name || arg[name.size()] != '=') {
		return false;
	}
	value = arg.substr(name.size() + 1);
	return true;
}

struct DumpOptions {
	uint32_t seeds = 8;
	uint32_t size = 128;
	bool write_golden = false;
	bool check_golden = false;
	std::string golden_dir = "tests/golden";
};

[[nodiscard]] bool parse_dump_options(int argc, char** argv, DumpOptions& options) noexcept {
	for (int i = 2; i < argc; ++i) {
		const std::string_view arg{argv[i]};
		std::string_view value;
		uint64_t number = 0;
		if (parse_arg(arg, "--seeds", value)) {
			if (!parse_uint(value, number) || number == 0 || number > 4096) {
				std::println(stderr, "[dump-tiles] bad --seeds value '{}'", value);
				return false;
			}
			options.seeds = static_cast<uint32_t>(number);
		} else if (parse_arg(arg, "--size", value)) {
			if (!parse_uint(value, number) || number < 16 || number > 512) {
				std::println(stderr, "[dump-tiles] bad --size value '{}' (16..512)", value);
				return false;
			}
			options.size = static_cast<uint32_t>(number);
		} else if (parse_arg(arg, "--golden-dir", value)) {
			options.golden_dir = std::string{value};
		} else if (arg == "--write-golden") {
			options.write_golden = true;
		} else if (arg == "--check-golden") {
			options.check_golden = true;
		} else {
			std::println(stderr, "[dump-tiles] unknown argument '{}'", arg);
			return false;
		}
	}
	if (options.write_golden && options.check_golden) {
		std::println(stderr, "[dump-tiles] --write-golden and --check-golden are mutually exclusive");
		return false;
	}
	return true;
}

[[nodiscard]] int run_dump_tiles(int argc, char** argv) {
	DumpOptions options;
	if (!parse_dump_options(argc, argv, options)) {
		return 2;
	}

	uint32_t failures = 0;
	uint32_t written = 0;

	for (uint32_t index = 0; index < options.seeds; ++index) {
		const uint64_t seed = static_cast<uint64_t>(index) * 7919ull + 12345ull;
		core::world::WorldMap world;
		const auto result = world.generate(options.size, options.size, seed);
		if (!result) {
			std::println(stderr, "[dump-tiles] seed {} generation failed: {}", seed, core::world::to_string(result.error()));
			++failures;
			continue;
		}

		const uint64_t digest = hash_map(world);
		const auto props = world.props();
		const auto stats = world.summary_stats();
		std::println(
			"seed={:<20} size={} hash={:016x} props={:<5} land={:.3f}",
			seed,
			options.size,
			digest,
			props.size(),
			static_cast<double>(stats.main_land_ratio)
		);

		if (options.write_golden || options.check_golden) {
			char path[512]{};
			std::snprintf(
				path,
				sizeof(path),
				"%s/tiles_seed%llu_%u.hash",
				options.golden_dir.c_str(),
				static_cast<unsigned long long>(seed),
				options.size
			);
			if (options.write_golden) {
				if (std::FILE* file = std::fopen(path, "wb")) {
					std::fprintf(file, "%016llx\n", static_cast<unsigned long long>(digest));
					std::fclose(file);
					++written;
				} else {
					std::println(stderr, "[dump-tiles] cannot write '{}'", path);
					++failures;
				}
			} else {
				char expected[64]{};
				std::FILE* file = std::fopen(path, "rb");
				if (file == nullptr) {
					std::println(stderr, "[dump-tiles] missing golden '{}'", path);
					++failures;
					continue;
				}
				const char* got = std::fgets(expected, static_cast<int>(sizeof(expected)), file);
				std::fclose(file);
				if (got == nullptr) {
					std::println(stderr, "[dump-tiles] empty golden '{}'", path);
					++failures;
					continue;
				}
				const std::string_view expected_view{expected};
				const auto trimmed = expected_view.substr(0, expected_view.find_first_of("\r\n"));
				const std::string actual = std::format("{:016x}", digest);
				if (trimmed != actual) {
					std::println(stderr, "[dump-tiles] MISMATCH '{}': expected {} got {}", path, trimmed, actual);
					++failures;
				}
			}
		}
	}

	if (options.write_golden) {
		std::println("[dump-tiles] wrote {} golden file(s) into '{}'", written, options.golden_dir);
	}
	if (failures > 0) {
		std::println(stderr, "[dump-tiles] FAILED with {} problem(s)", failures);
		return 1;
	}
	if (options.check_golden) {
		std::println("[dump-tiles] golden check passed for {} seed(s)", options.seeds);
	}
	return 0;
}

[[nodiscard]] uint32_t run_version() {
	std::println("sim_cli {} (sandbox-sim chieftain rewrite)", CLI_VERSION);
	std::println("commands: version | dump-tiles | data_check | world_check | world_dump | run | matrix | idle | bench");
	return 0;
}

} // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::println(stderr, "usage: sim_cli <version|dump-tiles|data_check|world_check|world_dump|run|matrix|idle|bench|a4> [options]");
		return 2;
	}
	const std::string_view command{argv[1]};
	if (command == "version") {
		return static_cast<int>(run_version());
	}
	if (command == "dump-tiles") {
		return run_dump_tiles(argc, argv);
	}
	if (command == "world_check") {
		uint64_t seeds = 32;
		uint64_t size = 192;
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			std::string_view value;
			uint64_t parsed = 0;
			if (parse_arg(option, "--seeds", value) && parse_uint(value, parsed) && parsed >= 1 && parsed <= 256) {
				seeds = parsed;
			} else if (parse_arg(option, "--size", value) && parse_uint(value, parsed) && parsed >= 64 && parsed <= 512) {
				size = parsed;
			} else {
				std::println(stderr, "[world_check] bad argument '{}'", option);
				return 2;
			}
		}
		return cli::run_world_check(static_cast<uint32_t>(seeds), static_cast<uint32_t>(size));
	}
	if (command == "world_dump") {
		uint64_t seed = 12345;
		uint64_t size = 192;
		uint64_t domain = 0;
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			std::string_view value;
			uint64_t parsed = 0;
			if (parse_arg(option, "--seed", value) && parse_uint(value, parsed)) {
				seed = parsed;
			} else if (parse_arg(option, "--size", value) && parse_uint(value, parsed) && parsed >= 64 && parsed <= 1024) {
				size = parsed;
			} else if (parse_arg(option, "--domain", value) && parse_uint(value, parsed) && parsed <= 4) {
				domain = parsed;
			} else {
				std::println(stderr, "[world_dump] bad argument '{}'", option);
				return 2;
			}
		}
		return cli::run_world_dump(seed, static_cast<uint32_t>(size), static_cast<uint32_t>(domain));
	}
	if (command == "run") {
		cli::RunOptions options{};
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			std::string_view value;
			uint64_t parsed = 0;
			if (parse_arg(option, "--seed", value) && parse_uint(value, parsed)) {
				options.seed = parsed;
			} else if (parse_arg(option, "--size", value) && parse_uint(value, parsed) && parsed >= 64 && parsed <= 512) {
				options.size = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--days", value) && parse_uint(value, parsed) && parsed > 0 && parsed <= 365000) {
				options.days = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--domain", value) && parse_uint(value, parsed) && parsed <= 4) {
				options.domain = static_cast<core::data::Domain>(parsed);
			} else if (parse_arg(option, "--scale", value) && parse_uint(value, parsed) && parsed <= 3) {
				options.scale = static_cast<core::data::Scale>(parsed);
			} else if (parse_arg(option, "--difficulty", value) && parse_uint(value, parsed) && parsed <= 2) {
				options.difficulty = static_cast<core::data::Difficulty>(parsed);
			} else if (parse_arg(option, "--set", value)) {
				const std::size_t eq = value.find('=');
				if (eq == std::string_view::npos) {
					std::println(stderr, "[run] --set expects key=value; keys: {}", core::sim::balance_keys_help());
					return 2;
				}
				uint64_t tuned = 0;
				if (!parse_uint(value.substr(eq + 1), tuned) ||
					!core::sim::apply_tuning_key(options.tuning, value.substr(0, eq), static_cast<int64_t>(tuned))) {
					std::println(stderr, "[run] bad --set value '{}'; keys: {}", value, core::sim::balance_keys_help());
					return 2;
				}
			} else if (option == "--no-bot") {
				options.bot = false;
			} else if (option == "--verbose") {
				options.verbose = true;
			} else if (option == "--tactics") {
				options.tactical_battles = true;
			} else {
				std::println(stderr, "[run] bad argument '{}'", option);
				return 2;
			}
		}
		return cli::run_single(options);
	}
	if (command == "matrix" || command == "idle") {
		cli::MatrixOptions options{};
		options.tag = command == "idle" ? "idle" : "matrix";
		options.bot = command != "idle";
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			std::string_view value;
			uint64_t parsed = 0;
			if (parse_arg(option, "--seeds", value) && parse_uint(value, parsed) && parsed >= 1 && parsed <= 128) {
				options.seeds = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--size", value) && parse_uint(value, parsed) && parsed >= 64 && parsed <= 512) {
				options.size = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--days", value) && parse_uint(value, parsed) && parsed > 0 && parsed <= 365000) {
				options.days = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--set", value)) {
				const std::size_t eq = value.find('=');
				if (eq == std::string_view::npos) {
					std::println(stderr, "[matrix] --set expects key=value; keys: {}", core::sim::balance_keys_help());
					return 2;
				}
				uint64_t tuned = 0;
				if (!parse_uint(value.substr(eq + 1), tuned) ||
					!core::sim::apply_tuning_key(options.tuning, value.substr(0, eq), static_cast<int64_t>(tuned))) {
					std::println(stderr, "[matrix] bad --set value '{}'; keys: {}", value, core::sim::balance_keys_help());
					return 2;
				}
			} else if (parse_arg(option, "--tag", value)) {
				options.tag = std::string{value};
			} else if (option == "--tactics") {
				options.tactical_battles = true;
			} else {
				std::println(stderr, "[matrix] bad argument '{}'", option);
				return 2;
			}
		}
		return command == "idle" ? cli::run_idle(options) : cli::run_matrix(options);
	}
	if (command == "a4") {
		cli::A4Options options{};
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			std::string_view value;
			uint64_t parsed = 0;
			if (parse_arg(option, "--seeds", value) && parse_uint(value, parsed) && parsed >= 1 && parsed <= 32) {
				options.seeds = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--size", value) && parse_uint(value, parsed) && parsed >= 64 && parsed <= 512) {
				options.size = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--days", value) && parse_uint(value, parsed) && parsed > 0 && parsed <= 365000) {
				options.days = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--tag", value)) {
				options.tag = std::string{value};
			} else if (option == "--tactics") {
				options.tactical_battles = true;
			} else {
				std::println(stderr, "[a4] bad argument '{}'", option);
				return 2;
			}
		}
		return cli::run_a4(options);
	}	if (command == "bench") {
		cli::BenchOptions options{};
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			std::string_view value;
			uint64_t parsed = 0;
			if (parse_arg(option, "--size", value) && parse_uint(value, parsed) && parsed >= 64 && parsed <= 512) {
				options.size = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--humans", value) && parse_uint(value, parsed) && parsed <= 2500) {
				options.extra_population = static_cast<uint16_t>(parsed);
			} else if (parse_arg(option, "--ticks", value) && parse_uint(value, parsed) && parsed >= 10 && parsed <= 100000) {
				options.ticks = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--repeats", value) && parse_uint(value, parsed) && parsed >= 1 && parsed <= 20) {
				options.repeats = static_cast<uint32_t>(parsed);
			} else {
				std::println(stderr, "[bench] bad argument '{}'", option);
				return 2;
			}
		}
		return cli::run_bench(options);
	}
	if (command == "data_check") {
		bool dump_catalog = false;
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			if (option == "--dump") {
				dump_catalog = true;
			} else {
				std::println(stderr, "[data_check] unknown argument '{}'", option);
				return 2;
			}
		}
		return cli::run_data_check(dump_catalog);
	}
	if (command == "chronicle") {
		cli::ChronicleOptions options{};
		for (int i = 2; i < argc; ++i) {
			const std::string_view option{argv[i]};
			std::string_view value;
			uint64_t parsed = 0;
			if (parse_arg(option, "--seed", value) && parse_uint(value, parsed)) {
				options.seed = parsed;
			} else if (parse_arg(option, "--size", value) && parse_uint(value, parsed) && parsed >= 64 && parsed <= 512) {
				options.size = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--years", value) && parse_uint(value, parsed) && parsed >= 1 && parsed <= 10000) {
				options.years = static_cast<uint32_t>(parsed);
			} else if (parse_arg(option, "--pop", value) && parse_uint(value, parsed) && parsed >= 3 && parsed <= 500) {
				options.population = static_cast<uint16_t>(parsed);
			} else if (parse_arg(option, "--domain", value) && parse_uint(value, parsed) && parsed <= 4) {
				options.domain = static_cast<core::data::Domain>(parsed);
			} else if (option == "--no-bot") {
				options.bot = false;
			} else {
				std::println(stderr, "[chronicle] bad argument '{}'", option);
				return 2;
			}
		}
		return cli::run_chronicle(options);
	}
	std::println(stderr, "unknown command '{}'", command);
	std::println(stderr, "usage: sim_cli <version|dump-tiles|data_check|world_check|world_dump|run|matrix|idle|bench|a4|chronicle> [options]");
	return 2;
}
