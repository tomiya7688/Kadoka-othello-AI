#include "kadoka_othello/league.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>

#include "kadoka_othello/artifact_adapters.hpp"
#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/capability.hpp"
#include "kadoka_othello/glicko2.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/model_descriptor.hpp"
#include "kadoka_othello/package_loader.hpp"
#include "kadoka_othello/script_evaluator.hpp"

namespace kadoka::othello {
namespace {

constexpr std::uint64_t kFnvOffset = 1469598103934665603ULL;
constexpr std::uint64_t kFnvPrime = 1099511628211ULL;

void hash_bytes(std::uint64_t& hash, const char* data, std::size_t size) noexcept {
    for (std::size_t i = 0; i < size; ++i) {
        hash ^= static_cast<unsigned char>(data[i]);
        hash *= kFnvPrime;
    }
}

void hash_text(std::uint64_t& hash, std::string_view text) noexcept {
    hash_bytes(hash, text.data(), text.size());
    const char separator = '\0';
    hash_bytes(hash, &separator, 1);
}

void hash_file(std::uint64_t& hash, const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("failed to hash league participant asset: " + path.string());
    }

    char buffer[4096];
    while (input) {
        input.read(buffer, sizeof(buffer));
        const std::streamsize count = input.gcount();
        if (count > 0) {
            hash_bytes(hash, buffer, static_cast<std::size_t>(count));
        }
    }
}

std::string to_hex(std::uint64_t value) {
    std::ostringstream out;
    out << std::hex << std::setfill('0') << std::setw(16) << value;
    return out.str();
}

/*
{
  "責務": { "append_field": "canonical な文字列に、長さを付けた1項目を追加する（#447）" },
  "処理": ["値の長さと区切りを先に書くので、項目の中身が区切り文字を含んでも別の並びと衝突しない"],
  "引数": {
    "out": "項目を追加する文字列",
    "value": "追加する値"
  }
}
*/
void append_field(std::string& out, std::string_view value) {
    out += std::to_string(value.size());
    out += ':';
    out.append(value.data(), value.size());
    out += '\n';
}

/*
{
  "責務": { "hash_runtime_artifact": "推論に使う実行コード（entry・executable・script evaluator の参照先）の内容を hash に混ぜる（#48）" },
  "処理": [
    "ラベルとファイルの大きさを先に混ぜ、別の並びと衝突しないようにする",
    "ファイルの内容は hash_file と同じ読み方で、streaming に混ぜる"
  ],
  "引数": {
    "hash": "更新中の FNV-1a の値",
    "label": "どの実行コードかを表すラベル（例: runtime.entry）",
    "path": "内容を混ぜるファイルのパス（絶対パス）"
  },
  "エラー": { "runtime_error": "ファイルの大きさを取れない時、または読めない時" },
  "補足": ["配置場所の文字列は混ぜない。同じ内容なら場所が変わっても同じ値になる"]
}
*/
void hash_runtime_artifact(
    std::uint64_t& hash,
    std::string_view label,
    const std::filesystem::path& path) {
    namespace fs = std::filesystem;
    std::error_code error;
    const std::uintmax_t size = fs::file_size(path, error);
    if (error) {
        throw std::runtime_error("failed to read league runtime artifact: " + path.string());
    }
    hash_text(hash, label);
    hash_text(hash, std::to_string(size));
    hash_file(hash, path);
}

/*
{
  "責務": { "resolve_runtime_path": "manifest 上の実行コードの参照を、manifest の置かれたフォルダ基準の絶対パスにする（#48）" },
  "処理": ["相対パスなら source_directory と連結する。絶対パスはそのまま返す"],
  "引数": {
    "manifest": "読み込み済みの宣言（source_directory を使う）",
    "reference": "manifest 上の参照（entry・executable など）"
  },
  "戻り値": { "path": "解決したパス" }
}
*/
std::filesystem::path resolve_runtime_path(
    const AIPackageManifest& manifest,
    const std::string& reference) {
    std::filesystem::path path(reference);
    if (path.is_relative()) {
        path = std::filesystem::path(manifest.source_directory) / path;
    }
    return path;
}

/*
{
  "責務": { "package_content_fingerprint": "manifest・model・model asset の内容から package の fingerprint を作る（#447）" },
  "処理": [
    "宣言の id・版・interface・entry・model と、manifest ファイルの内容を読む",
    "model descriptor の asset の id・種類・必須・内容を読む",
    "external_process・python・dynamic_library の entry の内容を読む（#48）",
    "executable が実ファイルなら内容を、command 名なら文字列を読む（#48）",
    "script evaluator asset が参照する script・program・library の内容を読む（#48）",
    "native（builtin）は実行コードが宣言の外に無いので、追加の項目を混ぜない（既存の ID を保つ）",
    "配置場所（絶対パス）と、リーグ側の設定（seed・盤面・config_hash）は含めない"
  ],
  "引数": {
    "manifest_path": "読み込んだ manifest ファイルのパス",
    "manifest": "読み込み済みの宣言"
  },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" },
  "エラー": { "runtime_error": "ファイルを読めない時" }
}
*/
std::string package_content_fingerprint(
    const std::string& manifest_path,
    const AIPackageManifest& manifest) {
    namespace fs = std::filesystem;

    std::uint64_t hash = kFnvOffset;
    hash_text(hash, manifest.id);
    hash_text(hash, manifest.version);
    hash_text(hash, package_interface_name(manifest.interface_type));
    hash_text(hash, manifest.entry);
    hash_text(hash, manifest.model);

    hash_file(hash, fs::absolute(manifest_path));

    if (!manifest.model.empty()) {
        fs::path model_path(manifest.model);
        if (model_path.is_relative()) {
            model_path = fs::path(manifest.source_directory) / model_path;
        }
        hash_file(hash, model_path);

        const ModelRootDescriptor model = load_model_root_descriptor(model_path.string());
        for (const auto& asset : model.assets) {
            hash_text(hash, asset.id);
            hash_text(hash, asset.type);
            hash_text(hash, asset.required ? "required" : "optional");
            const std::string asset_path = find_model_asset_path(model, asset.id);
            if (!asset_path.empty()) {
                hash_file(hash, asset_path);
            }

            // script evaluator の設定が参照する実行コード（script・program・library）も内容で固定する（#48）
            if (asset.type == "kadoka.script_evaluator.v1" && !asset_path.empty()) {
                const ScriptEvaluatorConfig evaluator = load_script_evaluator_config(asset_path);
                if (!evaluator.entry_path.empty()) {
                    hash_runtime_artifact(
                        hash, "runtime.evaluator_entry", fs::path(evaluator.entry_path));
                }
            }
        }
    }

    // 推論の実行コードの内容（#48）。native（builtin）は宣言の外に実行コードが無いので混ぜない
    if (manifest.interface_type != AIPackageInterface::Native &&
        manifest.interface_type != AIPackageInterface::Network &&
        !manifest.entry.empty()) {
        hash_runtime_artifact(
            hash, "runtime.entry", resolve_runtime_path(manifest, manifest.entry));
    }
    // executable は実ファイルなら内容を、command 名（PATH 上の名前）なら文字列を混ぜる。インタプリタ本体の内容は対象外
    if (!manifest.executable.empty() &&
        (manifest.interface_type == AIPackageInterface::ExternalProcess ||
         manifest.interface_type == AIPackageInterface::Python)) {
        const fs::path executable = resolve_runtime_path(manifest, manifest.executable);
        if (fs::is_regular_file(executable)) {
            hash_runtime_artifact(hash, "runtime.executable", executable);
        } else {
            hash_text(hash, "runtime.executable_name");
            hash_text(hash, manifest.executable);
        }
    }

    return std::string(kFingerprintPrefix) + to_hex(hash);
}

/*
{
  "責務": { "setting_fingerprint": "時間・定石・実行環境などの設定の値を、領域名つきの fingerprint にする（#447）" },
  "処理": ["領域名と値を canonical な文字列にして fingerprint する。領域名が違えば同じ値でも別の fingerprint になる"],
  "引数": {
    "domain": "設定の領域名（例: time-profile.v1）",
    "value": "設定の値"
  },
  "戻り値": { "string": "fnv1a64:<16桁の16進数>" }
}
*/
std::string setting_fingerprint(std::string_view domain, std::string_view value) {
    std::string text;
    append_field(text, domain);
    append_field(text, value);
    return fingerprint_bytes(text);
}

/*
{
  "責務": { "participant_fingerprints":"参加者の同一性を、内容の fingerprint の内訳と合成した値で表す（#447）" },
  "処理": [
    "package: 配置場所に依らない package の内容の fingerprint",
    "effective_config: 既定値適用後の宣言の同一性（effective_manifest_identity）",
    "league_config: 盤面・seed・config_hash・RatingPoolKey を canonical な文字列にして fingerprint する",
    "participant: 宣言の id・版と上の3つを canonical な文字列にして fingerprint する",
    "参加者 ID の末尾の16桁は participant の値を使う"
  ],
  "引数": {
    "config": "リーグ側の設定",
    "manifest": "読み込み済みの宣言"
  },
  "戻り値": { "LeagueParticipantFingerprints": "内訳と合成値" },
  "補足": ["設定の値が変わると league_config と participant が変わるため、既存の参加者 ID とは一致しなくなる（#447 の移行を参照）"]
}
*/
LeagueParticipantFingerprints participant_fingerprints(
    const LeagueParticipantConfig& config,
    const AIPackageManifest& manifest) {
    LeagueParticipantFingerprints fingerprints;
    fingerprints.package = package_content_fingerprint(config.manifest_path, manifest);
    fingerprints.effective_config = effective_manifest_identity(manifest);

    const RatingPoolKey pool{config.board_size, GameVariant::Standard, AIRole::Benchmark, 1};
    std::string league_text;
    append_field(league_text, "league-config.v2");
    append_field(league_text, std::to_string(config.board_size));
    append_field(league_text, std::to_string(config.seed));
    append_field(league_text, config.config_hash);
    append_field(league_text, rating_pool_key_text(pool));
    // 未指定（空）の時は項目自体を書かず、既存の fingerprint を変えない（#193）
    if (!config.time_profile.empty()) {
        append_field(league_text, "time-profile");
        append_field(league_text, config.time_profile);
    }
    fingerprints.league_config = fingerprint_bytes(league_text);

    std::string participant_text;
    append_field(participant_text, "participant.v2");
    append_field(participant_text, manifest.id);
    append_field(participant_text, manifest.version);
    append_field(participant_text, fingerprints.package);
    append_field(participant_text, fingerprints.effective_config);
    append_field(participant_text, fingerprints.league_config);
    fingerprints.participant = fingerprint_bytes(participant_text);
    return fingerprints;
}

std::string escape_json(std::string_view value) {
    std::string escaped;
    escaped.reserve(value.size() + 8);
    for (const char ch : value) {
        switch (ch) {
            case '\\': escaped += "\\\\"; break;
            case '"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += ch; break;
        }
    }
    return escaped;
}

std::uint64_t mix64(std::uint64_t value) noexcept {
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30U)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27U)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31U);
}

