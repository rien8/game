// Cross-table integrity checks for the whole data layer (gate G3).
//
// Each table header validates itself at compile time (`consteval validate_*` +
// static_assert). These runtime tests cover the *relationships between* tables,
// which no single header can see: habitat masks vs domain fauna, loot tables vs
// species, weapon skill references, tech prerequisite graph shape.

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
#include "test_framework.h"

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

TEST_CASE(data, all_tables_have_expected_sizes) {
	using namespace core::data;
	ASSERT_EQ(SPECIES_DEFS.size(), 24u);
	ASSERT_EQ(LOOT_TABLES.size(), 24u);
	ASSERT_EQ(DOMAIN_DEFS.size(), 5u);
	ASSERT_EQ(SPAWN_TEMPLATES.size(), 5u);
	ASSERT_EQ(DIFFICULTY_DEFS.size(), 3u);
	ASSERT_EQ(TECH_DEFS.size(), static_cast<std::size_t>(Tech::Count));
	ASSERT_EQ(BUILDING_DEFS.size(), static_cast<std::size_t>(Building::Count));
	ASSERT_EQ(SKILL_DEFS.size(), static_cast<std::size_t>(Skill::Count));
	ASSERT_EQ(WEAPON_DEFS.size(), static_cast<std::size_t>(Weapon::Count));
	ASSERT_TRUE(BUILDING_DEFS.size() >= 18u && BUILDING_DEFS.size() <= 22u);
	ASSERT_TRUE(WEAPON_DEFS.size() >= 30u);
	ASSERT_TRUE(SKILL_DEFS.size() >= 32u);
}

TEST_CASE(data, species_table_shape) {
	using namespace core::data;
	for (std::size_t i = 0; i < SPECIES_DEFS.size(); ++i) {
		const SpeciesDef& def = species_def(static_cast<Species>(i));
		ASSERT_EQ(static_cast<std::size_t>(def.id), i);
		ASSERT_FALSE(def.name.empty());
		ASSERT_TRUE(def.body_size == 1 || def.body_size == 3 || def.body_size == 4 || def.body_size == 7);
		ASSERT_TRUE(def.base_str <= 100 && def.base_con <= 100 && def.base_agi <= 100 && def.base_spi <= 100);
		ASSERT_TRUE(def.aggression <= 100);
		ASSERT_TRUE(def.max_population > 0);
		ASSERT_TRUE(def.lifespan_years > 0);
		ASSERT_TRUE(def.loot_amount >= 1 && def.loot_amount <= 5);
		ASSERT_TRUE(def.habitat_mask != 0); // every species lives somewhere

		switch (def.tier) {
			case BeastTier::Auspicious:
			case BeastTier::Fierce:
				ASSERT_EQ(def.body_size, 1);
				break;
			case BeastTier::YaoKing:
				ASSERT_TRUE(def.body_size >= 3);
				break;
			case BeastTier::Calamity:
				ASSERT_EQ(def.body_size, 7);
				break;
			default:
				TEST_FAIL("unknown BeastTier");
		}
	}
}

TEST_CASE(data, domain_fauna_species_actually_live_there) {
	using namespace core::data;
	for (std::size_t d = 0; d < DOMAIN_DEFS.size(); ++d) {
		const Domain domain = static_cast<Domain>(d);
		const DomainDef& def = domain_def(domain);
		for (std::size_t slot = 0; slot < def.fauna_count; ++slot) {
			const Species species = def.fauna[slot].species;
			ASSERT_TRUE(species_lives_in(species, domain));
		}
	}
}

TEST_CASE(data, every_species_is_reachable_somewhere) {
	using namespace core::data;
	for (std::size_t s = 0; s < SPECIES_DEFS.size(); ++s) {
		const Species species = static_cast<Species>(s);
		const SpeciesDef& def = species_def(species);
		bool present = false;
		for (std::size_t d = 0; d < DOMAIN_DEFS.size() && !present; ++d) {
			const DomainDef& domain = domain_def(static_cast<Domain>(d));
			for (std::size_t slot = 0; slot < domain.fauna_count; ++slot) {
				if (domain.fauna[slot].species == species) {
					present = true;
					break;
				}
			}
		}
		// 21-24 (灾厄) are 量劫-only and intentionally absent from domain fauna.
		if (def.tier != BeastTier::Calamity) {
			ASSERT_TRUE(present);
		}
	}
}

