#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/score_value.hpp"
#include "kadoka_othello/seed_context.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::randomizer {

// 選択方式。1 つの profile の中で softmax と rank 重みは混ぜない（#331）
enum class SelectionKind : std::uint8_t {
    // 最高スコアの手を選ぶ。同点は盤上の座標の小さい方。乱数を消費しない
    Deterministic,
    // exp((score - best) / temperature) の確率で選ぶ
    Softmax,
    // 順位ごとの重み（[best, second, ...]）で選ぶ。score の尺度に依存しない
    RankWeights,
};

// 相対 gap の分母の下限。best の絶対値が小さい時に相対 gap が過大にならないようにする
inline constexpr double kRelativeGapScaleFloor = 1.0;

// softmax の指数の下限。これより小さい指数は同じ値に丸める（exp の underflow を避ける）
inline constexpr double kExponentFloor = -700.0;

/*
{
  "責務": { "RandomizerProfile": "候補選択の設定を 1 つの profile として保持する（#331）" },
  "フィールド": {
    "profile_id": "profile の名前（英数字と _ . - だけ。空は不可）。例: deterministic, dan_like_standard, low_variance",
    "profile_version": "設定の版。1 以上",
    "kind": "選択方式（SelectionKind）",
    "max_absolute_gap": "best との差（best - score）がこれを超える候補は確率 0。未指定なら無効。0 以上の有限値",
    "max_relative_gap": "（best - score）/ max(|best|, kRelativeGapScaleFloor) がこれを超える候補は確率 0。未指定なら無効。0 以上の有限値",
    "max_candidates": "安定順の先頭からこの件数までを対象にする。未指定なら無効。1 以上",
    "temperature": "Softmax の温度。0 より大きい有限値（0 相当は Deterministic を使う）",
    "rank_weights": "RankWeights の順位ごとの重み。非負の有限値。先頭（best）は正であること"
  },
  "補足": [
    "Deterministic でも閾値は検査するが、選択結果には影響しない",
    "既定の値は初期値であり、最終値は #333 / #441 の調整で決める"
  ]
}
*/
struct RandomizerProfile {
    std::string profile_id;
    std::uint32_t profile_version{1};
    SelectionKind kind{SelectionKind::Deterministic};
    std::optional<double> max_absolute_gap;
    std::optional<double> max_relative_gap;
    std::optional<std::size_t> max_candidates;
    double temperature{1.0};
    std::vector<double> rank_weights;
};

/*
{
  "責務": { "RandomizerCandidate": "選択対象の候補手 1 つと、その評価器が出した score を保持する" },
  "フィールド": {
    "move": "候補手の位置。候補の中で重複してはならない",
    "score": "評価器が出した ScoreValue。value は有限であること。尺度（semantic・perspective・certainty・scale_id）は候補間で揃っていること"
  },
  "補足": ["盤面や戦略 feature は持たない。randomizer は score だけを見て、戦略の再評価をしない（#331）"]
}
*/
struct RandomizerCandidate {
    Position move{};
    ScoreValue score{};
};

/*
{
  "責務": { "CandidateSelectionEntry": "選択の過程で候補 1 つについて求めた gap・対象判定・確率を診断として保持する" },
  "フィールド": {
    "move": "候補手の位置",
    "score": "入力の score.value",
    "gap": "best - score。overflow した時は +inf",
    "relative_gap": "gap / max(|best|, kRelativeGapScaleFloor)",
    "eligible": "閾値と件数制限を通り、選択の対象になったか",
    "probability": "選択確率。対象外は 0。合計は 1"
  },
  "補足": ["entries は安定順（score の降順、同点は座標の昇順）に並ぶ。添字が順位になる"]
}
*/
struct CandidateSelectionEntry {
    Position move{};
    double score{0.0};
    double gap{0.0};
    double relative_gap{0.0};
    bool eligible{false};
    double probability{0.0};
};

/*
{
  "責務": { "RandomizerResult": "選択結果と診断を保持する（#331）" },
  "フィールド": {
    "selected": "選ばれた手",
    "selected_index": "entries の中で選ばれた候補の添字",
    "entries": "候補ごとの診断。安定順",
    "rng_draws": "消費した乱数の回数。候補が 1 つだけの時・対象（eligible）が best 1 手だけの時（明確差で不発）・Deterministic の時は 0、それ以外は 1",
    "profile_id": "使った profile の名前",
    "profile_fingerprint": "profile の設定から作った fingerprint。replay の metadata に残す"
  }
}
*/
struct RandomizerResult {
    Position selected{};
    std::size_t selected_index{0};
    std::vector<CandidateSelectionEntry> entries;
    std::size_t rng_draws{0};
    std::string profile_id;
    std::string profile_fingerprint;
};

