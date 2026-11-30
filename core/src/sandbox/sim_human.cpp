#include "rng.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"
#include "spatial_grid.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ranges>
#include <vector>

namespace core {

namespace {

[[nodiscard]] constexpr HumanState state_for_action(ActionType action) noexcept {
	switch (action) {
		case ActionType::Wander: return HumanState::Wander;
		case ActionType::Forage: return HumanState::Forage;
		case ActionType::Flee: return HumanState::Flee;
		case ActionType::Reproduce: return HumanState::Reproduce;
		case ActionType::Ritual: return HumanState::Worship;
		case ActionType::Combat: return HumanState::Combat;
	}
	return HumanState::Wander;
}

[[nodiscard]] int32_t find_best_forage_tile(
	std::span<const core::map::MapTile> tiles,
	std::span<const float> res_herb,
	std::span<const float> res_meat,
	bool allow_meat,
	int32_t cur_tx,
	int32_t cur_ty,
	uint32_t w,
	uint32_t h,
	int32_t blacklisted_tile,
	int16_t& out_tx,
	int16_t& out_ty,
	uint8_t& out_food_kind
) noexcept {
	constexpr float MIN_RESERVABLE_FOOD = 10.0f;

	// 快速路径：优先检查当前脚下格子（零邻域扫描开销）
	if (detail::in_bounds(cur_tx, cur_ty, w, h)) {
		const size_t cur_idx = detail::tile_index(cur_tx, cur_ty, w);
		if (static_cast<int32_t>(cur_idx) != blacklisted_tile) {
			const core::map::MapTile& ct = tiles[cur_idx];
			if (ct.biome != core::map::Biome::Water && ct.blight < 40.0f) {
				const float avail_herb = ct.herb_food - res_herb[cur_idx];
				const float avail_meat = allow_meat ? (ct.meat_food - res_meat[cur_idx]) : 0.0f;
				if (avail_meat >= MIN_RESERVABLE_FOOD && avail_meat * 1.35f >= avail_herb) {
					out_tx = static_cast<int16_t>(cur_tx);
					out_ty = static_cast<int16_t>(cur_ty);
					out_food_kind = 2u;
					return 0;
				}
				if (avail_herb >= MIN_RESERVABLE_FOOD) {
					out_tx = static_cast<int16_t>(cur_tx);
					out_ty = static_cast<int16_t>(cur_ty);
					out_food_kind = 1u;
					return 0;
				}
			}
		}
	}

	constexpr int32_t SCAN_R = 8;
	float best_score = -1e9f;
	int32_t best_tx = -1;
	int32_t best_ty = -1;
	int32_t best_manhattan = 0;
	uint8_t best_kind = 0u;

	for (int32_t dy = -SCAN_R; dy <= SCAN_R; dy += 2) {
		for (int32_t dx = -SCAN_R; dx <= SCAN_R; dx += 2) {
			const int32_t nx = cur_tx + dx;
			const int32_t ny = cur_ty + dy;
			if (!detail::in_bounds(nx, ny, w, h)) {
				continue;
			}
			const size_t tile_idx = detail::tile_index(nx, ny, w);
			if (static_cast<int32_t>(tile_idx) == blacklisted_tile) {
				continue;
			}
			const core::map::MapTile& nt = tiles[tile_idx];
			if (nt.biome == core::map::Biome::Water) {
				continue;
			}
			const int32_t manhattan = std::abs(dx) + std::abs(dy);
			const float penalty = 0.5f * nt.blight + 0.6f * static_cast<float>(manhattan);

			const float avail_herb = nt.herb_food - res_herb[tile_idx];
			if (avail_herb >= MIN_RESERVABLE_FOOD) {
				const float score = avail_herb - penalty;
				if (score > best_score) {
					best_score = score;
					best_tx = nx;
					best_ty = ny;
					best_manhattan = manhattan;
					best_kind = 1u;
				}
			}
			if (allow_meat) {
				const float avail_meat = nt.meat_food - res_meat[tile_idx];
				if (avail_meat >= MIN_RESERVABLE_FOOD) {
					const float score = avail_meat * 1.35f - penalty;
					if (score > best_score) {
						best_score = score;
						best_tx = nx;
						best_ty = ny;
						best_manhattan = manhattan;
						best_kind = 2u;
					}
				}
			}
		}
	}

	if (best_tx < 0) {
		out_tx = -1;
		out_ty = -1;
		out_food_kind = 0u;
		return 0;
	}
	out_tx = static_cast<int16_t>(best_tx);
	out_ty = static_cast<int16_t>(best_ty);
	out_food_kind = best_kind;
	return best_manhattan;
}

} // namespace

void WorldSim::step_humans_and_tribes() noexcept {
	detail::Rng rng{.state = m_rng_state};
	const uint32_t w = m_width;
	const uint32_t h = m_height;
	const auto tiles = m_map.tiles();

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

	auto alive_humans = m_humans
		| std::views::enumerate
		| std::views::filter([](const auto& pair) noexcept {
			return std::get<1>(pair).alive;
		});

	for (auto&& [hi_signed, hm] : alive_humans) {
		const size_t hi = static_cast<size_t>(hi_signed);

		// 1. 生理衰老、冷却与防线计时器
		++hm.age;
		if (hm.age >= hm.max_age) {
			kill_human(hm);
			continue;
		}
		if (hm.repro_cooldown > 0) {
			--hm.repro_cooldown;
		}
		if (hm.action_timer > 0) {
			--hm.action_timer;
		}
		if (hm.miracle_witness_ticks > 0) {
			--hm.miracle_witness_ticks;
		}
		if (hm.intent.blacklist_ticks > 0) {
			--hm.intent.blacklist_ticks;
			if (hm.intent.blacklist_ticks == 0) {
				hm.intent.last_failed_tile = -1;
			}
		}
		if (hm.intent.commit_ticks > 0) {
			--hm.intent.commit_ticks;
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
		const core::map::MapTile& cur_tile = tiles[detail::tile_index(cur_tx, cur_ty, w)];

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
			kill_human(hm);
			continue;
		}

		// 3. 周边感知与辅助 lambda
		const bool is_adult = hm.age >= adult_age;
		const float camp_d2 = detail::dist_sq(hm.x, hm.y, tribe.camp_x, tribe.camp_y);
		const float totem_spd = (tribe.totem == TotemType::Thunder) ? 1.12f : 1.0f;
		const float move_spd = m_cfg.human_base_speed * totem_spd;

		const auto assign_wander_intent = [&](bool random_far) noexcept {
			const float wander_r = random_far ? 12.0f : ((is_adult && hm.hunger >= 65.0f && hm.repro_cooldown == 0) ? 4.0f : 10.0f);
			const int32_t failed_idx = (hm.intent.blacklist_ticks > 0) ? hm.intent.last_failed_tile : -1;
			float wx = tribe.camp_x;
			float wy = tribe.camp_y;
			for (uint32_t attempt = 0; attempt < 8u; ++attempt) {
				const float cx = std::clamp(tribe.camp_x + rng.range_f32(-wander_r, wander_r), 1.0f, static_cast<float>(w) - 2.0f);
				const float cy = std::clamp(tribe.camp_y + rng.range_f32(-wander_r, wander_r), 1.0f, static_cast<float>(h) - 2.0f);
				const int32_t tx = static_cast<int32_t>(cx);
				const int32_t ty = static_cast<int32_t>(cy);
				if (tiles[detail::tile_index(tx, ty, w)].biome == core::map::Biome::Water) {
					continue;
				}
				if (static_cast<int32_t>(detail::tile_index(tx, ty, w)) == failed_idx) {
					continue;
				}
				wx = cx;
				wy = cy;
				break;
			}
			hm.intent.type = ActionType::Wander;
			hm.intent.target_tx = static_cast<int16_t>(wx);
			hm.intent.target_ty = static_cast<int16_t>(wy);
			hm.target_x = wx;
			hm.target_y = wy;
			hm.target_entity_id = 0;
			hm.intent.commit_ticks = 8;
			hm.intent.timeout_ticks = 30;
			hm.state = HumanState::Wander;
		};

		const auto mark_target_failed = [&]() noexcept {
			if (hm.intent.target_tx >= 0 && hm.intent.target_ty >= 0
				&& hm.intent.target_tx < static_cast<int16_t>(w)
				&& hm.intent.target_ty < static_cast<int16_t>(h)) {
				hm.intent.last_failed_tile = static_cast<int32_t>(detail::tile_index(hm.intent.target_tx, hm.intent.target_ty, w));
				hm.intent.blacklist_ticks = 20;
			}
		};

		// 周边凶兽/猎物扫描：处于危险/交战或错峰思考时扫描
		const bool is_stagger_tick = ((m_tick_count + hm.id) % 5u) == 0u;
		const bool scan_beasts = (hm.intent.type == ActionType::Combat)
			|| (hm.intent.type == ActionType::Flee)
			|| is_stagger_tick;

		int32_t nearest_pred_idx = -1;
		float nearest_pred_d2 = 9.0f * 9.0f;
		int32_t nearest_herb_idx = -1;
		float nearest_herb_d2 = 7.0f * 7.0f;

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

		// 判断是否应主动迎战（而非逃跑）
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

		// 4. 硬中断检测（凶兽贴脸或高煞气且无耐瘴特质）
		const bool predator_danger = (nearest_pred_idx >= 0 && nearest_pred_d2 <= 6.5f * 6.5f && !want_combat);
		const bool blight_danger = (cur_tile.blight > 50.0f && (hm.traits & TraitMask::BLIGHT_RESIST) == 0u);
		if (predator_danger || blight_danger) {
			if (hm.intent.type != ActionType::Flee) {
				release_human_reservation(hm);
				hm.intent.type = ActionType::Flee;
				hm.intent.commit_ticks = 6;
				hm.intent.timeout_ticks = 25;
				hm.target_entity_id = 0;
				hm.state = HumanState::Flee;
			}
			float flee_dx = tribe.camp_x - hm.x;
			float flee_dy = tribe.camp_y - hm.y;
			if (predator_danger) {
				const Beast& pred = m_beasts[static_cast<size_t>(nearest_pred_idx)];
				flee_dx = (hm.x - pred.x) * 1.5f + flee_dx * 0.4f;
				flee_dy = (hm.y - pred.y) * 1.5f + flee_dy * 0.4f;
			} else if (detail::dist_sq(hm.x, hm.y, tribe.camp_x, tribe.camp_y) < 2.0f) {
				flee_dx = rng.range_f32(-1.0f, 1.0f);
				flee_dy = rng.range_f32(-1.0f, 1.0f);
			}
			hm.target_x = std::clamp(hm.x + flee_dx, 1.0f, static_cast<float>(w) - 2.0f);
			hm.target_y = std::clamp(hm.y + flee_dy, 1.0f, static_cast<float>(h) - 2.0f);
			hm.intent.target_tx = static_cast<int16_t>(hm.target_x);
			hm.intent.target_ty = static_cast<int16_t>(hm.target_y);
			detail::move_with_sliding(hm.x, hm.y, hm.facing, flee_dx, flee_dy, move_spd * 1.25f, w, h, tiles);
			continue;
		}

		// 检查当前目标是否仍然有效
		const auto has_valid_target = [&]() noexcept -> bool {
			if (hm.intent.type == ActionType::Combat) {
				if (hm.target_entity_id == 0u) {
					return false;
				}
				const auto b_opt = find_beast(hm.target_entity_id);
				return b_opt.has_value() && b_opt->alive;
			}
			if (hm.intent.target_tx < 0 || hm.intent.target_ty < 0
				|| hm.intent.target_tx >= static_cast<int16_t>(w)
				|| hm.intent.target_ty >= static_cast<int16_t>(h)) {
				return false;
			}
			if (hm.intent.type == ActionType::Forage) {
				const core::map::MapTile& dst_tile = tiles[detail::tile_index(hm.intent.target_tx, hm.intent.target_ty, w)];
				const float avail = (hm.intent.reserved_kind == 2u) ? dst_tile.meat_food : dst_tile.herb_food;
				return avail >= 1.0f || hm.intent.reserved_amount > 0.0f;
			}
			return true;
		};

		// 5. 防线 4：错峰更新 + Utility AI 迟滞打分
		const bool target_valid = has_valid_target();
		const bool can_rethink = ((hm.intent.commit_ticks == 0) && is_stagger_tick) || !target_valid;

		if (can_rethink) {
			const float hunger_norm = std::clamp(hm.hunger / 100.0f, 0.0f, 1.0f);
			const float hunger_deficit = 1.0f - hunger_norm;
			const float forage_score = hunger_deficit * hunger_deficit;
			const float combat_score = (want_combat && combat_beast_idx >= 0) ? 0.85f : 0.0f;

			const bool can_repro = is_adult && hm.age <= fertile_max_age
				&& hm.hunger > 70.0f && hm.hp >= 50.0f && hm.repro_cooldown == 0
				&& nearest_pred_idx < 0 && cur_tile.blight <= 35.0f
				&& (alive_human_count + m_newborn_buffer.size()) < m_cfg.max_humans;
			const float repro_score = can_repro ? 0.65f : 0.0f;

			float ritual_score = 0.0f;
			if (is_adult && hm.miracle_witness_ticks > 0 && hm.hunger >= 35.0f && hm.hp >= 50.0f) {
				ritual_score = 0.80f;
			} else if (is_adult && hm.hunger >= 55.0f && hm.hp >= 65.0f && camp_d2 <= 10.0f * 10.0f
				&& ((m_tick_count / 30u + hm.id) % 4u) == 0u) {
				ritual_score = 0.45f;
			}
			const float wander_score = 0.15f;

			// 防线 1：当前正在执行的主动动作获得 +0.15f 惯性加分（保底漫游不阻挡生存需求）
			auto score_with_hysteresis = [&](ActionType act, float base) noexcept {
				return (act != ActionType::Wander && target_valid && hm.intent.type == act && base > 0.0f) ? (base + 0.15f) : base;
			};

			ActionType best = ActionType::Wander;
			float best_score = wander_score;

			const auto consider = [&](ActionType act, float base) noexcept {
				const float s = score_with_hysteresis(act, base);
				if (s > best_score) {
					best_score = s;
					best = act;
				}
			};
			consider(ActionType::Forage, forage_score);
			consider(ActionType::Reproduce, repro_score);
			consider(ActionType::Ritual, ritual_score);
			consider(ActionType::Combat, combat_score);

			if (best != hm.intent.type || !target_valid) {
				release_human_reservation(hm);
				bool committed = false;

				switch (best) {
					case ActionType::Combat: {
						if (combat_beast_idx >= 0) {
							const Beast& tb = m_beasts[static_cast<size_t>(combat_beast_idx)];
							hm.intent.type = ActionType::Combat;
							hm.target_entity_id = tb.id;
							hm.intent.target_tx = static_cast<int16_t>(tb.x);
							hm.intent.target_ty = static_cast<int16_t>(tb.y);
							hm.target_x = tb.x;
							hm.target_y = tb.y;
							hm.intent.commit_ticks = 6;
							hm.intent.timeout_ticks = 40;
							hm.state = HumanState::Combat;
							committed = true;
						}
						break;
					}
					case ActionType::Forage: {
						const int32_t failed_idx = (hm.intent.blacklist_ticks > 0) ? hm.intent.last_failed_tile : -1;
						int16_t ftx = -1;
						int16_t fty = -1;
						uint8_t food_kind = 0u;
						const int32_t manhattan = find_best_forage_tile(
							tiles,
							m_reserved_herb,
							m_reserved_meat,
							has_hunting,
							cur_tx,
							cur_ty,
							w,
							h,
							failed_idx,
							ftx,
							fty,
							food_kind
						);
						if (ftx >= 0 && fty >= 0 && food_kind != 0u) {
							// 防线 2：原子占坑预约食物（预约量必须等于实际进食量，否则会重复预订同一格）
							constexpr float RESERVE_AMT = 10.0f;
							const size_t dst_idx = detail::tile_index(ftx, fty, w);
							if (food_kind == 2u) {
								m_reserved_meat[dst_idx] += RESERVE_AMT;
							} else {
								m_reserved_herb[dst_idx] += RESERVE_AMT;
							}
							hm.intent.reserved_amount = RESERVE_AMT;
							hm.intent.reserved_kind = food_kind;
							hm.intent.type = ActionType::Forage;
							hm.intent.target_tx = ftx;
							hm.intent.target_ty = fty;
							hm.target_x = static_cast<float>(ftx) + 0.5f;
							hm.target_y = static_cast<float>(fty) + 0.5f;
							hm.target_entity_id = 0;
							hm.intent.commit_ticks = 8;
							hm.intent.timeout_ticks = static_cast<uint16_t>(std::clamp(manhattan * 6 + 15, 30, 60));
							hm.state = HumanState::Forage;
							committed = true;
						}
						break;
					}
					case ActionType::Reproduce: {
						// 向图腾附近小范围聚拢求偶，避免大半径全图扫描开销
						float mate_x = std::clamp(tribe.camp_x + rng.range_f32(-3.0f, 3.0f), 1.0f, static_cast<float>(w) - 2.0f);
						float mate_y = std::clamp(tribe.camp_y + rng.range_f32(-3.0f, 3.0f), 1.0f, static_cast<float>(h) - 2.0f);
						float best_m_d2 = 4.5f * 4.5f;
						const Sex desired_sex = (hm.sex == Sex::Male) ? Sex::Female : Sex::Male;
						human_grid.query_radius(hm.x, hm.y, 4.5f, [&](uint32_t o_idx) noexcept {
							if (o_idx == hi) {
								return true;
							}
							const Human& oh = m_humans[o_idx];
							if (!oh.alive || oh.sex != desired_sex || oh.repro_cooldown > 0) {
								return true;
							}
							if (oh.age < adult_age || oh.age > fertile_max_age || oh.hunger <= 65.0f || oh.hp < 50.0f) {
								return true;
							}
							const float d2 = detail::dist_sq(hm.x, hm.y, oh.x, oh.y);
							if (d2 < best_m_d2) {
								best_m_d2 = d2;
								mate_x = oh.x;
								mate_y = oh.y;
							}
							return true;
						});
						hm.intent.type = ActionType::Reproduce;
						hm.intent.target_tx = static_cast<int16_t>(std::clamp(mate_x, 0.0f, static_cast<float>(w) - 1.0f));
						hm.intent.target_ty = static_cast<int16_t>(std::clamp(mate_y, 0.0f, static_cast<float>(h) - 1.0f));
						hm.target_x = mate_x;
						hm.target_y = mate_y;
						hm.target_entity_id = 0;
						hm.intent.commit_ticks = 8;
						hm.intent.timeout_ticks = 35;
						hm.state = HumanState::Reproduce;
						committed = true;
						break;
					}
					case ActionType::Ritual: {
						hm.intent.type = ActionType::Ritual;
						hm.intent.target_tx = static_cast<int16_t>(std::clamp(tribe.camp_x, 0.0f, static_cast<float>(w) - 1.0f));
						hm.intent.target_ty = static_cast<int16_t>(std::clamp(tribe.camp_y, 0.0f, static_cast<float>(h) - 1.0f));
						hm.target_x = tribe.camp_x;
						hm.target_y = tribe.camp_y;
						hm.target_entity_id = 0;
						hm.intent.commit_ticks = 8;
						hm.intent.timeout_ticks = 45;
						hm.state = HumanState::Worship;
						committed = true;
						break;
					}
					case ActionType::Flee:
					case ActionType::Wander:
						break;
				}

				if (!committed) {
					assign_wander_intent(false);
				}
			}
		}

		// 6. 防线 3：超时熔断 + 临时黑名单 + 每 Tick 丝滑移动与到达结算
		if (hm.intent.timeout_ticks == 0) {
			mark_target_failed();
			release_human_reservation(hm);
			assign_wander_intent(true);
		} else {
			--hm.intent.timeout_ticks;

			if (hm.intent.type == ActionType::Combat) {
				// 追踪活着的战斗目标
				int32_t target_idx = -1;
				if (combat_beast_idx >= 0 && m_beasts[static_cast<size_t>(combat_beast_idx)].id == hm.target_entity_id) {
					target_idx = combat_beast_idx;
				} else {
					for (size_t bi = 0; bi < m_beasts.size(); ++bi) {
						if (m_beasts[bi].alive && m_beasts[bi].id == hm.target_entity_id) {
							target_idx = static_cast<int32_t>(bi);
							break;
						}
					}
				}
				if (target_idx < 0) {
					hm.intent.commit_ticks = 0;
					assign_wander_intent(false);
				} else {
					Beast& target = m_beasts[static_cast<size_t>(target_idx)];
					const float d2 = detail::dist_sq(hm.x, hm.y, target.x, target.y);
					if (d2 > 1.35f * 1.35f) {
						detail::move_with_sliding(hm.x, hm.y, hm.facing, target.x - hm.x, target.y - hm.y, move_spd * 1.15f, w, h, tiles);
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
								dmg *= 0.55f;
							}
							target.hp -= dmg;

							if (!target.is_ancient_yao && target.species == BeastSpecies::Predator
								&& ((hm.traits & TraitMask::FIRE_MASTERY) != 0u || has_firecraft)
								&& target.hp > 0.0f && target.hp < target.max_hp * 0.35f) {
								target.state = BeastState::Flee;
							}

							if (target.hp <= 0.0f) {
								target.alive = false;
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
								hm.intent.commit_ticks = 0;
								hm.target_entity_id = 0;
							}
						}
					}
				}
			} else if (hm.intent.type == ActionType::Ritual) {
				// 绕图腾缓慢环行并产出香火
				const float angle = static_cast<float>(m_tick_count + hm.id * 17u) * 0.08f;
				const float wx = tribe.camp_x + std::cos(angle) * 2.2f;
				const float wy = tribe.camp_y + std::sin(angle) * 2.2f;
				detail::move_with_sliding(hm.x, hm.y, hm.facing, wx - hm.x, wy - hm.y, move_spd * 0.65f, w, h, tiles);
				const float spring_mult = (tribe.totem == TotemType::SpiritSpring) ? 1.3f : 1.0f;
				tribe.faith += 0.0035f * spring_mult;
				if (!has_firecraft && (hm.traits & TraitMask::FIRE_MASTERY) != 0u && rng.chance(0.0004f)) {
					tribe.tech_mask |= TechMask::FIRECRAFT;
					push_event(EventType::TechAwakened, tribe.id, 0, TechMask::FIRECRAFT, 0, tribe.camp_x, tribe.camp_y);
				}
			} else {
				const float arrival_r2 = (hm.intent.type == ActionType::Forage) ? (1.1f * 1.1f) : (1.2f * 1.2f);
				const float d2 = detail::dist_sq(hm.x, hm.y, hm.target_x, hm.target_y);
				if (d2 > arrival_r2) {
					const float spd_scale = (hm.intent.type == ActionType::Wander) ? 0.75f : 1.0f;
					detail::move_with_sliding(hm.x, hm.y, hm.facing, hm.target_x - hm.x, hm.target_y - hm.y, move_spd * spd_scale, w, h, tiles);
				}

				if (detail::dist_sq(hm.x, hm.y, hm.target_x, hm.target_y) <= arrival_r2) {
					if (hm.intent.type == ActionType::Forage) {
						const uint8_t food_kind = hm.intent.reserved_kind;
						release_human_reservation(hm);
						if (hm.intent.target_tx >= 0 && hm.intent.target_ty >= 0
							&& hm.intent.target_tx < static_cast<int16_t>(w)
							&& hm.intent.target_ty < static_cast<int16_t>(h)) {
							if (food_kind == 2u) {
								const float eaten = m_map.consume_meat_food(hm.intent.target_tx, hm.intent.target_ty, 10.0f);
								hm.hunger = std::min(100.0f, hm.hunger + eaten * (has_firecraft ? 8.2f : 6.5f));
							} else {
								const float eaten = m_map.consume_herb_food(hm.intent.target_tx, hm.intent.target_ty, 10.0f);
								hm.hunger = std::min(100.0f, hm.hunger + eaten * (has_firecraft ? 6.2f : 4.8f));
							}
						}
						hm.intent.target_tx = -1;
						hm.intent.target_ty = -1;
						hm.intent.commit_ticks = 0;
					} else if (hm.intent.type == ActionType::Wander) {
						hm.intent.commit_ticks = 0;
						assign_wander_intent(false);
					} else if (hm.intent.type == ActionType::Reproduce) {
						hm.intent.commit_ticks = 0;
					}
				}
			}
		}

