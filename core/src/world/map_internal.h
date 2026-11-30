#pragma once

#include "world/map_types.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace core::world::detail {

[[nodiscard]] constexpr bool in_bounds(int32_t x, int32_t y, uint32_t w, uint32_t h) noexcept {
	return x >= 0 && y >= 0 && x < static_cast<int32_t>(w) && y < static_cast<int32_t>(h);
}

[[nodiscard]] constexpr size_t tile_idx(uint32_t x, uint32_t y, uint32_t w) noexcept {
	return static_cast<size_t>(y) * w + static_cast<size_t>(x);
}

[[nodiscard]] constexpr bool is_settlement_active(SettlementState s) noexcept {
	return s == SettlementState::SmallActive || s == SettlementState::LargeActive;
}

[[nodiscard]] constexpr bool is_settlement_ruined(SettlementState s) noexcept {
	return s == SettlementState::SmallRuined || s == SettlementState::LargeRuined;
}

// 统计 5x5 邻域中出现最多的非水自然生态（用于聚落彻底风化后的自然同化）
[[nodiscard]] inline Biome dominant_neighbor_natural_biome(
	std::span<const MapTile> tiles,
	uint32_t w,
	uint32_t h,
	uint32_t cx,
	uint32_t cy
) noexcept {
	std::array<uint32_t, 6> counts{};
	for (int32_t dy = -2; dy <= 2; ++dy) {
		for (int32_t dx = -2; dx <= 2; ++dx) {
			if (dx == 0 && dy == 0) {
				continue;
			}
			const int32_t nx = static_cast<int32_t>(cx) + dx;
			const int32_t ny = static_cast<int32_t>(cy) + dy;
			if (!in_bounds(nx, ny, w, h)) {
				continue;
			}
			const MapTile& nt = tiles[tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), w)];
			if (nt.biome == Biome::Water) {
				continue;
			}
			const uint32_t weight = (std::abs(dx) <= 1 && std::abs(dy) <= 1) ? 2u : 1u;
			counts[static_cast<size_t>(nt.biome)] += weight;
		}
	}

	Biome best = Biome::Plains;
	uint32_t best_count = 0;
	for (uint8_t b = 1; b < 6; ++b) {
		if (counts[b] > best_count) {
			best_count = counts[b];
			best = static_cast<Biome>(b);
		}
	}
	return best;
}

// 分位数计算（从降序或升序值中选择第 q 分位阈值）
[[nodiscard]] inline float quantile_value(std::vector<float>& scratch, float q) noexcept {
	if (scratch.empty()) {
		return 0.5f;
	}
	const float clamped = std::clamp(q, 0.0f, 1.0f);
	const size_t idx = static_cast<size_t>(clamped * static_cast<float>(scratch.size() - 1));
	std::nth_element(scratch.begin(), scratch.begin() + static_cast<ptrdiff_t>(idx), scratch.end());
	return scratch[idx];
}

struct PatchCleanupResult {
	uint32_t merged_patches = 0;
	uint32_t min_land_patch_tiles = 0;
};

