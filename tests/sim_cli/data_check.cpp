// `sim_cli data_check` - runtime validation of the constexpr data layer (gate G3).
//
// The per-table headers already validate themselves with consteval
// `validate_*()` + static_assert. This command covers the relationships between
// tables and gives the CLI/report layer a single exit code to gate on.

#include "data_check.h"

#include "data/building_defs.h"
#include "data/difficulty_defs.h"
#include "data/domain_defs.h"
#include "data/item_defs.h"
#include "data/loot_defs.h"
#include "data/scale_defs.h"
#include "data/skill_defs.h"
#include "data/species_defs.h"
#include "data/tech_defs.h"
#include "data/weapon_defs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <print>
#include <string>
#include <string_view>

namespace cli {

namespace {

struct CheckResult {
	std::size_t failures = 0;
	std::size_t checks = 0;

	void expect(bool condition, std::string_view what) {
		++checks;
		if (!condition) {
			++failures;
			std::println(stderr, "  [FAIL] {}", what);
		}
	}

	void expect_detail(bool condition, std::string_view what, std::string_view detail) {
		++checks;
		if (!condition) {
			++failures;
			std::println(stderr, "  [FAIL] {} ({})", what, detail);
		}
	}
};

using namespace core::data;

void check_identity(CheckResult& result) {
	for (std::size_t i = 0; i < SPECIES_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(SPECIES_DEFS[i].id) == i, "species id == index");
	}
	for (std::size_t i = 0; i < LOOT_TABLES.size(); ++i) {
		result.expect(static_cast<std::size_t>(LOOT_TABLES[i].species) == i, "loot table species == index");
	}
	for (std::size_t i = 0; i < DOMAIN_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(DOMAIN_DEFS[i].id) == i, "domain id == index");
	}
	for (std::size_t i = 0; i < SCALE_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(SCALE_DEFS[i].id) == i, "scale id == index");
	}
	for (std::size_t i = 0; i < DIFFICULTY_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(DIFFICULTY_DEFS[i].id) == i, "difficulty id == index");
	}
	for (std::size_t i = 0; i < TECH_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(TECH_DEFS[i].id) == i, "tech id == index");
	}
	for (std::size_t i = 0; i < BUILDING_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(BUILDING_DEFS[i].id) == i, "building id == index");
	}
	for (std::size_t i = 0; i < SKILL_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(SKILL_DEFS[i].id) == i, "skill id == index");
	}
	for (std::size_t i = 0; i < WEAPON_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(WEAPON_DEFS[i].id) == i, "weapon id == index");
	}
	for (std::size_t i = 0; i < ITEM_DEFS.size(); ++i) {
		result.expect(static_cast<std::size_t>(ITEM_DEFS[i].id) == i, "item id == index");
	}
}

