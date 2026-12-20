#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/artifact_envelope.hpp"
#include "kadoka_othello/capability.hpp"
#include "kadoka_othello/core_state.hpp"
#include "kadoka_othello/headless.hpp"
#include "kadoka_othello/package.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "LeagueParticipantConfig": "リーグに登録する参加者の宣言。同一性の fingerprint の入力になる" },
  "フィールド": {
    "manifest_path": "AI package の manifest の場所",
    "board_size": "盤面の一辺（6・8・10）",
    "seed": "参加者ごとの seed",
    "config_hash": "時間設定などを表す不透明な文字列",
    "time_profile": "時間制御プロファイル。空は未指定。同じ schedule には同じ値だけを入れる（#193）"
  },
  "補足": ["time_profile が空の時は fingerprint に含めないため、既存の参加者 ID は変わらない"]
}
*/
struct LeagueParticipantConfig {
    std::string manifest_path;
    std::size_t board_size{8};
    std::uint64_t seed{1};

    // Caller-owned hash/string for settings that are not represented by the
    // current manifest/model files (time limits, search overrides, etc.).
    // v2 では内容の一部として fingerprint に含まれるが、意味は解釈しない（#447）。
    std::string config_hash;

    // 時間制御プロファイル（例: "5sec"・"1min"）。空は未指定を表す。
    // 同じ schedule には同じ値の参加者だけを入れる（#193）。
    // 空でない時だけ league_config の fingerprint に入るため、既存の ID は変わらない。
    std::string time_profile;
};

/*
{
  "責務": { "RatingPoolKey": "Rating を比べてよい単位を表す。盤面・勝敗規則・役割・規則の版が違えば別の pool
になる（#447）" }, "フィールド": { "board_size": "盤面の一辺", "variant": "勝敗規則の種類", "role": "AI
の役割。リーグは評価の役割（Benchmark）で対局する", "rules_version": "規則の版。既定は1", "time_profile":
"時間制御プロファイル（例: 5sec・1min）。空は未指定で、空の時は pool の文字列に含めない（#195）"
  },
  "補足": [
    "pool が違う対局の結果は、同じ Rating に混ぜない",
    "time_profile が空の時は従来の文字列と同じ。既存の Rating の key と記録の形式は変わらない"
  ]
}
*/
struct RatingPoolKey {
    std::size_t board_size{8};
    GameVariant variant{GameVariant::Standard};
    AIRole role{AIRole::Benchmark};
    std::uint32_t rules_version{1};

    // 時間制御プロファイル。空は未指定を表す。
    // 空でない時は canonical text に ":time-<profile>" を付けて別の pool にする（#195）。
    std::string time_profile;
};

/*
{
  "責務": { "LeagueParticipantFingerprints": "参加者の同一性を構成する fingerprint の内訳を保持する（#447）" },
  "フィールド": {
    "package": "manifest・model・model asset の内容の fingerprint。配置場所には依らない",
    "effective_config": "既定値を適用した後の宣言の同一性（effective_manifest_identity）",
    "league_config": "リーグ側の設定（盤面・seed・config_hash・RatingPoolKey）の fingerprint",
    "participant": "上の3つと宣言の id・版から作る参加者の fingerprint。participant_id の末尾に使う"
  },
  "補足": ["fingerprint は FNV-1a 64 bit で、取り違えと変更の検出だけに使う。改ざんへの保証はない"]
}
*/
struct LeagueParticipantFingerprints {
    std::string package;
    std::string effective_config;
    std::string league_config;
    std::string participant;
};

/*
{
  "責務": { "LeagueParticipant": "リーグに参加する AI の宣言・設定・同一性を表す（#444, #447）" },
  "フィールド": {
    "config": "リーグ側の設定。manifest の場所を含むが、同一性には場所を使わない",
    "manifest": "読み込み済みの宣言",
    "participant_id": "v2 の同一性。id@version:b<盤面>:s<seed>:h<participant fingerprint の16桁>",
    "fingerprints": "同一性の内訳"
  }
}
*/
struct LeagueParticipant {
    LeagueParticipantConfig config;
    AIPackageManifest manifest;
    std::string participant_id;
    LeagueParticipantFingerprints fingerprints;
};

