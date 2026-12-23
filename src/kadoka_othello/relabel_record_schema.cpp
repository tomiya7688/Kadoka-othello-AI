#include "kadoka_othello/relabel_record_schema.hpp"

#include <cmath>
#include <set>
#include <tuple>

namespace kadoka::othello {

namespace {

// 有限な実数かを判定する
bool finite(double value) {
    return std::isfinite(value);
}

}  // namespace

std::vector<std::string> validate_relabel_record_schema(const RelabelRecord& record) {
    std::vector<std::string> problems;
    if (record.board_size != 6 && record.board_size != 8 && record.board_size != 10) {
        problems.push_back("board_size must be 6, 8 or 10");
    }

    // engine の重複と metadata の検査
    std::set<std::tuple<std::string, std::string, std::uint64_t>> seen_engines;
    for (const auto& engine : record.engines) {
        if (engine.model_id.empty()) {
            problems.push_back("engine model_id must not be empty");
        }
        if (!finite(engine.rating) || !finite(engine.rating_deviation) ||
            engine.rating_deviation <= 0.0) {
            problems.push_back("engine rating and rating_deviation must be finite (RD positive)");
        }
        if (!seen_engines.insert({engine.model_id, engine.model_version, engine.seed}).second) {
            problems.push_back("duplicate engine result: " + engine.model_id);
        }

        // 診断のキーは重複させない（記録の JSON は診断をオブジェクトで書くため、重複は読み戻せない）
        std::set<std::string> seen_keys;
        for (const auto& diagnostic : engine.diagnostics) {
            if (!seen_keys.insert(diagnostic.key).second) {
                problems.push_back("duplicate diagnostic key in engine " + engine.model_id);
            }
        }

        // 候補の重複と値の範囲を検査する
        std::set<std::pair<std::size_t, std::size_t>> seen_moves;
        for (const auto& candidate : engine.candidates) {
            if (!seen_moves.insert({candidate.move.row, candidate.move.col}).second) {
                problems.push_back("duplicate candidate move in engine " + engine.model_id);
            }
            if (candidate.value && !finite(candidate.value->value)) {
                problems.push_back("candidate value must be finite");
            }
            if (candidate.q && !finite(*candidate.q)) {
                problems.push_back("candidate q must be finite");
            }
            if (candidate.policy && (!finite(*candidate.policy) ||
                                     *candidate.policy < 0.0 || *candidate.policy > 1.0)) {
                problems.push_back("candidate policy must be within [0, 1]");
            }
        }
    }

    // disagreement の値の検査
    if (!finite(record.disagreement.move_disagreement) ||
        !finite(record.disagreement.selected_value_stddev)) {
        problems.push_back("disagreement values must be finite");
    }
    if (record.disagreement.distinct_selected_moves > record.engines.size()) {
        problems.push_back("distinct_selected_moves exceeds the number of engines");
    }

    // exact と after の整合性
    // 完了した exact は最終石差を持つ。手が1つでもある局面では選んだ手も持つ（パス・終局は手を持たない）
    if (record.exact.completed && !record.exact.final_disc_difference) {
        problems.push_back("completed exact result must have final_disc_difference");
    }
    if (record.exact.completed && !record.legal_moves.empty() &&
        !record.exact.selected_move) {
        problems.push_back("completed exact result with legal moves must have selected_move");
    }
    if (record.after.exact && !record.exact.completed) {
        problems.push_back("after label marked exact without a completed exact result");
    }
    // engine の結果が一部しか揃わない記録は、engine 由来の after label（選んだ手・値・出所）を持てない（exact 由来は可）（#51）
    if (!record.engine_set_complete && !record.after.exact &&
        (record.after.selected_move || record.after.value || !record.after.source.empty())) {
        problems.push_back("partial engine set must not carry a normal after label");
    }
    return problems;
}

}  // namespace kadoka::othello