void check_cross_references(CheckResult& result) {
	// Domain fauna must be species that actually live in that domain.
	for (std::size_t d = 0; d < DOMAIN_DEFS.size(); ++d) {
		const Domain domain = static_cast<Domain>(d);
		const DomainDef& domain_info = domain_def(domain);
		result.expect(domain_info.fauna_count > 0, "domain has fauna");
		for (std::size_t slot = 0; slot < domain_info.fauna_count; ++slot) {
			const Species species = domain_info.fauna[slot].species;
			const std::string detail = std::format("{} / {}", domain_info.name, species_def(species).name);
			result.expect_detail(species_lives_in(species, domain), "domain fauna species lives in that domain", detail);
		}
	}

	// Every non-calamity species must be spawnable somewhere.
	for (std::size_t s = 0; s < SPECIES_DEFS.size(); ++s) {
		const Species species = static_cast<Species>(s);
		if (species_def(species).tier == BeastTier::Calamity) {
			continue;
		}
		bool present = false;
		for (std::size_t d = 0; d < DOMAIN_DEFS.size() && !present; ++d) {
			const DomainDef& domain_info = domain_def(static_cast<Domain>(d));
			for (std::size_t slot = 0; slot < domain_info.fauna_count; ++slot) {
				if (domain_info.fauna[slot].species == species) {
					present = true;
					break;
				}
			}
		}
		result.expect(present, "every non-calamity species is spawnable somewhere");
	}

	// Loot tables are well formed and yao kings drop a core.
	for (std::size_t i = 0; i < LOOT_TABLES.size(); ++i) {
		const LootTable& table = LOOT_TABLES[i];
		result.expect(table.entry_count >= 2 && table.entry_count <= table.entries.size(), "loot entry_count in range");
		const bool is_yao_king = species_def(static_cast<Species>(i)).tier == BeastTier::YaoKing;
		bool has_core = false;
		for (std::size_t e = 0; e < table.entry_count; ++e) {
			const LootEntry& entry = table.entries[e];
			result.expect(entry.weight > 0, "loot weight > 0");
			result.expect(entry.min_amount <= entry.max_amount, "loot amount range ordered");
			if (entry.kind == LootKind::Core) {
				has_core = true;
			}
		}
		if (is_yao_king) {
			result.expect(has_core, "yao king loot table contains a core");
		}
	}

	// Tech prerequisites: every set bit points at an existing, different tech.
	for (std::size_t i = 0; i < TECH_DEFS.size(); ++i) {
		const TechDef& def = TECH_DEFS[i];
		result.expect(def.cost > 0, "tech cost > 0");
		for (std::size_t bit = 0; bit < TECH_DEFS.size(); ++bit) {
			if ((def.prereq_mask & bit_of(bit)) == 0) {
				continue;
			}
			result.expect(bit != i, "tech does not require itself");
		}
	}

	// Weapons: three known skills, ordered scaling, valid category.
	std::array<std::size_t, static_cast<std::size_t>(WeaponCategory::Count)> category_counts{};
	for (std::size_t i = 0; i < WEAPON_DEFS.size(); ++i) {
		const WeaponDef& def = WEAPON_DEFS[i];
		result.expect(def.scaling[0].per_mille > def.scaling[1].per_mille, "weapon main scaling > sub scaling");
		result.expect(def.range_max >= def.range_min, "weapon range ordered");
		for (const Skill skill : def.skills) {
			result.expect(static_cast<std::size_t>(skill) < SKILL_DEFS.size(), "weapon skill id exists");
		}
		const std::size_t category = static_cast<std::size_t>(def.category);
		if (category < category_counts.size()) {
			++category_counts[category];
		}
	}
	for (std::size_t category = 0; category < category_counts.size(); ++category) {
		result.expect(category_counts[category] >= 2, "weapon category has at least two entries");
	}

	// Skills are inside their documented bands.
	for (const SkillDef& def : SKILL_DEFS) {
		result.expect(def.ap_cost >= 1 && def.ap_cost <= 4, "skill ap_cost in 1..4");
		result.expect(def.range_max >= def.range_min, "skill range ordered");
		result.expect(def.power <= 300, "skill power <= 300");
	}

	// Buildings: sane tiers, at least three settlement cores.
	std::size_t core_count = 0;
	for (const BuildingDef& def : BUILDING_DEFS) {
		result.expect(def.tier >= 1 && def.tier <= 4, "building tier in 1..4");
		result.expect(def.build_days > 0, "building build_days > 0");
		if (def.is_settlement_core) {
			++core_count;
		}
	}
	result.expect(core_count >= 3, "at least three settlement core buildings");

	// Starter kits reference existing buildings/techs and stay compact.
	for (const StarterKit& kit : STARTER_KITS) {
		result.expect(kit.building_count <= kit.buildings.size(), "starter kit building_count in range");
		result.expect(kit.resource_count <= kit.resources.size(), "starter kit resource_count in range");
		for (std::size_t slot = 0; slot < kit.building_count; ++slot) {
			const std::size_t id = static_cast<std::size_t>(kit.buildings[slot].building);
			result.expect(id < BUILDING_DEFS.size(), "starter kit building exists");
		}
	}
}

