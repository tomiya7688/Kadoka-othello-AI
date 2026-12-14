#include "kadoka_othello/dan_fixture.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/phase_profile.hpp"
#include "kadoka_othello/seed_context.hpp"

namespace kadoka::othello::dan {

namespace {

// 盤面の一辺。標準の 8x8 だけを扱う
constexpr std::size_t kFixtureBoardSide = 8;

// 実装済みの assertion の種類。ここに無い種類は読み込み時に拒否する（fail closed）
const std::set<std::string>& implemented_assertion_types() {
    static const std::set<std::string> types{
        "phase_is",
        "phase_weight_range",
        "score_gt",
        "feature_lt",
        "feature_gt",
        "candidate_eligible",
        "forbidden_move",
        "preferred_any_of",
        "selected_score_gap_max",
    };
    return types;
}

// 許される provenance の種類
const std::set<std::string>& allowed_source_kinds() {
    static const std::set<std::string> kinds{"artificial", "human_lesson", "game_record"};
    return kinds;
}

/*
{
  "責務": { "required_member": "JSON オブジェクトから必須の項目を取り出す" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "JsonValue": "項目の値" },
  "エラー": { "std::invalid_argument": "オブジェクトでない、または項目が無い時" }
}
*/
const JsonValue& required_member(const JsonValue& object, std::string_view key) {
    if (object.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("fixture value must be a JSON object");
    }
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument("fixture is missing required member: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "required_string": "JSON の文字列の項目を取り出す" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "string": "文字列の値。空でなければならない" },
  "エラー": { "std::invalid_argument": "文字列でない、または空の時" }
}
*/
std::string required_string(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_member(object, key);
    if (value.kind != JsonValue::Kind::String || value.string.empty()) {
        throw std::invalid_argument("fixture member must be a non-empty string: " + std::string(key));
    }
    return value.string;
}

/*
{
  "責務": { "required_number": "JSON の数値の項目を取り出す" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "double": "数値の値" },
  "エラー": { "std::invalid_argument": "数値でない時、または有限でない時" }
}
*/
double required_number(const JsonValue& object, std::string_view key) {
    const JsonValue& value = required_member(object, key);
    if (value.kind != JsonValue::Kind::Number || !std::isfinite(value.number)) {
        throw std::invalid_argument("fixture member must be a finite number: " + std::string(key));
    }
    return value.number;
}

/*
{
  "責務": { "phase_name": "論理 phase を fixture で使う名前にする" },
  "引数": { "phase": "論理 phase" },
  "戻り値": { "string": "OPENING・MIDGAME・PARITY・LATE のいずれか" },
  "副作用": "なし"
}
*/
std::string phase_name(phase::LogicalPhase phase) {
    switch (phase) {
        case phase::LogicalPhase::Opening:
            return "OPENING";
        case phase::LogicalPhase::Midgame:
            return "MIDGAME";
        case phase::LogicalPhase::Parity:
            return "PARITY";
        case phase::LogicalPhase::Late:
            return "LATE";
    }
    return "MIDGAME";
}

/*
{
  "責務": { "blend_weight": "phase blend の名前（opening・midgame・parity・late）から weight を取り出す" },
  "引数": { "blend": "評価 weight の blend", "name": "成分の名前" },
  "戻り値": { "double": "その成分の weight" },
  "エラー": { "std::invalid_argument": "未知の成分名の時" }
}
*/
double blend_weight(const phase::PhaseBlend& blend, const std::string& name) {
    if (name == "opening") {
        return blend.opening_weight;
    }
    if (name == "midgame") {
        return blend.midgame_weight;
    }
    if (name == "parity") {
        return blend.parity_weight;
    }
    if (name == "late") {
        return blend.late_weight;
    }
    throw std::invalid_argument("unknown blend component: " + name);
}

/*
{
  "責務": { "find_candidate": "trace の候補から、記号で指定された手の trace を探す" },
  "引数": { "trace": "候補を持つ trace", "notation": "手の記号（例: d6）" },
  "戻り値": { "optional<DanCandidateTrace>": "合法手として候補にあれば値、無ければ空" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "記号の形式が不正な時" }
}
*/
const DanCandidateTrace* find_candidate(const DanTrace& trace, const std::string& notation) {
    const Position move = parse_move_notation(notation);
    for (const DanCandidateTrace& candidate : trace.candidates) {
        if (candidate.move.row == move.row && candidate.move.col == move.col) {
            return &candidate;
        }
    }
    return nullptr;
}

/*
{
  "責務": { "best_candidate": "合成 score が最大の候補を返す（同点は合法手の順序で先頭）" },
  "引数": { "trace": "候補を持つ trace" },
  "戻り値": { "DanCandidateTrace*": "最大の候補。候補が無い時は nullptr" },
  "副作用": "なし"
}
*/
const DanCandidateTrace* best_candidate(const DanTrace& trace) {
    const DanCandidateTrace* best = nullptr;
    for (const DanCandidateTrace& candidate : trace.candidates) {
        if (best == nullptr || candidate.total_score > best->total_score) {
            best = &candidate;
        }
    }
    return best;
}

/*
{
  "責務": { "feature_value": "候補の raw feature の値を名前で取り出す" },
  "引数": { "candidate": "候補の trace", "feature": "feature の名前（midgame.raw. を除いた名前）" },
  "戻り値": { "double": "feature の値" },
  "エラー": { "std::invalid_argument": "その名前の feature が無い時" }
}
*/
double feature_value(const DanCandidateTrace& candidate, const std::string& feature) {
    for (const auto& [name, value] : candidate.raw_features) {
        if (name == feature) {
            return value;
        }
    }
    throw std::invalid_argument("unknown raw feature: " + feature);
}

/*
{
  "責務": { "assertion_text": "assertion の文字列項目を取り出す" },
  "引数": { "assertion": "assertion の JSON 値", "key": "項目名" },
  "戻り値": { "string": "文字列の値" },
  "エラー": { "std::invalid_argument": "文字列でない時" }
}
*/
std::string assertion_text(const JsonValue& assertion, std::string_view key) {
    const JsonValue& value = required_member(assertion, key);
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument("assertion member must be a string: " + std::string(key));
    }
    return value.string;
}

}  // namespace

DanFixture load_dan_fixture(std::string_view json_text) {
    const JsonValue root = parse_json_strict(json_text);

    DanFixture fixture;
    fixture.id = required_string(root, "id");
    fixture.tier = required_string(root, "tier");
    if (fixture.tier != "fast" && fixture.tier != "extended") {
        throw std::invalid_argument("fixture tier must be fast or extended: " + fixture.tier);
    }
    fixture.fixture_version = static_cast<std::uint32_t>(required_number(root, "fixture_version"));
    if (fixture.fixture_version < 1) {
        throw std::invalid_argument("fixture_version must be 1 or more");
    }

    const JsonValue& provenance = required_member(root, "provenance");
    fixture.source_kind = required_string(provenance, "source_kind");
    if (allowed_source_kinds().count(fixture.source_kind) == 0) {
        throw std::invalid_argument("unknown fixture source_kind: " + fixture.source_kind);
    }
    fixture.created_by = required_string(provenance, "created_by");
    fixture.expected_theory = required_string(provenance, "expected_theory");

    fixture.phase_profile = required_string(root, "phase_profile");
    fixture.selection_profile = required_string(root, "selection_profile");
    const double seed = required_number(root, "seed");
    if (seed < 0.0 || seed != std::floor(seed)) {
        throw std::invalid_argument("fixture seed must be a non-negative integer");
    }
    fixture.seed = static_cast<std::uint64_t>(seed);

    const std::string side = required_string(root, "side");
    if (side == "B") {
        fixture.side = Player::Black;
    } else if (side == "W") {
        fixture.side = Player::White;
    } else {
        throw std::invalid_argument("fixture side must be B or W");
    }

    const JsonValue& rows = required_member(root, "board");
    if (rows.kind != JsonValue::Kind::Array || rows.array.size() != kFixtureBoardSide) {
        throw std::invalid_argument("fixture board must have 8 rows");
    }
    Board board(kFixtureBoardSide);
    for (std::size_t row = 0; row < kFixtureBoardSide; ++row) {
        const JsonValue& text = rows.array[row];
        if (text.kind != JsonValue::Kind::String || text.string.size() != kFixtureBoardSide) {
            throw std::invalid_argument("fixture board row must have 8 characters");
        }
        for (std::size_t col = 0; col < kFixtureBoardSide; ++col) {
            Cell cell = Cell::Empty;
            switch (text.string[col]) {
                case '.':
                    cell = Cell::Empty;
                    break;
                case 'B':
                    cell = Cell::Black;
                    break;
                case 'W':
                    cell = Cell::White;
                    break;
                default:
                    throw std::invalid_argument("fixture board has an unknown character");
            }
            board.set(Position{row, col}, cell);
        }
    }
    fixture.board = board;

    const JsonValue& assertions = required_member(root, "assertions");
    if (assertions.kind != JsonValue::Kind::Array || assertions.array.empty()) {
        throw std::invalid_argument("fixture must have at least one assertion");
    }
    for (const JsonValue& assertion : assertions.array) {
        const std::string type = assertion_text(assertion, "type");
        if (implemented_assertion_types().count(type) == 0) {
            throw std::invalid_argument("unsupported assertion type (not implemented yet): " + type);
        }
        fixture.assertions.push_back(assertion);
    }
    return fixture;
}

DanTrace run_dan_fixture(const DanFixture& fixture) {
    const std::optional<phase::PhaseProfileConfig> profile = phase::find_builtin_phase_profile(fixture.phase_profile);
    if (!profile) {
        throw std::invalid_argument("unknown phase profile: " + fixture.phase_profile);
    }
    // 定石の fixture は後続のため、この fixture では定石を使わない
    const phase::PhaseInput input = phase::phase_input_from_board(fixture.board, false, false, false);
    const phase::PhaseDecision decision = phase::detect_phase(input, *profile);

    DanTraceConfig config;
    config.selection = randomizer::make_default_profile(fixture.selection_profile);

    SeedContext seed;
    seed.root_seed = fixture.seed;
    seed.game_id = fixture.id;
    seed.ply = decision.ply;
    seed.component_id = "dan.fixture";
    seed.purpose = std::string(kSeedPurposeCandidateChoice);

    return inspect_dan(fixture.board, fixture.side, decision, config, seed);
}

std::vector<DanAssertionOutcome> check_dan_fixture(const DanFixture& fixture, const DanTrace& trace) {
    std::vector<DanAssertionOutcome> outcomes;
    outcomes.reserve(fixture.assertions.size());

    for (const JsonValue& assertion : fixture.assertions) {
        const std::string type = assertion_text(assertion, "type");
        DanAssertionOutcome outcome;
        outcome.type = type;

        if (type == "phase_is") {
            const std::string expected = assertion_text(assertion, "value");
            const std::string actual = phase_name(trace.phase.primary);
            outcome.passed = expected == actual;
            outcome.detail = "phase=" + actual + " expected=" + expected;
        } else if (type == "phase_weight_range") {
            const std::string component = assertion_text(assertion, "phase");
            const double weight = blend_weight(trace.phase.blend, component);
            const double low = required_number(assertion, "min");
            const double high = required_number(assertion, "max");
            outcome.passed = weight >= low && weight <= high;
            outcome.detail = component + "_weight=" + std::to_string(weight);
        } else if (type == "score_gt" || type == "feature_lt" || type == "feature_gt") {
            const std::string first = assertion_text(assertion, type == "score_gt" ? "a" : "move");
            const std::string second = assertion_text(assertion, type == "score_gt" ? "b" : "than_move");
            const DanCandidateTrace* lhs = find_candidate(trace, first);
            const DanCandidateTrace* rhs = find_candidate(trace, second);
            if (lhs == nullptr || rhs == nullptr) {
                outcome.passed = false;
                outcome.detail = "move is not a legal candidate";
            } else if (type == "score_gt") {
                outcome.passed = lhs->total_score > rhs->total_score;
                outcome.detail = first + "=" + std::to_string(lhs->total_score) + " " + second + "=" +
                                 std::to_string(rhs->total_score);
            } else {
                const std::string feature = assertion_text(assertion, "feature");
                const double a = feature_value(*lhs, feature);
                const double b = feature_value(*rhs, feature);
                outcome.passed = type == "feature_lt" ? a < b : a > b;
                outcome.detail = feature + " " + first + "=" + std::to_string(a) + " " + second + "=" +
                                 std::to_string(b);
            }
        } else if (type == "candidate_eligible") {
            const std::string move = assertion_text(assertion, "move");
            const JsonValue& value = required_member(assertion, "value");
            if (value.kind != JsonValue::Kind::Bool) {
                throw std::invalid_argument("candidate_eligible value must be a boolean");
            }
            const DanCandidateTrace* candidate = find_candidate(trace, move);
            outcome.passed = candidate != nullptr && candidate->eligible == value.boolean;
            outcome.detail = candidate == nullptr ? "move is not a legal candidate"
                                                  : "eligible=" + std::string(candidate->eligible ? "1" : "0");
        } else if (type == "forbidden_move") {
            const std::string move = assertion_text(assertion, "move");
            const DanCandidateTrace* top = best_candidate(trace);
            const DanCandidateTrace* candidate = find_candidate(trace, move);
            if (candidate == nullptr) {
                outcome.passed = false;
                outcome.detail = "move is not a legal candidate";
            } else {
                outcome.passed = top == nullptr || !(top->move.row == candidate->move.row && top->move.col == candidate->move.col);
                outcome.detail = "forbidden move must not be the top-scored candidate";
            }
        } else if (type == "preferred_any_of") {
            const JsonValue& values = required_member(assertion, "values");
            if (values.kind != JsonValue::Kind::Array || values.array.empty()) {
                throw std::invalid_argument("preferred_any_of values must be a non-empty array");
            }
            const DanCandidateTrace* top = best_candidate(trace);
            outcome.passed = false;
            if (top != nullptr) {
                for (const JsonValue& value : values.array) {
                    if (value.kind != JsonValue::Kind::String) {
                        throw std::invalid_argument("preferred_any_of values must be strings");
                    }
                    const DanCandidateTrace* candidate = find_candidate(trace, value.string);
                    if (candidate != nullptr && candidate->move.row == top->move.row &&
                        candidate->move.col == top->move.col) {
                        outcome.passed = true;
                    }
                }
            }
            outcome.detail = top == nullptr ? "no candidates" : "top=" + move_notation(top->move);
        } else if (type == "selected_score_gap_max") {
            const double limit = required_number(assertion, "value");
            const DanCandidateTrace* top = best_candidate(trace);
            const DanCandidateTrace* chosen = nullptr;
            for (const DanCandidateTrace& candidate : trace.candidates) {
                if (candidate.selected) {
                    chosen = &candidate;
                }
            }
            if (top == nullptr || chosen == nullptr) {
                outcome.passed = false;
                outcome.detail = "no selected candidate";
            } else {
                const double gap = top->total_score - chosen->total_score;
                outcome.passed = gap <= limit;
                outcome.detail = "gap=" + std::to_string(gap);
            }
        }
        outcomes.push_back(std::move(outcome));
    }
    return outcomes;
}

}  // namespace kadoka::othello::dan
