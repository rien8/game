// Data-table invariants that are cheaper to state at runtime than in the table
// headers themselves (gate G3). Compile-time reference integrity lives next to
// each table as `consteval validate_*()` + static_assert.

#include "data/difficulty_defs.h"
#include "data/item_defs.h"
#include "test_framework.h"

#include <cstddef>

TEST_CASE(data, difficulty_table_is_complete_and_monotonic) {
	ASSERT_EQ(core::data::DIFFICULTY_DEFS.size(), core::data::DIFFICULTY_COUNT);

	const auto& comfort = core::data::difficulty_def(core::data::Difficulty::Comfort);
	const auto& standard = core::data::difficulty_def(core::data::Difficulty::Standard);
	const auto& primordial = core::data::difficulty_def(core::data::Difficulty::Primordial);

	// Beast pressure must rise with difficulty, yields must fall.
	ASSERT_TRUE(comfort.beast_power_mul < standard.beast_power_mul);
	ASSERT_TRUE(standard.beast_power_mul < primordial.beast_power_mul);
	ASSERT_TRUE(comfort.yield_mul > standard.yield_mul);
	ASSERT_TRUE(standard.yield_mul > primordial.yield_mul);
	ASSERT_TRUE(comfort.raid_freq_mul < primordial.raid_freq_mul);

	// Only 洪荒 is permadeath (plan §0 Q13).
	ASSERT_FALSE(comfort.permadeath_tactics);
	ASSERT_FALSE(standard.permadeath_tribulation);
	ASSERT_TRUE(primordial.permadeath_tactics);
	ASSERT_TRUE(primordial.permadeath_tribulation);
}

TEST_CASE(data, item_loot_mapping_is_consistent) {
	using namespace core::data;
	for (std::size_t i = 0; i < static_cast<std::size_t>(LootKind::Count); ++i) {
		const Item mapped = item_for_loot(static_cast<LootKind>(i));
		ASSERT_EQ(static_cast<std::size_t>(mapped), i);
		ASSERT_TRUE(item_is_beast_material(mapped));
		ASSERT_EQ(static_cast<std::size_t>(item_def(mapped).kind), static_cast<std::size_t>(ItemKind::BeastMaterial));
	}
	ASSERT_FALSE(item_is_beast_material(Item::VermilionFruit));
}

TEST_CASE(data, item_stack_limits_are_sane) {
	using namespace core::data;
	for (const ItemDef& def : ITEM_DEFS) {
		// Treasure/trophy stack smaller than bulk materials; everything stackable
		// except nothing in the current catalog (0 means "no stacking").
		ASSERT_TRUE(def.stack_limit > 0);
		if (def.kind == ItemKind::Treasure || def.kind == ItemKind::Trophy) {
			ASSERT_TRUE(def.stack_limit <= 30);
		}
		ASSERT_TRUE(def.loot_weight <= 100);
	}
}