/*
{
  "責務": { "make_default_profile": "名前から既定の profile を作る（#331）" },
  "引数": { "name": "deterministic・dan_like_standard・low_variance・low・medium・high のいずれか（low・medium・high は強さ帯。#107）" },
  "戻り値": { "RandomizerProfile": "その名前の既定設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "未知の名前の時" },
  "補足": ["値は初期値であり、強さの調整は #333 / #441 で行う。強さ調整を乱数だけに頼らない"]
}
*/
RandomizerProfile make_default_profile(std::string_view name);

/*
{
  "責務": { "validate_profile": "profile の設定を検査し、不正なら例外にする（fail closed）" },
  "処理": [
    "profile_id が空でなく、英数字と _ . - だけからなることを確認する",
    "profile_version が 1 以上であることを確認する",
    "max_absolute_gap・max_relative_gap が指定されていれば 0 以上の有限値であることを確認する",
    "max_candidates が指定されていれば 1 以上であることを確認する",
    "Softmax なら temperature が 0 より大きい有限値であることを確認する",
    "RankWeights なら rank_weights が空でなく、全て非負の有限値で、先頭が正であることを確認する"
  ],
  "引数": { "profile": "検査する設定" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "上の条件のどれかに反する時" }
}
*/
void validate_profile(const RandomizerProfile& profile);

/*
{
  "責務": { "profile_fingerprint": "profile の設定を正準な文字列にし、fingerprint にする（#331）" },
  "処理": [
    "設定の全フィールドを固定順・固定書式で連結する",
    "数値は %.17g で書き、同じ設定なら同じ文字列になるようにする",
    "連結した文字列を fingerprint_bytes で要約する"
  ],
  "引数": { "profile": "対象の設定。validate_profile を通っていること" },
  "戻り値": "fingerprint 文字列",
  "副作用": "なし",
  "エラー": "なし（検査は呼び出し側の責務）",
  "補足": ["閾値や温度を変えると fingerprint も変わる。epsilon 等の tie 判定値は持たないため対象に含めない"]
}
*/
std::string profile_fingerprint(const RandomizerProfile& profile);

/*
{
  "責務": { "select_candidate": "評価済みの候補群から、profile の方式で 1 手を選ぶ（#331）" },
  "処理": [
    "候補が空、重複、score が有限でない、尺度が揃っていない時は例外にする（fail closed）",
    "候補を score の降順・同点は座標の昇順で並べ替える（入力順に依らない安定順）",
    "best との差と相対 gap を求め、閾値と件数制限で対象（eligible）を決める。best は必ず対象",
    "候補が 1 つだけなら、乱数を消費せず確率 1 で返す（one-move fast path）",
    "対象が best 1 手だけなら（明確差で不発）、乱数を消費せず best を返す",
    "Deterministic なら先頭を返す。乱数は消費しない",
    "Softmax・RankWeights なら対象の確率を作り、seed の stream から 1 つ乱数を引いて累積和で選ぶ"
  ],
  "引数": {
    "candidates": "候補手と score の一覧。順序は問わない",
    "profile": "選択の設定。validate_profile を通っていること",
    "seed": "乱数の文脈。Softmax・RankWeights で候補が 2 つ以上の時は必須。purpose は kSeedPurposeCandidateChoice に置き換える。candidate_index と worker_index は指定してはならない"
  },
  "戻り値": "RandomizerResult（選ばれた手・診断・確率）",
  "副作用": "なし（乱数の stream は関数の中で新しく作るため、呼び出し側の乱数は変わらない）",
  "エラー": {
    "std::invalid_argument": "候補が空、重複、非有限、尺度不一致、profile 不正、seed 不足、seed に candidate_index か worker_index がある時",
    "std::runtime_error": "確率の合計が有限でなくなるなど、確率を作れない時（fail closed）"
  },
  "補足": [
    "対象外の候補の確率は厳密に 0 になり、選ばれない",
    "指数は kExponentFloor で下から丸める。差の overflow は +inf として対象外にする",
    "同じ seed と同じ候補集合（入力順が違っても同じ）なら同じ結果になる"
  ]
}
*/
RandomizerResult select_candidate(std::vector<RandomizerCandidate> candidates, const RandomizerProfile& profile,
                                  const std::optional<SeedContext>& seed);

/*
{
  "責務": { "validate_legal_candidates": "候補手が全て現局面の合法手であることを確認し、違反があれば例外にする（legal-only・fail closed）" },
  "処理": [
    "候補の各手について rules::is_legal_move で合法かを確かめる",
    "1 つでも非合法な手があれば拒否し、ランダム手や別の手へ逃げない"
  ],
  "引数": {
    "candidates": "検査する候補手と score の一覧",
    "board": "現局面",
    "player": "手番の色"
  },
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "非合法な手が含まれる時" },
  "補足": ["select_candidate は合法性を見ない。呼び出し側はこの関数で候補を検査してから渡す（#106 の legal-only）"]
}
*/
void validate_legal_candidates(const std::vector<RandomizerCandidate>& candidates, const Board& board, Player player);

}  // namespace kadoka::othello::randomizer
