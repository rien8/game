#include "rng.h"
#include "sandbox.h"
#include "sim_common.h"
#include "spatial_grid.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace core {

void WorldSim::step_humans_and_tribes() noexcept {
	detail::Rng rng{.state = m_rng_state};
	const uint32_t w = m_width;
	const uint32_t h = m_height;
	const uint32_t gw = (w + detail::GRID_CELL_SIZE - 1u) >> detail::GRID_CELL_SHIFT;
	const uint32_t gh = (h + detail::GRID_CELL_SIZE - 1u) >> detail::GRID_CELL_SHIFT;
	const detail::SpatialGridView human_grid{
		.grid_w = gw,
		.grid_h = gh,
		.head = m_human_grid_head,
		.next = m_human_grid_next,
	};
	const detail::SpatialGridView beast_grid{
		.grid_w = gw,
		.grid_h = gh,
		.head = m_beast_grid_head,
		.next = m_beast_grid_next,
	};

	uint32_t alive_human_count = 0;
	for (const Human& hm : m_humans) {
		if (hm.alive) {
			++alive_human_count;
		}
	}

	m_newborn_buffer.clear();

	const uint32_t adult_age = m_cfg.human_adult_years * TICKS_PER_YEAR;
	const uint32_t fertile_max_age = m_cfg.human_fertile_max_years * TICKS_PER_YEAR;

	for (size_t hi = 0; hi < m_humans.size(); ++hi) {
		Human& hm = m_humans[hi];
		if (!hm.alive) {
			continue;
		}

		// 1. 生理衰老与冷却
		++hm.age;
		if (hm.age >= hm.max_age) {
			hm.alive = false;
			continue;
		}
		if (hm.repro_cooldown > 0) {
			--hm.repro_cooldown;
		}
		if (hm.action_timer > 0) {
			--hm.action_timer;
		}

		Tribe& tribe = m_tribes[hm.tribe_id - 1u];
		const bool has_firecraft = (tribe.tech_mask & TechMask::FIRECRAFT) != 0u;
		const bool has_hunting = (tribe.tech_mask & TechMask::HUNTING) != 0u;
		const bool has_herbology = (tribe.tech_mask & TechMask::HERBOLOGY) != 0u;

		// 2. 饥饿与煞气侵蚀
		const float hunger_loss = has_firecraft ? (m_cfg.human_hunger_decay * 0.75f) : m_cfg.human_hunger_decay;
		hm.hunger = std::max(0.0f, hm.hunger - hunger_loss);
		if (hm.hunger <= 0.0f) {
			hm.hp -= 1.2f;
		}

		const int32_t cur_tx = std::clamp(static_cast<int32_t>(hm.x), 0, static_cast<int32_t>(w) - 1);
		const int32_t cur_ty = std::clamp(static_cast<int32_t>(hm.y), 0, static_cast<int32_t>(h) - 1);
		Tile& cur_tile = m_tiles[detail::tile_index(cur_tx, cur_ty, w)];

		if (cur_tile.blight > m_cfg.human_blight_damage_threshold) {
			float resist = 1.0f;
			if ((hm.traits & TraitMask::BLIGHT_RESIST) != 0u) {
				resist *= 0.35f;
			}
			if (has_herbology) {
				resist *= 0.45f;
			}
			hm.hp -= 0.018f * (cur_tile.blight - m_cfg.human_blight_damage_threshold) * resist;
		} else if (hm.hunger >= 55.0f && hm.hp < hm.max_hp) {
			hm.hp = std::min(hm.max_hp, hm.hp + (has_herbology ? 0.35f : 0.15f));
		}

		if (hm.hp <= 0.0f) {
			hm.alive = false;
			continue;
		}

		// 3. 周边感知（凶兽与猎物：非交战/逃跑态每 3 Tick 扫描一次以降低热路径开销）
		const bool is_adult = hm.age >= adult_age;
		int32_t nearest_pred_idx = -1;
		float nearest_pred_d2 = 9.0f * 9.0f;
		int32_t nearest_herb_idx = -1;
		float nearest_herb_d2 = 7.0f * 7.0f;

		const bool scan_beasts = (hm.state == HumanState::Combat || hm.state == HumanState::Flee)
			|| ((m_tick_count + hm.id) % 6u) == 0u;
		if (scan_beasts) {
			beast_grid.query_radius(hm.x, hm.y, 9.0f, [&](uint32_t b_idx) noexcept {
				const Beast& b = m_beasts[b_idx];
				if (!b.alive) {
					return true;
				}
				const float d2 = detail::dist_sq(hm.x, hm.y, b.x, b.y);
				if (b.species == BeastSpecies::Predator) {
					if (d2 < nearest_pred_d2) {
						nearest_pred_d2 = d2;
						nearest_pred_idx = static_cast<int32_t>(b_idx);
					}
				} else if (d2 < nearest_herb_d2) {
					nearest_herb_d2 = d2;
					nearest_herb_idx = static_cast<int32_t>(b_idx);
				}
				return true;
			});
		}

		// 4. 状态机决策
		const float camp_d2 = detail::dist_sq(hm.x, hm.y, tribe.camp_x, tribe.camp_y);
		bool want_combat = false;
		int32_t combat_beast_idx = -1;

		if (is_adult && hm.hp >= 35.0f && hm.hunger >= 25.0f) {
			if (nearest_pred_idx >= 0) {
				if (has_hunting) {
					want_combat = true;
					combat_beast_idx = nearest_pred_idx;
				} else if (camp_d2 <= 8.0f * 8.0f) {
					uint32_t nearby_adults = 0;
					human_grid.query_radius(hm.x, hm.y, 6.0f, [&](uint32_t o_idx) noexcept {
						const Human& oh = m_humans[o_idx];
						if (oh.alive && oh.age >= adult_age && oh.hp >= 35.0f) {
							++nearby_adults;
						}
						return nearby_adults < 4u;
					});
					if (nearby_adults >= 4u) {
						want_combat = true;
						combat_beast_idx = nearest_pred_idx;
					}
				}
			} else if (has_hunting && hm.hunger < 62.0f && nearest_herb_idx >= 0) {
				want_combat = true;
				combat_beast_idx = nearest_herb_idx;
			}
		}

		const float totem_spd = (tribe.totem == TotemType::Thunder) ? 1.12f : 1.0f;
		const float move_spd = m_cfg.human_base_speed * totem_spd;

		if (nearest_pred_idx >= 0 && nearest_pred_d2 <= 6.5f * 6.5f && !want_combat) {
			hm.state = HumanState::Flee;
			const Beast& pred = m_beasts[static_cast<size_t>(nearest_pred_idx)];
			const float away_x = hm.x - pred.x;
			const float away_y = hm.y - pred.y;
			const float home_x = tribe.camp_x - hm.x;
			const float home_y = tribe.camp_y - hm.y;
			detail::move_with_sliding(hm.x, hm.y, hm.facing, away_x * 1.5f + home_x * 0.4f, away_y * 1.5f + home_y * 0.4f, move_spd * 1.25f, w, h, m_tiles);
		} else if (want_combat && combat_beast_idx >= 0) {
			hm.state = HumanState::Combat;
			Beast& target = m_beasts[static_cast<size_t>(combat_beast_idx)];
			hm.target_entity_id = target.id;
			const float d2 = detail::dist_sq(hm.x, hm.y, target.x, target.y);
			if (d2 > 1.35f * 1.35f) {
				detail::move_with_sliding(hm.x, hm.y, hm.facing, target.x - hm.x, target.y - hm.y, move_spd * 1.15f, w, h, m_tiles);
			} else {
				hm.facing = detail::facing_from_delta(target.x - hm.x, target.y - hm.y, hm.facing);
				if (hm.action_timer == 0) {
					hm.action_timer = 14;
					float dmg = 4.5f;
					if ((hm.traits & TraitMask::DIVINE_MIGHT) != 0u) {
						dmg *= 1.6f;
					}
					if (tribe.totem == TotemType::BeastSlayer) {
						dmg *= 1.25f;
					}
					if ((hm.traits & TraitMask::FIRE_MASTERY) != 0u) {
						dmg += 4.0f;
					}
					if (has_firecraft) {
						dmg += 2.5f;
					}
					if (target.is_ancient_yao) {
						dmg *= 0.55f; // 老妖铜皮铁骨减伤
					}
					target.hp -= dmg;

					// 火焰震慑普通凶兽
					if (!target.is_ancient_yao && target.species == BeastSpecies::Predator
						&& ((hm.traits & TraitMask::FIRE_MASTERY) != 0u || has_firecraft)
						&& target.hp > 0.0f && target.hp < target.max_hp * 0.35f) {
						target.state = BeastState::Flee;
					}

					if (target.hp <= 0.0f) {
						target.alive = false;
						// 猎物分食与战功结算
						human_grid.query_radius(target.x, target.y, 6.0f, [&](uint32_t ally_idx) noexcept {
							Human& ally = m_humans[ally_idx];
							if (ally.alive) {
								ally.hunger = std::min(100.0f, ally.hunger + 45.0f);
							}
							return true;
						});
						++tribe.beast_kills;
						if (tribe.beast_kills >= 3u && (tribe.tech_mask & TechMask::HUNTING) == 0u) {
							tribe.tech_mask |= TechMask::HUNTING;
							push_event(EventType::TechAwakened, tribe.id, 0, TechMask::HUNTING, 0, hm.x, hm.y);
						}
						if (target.is_ancient_yao) {
							++m_ancient_yao_slain_count;
							tribe.faith += 80.0f;
							if ((tribe.tech_mask & TechMask::HUNTING) == 0u) {
								tribe.tech_mask |= TechMask::HUNTING;
								push_event(EventType::TechAwakened, tribe.id, 0, TechMask::HUNTING, 0, target.x, target.y);
							}
							tribe.totem = TotemType::BeastSlayer;
							push_event(EventType::AncientYaoSlain, tribe.id, target.id, target.yao_prefix_id, target.species_name_id, target.x, target.y);
						}
					}
				}
			}
		} else if (hm.hunger < 65.0f || (hm.state == HumanState::Forage && hm.hunger < 88.0f)) {
			hm.state = HumanState::Forage;
			if (cur_tile.food >= 6.0f) {
				const float eaten = std::min(4.0f, cur_tile.food);
				cur_tile.food -= eaten;
				hm.hunger = std::min(100.0f, hm.hunger + eaten * (has_firecraft ? 6.2f : 4.8f));
			} else {
				// 每 10 Tick 重搜一次周边最佳食物格（无 sqrt 整数距离）
				const bool need_search = ((m_tick_count + hm.id) % 10u) == 0u
					|| detail::dist_sq(hm.x, hm.y, hm.target_x, hm.target_y) < 1.0f;
				if (need_search) {
					float best_score = -1e9f;
					int32_t best_x = cur_tx;
					int32_t best_y = cur_ty;
					constexpr int32_t R = 9;
					for (int32_t dy = -R; dy <= R; dy += 3) {
						for (int32_t dx = -R; dx <= R; dx += 3) {
							const int32_t nx = cur_tx + dx;
							const int32_t ny = cur_ty + dy;
							if (!detail::in_bounds(nx, ny, w, h)) {
								continue;
							}
							const Tile& nt = m_tiles[detail::tile_index(nx, ny, w)];
							if (nt.terrain == Terrain::Water) {
								continue;
							}
							const float manhattan = static_cast<float>(std::abs(dx) + std::abs(dy));
							const float score = nt.food - 0.5f * nt.blight - 0.6f * manhattan;
							if (score > best_score) {
								best_score = score;
								best_x = nx;
								best_y = ny;
							}
						}
					}
					if (best_x == cur_tx && best_y == cur_ty) {
						hm.target_x = std::clamp(hm.x + rng.range_f32(-14.0f, 14.0f), 1.0f, static_cast<float>(w) - 2.0f);
						hm.target_y = std::clamp(hm.y + rng.range_f32(-14.0f, 14.0f), 1.0f, static_cast<float>(h) - 2.0f);
					} else {
						hm.target_x = static_cast<float>(best_x) + 0.5f;
						hm.target_y = static_cast<float>(best_y) + 0.5f;
					}
				}
				detail::move_with_sliding(hm.x, hm.y, hm.facing, hm.target_x - hm.x, hm.target_y - hm.y, move_spd, w, h, m_tiles);
			}
		} else if (is_adult && hm.hunger >= 68.0f && hm.hp >= 70.0f && camp_d2 <= 5.0f * 5.0f
			&& (hm.state == HumanState::Worship || rng.chance(0.03f))) {
			if (hm.state != HumanState::Worship) {
				hm.state = HumanState::Worship;
				hm.action_timer = 60;
			}
			// 绕图腾缓慢环行并产出香火
			const float angle = static_cast<float>(m_tick_count + hm.id * 17u) * 0.08f;
			const float wx = tribe.camp_x + std::cos(angle) * 2.2f;
			const float wy = tribe.camp_y + std::sin(angle) * 2.2f;
			detail::move_with_sliding(hm.x, hm.y, hm.facing, wx - hm.x, wy - hm.y, move_spd * 0.65f, w, h, m_tiles);
			const float spring_mult = (tribe.totem == TotemType::SpiritSpring) ? 1.3f : 1.0f;
			tribe.faith += 0.0035f * spring_mult;
			if (!has_firecraft && (hm.traits & TraitMask::FIRE_MASTERY) != 0u && rng.chance(0.0004f)) {
				tribe.tech_mask |= TechMask::FIRECRAFT;
				push_event(EventType::TechAwakened, tribe.id, 0, TechMask::FIRECRAFT, 0, tribe.camp_x, tribe.camp_y);
			}
			if (hm.action_timer == 0) {
				hm.state = HumanState::Wander;
			}
		} else {
			hm.state = HumanState::Wander;
			if (detail::dist_sq(hm.x, hm.y, hm.target_x, hm.target_y) < 1.2f || rng.chance(0.04f)) {
				const float wander_r = (is_adult && hm.hunger >= 65.0f && hm.repro_cooldown == 0) ? 3.5f : 11.0f;
				hm.target_x = std::clamp(tribe.camp_x + rng.range_f32(-wander_r, wander_r), 1.0f, static_cast<float>(w) - 2.0f);
				hm.target_y = std::clamp(tribe.camp_y + rng.range_f32(-wander_r, wander_r), 1.0f, static_cast<float>(h) - 2.0f);
			}
			detail::move_with_sliding(hm.x, hm.y, hm.facing, hm.target_x - hm.x, hm.target_y - hm.y, move_spd * 0.75f, w, h, m_tiles);
		}

		// 基础香火产出
		if (is_adult) {
			tribe.faith += 0.00035f * ((tribe.totem == TotemType::SpiritSpring) ? 1.3f : 1.0f);
		}

		// 5. 严格男女异性婚配繁衍（每 10 Tick 检查一次）
		if (hm.sex == Sex::Female && ((m_tick_count + hm.id) % 10u) == 0u
			&& hm.age >= adult_age && hm.age <= fertile_max_age
			&& hm.hunger >= 65.0f && hm.hp >= 50.0f && hm.repro_cooldown == 0
			&& (alive_human_count + m_newborn_buffer.size()) < m_cfg.max_humans) {

			int32_t mate_idx = -1;
			human_grid.query_radius(hm.x, hm.y, 3.0f, [&](uint32_t o_idx) noexcept {
				if (o_idx == hi) {
					return true;
				}
				const Human& oh = m_humans[o_idx];
				if (!oh.alive || oh.sex != Sex::Male || oh.repro_cooldown > 0) {
					return true;
				}
				if (oh.age < adult_age || oh.age > fertile_max_age || oh.hunger < 65.0f || oh.hp < 50.0f) {
					return true;
				}
				const float max_d2 = (oh.tribe_id == hm.tribe_id) ? (2.8f * 2.8f) : (3.0f * 3.0f);
				if (detail::dist_sq(hm.x, hm.y, oh.x, oh.y) <= max_d2) {
					mate_idx = static_cast<int32_t>(o_idx);
					return false;
				}
				return true;
			});

			if (mate_idx >= 0) {
				Human& father = m_humans[static_cast<size_t>(mate_idx)];
				const uint16_t cd = static_cast<uint16_t>(m_cfg.human_repro_cooldown_years * TICKS_PER_YEAR);
				hm.repro_cooldown = cd;
				father.repro_cooldown = cd;
				hm.hunger = std::max(10.0f, hm.hunger - 18.0f);
				father.hunger = std::max(10.0f, father.hunger - 18.0f);

				// 小样本防绝嗣性别偏置
				float male_prob = 0.5f;
				if (tribe.male_count < 3u && tribe.female_count >= 3u) {
					male_prob = 0.75f;
				} else if (tribe.female_count < 3u && tribe.male_count >= 3u) {
					male_prob = 0.25f;
				}
				const Sex child_sex = rng.chance(male_prob) ? Sex::Male : Sex::Female;

				// 血脉遗传与环境定向变异
				uint32_t child_traits = TraitMask::NONE;
				float mut_mult = 1.0f;
				if (tribe.blessed_births_left > 0) {
					mut_mult = 4.0f;
					--tribe.blessed_births_left;
				}

				const auto inherit_or_mutate = [&](uint32_t mask, float env_mut_prob) noexcept {
					const bool f_has = (father.traits & mask) != 0u;
					const bool m_has = (hm.traits & mask) != 0u;
					if (f_has && m_has) {
						if (rng.chance(0.85f)) {
							child_traits |= mask;
						}
					} else if (f_has || m_has) {
						if (rng.chance(0.45f)) {
							child_traits |= mask;
						}
					} else if (rng.chance(std::min(0.65f, env_mut_prob * mut_mult))) {
						child_traits |= mask;
					}
				};

				const float blight_mut = (cur_tile.blight >= 28.0f) ? 0.12f : 0.01f;
				const float might_mut = (nearest_pred_idx >= 0) ? 0.08f : 0.015f;
				const float long_mut = (cur_tile.qi >= 75.0f) ? 0.10f : 0.01f;
				const float fire_mut = (tribe.totem == TotemType::Thunder || has_firecraft) ? 0.08f : 0.01f;

				inherit_or_mutate(TraitMask::BLIGHT_RESIST, blight_mut);
				inherit_or_mutate(TraitMask::DIVINE_MIGHT, might_mut);
				inherit_or_mutate(TraitMask::LONGEVITY, long_mut);
				inherit_or_mutate(TraitMask::FIRE_MASTERY, fire_mut);

				if (cur_tile.blight >= 25.0f) {
					++tribe.blight_survivor_births;
					if (tribe.blight_survivor_births >= 5u && (tribe.tech_mask & TechMask::HERBOLOGY) == 0u) {
						tribe.tech_mask |= TechMask::HERBOLOGY;
						push_event(EventType::TechAwakened, tribe.id, 0, TechMask::HERBOLOGY, 0, hm.x, hm.y);
					}
				}

				const uint16_t child_gen = static_cast<uint16_t>(std::max(father.generation, hm.generation) + 1u);
				if (child_gen >= tribe.highest_gen_logged + 5u) {
					tribe.highest_gen_logged = child_gen;
					push_event(EventType::GenMilestone, tribe.id, 0, child_gen, 0, tribe.camp_x, tribe.camp_y);
				}

				const float child_max_hp = (child_traits & TraitMask::DIVINE_MIGHT) != 0u ? 145.0f : 100.0f;
				const uint32_t child_max_age = ((child_traits & TraitMask::LONGEVITY) != 0u)
					? rng.range_u32(82, 105) * TICKS_PER_YEAR
					: rng.range_u32(m_cfg.human_min_lifespan_years, m_cfg.human_max_lifespan_years) * TICKS_PER_YEAR;

				m_newborn_buffer.push_back(Human{
					.id = m_next_human_id++,
					.tribe_id = hm.tribe_id,
					.x = hm.x,
					.y = hm.y,
					.prev_x = hm.x,
					.prev_y = hm.y,
					.target_x = hm.x,
					.target_y = hm.y,
					.hp = child_max_hp,
					.max_hp = child_max_hp,
					.hunger = 82.0f,
					.age = 0,
					.max_age = child_max_age,
					.repro_cooldown = 0,
					.generation = child_gen,
					.given_name_id = static_cast<uint16_t>(rng.next_u32() % 32u),
					.traits = child_traits,
					.sex = child_sex,
					.state = HumanState::Wander,
					.facing = hm.facing,
					.alive = true,
				});
			}
		}
	}

	// 将本帧新生儿追加到主容器
	for (const Human& baby : m_newborn_buffer) {
		m_humans.push_back(baby);
	}

	// 6. 统计各部族人口、分家开拓与孤寡并族（每 60 Tick 执行一次）
	if ((m_tick_count % 60u) == 0u) {
		for (Tribe& tr : m_tribes) {
			tr.member_count = 0;
			tr.male_count = 0;
			tr.female_count = 0;
		}
		for (const Human& hm : m_humans) {
			if (!hm.alive) {
				continue;
			}
			Tribe& tr = m_tribes[hm.tribe_id - 1u];
			++tr.member_count;
			if (hm.sex == Sex::Male) {
				++tr.male_count;
			} else {
				++tr.female_count;
			}
		}

		uint32_t alive_tribe_count = 0;
		for (const Tribe& tr : m_tribes) {
			if (tr.alive) {
				++alive_tribe_count;
			}
		}

		const size_t initial_tribe_vec_size = m_tribes.size();
		for (size_t ti = 0; ti < initial_tribe_vec_size; ++ti) {
			Tribe& tr = m_tribes[ti];
			if (!tr.alive) {
				continue;
			}

			if (tr.member_count == 0u) {
				tr.alive = false;
				--alive_tribe_count;
				push_event(EventType::TribeExtinct, tr.id, 0, 0, 0, tr.camp_x, tr.camp_y);
				continue;
			}

			// 孤寡并族检查
			if (tr.member_count <= 3u || tr.male_count == 0u || tr.female_count == 0u) {
				tr.lonely_ticks = static_cast<uint16_t>(std::min<uint32_t>(60000u, tr.lonely_ticks + 60u));
				if (tr.lonely_ticks >= 2u * TICKS_PER_YEAR) {
					int32_t best_target_idx = -1;
					uint16_t best_pop = 0;
					for (size_t oi = 0; oi < initial_tribe_vec_size; ++oi) {
						if (oi == ti || !m_tribes[oi].alive || m_tribes[oi].member_count < 4u) {
							continue;
						}
						if (detail::dist_sq(tr.camp_x, tr.camp_y, m_tribes[oi].camp_x, m_tribes[oi].camp_y) <= 42.0f * 42.0f) {
							if (m_tribes[oi].member_count > best_pop) {
								best_pop = m_tribes[oi].member_count;
								best_target_idx = static_cast<int32_t>(oi);
							}
						}
					}
					if (best_target_idx >= 0) {
						Tribe& dst = m_tribes[static_cast<size_t>(best_target_idx)];
						for (Human& hm : m_humans) {
							if (hm.alive && hm.tribe_id == tr.id) {
								hm.tribe_id = dst.id;
								hm.target_x = dst.camp_x;
								hm.target_y = dst.camp_y;
							}
						}
						dst.member_count = static_cast<uint16_t>(dst.member_count + tr.member_count);
						dst.male_count = static_cast<uint16_t>(dst.male_count + tr.male_count);
						dst.female_count = static_cast<uint16_t>(dst.female_count + tr.female_count);
						tr.member_count = 0;
						tr.alive = false;
						--alive_tribe_count;
						push_event(EventType::TribeMerged, tr.id, dst.id, 0, 0, dst.camp_x, dst.camp_y);
						continue;
					}
				}
			} else {
				tr.lonely_ticks = 0;
			}

			// 人口繁盛分家建族
			if (tr.member_count >= m_cfg.tribe_split_population && alive_tribe_count < 16u) {
				std::vector<size_t> male_pioneers;
				std::vector<size_t> female_pioneers;
				for (size_t hi = 0; hi < m_humans.size(); ++hi) {
					const Human& hm = m_humans[hi];
					if (!hm.alive || hm.tribe_id != tr.id || hm.age < adult_age || hm.age > fertile_max_age || hm.hp < 60.0f) {
						continue;
					}
					if (hm.sex == Sex::Male && male_pioneers.size() < 6u) {
						male_pioneers.push_back(hi);
					} else if (hm.sex == Sex::Female && female_pioneers.size() < 6u) {
						female_pioneers.push_back(hi);
					}
					if (male_pioneers.size() == 6u && female_pioneers.size() == 6u) {
						break;
					}
				}

				if (male_pioneers.size() == 6u && female_pioneers.size() == 6u) {
					float best_score = -1e9f;
					float new_cx = -1.0f;
					float new_cy = -1.0f;
					for (uint32_t attempt = 0; attempt < 80; ++attempt) {
						const uint32_t tx = rng.range_u32(8, w - 9);
						const uint32_t ty = rng.range_u32(8, h - 9);
						const size_t idx = static_cast<size_t>(ty) * w + tx;
						if (m_main_land_mask[idx] == 0) {
							continue;
						}
						const float fx = static_cast<float>(tx) + 0.5f;
						const float fy = static_cast<float>(ty) + 0.5f;
						bool valid = true;
						for (const Tribe& other : m_tribes) {
							if (other.alive && detail::dist_sq(fx, fy, other.camp_x, other.camp_y) < 22.0f * 22.0f) {
								valid = false;
								break;
							}
						}
						if (!valid) {
							continue;
						}
						const Tile& t = m_tiles[idx];
						const float score = t.food + t.qi * 0.5f - t.blight * 2.0f;
						if (score > best_score) {
							best_score = score;
							new_cx = fx;
							new_cy = fy;
						}
					}

					if (new_cx > 0.0f) {
						const uint32_t new_id = m_next_tribe_id++;
						Tribe new_tribe{
							.id = new_id,
							.surname_id = static_cast<uint16_t>((new_id - 1u + static_cast<uint32_t>(m_seed % 32)) % 32u),
							.color_id = static_cast<uint16_t>((new_id - 1u) % 16u),
							.camp_x = new_cx,
							.camp_y = new_cy,
							.tech_mask = tr.tech_mask,
							.totem = tr.totem,
							.highest_gen_logged = tr.highest_gen_logged,
							.member_count = 12,
							.male_count = 6,
							.female_count = 6,
							.alive = true,
						};
						for (size_t idx : male_pioneers) {
							m_humans[idx].tribe_id = new_id;
							m_humans[idx].target_x = new_cx;
							m_humans[idx].target_y = new_cy;
						}
						for (size_t idx : female_pioneers) {
							m_humans[idx].tribe_id = new_id;
							m_humans[idx].target_x = new_cx;
							m_humans[idx].target_y = new_cy;
						}
						tr.member_count = static_cast<uint16_t>(tr.member_count - 12u);
						m_tribes.push_back(new_tribe);
						++alive_tribe_count;
						push_event(EventType::TribeFounded, new_id, tr.id, 1, 0, new_cx, new_cy);
					}
				}
			}
		}
	}
}

} // namespace core
