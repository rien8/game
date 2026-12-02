#pragma once

// sim_cli 平衡验证子命令 (P1.8 / P1.9): run / matrix / bench / idle.

#include "data/defs_common.h"
#include "sim/balance.h"
#include "sim/start_config.h"

#include <cstdint>
#include <string>

namespace cli {

struct RunOptions {
	uint64_t seed = 1;
	uint32_t size = 192;
	uint32_t days = 30;
	core::data::Domain domain = core::data::Domain::FertilePlains;
	core::data::Scale scale = core::data::Scale::SmallClan;
	core::data::Difficulty difficulty = core::data::Difficulty::Standard;
	bool bot = true;
	bool verbose = false;
	bool tactical_battles = false; // P2.8：--tactics，玩家围猎/兽袭走战棋核
	core::sim::BalanceTuning tuning{};
};

struct MatrixOptions {
	uint32_t seeds = 2;
	uint32_t size = 128;
	uint32_t days = 30;
	bool bot = true;
	bool write_reports = true;
	bool tactical_battles = false; // P2.8：--tactics
	core::sim::BalanceTuning tuning{};
	std::string tag = "matrix";
};

struct A4Options {
	uint32_t seeds = 8;
	uint32_t size = 192;
	uint32_t days = 36000;
	bool write_reports = true;
	bool tactical_battles = false; // P2.8：--tactics
	std::string tag = "a4";
};

struct BenchOptions {
	uint32_t size = 192;
	uint16_t extra_population = 0; // A7：额外注入族人（把总人口拉到 ~1500）
	uint32_t ticks = 360;
	uint32_t repeats = 3;
};

struct ChronicleOptions {
	uint64_t seed = 1;
	uint32_t size = 128;
	uint32_t years = 1000;
	uint16_t population = 20;
	bool bot = true;
	core::data::Domain domain = core::data::Domain::FertilePlains;
	core::data::Difficulty difficulty = core::data::Difficulty::Standard;
};

// 单局跑分并打印摘要（run 子命令）。
[[nodiscard]] int run_single(const RunOptions& options);

// 5 域 × 4 规模 × 3 难度 × seeds 的矩阵跑分（A1/A2/A3 数据来源）。
[[nodiscard]] int run_matrix(const MatrixOptions& options);

// A4：100 年长跑验收（5 域 × seeds，标准难度，192²）。
[[nodiscard]] int run_a4(const A4Options& options);

// 性能基准：release 下 ms/tick（A7）。
[[nodiscard]] int run_bench(const BenchOptions& options);

// 摆烂首领对照组：不下任何指令（A3）。
[[nodiscard]] int run_idle(const MatrixOptions& options);

// 1000 年洪荒编年史（逐年输出人口、最高代数、天道本源、最新 3 条事件）。
[[nodiscard]] int run_chronicle(const ChronicleOptions& options);

} // namespace cli
