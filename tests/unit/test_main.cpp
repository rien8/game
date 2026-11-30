// Unit test entry point.
//
// P0.2 only provides the linkable skeleton so `core_lib` + the build targets can
// be verified end to end. P0.3 replaces this with the real minimal test framework
// (registry + assertion macros + --filter).

#include <print>

int main(int /*argc*/, char** /*argv*/) {
	std::println("[unit] no test suites registered yet (P0.3 installs the framework)");
	return 0;
}
