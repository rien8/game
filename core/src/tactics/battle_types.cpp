// 战棋内核骨架实现 (P2.1)：HexBoard 地形 AP 表 + CTB 时间轴。
//
// 确定性约定见 battle_types.h；本文件不做任何分配以外的 IO，也不使用浮点。

#include "tactics/battle_types.h"

#include <cstddef>
#include <cstdint>
#include <limits>

namespace core::tactics {

namespace {

// CTB 每次行动推进量：1000 / speed。speed 下限 1，避免除零（create 已拒绝 speed=0）。
[[nodiscard]] constexpr uint32_t turn_interval(uint8_t speed) noexcept {
	const uint32_t clamped = speed == 0 ? 1u : static_cast<uint32_t>(speed);
	return 1000u / clamped;
}

// 饱和加法：next_act 永不回绕（超长对局也保持单调，便于调试）。
[[nodiscard]] constexpr uint32_t saturating_add(uint32_t lhs, uint32_t rhs) noexcept {
	constexpr uint32_t LIMIT = std::numeric_limits<uint32_t>::max();
	return LIMIT - lhs < rhs ? LIMIT : lhs + rhs;
}

// CTB 全序：next_act 升序，并列按 unit.raw() 升序 —— 稳定 tie-break。
[[nodiscard]] constexpr bool timeline_precedes(
	const TimelineEntry& lhs,
	const TimelineEntry& rhs
) noexcept {
	if (lhs.next_act != rhs.next_act) {
		return lhs.next_act < rhs.next_act;
	}
	return lhs.unit.raw() < rhs.unit.raw();
}

// 进入地块的固定 AP 表；不检查 blocks / 越界。
[[nodiscard]] constexpr uint8_t terrain_move_cost(Terrain terrain) noexcept {
	switch (terrain) {
		case Terrain::Plain:
			return 1;
		case Terrain::Forest:
		case Terrain::Hill:
			return 2;
		case Terrain::Swamp:
			return 3;
		case Terrain::Water:
			return 4;
		case Terrain::Lava:
			return 5;
		case Terrain::Rock:
		case Terrain::Count:
			return IMPASSABLE_MOVE_COST;
	}
	return IMPASSABLE_MOVE_COST;
}

} // namespace

// --- HexBoard ---------------------------------------------------------------

void HexBoard::reset(uint32_t width, uint32_t height) noexcept {
	m_width = width;
	m_height = height;
	const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
	m_tiles.assign(count, BattleTile{});
}

bool HexBoard::index_of(HexPos pos, std::size_t& index) const noexcept {
	const int32_t col = core::hex_offset_col(pos);
	const int32_t row = core::hex_offset_row(pos);
	if (col < 0 || row < 0) {
		return false;
	}
	const uint32_t unsigned_col = static_cast<uint32_t>(col);
	const uint32_t unsigned_row = static_cast<uint32_t>(row);
	if (unsigned_col >= m_width || unsigned_row >= m_height) {
		return false;
	}
	index = static_cast<std::size_t>(unsigned_row) * static_cast<std::size_t>(m_width)
		  + static_cast<std::size_t>(unsigned_col);
	return true;
}

bool HexBoard::in_bounds(HexPos pos) const noexcept {
	std::size_t index = 0;
	return index_of(pos, index);
}

const BattleTile* HexBoard::tile_at(HexPos pos) const noexcept {
	std::size_t index = 0;
	if (!index_of(pos, index)) {
		return nullptr;
	}
	return &m_tiles[index];
}

BattleTile* HexBoard::tile_mut(HexPos pos) noexcept {
	std::size_t index = 0;
	if (!index_of(pos, index)) {
		return nullptr;
	}
	return &m_tiles[index];
}

uint8_t HexBoard::move_cost(HexPos pos, bool is_flying) const noexcept {
	const BattleTile* tile = tile_at(pos);
	if (tile == nullptr) {
		return IMPASSABLE_MOVE_COST;
	}
	// blocks 是动态阻挡：飞行单位也过不去（plan §2.4「阻挡」）。
	if (tile->blocks) {
		return IMPASSABLE_MOVE_COST;
	}
	const uint8_t ground_cost = terrain_move_cost(tile->terrain);
	if (ground_cost == IMPASSABLE_MOVE_COST) {
		return IMPASSABLE_MOVE_COST;
	}
	// 飞行单位忽略地形，统一 1（Rock / blocks 已在上面拦掉）。
	return is_flying ? uint8_t{1} : ground_cost;
}

bool HexBoard::passable(HexPos pos, bool is_flying) const noexcept {
	return move_cost(pos, is_flying) != IMPASSABLE_MOVE_COST;
}

// --- CtbTimeline ------------------------------------------------------------

void CtbTimeline::clear() noexcept {
	m_entries.clear();
	m_speeds.clear();
}

void CtbTimeline::push(BattleUnitId unit, uint8_t speed) noexcept {
	if (!unit.valid()) {
		return;
	}
	for (const TimelineEntry& entry : m_entries) {
		if (entry.unit == unit) {
			return; // 幂等：重复入队不改变序列
		}
	}
	const TimelineEntry fresh{.unit = unit, .next_act = turn_interval(speed)};
	std::size_t position = 0;
	while (position < m_entries.size() && timeline_precedes(m_entries[position], fresh)) {
		++position;
	}
	const auto offset = static_cast<std::ptrdiff_t>(position);
	m_entries.insert(m_entries.begin() + offset, fresh);
	m_speeds.insert(m_speeds.begin() + offset, speed);
}

BattleUnitId CtbTimeline::next() const noexcept {
	if (m_entries.empty()) {
		return BattleUnitId{};
	}
	return m_entries.front().unit;
}

void CtbTimeline::advance() noexcept {
	if (m_entries.empty()) {
		return;
	}
	const uint8_t speed = m_speeds.front();
	TimelineEntry moving = m_entries.front();
	moving.next_act = saturating_add(moving.next_act, turn_interval(speed));
	m_entries.erase(m_entries.begin());
	m_speeds.erase(m_speeds.begin());

	std::size_t position = 0;
	while (position < m_entries.size() && timeline_precedes(m_entries[position], moving)) {
		++position;
	}
	const auto offset = static_cast<std::ptrdiff_t>(position);
	m_entries.insert(m_entries.begin() + offset, moving);
	m_speeds.insert(m_speeds.begin() + offset, speed);
}

bool CtbTimeline::remove(BattleUnitId unit) noexcept {
	for (std::size_t index = 0; index < m_entries.size(); ++index) {
		if (m_entries[index].unit != unit) {
			continue;
		}
		const auto offset = static_cast<std::ptrdiff_t>(index);
		m_entries.erase(m_entries.begin() + offset);
		m_speeds.erase(m_speeds.begin() + offset);
		return true;
	}
	return false;
}

} // namespace core::tactics
