#pragma once

// Strongly typed entity handles.
//
// AGENT.md R3 forbids std::pair/std::tuple returns; all identifiers are named
// aggregates instead. Entity catalog types (Domain, Species, ...) live in
// core/include/data/defs_common.h; this header only covers runtime entities.

#include <compare>
#include <cstddef>
#include <cstdint>

namespace core {

// Tag types exist solely to make strong ids of different entities incompatible.
struct HumanTag {};
struct BeastTag {};
struct TribeTag {};
struct SettlementTag {};
struct VanguardTag {};
struct SquadTag {};
struct QiSurgeTag {};
struct TribulationTag {};
struct BuildOrderTag {};
struct ImprovementTag {};

template <typename Tag>
struct StrongId {
	using value_type = uint32_t;
	static constexpr uint32_t INVALID = 0u;

	uint32_t value = INVALID;

	[[nodiscard]] static constexpr StrongId from(uint32_t raw) noexcept { return StrongId{raw}; }
	[[nodiscard]] constexpr uint32_t raw() const noexcept { return value; }
	[[nodiscard]] constexpr bool valid() const noexcept { return value != INVALID; }
	[[nodiscard]] constexpr std::size_t index() const noexcept {
		return value == INVALID ? 0u : static_cast<std::size_t>(value - 1u);
	}

	constexpr auto operator<=>(const StrongId& other) const noexcept = default;
};

using HumanId = StrongId<HumanTag>;
using BeastId = StrongId<BeastTag>;
using TribeId = StrongId<TribeTag>;
using SettlementId = StrongId<SettlementTag>;
using VanguardId = StrongId<VanguardTag>;
using SquadId = StrongId<SquadTag>;
using QiSurgeId = StrongId<QiSurgeTag>;
using TribulationId = StrongId<TribulationTag>;
using BuildOrderId = StrongId<BuildOrderTag>;
using ImprovementId = StrongId<ImprovementTag>;

// Kinds of addressable runtime entities. Indexes are dense per kind and stable
// for the lifetime of an entity (slot reuse is generation-checked elsewhere).
enum class EntityKind : uint8_t {
	None = 0,
	Human,
	Beast,
	Settlement,
	Vanguard,
	Tribe,
	Squad,
	QiSurge,
	Tribulation,
	Count,
};

inline constexpr std::size_t ENTITY_KIND_COUNT = static_cast<std::size_t>(EntityKind::Count);

// A reference to one concrete individual. The tribulation damage API accepts
// only this type, which makes it impossible (at the type level) to hand a
// building or tile handle to the lightning routine (plan §2.2 hard invariant).
struct EntityRef {
	EntityKind kind = EntityKind::None;
	uint32_t index = 0;

	[[nodiscard]] static constexpr EntityRef human(HumanId id) noexcept {
		return EntityRef{.kind = EntityKind::Human, .index = id.raw()};
	}
	[[nodiscard]] static constexpr EntityRef beast(BeastId id) noexcept {
		return EntityRef{.kind = EntityKind::Beast, .index = id.raw()};
	}
	[[nodiscard]] static constexpr EntityRef settlement(SettlementId id) noexcept {
		return EntityRef{.kind = EntityKind::Settlement, .index = id.raw()};
	}
	[[nodiscard]] static constexpr bool valid() const noexcept { return kind != EntityKind::None; }
	[[nodiscard]] constexpr bool operator==(const EntityRef& other) const noexcept = default;
};

} // namespace core