std::uint64_t game_seed(
    std::uint64_t league_seed,
    std::uint64_t participant_seed,
    std::size_t game_index,
    std::uint64_t salt) noexcept {
    std::uint64_t seed = mix64(
        league_seed ^
        participant_seed ^
        (static_cast<std::uint64_t>(game_index) * 0x9e3779b97f4a7c15ULL) ^
        salt);
    return seed == 0 ? 1 : seed;
}

std::string make_reproducibility_key(
    const LeagueParticipant& black,
    const LeagueParticipant& white,
    std::size_t game_index,
    std::uint64_t league_seed) {
    std::uint64_t hash = kFnvOffset;
    hash_text(hash, black.participant_id);
    hash_text(hash, white.participant_id);
    hash_text(hash, std::to_string(game_index));
    hash_text(hash, std::to_string(league_seed));
    return "run-" + to_hex(hash);
}

LeagueGameOutcome outcome_from_summary(const HeadlessSummary& summary) {
    if (summary.games != 1) {
        throw std::logic_error("league game must contain exactly one headless game");
    }
    if (summary.black_wins == 1) return LeagueGameOutcome::BlackWin;
    if (summary.white_wins == 1) return LeagueGameOutcome::WhiteWin;
    if (summary.draws == 1) return LeagueGameOutcome::Draw;
    throw std::logic_error("league game summary has no result");
}

/*
{
  "責務": { "updated_glicko": "1対局の結果で1参加者の Glicko-2 の値と W/D/L を更新する（#195）" },
  "処理": [
    "対局を1 rating period とし、相手の更新前の値で glicko2_update を呼ぶ",
    "W/D/L を得点（1・0.5・0）で数える"
  ],
  "引数": {
    "current": "更新前の参加者の値",
    "opponent": "対局相手の更新前の値",
    "score": "自分の得点（勝ち 1、引き分け 0.5、負け 0）"
  },
  "戻り値": "更新後の LeagueRating",
  "エラー": "Glicko-2 の入力が不正、または結果が有限でない時は例外にする",
  "補足": ["league は1対局ごとに period を作るため、同じ記録の順序なら結果も同じになる"]
}
*/
LeagueRating updated_glicko(
    const LeagueRating& current,
    const LeagueRating& opponent,
    double score) {
    const Glicko2Rating next = glicko2_update(
        Glicko2Rating{current.rating, current.deviation, current.volatility},
        {Glicko2Game{
            Glicko2Rating{opponent.rating, opponent.deviation, opponent.volatility},
            score}});

    LeagueRating updated = current;
    updated.rating = next.rating;
    updated.deviation = next.deviation;
    updated.volatility = next.volatility;
    ++updated.games;
    if (score > 0.5) ++updated.wins;
    else if (score < 0.5) ++updated.losses;
    else ++updated.draws;
    // 更新後の値が有限であることを境界で確かめ、NaN を次の対局へ渡さない（#32）
    validate_league_rating(updated);
    return updated;
}

void update_ratings(
    LeagueRating& black,
    LeagueRating& white,
    LeagueGameOutcome outcome) {
    const LeagueRating black_before = black;
    const LeagueRating white_before = white;
    const double black_score = outcome == LeagueGameOutcome::BlackWin
        ? 1.0
        : outcome == LeagueGameOutcome::WhiteWin ? 0.0 : 0.5;
    const double white_score = 1.0 - black_score;

    black = updated_glicko(black_before, white_before, black_score);
    white = updated_glicko(white_before, black_before, white_score);
}

/*
{
  "責務": { "write_side_ai_metrics": "手番側ごとの AI 呼び出しの集計を JSON のオブジェクトとして書く（#196）" },
  "処理": [
    "値が無い時は null を書く。0 の集計と未記録を区別するため",
    "項目名は HeadlessAIMetrics の名前と同じにする"
  ],
  "引数": { "output": "書き出し先", "metrics": "手番側の集計。未記録なら未設定" },
  "副作用": "output へ JSON の値を書く。キーは呼び出し側が書く"
}
*/
void write_side_ai_metrics(
    std::ostream& output,
    const std::optional<HeadlessAIMetrics>& metrics) {
    if (!metrics.has_value()) {
        output << "null";
        return;
    }
    const HeadlessAIMetrics& m = *metrics;
    output << "{\"calls\":" << m.calls << ",\"total_think_us\":" << m.total_think_us
           << ",\"max_think_us\":" << m.max_think_us << ",\"total_nodes\":" << m.total_nodes
           << ",\"node_reports\":" << m.node_reports << ",\"total_simulations\":" << m.total_simulations
           << ",\"simulation_reports\":" << m.simulation_reports << ",\"max_depth\":" << m.max_depth
           << ",\"depth_reports\":" << m.depth_reports << ",\"total_search_effort\":" << m.total_search_effort
           << ",\"search_effort_reports\":"
           << m.search_effort_reports
           // 呼び出しごとの標本と、不正な提案の石数（#197）。p50・p95 と slice 帰属の元になる
           << ",\"samples\":[";
    for (std::size_t i = 0; i < m.call_samples.size(); ++i) {
        if (i > 0)
            output << ',';
        output << "{\"us\":" << m.call_samples[i].think_us << ",\"discs\":" << m.call_samples[i].discs << "}";
    }
    output << "],\"invalid\":[";
    for (std::size_t i = 0; i < m.invalid_discs.size(); ++i) {
        if (i > 0)
            output << ',';
        output << m.invalid_discs[i];
    }
    output << "]}";
}

