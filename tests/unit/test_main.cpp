// Unit test entry point + minimal framework implementation.
//
//   unit_tests.exe                     run all
//   unit_tests.exe --filter=<substr>   run cases whose "suite.name" contains <substr>
//   unit_tests.exe --list              list cases without running
//   unit_tests.exe --verbose           print every passing case too
//
// Exit code: 0 = all selected cases passed, 1 = at least one failure, 2 = bad usage.

#include "test_framework.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <format>
#include <print>
#include <string>
#include <string_view>

namespace core_test {

Registry& Registry::instance() noexcept {
	static Registry registry;
	return registry;
}

void Registry::add(Case test_case) noexcept {
	m_cases.push_back(test_case);
}

std::span<const Case> Registry::cases() const noexcept {
	return m_cases;
}

namespace {
Counters g_counters{};
std::string_view g_current_suite{};
std::string_view g_current_name{};
} // namespace

Counters& counters() noexcept {
	return g_counters;
}

void begin_case(std::string_view suite, std::string_view name) noexcept {
	g_current_suite = suite;
	g_current_name = name;
}

void record_failure(
	std::string_view file,
	int line,
	std::string_view expression,
	std::string_view detail
) noexcept {
	++g_counters.assertions_failed;
	const auto slash = file.find_last_of("/\\");
	const std::string_view short_file = slash == std::string_view::npos ? file : file.substr(slash + 1);
	std::string detail_text;
	if (!detail.empty()) {
		detail_text = std::format("  ({})", detail);
	}
	std::println(
		stderr,
		"    FAILED  {}.{} @ {}:{}  [{}]{}",
		g_current_suite,
		g_current_name,
		short_file,
		line,
		expression,
		detail_text
	);
}

} // namespace core_test

namespace {

struct Options {
	std::string filter{};
	bool list = false;
	bool verbose = false;
};

[[nodiscard]] bool parse_options(int argc, char** argv, Options& options) noexcept {
	for (int i = 1; i < argc; ++i) {
		const std::string_view arg{argv[i]};
		constexpr std::string_view FILTER_PREFIX = "--filter=";
		if (arg.substr(0, FILTER_PREFIX.size()) == FILTER_PREFIX) {
			options.filter = std::string{arg.substr(FILTER_PREFIX.size())};
		} else if (arg == "--list") {
			options.list = true;
		} else if (arg == "--verbose") {
			options.verbose = true;
		} else {
			std::println(stderr, "[unit] unknown argument '{}'", arg);
			std::println(stderr, "[unit] usage: unit_tests.exe [--list] [--verbose] [--filter=<substr>]");
			return false;
		}
	}
	return true;
}

[[nodiscard]] std::string case_label(const core_test::Case& test_case) noexcept {
	return std::format("{}.{}", test_case.suite, test_case.name);
}

} // namespace

int main(int argc, char** argv) {
	Options options;
	if (!parse_options(argc, argv, options)) {
		return 2;
	}

	const auto cases = core_test::Registry::instance().cases();

	if (options.list) {
		for (const core_test::Case& test_case : cases) {
			std::println("{}", case_label(test_case));
		}
		std::println("[unit] {} case(s) registered", cases.size());
		return 0;
	}

	const auto started = std::chrono::steady_clock::now();
	uint32_t selected = 0;

	for (const core_test::Case& test_case : cases) {
		const std::string label = case_label(test_case);
		if (!options.filter.empty() && label.find(options.filter) == std::string::npos) {
			continue;
		}
		++selected;
		core_test::begin_case(test_case.suite, test_case.name);
		const uint32_t failures_before = core_test::counters().assertions_failed;
		test_case.body();
		const bool passed = core_test::counters().assertions_failed == failures_before;
		if (passed) {
			++core_test::counters().tests_passed;
			if (options.verbose) {
				std::println("[       OK ] {}", label);
			}
		} else {
			++core_test::counters().tests_failed;
			std::println("[  FAILED  ] {}", label);
		}
	}

	const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - started
	);
	std::println(
		"[==========] {} test(s) ran, {} passed, {} failed, {} assertion failure(s) in {} ms",
		selected,
		core_test::counters().tests_passed,
		core_test::counters().tests_failed,
		core_test::counters().assertions_failed,
		elapsed.count()
	);

	if (selected == 0) {
		std::println(stderr, "[unit] no test matched filter '{}'", options.filter);
		return 1;
	}
	return core_test::counters().tests_failed == 0 ? 0 : 1;
}
