#pragma once

// sim_cli 平衡验证子命令 (P1.8 / P1.9): run / matrix / bench / idle.

#include "data/defs_common.h"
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
};

struct MatrixOptions {
	uint32_t seeds = 2;
	uint32_t size = 128;
	uint32_t days = 30;
	bool bot = true;
	bool write_reports = true;
	std::string tag = "matrix";
};

struct BenchOptions {
	uint32_t size = 192;
	uint32_t ticks = 360;
	uint32_t repeats = 3;
};

// 单局跑分并打印摘要（run 子命令）。
[[nodiscard]] int run_single(const RunOptions& options);

// 5 域 × 4 规模 × 3 难度 × seeds 的矩阵跑分（A1/A2/A3 数据来源）。
[[nodiscard]] int run_matrix(const MatrixOptions& options);

// 性能基准：release 下 ms/tick（A7）。
[[nodiscard]] int run_bench(const BenchOptions& options);

// 摆烂首领对照组：不下任何指令（A3）。
[[nodiscard]] int run_idle(const MatrixOptions& options);

} // namespace cli