/*
{
  "責務": { "write_game_log": "対局の記録を kadoka.league_game.v2 の1行の JSON として書く（#447）" },
  "処理": [
    "v1 の項目（対局の結果・Rating・metrics）は同じ名前で書く",
    "v2 の項目（RatingPool・variant・各 fingerprint・失敗理由・metrics_ref）を加える",
    "metrics_ref が無ければ null を書く"
  ],
  "引数": {
    "output": "書き出す先",
    "record": "書く対局の記録"
  },
  "副作用": "output に1行を追加する",
  "戻り値": [],
  "エラー": { "std::invalid_argument": "Rating か deviation が有限でない時。何も書かずに投げる（#32）" },
  "補足": ["v1 の読み手は、未知の項目を無視すれば従来どおり読める"]
}
*/
void write_game_log(std::ostream& output, const LeagueGameRecord& record) {
    // 無効な Rating を JSON へ書くと読めない値になるため、書く前に拒否する（#32）
    if (!std::isfinite(record.black_rating_before) ||
        !std::isfinite(record.white_rating_before) ||
        !std::isfinite(record.black_rating_after) ||
        !std::isfinite(record.white_rating_after) ||
        !std::isfinite(record.black_deviation_before) ||
        !std::isfinite(record.white_deviation_before) ||
        !std::isfinite(record.black_deviation_after) ||
        !std::isfinite(record.white_deviation_after)) {
        throw std::invalid_argument("league game record rating must be finite");
    }
    output << "{\"format\":\"kadoka.league_game.v2\""
           << ",\"game_id\":\"" << escape_json(record.game_id) << "\""
           << ",\"reproducibility_key\":\""
           << escape_json(record.reproducibility_key) << "\""
           << ",\"black\":\"" << escape_json(record.black_participant_id) << "\""
           << ",\"white\":\"" << escape_json(record.white_participant_id) << "\""
           << ",\"board_size\":" << record.board_size
           << ",\"black_seed\":" << record.black_seed
           << ",\"white_seed\":" << record.white_seed
           << ",\"outcome\":\"" << league_outcome_name(record.outcome) << "\""
           << ",\"black_discs\":" << record.black_discs
           << ",\"white_discs\":" << record.white_discs
           << ",\"elapsed_us\":" << record.elapsed_us
           << ",\"turns\":" << record.metrics.turns
           << ",\"ai_calls\":" << record.metrics.ai_calls
           << ",\"invalid_attempts\":" << record.metrics.invalid_move_attempts
           << ",\"total_ai_think_us\":" << record.metrics.total_ai_think_us
           << ",\"max_ai_think_us\":" << record.metrics.max_ai_think_us
           << ",\"total_nodes\":" << record.metrics.total_nodes
           << ",\"node_reports\":" << record.metrics.node_reports
           << ",\"total_simulations\":" << record.metrics.total_simulations
           << ",\"simulation_reports\":" << record.metrics.simulation_reports
           << ",\"max_depth\":" << record.metrics.max_depth
           << ",\"depth_reports\":" << record.metrics.depth_reports
           << ",\"total_search_effort\":" << record.metrics.total_search_effort
           << ",\"search_effort_reports\":" << record.metrics.search_effort_reports
           << ",\"black_ai\":";
    write_side_ai_metrics(output, record.black_ai_metrics);
    output << ",\"white_ai\":";
    write_side_ai_metrics(output, record.white_ai_metrics);
    output << ",\"black_rating_before\":" << record.black_rating_before
           << ",\"white_rating_before\":" << record.white_rating_before
           << ",\"black_deviation_before\":" << record.black_deviation_before
           << ",\"white_deviation_before\":" << record.white_deviation_before
           << ",\"black_rating_after\":" << record.black_rating_after
           << ",\"white_rating_after\":" << record.white_rating_after
           << ",\"black_deviation_after\":" << record.black_deviation_after
           << ",\"white_deviation_after\":" << record.white_deviation_after
           << ",\"schema_version\":" << record.schema_version << ",\"rating_pool\":\""
           << rating_pool_key_text(record.rating_pool) << "\"" << ",\"variant\":\""
           << game_variant_name(record.rating_pool.variant) << "\"" << ",\"role\":\"benchmark\""
           << ",\"rules_version\":" << record.rating_pool.rules_version;
    // 時間制御は未指定の時は書かない。既存の記録の形式を変えないため（#195）
    if (!record.rating_pool.time_profile.empty()) {
        output << ",\"rating_time_profile\":\"" << escape_json(record.rating_pool.time_profile) << "\"";
    }
    output << ",\"black_participant_fingerprint\":\"" << escape_json(record.black_participant_fingerprint) << "\""
           << ",\"white_participant_fingerprint\":\"" << escape_json(record.white_participant_fingerprint) << "\""
           << ",\"time_profile_fingerprint\":\"" << escape_json(record.time_profile_fingerprint) << "\""
           << ",\"opening_set_fingerprint\":\"" << escape_json(record.opening_set_fingerprint) << "\""
           << ",\"execution_environment_fingerprint\":\"" << escape_json(record.execution_environment_fingerprint)
           << "\"" << ",\"failure_reason\":\"" << league_failure_reason_name(record.failure_reason) << "\"";
    if (record.metrics_ref.has_value()) {
        const ArtifactRef& ref = *record.metrics_ref;
        output << ",\"metrics_ref\":{\"type\":\"" << artifact_type_name(ref.type)
               << "\",\"fingerprint\":\"" << escape_json(ref.fingerprint) << "\"";
        if (ref.locator.has_value()) {
            output << ",\"locator\":\"" << escape_json(*ref.locator) << "\"";
        }
        output << "}";
    } else {
        output << ",\"metrics_ref\":null";
    }
    output << "}\n";
}

void write_position_dataset(
    std::ostream& output,
    const LeagueGameRecord& record,
    const std::string& raw_snapshots) {
    std::istringstream lines(raw_snapshots);
    std::string snapshot;
    while (std::getline(lines, snapshot)) {
        if (snapshot.empty()) continue;
        output << "{\"format\":\"kadoka.league_position.v1\""
               << ",\"game_id\":\"" << escape_json(record.game_id) << "\""
               << ",\"black\":\"" << escape_json(record.black_participant_id) << "\""
               << ",\"white\":\"" << escape_json(record.white_participant_id) << "\""
               << ",\"board_size\":" << record.board_size
               << ",\"snapshot\":" << snapshot
               << "}\n";
    }
}

/*
{
  "責務": { "require_league_compatibility": "AI の宣言がリーグの対局を行えるかを、対局の前に確かめる（#456）" },
  "処理": [
    "宣言の盤面・規則・役割を、標準規則・Benchmark の役割・指定の盤面の一辺と照らす",
    "拒否された時は、理由の名前を含む invalid_argument を投げる"
  ],
  "引数": {
    "manifest": "確かめる AI package の宣言",
    "board_size": "リーグの盤面の一辺"
  },
  "エラー": { "invalid_argument": "宣言がリーグの対局に対応しない時" },
  "補足": ["リーグは評価の役割（Benchmark）で対局するため、プレイヤーの選択可能な盤面の判定は受けない"]
}
*/
void require_league_compatibility(
    const AIPackageManifest& manifest,
    std::size_t board_size) {
    const MatchRequest request{
        board_size,
        GameVariant::Standard,
        AIRole::Benchmark,
    };
    const CapabilityCheck check =
        check_compatibility(manifest.capability, request);
    if (!check.ok) {
        throw std::invalid_argument(
            "AI package is not compatible with the league match: " +
            manifest.id + " (" +
            std::string(capability_error_name(check.error)) + ")");
    }
}

