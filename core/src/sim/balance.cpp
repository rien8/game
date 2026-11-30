// P1.9 balance tuning key parser.

#include "sim/balance.h"

#include <cstdint>
#include <string_view>

namespace core::sim {

namespace {

[[nodiscard]] bool in_mille_band(int64_t value) noexcept {
	return value >= 100 && value <= 20000;
}

} // namespace

bool apply_tuning_key(BalanceTuning& tuning, std::string_view key, int64_t value) noexcept {
	if (key == "yield") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.yield_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "birth") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.birth_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "starve") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.starvation_death_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "lifespan") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.lifespan_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "fauna") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.fauna_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "raid_size") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.raid_size_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "raid_power") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.raid_power_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "guard") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.guard_mitigation_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "pressure_start") {
		if (value < 0 || value > 3600) {
			return false;
		}
		tuning.pressure_start_day = static_cast<uint16_t>(value);
		return true;
	}
	if (key == "late_pressure") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.late_pressure_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "trib_threshold") {
		if (value < 1 || value > 100) {
			return false;
		}
		tuning.tribulation_threshold = static_cast<uint8_t>(value);
		return true;
	}
	if (key == "trib_freq") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.tribulation_freq_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "attr_growth") {
		if (value < 0 || value > 20) {
			return false;
		}
		tuning.attr_growth_per_decade = static_cast<uint16_t>(value);
		return true;
	}
	if (key == "vg_supplies") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.vanguard_supplies_mul = static_cast<PerMille>(value);
		return true;
	}
	if (key == "settle_grain") {
		if (!in_mille_band(value)) {
			return false;
		}
		tuning.settle_grain_mul = static_cast<PerMille>(value);
		return true;
	}
	return false;
}

std::string_view balance_keys_help() noexcept {
	return "yield birth starve lifespan fauna raid_size raid_power guard pressure_start "
		   "late_pressure trib_threshold trib_freq attr_growth vg_supplies settle_grain";
}

} // namespace core::sim
