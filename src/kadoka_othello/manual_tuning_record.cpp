#include "kadoka_othello/manual_tuning_record.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello::tuning {

namespace {

// canonical 文字列の先頭（書式の版）
constexpr std::string_view kCanonicalPrefix = "kadoka.weight_config.v1";

/*
{
  "責務": { "is_safe_token": "識別子として使える文字列か（空でなく、英数字と _ . - だけか）を調べる" },
  "引数": { "text": "調べる文字列" },
  "戻り値": { "bool": "使えれば true" },
  "副作用": "なし"
}
*/
bool is_safe_token(std::string_view text) {
    if (text.empty()) return false;
    for (const char c : text) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                        c == '_' || c == '.' || c == '-';
        if (!ok) return false;
    }
    return true;
}

/*
{
  "責務": { "is_valid_feature_name": "feature 名の形（小文字・数字・_ のみで、先頭は英字、長さ 1 ～ 40）か調べる" },
  "引数": { "name": "調べる feature 名" },
  "戻り値": { "bool": "正しければ true" },
  "副作用": "なし"
}
*/
bool is_valid_feature_name(std::string_view name) {
    // 長さの上限は、書式の誤りや巨大な入力を早く弾くため
    constexpr std::size_t kMaxNameLength = 40;
    if (name.empty() || name.size() > kMaxNameLength) return false;
    if (!(name.front() >= 'a' && name.front() <= 'z')) return false;
    for (const char c : name) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

/*
{
  "責務": { "is_valid_timestamp": "記録の日時が UTC の YYYY-MM-DDTHH:MM:SSZ の形か調べる" },
  "引数": { "text": "調べる日時の文字列" },
  "戻り値": { "bool": "形が正しければ true（月日の範囲までは見ない）" },
  "副作用": "なし"
}
*/
bool is_valid_timestamp(std::string_view text) {
    // 形: 2026-12-20T10:00:00Z の 20 文字
    if (text.size() != 20) return false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (i == 4 || i == 7) {
            if (c != '-') return false;
        } else if (i == 10) {
            if (c != 'T') return false;
        } else if (i == 13 || i == 16) {
            if (c != ':') return false;
        } else if (i == 19) {
            if (c != 'Z') return false;
        } else if (c < '0' || c > '9') {
            return false;
        }
    }
    return true;
}

/*
{
  "責務": { "is_valid_commit": "git の commit hash の形（7 ～ 40 桁の小文字の16進数）か調べる" },
  "引数": { "text": "調べる hash" },
  "戻り値": { "bool": "形が正しければ true" },
  "副作用": "なし"
}
*/
bool is_valid_commit(std::string_view text) {
    if (text.size() < 7 || text.size() > 40) return false;
    for (const char c : text) {
        const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!ok) return false;
    }
    return true;
}

/*
{
  "責務": { "format_number": "数値を、canonical と JSON で同じ桁数の文字列にする" },
  "引数": { "value": "書く数値（有限であること）" },
  "戻り値": { "string": "%.17g の形式の文字列" },
  "副作用": "なし"
}
*/
std::string format_number(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

/*
{
  "責務": { "json_escape": "文字列を JSON の文字列の中身として安全な形にする（引用符・\\・制御文字を escape する）" },
  "引数": { "text": "escape する文字列" },
  "戻り値": { "string": "escape 後の文字列（前後の引用符は含まない）" },
  "副作用": "なし"
}
*/
std::string json_escape(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buffer[8];
                    std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned>(c));
                    out += buffer;
                } else {
                    out += c;
                }
        }
    }
    return out;
}

/*
{
  "責務": { "validate_evidence": "採否の根拠（benchmark と League の参照と fingerprint）が揃っているか確かめる" },
  "処理": [
    "各参照（ref）が空でないことを確かめる",
    "各 fingerprint が fingerprint の形（fnv1a64:<16桁>）であることを確かめる"
  ],
  "引数": { "evidence": "確かめる根拠" },
  "戻り値": { "void": "なし" },
  "エラー": { "invalid_argument": "参照が空、または fingerprint の形が不正な時" },
  "副作用": "なし"
}
*/
void validate_evidence(const TuningEvidence& evidence) {
    if (evidence.benchmark_ref.empty()) {
        throw std::invalid_argument("根拠の benchmark_ref が空（benchmark 結果の参照がない）");
    }
    if (evidence.league_ref.empty()) {
        throw std::invalid_argument("根拠の league_ref が空（League 結果の参照がない）");
    }
    if (!is_valid_fingerprint(evidence.benchmark_fingerprint)) {
        throw std::invalid_argument("根拠の benchmark_fingerprint の形式が不正");
    }
    if (!is_valid_fingerprint(evidence.league_fingerprint)) {
        throw std::invalid_argument("根拠の league_fingerprint の形式が不正");
    }
}

