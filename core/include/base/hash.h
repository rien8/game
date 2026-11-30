#pragma once

// Stable hashing for determinism checks (gate G4, A6) and golden fixtures.
//
// FNV-1a 64-bit over an explicit, ordered stream of fields. Never hash raw
// struct bytes: padding and layout would leak into state_hash. Callers feed
// fields one by one in a documented order.

#include <bit>
#include <cstddef>
#include <cstdint>

namespace core {

class StableHash {
public:
	static constexpr uint64_t BASIS = 1469598103934665603ull;
	static constexpr uint64_t PRIME = 1099511628211ull;

	constexpr StableHash() noexcept = default;

	void reset() noexcept { m_state = BASIS; }

	void bytes(const void* data, std::size_t size) noexcept {
		const auto* ptr = static_cast<const unsigned char*>(data);
		for (std::size_t i = 0; i < size; ++i) {
			m_state ^= static_cast<uint64_t>(ptr[i]);
			m_state *= PRIME;
		}
	}

	template <typename T>
	void value(const T& raw) noexcept {
		bytes(&raw, sizeof(T));
	}

	void u8(uint8_t raw) noexcept { value(raw); }
	void u16(uint16_t raw) noexcept { value(raw); }
	void u32(uint32_t raw) noexcept { value(raw); }
	void u64(uint64_t raw) noexcept { value(raw); }
	void i32(int32_t raw) noexcept { value(raw); }

	// Floats are presentation data; when they must enter a hash (terrain golden)
	// hash the bit pattern so the value is reproducible bit-for-bit.
	void float_bits(float raw) noexcept { u32(std::bit_cast<uint32_t>(raw)); }

	[[nodiscard]] constexpr uint64_t digest() const noexcept { return m_state; }

private:
	uint64_t m_state = BASIS;
};

[[nodiscard]] constexpr uint64_t hash_mix(uint64_t seed, uint64_t value) noexcept {
	StableHash hasher;
	hasher.u64(seed);
	hasher.u64(value);
	return hasher.digest();
}

} // namespace core