/*
{
  "責務": { "run_league_game": "1 対局を行い、対局ごとに新しい AI の実体を使う（#444）" },
  "処理": [
    "package は読み込み済みのものを使い、この対局のために実体だけを作る",
    "実体は対局の終わりに end_game で閉じる。次の対局へ状態を残さない"
  ],
  "引数": {
    "black・white": "参加者",
    "black_package・white_package": "参加者の読み込み済み package（リーグ全体で一度だけ読む）",
    "game_index": "対局の番号。seed の導出に使う",
    "config": "リーグの実行設定",
    "outputs": "出力先"
  },
  "戻り値": { "LeagueGameRecord": "対局の記録" },
  "エラー": { "invalid_argument": "盤面、または時間制御が黒と白で違う時。対局の前に拒否する（#195）" },
  "補足": ["各対局者のマニフェストの time_control をその対局者だけに適用する。無い参加者は従来どおり無制限"]
}
*/
LeagueGameRecord run_league_game(
    const LeagueParticipant& black,
    const LeagueParticipant& white,
    const LoadedAIPackage& black_package,
    const LoadedAIPackage& white_package,
    std::size_t game_index,
    const LeagueRunConfig& config,
    LeagueRating& black_rating,
    LeagueRating& white_rating,
    const LeagueRunOutputs& outputs) {
    if (black.config.board_size != white.config.board_size) {
        throw std::invalid_argument("league participants must use the same board size");
    }
    // 時間制御が違う二人は同じ Rating の pool に入れない。対局の前に拒否する（#195）
    if (black.config.time_profile != white.config.time_profile) {
        throw std::invalid_argument("league participants must use the same time profile");
    }
    // ラベルと強制される時間制御の一致を、対局の前に検査する
    require_time_profile_matches_control(black, &white);
    require_time_profile_matches_control(white, &black);

    const std::uint64_t black_seed = game_seed(
        config.seed,
        black.config.seed,
        game_index,
        0x424c41434bULL);
    const std::uint64_t white_seed = game_seed(
        config.seed,
        white.config.seed,
        game_index,
        0x5748495445ULL);

    HeadlessConfig headless;
    headless.board_size = black.config.board_size;
    headless.games = 1;
    headless.seed = config.seed;
    headless.max_invalid_attempts_per_turn = config.max_invalid_attempts_per_turn;
    headless.write_json_lines = outputs.position_dataset != nullptr;
    headless.collect_metrics = config.collect_metrics;
    // リーグでは、再試行の上限を超えた参加者は投了扱いにして、リーグ全体は続ける
    headless.forfeit_on_retry_limit = true;
    // 各対局者のマニフェストの time_control を、その対局者だけに適用する。
    // リーグには CLI の時間制御の指定が無いので、マニフェストだけを使う（time_profile のラベルとは別の仕組み）
    apply_manifest_time_controls(
        headless, false, black.manifest.time_control, white.manifest.time_control);
    headless.clock = config.clock;
    // 開始手順を使う時は、どの集合かを記録に残すため opening_set が必要（#317）
    if (!config.opening_moves.empty() && config.opening_set == "none") {
        throw std::invalid_argument("league opening_moves require a named opening_set");
    }
    headless.opening_moves = config.opening_moves;
    const std::string game_id = generate_game_ulid();
    headless.record_game_id = game_id;

    // 対局ごとに実体を作る。実体の状態（乱数・記憶・外部プロセス）はこの対局だけのもの
    const MatchAIContext black_context{game_id, black.participant_id, black_seed};
    const MatchAIContext white_context{game_id, white.participant_id, white_seed};
    const auto black_engine = black_package.create_match_instance(black_context);
    const auto white_engine = white_package.create_match_instance(white_context);
    black_engine->start_game(black_context);
    white_engine->start_game(white_context);

    std::ostringstream raw_dataset;
    std::ostream* dataset_stream =
        outputs.position_dataset != nullptr ? &raw_dataset : nullptr;

    const auto start = std::chrono::steady_clock::now();
    const HeadlessSummary summary = run_games(
        headless,
        AIPackage{black_engine.get()},
        AIPackage{white_engine.get()},
        dataset_stream,
        outputs.board_state_output,
        outputs.game_aux_output);
    const auto end = std::chrono::steady_clock::now();
    black_engine->end_game();
    white_engine->end_game();

    LeagueGameRecord record;
    record.game_id = headless.record_game_id;
    record.reproducibility_key =
        make_reproducibility_key(black, white, game_index, config.seed);
    record.black_participant_id = black.participant_id;
    record.white_participant_id = white.participant_id;
    record.board_size = black.config.board_size;
    record.black_seed = black_seed;
    record.white_seed = white_seed;
    record.outcome = outcome_from_summary(summary);
    record.black_discs = summary.total_black_discs;
    record.white_discs = summary.total_white_discs;
    record.elapsed_us = std::chrono::duration<double, std::micro>(end - start).count();
    record.metrics = summary;
    if (config.collect_metrics) {
        record.black_ai_metrics = summary.black_ai_metrics;
        record.white_ai_metrics = summary.white_ai_metrics;
    }
    // Rating の単位は参加者の時間制御で分ける。白と黒は対局前に同じ値だと確かめてある（#195）
    record.rating_pool = RatingPoolKey{
        black.config.board_size, GameVariant::Standard, AIRole::Benchmark, 1, black.config.time_profile,
    };
    record.black_participant_fingerprint = black.fingerprints.participant;
    record.white_participant_fingerprint = white.fingerprints.participant;
    record.time_profile_fingerprint =
        setting_fingerprint("time-profile.v1", config.time_profile);
    record.opening_set_fingerprint =
        setting_fingerprint("opening-set.v1", config.opening_set);
    record.execution_environment_fingerprint =
        setting_fingerprint("execution-environment.v1", config.execution_environment);
    // 投了扱いは1対局に1回まで。時間切れ・異常終了などは、勝敗に隠さず独立した理由として記録する（#194）
    record.failure_reason = league_failure_reason_from_summary(summary);
    record.black_rating_before = black_rating.rating;
    record.white_rating_before = white_rating.rating;
    record.black_deviation_before = black_rating.deviation;
    record.white_deviation_before = white_rating.deviation;

    update_ratings(black_rating, white_rating, record.outcome);

    record.black_rating_after = black_rating.rating;
    record.white_rating_after = white_rating.rating;
    record.black_deviation_after = black_rating.deviation;
    record.white_deviation_after = white_rating.deviation;

    if (outputs.game_log != nullptr) {
        write_game_log(*outputs.game_log, record);
    }
    if (outputs.position_dataset != nullptr) {
        write_position_dataset(
            *outputs.position_dataset,
            record,
            raw_dataset.str());
    }
    return record;
}

}  // namespace

namespace {

// 強制される時間制御として、マニフェストの time_control を読む。無い・無制限は同じ「無制限」として扱う
TimeControl enforced_time_control(const LeagueParticipant& participant) {
    if (!participant.manifest.time_control.has_value() ||
        participant.manifest.time_control->mode == TimeControlMode::Unlimited) {
        return TimeControl{};
    }
    return *participant.manifest.time_control;
}

}  // namespace

/*
{
  "責務": { "require_time_profile_matches_control": "time_profile のラベルと強制される時間制御の整合を検査する" },
  "処理": ["ラベルが空なのに時間制御が強制される参加者を拒否する", "同じ pool の二者で強制される時間制御が違えば拒否する"],
  "引数": { "participant": "検査する参加者", "other": "同じ pool の比較相手。nullptr ならラベルだけ検査する" },
  "エラー": ["違反時に std::invalid_argument"]
}
*/
void require_time_profile_matches_control(
    const LeagueParticipant& participant, const LeagueParticipant* other) {
    const TimeControl mine = enforced_time_control(participant);
    if (mine.mode != TimeControlMode::Unlimited && participant.config.time_profile.empty()) {
        throw std::invalid_argument(
            "league participant enforces a time control but has an empty time profile");
    }
    if (other == nullptr) return;
    const TimeControl theirs = enforced_time_control(*other);
    const bool same = mine.mode == theirs.mode && mine.move_limit_ms == theirs.move_limit_ms &&
                      mine.bank_ms == theirs.bank_ms &&
                      (mine.mode == TimeControlMode::Unlimited || mine.on_timeout == theirs.on_timeout);
    if (!same) {
        throw std::invalid_argument(
            "league participants in the same pool must enforce the same time control");
    }
}

const char* league_outcome_name(LeagueGameOutcome outcome) noexcept {
    switch (outcome) {
        case LeagueGameOutcome::BlackWin: return "black_win";
        case LeagueGameOutcome::WhiteWin: return "white_win";
        case LeagueGameOutcome::Draw: return "draw";
    }
    return "unknown";
}