		hm.state = state_for_action(hm.intent.type);

		// 基础香火产出
		if (is_adult) {
			tribe.faith += 0.00035f * ((tribe.totem == TotemType::SpiritSpring) ? 1.3f : 1.0f);
		}

		// 7. 严格男女异性婚配繁衍（每 10 Tick 检查一次，处于繁衍/闲逛状态优先触发）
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
				if (hm.intent.type == ActionType::Reproduce) {
					hm.intent.commit_ticks = 0;
				}
				if (father.intent.type == ActionType::Reproduce) {
					father.intent.commit_ticks = 0;
				}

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

	// 8. 统计各部族人口、分家开拓与孤寡并族（每 60 Tick 执行一次）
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

		const auto main_land = m_map.main_land_mask();
		const size_t initial_tribe_vec_size = m_tribes.size();
		for (size_t ti = 0; ti < initial_tribe_vec_size; ++ti) {
			Tribe& tr = m_tribes[ti];
			if (!tr.alive) {
				continue;
			}

			const int32_t camp_tx = std::clamp(static_cast<int32_t>(tr.camp_x), 0, static_cast<int32_t>(w) - 1);
			const int32_t camp_ty = std::clamp(static_cast<int32_t>(tr.camp_y), 0, static_cast<int32_t>(h) - 1);

			if (tr.member_count == 0u) {
				tr.alive = false;
				--alive_tribe_count;
				(void)m_map.mark_settlement_extinct(camp_tx, camp_ty);
				push_event(EventType::TribeExtinct, tr.id, 0, 0, 0, tr.camp_x, tr.camp_y);
				continue;
			}

			// 部族规模与地图聚落四阶段动态升降级同步
			const uint32_t tech_cnt = ((tr.tech_mask & TechMask::FIRECRAFT) != 0u ? 1u : 0u)
				+ ((tr.tech_mask & TechMask::HUNTING) != 0u ? 1u : 0u)
				+ ((tr.tech_mask & TechMask::HERBOLOGY) != 0u ? 1u : 0u);
			const bool should_be_large = (tr.member_count >= 25u || tech_cnt >= 2u);
			const auto cur_settle = m_map.tile_at(camp_tx, camp_ty).settlement;
			if (cur_settle == core::map::SettlementState::None
				|| cur_settle == core::map::SettlementState::SmallRuined
				|| cur_settle == core::map::SettlementState::LargeRuined) {
				(void)m_map.place_settlement(camp_tx, camp_ty, should_be_large);
			} else if (cur_settle == core::map::SettlementState::SmallActive && should_be_large) {
				(void)m_map.upgrade_settlement(camp_tx, camp_ty);
			} else if (cur_settle == core::map::SettlementState::LargeActive && tr.member_count < 12u) {
				(void)m_map.downgrade_settlement(camp_tx, camp_ty);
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
								release_human_reservation(hm);
								hm.tribe_id = dst.id;
								hm.target_x = dst.camp_x;
								hm.target_y = dst.camp_y;
								hm.intent.target_tx = static_cast<int16_t>(dst.camp_x);
								hm.intent.target_ty = static_cast<int16_t>(dst.camp_y);
								hm.intent.type = ActionType::Wander;
								hm.intent.commit_ticks = 8;
								hm.intent.timeout_ticks = 45;
								hm.state = HumanState::Wander;
							}
						}
						dst.member_count = static_cast<uint16_t>(dst.member_count + tr.member_count);
						dst.male_count = static_cast<uint16_t>(dst.male_count + tr.male_count);
						dst.female_count = static_cast<uint16_t>(dst.female_count + tr.female_count);
						tr.member_count = 0;
						tr.alive = false;
						--alive_tribe_count;
						(void)m_map.mark_settlement_extinct(camp_tx, camp_ty);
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
						if (main_land[idx] == 0) {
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
						const core::map::MapTile& t = tiles[idx];
						// main_land 是生成期快照，Deluge 之后可能已过期，必须再看当前 biome
						if (t.biome == core::map::Biome::Water) {
							continue;
						}
						const float score = t.herb_food + t.meat_food + t.qi * 0.5f - t.blight * 2.0f;
						if (score > best_score) {
							best_score = score;
							new_cx = fx;
							new_cy = fy;
						}
					}

					if (new_cx > 0.0f) {
						// 地图拒绝落点（水域/越界）时不要凭空建立部族
						if (!m_map.place_settlement(static_cast<int32_t>(new_cx), static_cast<int32_t>(new_cy), false)) {
							continue;
						}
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
						const auto assign_pioneer = [&](size_t idx) noexcept {
							Human& ph = m_humans[idx];
							release_human_reservation(ph);
							ph.tribe_id = new_id;
							ph.target_x = new_cx;
							ph.target_y = new_cy;
							ph.intent.target_tx = static_cast<int16_t>(new_cx);
							ph.intent.target_ty = static_cast<int16_t>(new_cy);
							ph.intent.type = ActionType::Wander;
							ph.intent.commit_ticks = 8;
							ph.intent.timeout_ticks = 45;
							ph.state = HumanState::Wander;
						};
						for (size_t idx : male_pioneers) {
							assign_pioneer(idx);
						}
						for (size_t idx : female_pioneers) {
							assign_pioneer(idx);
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
