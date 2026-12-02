// sim_cli 平衡验证：run / matrix / bench / idle (P1.8).
//
// 报告落盘：build/reports/*.csv（原始数据）+ 摘要 Markdown 同时归档到
// doc/chieftain/reports/（build/ 被 gitignore，验收证据必须入库）。

#include "run.h"

#include "leader_bot.h"
#include "sim/events.h"
#include "sim/start_config.h"
#include "sim/world_sim.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <format>
#include <optional>
#include <print>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace cli {

namespace {

struct GameResult {
	bool created = false;
	bool survived30 = false;
	bool settled5y = false;
	uint32_t days_run = 0;
	uint32_t humans_end = 0;
	uint32_t beasts_end = 0;
	uint32_t settlements_end = 0;
	uint32_t player_settlements = 0;
	uint32_t player_population = 0;
	uint64_t tech_mask = 0;
	uint32_t tech_count = 0;
	uint32_t deaths = 0;
	uint32_t births = 0;
	uint32_t surges = 0;
	uint32_t tribulations = 0;
	uint32_t raids = 0;
	uint32_t commands_sent = 0;
	uint32_t commands_accepted = 0;
	uint32_t vanguards_settled = 0;
	core::sim::CmdError vanguard_error{core::sim::CmdError::None};
	double ms_per_tick = 0.0;
};

[[nodiscard]] uint32_t live_humans(const core::sim::WorldSim& sim) noexcept {
	uint32_t alive = 0;
	for (const core::agent::Human& human : sim.humans()) {
		if (human.alive) {
			++alive;
		}
	}
	return alive;
}

[[nodiscard]] uint32_t count_bits(uint64_t value) noexcept {
	uint32_t total = 0;
	for (uint64_t bits = value; bits != 0; bits &= bits - 1) {
		++total;
	}
	return total;
}

void accumulate_events(const core::sim::WorldSim& sim, GameResult& result) noexcept {
	for (const core::sim::Event& event : sim.events().events()) {
		switch (event.kind) {
			case core::sim::EventKind::QiSurgeBurst: ++result.surges; break;
			case core::sim::EventKind::TribulationResolved: ++result.tribulations; break;
			case core::sim::EventKind::BeastRaid: ++result.raids; break;
			case core::sim::EventKind::Death: ++result.deaths; break;
			case core::sim::EventKind::Birth: ++result.births; break;
			default: break;
		}
	}
}

[[nodiscard]] GameResult simulate(const RunOptions& options) {
	GameResult result{};
	core::sim::StartConfig config = core::sim::make_start_config(options.domain, options.scale, options.seed);
	// P1.9：机器人在档内取上界人口，开局即有足够劳力。
	config.population = core::data::scale_def(options.scale).pop_max;
	config.difficulty = options.difficulty;
	config.tuning = options.tuning;
	config.tactical_battles = options.tactical_battles;
	config.width = options.size;
	config.height = options.size;

	auto create_result = core::sim::WorldSim::create(config);
	if (!create_result) {
		std::println(stderr, "[run] create failed: {}", core::to_string(create_result.error()));
		return result;
	}
	core::sim::WorldSim& sim = *create_result;
	result.created = true;

	std::optional<LeaderBot> bot;
	if (options.bot) {
		bot.emplace(options.domain);
		bot->apply_opening(sim);
	}

	const auto started = std::chrono::steady_clock::now();
	uint32_t alive_days = 0;
	for (uint32_t day = 0; day < options.days; ++day) {
		if (bot.has_value()) {
			bot->tick(sim, day);
		}
		sim.step(1);
		accumulate_events(sim, result);
		if (!sim.settlements().empty() && sim.tribes().size() > 0) {
			const core::tribe::Tribe& player = sim.tribes().front();
			if (player.settlements.empty()) {
				break; // 玩家灭族
			}
		}
		++alive_days;

		if (options.verbose && (day + 1) % 30 == 0) {
			std::println(
				"[run] day={:<5} humans={:<4} beasts={:<4} settlements={:<2} tech={} grain={}",
				day + 1,
				live_humans(sim),
				sim.beasts().size(),
				sim.settlements().size(),
				count_bits(sim.tribes().empty() ? 0 : sim.tribes().front().tech_mask),
				sim.settlements().empty() ? 0 : sim.settlements().front().stock.get(core::data::ResourceKind::Grain)
			);
		}
	}
	const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
		std::chrono::steady_clock::now() - started
	);
	result.ms_per_tick = alive_days == 0 ? 0.0 : (static_cast<double>(elapsed.count()) / 1000.0) / alive_days;