LeagueParticipant load_league_participant(LeagueParticipantConfig config) {
    if (config.manifest_path.empty()) {
        throw std::invalid_argument("league participant requires manifest_path");
    }
    if (config.board_size < 4 || config.board_size % 2 != 0) {
        throw std::invalid_argument("league participant board size must be even and >= 4");
    }

    LeagueParticipant participant;
    participant.config = std::move(config);
    participant.manifest = load_ai_manifest(participant.config.manifest_path);

    require_league_compatibility(
        participant.manifest,
        participant.config.board_size);

    participant.fingerprints = participant_fingerprints(
        participant.config,
        participant.manifest);
    // 末尾の16桁は参加者の fingerprint。プレフィックスは ID に含めない
    const std::string_view participant_hex =
        std::string_view(participant.fingerprints.participant)
            .substr(kFingerprintPrefix.size());
    participant.participant_id =
        participant.manifest.id + "@" + participant.manifest.version +
        ":b" + std::to_string(participant.config.board_size) +
        ":s" + std::to_string(participant.config.seed) +
        ":h" + std::string(participant_hex);
    return participant;
}

/*
{
  "責務": { "validate_league_rating": "1参加者の LeagueRating が Glicko-2 の入力として有効かを確かめる" },
  "処理": [
    "rating と deviation が有限値であることを確かめる",
    "deviation が正であることを確かめる",
    "volatility が有限かつ正であることを確かめる"
  ],
  "引数": { "rating": "確かめる値" },
  "戻り値": [],
  "エラー": { "std::invalid_argument": "rating・deviation・volatility のいずれかが有限でない、または条件を外れる時" },
  "補足": ["NaN や無限大は比較・更新・JSON 出力へ伝播するため、境界で必ず拒否する（#32）"]
}
*/
void validate_league_rating(const LeagueRating& rating) {
    if (!std::isfinite(rating.rating)) {
        throw std::invalid_argument("league rating must be finite");
    }
    if (!std::isfinite(rating.deviation) || rating.deviation <= 0.0) {
        throw std::invalid_argument(
            "league rating deviation must be positive and finite");
    }
    if (!std::isfinite(rating.volatility) || rating.volatility <= 0.0) {
        throw std::invalid_argument(
            "league rating volatility must be positive and finite");
    }
}

LeagueRunResult run_league_schedule(
    const std::vector<LeagueParticipant>& participants,
    const std::vector<LeagueRating>& initial_ratings,
    const std::vector<LeaguePairing>& pairings,
    const LeagueRunConfig& config,
    const LeagueRunOutputs& outputs) {
    if (participants.size() < 2) {
        throw std::invalid_argument(
            "league requires at least two participants");
    }
    if (initial_ratings.size() != participants.size()) {
        throw std::invalid_argument(
            "initial rating count must match participant count");
    }
    // 初期値の NaN・無限大は一手も打つ前に拒否する（#32）
    for (const LeagueRating& initial : initial_ratings) {
        validate_league_rating(initial);
    }
    if (pairings.empty()) {
        throw std::invalid_argument(
            "league schedule must contain at least one pairing");
    }
    if (config.games_per_color == 0) {
        throw std::invalid_argument(
            "games_per_color must be greater than zero");
    }
    if ((outputs.board_state_output == nullptr) !=
        (outputs.game_aux_output == nullptr)) {
        throw std::invalid_argument(
            "League Game Record requires both BoardState and GameAux outputs");
    }

    const std::size_t board_size =
        participants.front().config.board_size;
    for (const auto& participant : participants) {
        if (participant.config.board_size != board_size) {
            throw std::invalid_argument(
                "one league run requires one board size");
        }
    }
    // 対局の前に全参加者の互換性を確かめ、一手も打たずに拒否する（#456）
    for (const auto& participant : participants) {
        require_league_compatibility(participant.manifest, board_size);
    }

    // package はリーグ全体で一度だけ読み、対局ごとの実体は run_league_game で作る（#444）
    std::vector<LoadedAIPackage> packages;
    packages.reserve(participants.size());
    for (const auto& participant : participants) {
        packages.push_back(load_ai_package(participant.manifest));
    }

    LeagueRunResult result;
    std::vector<LeagueRating> ratings = initial_ratings;
    std::size_t game_index = 0;

    for (const LeaguePairing pairing : pairings) {
        if (pairing.first >= participants.size() ||
            pairing.second >= participants.size() ||
            pairing.first == pairing.second) {
            throw std::invalid_argument(
                "league schedule contains invalid participant indexes");
        }

        for (std::size_t round = 0;
             round < config.games_per_color;
             ++round) {
            result.games.push_back(run_league_game(
                participants[pairing.first],
                participants[pairing.second],
                packages[pairing.first],
                packages[pairing.second],
                game_index++,
                config,
                ratings[pairing.first],
                ratings[pairing.second],
                outputs));

            result.games.push_back(run_league_game(
                participants[pairing.second],
                participants[pairing.first],
                packages[pairing.second],
                packages[pairing.first],
                game_index++,
                config,
                ratings[pairing.second],
                ratings[pairing.first],
                outputs));
        }
    }

    result.table.reserve(participants.size());
    for (std::size_t i = 0; i < participants.size(); ++i) {
        result.table.push_back(
            LeagueTableEntry{participants[i], ratings[i]});
    }
    std::sort(
        result.table.begin(),
        result.table.end(),
        [](const LeagueTableEntry& lhs,
           const LeagueTableEntry& rhs) {
            if (lhs.rating.rating != rhs.rating.rating) {
                return lhs.rating.rating > rhs.rating.rating;
            }
            return lhs.participant.participant_id <
                rhs.participant.participant_id;
        });
    return result;
}

LeagueRunResult run_round_robin_league(
    const std::vector<LeagueParticipant>& participants,
    const LeagueRunConfig& config,
    std::ostream* game_log,
    std::ostream* position_dataset) {
    if (participants.size() < 2) {
        throw std::invalid_argument(
            "league requires at least two participants");
    }

    std::vector<LeaguePairing> pairings;
    for (std::size_t first = 0;
         first < participants.size();
         ++first) {
        for (std::size_t second = first + 1;
             second < participants.size();
             ++second) {
            pairings.push_back({first, second});
        }
    }

    return run_league_schedule(
        participants,
        std::vector<LeagueRating>(participants.size()),
        pairings,
        config,
        LeagueRunOutputs{
            game_log,
            position_dataset,
            nullptr,
            nullptr,
        });
}

/*
{
  "責務": { "rating_pool_key_text": "RatingPoolKey を比較と記録に使う canonical な文字列にする（#447）" },
  "引数": { "key": "文字列にする pool の鍵" },
  "戻り値": { "string": "pool.v1:b<盤面>:<規則名>:<役割名>:r<規則の版>。時間制御があれば末尾に :time-<profile>" },
  "エラー": { "invalid_argument": "役割が Benchmark 以外、または時間制御に英数字・._- 以外が含まれる時" }
}
*/
std::string rating_pool_key_text(const RatingPoolKey& key) {
    if (key.role != AIRole::Benchmark) {
        throw std::invalid_argument("league rating pool supports only the benchmark role");
    }
    std::string text = "pool.v1:b" + std::to_string(key.board_size) + ":" +
                       std::string(game_variant_name(key.variant)) + ":benchmark:r" + std::to_string(key.rules_version);
    // 時間制御は未指定（空）の時だけ項目を書かない。既存の pool の文字列を変えないため（#195）
    if (!key.time_profile.empty()) {
        // 区切り文字（: と |）と JSON の引用符を壊す文字は、canonical text に入れない
        for (const char c : key.time_profile) {
            const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                                 c == '.' || c == '_' || c == '-';
            if (!allowed) {
                throw std::invalid_argument(
                    "league rating pool time_profile must use only letters, digits, '.', '_' or '-'");
            }
        }
        text += ":time-" + key.time_profile;
    }
    return text;
}

/*
{
  "責務": { "league_failure_reason_name": "失敗理由を JSON 用の文字列にする（#447）" },
  "引数": { "reason": "変換する失敗理由" },
  "戻り値": { "string_view": "none・retry_limit_forfeit・unknown のいずれか" }
}
*/
std::string_view league_failure_reason_name(LeagueFailureReason reason) noexcept {
    switch (reason) {
        case LeagueFailureReason::None: return "none";
        case LeagueFailureReason::RetryLimitForfeit: return "retry_limit_forfeit";
        case LeagueFailureReason::Timeout: return "timeout";
        case LeagueFailureReason::AiError: return "ai_error";
        case LeagueFailureReason::AiCancelled: return "ai_cancelled";
        case LeagueFailureReason::Unknown: return "unknown";
    }
    return "unknown";
}