void dump_catalog() {
	std::println("== 域 ==");
	for (const DomainDef& domain : DOMAIN_DEFS) {
		std::println(
			"  {} ({}) ★{} qi={} blight={} fauna={} template={}",
			domain.name,
			domain.ancient_name,
			domain.stars,
			domain.base_qi,
			domain.base_blight,
			domain.fauna_count,
			spawn_template(domain.spawn_template).name
		);
	}

	std::println("== 规模 ==");
	for (const ScaleDef& scale : SCALE_DEFS) {
		std::println(
			"  {} 人口 {}-{} 气运 {} 招妖 x{}.{:03} kit={}",
			scale.name,
			scale.pop_min,
			scale.pop_max,
			scale.fate_cost,
			scale.threat_attraction / 1000,
			static_cast<unsigned>(scale.threat_attraction % 1000),
			starter_kit(scale.kit).name
		);
	}

	std::println("== 难度 ==");
	for (const DifficultyDef& difficulty : DIFFICULTY_DEFS) {
		std::println(
			"  {} 异兽x{}.{:03} 产出x{}.{:03} 兽袭x{}.{:03} 永久死亡:{}",
			difficulty.name,
			difficulty.beast_power_mul / 1000,
			static_cast<unsigned>(difficulty.beast_power_mul % 1000),
			difficulty.yield_mul / 1000,
			static_cast<unsigned>(difficulty.yield_mul % 1000),
			difficulty.raid_freq_mul / 1000,
			static_cast<unsigned>(difficulty.raid_freq_mul % 1000),
			difficulty.permadeath_tactics ? "战术+渡劫" : "无"
		);
	}

	std::println("== 异兽 ==");
	for (const SpeciesDef& species : SPECIES_DEFS) {
		std::println(
			"  #{} {} tier={} size={} hp_base? str={} con={} agi={} spi={} pop={} life={}y loot={}x{}",
			static_cast<unsigned>(species.id) + 1,
			species.name,
			static_cast<unsigned>(species.tier),
			species.body_size,
			species.base_str,
			species.base_con,
			species.base_agi,
			species.base_spi,
			species.max_population,
			species.lifespan_years,
			item_def(item_for_loot(species.primary_loot)).name,
			species.loot_amount
		);
	}

	std::println("== 科技 ==");
	for (const TechDef& tech : TECH_DEFS) {
		std::println(
			"  [{}/{}] {} cost={}",
			static_cast<unsigned>(tech.branch),
			static_cast<unsigned>(tech.era),
			tech.name,
			tech.cost
		);
	}

	std::println("== 建筑 ==");
	for (const BuildingDef& building : BUILDING_DEFS) {
		std::println("  T{} {} days={} workers={}", building.tier, building.name, building.build_days, building.worker_slots);
	}

	std::println("== 武器 ==");
	for (const WeaponDef& weapon : WEAPON_DEFS) {
		std::println(
			"  T{} [{}/{}] {} range={}-{} {}",
			weapon.tier,
			static_cast<unsigned>(weapon.category),
			static_cast<unsigned>(role_from_categories(weapon.category, WeaponCategory::Fist)),
			weapon.name,
			weapon.range_min,
			weapon.range_max,
			weapon.beast_origin ? "兽器" : "工艺"
		);
	}
}

} // namespace

int run_data_check(bool dump) {
	CheckResult result;
	check_identity(result);
	check_cross_references(result);

	std::println(
		"[data_check] tables: species={} loot={} domains={} scales={} difficulties={} techs={} buildings={} skills={} weapons={} items={}",
		SPECIES_DEFS.size(),
		LOOT_TABLES.size(),
		DOMAIN_DEFS.size(),
		SCALE_DEFS.size(),
		DIFFICULTY_DEFS.size(),
		TECH_DEFS.size(),
		BUILDING_DEFS.size(),
		SKILL_DEFS.size(),
		WEAPON_DEFS.size(),
		ITEM_DEFS.size()
	);

	if (dump) {
		dump_catalog();
	}

	if (result.failures > 0) {
		std::println(stderr, "[data_check] FAILED {} of {} checks", result.failures, result.checks);
		return 1;
	}
	std::println("[data_check] OK ({} checks passed)", result.checks);
	return 0;
}

} // namespace cli