	result.days_run = alive_days;
	result.humans_end = live_humans(sim);
	result.beasts_end = static_cast<uint32_t>(sim.beasts().size());
	result.settlements_end = static_cast<uint32_t>(sim.settlements().size());
	if (!sim.tribes().empty()) {
		const core::TribeId player_id = sim.tribes().front().id;
		for (const core::tribe::Settlement& settlement : sim.settlements()) {
			if (settlement.owner == player_id) {
				++result.player_settlements;
				result.player_population += settlement.population;
			}
		}
	}
	if (!sim.tribes().empty()) {
		result.tech_mask = sim.tribes().front().tech_mask;
		result.tech_count = count_bits(result.tech_mask);
	}
	if (options.verbose) {
		if (!sim.tribes().empty()) {
			const core::TribeId player_id = sim.tribes().front().id;
			for (const core::tribe::Settlement& settlement : sim.settlements()) {
				if (settlement.owner == player_id) {
					std::println(
						"[run] capital pop={} grain={} wood={} stone={} ore={}",
						settlement.population,
						settlement.stock.get(core::data::ResourceKind::Grain),
						settlement.stock.get(core::data::ResourceKind::Wood),
						settlement.stock.get(core::data::ResourceKind::Stone),
						settlement.stock.get(core::data::ResourceKind::Ore)
					);
				}
			}
		}
		if (bot.has_value()) {
			std::println(
				"[run] bot sent={} accepted={} vanguard_error={}",
				bot->stats().commands_sent,
				bot->stats().commands_accepted,
				core::sim::to_string(bot->stats().last_vanguard_error)
			);
		}
	}
	result.survived30 = alive_days >= 30 && result.player_population > 0;
	result.settled5y = result.player_settlements >= 2;
	if (bot.has_value()) {
		result.commands_sent = bot->stats().commands_sent;
		result.commands_accepted = bot->stats().commands_accepted;
		result.vanguards_settled = bot->stats().vanguards_settled;
		result.vanguard_error = bot->stats().last_vanguard_error;
	}
	return result;
}

[[nodiscard]] bool ensure_dir(const std::filesystem::path& path) {
	std::error_code error;
	std::filesystem::create_directories(path, error);
	return !error;
}

[[nodiscard]] const char* domain_name(core::data::Domain domain) noexcept {
	return core::data::domain_def(domain).name.data();
}

} // namespace

int run_single(const RunOptions& options) {
	const GameResult result = simulate(options);
	std::println(
		"[run] domain={} scale={} difficulty={} seed={} days={}",
		domain_name(options.domain),
		core::data::scale_def(options.scale).name,
		core::data::difficulty_def(options.difficulty).name,
		options.seed,
		options.days
	);
	std::println(
		"[run] created={} survived30={} humans={} beasts={} settlements={} player_settlements={} tech={} deaths={} births={} raids={} surges={} tribulations={}",
		result.created,
		result.survived30,
		result.humans_end,
		result.beasts_end,
		result.settlements_end,
		result.player_settlements,
		result.tech_count,
		result.deaths,
		result.births,
		result.raids,
		result.surges,
		result.tribulations
	);
	std::println(
		"[run] commands sent={} accepted={} vanguards_settled={} ms/tick={:.3f}",
		result.commands_sent,
		result.commands_accepted,
		result.vanguards_settled,
		result.ms_per_tick
	);
	return result.created ? 0 : 1;
}