TEST_CASE(data, loot_tables_match_species_identity) {
	using namespace core::data;
	for (std::size_t i = 0; i < LOOT_TABLES.size(); ++i) {
		const LootTable& table = loot_table(static_cast<Species>(i));
		ASSERT_EQ(static_cast<std::size_t>(table.species), i);
		ASSERT_TRUE(table.entry_count >= 2);
		ASSERT_TRUE(table.entry_count <= table.entries.size());
		for (std::size_t e = 0; e < table.entry_count; ++e) {
			const LootEntry& entry = table.entries[e];
			ASSERT_TRUE(entry.weight > 0);
			ASSERT_TRUE(entry.min_amount <= entry.max_amount);
			ASSERT_TRUE(static_cast<std::size_t>(entry.kind) < static_cast<std::size_t>(LootKind::Count));
			// No duplicate loot kind within one table.
			for (std::size_t other = e + 1; other < table.entry_count; ++other) {
				ASSERT_TRUE(entry.kind != table.entries[other].kind);
			}
		}
		// Every yao king drops a core that requires a part break (plan §2.5).
		if (species_def(static_cast<Species>(i)).tier == BeastTier::YaoKing) {
			bool has_core = false;
			for (std::size_t e = 0; e < table.entry_count; ++e) {
				if (table.entries[e].kind == LootKind::Core) {
					has_core = true;
				}
			}
			ASSERT_TRUE(has_core);
		}
	}
}

TEST_CASE(data, tech_prerequisites_form_an_acyclic_graph) {
	using namespace core::data;
	constexpr std::size_t NODE_COUNT = static_cast<std::size_t>(Tech::Count);

	for (std::size_t i = 0; i < NODE_COUNT; ++i) {
		const TechDef& def = tech_def(static_cast<Tech>(i));
		ASSERT_EQ(static_cast<std::size_t>(def.id), i);
		ASSERT_FALSE(def.name.empty());
		ASSERT_TRUE(def.cost > 0);
		// Every set bit must reference an existing tech and never itself.
		for (std::size_t bit = 0; bit < NODE_COUNT; ++bit) {
			if ((def.prereq_mask & bit_of(bit)) == 0) {
				continue;
			}
			ASSERT_TRUE(bit < NODE_COUNT);
			ASSERT_TRUE(bit != i);
		}
	}

	// Post-order DFS with a colour map: 0 = unvisited, 1 = on stack, 2 = done.
	std::array<uint8_t, NODE_COUNT> colour{};
	bool acyclic = true;

	struct Frame {
		std::size_t node = 0;
		std::size_t next_bit = 0;
	};
	std::array<Frame, NODE_COUNT> stack{};

	for (std::size_t root = 0; root < NODE_COUNT; ++root) {
		if (colour[root] != 0) {
			continue;
		}
		std::size_t depth = 0;
		stack[depth] = Frame{.node = root, .next_bit = 0};
		colour[root] = 1;
		while (depth < NODE_COUNT) {
			Frame& frame = stack[depth];
			const uint32_t mask = tech_def(static_cast<Tech>(frame.node)).prereq_mask;
			// Advance to the next set prerequisite bit.
			while (frame.next_bit < NODE_COUNT && (mask & bit_of(frame.next_bit)) == 0) {
				++frame.next_bit;
			}
			if (frame.next_bit == NODE_COUNT) {
				colour[frame.node] = 2;
				if (depth == 0) {
					break;
				}
				--depth;
				continue;
			}
			const std::size_t child = frame.next_bit;
			++frame.next_bit;
			if (colour[child] == 1) {
				acyclic = false;
				break;
			}
			if (colour[child] == 2) {
				continue;
			}
			colour[child] = 1;
			++depth;
			stack[depth] = Frame{.node = child, .next_bit = 0};
		}
		if (!acyclic) {
			break;
		}
	}
	ASSERT_TRUE(acyclic);
}

TEST_CASE(data, tech_covers_all_branches_and_eras) {
	using namespace core::data;
	for (std::size_t branch = 0; branch < static_cast<std::size_t>(TechBranch::Count); ++branch) {
		bool seen[4] = {false, false, false, false};
		for (const TechDef& def : TECH_DEFS) {
			if (static_cast<std::size_t>(def.branch) == branch) {
				seen[static_cast<std::size_t>(def.era)] = true;
			}
		}
		for (std::size_t era = 0; era < static_cast<std::size_t>(Era::Count); ++era) {
			ASSERT_TRUE(seen[era]);
		}
	}
}