// BFS 扫描同生态连通域，将小于阈值的孤立碎斑吞并到共享边界最长的邻域大生态中
[[nodiscard]] inline PatchCleanupResult merge_small_biome_patches(
	std::vector<MapTile>& tiles,
	uint32_t w,
	uint32_t h,
	uint32_t min_land_patch,
	uint32_t min_water_patch
) noexcept {
	const size_t total = static_cast<size_t>(w) * h;
	std::vector<int32_t> comp_id(total, 0);
	std::vector<uint32_t> queue;
	queue.reserve(512);

	static constexpr int32_t DX[4] = {1, -1, 0, 0};
	static constexpr int32_t DY[4] = {0, 0, 1, -1};

	PatchCleanupResult res{};
	int32_t next_comp = 1;

	for (uint32_t pass = 0; pass < 2; ++pass) {
		std::fill(comp_id.begin(), comp_id.end(), 0);
		next_comp = 1;
		uint32_t min_seen = total > 0 ? static_cast<uint32_t>(total) : 0u;

		for (uint32_t y = 0; y < h; ++y) {
			for (uint32_t x = 0; x < w; ++x) {
				const size_t start = tile_idx(x, y, w);
				if (comp_id[start] != 0) {
					continue;
				}
				const Biome b = tiles[start].biome;
				const int32_t cid = next_comp++;
				comp_id[start] = cid;
				queue.clear();
				queue.push_back(static_cast<uint32_t>(start));

				std::array<uint32_t, 6> border_counts{};
				size_t head = 0;
				while (head < queue.size()) {
					const uint32_t cur = queue[head++];
					const uint32_t cx = cur % w;
					const uint32_t cy = cur / w;
					for (int d = 0; d < 4; ++d) {
						const int32_t nx = static_cast<int32_t>(cx) + DX[d];
						const int32_t ny = static_cast<int32_t>(cy) + DY[d];
						if (!in_bounds(nx, ny, w, h)) {
							continue;
						}
						const size_t nidx = tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), w);
						const Biome nb = tiles[nidx].biome;
						if (nb == b) {
							if (comp_id[nidx] == 0) {
								comp_id[nidx] = cid;
								queue.push_back(static_cast<uint32_t>(nidx));
							}
						} else {
							++border_counts[static_cast<size_t>(nb)];
						}
					}
				}

				const uint32_t patch_sz = static_cast<uint32_t>(queue.size());
				const uint32_t threshold = (b == Biome::Water) ? min_water_patch : min_land_patch;
				if (patch_sz < threshold) {
					Biome target = b;
					uint32_t best_border = 0;
					for (uint8_t cand = 0; cand < 6; ++cand) {
						if (cand == static_cast<uint8_t>(b)) {
							continue;
						}
						if (b != Biome::Water && cand == static_cast<uint8_t>(Biome::Water)) {
							continue; // 陆地碎斑优先并入邻近陆地
						}
						if (border_counts[cand] > best_border) {
							best_border = border_counts[cand];
							target = static_cast<Biome>(cand);
						}
					}
					if (target == b && border_counts[static_cast<size_t>(Biome::Water)] > 0) {
						target = Biome::Water;
					}
					if (target != b) {
						for (uint32_t idx : queue) {
							tiles[idx].biome = target;
						}
						++res.merged_patches;
					}
				} else if (b != Biome::Water) {
					min_seen = std::min(min_seen, patch_sz);
				}
			}
		}
		res.min_land_patch_tiles = min_seen;
	}
	return res;
}

[[nodiscard]] inline float compute_main_land_mask(
	std::span<const MapTile> tiles,
	uint32_t w,
	uint32_t h,
	std::vector<uint8_t>& out_mask,
	uint32_t* out_min_land_component = nullptr
) noexcept {
	const size_t total = static_cast<size_t>(w) * h;
	out_mask.assign(total, 0);
	std::vector<int32_t> visited(total, 0);
	std::vector<uint32_t> queue;
	queue.reserve(total / 2);

	static constexpr int32_t DX[4] = {1, -1, 0, 0};
	static constexpr int32_t DY[4] = {0, 0, 1, -1};

	int32_t best_comp = 0;
	uint32_t best_size = 0;
	uint32_t total_land = 0;
	int32_t comp = 0;
	uint32_t min_comp_size = std::numeric_limits<uint32_t>::max();

	for (uint32_t y = 0; y < h; ++y) {
		for (uint32_t x = 0; x < w; ++x) {
			const size_t s = tile_idx(x, y, w);
			if (tiles[s].biome == Biome::Water) {
				continue;
			}
			++total_land;
			if (visited[s] != 0) {
				continue;
			}
			++comp;
			visited[s] = comp;
			queue.clear();
			queue.push_back(static_cast<uint32_t>(s));
			size_t head = 0;
			while (head < queue.size()) {
				const uint32_t cur = queue[head++];
				const uint32_t cx = cur % w;
				const uint32_t cy = cur / w;
				for (int d = 0; d < 4; ++d) {
					const int32_t nx = static_cast<int32_t>(cx) + DX[d];
					const int32_t ny = static_cast<int32_t>(cy) + DY[d];
					if (!in_bounds(nx, ny, w, h)) {
						continue;
					}
					const size_t nidx = tile_idx(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny), w);
					if (visited[nidx] == 0 && tiles[nidx].biome != Biome::Water) {
						visited[nidx] = comp;
						queue.push_back(static_cast<uint32_t>(nidx));
					}
				}
			}
			if (queue.size() > best_size) {
				best_size = static_cast<uint32_t>(queue.size());
				best_comp = comp;
			}
			min_comp_size = std::min(min_comp_size, static_cast<uint32_t>(queue.size()));
		}
	}

	if (best_comp > 0) {
		for (size_t i = 0; i < total; ++i) {
			if (visited[i] == best_comp) {
				out_mask[i] = 1;
			}
		}
	}
	if (out_min_land_component != nullptr) {
		*out_min_land_component = (min_comp_size == std::numeric_limits<uint32_t>::max()) ? 0u : min_comp_size;
	}
	return total_land > 0 ? static_cast<float>(best_size) / static_cast<float>(total_land) : 0.0f;
}

} // namespace core::world::detail
