// data/domain_defs.h — spawn-guarantee templates and fauna tables (plan §2.1).

#include "data/domain_defs.h"
#include "test_framework.h"

#include <cstdint>

TEST_CASE(domain, five_domains_with_unique_difficulty_stars) {
	using namespace core::data;
	ASSERT_EQ(DOMAIN_DEFS.size(), DOMAIN_COUNT);
	ASSERT_EQ(DOMAIN_COUNT, 5u);

	for (std::size_t i = 0; i < DOMAIN_COUNT; ++i) {
		const DomainDef& domain = domain_def(static_cast<Domain>(i));
		ASSERT_EQ(static_cast<std::size_t>(domain.id), i);
		ASSERT_TRUE(domain.stars >= 1 && domain.stars <= 5);
		for (std::size_t j = i + 1; j < DOMAIN_COUNT; ++j) {
			ASSERT_NE(domain.stars, domain_def(static_cast<Domain>(j)).stars);
		}
	}
}

TEST_CASE(domain, qi_and_blight_match_design_values) {
	using namespace core::data;
	ASSERT_EQ(domain_def(Domain::FertilePlains).base_qi, 50);
	ASSERT_EQ(domain_def(Domain::FertilePlains).base_blight, 5);
	ASSERT_EQ(domain_def(Domain::VerdantForest).base_qi, 65);
	ASSERT_EQ(domain_def(Domain::GreatMarsh).base_qi, 60);
	ASSERT_EQ(domain_def(Domain::GreatMarsh).base_blight, 25);
	ASSERT_EQ(domain_def(Domain::SpiritVein).base_qi, 90);
	ASSERT_EQ(domain_def(Domain::BlightWaste).base_qi, 15);
	ASSERT_EQ(domain_def(Domain::BlightWaste).base_blight, 55);

	// Ordering sanity: 灵脉最高灵气、瘴渊最低；瘴渊煞气最高。
	ASSERT_TRUE(domain_def(Domain::SpiritVein).base_qi > domain_def(Domain::GreatMarsh).base_qi);
	ASSERT_TRUE(domain_def(Domain::BlightWaste).base_qi < domain_def(Domain::FertilePlains).base_qi);
	ASSERT_TRUE(domain_def(Domain::BlightWaste).base_blight > domain_def(Domain::GreatMarsh).base_blight);
}

TEST_CASE(domain, innate_bloodlines_are_unique_and_not_none) {
	using namespace core::data;
	for (std::size_t i = 0; i < DOMAIN_COUNT; ++i) {
		const Bloodline bloodline = domain_def(static_cast<Domain>(i)).innate_bloodline;
		ASSERT_TRUE(bloodline != Bloodline::None);
		for (std::size_t j = i + 1; j < DOMAIN_COUNT; ++j) {
			ASSERT_TRUE(bloodline != domain_def(static_cast<Domain>(j)).innate_bloodline);
		}
	}
}

TEST_CASE(domain, spawn_templates_encode_hard_requirements) {
	using namespace core::data;

	const SpawnTemplate& plains = spawn_template(SpawnTemplateId::PlainsRiver);
	ASSERT_EQ(plains.river_within, 3);
	ASSERT_EQ(plains.fertile_tiles_within, 4);
	ASSERT_EQ(plains.no_yao_radius, 8);

	const SpawnTemplate& forest = spawn_template(SpawnTemplateId::ForestValley);
	ASSERT_TRUE(forest.needs_valley);
	ASSERT_EQ(forest.valley_exit_min, 1);
	ASSERT_EQ(forest.valley_exit_max, 2);
	ASSERT_TRUE(forest.spring_within > 0);
	ASSERT_TRUE(forest.ore_within > 0);

	const SpawnTemplate& marsh = spawn_template(SpawnTemplateId::MarshIsland);
	ASSERT_TRUE(marsh.needs_island);
	ASSERT_TRUE(marsh.fish_reed_tiles > 0);

	const SpawnTemplate& vein = spawn_template(SpawnTemplateId::VeinSanctuary);
	ASSERT_EQ(vein.sanctuary_radius, 2);
	ASSERT_TRUE(vein.sanctuary_herbs_per_day >= 1);

	const SpawnTemplate& blight = spawn_template(SpawnTemplateId::BlightRelics);
	ASSERT_EQ(blight.relic_sites_within, 3);
	ASSERT_EQ(blight.relic_radius, 5);
	ASSERT_TRUE(blight.hot_spring_within > 0);
}

TEST_CASE(domain, fauna_slots_are_compact_with_zero_padding) {
	using namespace core::data;
	for (std::size_t i = 0; i < DOMAIN_COUNT; ++i) {
		const DomainDef& domain = domain_def(static_cast<Domain>(i));
		ASSERT_TRUE(domain.fauna_count > 0);
		ASSERT_TRUE(domain.fauna_count <= DOMAIN_FAUNA_SLOTS);
		for (std::size_t slot = 0; slot < DOMAIN_FAUNA_SLOTS; ++slot) {
			if (slot < domain.fauna_count) {
				ASSERT_TRUE(domain.fauna[slot].weight > 0);
			} else {
				ASSERT_EQ(domain.fauna[slot].weight, 0);
			}
		}
		// No duplicate species inside one domain.
		for (std::size_t a = 0; a < domain.fauna_count; ++a) {
			for (std::size_t b = a + 1; b < domain.fauna_count; ++b) {
				ASSERT_TRUE(domain.fauna[a].species != domain.fauna[b].species);
			}
		}
	}
}