TEST_CASE(data, building_table_shape) {
	using namespace core::data;
	std::size_t cores = 0;
	for (std::size_t i = 0; i < BUILDING_DEFS.size(); ++i) {
		const BuildingDef& def = building_def(static_cast<Building>(i));
		ASSERT_EQ(static_cast<std::size_t>(def.id), i);
		ASSERT_FALSE(def.name.empty());
		ASSERT_TRUE(def.tier >= 1 && def.tier <= 4);
		ASSERT_TRUE(def.build_days > 0);
		ASSERT_TRUE(def.worker_slots <= 12);
		if (def.is_settlement_core) {
			++cores;
			ASSERT_TRUE(def.territory_bonus > 0);
		}
	}
	ASSERT_TRUE(cores >= 3); // 图腾柱 / 石砌大祭坛 / 青铜祖庙
}

TEST_CASE(data, skill_table_shape) {
	using namespace core::data;
	for (std::size_t i = 0; i < SKILL_DEFS.size(); ++i) {
		const SkillDef& def = skill_def(static_cast<Skill>(i));
		ASSERT_EQ(static_cast<std::size_t>(def.id), i);
		ASSERT_FALSE(def.name.empty());
		ASSERT_TRUE(def.ap_cost >= 1 && def.ap_cost <= 4);
		ASSERT_TRUE(def.cooldown <= 5);
		ASSERT_TRUE(def.range_min >= 1);
		ASSERT_TRUE(def.range_max >= def.range_min && def.range_max <= 12);
		ASSERT_TRUE(def.power <= 300);
		ASSERT_TRUE(static_cast<std::size_t>(def.element) < static_cast<std::size_t>(Element::Count));
	}
}

TEST_CASE(data, weapon_table_shape_and_skill_references) {
	using namespace core::data;
	for (std::size_t i = 0; i < WEAPON_DEFS.size(); ++i) {
		const WeaponDef& def = weapon_def(static_cast<Weapon>(i));
		ASSERT_EQ(static_cast<std::size_t>(def.id), i);
		ASSERT_FALSE(def.name.empty());
		ASSERT_TRUE(def.tier >= 1 && def.tier <= 4);
		ASSERT_TRUE(def.range_min >= 1);
		ASSERT_TRUE(def.range_max >= def.range_min && def.range_max <= 12);
		ASSERT_TRUE(def.scaling[0].per_mille > def.scaling[1].per_mille);
		for (const Skill skill : def.skills) {
			ASSERT_TRUE(static_cast<std::size_t>(skill) < SKILL_DEFS.size());
		}
		for (const AttrReq& req : def.requirements) {
			ASSERT_TRUE(static_cast<std::size_t>(req.attr) < static_cast<std::size_t>(Attr::Count));
			ASSERT_TRUE(req.min_value <= 100);
		}
	}
}

TEST_CASE(data, every_weapon_category_has_at_least_two_entries) {
	using namespace core::data;
	for (std::size_t category = 0; category < static_cast<std::size_t>(WeaponCategory::Count); ++category) {
		std::size_t count = 0;
		for (const WeaponDef& def : WEAPON_DEFS) {
			if (static_cast<std::size_t>(def.category) == category) {
				++count;
			}
		}
		ASSERT_TRUE(count >= 2);
	}
}

TEST_CASE(data, combat_role_derivation) {
	using namespace core::data;
	ASSERT_TRUE(role_from_categories(WeaponCategory::ShortArm, WeaponCategory::Shield) == CombatRole::Tank);
	ASSERT_TRUE(role_from_categories(WeaponCategory::Shield, WeaponCategory::ShortArm) == CombatRole::Melee);
	ASSERT_TRUE(role_from_categories(WeaponCategory::Polearm, WeaponCategory::Shield) == CombatRole::Tank);
	ASSERT_TRUE(role_from_categories(WeaponCategory::GreatWeapon, WeaponCategory::Fist) == CombatRole::Melee);
	ASSERT_TRUE(role_from_categories(WeaponCategory::Bow, WeaponCategory::Fist) == CombatRole::Ranged);
	ASSERT_TRUE(role_from_categories(WeaponCategory::ElementStaff, WeaponCategory::Fist) == CombatRole::Mage);
	ASSERT_TRUE(role_from_categories(WeaponCategory::RitualFocus, WeaponCategory::Fist) == CombatRole::Mage);

	ASSERT_TRUE(is_melee_category(WeaponCategory::GreatWeapon));
	ASSERT_FALSE(is_melee_category(WeaponCategory::Bow));
	ASSERT_TRUE(is_ranged_category(WeaponCategory::Crossbow));
	ASSERT_TRUE(is_caster_category(WeaponCategory::RitualFocus));
}

