#pragma once

// 五域宏观划分结果 (plan §0 Q9: 一张世界同时含五大域).
//
// The overworld is square (plan §0 Q3). Every tile belongs to exactly one
// Domain; DomainLayout is the authoritative ownership map that the spawn
// validator, the beast ecology layer and the renderer all read.

#include "base/grid.h"
#include "data/defs_common.h"

#include <cstdint>
#include <span>
#include <vector>

namespace core::world {

using core::data::Domain;

struct DomainRegion {
	Domain domain{};
	TilePos center{};
	uint32_t tile_count{};
};

class DomainLayout {
public:
	DomainLayout() noexcept = default;

	[[nodiscard]] bool valid() const noexcept {
		return m_width > 0 && m_height > 0 && m_tile_domain.size() == static_cast<std::size_t>(m_width) * m_height;
	}

	[[nodiscard]] uint32_t width() const noexcept { return m_width; }
	[[nodiscard]] uint32_t height() const noexcept { return m_height; }

	void reset(uint32_t width, uint32_t height) {
		m_width = width;
		m_height = height;
		m_tile_domain.assign(static_cast<std::size_t>(width) * height, 0u);
	}

	[[nodiscard]] bool in_bounds(TilePos pos) const noexcept {
		return pos.x >= 0 && pos.y >= 0 && static_cast<uint32_t>(pos.x) < m_width &&
			   static_cast<uint32_t>(pos.y) < m_height;
	}

	[[nodiscard]] uint8_t domain_index_at(TilePos pos) const noexcept {
		if (!in_bounds(pos)) {
			return 0u;
		}
		return m_tile_domain[static_cast<std::size_t>(pos.y) * m_width + static_cast<std::size_t>(pos.x)];
	}

	[[nodiscard]] Domain domain_at(TilePos pos) const noexcept {
		return static_cast<Domain>(domain_index_at(pos));
	}

	void set_domain_at(TilePos pos, Domain domain) noexcept {
		if (!in_bounds(pos)) {
			return;
		}
		m_tile_domain[static_cast<std::size_t>(pos.y) * m_width + static_cast<std::size_t>(pos.x)] =
			static_cast<uint8_t>(domain);
	}

	[[nodiscard]] std::span<const uint8_t> tile_domains() const noexcept { return m_tile_domain; }
	[[nodiscard]] std::span<const DomainRegion> regions() const noexcept { return m_regions; }
	[[nodiscard]] std::span<DomainRegion> regions_mutable() noexcept { return m_regions; }

	void set_regions(std::vector<DomainRegion> regions) { m_regions = std::move(regions); }

private:
	uint32_t m_width = 0;
	uint32_t m_height = 0;
	std::vector<uint8_t> m_tile_domain;
	std::vector<DomainRegion> m_regions;
};

} // namespace core::world