int run_matrix(const MatrixOptions& options) {
	using core::data::Difficulty;
	using core::data::Domain;
	using core::data::Scale;

	struct Job {
		Domain domain{};
		Scale scale{};
		Difficulty difficulty{};
		uint32_t seed{};
	};

	std::vector<Job> jobs;
	for (uint32_t domain = 0; domain < 5; ++domain) {
		for (uint32_t scale = 0; scale < 4; ++scale) {
			for (uint32_t difficulty = 0; difficulty < 3; ++difficulty) {
				for (uint32_t seed = 0; seed < options.seeds; ++seed) {
					jobs.push_back(Job{
						.domain = static_cast<Domain>(domain),
						.scale = static_cast<Scale>(scale),
						.difficulty = static_cast<Difficulty>(difficulty),
						.seed = 1000u + seed * 7919u + domain * 131u + scale * 17u + difficulty * 3u,
					});
				}
			}
		}
	}

	std::vector<GameResult> results(jobs.size());
	std::atomic<std::size_t> next{0};
	const uint32_t thread_count = std::max(1u, std::thread::hardware_concurrency());

	auto worker = [&]() {
		for (;;) {
			const std::size_t index = next.fetch_add(1);
			if (index >= jobs.size()) {
				return;
			}
			const Job& job = jobs[index];
			RunOptions run_options{};
			run_options.seed = job.seed;
			run_options.size = options.size;
			run_options.days = options.days;
			run_options.domain = job.domain;
			run_options.scale = job.scale;
			run_options.difficulty = job.difficulty;
			run_options.bot = options.bot;
			run_options.tactical_battles = options.tactical_battles;
			run_options.tuning = options.tuning;
			results[index] = simulate(run_options);
		}
	};

	const auto started = std::chrono::steady_clock::now();
	std::vector<std::thread> threads;
	threads.reserve(thread_count);
	for (uint32_t index = 0; index < thread_count; ++index) {
		threads.emplace_back(worker);
	}
	for (std::thread& thread : threads) {
		thread.join();
	}
	const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - started
	).count();

	// --- aggregate ---
	struct Cell {
		uint32_t runs = 0;
		uint32_t survived30 = 0;
		uint32_t settled5y = 0;
	};
	std::vector<Cell> cells(5u * 3u);
	// A2：火种流亡者（3~5 人、无固定建筑）无法在本阶段跨过先遣队 15 人门槛，
	// 分聚落率只在三个殖民档位上统计（见 open_questions Q27）。
	std::vector<Cell> eligible(5u * 3u);
	uint32_t created_failures = 0;
	for (std::size_t index = 0; index < jobs.size(); ++index) {
		const Job& job = jobs[index];
		const GameResult& result = results[index];
		if (!result.created) {
			++created_failures;
			continue;
		}
		const std::size_t cell_index =
			static_cast<std::size_t>(job.domain) * 3u + static_cast<std::size_t>(job.difficulty);
		Cell& cell = cells[cell_index];
		++cell.runs;
		cell.survived30 += result.survived30 ? 1u : 0u;
		cell.settled5y += result.settled5y ? 1u : 0u;
		if (job.scale != Scale::EmberExiles) {
			Cell& agent_cell = eligible[cell_index];
			++agent_cell.runs;
			agent_cell.survived30 += result.survived30 ? 1u : 0u;
			agent_cell.settled5y += result.settled5y ? 1u : 0u;
		}
	}

	std::string report;
	report += "# 矩阵报告\n\n";
	report += "| 域 | 难度 | runs | 30 天存活率 | 5 年分聚落率 |\n| --- | --- | --- | --- | --- |\n";
	double worst_survival = 1.0;
	for (uint32_t domain = 0; domain < 5; ++domain) {
		for (uint32_t difficulty = 0; difficulty < 3; ++difficulty) {
			const Cell& cell = cells[domain * 3u + difficulty];
			const double survival = cell.runs == 0 ? 0.0 : static_cast<double>(cell.survived30) / cell.runs;
			const double settled = cell.runs == 0 ? 0.0 : static_cast<double>(cell.settled5y) / cell.runs;
			worst_survival = std::min(worst_survival, survival);
			report += std::format(
				"| {} | {} | {} | {:.1f}% | {:.1f}% |\n",
				domain_name(static_cast<Domain>(domain)),
				core::data::difficulty_def(static_cast<Difficulty>(difficulty)).name,
				cell.runs,
				survival * 100.0,
				settled * 100.0
			);
		}
	}
	report += std::format(
		"\n- 组合数: {}；创建失败: {}；线程: {}；墙钟: {} ms\n- 最差存活率: {:.1f}%\n",
		jobs.size(),
		created_failures,
		thread_count,
		elapsed_ms,
		worst_survival * 100.0
	);

	// A2 判定：按难度聚合 5 域 × 3 殖民档位（不含火种流亡者）。
	double a2_rates[3] = {0.0, 0.0, 0.0};
	for (uint32_t difficulty = 0; difficulty < 3; ++difficulty) {
		uint32_t runs = 0;
		uint32_t settled = 0;
		for (uint32_t domain = 0; domain < 5; ++domain) {
			const Cell& cell = eligible[domain * 3u + difficulty];
			runs += cell.runs;
			settled += cell.settled5y;
		}
		a2_rates[difficulty] = runs == 0 ? 0.0 : static_cast<double>(settled) / runs;
		const double threshold = difficulty < 2 ? 0.80 : 0.60;
		report += std::format(
			"- A2 settle rate difficulty={}: {:.1f}% (need {:.0f}%)\n",
			difficulty,
			a2_rates[difficulty] * 100.0,
			threshold * 100.0
		);
	}
	const bool a2_pass = a2_rates[0] >= 0.80 && a2_rates[1] >= 0.80 && a2_rates[2] >= 0.60;
	report += a2_pass ? "- A2 verdict: PASS\n" : "- A2 verdict: FAIL\n";
	std::print("{}", report);

	if (options.write_reports) {
		const std::filesystem::path report_dir = std::filesystem::path("build") / "reports";
		const std::filesystem::path archive_dir = std::filesystem::path("doc") / "chieftain" / "reports";
		(void)ensure_dir(report_dir);
		(void)ensure_dir(archive_dir);

		// raw CSV
		const std::filesystem::path csv_path = report_dir / (options.tag + ".csv");
		if (std::FILE* file = std::fopen(csv_path.string().c_str(), "wb")) {
			std::fprintf(file, "domain,scale,difficulty,seed,created,survived30,settled5y,days,humans,beasts,settlements,tech,deaths,births,raids,surges,tribulations\n");
			for (std::size_t index = 0; index < jobs.size(); ++index) {
				const Job& job = jobs[index];
				const GameResult& result = results[index];
				std::fprintf(
					file,
					"%u,%u,%u,%u,%d,%d,%d,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u\n",
					static_cast<unsigned>(job.domain),
					static_cast<unsigned>(job.scale),
					static_cast<unsigned>(job.difficulty),
					job.seed,
					result.created ? 1 : 0,
					result.survived30 ? 1 : 0,
					result.settled5y ? 1 : 0,
					result.days_run,
					result.humans_end,
					result.beasts_end,
					result.settlements_end,
					result.tech_count,
					result.deaths,
					result.births,
					result.raids,
					result.surges,
					result.tribulations
				);
			}
			std::fclose(file);
			std::println("[matrix] csv -> {}", csv_path.string());
		}
		// archived markdown summary
		const std::filesystem::path md_path = archive_dir / (options.tag + ".md");
		if (std::FILE* file = std::fopen(md_path.string().c_str(), "wb")) {
			std::fwrite(report.data(), 1, report.size(), file);
			std::fclose(file);
			std::println("[matrix] summary -> {}", md_path.string());
		}
	}

	if (options.days > 30 && options.bot) {
		for (uint32_t difficulty = 0; difficulty < 3; ++difficulty) {
			const double needed = difficulty < 2 ? 80.0 : 60.0;
			std::println(
				"[matrix] A2 difficulty={} settle rate {:.1f}% (need {:.0f}%)",
				difficulty,
				a2_rates[difficulty] * 100.0,
				needed
			);
		}
		const bool pass = a2_rates[0] >= 0.80 && a2_rates[1] >= 0.80 && a2_rates[2] >= 0.60;
		if (pass) {
			std::println("[matrix] A2 OK");
		} else {
			std::println(stderr, "[matrix] A2 FAILED");
		}
	}
	// A1 gate for a 30-day run (all difficulties must survive 100%).
	if (options.days <= 30 && options.bot) {
		if (worst_survival < 1.0) {
			std::println(stderr, "[matrix] A1 FAILED: worst 30-day survival {:.1f}% < 100%", worst_survival * 100.0);
			return 1;
		}
		std::println("[matrix] A1 OK: 30-day survival 100% across all cells");
	}
	return created_failures == 0 ? 0 : 1;
}