/*
{
  "責務": { "require_time_profile_matches_control": "time_profile のラベルと、マニフェストの time_control が強制する時間制御の整合を検査する" },
  "処理": [
    "time_control が無い、または無制限（0 だけの指定）なら何も強制しないので、ラベルが空でも空でなくても通す",
    "強制される時間制御があるのにラベルが空なら std::invalid_argument で拒否する",
    "同じ pool（time_profile のラベルが同じ組）に入る参加者は、強制される時間制御が全員同じでなければならない。違えば std::invalid_argument で拒否する"
  ],
  "引数": { "participant": "検査する参加者", "other": "同じ pool に入る比較相手。省略時はラベルだけを検査する" },
  "エラー": ["ラベルが空で時間制御が強制される時、同じ pool で強制される時間制御が違う時に std::invalid_argument"],
  "補足": ["pool の決め方（ラベルの文字列・pool の文字列・参加者 ID）は変えない。対局やスケジュール作成の前に呼ぶ"]
}
*/
void require_time_profile_matches_control(
    const LeagueParticipant& participant, const LeagueParticipant* other = nullptr);

/*
{
  "責務": { "LeagueRating": "Registry と対局記録で使う1参加者の Glicko-2 の値と W/D/L" },
  "フィールド": {
    "rating・deviation・volatility": "Glicko-2 の rating・RD・σ（#195）。旧 Registry の行には volatility が無く、既定 0.06 とする",
    "games・wins・losses・draws": "その pool での対局数と勝敗。games は wins + losses + draws と一致する"
  },
  "補足": ["rating だけで採用判定しない。RD と対局数は promotion の根拠として一緒に読む"]
}
*/
struct LeagueRating {
    double rating{1500.0};
    double deviation{350.0};
    double volatility{0.06};
    std::size_t games{};
    std::size_t wins{};
    std::size_t losses{};
    std::size_t draws{};
};

enum class LeagueGameOutcome {
    BlackWin,
    WhiteWin,
    Draw,
};

/*
{
  "責務": { "LeagueFailureReason": "対局が通常の終局以外で決まった理由を表す（#447、#194）" },
  "値": {
    "None": "通常の終局",
    "RetryLimitForfeit": "再試行の上限を超えたため、その手番の側の投了として扱った",
    "Timeout": "時間切れのため、その手番の側の投了として扱った。再試行はしない",
    "AiError": "AI の異常終了などのため、その手番の側の投了として扱った。再試行はしない",
    "AiCancelled": "中断のため、その手番の側の投了として扱った。再試行はしない",
    "Unknown": "v1 の記録。投了の有無が記録されていない"
  },
  "補足": ["投了扱いの対局は、勝敗にも含める。理由は failure_reason で区別し、勝敗へ隠さない"]
}
*/
enum class LeagueFailureReason {
    None,
    RetryLimitForfeit,
    Timeout,
    AiError,
    AiCancelled,
    Unknown,
};

/*
{
  "責務": { "league_failure_reason_from_summary": "1 対局の集計から、リーグの失敗理由を決める（#194）" },
  "処理": [
    "時間切れ・異常終了・中断の数を優先して見る。それぞれの理由を独立した結果として返す",
    "どれも無く投了があれば、再試行の上限による投了とする",
    "投了が無ければ None（通常の終局）"
  ],
  "引数": { "summary": "1 対局の Headless の集計" },
  "戻り値": { "LeagueFailureReason": "対局の失敗理由" }
}
*/
[[nodiscard]] LeagueFailureReason league_failure_reason_from_summary(
    const HeadlessSummary& summary) noexcept;

/*
{
  "責務": { "LeagueGameRecord": "1 対局の記録。v2 で RatingPool・variant・各 fingerprint・失敗理由を加えた（#447）" },
  "処理": [
    "v1 の記録は parse_league_game_record で読み、v2 の項目を既定値（Unknown など）で埋める",
    "書き出しは常に v2。schema_version が 1 の値は v1 から移行した記録を表す"
  ],
  "フィールド": {
    "schema_version": "記録の版。新しく作った記録は 2",
    "rating_pool": "この対局の Rating の単位（RatingPoolKey）",
    "black_participant_fingerprint・white_participant_fingerprint": "対局した参加者の fingerprint（participant）",
    "time_profile_fingerprint": "時間の設定の fingerprint",
    "opening_set_fingerprint": "定石・開始局面の集合の fingerprint",
    "execution_environment_fingerprint": "実行環境の fingerprint",
    "failure_reason": "通常の終局か、投了扱いか",
    "metrics_ref": "Runtime metrics の成果物への参照（共有の ArtifactRef。種類は LeagueEvaluation）。保存先が無い対局では省略する（#447・#457）",
    "black_ai_metrics・white_ai_metrics": "手番側ごとの AI 呼び出しの集計（#196）。旧形式や metrics 無効の対局では未設定"
  },
  "補足": ["v1 から移行した記録は、v2 の fingerprint が空のまま。参加者の同一性の照合には使わない"]
}
*/
struct LeagueGameRecord {
    // ULID shared with Game Record v1 when BoardState/GameAux output is enabled.
    std::string game_id;

