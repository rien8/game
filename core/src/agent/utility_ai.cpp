// Utility AI 打分器实现（P1.3）。打分公式与状态语义见 agent/utility_ai.h 顶部注释。

#include "agent/utility_ai.h"

#include "base/rng.h"
#include "data/species_defs.h"
#include "world/map_types.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

namespace core::agent {

namespace {

// ---------------------------------------------------------------------------
// 打分常量（P1.3 初始平衡值；全部整数，见头文件"打分公式"注释）
// ---------------------------------------------------------------------------

// 需求分
inline constexpr int32_t FORAGE_NEED = 300;      // 采集：每日口粮基线需求
inline constexpr int32_t HUNT_NEED = 260;        // 狩猎：肉食需求（略低于采集，因为更危险）
inline constexpr int32_t GUARD_NEED = 120;       // 守卫
inline constexpr int32_t PATROL_NEED = 100;      // 巡逻
inline constexpr int32_t SOCIALIZE_NEED = 150;   // 社交
inline constexpr int32_t RETURN_HOME_NEED_PER_TILE = 40;
inline constexpr int32_t RETURN_HOME_NEED_CAP = 400;
inline constexpr int32_t RETURN_HOME_TRIGGER_DISTANCE = 4;

// 安全分
inline constexpr int32_t FLEE_TRIGGER_RADIUS = 6;   // 凶兽进入该半径才考虑逃跑
inline constexpr int32_t FLEE_SAFETY = 6000;        // 逃跑的"保命"分量：压过一切普通需求
inline constexpr int32_t THREAT_RADIUS = 12;        // 威胁感知半径
inline constexpr int32_t THREAT_PRESSURE_PER_TILE = 100;
inline constexpr int32_t THREAT_PRESSURE_MAX = 1200;
inline constexpr int32_t HUNT_MIN_HP_RATIO = 500;   // 半血以下不主动狩猎
inline constexpr int32_t BLIGHT_SAFETY_PER_POINT = 6;      // 目标格每 1 点煞气 -6 安全分
inline constexpr int32_t BLIGHT_DOMAIN_SAFETY_PENALTY = 300; // 瘴渊域整域更危险

// 路程分
inline constexpr int32_t PROXIMITY_PER_TILE = 20;
inline constexpr int32_t PROXIMITY_CAP = 2000;

// 候选生成
inline constexpr int32_t FORAGE_SCAN_RADIUS = 6;
inline constexpr int32_t FORAGE_SCAN_STEP = 2;
inline constexpr std::size_t FORAGE_OPTION_COUNT = 3; // 采集备选：被占坑时可改去次优格
inline constexpr std::size_t MAX_CANDIDATES = 10;
inline constexpr int32_t MAX_DISTANCE = 1'000'000;

// 参与决策的周边信息（一次计算，所有候选共享；避免每个候选重复扫描 span）。
struct DecisionContext {
	DerivedStats stats{};
	int32_t max_hp{1};
	int32_t hp{};
	int32_t hp_ratio{1000}; // 0..1000
	int32_t injury{};       // 1000 - hp_ratio
	int32_t threat_distance{MAX_DISTANCE};
	TilePos threat_pos{};
	int32_t threat_pressure{}; // 已按 difficulty_beast_power 缩放
	int32_t nearest_human_distance{MAX_DISTANCE};
	TilePos nearest_human_pos{};
	int32_t home_distance{};
	// 家格的环境惩罚缓存：休息/守卫/巡逻/归巢都以 home 为目标，避免每候选重查地图。
	int32_t home_blight{};
	int32_t home_domain_penalty{};
};

struct CandidateIntent {
	IntentKind kind{};
	TilePos target{};
	EntityRef target_entity{};
};

struct CandidateBuffer {
	std::array<CandidateIntent, MAX_CANDIDATES> items{};
	std::size_t count = 0;

