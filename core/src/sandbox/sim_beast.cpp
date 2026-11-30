#include "rng.h"
#include "sandbox/sandbox.h"
#include "sim_common.h"
#include "spatial_grid.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace core {

void WorldSim::step_beasts() noexcept {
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

	uint32_t herb_count = 0;
	uint32_t pred_count = 0;
	uint32_t yao_count = 0;
	for (const Beast& b : m_beasts) {
		if (!b.alive) {
			continue;
		}
		if (b.species == BeastSpecies::Herbivore) {
			++herb_count;
		} else {
			++pred_count;
			if (b.is_ancient_yao) {
				++yao_count;
			}
		}
	}

	const size_t initial_count = m_beasts.size();
	for (size_t bi = 0; bi < initial_count; ++bi) {
		Beast& b = m_beasts[bi];
		if (!b.alive) {
			continue;
		}

		++b.age;
		if (b.age >= b.max_age || b.hp <= 0.0f) {
			b.alive = false;
			continue;
		}
		if (b.repro_cooldown > 0) {
			--b.repro_cooldown;
		}
		if (b.attack_cooldown > 0) {
			--b.attack_cooldown;
		}
		if (b.action_timer > 0) {
			--b.action_timer;
		}

		const int32_t tx = std::clamp(static_cast<int32_t>(b.x), 0, static_cast<int32_t>(w) - 1);
		const int32_t ty = std::clamp(static_cast<int32_t>(b.y), 0, static_cast<int32_t>(h) - 1);
		const core::map::MapTile& tile = tiles[detail::tile_index(tx, ty, w)];

		if (b.species == BeastSpecies::Herbivore) {
			// 食草异兽
			b.hunger = std::max(0.0f, b.hunger - 0.14f);
			if (b.hunger <= 0.0f) {
				b.hp -= 0.4f;
			} else if (b.hp < b.max_hp) {
				b.hp = std::min(b.max_hp, b.hp + 0.08f);
			}
			if (b.hp <= 0.0f) {
				b.alive = false;
				continue;
			}

			// 遇险逃跑检查（每 4 Tick 扫描一次）
			int32_t threat_pred = -1;
			float threat_d2 = 7.5f * 7.5f;
			if (b.state == BeastState::Flee || ((m_tick_count + b.id) % 4u) == 0u) {
				beast_grid.query_radius(b.x, b.y, 7.5f, [&](uint32_t o_idx) noexcept {
					const Beast& ob = m_beasts[o_idx];
					if (ob.alive && ob.species == BeastSpecies::Predator) {
						const float d2 = detail::dist_sq(b.x, b.y, ob.x, ob.y);
						if (d2 < threat_d2) {
							threat_d2 = d2;
							threat_pred = static_cast<int32_t>(o_idx);
						}
					}
					return true;
				});
			}

			if (threat_pred >= 0) {
				b.state = BeastState::Flee;
				const Beast& pred = m_beasts[static_cast<size_t>(threat_pred)];
				detail::move_with_sliding(b.x, b.y, b.facing, b.x - pred.x, b.y - pred.y, 0.27f, w, h, tiles);
			} else if (b.hunger < 72.0f) {
				b.state = BeastState::Graze;
				if (tile.herb_food >= 8.0f) {
					const float eat = m_map.consume_herb_food(tx, ty, 3.5f);
					b.hunger = std::min(100.0f, b.hunger + eat * 5.0f);
				} else {
					// 每 10 Tick 重搜一次高灵高草格
					if (((m_tick_count + b.id) % 10u) == 0u || detail::dist_sq(b.x, b.y, b.target_x, b.target_y) < 1.2f) {
						float best_score = -1e9f;
						int32_t best_x = tx;
						int32_t best_y = ty;
						constexpr int32_t R = 12;
						for (int32_t dy = -R; dy <= R; dy += 4) {
							for (int32_t dx = -R; dx <= R; dx += 4) {
								const int32_t nx = tx + dx;
								const int32_t ny = ty + dy;
								if (!detail::in_bounds(nx, ny, w, h)) {
									continue;
								}
								const core::map::MapTile& nt = tiles[detail::tile_index(nx, ny, w)];
								if (nt.biome == core::map::Biome::Water) {
									continue;
								}
								const float score = nt.herb_food + nt.qi * 0.45f - nt.blight * 0.8f;
								if (score > best_score) {
									best_score = score;
									best_x = nx;
									best_y = ny;
								}
							}
						}
						b.target_x = static_cast<float>(best_x) + 0.5f;
						b.target_y = static_cast<float>(best_y) + 0.5f;
					}
					detail::move_with_sliding(b.x, b.y, b.facing, b.target_x - b.x, b.target_y - b.y, 0.20f, w, h, tiles);
				}
			} else {
				b.state = BeastState::Patrol;
				if (detail::dist_sq(b.x, b.y, b.target_x, b.target_y) < 1.5f || rng.chance(0.03f)) {
					b.target_x = std::clamp(b.home_x + rng.range_f32(-12.0f, 12.0f), 1.0f, static_cast<float>(w) - 2.0f);
					b.target_y = std::clamp(b.home_y + rng.range_f32(-12.0f, 12.0f), 1.0f, static_cast<float>(h) - 2.0f);
				}
				detail::move_with_sliding(b.x, b.y, b.facing, b.target_x - b.x, b.target_y - b.y, 0.16f, w, h, tiles);
			}

			// 食草异兽缓慢繁衍
			if (b.hunger >= 75.0f && b.repro_cooldown == 0 && herb_count < m_cfg.max_herbivores && rng.chance(0.002f)) {
				b.repro_cooldown = static_cast<uint16_t>(18u * TICKS_PER_YEAR);
				m_beasts.push_back(Beast{
					.id = m_next_beast_id++,
					.x = b.x,
					.y = b.y,
					.prev_x = b.x,
					.prev_y = b.y,
					.home_x = b.x,
					.home_y = b.y,
					.target_x = b.x,
					.target_y = b.y,
					.hp = 70.0f,
					.max_hp = 70.0f,
					.hunger = 75.0f,
					.age = 0,
					.max_age = rng.range_u32(200, 300) * TICKS_PER_YEAR,
					.species_name_id = b.species_name_id,
					.species = BeastSpecies::Herbivore,
					.state = BeastState::Patrol,
					.alive = true,
				});
				++herb_count;
			}
			continue;
		}

		// 掠食凶兽 / 千年老妖
		b.hunger = std::max(0.0f, b.hunger - 0.10f);
		if (b.hunger <= 0.0f) {
			b.hp -= 0.25f;
		} else if (b.is_ancient_yao && b.hp < b.max_hp && b.state != BeastState::Hunt) {
			b.hp = std::min(b.max_hp, b.hp + 0.08f);
		} else if (!b.is_ancient_yao && b.hp < b.max_hp && b.hunger > 60.0f) {
			b.hp = std::min(b.max_hp, b.hp + 0.04f);
		}
		if (b.hp <= 0.0f) {
			b.alive = false;
			continue;
		}

		// 晋升名号老妖检查
		if (!b.is_ancient_yao && (b.kills >= 4u || b.age >= 100u * TICKS_PER_YEAR) && yao_count < m_cfg.max_ancient_yao) {
			b.is_ancient_yao = true;
			b.max_hp = 950.0f;
			b.hp = 950.0f;
			b.max_age = std::max(b.max_age, 1000u * TICKS_PER_YEAR);
			b.yao_prefix_id = detail::pick_yao_prefix(tile, b.x, b.y, w, h, b.id + static_cast<uint32_t>(m_seed));
			++yao_count;
			push_event(EventType::AncientYaoBorn, b.id, 0, b.yao_prefix_id, b.species_name_id, b.x, b.y);
		}

		// 掠食速度必须高于猎物逃跑速度（食草兽 0.27 / 人族 0.275），否则永远追不上，
		// 会导致捕食者在长跑中饿死或被反向围猎至灭绝。
		const float speed = b.is_ancient_yao ? 0.31f : 0.29f;
		const float atk_dmg = b.is_ancient_yao ? 45.0f : 28.0f;
		const uint16_t atk_cd = b.is_ancient_yao ? 12u : 15u;

		if (b.state == BeastState::Flee && !b.is_ancient_yao) {
			detail::move_with_sliding(b.x, b.y, b.facing, b.home_x - b.x, b.home_y - b.y, speed * 1.1f, w, h, tiles);
			if (b.hp >= b.max_hp * 0.55f || detail::dist_sq(b.x, b.y, b.home_x, b.home_y) < 4.0f) {
				b.state = BeastState::Patrol;
			}
			continue;
		}

		// 寻找最近猎物（食草兽或人族）
		int32_t target_human_idx = -1;
		float best_h_d2 = (b.raid_active ? 18.0f : 11.0f);
		best_h_d2 *= best_h_d2;
		int32_t target_herb_idx = -1;
		float best_b_d2 = 12.0f * 12.0f;

		if (b.hunger < 80.0f || b.raid_active) {
			human_grid.query_radius(b.x, b.y, b.raid_active ? 18.0f : 11.0f, [&](uint32_t h_idx) noexcept {
				const Human& hm = m_humans[h_idx];
				if (!hm.alive) {
					return true;
				}
				const float d2 = detail::dist_sq(b.x, b.y, hm.x, hm.y);
				if (d2 < best_h_d2) {
					best_h_d2 = d2;
					target_human_idx = static_cast<int32_t>(h_idx);
				}
				return true;
			});
			beast_grid.query_radius(b.x, b.y, 12.0f, [&](uint32_t o_idx) noexcept {
				const Beast& ob = m_beasts[o_idx];
				if (ob.alive && ob.species == BeastSpecies::Herbivore) {
					const float d2 = detail::dist_sq(b.x, b.y, ob.x, ob.y);
					if (d2 < best_b_d2) {
						best_b_d2 = d2;
						target_herb_idx = static_cast<int32_t>(o_idx);
					}
				}
				return true;
			});
		}

		// 食草兽更易捕食，除非人族就在更近处或正在兽潮袭村
		if (target_human_idx >= 0 && (b.raid_active || target_herb_idx < 0 || best_h_d2 <= best_b_d2 * 0.7f)) {
			b.state = BeastState::Hunt;
			Human& victim = m_humans[static_cast<size_t>(target_human_idx)];
			if (best_h_d2 > 1.4f * 1.4f) {
				detail::move_with_sliding(b.x, b.y, b.facing, victim.x - b.x, victim.y - b.y, speed, w, h, tiles);
			} else {
				b.facing = detail::facing_from_delta(victim.x - b.x, victim.y - b.y, b.facing);
				if (b.attack_cooldown == 0) {
					b.attack_cooldown = atk_cd;
					victim.hp -= atk_dmg;
					if (victim.hp <= 0.0f) {
						kill_human(victim);
						b.hunger = std::min(100.0f, b.hunger + 35.0f);
						++b.kills;
						if (b.is_ancient_yao && (b.kills % 8u) == 0u) {
							// param_b 打包 名号前缀 << 8 | 物种，供《大荒纪事》还原完整妖名
							const uint32_t yao_name = (static_cast<uint32_t>(b.yao_prefix_id) << 8u)
								| static_cast<uint32_t>(b.species_name_id);
							push_event(EventType::AncientYaoKill, b.id, victim.tribe_id, b.kills, yao_name, b.x, b.y);
						}
					}
				}
			}
		} else if (target_herb_idx >= 0) {
			b.state = BeastState::Hunt;
			Beast& prey = m_beasts[static_cast<size_t>(target_herb_idx)];
			if (best_b_d2 > 1.4f * 1.4f) {
				detail::move_with_sliding(b.x, b.y, b.facing, prey.x - b.x, prey.y - b.y, speed, w, h, tiles);
			} else {
				b.facing = detail::facing_from_delta(prey.x - b.x, prey.y - b.y, b.facing);
				if (b.attack_cooldown == 0) {
					b.attack_cooldown = atk_cd;
					prey.hp -= atk_dmg;
					if (prey.hp <= 0.0f) {
						prey.alive = false;
						b.hunger = std::min(100.0f, b.hunger + 40.0f);
					}
				}
			}
		} else if (b.raid_active) {
			b.state = BeastState::Hunt;
			detail::move_with_sliding(b.x, b.y, b.facing, b.target_x - b.x, b.target_y - b.y, speed, w, h, tiles);
			if (detail::dist_sq(b.x, b.y, b.target_x, b.target_y) < 9.0f) {
				b.raid_active = false;
				b.home_x = b.x;
				b.home_y = b.y;
			}
		} else if (b.hunger < 55.0f) {
			// 无活体猎物时，前往高肉食储量的森林/山地觅食保底
			b.state = BeastState::Graze;
			if (tile.meat_food >= 6.0f) {
				const float eat = m_map.consume_meat_food(tx, ty, 8.0f);
				b.hunger = std::min(100.0f, b.hunger + eat * 4.5f);
			} else {
				if (((m_tick_count + b.id) % 10u) == 0u || detail::dist_sq(b.x, b.y, b.target_x, b.target_y) < 1.2f) {
					float best_score = -1e9f;
					int32_t best_x = tx;
					int32_t best_y = ty;
					constexpr int32_t R = 12;
					for (int32_t dy = -R; dy <= R; dy += 4) {
						for (int32_t dx = -R; dx <= R; dx += 4) {
							const int32_t nx = tx + dx;
							const int32_t ny = ty + dy;
							if (!detail::in_bounds(nx, ny, w, h)) {
								continue;
							}
							const core::map::MapTile& nt = tiles[detail::tile_index(nx, ny, w)];
							if (nt.biome == core::map::Biome::Water) {
								continue;
							}
							const float score = nt.meat_food - nt.blight * 0.4f;
							if (score > best_score) {
								best_score = score;
								best_x = nx;
								best_y = ny;
							}
						}
					}
					b.target_x = static_cast<float>(best_x) + 0.5f;
					b.target_y = static_cast<float>(best_y) + 0.5f;
				}
				detail::move_with_sliding(b.x, b.y, b.facing, b.target_x - b.x, b.target_y - b.y, speed * 0.85f, w, h, tiles);
			}
		} else {
			b.state = BeastState::Patrol;
			if (detail::dist_sq(b.x, b.y, b.target_x, b.target_y) < 2.0f || rng.chance(0.03f)) {
				b.target_x = std::clamp(b.home_x + rng.range_f32(-18.0f, 18.0f), 1.0f, static_cast<float>(w) - 2.0f);
				b.target_y = std::clamp(b.home_y + rng.range_f32(-18.0f, 18.0f), 1.0f, static_cast<float>(h) - 2.0f);
			}
			detail::move_with_sliding(b.x, b.y, b.facing, b.target_x - b.x, b.target_y - b.y, speed * 0.72f, w, h, tiles);
		}

		// 凶兽极缓慢繁衍
		if (b.hunger >= 75.0f && b.repro_cooldown == 0 && pred_count < m_cfg.max_predators && rng.chance(0.0005f)) {
			b.repro_cooldown = static_cast<uint16_t>(45u * TICKS_PER_YEAR);
			m_beasts.push_back(Beast{
				.id = m_next_beast_id++,
				.x = b.x,
				.y = b.y,
				.prev_x = b.x,
				.prev_y = b.y,
				.home_x = b.x,
				.home_y = b.y,
				.target_x = b.x,
				.target_y = b.y,
				.hp = 140.0f,
				.max_hp = 140.0f,
				.hunger = 70.0f,
				.age = 0,
				.max_age = rng.range_u32(500, 900) * TICKS_PER_YEAR,
				.species_name_id = b.species_name_id,
				.species = BeastSpecies::Predator,
				.state = BeastState::Patrol,
				.alive = true,
			});
			++pred_count;
		}
	}
}

} // namespace core