    // Deterministic key derived from participants/config for reproduction and
    // duplicate-run analysis. It is not the Game Record primary key.
    std::string reproducibility_key;

    std::string black_participant_id;
    std::string white_participant_id;
    std::size_t board_size{};
    std::uint64_t black_seed{};
    std::uint64_t white_seed{};
    LeagueGameOutcome outcome{LeagueGameOutcome::Draw};
    std::size_t black_discs{};
    std::size_t white_discs{};
    double elapsed_us{};
    HeadlessSummary metrics;
    double black_rating_before{};
    double white_rating_before{};
    double black_deviation_before{};
    double white_deviation_before{};
    double black_rating_after{};
    double white_rating_after{};
    double black_deviation_after{};
    double white_deviation_after{};

    // v2 の項目（#447）。v1 から読んだ記録では既定値になる
    std::uint32_t schema_version{2};
    RatingPoolKey rating_pool;
    std::string black_participant_fingerprint;
    std::string white_participant_fingerprint;
    std::string time_profile_fingerprint;
    std::string opening_set_fingerprint;
    std::string execution_environment_fingerprint;
    LeagueFailureReason failure_reason{LeagueFailureReason::None};
    // Runtime metrics の成果物への参照（#447・#457）。共有の ArtifactRef を使い、種類と fingerprint で同一性を決める
    std::optional<ArtifactRef> metrics_ref;
    // 手番側ごとの AI 呼び出しの集計（#196）。記録に無い（旧形式・metrics 無効）時は未設定
    std::optional<HeadlessAIMetrics> black_ai_metrics;
    std::optional<HeadlessAIMetrics> white_ai_metrics;
};

/*
{
  "責務": { "LeagueRunConfig": "リーグの実行設定。対局の結果に影響する設定は fingerprint の対象にする（#447）" },
  "フィールド": {
    "games_per_color": "1 組の対戦で、色を入れ替えて対局する回数",
    "seed": "リーグ全体の seed",
    "max_invalid_attempts_per_turn": "1 手番で許す不正な提案の数",
    "collect_metrics": "Runtime metrics を集計するか",
    "time_profile": "時間の設定を表す文字列。既定は unlimited（制限なし）",
    "opening_set": "開始局面の集合を表す文字列。既定は none（定石なし）",
    "execution_environment": "実行環境を表す文字列。既定は unspecified。実行する側が指定する",
    "clock": "時間制御の時計。空なら monotonic clock。テストで fake clock を注入する。fingerprint には入れない",
    "opening_moves": "全対局の先頭で打つ開始手順（#317）。空なら初期局面から。空でない時は opening_set に集合の fingerprint を入れなければならない"
  },
  "補足": [
    "time_profile・opening_set・execution_environment は、中身の解釈をせず文字列として fingerprint にする",
    "time_profile は pool の分離用のラベルで、時間制御の強制はしない。強制は各参加者のマニフェストの time_control が行う"
  ]
}
*/
struct LeagueRunConfig {
    // One means each scheduled pair plays both colors once.
    std::size_t games_per_color{1};
    std::uint64_t seed{1};
    std::size_t max_invalid_attempts_per_turn{1024};
    bool collect_metrics{true};
    std::string time_profile{"unlimited"};
    std::string opening_set{"none"};
    std::string execution_environment{"unspecified"};
    std::function<SearchDeadline::Clock::time_point()> clock;
    std::vector<Position> opening_moves;
};

struct LeagueTableEntry {
    LeagueParticipant participant;
    LeagueRating rating;
};

struct LeagueRunResult {
    std::vector<LeagueGameRecord> games;
    std::vector<LeagueTableEntry> table;
};