/*
{
  "責務": { "league_failure_reason_from_summary": "1 対局の集計から、リーグの失敗理由を決める（#194）" },
  "処理": [
    "時間切れ・異常終了・中断の数を優先して見る。再試行はしない失敗を、再試行の上限より先に返す",
    "どれも無く投了があれば、再試行の上限による投了とする",
    "投了が無ければ None"
  ],
  "引数": { "summary": "1 対局の Headless の集計" },
  "戻り値": { "LeagueFailureReason": "対局の失敗理由" }
}
*/
LeagueFailureReason league_failure_reason_from_summary(const HeadlessSummary& summary) noexcept {
    if (summary.timeouts > 0) return LeagueFailureReason::Timeout;
    if (summary.ai_errors > 0) return LeagueFailureReason::AiError;
    if (summary.ai_cancellations > 0) return LeagueFailureReason::AiCancelled;
    if (summary.forfeits > 0) return LeagueFailureReason::RetryLimitForfeit;
    return LeagueFailureReason::None;
}

namespace {

/*
{
  "責務": { "is_forfeit_reason": "失敗理由が投了扱いの理由かを調べる。投了の数の読み込みに使う（#194）" },
  "引数": { "reason": "調べる失敗理由" },
  "戻り値": { "bool": "投了扱いの理由なら true。None と Unknown は false" }
}
*/
bool is_forfeit_reason(LeagueFailureReason reason) noexcept {
    return reason == LeagueFailureReason::RetryLimitForfeit ||
           reason == LeagueFailureReason::Timeout ||
           reason == LeagueFailureReason::AiError ||
           reason == LeagueFailureReason::AiCancelled;
}

/*
{
  "責務": { "require_member": "JSON オブジェクトの必須の項目を取り出す（#447）" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "JsonValue": "項目の値への参照" },
  "エラー": { "invalid_argument": "項目が無い時" }
}
*/
const JsonValue& require_member(const JsonValue& object, std::string_view key) {
    const JsonValue* value = object.find(key);
    if (value == nullptr) {
        throw std::invalid_argument(
            "league game record is missing field: " + std::string(key));
    }
    return *value;
}

/*
{
  "責務": { "read_text": "必須の文字列の項目を読む（#447）" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "string": "項目の文字列" },
  "エラー": { "invalid_argument": "項目が無い、または文字列でない時" }
}
*/
std::string read_text(const JsonValue& object, std::string_view key) {
    const JsonValue& value = require_member(object, key);
    if (value.kind != JsonValue::Kind::String) {
        throw std::invalid_argument(
            "league game record field must be a string: " + std::string(key));
    }
    return value.string;
}

/*
{
  "責務": { "read_optional_text": "省略できる文字列の項目を読む。無ければ空文字（#447）" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "string": "項目の文字列。無い時は空" },
  "エラー": { "invalid_argument": "項目はあるが文字列でない時" }
}
*/
std::string read_optional_text(const JsonValue& object, std::string_view key) {
    if (object.find(key) == nullptr) return {};
    return read_text(object, key);
}

/*
{
  "責務": { "read_number": "必須の数値の項目を読む（#447）" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "double": "項目の数値" },
  "エラー": { "invalid_argument": "項目が無い、または数値でない時" }
}
*/
double read_number(const JsonValue& object, std::string_view key) {
    const JsonValue& value = require_member(object, key);
    if (value.kind != JsonValue::Kind::Number) {
        throw std::invalid_argument(
            "league game record field must be a number: " + std::string(key));
    }
    return value.number;
}

/*
{
  "責務": { "read_count": "必須の非負の整数の項目を読む（#447）" },
  "引数": { "object": "読む JSON オブジェクト", "key": "項目名" },
  "戻り値": { "uint64_t": "項目の整数" },
  "エラー": { "invalid_argument": "整数でない、または負の時" }
}
*/
std::uint64_t read_count(const JsonValue& object, std::string_view key) {
    const double value = read_number(object, key);
    if (value < 0.0 || std::floor(value) != value) {
        throw std::invalid_argument(
            "league game record field must be a non-negative integer: " + std::string(key));
    }
    return static_cast<std::uint64_t>(value);
}

/*
{
  "責務": { "parse_outcome_name": "対局の結果の名前を enum に戻す（#447）" },
  "引数": { "value": "black_win・white_win・draw のいずれか" },
  "戻り値": { "LeagueGameOutcome": "対局の結果" },
  "エラー": { "invalid_argument": "未知の結果名の時" }
}
*/
LeagueGameOutcome parse_outcome_name(std::string_view value) {
    if (value == "black_win") return LeagueGameOutcome::BlackWin;
    if (value == "white_win") return LeagueGameOutcome::WhiteWin;
    if (value == "draw") return LeagueGameOutcome::Draw;
    throw std::invalid_argument("unsupported league game outcome: " + std::string(value));
}

/*
{
  "責務": { "parse_failure_reason_name": "失敗理由の名前を enum に戻す（#447）" },
  "引数": { "value": "none・retry_limit_forfeit・unknown のいずれか" },
  "戻り値": { "LeagueFailureReason": "失敗理由" },
  "エラー": { "invalid_argument": "未知の名前の時" }
}
*/
LeagueFailureReason parse_failure_reason_name(std::string_view value) {
    if (value == "none") return LeagueFailureReason::None;
    if (value == "retry_limit_forfeit") return LeagueFailureReason::RetryLimitForfeit;
    if (value == "timeout") return LeagueFailureReason::Timeout;
    if (value == "ai_error") return LeagueFailureReason::AiError;
    if (value == "ai_cancelled") return LeagueFailureReason::AiCancelled;
    if (value == "unknown") return LeagueFailureReason::Unknown;
    throw std::invalid_argument("unsupported league failure reason: " + std::string(value));
}

/*
{
  "責務": { "read_metrics": "記録の metrics 項目から HeadlessSummary を組み立てる（#447）" },
  "処理": [
    "対局の結果と石数は記録の本体から組み立て、metrics の項目は同じ名前で読む",
    "v1 は投了を記録していないため forfeits は 0 にする"
  ],
  "引数": {
    "json": "読む JSON オブジェクト",
    "record": "結果と石数を読み終えた記録",
    "forfeits": "投了扱いの対局数"
  },
  "戻り値": { "HeadlessSummary": "対局1件の集計" },
  "補足": ["writer の名前（invalid_attempts など）と HeadlessSummary の項目名の対応をここに閉じ込める"]
}
*/
HeadlessSummary read_metrics(
    const JsonValue& json,
    const LeagueGameRecord& record,
    std::size_t forfeits) {
    HeadlessSummary summary;
    summary.games = 1;
    summary.black_wins = record.outcome == LeagueGameOutcome::BlackWin ? 1 : 0;
    summary.white_wins = record.outcome == LeagueGameOutcome::WhiteWin ? 1 : 0;
    summary.draws = record.outcome == LeagueGameOutcome::Draw ? 1 : 0;
    summary.forfeits = forfeits;
    summary.total_black_discs = record.black_discs;
    summary.total_white_discs = record.white_discs;
    summary.total_disc_difference =
        static_cast<std::int64_t>(record.black_discs) -
        static_cast<std::int64_t>(record.white_discs);
    summary.turns = read_count(json, "turns");
    summary.ai_calls = read_count(json, "ai_calls");
    summary.invalid_move_attempts = read_count(json, "invalid_attempts");
    summary.total_ai_think_us = read_number(json, "total_ai_think_us");
    summary.max_ai_think_us = read_number(json, "max_ai_think_us");
    summary.total_nodes = read_count(json, "total_nodes");
    summary.node_reports = read_count(json, "node_reports");
    summary.total_simulations = read_count(json, "total_simulations");
    summary.simulation_reports = read_count(json, "simulation_reports");
    summary.max_depth = read_count(json, "max_depth");
    summary.depth_reports = read_count(json, "depth_reports");
    summary.total_search_effort = read_number(json, "total_search_effort");
    summary.search_effort_reports = read_count(json, "search_effort_reports");
    return summary;
}

/*
{
  "責務": { "read_call_samples": "手番側の呼び出しごとの標本を記録から読む（#197）" },
  "処理": [
    "samples の各要素から思考時間（us）と石数（discs）を読む",
    "samples が無い、または配列でない時は例外にする。標本だけ無い形式は作らない"
  ],
  "引数": { "side": "手番側の集計の JSON オブジェクト", "key": "black_ai または white_ai（エラー表示用）" },
  "戻り値": { "vector<HeadlessAICallSample>": "読んだ標本の列（記録の順）" },
  "エラー": { "invalid_argument": "samples が無い、配列でない、または要素の形式が違う時" }
}
*/
std::vector<HeadlessAICallSample> read_call_samples(const JsonValue& side, std::string_view key) {
    const JsonValue* samples = side.find("samples");
    if (samples == nullptr || samples->kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("league game record " + std::string(key) + ".samples must be an array");
    }
    std::vector<HeadlessAICallSample> out;
    out.reserve(samples->array.size());
    for (const JsonValue& item : samples->array) {
        if (item.kind != JsonValue::Kind::Object) {
            throw std::invalid_argument("league game record " + std::string(key) + ".samples must hold objects");
        }
        HeadlessAICallSample sample;
        sample.think_us = read_number(item, "us");
        sample.discs = static_cast<std::size_t>(read_count(item, "discs"));
        out.push_back(sample);
    }
    return out;
}

/*
{
  "責務": { "read_invalid_discs": "手番側の不正な提案ごとの石数を記録から読む（#197）" },
  "処理": ["invalid の各要素を石数として読む", "invalid が無い、または配列でない時は例外にする"],
  "引数": { "side": "手番側の集計の JSON オブジェクト", "key": "black_ai または white_ai（エラー表示用）" },
  "戻り値": { "vector<size_t>": "不正な提案ごとの石数（記録の順）" },
  "エラー": { "invalid_argument": "invalid が無い、配列でない、または要素が整数でない時" }
}
*/
std::vector<std::size_t> read_invalid_discs(const JsonValue& side, std::string_view key) {
    const JsonValue* invalid = side.find("invalid");
    if (invalid == nullptr || invalid->kind != JsonValue::Kind::Array) {
        throw std::invalid_argument("league game record " + std::string(key) + ".invalid must be an array");
    }
    std::vector<std::size_t> out;
    out.reserve(invalid->array.size());
    for (const JsonValue& item : invalid->array) {
        if (item.kind != JsonValue::Kind::Number || item.number < 0.0) {
            throw std::invalid_argument("league game record " + std::string(key) + ".invalid must hold counts");
        }
        out.push_back(static_cast<std::size_t>(item.number));
    }
    return out;
}

/*
{
  "責務": { "read_side_ai_metrics": "手番側の AI 集計を記録から読む。無い・null は未記録として nullopt にする（#196）" },
  "処理": [
    "項目が無い、または null の時は未設定を返す。旧形式の記録はここに当たる",
    "項目がある時は HeadlessAIMetrics の各項目を読む"
  ],
  "引数": { "json": "対局記録の JSON オブジェクト", "key": "black_ai または white_ai" },
  "戻り値": { "optional<HeadlessAIMetrics>": "手番側の集計。未記録の時は未設定" },
  "エラー": { "invalid_argument": "項目があるが形式が違う、または数値が不正な時" }
}
*/
std::optional<HeadlessAIMetrics> read_side_ai_metrics(
    const JsonValue& json,
    std::string_view key) {
    const JsonValue* side = json.find(key);
    if (side == nullptr || side->kind == JsonValue::Kind::Null) {
        return std::nullopt;
    }
    if (side->kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("league game record " + std::string(key) + " must be an object or null");
    }
    HeadlessAIMetrics metrics;
    metrics.calls = static_cast<std::size_t>(read_count(*side, "calls"));
    metrics.total_think_us = read_number(*side, "total_think_us");
    metrics.max_think_us = read_number(*side, "max_think_us");
    metrics.total_nodes = read_count(*side, "total_nodes");
    metrics.node_reports = static_cast<std::size_t>(read_count(*side, "node_reports"));
    metrics.total_simulations = read_count(*side, "total_simulations");
    metrics.simulation_reports = static_cast<std::size_t>(read_count(*side, "simulation_reports"));
    metrics.max_depth = static_cast<std::size_t>(read_count(*side, "max_depth"));
    metrics.depth_reports = static_cast<std::size_t>(read_count(*side, "depth_reports"));
    metrics.total_search_effort = read_number(*side, "total_search_effort");
    metrics.search_effort_reports = static_cast<std::size_t>(read_count(*side, "search_effort_reports"));
    // 標本と不正な提案の記録は新しい形式だけが持つ。無い旧形式は detail_recorded を false のままにする（#197）
    if (side->find("samples") != nullptr || side->find("invalid") != nullptr) {
        metrics.call_samples = read_call_samples(*side, key);
        metrics.invalid_discs = read_invalid_discs(*side, key);
        metrics.detail_recorded = true;
    }
    return metrics;
}

}  // namespace

