// 开局参数校验 (P1.7).

#include "sim/start_config.h"

#include <cstdint>

namespace core::sim {

namespace {

constexpr int16_t FATE_BASE = static_cast<int16_t>(core::data::DEFAULT_FATE_POINTS);
constexpr int16_t FATE_RANDOM_BONUS = static_cast<int16_t>(core::data::RANDOM_DOMAIN_FATE_BONUS);

[[nodiscard]] int16_t scale_cost(core::data::Scale scale) noexcept {
	return core::data::scale_def(scale).fate_cost;
}

[[nodiscard]] int16_t scale_refund(core::data::Scale scale) noexcept {
	return core::data::scale_def(scale).fate_refund;
}

} // namespace

StartConfigValidation validate_start_config(const StartConfig& config) noexcept {
	StartConfigValidation result{};

	if (static_cast<std::size_t>(config.domain) >= static_cast<std::size_t>(core::data::Domain::Count)) {
		result.error = core::Error::InvalidArgument;
		return result;
	}
	if (static_cast<std::size_t>(config.scale) >= static_cast<std::size_t>(core::data::Scale::Count)) {
		result.error = core::Error::InvalidArgument;
		return result;
	}
	if (static_cast<std::size_t>(config.difficulty) >= static_cast<std::size_t>(core::data::Difficulty::Count)) {
		result.error = core::Error::InvalidArgument;
		return result;
	}
	if (config.width < 64 || config.height < 64 || config.width > 1024 || config.height > 1024) {
		result.error = core::Error::InvalidArgument;
		return result;
	}

	const core::data::ScaleDef& scale = core::data::scale_def(config.scale);
	if (config.population < scale.pop_min || config.population > scale.pop_max) {
		result.error = core::Error::InvalidArgument;
		return result;
	}
	if (config.fate_spend_count > MAX_FATE_SPENDS) {
		result.error = core::Error::CapacityExceeded;
		return result;
	}

	// Fate accounting: base + random-domain bonus + small-tribe refund - scale cost - purchases.
	result.fate_granted = FATE_BASE;
	if (config.random_domain) {
		result.fate_granted += FATE_RANDOM_BONUS;
	}
	result.fate_granted += scale_refund(config.scale);
	result.fate_spent = scale_cost(config.scale);

	for (uint8_t index = 0; index < config.fate_spend_count; ++index) {
		const FateSpend& spend = config.fate_spends[index];
		if (static_cast<std::size_t>(spend.category) >=
			static_cast<std::size_t>(core::data::FatePurchase::Count)) {
			result.error = core::Error::InvalidArgument;
			return result;
		}
		// option_index must point into FATE_OPTION_DEFS and match the category.
		if (spend.option_index >= core::data::FATE_OPTION_DEFS.size()) {
			result.error = core::Error::InvalidArgument;
			return result;
		}
		const core::data::FateOptionDef& option = core::data::fate_option(spend.option_index);
		if (option.category != spend.category) {
			result.error = core::Error::InvalidArgument;
			return result;
		}
		result.fate_spent += static_cast<int16_t>(option.cost);
	}

	// 迁徙大部 has no spare fate to spend (plan §0 Q8: 全点投入).
	if (config.scale == core::data::Scale::GreatMigration && config.fate_spend_count > 0) {
		result.error = core::Error::PrerequisiteMissing;
		return result;
	}

	result.fate_remaining = static_cast<int16_t>(result.fate_granted - result.fate_spent);
	if (result.fate_remaining < 0) {
		result.error = core::Error::InsufficientResource;
		return result;
	}

	// 随机域的实际抽选发生在 WorldSim::create（需要 Rng）；这里只回填请求值。
	result.resolved_domain = config.domain;
	result.valid = true;
	result.error = core::Error::None;
	return result;
}

StartConfig make_start_config(
	core::data::Domain domain,
	core::data::Scale scale,
	uint64_t seed
) noexcept {
	StartConfig config{};
	config.seed = seed;
	config.domain = domain;
	config.scale = scale;
	// Mid-range population for the scale keeps builders' assumptions simple.
	const core::data::ScaleDef& scale_def = core::data::scale_def(scale);
	config.population = static_cast<uint16_t>((scale_def.pop_min + scale_def.pop_max) / 2);
	return config;
}

} // namespace core::sim