struct LeaguePairing {
    std::size_t first{};
    std::size_t second{};
};

struct LeagueRunOutputs {
    std::ostream* game_log{nullptr};

    // Transitional compatibility stream. New Dataset work should prefer the
    // Game Record v1 streams below.
    std::ostream* position_dataset{nullptr};

    std::ostream* board_state_output{nullptr};
    std::ostream* game_aux_output{nullptr};
};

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
void validate_league_rating(const LeagueRating& rating);

[[nodiscard]] LeagueParticipant load_league_participant(
    LeagueParticipantConfig config);

[[nodiscard]] LeagueRunResult run_league_schedule(
    const std::vector<LeagueParticipant>& participants,
    const std::vector<LeagueRating>& initial_ratings,
    const std::vector<LeaguePairing>& pairings,
    const LeagueRunConfig& config,
    const LeagueRunOutputs& outputs = {});

[[nodiscard]] LeagueRunResult run_round_robin_league(
    const std::vector<LeagueParticipant>& participants,
    const LeagueRunConfig& config,
    std::ostream* game_log = nullptr,
    std::ostream* position_dataset = nullptr);

[[nodiscard]] const char* league_outcome_name(
    LeagueGameOutcome outcome) noexcept;

/*
{
  "責務": { "replay_league_ratings": "対局記録の列だけから、pool と参加者ごとの Rating を先頭から再計算する（#195）" },
  "処理": [
    "記録の順に、pool と参加者 ID を合わせた key の Rating を Glicko-2 で更新する",
    "初期値が無い key は既定の LeagueRating（1500・RD 350・σ 0.06）から始める",
    "run_league_schedule の更新と同じ関数を使うため、同じ記録からは同じ値になる"
  ],
  "引数": {
    "initial_ratings": "key（rating_pool_key_text + '|' + 参加者 ID）から初期 Rating への対応",
    "games": "対局記録。v1 から読んだ記録も pool は盤面から作られている"
  },
  "戻り値": "key から再計算後の LeagueRating への対応",
  "エラー": "値が有限でない・範囲外の時は std::invalid_argument か std::runtime_error",
  "補足": ["key は rating_pool_key_text と参加者 ID を区切り文字 '|' でつないだもの。pool が違えば別の Rating になる"]
}
*/
[[nodiscard]] std::map<std::string, LeagueRating> replay_league_ratings(
    const std::map<std::string, LeagueRating>& initial_ratings,
    const std::vector<LeagueGameRecord>& games);

/*
{
  "責務": { "league_rating_key": "pool と参加者 ID から Rating の key を作る（#195）" },
  "引数": {
    "pool": "対局の RatingPoolKey",
    "participant_id": "参加者 ID"
  },
  "戻り値": "replay_league_ratings の key",
  "補足": ["pool が違えば同じ参加者でも別の key になる"]
}
*/
[[nodiscard]] std::string league_rating_key(
    const RatingPoolKey& pool,
    const std::string& participant_id);

/*
{
  "責務": { "rating_pool_key_text": "RatingPoolKey を比較と記録に使う canonical な文字列にする（#447）" },
  "引数": { "key": "文字列にする pool の鍵" },
  "戻り値": { "string": "pool.v1:b<盤面>:<規則名>:<役割名>:r<規則の版>。時間制御があれば末尾に :time-<profile>（例:
pool.v1:b8:standard:benchmark:r1:time-5sec）" }, "エラー": { "invalid_argument": "役割が Benchmark
以外、または時間制御が英数字・._- 以外を含む時（区切り文字と JSON を壊すため）" }
}
*/
[[nodiscard]] std::string rating_pool_key_text(const RatingPoolKey& key);

/*
{
  "責務": { "check_rating_pool_match": "保存された Rating の pool と、今の対局の pool が同じであることを確かめる（#415）" },
  "処理": [
    "盤面の大きさ・勝敗規則（standard と misere など）・規則の版・役割・時間制御のどれかが違えば、項目名を含めて拒否する",
    "違う pool の Rating を黙って混ぜない（同じ数値でも別の対局として扱う）"
  ],
  "引数": {
    "stored": "保存されている Rating の pool",
    "current": "今の対局の pool"
  },
  "エラー": { "invalid_argument": "どれかの項目が違う時（項目名を含める）" }
}
*/
void check_rating_pool_match(const RatingPoolKey& stored, const RatingPoolKey& current);