LeagueGameRecord parse_league_game_record(std::string_view line) {
    const JsonValue json = parse_json_strict(line);
    if (json.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("league game record must be a JSON object");
    }

    const std::string format = read_text(json, "format");
    const bool is_v1 = format == "kadoka.league_game.v1";
    if (!is_v1 && format != "kadoka.league_game.v2") {
        throw std::invalid_argument("unsupported league game record format: " + format);
    }

    LeagueGameRecord record;
    record.game_id = read_text(json, "game_id");
    record.reproducibility_key = read_text(json, "reproducibility_key");
    record.black_participant_id = read_text(json, "black");
    record.white_participant_id = read_text(json, "white");
    record.board_size = static_cast<std::size_t>(read_count(json, "board_size"));
    record.black_seed = read_count(json, "black_seed");
    record.white_seed = read_count(json, "white_seed");
    record.outcome = parse_outcome_name(read_text(json, "outcome"));
    record.black_discs = static_cast<std::size_t>(read_count(json, "black_discs"));
    record.white_discs = static_cast<std::size_t>(read_count(json, "white_discs"));
    record.elapsed_us = read_number(json, "elapsed_us");
    record.black_rating_before = read_number(json, "black_rating_before");
    record.white_rating_before = read_number(json, "white_rating_before");
    record.black_deviation_before = read_number(json, "black_deviation_before");
    record.white_deviation_before = read_number(json, "white_deviation_before");
    record.black_rating_after = read_number(json, "black_rating_after");
    record.white_rating_after = read_number(json, "white_rating_after");
    record.black_deviation_after = read_number(json, "black_deviation_after");
    record.white_deviation_after = read_number(json, "white_deviation_after");

    if (is_v1) {
        // v1 には pool・fingerprint・失敗理由が無い。読めた項目だけで埋め、未知は Unknown にする
        record.schema_version = 1;
        record.rating_pool = RatingPoolKey{
            record.board_size,
            GameVariant::Standard,
            AIRole::Benchmark,
            1,
        };
        record.failure_reason = LeagueFailureReason::Unknown;
        record.metrics = read_metrics(json, record, 0);
        return record;
    }

    record.schema_version = static_cast<std::uint32_t>(read_count(json, "schema_version"));
    if (record.schema_version != 2) {
        throw std::invalid_argument("unsupported league game record schema_version");
    }
    if (read_text(json, "role") != "benchmark") {
        throw std::invalid_argument("league game record role must be benchmark");
    }
    record.rating_pool = RatingPoolKey{
        record.board_size,
        parse_game_variant(read_text(json, "variant")),
        AIRole::Benchmark,
        static_cast<std::uint32_t>(read_count(json, "rules_version")),
        read_optional_text(json, "rating_time_profile"),
    };
    // 盤面・規則の項目と pool の文字列が食い違う記録は壊れているとして拒否する
    if (read_text(json, "rating_pool") != rating_pool_key_text(record.rating_pool)) {
        throw std::invalid_argument("league game record rating_pool does not match its fields");
    }
    record.black_participant_fingerprint = read_optional_text(json, "black_participant_fingerprint");
    record.white_participant_fingerprint = read_optional_text(json, "white_participant_fingerprint");
    record.time_profile_fingerprint = read_optional_text(json, "time_profile_fingerprint");
    record.opening_set_fingerprint = read_optional_text(json, "opening_set_fingerprint");
    record.execution_environment_fingerprint =
        read_optional_text(json, "execution_environment_fingerprint");
    record.failure_reason = parse_failure_reason_name(read_text(json, "failure_reason"));

    const JsonValue& ref_json = require_member(json, "metrics_ref");
    if (ref_json.kind == JsonValue::Kind::Object) {
        // 種類は成果物の名前（artifact_type_name の形）で読む。知らない名前と不正な fingerprint は拒否する（#457）
        ArtifactRef ref;
        const std::string type_name = read_text(ref_json, "type");
        const std::optional<ArtifactType> type = artifact_type_from_name(type_name);
        if (!type) {
            throw std::invalid_argument("league game record metrics_ref has an unknown type: " + type_name);
        }
        ref.type = *type;
        ref.fingerprint = read_text(ref_json, "fingerprint");
        if (!is_valid_fingerprint(ref.fingerprint)) {
            throw std::invalid_argument("league game record metrics_ref fingerprint has an invalid form");
        }
        if (ref_json.find("locator") != nullptr) {
            ref.locator = read_text(ref_json, "locator");
        }
        record.metrics_ref = std::move(ref);
    } else if (ref_json.kind != JsonValue::Kind::Null) {
        throw std::invalid_argument("league game record metrics_ref must be an object or null");
    }

    record.metrics = read_metrics(
        json,
        record,
        is_forfeit_reason(record.failure_reason) ? 1 : 0);
    record.black_ai_metrics = read_side_ai_metrics(json, "black_ai");
    record.white_ai_metrics = read_side_ai_metrics(json, "white_ai");
    return record;
}

