#pragma once

/*
{
  "責務": { "relabel_internal": "relabel 系の .cpp 間で共有する内部宣言（公開 API ではない）。解析・exact solver・serialization の分割先から relabel.cpp が使う関数をここに置く" },
  "処理": "relabel.cpp（公開 orchestration）から、分割した各 .cpp の関数を名前空間 relabel_internal 経由で呼ぶ",
  "補足": ["公開 API は kadoka_othello/relabel.hpp に置く。この名前空間は外部（Runtime の利用者・Creator）から使わない"]
}
*/

#include <cstddef>
#include <cstdint>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/relabel.hpp"

namespace kadoka::othello {
namespace relabel_internal {

const char* player_name(Player player) noexcept;
void write_position_or_null(
    std::ostringstream& out,
    const std::optional<Position>& move);
ScoreValue exact_score(double disc_difference);
ScoreValue engine_score(const AICandidate& candidate);
std::optional<double> score_number(const std::optional<ScoreValue>& score);
void write_optional_double(
    std::ostringstream& out,
    const std::optional<double>& value);
void write_optional_score(
    std::ostringstream& out,
    const std::optional<ScoreValue>& score);
void write_optional_u64(
    std::ostringstream& out,
    const std::optional<std::uint64_t>& value);
void write_optional_size(
    std::ostringstream& out,
    const std::optional<std::size_t>& value);
void write_metrics(
    std::ostringstream& out,
    const AIMoveMetrics& metrics);
std::string checkpoint_number(double value);
std::string checkpoint_u64(std::uint64_t value);
std::string checkpoint_bool(bool value);
std::string checkpoint_position(const Position& position);
std::string checkpoint_score(const ScoreValue& score);
std::string checkpoint_candidates(
    const std::vector<RelabelCandidateEvaluation>& candidates);
std::string engine_result_to_checkpoint_json(const RelabelEngineResult& engine);
std::string exact_result_to_checkpoint_json(const RelabelExactResult& exact);
const JsonValue& result_member(const JsonValue& object, std::string_view key);
const std::vector<JsonValue>& result_array(const JsonValue& value);
std::string result_string(const JsonValue& value);
bool result_bool(const JsonValue& value);
double result_number(const JsonValue& value);
std::size_t result_size(const JsonValue& value);
int result_int(const JsonValue& value);
std::uint64_t result_u64(const JsonValue& value);
Position result_position(const JsonValue& value);
ScoreValue result_score(const JsonValue& value);
std::vector<RelabelCandidateEvaluation> result_candidates(const JsonValue& value);
RelabelEngineResult engine_result_from_checkpoint_json(std::string_view text);
RelabelExactResult exact_result_from_checkpoint_json(std::string_view text);
std::size_t count_odd_empty_regions(const Board& board);
RelabelExactResult run_exact_relabel(
    const CoreState& state,
    const std::vector<Position>& legal_moves,
    std::uint64_t max_nodes,
    std::chrono::steady_clock::time_point deadline);

}  // namespace relabel_internal
}  // namespace kadoka::othello