int run_a4(const A4Options& options) {
	using core::data::Difficulty;
	using core::data::Domain;

	struct Job {
		Domain domain{};
		uint32_t seed{};
	};
	std::vector<Job> jobs;
	for (uint32_t domain = 0; domain < 5; ++domain) {
		for (uint32_t seed = 0; seed < options.seeds; ++seed) {
			jobs.push_back(Job{.domain = static_cast<Domain>(domain), .seed = 5000u + seed * 7919u + domain * 131u});
		}
	}

	const uint32_t beast_target =
		static_cast<uint32_t>((300ull * options.size * options.size) / (192ull * 192ull));
	std::vector<GameResult> results(jobs.size());
	std::atomic<std::size_t> next{0};
	const uint32_t thread_count = std::max(1u, std::thread::hardware_concurrency());
	auto worker = [&]() {
		for (;;) {
			const std::size_t index = next.fetch_add(1);
			if (index >= jobs.size()) {
				return;
			}
			RunOptions run_options{};
			run_options.seed = jobs[index].seed;
			run_options.size = options.size;
			run_options.days = options.days;
			run_options.domain = jobs[index].domain;
			run_options.scale = core::data::Scale::SmallClan;
			run_options.difficulty = Difficulty::Standard;
			run_options.bot = true;
			run_options.tactical_battles = options.tactical_battles;
			results[index] = simulate(run_options);
		}
	};
	const auto started = std::chrono::steady_clock::now();
	std::vector<std::thread> threads;
	threads.reserve(thread_count);
	for (uint32_t index = 0; index < thread_count; ++index) {
		threads.emplace_back(worker);
	}
	for (std::thread& thread : threads) {
		thread.join();
	}
	const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - started
	).count();

	const uint32_t min_surges = std::max<uint32_t>(1u, options.days / 365u);
	std::string report = "# A4 百年长跑验收\n\n";
	report += "| 域 | seed | 人口 | 异兽 | 聚落(玩家) | 聚灵 | 天罚 | 判定 |\n| --- | --- | --- | --- | --- | --- | --- | --- |\n";
	uint32_t passed = 0;
	for (std::size_t index = 0; index < jobs.size(); ++index) {
		const GameResult& result = results[index];
		const bool humans_ok = result.humans_end > 0;
		const bool beasts_ok = result.beasts_end >= 1 &&
			result.beasts_end <= static_cast<uint32_t>(beast_target * 3u / 2u);
		const bool neighbors_ok = result.settlements_end > result.player_settlements;
		const bool surges_ok = result.surges >= min_surges;
		const bool tribulation_ok = result.tribulations > 0;
		const bool ok = result.created && humans_ok && beasts_ok && neighbors_ok && surges_ok &&
			tribulation_ok;
		passed += ok ? 1u : 0u;
		report += std::format(
			"| {} | {} | {} | {} | {}({}) | {} | {} | {} |\n",
			domain_name(jobs[index].domain),
			jobs[index].seed,
			result.humans_end,
			result.beasts_end,
			result.settlements_end,
			result.player_settlements,
			result.surges,
			result.tribulations,
			ok ? "PASS" : "FAIL"
		);
	}
	const bool all_pass = passed == jobs.size();
	report += std::format(
		"\n- 局数: {}；通过: {}；异兽目标上限: {}；聚灵下限/局: {}\n- 墙钟: {} ms（{} 线程）\n- A4 判定: {}\n",
		jobs.size(),
		passed,
		beast_target * 3u / 2u,
		min_surges,
		elapsed_ms,
		thread_count,
		all_pass ? "PASS" : "FAIL"
	);
	std::print("{}", report);
	if (options.write_reports) {
		const std::filesystem::path report_dir = std::filesystem::path("build") / "reports";
		const std::filesystem::path archive_dir = std::filesystem::path("doc") / "chieftain" / "reports";
		(void)ensure_dir(report_dir);
		(void)ensure_dir(archive_dir);
		if (std::FILE* file = std::fopen((archive_dir / (options.tag + ".md")).string().c_str(), "wb")) {
			std::fwrite(report.data(), 1, report.size(), file);
			std::fclose(file);
		}
		std::println("[a4] summary -> {}", (archive_dir / (options.tag + ".md")).string());
	}
	return all_pass ? 0 : 1;
}
int run_bench(const BenchOptions& options) {
	core::sim::StartConfig config = core::sim::make_start_config(
		core::data::Domain::FertilePlains,
		core::data::Scale::GreatMigration,
		777ull
	);
	config.width = options.size;
	config.height = options.size;
	config.extra_population = options.extra_population;

	auto created = core::sim::WorldSim::create(config);
	if (!created) {
		std::println(stderr, "[bench] create failed: {}", core::to_string(created.error()));
		return 1;
	}
	core::sim::WorldSim& sim = *created;
	// Warm-up
	sim.step(30);

	double best_ms = 1.0e9;
	for (uint32_t repeat = 0; repeat < options.repeats; ++repeat) {
		const auto started = std::chrono::steady_clock::now();
		sim.step(options.ticks);
		const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
			std::chrono::steady_clock::now() - started
		);
		const double ms_per_tick = static_cast<double>(elapsed.count()) / 1000.0 / options.ticks;
		best_ms = std::min(best_ms, ms_per_tick);
		std::println(
			"[bench] repeat={} humans={} beasts={} ms/tick={:.4f}",
			repeat,
			static_cast<uint32_t>(sim.humans().size()),
			static_cast<uint32_t>(sim.beasts().size()),
			ms_per_tick
		);
	}
	std::println("[bench] best ms/tick={:.4f} (target <= 1.0 ms/tick for A7)", best_ms);
	return 0; // A7 是软门禁：P1.8 只记录，P1.9 收紧
}

