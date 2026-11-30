// Self-check for the minimal test framework itself (P0.3).
//
// The framework must: report passing assertions as pass, detect failing
// assertions, and fail the process. The intentional-failure probe is guarded by
// an environment variable so the normal run stays green:
//
//   $env:SIM_TEST_SELFTEST_FAIL = '1'; .\build\bin\unit_tests.exe --filter=selftest_probe   # exit 1
//   Remove-Item env:SIM_TEST_SELFTEST_FAIL; .\build\bin\unit_tests.exe --filter=selftest_probe # exit 0

#include "test_framework.h"

#include <cstdlib>
#include <expected>
#include <string_view>

namespace {

enum class ProbeError : unsigned char { Failed = 0 };

[[nodiscard]] std::expected<int, ProbeError> make_ok(int value) noexcept {
	return value;
}

[[nodiscard]] std::expected<int, ProbeError> make_err() noexcept {
	return std::unexpected{ProbeError::Failed};
}

} // namespace

TEST_CASE(harness, basic_assertions_pass) {
	ASSERT_TRUE(true);
	ASSERT_FALSE(false);
	ASSERT_EQ(2 + 2, 4);
	ASSERT_NE(1, 2);
	ASSERT_NEAR(1.0, 1.05, 0.1);
	ASSERT_NEAR(3.0f, 3.0f, 0.0);

	const int computed = 6 * 7;
	ASSERT_EQ(computed, 42);
}

TEST_CASE(harness, expected_helpers) {
	ASSERT_OK(make_ok(7));
	const auto ok_value = make_ok(11);
	ASSERT_TRUE(ok_value.has_value());
	ASSERT_EQ(*ok_value, 11);

	ASSERT_ERR(make_err());
	const auto bad = make_err();
	ASSERT_FALSE(bad.has_value());
	ASSERT_TRUE(bad.error() == ProbeError::Failed);
}

TEST_CASE(harness, strings_and_views) {
	constexpr std::string_view view = "dahuang";
	ASSERT_EQ(view.size(), 7u);
	ASSERT_TRUE(view.starts_with("da"));
	ASSERT_TRUE(view.ends_with("ang"));
}

// Guarded probe: only fails when SIM_TEST_SELFTEST_FAIL=1. Used by the P0.3 gate
// to prove that a failing assertion turns into a non-zero exit code.
TEST_CASE(harness, selftest_probe_honours_env) {
	const char* flag = std::getenv("SIM_TEST_SELFTEST_FAIL");
	const bool should_fail = flag != nullptr && std::string_view{flag} == "1";
	if (should_fail) {
		ASSERT_TRUE(false);
		TEST_FAIL("intentional failure probe fired");
	}
	ASSERT_FALSE(should_fail);
}