/*
{
  "責務": { "validate_record_fields": "commit 以外の記録の項目（由来・理由・日時・根拠・採否・差分の形）を確かめる" },
  "処理": [
    "origin が kManualOrigin か、record_id が安全な文字列か、rationale が空でないかを確かめる",
    "recorded_at の形式、decision が accepted か rejected かを確かめる",
    "evidence を validate_evidence で確かめる",
    "changes が空でなく、各 feature 名と値（before・after が有限で、after は before と異なる）の形が正しいかを確かめる"
  ],
  "引数": { "record": "確かめる変更記録" },
  "戻り値": { "void": "なし" },
  "エラー": { "invalid_argument": "上の規則のどれかに合わない時" },
  "副作用": "なし"
}
*/
void validate_record_fields(const TuningChangeRecord& record) {
    if (record.origin != kManualOrigin) {
        throw std::invalid_argument("origin が manual ではない（自動探索の結果は記録できない）");
    }
    if (!is_safe_token(record.record_id)) {
        throw std::invalid_argument("record_id が空、または使えない文字を含む");
    }
    if (record.rationale.empty()) {
        throw std::invalid_argument("rationale（変更の理由）が空");
    }
    if (!is_valid_timestamp(record.recorded_at)) {
        throw std::invalid_argument("recorded_at が UTC の YYYY-MM-DDTHH:MM:SSZ の形ではない");
    }
    if (record.decision != "accepted" && record.decision != "rejected") {
        throw std::invalid_argument("decision は accepted か rejected のどちらかでなければならない");
    }
    validate_evidence(record.evidence);
    if (record.changes.empty()) {
        throw std::invalid_argument("changes（config diff）が空（変更がない記録は作れない）");
    }
    for (const WeightChange& change : record.changes) {
        if (!is_valid_feature_name(change.feature)) {
            throw std::invalid_argument("changes の feature 名の形式が不正");
        }
        if (!std::isfinite(change.before) || !std::isfinite(change.after)) {
            throw std::invalid_argument("changes の値が有限ではない");
        }
        if (change.before == change.after) {
            throw std::invalid_argument("changes に変更のない項目が含まれる");
        }
    }
}

}  // namespace

void validate_weight_config(const WeightConfig& config) {
    if (config.format != kLinearWeightFormat) {
        throw std::invalid_argument(std::string("weight 設定の format が ") + kLinearWeightFormat + " と一致しない");
    }
    if (config.features.empty()) {
        throw std::invalid_argument("weight 設定の features が空");
    }
    for (const auto& [name, value] : config.features) {
        if (!is_valid_feature_name(name)) {
            throw std::invalid_argument("feature 名の形式が不正: " + name);
        }
        if (!std::isfinite(value)) {
            throw std::invalid_argument("weight の値が有限ではない: " + name);
        }
        if (std::fabs(value) > kMaxAbsWeight) {
            throw std::invalid_argument("weight の絶対値が上限を超える: " + name);
        }
    }
}

std::string canonical_weight_config(const WeightConfig& config) {
    validate_weight_config(config);
    std::string out;
    out += kCanonicalPrefix;
    out += '\n';
    out += "format=";
    out += config.format;
    out += '\n';
    // std::map は鍵の昇順に並ぶので、書く順序は常に一定
    for (const auto& [name, value] : config.features) {
        out += name;
        out += '=';
        out += format_number(value);
        out += '\n';
    }
    return out;
}

std::string weight_config_fingerprint(const WeightConfig& config) {
    return fingerprint_bytes(canonical_weight_config(config));
}

std::vector<WeightChange> compute_weight_diff(const WeightConfig& base, const WeightConfig& candidate) {
    validate_weight_config(base);
    validate_weight_config(candidate);
    if (base.features.size() != candidate.features.size()) {
        throw std::invalid_argument("feature の個数が違う（feature の追加・削除は手動調整の範囲外）");
    }
    std::vector<WeightChange> changes;
    for (const auto& [name, before] : base.features) {
        const auto it = candidate.features.find(name);
        if (it == candidate.features.end()) {
            throw std::invalid_argument("candidate に feature がない（feature 名の集合が違う）: " + name);
        }
        if (it->second != before) {
            changes.push_back(WeightChange{name, before, it->second});
        }
    }
    return changes;
}

