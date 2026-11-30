#pragma once

// Unified, exception-free error codes (AGENT.md §2.2).
// Every fallible API returns std::expected<T, core::Error>.

#include <cstdint>
#include <string_view>

namespace core {

enum class Error : uint8_t {
	None = 0,

	// Generic argument / state problems
	InvalidArgument,
	OutOfBounds,
	NotFound,
	AlreadyExists,
	InvalidState,
	Unsupported,
	CapacityExceeded,

	// Simulation-specific
	InsufficientResource,
	InsufficientPopulation,
	PrerequisiteMissing,
	PathBlocked,
	TargetUnreachable,
	EntityDead,
	TickOverflow,
	GenerationFailed,
	SeedMismatch,
	SnapshotMismatch,
};

[[nodiscard]] constexpr std::string_view to_string(Error error) noexcept {
	switch (error) {
		case Error::None: return "None";
		case Error::InvalidArgument: return "InvalidArgument";
		case Error::OutOfBounds: return "OutOfBounds";
		case Error::NotFound: return "NotFound";
		case Error::AlreadyExists: return "AlreadyExists";
		case Error::InvalidState: return "InvalidState";
		case Error::Unsupported: return "Unsupported";
		case Error::CapacityExceeded: return "CapacityExceeded";
		case Error::InsufficientResource: return "InsufficientResource";
		case Error::InsufficientPopulation: return "InsufficientPopulation";
		case Error::PrerequisiteMissing: return "PrerequisiteMissing";
		case Error::PathBlocked: return "PathBlocked";
		case Error::TargetUnreachable: return "TargetUnreachable";
		case Error::EntityDead: return "EntityDead";
		case Error::TickOverflow: return "TickOverflow";
		case Error::GenerationFailed: return "GenerationFailed";
		case Error::SeedMismatch: return "SeedMismatch";
		case Error::SnapshotMismatch: return "SnapshotMismatch";
	}
	return "Unknown";
}

} // namespace core
