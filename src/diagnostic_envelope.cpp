#include "kadoka_othello/diagnostic_envelope.hpp"

#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello {

namespace {

/*
{
  "責務": { "is_name_segment": "名前を . で区切った1つ分が、小文字・数字・_ だけの空でない並びかを確かめる（#387）" },
  "引数": { "segment": "確かめる1区切り分の文字列" },
  "戻り値": { "bool": "形式が正しければ true" }
}
*/
bool is_name_segment(std::string_view segment) noexcept {
    if (segment.empty()) return false;
    for (char c : segment) {
        const bool lower = c >= 'a' && c <= 'z';
        const bool digit = c >= '0' && c <= '9';
        if (!lower && !digit && c != '_') return false;
    }
    return true;
}

/*
{
  "責務": { "is_valid_position_identity": "局面の盤面が大きさと合い、石の文字が . B W だけかを確かめる（#387）" },
  "引数": { "identity": "確かめる局面の同一性" },
  "戻り値": { "bool": "整合していれば true" }
}
*/
bool is_valid_position_identity(const PositionIdentity& identity) noexcept {
    if (identity.board_size == 0) return false;
    if (identity.board.size() != identity.board_size * identity.board_size) return false;
    for (char c : identity.board) {
        if (c != '.' && c != 'B' && c != 'W') return false;
    }
    return true;
}

/*
{
  "責務": { "is_single_line": "診断の value に改行が無いかを確かめる（#387）" },
  "処理": ["改行（\\n と \\r）を含めば不可とする。診断は1行1項目で外部へ出すため"],
  "引数": { "value": "確かめる値" },
  "戻り値": { "bool": "改行を含まなければ true" }
}
*/
bool is_single_line(const std::string& value) noexcept {
    return value.find('\n') == std::string::npos && value.find('\r') == std::string::npos;
}

}  // namespace

bool validate_diagnostic_name(const std::string& name) noexcept {
    if (name.empty() || name.size() > kDiagnosticNameMaxLength) return false;
    // . で区切った各部分を見る。先頭・末尾・連続した . は空の部分になるため拒否される
    std::size_t start = 0;
    while (true) {
        const std::size_t dot = name.find('.', start);
        const std::size_t end = dot == std::string::npos ? name.size() : dot;
        if (!is_name_segment(std::string_view(name).substr(start, end - start))) return false;
        if (dot == std::string::npos) return true;
        start = dot + 1;
    }
}

bool validate_diagnostic_envelope(const DiagnosticEnvelope& envelope) {
    if (envelope.schema_version == 0 || envelope.schema_version > kDiagnosticEnvelopeSchemaVersion) {
        return false;
    }
    if (!is_valid_fingerprint(envelope.config_fingerprint)) return false;

    if (envelope.position) {
        if (!is_valid_position_identity(*envelope.position)) return false;
    }
    if (envelope.selected_move && envelope.position) {
        const std::size_t size = envelope.position->board_size;
        if (envelope.selected_move->row >= size || envelope.selected_move->col >= size) return false;
    }

    std::set<std::string> components;
    for (const DiagnosticSection& section : envelope.sections) {
        if (!validate_diagnostic_name(section.component)) return false;
        if (section.schema_version == 0) return false;
        // component は envelope の中で一意にする。同じ名前の2つ目は曖昧になるため拒否する
        if (!components.insert(section.component).second) return false;

        std::set<std::string> keys;
        for (const AIDiagnostic& entry : section.entries) {
            if (!validate_diagnostic_name(entry.key)) return false;
            if (!is_single_line(entry.value)) return false;
            // key は section の中で一意にする
            if (!keys.insert(entry.key).second) return false;
        }
    }
    return true;
}

const DiagnosticSection* find_diagnostic_section(
    const DiagnosticEnvelope& envelope,
    const std::string& component) noexcept {
    for (const DiagnosticSection& section : envelope.sections) {
        if (section.component == component) return &section;
    }
    return nullptr;
}

bool attach_diagnostic_envelope(
    AIInspection& inspection,
    const std::string& config_fingerprint,
    const std::optional<PositionIdentity>& position,
    const std::optional<std::uint64_t>& elapsed_ms) {
    DiagnosticEnvelope envelope;
    envelope.config_fingerprint = config_fingerprint;
    envelope.position = position;
    envelope.selected_move = ai_output_selected_move(inspection.output);
    envelope.elapsed_ms = elapsed_ms;
    envelope.sections.push_back(DiagnosticSection{"inspect", 1, inspection.diagnostics});
    // 無損失で写せない時（形式違反・key の重複）は付けない
    if (!validate_diagnostic_envelope(envelope)) return false;
    inspection.envelope = std::make_shared<const DiagnosticEnvelope>(std::move(envelope));
    return true;
}


DiagnosticSection make_feature_diagnostic_section(
    const std::string& feature_set,
    std::uint64_t feature_count) {
    return DiagnosticSection{
        "feature", 1,
        {AIDiagnostic{"feature_set", feature_set},
         AIDiagnostic{"feature_count", std::to_string(feature_count)}}};
}

DiagnosticSection make_search_diagnostic_section(const SearchOutcome& outcome) {
    return DiagnosticSection{
        "search", 1,
        {AIDiagnostic{"status", std::string(to_string(outcome.status))},
         AIDiagnostic{"completed_depth", std::to_string(outcome.completed_depth)},
         AIDiagnostic{"nodes", std::to_string(outcome.work.nodes)},
         AIDiagnostic{"simulations", std::to_string(outcome.work.simulations)}}};
}

DiagnosticSection make_mc_diagnostic_section(
    std::uint64_t simulations,
    CompletionStatus status) {
    return DiagnosticSection{
        "mc", 1,
        {AIDiagnostic{"simulations", std::to_string(simulations)},
         AIDiagnostic{"status", std::string(to_string(status))}}};
}

}  // namespace kadoka::othello