	void push(IntentKind kind, TilePos target, EntityRef entity) noexcept {
		if (count >= items.size()) {
			return; // 候选上限是编译期常量，正常不会触发
		}
		items[count] = CandidateIntent{.kind = kind, .target = target, .target_entity = entity};
		++count;
	}
};

struct ForageOption {
	TilePos pos{};
	int32_t value = 0; // 越大越好
};

[[nodiscard]] constexpr std::size_t reservation_hash(uint64_t key) noexcept {
	return static_cast<std::size_t>(splitmix64_mix(key));
}

[[nodiscard]] int32_t blight_penalty_at(const AiWorldView& view, TilePos pos) noexcept {
	if (view.map == nullptr) {
		return 0;
	}
	const int32_t width = static_cast<int32_t>(view.map->width());
	const int32_t height = static_cast<int32_t>(view.map->height());
	if (!tile_in_bounds(pos, width, height)) {
		return 0;
	}
	const core::world::MapTile& tile = view.map->tile_at(pos.x, pos.y);
	if (!(tile.blight > 0.0f)) {
		return 0;
	}
	int32_t blight = static_cast<int32_t>(tile.blight);
	if (blight > 100) {
		blight = 100;
	}
	return blight * BLIGHT_SAFETY_PER_POINT;
}

[[nodiscard]] int32_t domain_penalty_at(const AiWorldView& view, TilePos pos) noexcept {
	if (view.layout == nullptr || !view.layout->valid() || !view.layout->in_bounds(pos)) {
		return 0;
	}
	if (view.layout->domain_at(pos) != core::data::Domain::BlightWaste) {
		return 0;
	}
	return BLIGHT_DOMAIN_SAFETY_PENALTY;
}

// 狩猎目标阶位带来的风险：祥兽 0，凶兽 300，妖王 1200，灾厄 2400。
[[nodiscard]] int32_t hunt_tier_penalty(const AiWorldView& view, EntityRef entity) noexcept {
	if (!entity.valid() || entity.kind != EntityKind::Beast) {
		return 0;
	}
	for (const Beast& beast : view.nearby_beasts) {
		if (!beast.alive || EntityRef::beast(beast.id) != entity) {
			continue;
		}
		switch (core::data::species_def(beast.species).tier) {
			case core::data::BeastTier::Auspicious: return 0;
			case core::data::BeastTier::Fierce: return 300;
			case core::data::BeastTier::YaoKing: return 1200;
			case core::data::BeastTier::Calamity: return 2400;
			case core::data::BeastTier::Count: return 0;
		}
	}
	return 0;
}

[[nodiscard]] const Beast* nearest_alive_beast(const AiWorldView& view, TilePos from) noexcept {
	const Beast* nearest = nullptr;
	int32_t nearest_distance = MAX_DISTANCE;
	for (const Beast& beast : view.nearby_beasts) {
		if (!beast.alive) {
			continue;
		}
		const int32_t distance = tile_chebyshev(from, beast.pos);
		if (distance < nearest_distance) {
			nearest_distance = distance;
			nearest = &beast;
		}
	}
	return nearest;
}

// need_neighbors == false 时跳过"最近其他族人"扫描：承诺期只做单候选打分，
// 用不到社交目标，省掉一圈 span 距离计算（1500 人规模下的主要省时点）。
[[nodiscard]] DecisionContext make_context(const Human& human, const AiWorldView& view, bool need_neighbors) noexcept {
	DecisionContext ctx{};
	ctx.stats = human_stats(human);
	ctx.max_hp = ctx.stats.max_hp > 0 ? ctx.stats.max_hp : 1;
	ctx.hp = human.hp < 0 ? 0 : (human.hp > ctx.max_hp ? ctx.max_hp : human.hp);
	ctx.hp_ratio = static_cast<int32_t>((static_cast<int64_t>(ctx.hp) * 1000) / ctx.max_hp);
	ctx.injury = 1000 - ctx.hp_ratio;

	for (const Beast& beast : view.nearby_beasts) {
		if (!beast.alive || !is_predator(beast.species)) {
			continue;
		}
		const int32_t distance = tile_chebyshev(human.pos, beast.pos);
		if (distance < ctx.threat_distance) {
			ctx.threat_distance = distance;
			ctx.threat_pos = beast.pos;
		}
	}
	if (ctx.threat_distance < THREAT_RADIUS) {
		int32_t pressure = (THREAT_RADIUS - ctx.threat_distance) * THREAT_PRESSURE_PER_TILE;
		if (pressure > THREAT_PRESSURE_MAX) {
			pressure = THREAT_PRESSURE_MAX;
		}
		pressure = apply_per_mille_32(pressure, view.difficulty_beast_power);
		ctx.threat_pressure = pressure > 0 ? pressure : 0;
	}

	if (need_neighbors) {
		for (const Human& other : view.nearby_humans) {
			if (!other.alive || other.id == human.id) {
				continue;
			}
			const int32_t distance = tile_chebyshev(human.pos, other.pos);
			if (distance < ctx.nearest_human_distance) {
				ctx.nearest_human_distance = distance;
				ctx.nearest_human_pos = other.pos;
			}
		}
	}

	ctx.home_distance = tile_chebyshev(human.pos, view.home);
	ctx.home_blight = blight_penalty_at(view, view.home);
	ctx.home_domain_penalty = domain_penalty_at(view, view.home);
	return ctx;
}

// 逃跑方向：8 邻域里"离威胁最远、同时不太远离家"的一格。
[[nodiscard]] TilePos choose_escape_tile(const Human& human, const AiWorldView& view, const DecisionContext& ctx) noexcept {
	TilePos best = human.pos;
	int32_t best_score = std::numeric_limits<int32_t>::min();
	for (const TilePos& direction : TILE_NEIGHBORS8) {
		const TilePos candidate = tile_add(human.pos, direction);
		if (view.map != nullptr) {
			const int32_t width = static_cast<int32_t>(view.map->width());
			const int32_t height = static_cast<int32_t>(view.map->height());
			if (!tile_in_bounds(candidate, width, height)) {
				continue;
			}
			if (view.map->tile_at(candidate.x, candidate.y).biome == core::world::Biome::Water) {
				continue;
			}
		}
		const int32_t away = tile_manhattan(candidate, ctx.threat_pos);
		const int32_t to_home = tile_manhattan(candidate, view.home);
		const int32_t score = away * 10 - to_home * 4;
		if (score > best_score) {
			best_score = score;
			best = candidate;
		}
	}
	return best;
}

// 巡逻点：以家为锚，按 (tick + id) 轮换 4 个基本方向走 3 格；无地图时退化为家。
[[nodiscard]] TilePos choose_patrol_tile(const Human& human, const AiWorldView& view) noexcept {
	if (view.map == nullptr || view.map->width() == 0 || view.map->height() == 0) {
		return view.home;
	}
	const std::size_t direction_index =
		static_cast<std::size_t>((view.tick + human.id.raw()) % static_cast<uint32_t>(TILE_CARDINALS.size()));
	TilePos tile = tile_add(view.home, tile_scale(TILE_CARDINALS[direction_index], 3));
	const int32_t max_x = static_cast<int32_t>(view.map->width()) - 1;
	const int32_t max_y = static_cast<int32_t>(view.map->height()) - 1;
	tile.x = tile.x < 0 ? 0 : (tile.x > max_x ? max_x : tile.x);
	tile.y = tile.y < 0 ? 0 : (tile.y > max_y ? max_y : tile.y);
	return tile;
}

// 采集候选：扫描半径内食物最多的前 N 格（草食 + 肉食 - 煞气惩罚）。
// 前 N 格用于"被他人预约占坑时改去次优格"；map 为空或全水时退化到 home。
[[nodiscard]] std::size_t find_forage_options(
	const AiWorldView& view,
	TilePos from,
	std::array<TilePos, FORAGE_OPTION_COUNT>& out
) noexcept {
	if (view.map == nullptr) {
		out[0] = view.home;
		return 1;
	}
	const int32_t width = static_cast<int32_t>(view.map->width());
	const int32_t height = static_cast<int32_t>(view.map->height());
	if (width <= 0 || height <= 0) {
		out[0] = view.home;
		return 1;
	}

	std::array<ForageOption, FORAGE_OPTION_COUNT> best{};
	std::size_t count = 0;
	const std::span<const core::world::MapTile> tiles = view.map->tiles();

	for (int32_t dy = -FORAGE_SCAN_RADIUS; dy <= FORAGE_SCAN_RADIUS; dy += FORAGE_SCAN_STEP) {
		for (int32_t dx = -FORAGE_SCAN_RADIUS; dx <= FORAGE_SCAN_RADIUS; dx += FORAGE_SCAN_STEP) {
			const TilePos pos{.x = from.x + dx, .y = from.y + dy};
			if (!tile_in_bounds(pos, width, height)) {
				continue;
			}
			const std::size_t index = static_cast<std::size_t>(pos.y) * view.map->width()
				+ static_cast<std::size_t>(pos.x);
			if (index >= tiles.size()) {
				continue;
			}
			const core::world::MapTile& tile = tiles[index];
			if (tile.biome == core::world::Biome::Water) {
				continue;
			}
			const int32_t food = static_cast<int32_t>(tile.herb_food * 8.0f)
				+ static_cast<int32_t>(tile.meat_food * 11.0f);
			const int32_t blight = tile.blight > 0.0f ? static_cast<int32_t>(tile.blight) : 0;
			const int32_t value = food - blight * 4;

			if (count == FORAGE_OPTION_COUNT && value <= best[FORAGE_OPTION_COUNT - 1].value) {
				continue;
			}
			const std::size_t limit = count < FORAGE_OPTION_COUNT ? count : FORAGE_OPTION_COUNT - 1;
			std::size_t insert_at = limit;
			while (insert_at > 0 && best[insert_at - 1].value < value) {
				best[insert_at] = best[insert_at - 1];
				--insert_at;
			}
			best[insert_at] = ForageOption{.pos = pos, .value = value};
			if (count < FORAGE_OPTION_COUNT) {
				++count;
			}
		}
	}

	if (count == 0) {
		out[0] = view.home;
		return 1;
	}
	for (std::size_t i = 0; i < count; ++i) {
		out[i] = best[i].pos;
	}
	return count;
}

[[nodiscard]] int32_t rest_need(const Human& human, const DecisionContext& ctx) noexcept {
	int32_t need = ctx.injury;
	switch (human.health) {
		case HealthState::Injured: need += 120; break;
		case HealthState::Wounded: need += 260; break;
		case HealthState::Incapacitated: need += 500; break;
		default: break; // Healthy / Dead / Count：不额外加
	}
	return need;
}

[[nodiscard]] int32_t return_home_need(const DecisionContext& ctx) noexcept {
	const int32_t need = ctx.home_distance * RETURN_HOME_NEED_PER_TILE;
	return need > RETURN_HOME_NEED_CAP ? RETURN_HOME_NEED_CAP : need;
}

// 单个候选的 need/safety/proximity（不含 wait_penalty：协同项由 UtilityAi 统一加）。
[[nodiscard]] AiScoreBreakdown score_candidate(
	const Human& human,
	const AiWorldView& view,
	const DecisionContext& ctx,
	IntentKind kind,
	TilePos target,
	EntityRef target_entity
) noexcept {
	AiScoreBreakdown scores{};
	const bool targets_home = target == view.home;
	const int32_t blight = targets_home ? ctx.home_blight : blight_penalty_at(view, target);
	const int32_t domain = targets_home ? ctx.home_domain_penalty : domain_penalty_at(view, target);

	switch (kind) {
		case IntentKind::Idle:
			scores.safety = -(ctx.threat_pressure / 4);
			break;
		case IntentKind::Forage:
			scores.need = FORAGE_NEED + ctx.injury / 5;
			scores.safety = -ctx.threat_pressure - blight - domain;
			break;
		case IntentKind::Hunt:
			scores.need = ctx.hp_ratio >= HUNT_MIN_HP_RATIO ? HUNT_NEED : 0;
			scores.safety = -(ctx.threat_pressure * 3 / 2) - ctx.injury - hunt_tier_penalty(view, target_entity);
			break;
		case IntentKind::Flee:
			scores.safety = ctx.threat_distance <= FLEE_TRIGGER_RADIUS ? FLEE_SAFETY + ctx.threat_pressure : 0;
			break;
		case IntentKind::Guard:
			scores.need = GUARD_NEED + ctx.threat_pressure / 2;
			scores.safety = -blight - domain;
			break;
		case IntentKind::Rest:
			scores.need = rest_need(human, ctx);
			scores.safety = -(ctx.threat_pressure / 4) - blight - domain;
			break;
		case IntentKind::Socialize:
			scores.need = SOCIALIZE_NEED;
			scores.safety = -ctx.threat_pressure - blight - domain;
			break;
		case IntentKind::Patrol:
			scores.need = PATROL_NEED;
			scores.safety = -(ctx.threat_pressure / 2) - blight - domain;
			break;
		case IntentKind::ReturnHome:
			scores.need = return_home_need(ctx);
			scores.safety = -(ctx.threat_pressure / 4) - domain;
			break;
		case IntentKind::Build:
		case IntentKind::TendField:
		case IntentKind::Research:
		case IntentKind::MoveTo:
		case IntentKind::Count:
			// Phase 1 的 Utility AI 不生成这些意图（由 tribe / 命令系统下达）；
			// 承诺期兜底打分时保持 0 分项，保证行为可解释。
			break;
	}

	if (human.intent.kind == kind && human.intent.target == target) {
		scores.need += AI_INERTIA_BONUS;
	}

	const int32_t distance = tile_chebyshev(human.pos, target);
	const int32_t raw_proximity = distance * PROXIMITY_PER_TILE;
	scores.proximity = raw_proximity > PROXIMITY_CAP ? -PROXIMITY_CAP : -raw_proximity;
	scores.total = scores.need + scores.safety + scores.proximity;
	return scores;
}

[[nodiscard]] CandidateBuffer build_candidates(
	const Human& human,
	const AiWorldView& view,
	const DecisionContext& ctx
) noexcept {
	CandidateBuffer out{};

	// 1) 逃跑：凶兽贴脸时最高优先级候选（安全分量压倒普通需求）。
	if (ctx.threat_distance <= FLEE_TRIGGER_RADIUS) {
		out.push(IntentKind::Flee, choose_escape_tile(human, view, ctx), EntityRef{});
	}

	// 2) 狩猎：附近有活兽且未半血以下。
	const Beast* hunt_target = nearest_alive_beast(view, human.pos);
	if (hunt_target != nullptr && ctx.hp_ratio >= HUNT_MIN_HP_RATIO) {
		out.push(IntentKind::Hunt, hunt_target->pos, EntityRef::beast(hunt_target->id));
	}

	// 3) 采集：最多 FORAGE_OPTION_COUNT 个备选格（预约冲突时可去次优格）。
	std::array<TilePos, FORAGE_OPTION_COUNT> forage{};
	const std::size_t forage_count = find_forage_options(view, human.pos, forage);
	for (std::size_t i = 0; i < forage_count; ++i) {
		out.push(IntentKind::Forage, forage[i], EntityRef{});
	}

	// 4) 休息 / 守卫 / 巡逻：都以家为锚点。
	out.push(IntentKind::Rest, view.home, EntityRef{});
	out.push(IntentKind::Guard, view.home, EntityRef{});
	out.push(IntentKind::Patrol, choose_patrol_tile(human, view), EntityRef{});

	// 5) 社交：附近有其他活人时向最近者靠拢。
	if (ctx.nearest_human_distance < MAX_DISTANCE) {
		out.push(IntentKind::Socialize, ctx.nearest_human_pos, EntityRef{});
	}

	// 6) 归巢：离家太远才生成，避免和休息/守卫抢同一批候选。
	if (ctx.home_distance > RETURN_HOME_TRIGGER_DISTANCE) {
		out.push(IntentKind::ReturnHome, view.home, EntityRef{});
	}

	return out;
}

} // namespace

UtilityAi::UtilityAi(AiTuning tuning) noexcept : m_tuning(tuning) {}

void UtilityAi::begin_tick(Ticks tick) noexcept {
	advance_clock(tick);
}

AiDecision UtilityAi::decide(const Human& human, const AiWorldView& view) noexcept {
	advance_clock(view.tick);

	// 死者不再决策：返回 Idle，且不产生任何预约。
	if (!human.alive) {
		IntentState intent{};
		intent.kind = IntentKind::Idle;
		intent.target = human.pos;
		intent.committed_until = view.tick + m_tuning.commit_ticks;
		return AiDecision{.intent = intent, .scores = AiScoreBreakdown{}};
	}

	// 临时黑名单熔断：只返回 Idle 安全动作，并把惩罚写进分数（可观测）。
	if (is_blacklisted(human.id)) {
		const int32_t penalty = -m_tuning.blacklist_penalty;
		IntentState intent{};
		intent.kind = IntentKind::Idle;
		intent.target = human.pos;
		intent.committed_until = view.tick + m_tuning.commit_ticks;
		intent.timeout_count = actor_timeout_count(human.id);
		return AiDecision{
			.intent = intent,
			.scores = AiScoreBreakdown{
				.need = 0,
				.safety = 0,
				.proximity = 0,
				.wait_penalty = penalty,
				.total = penalty,
			},
		};
	}

	// 承诺期：不换目标。当前意图仍续租目标格，防止承诺期内被他人抢坑。
	if (human.intent.committed_until > view.tick) {
		const DecisionContext ctx = make_context(human, view, false);
		AiScoreBreakdown scores =
			score_candidate(human, view, ctx, human.intent.kind, human.intent.target, human.intent.target_entity);
		if (human.intent.kind != IntentKind::Idle) {
			scores.wait_penalty = reservation_penalty_for(human.intent.target, human.id);
			scores.total += scores.wait_penalty;
			register_reservation(human.intent.target, human.id, view.tick);
		}
		return AiDecision{.intent = human.intent, .scores = scores};
	}

	const DecisionContext candidate_ctx = make_context(human, view, true);
	const CandidateBuffer candidates = build_candidates(human, view, candidate_ctx);
	if (candidates.count == 0) {
		IntentState intent{};
		intent.kind = IntentKind::Idle;
		intent.target = human.pos;
		intent.committed_until = view.tick + m_tuning.commit_ticks;
		intent.timeout_count = actor_timeout_count(human.id);
		return AiDecision{.intent = intent, .scores = AiScoreBreakdown{}};
	}

	// 取总分最高；严格大于保证平手时保持候选顺序（确定性）。
	std::size_t best_index = 0;
	AiScoreBreakdown best_scores{};
	for (std::size_t i = 0; i < candidates.count; ++i) {
		const CandidateIntent& candidate = candidates.items[i];
		AiScoreBreakdown scores =
			score_candidate(human, view, candidate_ctx, candidate.kind, candidate.target, candidate.target_entity);
		scores.wait_penalty = reservation_penalty_for(candidate.target, human.id);
		scores.total += scores.wait_penalty;
		if (i == 0 || scores.total > best_scores.total) {
			best_index = i;
			best_scores = scores;
		}
	}

	const CandidateIntent& best = candidates.items[best_index];
	IntentState intent{};
	intent.kind = best.kind;
	intent.target = best.target;
	intent.target_entity = best.target_entity;
	intent.committed_until = view.tick + m_tuning.commit_ticks;
	intent.timeout_count = actor_timeout_count(human.id);
	register_reservation(best.target, human.id, view.tick);
	return AiDecision{.intent = intent, .scores = best_scores};
}

void UtilityAi::report_action_result(HumanId id, bool succeeded, Ticks tick) noexcept {
	advance_clock(tick);
	if (!id.valid()) {
		return;
	}
	ActorState* actor = find_actor(id);
	if (actor == nullptr) {
		if (succeeded) {
			return; // 从没失败过的个体不必建表
		}
		actor = add_actor(id);
		if (actor == nullptr) {
			return; // 表满：丢弃记录（预约/超时是软约束，不影响合法性）
		}
	}
	if (succeeded) {
		actor->timeouts = 0; // 连续超时中断；黑名单仍只靠过期解除
		return;
	}
	if (actor->timeouts < std::numeric_limits<uint8_t>::max()) {
		++actor->timeouts;
	}
	actor->last_report_tick = tick;
	if (actor->timeouts >= m_tuning.max_timeouts) {
		actor->timeouts = 0;
		actor->blacklisted_until = tick + m_tuning.blacklist_ticks;
	}
}

bool UtilityAi::is_reserved(TilePos pos) const noexcept {
	const uint64_t key = tile_pack(pos);
	const std::size_t mask = AI_RESERVATION_CAPACITY - 1;
	std::size_t index = reservation_hash(key) & mask;
	for (std::size_t probe = 0; probe < AI_RESERVATION_CAPACITY; ++probe) {
		const ReservationSlot& slot = m_reservations[index];
		if (slot.expires_at == 0) {
			return false;
		}
		if (slot.pos_key == key) {
			return slot.expires_at > m_tick;
		}
		index = (index + 1) & mask;
	}
	return false;
}

uint32_t UtilityAi::reserved_count() const noexcept {
	uint32_t count = 0;
	for (const ReservationSlot& slot : m_reservations) {
		if (slot.expires_at > m_tick) {
			++count;
		}
	}
	return count;
}

bool UtilityAi::is_blacklisted(HumanId id) const noexcept {
	const ActorState* actor = find_actor(id);
	return actor != nullptr && actor->blacklisted_until > m_tick;
}

void UtilityAi::advance_clock(Ticks tick) noexcept {
	if (tick <= m_tick) {
		return;
	}
	m_tick = tick;
	purge_reservations();
	purge_actors();
}

void UtilityAi::purge_reservations() noexcept {
	std::array<ReservationSlot, AI_RESERVATION_CAPACITY> live{};
	std::size_t live_count = 0;
	for (const ReservationSlot& slot : m_reservations) {
		if (slot.expires_at > m_tick) {
			live[live_count] = slot;
			++live_count;
		}
	}
	m_reservations.fill(ReservationSlot{});
	const std::size_t mask = AI_RESERVATION_CAPACITY - 1;
	for (std::size_t i = 0; i < live_count; ++i) {
		std::size_t index = reservation_hash(live[i].pos_key) & mask;
		for (std::size_t probe = 0; probe < AI_RESERVATION_CAPACITY; ++probe) {
			if (m_reservations[index].expires_at == 0) {
				m_reservations[index] = live[i];
				break;
			}
			index = (index + 1) & mask;
		}
	}
}

void UtilityAi::purge_actors() noexcept {
	const Ticks streak_window = m_tuning.action_timeout_ticks * 2u;
	uint32_t write = 0;
	for (uint32_t read = 0; read < m_actor_count; ++read) {
		const ActorState& actor = m_actors[read];
		const bool blacklisted = actor.blacklisted_until > m_tick;
		// "连续超时"只在 2 倍行动超时窗口内累计；长期不再失败就视为中断（条目可回收）。
		const bool streak_alive = actor.timeouts > 0
			&& (m_tick < actor.last_report_tick || m_tick - actor.last_report_tick <= streak_window);
		if (!blacklisted && !streak_alive) {
			continue;
		}
		if (write != read) {
			m_actors[write] = actor;
		}
		++write;
	}
	m_actor_count = write;
}

void UtilityAi::register_reservation(TilePos pos, HumanId owner, Ticks tick) noexcept {
	if (m_tuning.reservation_ticks == 0 || !owner.valid()) {
		return;
	}
	const uint64_t key = tile_pack(pos);
	const Ticks expires_at = tick + m_tuning.reservation_ticks;
	const std::size_t mask = AI_RESERVATION_CAPACITY - 1;
	std::size_t index = reservation_hash(key) & mask;
	for (std::size_t probe = 0; probe < AI_RESERVATION_CAPACITY; ++probe) {
		ReservationSlot& slot = m_reservations[index];
		if (slot.expires_at == 0 || slot.expires_at <= m_tick) {
			slot = ReservationSlot{.pos_key = key, .owner = owner, .expires_at = expires_at};
			return;
		}
		if (slot.pos_key == key) {
			if (slot.owner == owner) {
				slot.expires_at = expires_at; // 同一持有者续租
			}
			return; // 先到先得：他人已占坑则本人不抢
		}
		index = (index + 1) & mask;
	}
	// 表满：放弃登记。预约是软约束，缺失只会让别的个体少一点避让。
}

int32_t UtilityAi::reservation_penalty_for(TilePos pos, HumanId self) const noexcept {
	const uint64_t key = tile_pack(pos);
	const std::size_t mask = AI_RESERVATION_CAPACITY - 1;
	std::size_t index = reservation_hash(key) & mask;
	for (std::size_t probe = 0; probe < AI_RESERVATION_CAPACITY; ++probe) {
		const ReservationSlot& slot = m_reservations[index];
		if (slot.expires_at == 0) {
			return 0;
		}
		if (slot.pos_key == key) {
			if (slot.expires_at <= m_tick || slot.owner == self) {
				return 0; // 过期租约 / 自己的租约不构成冲突
			}
			return -AI_RESERVATION_PENALTY;
		}
		index = (index + 1) & mask;
	}
	return 0;
}

UtilityAi::ActorState* UtilityAi::find_actor(HumanId id) noexcept {
	for (uint32_t i = 0; i < m_actor_count; ++i) {
		if (m_actors[i].id == id) {
			return &m_actors[i];
		}
	}
	return nullptr;
}

const UtilityAi::ActorState* UtilityAi::find_actor(HumanId id) const noexcept {
	for (uint32_t i = 0; i < m_actor_count; ++i) {
		if (m_actors[i].id == id) {
			return &m_actors[i];
		}
	}
	return nullptr;
}

UtilityAi::ActorState* UtilityAi::add_actor(HumanId id) noexcept {
	if (m_actor_count >= static_cast<uint32_t>(m_actors.size())) {
		return nullptr;
	}
	ActorState& actor = m_actors[m_actor_count];
	actor = ActorState{.id = id, .timeouts = 0, .blacklisted_until = 0, .last_report_tick = m_tick};
	++m_actor_count;
	return &actor;
}

uint8_t UtilityAi::actor_timeout_count(HumanId id) const noexcept {
	const ActorState* actor = find_actor(id);
	return actor == nullptr ? 0 : actor->timeouts;
}

} // namespace core::agent
