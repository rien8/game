// sim_cli - native validation / balancing entry point for the chieftain rewrite.
//
// Phase 0 (P0.2) only exposes the commands needed to pin the map golden hashes:
//   version
//   dump-tiles [--seeds=N] [--size=N] [--write-golden] [--check-golden] [--golden-dir=<path>]
//
// Later phases extend this file with run/matrix/bench/idle/data_check (P1.8).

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

constexpr std::string_view CLI_VERSION = "0.2.0-p0";

// FNV-1a 64-bit: stable, endianness-agnostic for the values we feed it.
class Hash64 {
public:
	void bytes(const void* data, size_t size) noexcept {
		const auto* ptr = static_cast<const unsigned char*>(data);
		for (size_t i = 0; i < size; ++i) {
			m_state ^= static_cast<uint64_t>(ptr[i]);
			m_state *= PRIME;
		}
	}

	template <typename T>
	void value(const T& raw) noexcept {
		bytes(&raw, sizeof(T));
	}

	void unsigned_value(uint64_t raw) noexcept {
		bytes(&raw, sizeof(raw));
	}

	[[nodiscard]] uint64_t digest() const noexcept { return m_state; }

private:
	static constexpr uint64_t BASIS = 1469598103934665603ull;
	static constexpr uint64_t PRIME = 1099511628211ull;
	uint64_t m_state = BASIS;
};

[[nodiscard]] uint64_t hash_map(const core::world::WorldMap& world) noexcept {
	Hash64 hasher;
	hasher.unsigned_value(static_cast<uint64_t>(world.width()));
	hasher.unsigned_value(static_cast<uint64_t>(world.height()));
	hasher.unsigned_value(world.seed());

	const auto tiles = world.tiles();
	hasher.unsigned_value(static_cast<uint64_t>(tiles.size()));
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
	hasher.unsigned_value(static_cast<uint64_t>(props.size()));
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
	hasher.unsigned_value(static_cast<uint64_t>(land.size()));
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
	std::println("commands: version | dump-tiles");
	return 0;
}

} // namespace

int main(int argc, char** argv) {
	if (argc < 2) {
		std::println(stderr, "usage: sim_cli <version|dump-tiles> [options]");
		return 2;
	}
	const std::string_view command{argv[1]};
	if (command == "version") {
		return static_cast<int>(run_version());
	}
	if (command == "dump-tiles") {
		return run_dump_tiles(argc, argv);
	}
	std::println(stderr, "unknown command '{}'", command);
	std::println(stderr, "usage: sim_cli <version|dump-tiles> [options]");
	return 2;
}
