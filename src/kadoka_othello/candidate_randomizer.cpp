#include "kadoka_othello/candidate_randomizer.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/seed_context.hpp"

namespace kadoka::othello::randomizer {
namespace {

// 数値を正準な書式にする。同じ値なら必ず同じ文字列になる
std::string format_number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.17g", value);
    return std::string(buffer);
}

// profile 名の文字を英数字と _ . - だけに制限する（fingerprint の区切り文字と衝突させないため）
bool is_valid_profile_id(std::string_view id) {
    if (id.empty()) return false;
    for (char c : id) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
                        c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

// 方式の名前を fingerprint 用の固定文字列にする
std::string_view kind_name(SelectionKind kind) noexcept {
    switch (kind) {
        case SelectionKind::Deterministic:
            return "deterministic";
        case SelectionKind::Softmax:
            return "softmax";
        case SelectionKind::RankWeights:
            return "rank_weights";
    }
    return "unknown";
}

// 2 つの score の尺度（意味・視点・確からしさ・尺度 ID）が揃っているか。揃っていない候補は混ぜない
bool same_scale(const ScoreValue& lhs, const ScoreValue& rhs) {
    return lhs.semantic == rhs.semantic && lhs.perspective == rhs.perspective && lhs.certainty == rhs.certainty &&
           lhs.scale_id == rhs.scale_id;
}

// 安定順の比較。score の降順、同点は手の行・列の昇順。入力の順序に依存しない全順序になる
bool canonical_before(const RandomizerCandidate& lhs, const RandomizerCandidate& rhs) {
    if (lhs.score.value != rhs.score.value) return lhs.score.value > rhs.score.value;
    if (lhs.move.row != rhs.move.row) return lhs.move.row < rhs.move.row;
    return lhs.move.col < rhs.move.col;
}

}  // namespace

RandomizerProfile make_default_profile(std::string_view name) {
    RandomizerProfile profile;
    profile.profile_id = std::string(name);
    if (name == "deterministic") {
        profile.kind = SelectionKind::Deterministic;
    } else if (name == "dan_like_standard") {
        // 初期値。#333 / #441 の調整で決める
        profile.kind = SelectionKind::Softmax;
        profile.temperature = 1.0;
        profile.max_absolute_gap = 4.0;
        profile.max_relative_gap = 0.5;
        profile.max_candidates = 4;
    } else if (name == "low_variance") {
        // 初期値。揺らぎを小さくし、対象の候補も少なくする
        profile.kind = SelectionKind::Softmax;
        profile.temperature = 0.5;
        profile.max_absolute_gap = 2.0;
        profile.max_relative_gap = 0.25;
        profile.max_candidates = 2;
    } else if (name == "low") {
        // 強さ帯 low（揺らぎ小）。強さ順は deterministic の次。初期値。#333 / #441 の校正で決める
        profile.kind = SelectionKind::Softmax;
        profile.temperature = 0.4;
        profile.max_absolute_gap = 1.5;
        profile.max_relative_gap = 0.15;
        profile.max_candidates = 2;
    } else if (name == "medium") {
        // 強さ帯 medium（揺らぎ中）。初期値。#333 / #441 の校正で決める
        profile.kind = SelectionKind::Softmax;
        profile.temperature = 0.7;
        profile.max_absolute_gap = 2.5;
        profile.max_relative_gap = 0.3;
        profile.max_candidates = 3;
    } else if (name == "high") {
        // 強さ帯 high（揺らぎ大・強さ順は最下位）。初期値。#333 / #441 の校正で決める
        profile.kind = SelectionKind::Softmax;
        profile.temperature = 1.0;
        profile.max_absolute_gap = 4.0;
        profile.max_relative_gap = 0.5;
        profile.max_candidates = 4;
    } else {
        throw std::invalid_argument("未知の candidate randomizer profile です: " + std::string(name));
    }
    return profile;
}

void validate_profile(const RandomizerProfile& profile) {
    if (!is_valid_profile_id(profile.profile_id)) {
        throw std::invalid_argument("profile_id は英数字と _ . - だけの空でない文字列にしてください");
    }
    if (profile.profile_version < 1) {
        throw std::invalid_argument("profile_version は 1 以上にしてください");
    }
    if (profile.max_absolute_gap && !(std::isfinite(*profile.max_absolute_gap) && *profile.max_absolute_gap >= 0.0)) {
        throw std::invalid_argument("max_absolute_gap は 0 以上の有限値にしてください");
    }
    if (profile.max_relative_gap && !(std::isfinite(*profile.max_relative_gap) && *profile.max_relative_gap >= 0.0)) {
        throw std::invalid_argument("max_relative_gap は 0 以上の有限値にしてください");
    }
    if (profile.max_candidates && *profile.max_candidates < 1) {
        throw std::invalid_argument("max_candidates は 1 以上にしてください");
    }
    if (profile.kind == SelectionKind::Softmax &&
        !(std::isfinite(profile.temperature) && profile.temperature > 0.0)) {
        throw std::invalid_argument("softmax の temperature は 0 より大きい有限値にしてください");
    }
    if (profile.kind == SelectionKind::RankWeights) {
        if (profile.rank_weights.empty()) {
            throw std::invalid_argument("rank_weights は空にできません");
        }
        for (double weight : profile.rank_weights) {
            if (!(std::isfinite(weight) && weight >= 0.0)) {
                throw std::invalid_argument("rank_weights は非負の有限値にしてください");
            }
        }
        // 先頭（best）が 0 だと、対象の候補の重みが全て 0 になる場合がある
        if (!(profile.rank_weights.front() > 0.0)) {
            throw std::invalid_argument("rank_weights の先頭（best）は正にしてください");
        }
    }
}

std::string profile_fingerprint(const RandomizerProfile& profile) {
    std::string text = "kadoka.candidate_randomizer_profile.v1|id=" + profile.profile_id;
    text += "|version=" + std::to_string(profile.profile_version);
    text += "|kind=" + std::string(kind_name(profile.kind));
    text += "|max_absolute_gap=" +
            (profile.max_absolute_gap ? format_number(*profile.max_absolute_gap) : std::string("-"));
    text += "|max_relative_gap=" +
            (profile.max_relative_gap ? format_number(*profile.max_relative_gap) : std::string("-"));
    text += "|max_candidates=" +
            (profile.max_candidates ? std::to_string(*profile.max_candidates) : std::string("-"));
    text += "|temperature=" + format_number(profile.temperature);
    text += "|rank_weights=";
    for (std::size_t i = 0; i < profile.rank_weights.size(); ++i) {
        if (i > 0) text += ",";
        text += format_number(profile.rank_weights[i]);
    }
    return fingerprint_bytes(text);
}

RandomizerResult select_candidate(std::vector<RandomizerCandidate> candidates, const RandomizerProfile& profile,
                                  const std::optional<SeedContext>& seed) {
    if (candidates.empty()) {
        throw std::invalid_argument("候補手が 1 つもありません。パスは呼び出し側で扱ってください");
    }
    validate_profile(profile);

    // 入力の検査。非有限の score・尺度の混在・重複した手は fail closed で拒否する
    for (const RandomizerCandidate& candidate : candidates) {
        if (!std::isfinite(candidate.score.value)) {
            throw std::invalid_argument("候補の score が有限ではありません");
        }
        if (candidate.score.scale_id.empty()) {
            throw std::invalid_argument("候補の score に scale_id がありません");
        }
        if (!same_scale(candidates.front().score, candidate.score)) {
            throw std::invalid_argument("候補の score の尺度（semantic・perspective・certainty・scale_id）が揃っていません");
        }
    }
    {
        std::vector<Position> moves;
        moves.reserve(candidates.size());
        for (const RandomizerCandidate& candidate : candidates) moves.push_back(candidate.move);
        std::sort(moves.begin(), moves.end(), [](Position lhs, Position rhs) {
            return lhs.row != rhs.row ? lhs.row < rhs.row : lhs.col < rhs.col;
        });
        if (std::adjacent_find(moves.begin(), moves.end()) != moves.end()) {
            throw std::invalid_argument("候補の手が重複しています");
        }
    }

    std::sort(candidates.begin(), candidates.end(), canonical_before);

    const double best = candidates.front().score.value;
    const double scale = std::max(std::fabs(best), kRelativeGapScaleFloor);
    const double infinity = std::numeric_limits<double>::infinity();

    RandomizerResult result;
    result.profile_id = profile.profile_id;
    result.profile_fingerprint = profile_fingerprint(profile);
    result.entries.reserve(candidates.size());

    // gap と対象判定。best との差は best 以下の値の差なので、負にはならない。overflow は +inf にする
    for (std::size_t rank = 0; rank < candidates.size(); ++rank) {
        CandidateSelectionEntry entry;
        entry.move = candidates[rank].move;
        entry.score = candidates[rank].score.value;
        double gap = best - entry.score;
        if (!std::isfinite(gap)) gap = infinity;
        entry.gap = gap;
        entry.relative_gap = gap / scale;

        const bool within_count = !profile.max_candidates || rank < *profile.max_candidates;
        const bool within_absolute = !profile.max_absolute_gap || entry.gap <= *profile.max_absolute_gap;
        const bool within_relative = !profile.max_relative_gap || entry.relative_gap <= *profile.max_relative_gap;
        entry.eligible = within_count && within_absolute && within_relative && std::isfinite(entry.gap);
        result.entries.push_back(entry);
    }

    // 対象（eligible）が best 1 手だけなら明確差で不発とし、乱数を使わず best を返す
    std::size_t eligible_count = 0;
    for (const CandidateSelectionEntry& entry : result.entries) {
        if (entry.eligible) ++eligible_count;
    }

    // 候補が 1 つだけなら乱数を使わず、その手を返す（one-move fast path）
    if (candidates.size() == 1 || eligible_count <= 1) {
        result.entries.front().probability = 1.0;
        result.selected = result.entries.front().move;
        result.selected_index = 0;
        result.rng_draws = 0;
        return result;
    }

    // 決定論モードは安定順の先頭（最高 score、同点は座標の小さい方）を返す。乱数は消費しない
    if (profile.kind == SelectionKind::Deterministic) {
        result.entries.front().probability = 1.0;
        result.selected = result.entries.front().move;
        result.selected_index = 0;
        result.rng_draws = 0;
        return result;
    }

    if (!seed) {
        throw std::invalid_argument("weighted 選択には seed context が必要です");
    }
    if (seed->candidate_index || seed->worker_index) {
        throw std::invalid_argument("candidate_choice の seed は candidate_index と worker_index を指定できません");
    }
    // 乱数の stream は用途 candidate_choice の 1 つに固定する
    SeedContext context = *seed;
    context.purpose = std::string(kSeedPurposeCandidateChoice);

    // 重み（未正規化）を作る。対象外の候補は 0
    std::vector<double> weights(candidates.size(), 0.0);
    for (std::size_t rank = 0; rank < candidates.size(); ++rank) {
        if (!result.entries[rank].eligible) continue;
        if (profile.kind == SelectionKind::Softmax) {
            // best を引いた差は 0 以下。指数の下限で丸め、exp の underflow を避ける
            const double exponent = std::max(-result.entries[rank].gap / profile.temperature, kExponentFloor);
            weights[rank] = std::exp(exponent);
        } else if (rank < profile.rank_weights.size()) {
            weights[rank] = profile.rank_weights[rank];
        }
    }

    double total = 0.0;
    for (double weight : weights) total += weight;
    // 合計が有限で正でなければ確率を作れない。ランダム手へ逃げないため例外にする
    if (!std::isfinite(total) || !(total > 0.0)) {
        throw std::runtime_error("candidate randomizer: 確率の合計が有限で正ではありません");
    }
    for (std::size_t rank = 0; rank < candidates.size(); ++rank) {
        result.entries[rank].probability = weights[rank] / total;
    }

    // 1 回だけ乱数を引き、[0, 1) の値を確率の累積和と比べる。処理系の分布実装に依存させない
    std::mt19937_64 rng = make_seed_rng(context);
    const double unit = static_cast<double>(rng() >> 11) * 0x1.0p-53;
    result.rng_draws = 1;

    std::size_t chosen = candidates.size();
    double accumulated = 0.0;
    for (std::size_t rank = 0; rank < candidates.size(); ++rank) {
        const double probability = result.entries[rank].probability;
        if (probability <= 0.0) continue;
        accumulated += probability;
        if (unit < accumulated) {
            chosen = rank;
            break;
        }
    }
    // 浮動小数の誤差で届かなかった時は、確率が正の最後の候補にする（確率 0 の候補は選ばない）
    if (chosen == candidates.size()) {
        for (std::size_t rank = candidates.size(); rank-- > 0;) {
            if (result.entries[rank].probability > 0.0) {
                chosen = rank;
                break;
            }
        }
    }

    result.selected_index = chosen;
    result.selected = result.entries[chosen].move;
    return result;
}

void validate_legal_candidates(const std::vector<RandomizerCandidate>& candidates, const Board& board, Player player) {
    // 候補の各手を現局面で検査する。非合法な手が 1 つでもあれば拒否する
    for (const RandomizerCandidate& candidate : candidates) {
        if (!rules::is_legal_move(board, candidate.move, player)) {
            throw std::invalid_argument("候補に非合法な手が含まれています");
        }
    }
}

}  // namespace kadoka::othello::randomizer