int run_idle(const MatrixOptions& options) {
	MatrixOptions idle = options;
	idle.bot = false;
	idle.tag = options.tag + "_idle";
	return run_matrix(idle);
}

namespace {

[[nodiscard]] std::string_view event_kind_label(core::sim::EventKind kind) noexcept {
	using core::sim::EventKind;
	switch (kind) {
		case EventKind::QiSurgeWarned: return "QiSurgeWarned";
		case EventKind::QiSurgeBurst: return "QiSurgeBurst";
		case EventKind::QiSurgeFaded: return "QiSurgeFaded";
		case EventKind::TribulationBegun: return "TribulationBegun";
		case EventKind::TribulationStruck: return "TribulationStruck";
		case EventKind::TribulationResolved: return "TribulationResolved";
		case EventKind::BeastRaid: return "BeastRaid";
		case EventKind::BeastSlain: return "BeastSlain";
		case EventKind::HuntResolved: return "HuntResolved";
		case EventKind::CombatResolved: return "CombatResolved";
		case EventKind::SettlementFounded: return "SettlementFounded";
		case EventKind::TerritoryGrown: return "TerritoryGrown";
		case EventKind::BuildingCompleted: return "BuildingCompleted";
		case EventKind::ImprovementBuilt: return "ImprovementBuilt";
		case EventKind::TechResearched: return "TechResearched";
		case EventKind::EurekaTriggered: return "EurekaTriggered";
		case EventKind::SpiritVeinDiscovered: return "SpiritVeinDiscovered";
		case EventKind::Birth: return "Birth";
		case EventKind::Death: return "Death";
		case EventKind::Starvation: return "Starvation";
		case EventKind::Injured: return "Injured";
		case EventKind::TraitMutated: return "TraitMutated";
		case EventKind::VanguardFormed: return "VanguardFormed";
		case EventKind::VanguardArrived: return "VanguardArrived";
		case EventKind::VanguardSettled: return "VanguardSettled";
		case EventKind::VanguardLost: return "VanguardLost";
		default: return "Event";
	}
}

struct ChronicleEventItem {
	core::sim::EventKind kind{core::sim::EventKind::None};
	uint32_t entity_id{0};
	int32_t value{0};
};

} // namespace