TuningChangeRecord build_tuning_change_record(const WeightConfig& base, const WeightConfig& candidate,
                                              const TuningMeta& meta) {
    TuningChangeRecord record;
    record.record_id = meta.record_id;
    record.origin = kManualOrigin;
    record.rationale = meta.rationale;
    record.recorded_at = meta.recorded_at;
    record.base_fingerprint = weight_config_fingerprint(base);
    record.candidate_fingerprint = weight_config_fingerprint(candidate);
    record.changes = compute_weight_diff(base, candidate);
    record.evidence = meta.evidence;
    record.decision = meta.decision;
    record.git_commit = meta.git_commit;

    // 作成時点では commit はまだ無いことがあるので、commit 以外の規則だけを確かめる
    validate_record_fields(record);
    if (record.base_fingerprint == record.candidate_fingerprint) {
        throw std::invalid_argument("base と candidate が同じ内容（変更がない）");
    }
    return record;
}

void validate_tuning_change_record(const TuningChangeRecord& record, const WeightConfig& base,
                                   const WeightConfig& candidate) {
    validate_record_fields(record);
    if (!is_valid_commit(record.git_commit)) {
        throw std::invalid_argument("git_commit が 7 ～ 40 桁の小文字の16進数ではない（コミットの記録がない）");
    }
    if (record.base_fingerprint != weight_config_fingerprint(base)) {
        throw std::invalid_argument("base_fingerprint が base の内容と一致しない");
    }
    if (record.candidate_fingerprint != weight_config_fingerprint(candidate)) {
        throw std::invalid_argument("candidate_fingerprint が candidate の内容と一致しない");
    }
    if (record.base_fingerprint == record.candidate_fingerprint) {
        throw std::invalid_argument("base と candidate が同じ内容（変更がない）");
    }
    const std::vector<WeightChange> expected = compute_weight_diff(base, candidate);
    if (expected.size() != record.changes.size()) {
        throw std::invalid_argument("changes の件数が config diff と一致しない");
    }
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const WeightChange& want = expected[i];
        const WeightChange& got = record.changes[i];
        if (want.feature != got.feature || want.before != got.before || want.after != got.after) {
            throw std::invalid_argument("changes が config diff と一致しない: " + want.feature);
        }
    }
}

std::string serialize_tuning_change_record(const TuningChangeRecord& record) {
    std::string out = "{";
    out += "\"record_id\":\"" + json_escape(record.record_id) + "\",";
    out += "\"origin\":\"" + json_escape(record.origin) + "\",";
    out += "\"rationale\":\"" + json_escape(record.rationale) + "\",";
    out += "\"recorded_at\":\"" + json_escape(record.recorded_at) + "\",";
    out += "\"base_fingerprint\":\"" + json_escape(record.base_fingerprint) + "\",";
    out += "\"candidate_fingerprint\":\"" + json_escape(record.candidate_fingerprint) + "\",";
    out += "\"changes\":[";
    for (std::size_t i = 0; i < record.changes.size(); ++i) {
        const WeightChange& change = record.changes[i];
        if (i > 0) out += ",";
        out += "{\"feature\":\"" + json_escape(change.feature) + "\",\"before\":" + format_number(change.before) +
               ",\"after\":" + format_number(change.after) + "}";
    }
    out += "],";
    out += "\"evidence\":{";
    out += "\"benchmark_ref\":\"" + json_escape(record.evidence.benchmark_ref) + "\",";
    out += "\"benchmark_fingerprint\":\"" + json_escape(record.evidence.benchmark_fingerprint) + "\",";
    out += "\"league_ref\":\"" + json_escape(record.evidence.league_ref) + "\",";
    out += "\"league_fingerprint\":\"" + json_escape(record.evidence.league_fingerprint) + "\"";
    out += "},";
    out += "\"decision\":\"" + json_escape(record.decision) + "\",";
    out += "\"git_commit\":\"" + json_escape(record.git_commit) + "\"";
    out += "}";
    return out;
}

}  // namespace kadoka::othello::tuning