TEST_CASE(data, scale_progression_matches_design_table) {
	using namespace core::data;
	ASSERT_EQ(SCALE_DEFS.size(), 4u);

	const ScaleDef& exiles = scale_def(Scale::EmberExiles);
	const ScaleDef& small = scale_def(Scale::SmallClan);
	const ScaleDef& medium = scale_def(Scale::MediumTribe);
	const ScaleDef& migration = scale_def(Scale::GreatMigration);

	ASSERT_EQ(exiles.pop_min, 3);
	ASSERT_EQ(exiles.pop_max, 5);
	ASSERT_EQ(exiles.fate_cost, 0);
	ASSERT_EQ(exiles.fate_refund, 40);
	ASSERT_EQ(small.pop_min, 12);
	ASSERT_EQ(small.pop_max, 15);
	ASSERT_EQ(small.fate_cost, 40);
	ASSERT_EQ(medium.pop_min, 30);
	ASSERT_EQ(medium.pop_max, 35);
	ASSERT_EQ(medium.fate_cost, 80);
	ASSERT_EQ(migration.pop_min, 50);
	ASSERT_EQ(migration.pop_max, 50);
	ASSERT_EQ(migration.fate_cost, 100);
	ASSERT_EQ(migration.forced_yao_probe_day, 15);
	ASSERT_EQ(small.forced_yao_probe_day, 0);
	ASSERT_EQ(medium.forced_yao_probe_day, 0);

	// Threat attraction rises with size (盛世招妖).
	ASSERT_TRUE(exiles.threat_attraction < small.threat_attraction);
	ASSERT_TRUE(small.threat_attraction < medium.threat_attraction);
	ASSERT_TRUE(medium.threat_attraction < migration.threat_attraction);
}

TEST_CASE(data, starter_kits_reference_real_buildings) {
	using namespace core::data;
	for (const ScaleDef& scale : SCALE_DEFS) {
		const StarterKit& kit = starter_kit(scale.kit);
		ASSERT_EQ(static_cast<std::size_t>(kit.id), static_cast<std::size_t>(scale.kit));
		ASSERT_TRUE(kit.building_count <= kit.buildings.size());
		ASSERT_TRUE(kit.resource_count <= kit.resources.size());
		for (std::size_t slot = 0; slot < kit.building_count; ++slot) {
			ASSERT_TRUE(static_cast<std::size_t>(kit.buildings[slot].building) < BUILDING_DEFS.size());
			ASSERT_TRUE(kit.buildings[slot].count > 0);
		}
	}
	// 迁徙大部 starts with three unlocked T1 techs.
	const StarterKit& migration = starter_kit(StarterKitId::MigrationBrief);
	ASSERT_EQ(std::popcount(migration.starting_tech_mask), 3);
	// 火种流亡者 has the mobile firepit and no fixed buildings.
	ASSERT_TRUE(starter_kit(StarterKitId::ExilesFirepit).mobile_firepit);
	ASSERT_EQ(starter_kit(StarterKitId::ExilesFirepit).building_count, 0u);
}

TEST_CASE(data, fate_options_respect_category_cost_bands) {
	using namespace core::data;
	ASSERT_EQ(FATE_OPTION_DEFS.size(), 8u);
	std::size_t traits = 0;
	std::size_t relics = 0;
	std::size_t beasts = 0;
	for (const FateOptionDef& option : FATE_OPTION_DEFS) {
		ASSERT_FALSE(option.name.empty());
		switch (option.category) {
			case FatePurchase::ChiefTrait:
				++traits;
				ASSERT_TRUE(option.cost >= 20 && option.cost <= 35);
				ASSERT_FALSE(option.is_beast);
				break;
			case FatePurchase::AncestralRelic:
				++relics;
				ASSERT_TRUE(option.cost >= 15 && option.cost <= 30);
				ASSERT_FALSE(option.is_beast);
				break;
			case FatePurchase::CompanionBeast:
				++beasts;
				ASSERT_EQ(option.cost, 30);
				ASSERT_TRUE(option.is_beast);
				ASSERT_TRUE(static_cast<std::size_t>(option.beast) < SPECIES_DEFS.size());
				break;
			default:
				TEST_FAIL("unknown FatePurchase category");
		}
	}
	ASSERT_EQ(traits, 3u);
	ASSERT_EQ(relics, 3u);
	ASSERT_EQ(beasts, 2u);
	ASSERT_EQ(DEFAULT_FATE_POINTS, 100);
	ASSERT_EQ(RANDOM_DOMAIN_FATE_BONUS, 25);
}