/*
{
  "責務": { "require_explicit_pool_migration": "pool を別の pool へ移す時は、明示された時だけ許す（#415・pool migration 禁止/明示）" },
  "処理": [
    "移行元と移行先が同じなら何もしない",
    "違えば、明示の指定（explicit）が true の時だけ通す。既定では拒否する（黙って Rating を移さない）"
  ],
  "引数": {
    "from": "移行元の pool",
    "to": "移行先の pool",
    "explicit": "移行を明示したか"
  },
  "エラー": { "invalid_argument": "移行が明示されていないのに pool が違う時" }
}
*/
void require_explicit_pool_migration(const RatingPoolKey& from, const RatingPoolKey& to, bool explicit_migration);

/*
{
  "責務": { "league_failure_reason_name": "失敗理由を JSON 用の文字列にする（#447）" },
  "引数": { "reason": "変換する失敗理由" },
  "戻り値": { "string_view": "none・retry_limit_forfeit・timeout・ai_error・ai_cancelled・unknown のいずれか" }
}
*/
[[nodiscard]] std::string_view league_failure_reason_name(
    LeagueFailureReason reason) noexcept;

/*
{
  "責務": { "league_game_fingerprint": "対局記録の意味のある内容から fingerprint を作る（#447）" },
  "処理": [
    "対局の識別（game_id・再現キー）・盤面の大きさ・seed・結果（勝敗・石数・失敗理由）を含める",
    "RatingPool・両参加者の fingerprint・時間・定石・実行環境の fingerprint を含める",
    "metrics_ref は種類と fingerprint を含め、場所（locator）は含めない",
    "Rating の前後の値と経過時間・AI 集計は含めない（リーグ全体の再計算や実行の揺れで変わる派生値・測定値のため）"
  ],
  "引数": { "record": "fingerprint を計算する v2 の対局記録" },
  "戻り値": { "string": "fnv1a64:<16桁>" },
  "エラー": { "invalid_argument": "v2 でない記録、または形式の正しくない fingerprint を持つ時" }
}
*/
[[nodiscard]] std::string league_game_fingerprint(const LeagueGameRecord& record);

/*
{
  "責務": { "make_league_game_envelope": "対局記録から LeagueEvaluation の ArtifactEnvelope を作る（#447・#457）" },
  "処理": [
    "親は両参加者の参照（種類は AIPackage・fingerprint が空なら作らない）と、metrics_ref があればその参照",
    "両参加者が同じ fingerprint なら親は1つにまとめる（同じ親の重複を作らないため）",
    "config_fingerprint は league_game_fingerprint の結果。rules_identity は RatingPool の規則、board_size は盤面の一辺",
    "compute_envelope_fingerprint で fingerprint を計算する"
  ],
  "引数": {
    "record": "envelope を作る v2 の対局記録",
    "code_fingerprint": "対局を実行したコードの fingerprint（空は不可）"
  },
  "戻り値": { "ArtifactEnvelope": "対局記録の envelope" },
  "エラー": { "invalid_argument": "記録が v2 でない、または code_fingerprint・参照の形式が正しくない時" }
}
*/
[[nodiscard]] ArtifactEnvelope make_league_game_envelope(
    const LeagueGameRecord& record,
    const std::string& code_fingerprint);

/*
{
  "責務": { "parse_league_game_record": "対局の記録を1行の JSON から読む。v1 と v2 の両方を受け付ける（#447）" },
  "処理": [
    "format が kadoka.league_game.v2 なら全項目を読む",
    "format が kadoka.league_game.v1 なら既存の項目だけを読み、v2 の項目は既定値で埋める（schema_version は 1、失敗理由は Unknown、RatingPool は盤面から作る Standard・Benchmark）",
    "数値は double として読むため、2^53 を超える seed は v2 でも正確に戻らない"
  ],
  "引数": { "line": "1行の JSON 文字列（1 対局分）" },
  "戻り値": { "LeagueGameRecord": "読んだ記録" },
  "エラー": { "invalid_argument": "JSON として不正・未知の format・必要な項目が無い時" },
  "補足": ["v1 の記録は参加者の fingerprint を持たないため、同一性の照合には使えない"]
}
*/
[[nodiscard]] LeagueGameRecord parse_league_game_record(std::string_view line);

}  // namespace kadoka::othello
