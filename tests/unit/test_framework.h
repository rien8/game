#pragma once

// Minimal, dependency-free unit test framework (AGENT.md: no third-party libs).
//
// Usage
// -----
//   #include "test_framework.h"
//
//   TEST_CASE(base, rng_is_deterministic) {
//       ASSERT_TRUE(compute() == compute());
//       ASSERT_EQ(2 + 2, 4);
//   }
//
// All assertion macros are FATAL: they print the failure location and return from
// the current test body. A test passes only if its body reaches the end.

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace core_test {

struct Case {
	std::string_view suite{};
	std::string_view name{};
	void (*body)() = nullptr;
};

class Registry {
public:
	static Registry& instance() noexcept;
	void add(Case test_case) noexcept;
	[[nodiscard]] std::span<const Case> cases() const noexcept;

private:
	std::vector<Case> m_cases;
};

struct Registrar {
	Registrar(std::string_view suite, std::string_view name, void (*body)()) noexcept {
		Registry::instance().add(Case{.suite = suite, .name = name, .body = body});
	}
};

struct Counters {
	uint32_t tests_passed = 0;
	uint32_t tests_failed = 0;
	uint32_t assertions_failed = 0;
};

[[nodiscard]] Counters& counters() noexcept;

// Sets the "suite.name" context used when reporting a failure.
void begin_case(std::string_view suite, std::string_view name) noexcept;

// Records (and immediately prints) one failed assertion. Always counted.
void record_failure(
	std::string_view file,
	int line,
	std::string_view expression,
	std::string_view detail = {}
) noexcept;

} // namespace core_test

#define TEST_CASE(suite_id, test_id)                                                       \
	static void suite_id##_##test_id##_body();                                             \
	static const ::core_test::Registrar suite_id##_##test_id##_registrar{                  \
		#suite_id, #test_id, &suite_id##_##test_id##_body};                                \
	static void suite_id##_##test_id##_body()

#define TEST_FAIL(message)                                                                 \
	do {                                                                                   \
		::core_test::record_failure(__FILE__, __LINE__, "TEST_FAIL", (message));            \
		return;                                                                            \
	} while (false)

#define ASSERT_TRUE(expression)                                                            \
	do {                                                                                   \
		if (!(expression)) {                                                               \
			::core_test::record_failure(__FILE__, __LINE__, #expression, "expected true");  \
			return;                                                                        \
		}                                                                                  \
	} while (false)

#define ASSERT_FALSE(expression)                                                           \
	do {                                                                                   \
		if ((expression)) {                                                                \
			::core_test::record_failure(__FILE__, __LINE__, #expression, "expected false"); \
			return;                                                                        \
		}                                                                                  \
	} while (false)

#define ASSERT_EQ(lhs_expression, rhs_expression)                                          \
	do {                                                                                   \
		if (!((lhs_expression) == (rhs_expression))) {                                      \
			::core_test::record_failure(                                                    \
				__FILE__, __LINE__, #lhs_expression " == " #rhs_expression, "values differ"); \
			return;                                                                        \
		}                                                                                  \
	} while (false)

#define ASSERT_NE(lhs_expression, rhs_expression)                                          \
	do {                                                                                   \
		if ((lhs_expression) == (rhs_expression)) {                                         \
			::core_test::record_failure(                                                    \
				__FILE__, __LINE__, #lhs_expression " != " #rhs_expression, "values equal");  \
			return;                                                                        \
		}                                                                                  \
	} while (false)

#define ASSERT_NEAR(actual_expression, expected_expression, tolerance_expression)           \
	do {                                                                                   \
		const long double actual_value = static_cast<long double>(actual_expression);       \
		const long double expected_value = static_cast<long double>(expected_expression);   \
		const long double tolerance_value = static_cast<long double>(tolerance_expression); \
		const long double delta = actual_value - expected_value;                            \
		if (delta > tolerance_value || -delta > tolerance_value) {                          \
			::core_test::record_failure(                                                    \
				__FILE__, __LINE__, #actual_expression " ~= " #expected_expression,          \
				"outside tolerance");                                                      \
			return;                                                                        \
		}                                                                                  \
	} while (false)

#define ASSERT_OK(expression)                                                              \
	do {                                                                                   \
		const auto& checked_result = (expression);                                          \
		if (!checked_result.has_value()) {                                                  \
			::core_test::record_failure(__FILE__, __LINE__, #expression, "expected success"); \
			return;                                                                        \
		}                                                                                  \
	} while (false)

#define ASSERT_ERR(expression)                                                             \
	do {                                                                                   \
		const auto& checked_result = (expression);                                          \
		if (checked_result.has_value()) {                                                   \
			::core_test::record_failure(__FILE__, __LINE__, #expression, "expected failure"); \
			return;                                                                        \
		}                                                                                  \
	} while (false)