int run_chronicle(const ChronicleOptions& options) {
	core::data::Scale scale = core::data::Scale::SmallClan;
	uint16_t base_pop = 15;
	uint16_t extra_pop = 0;
	const uint16_t requested_pop = options.population < 3 ? 3 : options.population;
	if (requested_pop <= 5) {
		scale = core::data::Scale::EmberExiles;
		base_pop = requested_pop;
	} else if (requested_pop < 12) {
		scale = core::data::Scale::EmberExiles;
		base_pop = 5;
		extra_pop = static_cast<uint16_t>(requested_pop - 5);
	} else if (requested_pop <= 15) {
		scale = core::data::Scale::SmallClan;
		base_pop = requested_pop;
	} else if (requested_pop < 30) {
		scale = core::data::Scale::SmallClan;
		base_pop = 15;
		extra_pop = static_cast<uint16_t>(requested_pop - 15);
	} else if (requested_pop <= 35) {
		scale = core::data::Scale::MediumTribe;
		base_pop = requested_pop;
	} else if (requested_pop < 50) {
		scale = core::data::Scale::MediumTribe;
		base_pop = 35;
		extra_pop = static_cast<uint16_t>(requested_pop - 35);
	} else {
		scale = core::data::Scale::GreatMigration;
		base_pop = 50;
		extra_pop = static_cast<uint16_t>(requested_pop - 50);
	}

	core::sim::StartConfig config = core::sim::make_start_config(options.domain, scale, options.seed);
	config.width = options.size;
	config.height = options.size;
	config.population = base_pop;
	config.extra_population = extra_pop;
	config.difficulty = options.difficulty;

	auto created = core::sim::WorldSim::create(config);
	if (!created) {
		std::println(stderr, "[chronicle] create failed: {}", core::to_string(created.error()));
		return 1;
	}
	core::sim::WorldSim& sim = *created;

	std::optional<LeaderBot> bot;
	if (options.bot) {
		bot.emplace(options.domain);
		bot->apply_opening(sim);
	}

	const auto started = std::chrono::steady_clock::now();
	uint32_t min_pop = UINT32_MAX;
	uint32_t max_pop = 0;
	uint16_t peak_gen = 1;
	uint32_t total_days = 0;

	for (uint32_t year = 1; year <= options.years; ++year) {
		std::array<ChronicleEventItem, 3> latest{};
		std::size_t latest_count = 0;

		for (uint32_t day = 0; day < core::world::TICKS_PER_YEAR; ++day) {
			if (bot.has_value()) {
				bot->tick(sim, total_days);
			}
			sim.step(1);
			++total_days;

			for (const core::sim::Event& event : sim.events().events()) {
				if (event.kind == core::sim::EventKind::None ||
					event.kind == core::sim::EventKind::CommandAccepted ||
					event.kind == core::sim::EventKind::CommandRejected) {
					continue;
				}
				const ChronicleEventItem item{
					.kind = event.kind,
					.entity_id = event.primary.index,
					.value = event.value,
				};
				if (latest_count < 3) {
					latest[latest_count] = item;
					++latest_count;
				} else {
					latest[0] = latest[1];
					latest[1] = latest[2];
					latest[2] = item;
				}
			}
		}

		const core::sim::SimStats st = sim.stats();
		min_pop = std::min(min_pop, st.humans);
		max_pop = std::max(max_pop, st.humans);
		peak_gen = std::max(peak_gen, st.max_generation);

		std::string events_text;
		if (latest_count == 0) {
			events_text = "None";
		} else {
			for (std::size_t i = 0; i < latest_count; ++i) {
				if (i > 0) {
					events_text += ", ";
				}
				events_text += std::format(
					"{}(#{})",
					event_kind_label(latest[i].kind),
					latest[i].entity_id
				);
			}
		}

		std::println(
			"Year {:4d} | Pop: {:4d} | MaxGen: {:3d} | Faith: {:9.1f} | Events: {}",
			year,
			st.humans,
			st.max_generation,
			st.faith_total,
			events_text
		);
	}

	const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::steady_clock::now() - started
	);
	const core::sim::SimStats final_st = sim.stats();
	const bool pass = final_st.humans > 0 && max_pop < 5000 && peak_gen >= 5;

	std::println(
		"[chronicle] summary: years={} size={}x{} seed={} elapsed={:.2f}s "
		"final_pop={} min_pop={} max_pop={} peak_gen={} final_faith={:.1f} VERDICT: {}",
		options.years,
		options.size,
		options.size,
		options.seed,
		static_cast<double>(elapsed.count()) / 1000.0,
		final_st.humans,
		min_pop == UINT32_MAX ? 0u : min_pop,
		max_pop,
		peak_gen,
		final_st.faith_total,
		pass ? "PASS" : "FAIL"
	);
	return pass ? 0 : 1;
}

} // namespace cli