std::string league_rating_key(
    const RatingPoolKey& pool,
    const std::string& participant_id) {
    return rating_pool_key_text(pool) + "|" + participant_id;
}

/*
{
  "責務": { "replay_league_ratings": "対局記録の列から Rating を先頭から再計算する（#195）" },
  "処理": [
    "記録の順に、黒と白の key を作り、初期値（無ければ既定値）から update_ratings で更新する",
    "run_league_schedule と同じ更新関数を使うため、同じ順序の記録からは同じ値になる"
  ],
  "引数": {
    "initial_ratings": "key から初期 Rating への対応",
    "games": "対局記録の列"
  },
  "戻り値": "key から再計算後の LeagueRating への対応",
  "補足": ["pool が違う対局は別の key に入り、互いの Rating に混ざらない"]
}
*/
std::map<std::string, LeagueRating> replay_league_ratings(
    const std::map<std::string, LeagueRating>& initial_ratings,
    const std::vector<LeagueGameRecord>& games) {
    std::map<std::string, LeagueRating> ratings = initial_ratings;
    for (const LeagueGameRecord& game : games) {
        const std::string black_key =
            league_rating_key(game.rating_pool, game.black_participant_id);
        const std::string white_key =
            league_rating_key(game.rating_pool, game.white_participant_id);
        // 初期値が無い参加者は既定の Rating（1500・RD 350・σ 0.06）から始める
        LeagueRating black = ratings[black_key];
        LeagueRating white = ratings[white_key];
        update_ratings(black, white, game.outcome);
        ratings[black_key] = black;
        ratings[white_key] = white;
    }
    return ratings;
}


namespace {

// キーと値を長さ付きで書く。区切りの位置によって曖昧にならない（#447）
std::string league_field(std::string_view key, const std::string& value) {
    return std::to_string(key.size()) + ":" + std::string(key) + "=" +
           std::to_string(value.size()) + ":" + value + "\n";
}

// 空の fingerprint は未知を表す。既知なら形式を検査する
void require_optional_fingerprint(const std::string& value, const char* what) {
    if (!value.empty() && !is_valid_fingerprint(value)) {
        throw std::invalid_argument(std::string(what) + " has an invalid form");
    }
}

}  // namespace

std::string league_game_fingerprint(const LeagueGameRecord& record) {
    if (record.schema_version != 2) {
        throw std::invalid_argument("league game fingerprint requires the v2 record");
    }
    require_optional_fingerprint(record.black_participant_fingerprint, "black_participant_fingerprint");
    require_optional_fingerprint(record.white_participant_fingerprint, "white_participant_fingerprint");
    require_optional_fingerprint(record.time_profile_fingerprint, "time_profile_fingerprint");
    require_optional_fingerprint(record.opening_set_fingerprint, "opening_set_fingerprint");
    require_optional_fingerprint(record.execution_environment_fingerprint, "execution_environment_fingerprint");

    std::string text;
    text += league_field("game_id", record.game_id);
    text += league_field("reproducibility_key", record.reproducibility_key);
    text += league_field("board_size", std::to_string(record.board_size));
    text += league_field("black_seed", std::to_string(record.black_seed));
    text += league_field("white_seed", std::to_string(record.white_seed));
    text += league_field("outcome", league_outcome_name(record.outcome));
    text += league_field("black_discs", std::to_string(record.black_discs));
    text += league_field("white_discs", std::to_string(record.white_discs));
    text += league_field("rating_pool", rating_pool_key_text(record.rating_pool));
    text += league_field("black_participant", record.black_participant_fingerprint);
    text += league_field("white_participant", record.white_participant_fingerprint);
    text += league_field("time_profile", record.time_profile_fingerprint);
    text += league_field("opening_set", record.opening_set_fingerprint);
    text += league_field("execution_environment", record.execution_environment_fingerprint);
    text += league_field("failure_reason", std::string(league_failure_reason_name(record.failure_reason)));
    // metrics_ref は種類と fingerprint だけを含める。場所（locator）は含めない
    if (record.metrics_ref) {
        require_optional_fingerprint(record.metrics_ref->fingerprint, "metrics_ref fingerprint");
        text += league_field("metrics_ref", std::string(artifact_type_name(record.metrics_ref->type)) + "|" +
                                                record.metrics_ref->fingerprint);
    } else {
        text += league_field("metrics_ref", "none");
    }
    return fingerprint_bytes("kadoka.league_game.content.v1\n" + text);
}

ArtifactEnvelope make_league_game_envelope(
    const LeagueGameRecord& record,
    const std::string& code_fingerprint) {
    // 内容の検査を兼ねて、記録の fingerprint を先に計算する
    const std::string content = league_game_fingerprint(record);
    if (!is_valid_fingerprint(code_fingerprint)) {
        throw std::invalid_argument("code_fingerprint has an invalid form");
    }

    // 参加者の参照を親にする。同じ参加者が両側なら1つにまとめる
    std::vector<ArtifactRef> parents;
    const auto add_parent = [&parents](ArtifactType type, const std::string& fingerprint,
                                       std::optional<std::string> locator) {
        if (fingerprint.empty()) return;  // 未知の参照は作らない
        for (const ArtifactRef& existing : parents) {
            if (existing.fingerprint == fingerprint) return;
        }
        parents.push_back(ArtifactRef{type, fingerprint, std::move(locator)});
    };
    add_parent(ArtifactType::AIPackage, record.black_participant_fingerprint, std::nullopt);
    add_parent(ArtifactType::AIPackage, record.white_participant_fingerprint, std::nullopt);
    if (record.metrics_ref) {
        add_parent(record.metrics_ref->type, record.metrics_ref->fingerprint, record.metrics_ref->locator);
    }

    ArtifactEnvelope envelope;
    envelope.schema_id = "kadoka.league_game";
    envelope.schema_version = 2;
    envelope.type = ArtifactType::LeagueEvaluation;
    envelope.parents = std::move(parents);
    envelope.code_fingerprint = code_fingerprint;
    envelope.config_fingerprint = content;
    envelope.rules_identity = {RulesetIdentity{record.rating_pool.variant, record.rating_pool.rules_version}};
    envelope.board_size = record.board_size;
    envelope.fingerprint = compute_envelope_fingerprint(envelope);
    return envelope;
}

void check_rating_pool_match(const RatingPoolKey& stored, const RatingPoolKey& current) {
    if (stored.board_size != current.board_size) {
        throw std::invalid_argument("rating pool differs in board_size");
    }
    if (stored.variant != current.variant) {
        throw std::invalid_argument("rating pool differs in game variant (standard and misere are separate)");
    }
    if (stored.rules_version != current.rules_version) {
        throw std::invalid_argument("rating pool differs in rules_version");
    }
    if (stored.role != current.role) {
        throw std::invalid_argument("rating pool differs in role");
    }
    if (stored.time_profile != current.time_profile) {
        throw std::invalid_argument("rating pool differs in time_profile");
    }
}

void require_explicit_pool_migration(const RatingPoolKey& from, const RatingPoolKey& to, bool explicit_migration) {
    if (rating_pool_key_text(from) == rating_pool_key_text(to)) return;
    if (!explicit_migration) {
        throw std::invalid_argument("rating pool migration must be explicit: " + rating_pool_key_text(from) +
                                    " to " + rating_pool_key_text(to));
    }
}

}  // namespace kadoka::othello
