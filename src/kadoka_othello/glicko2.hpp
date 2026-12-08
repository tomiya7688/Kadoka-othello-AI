#pragma once

#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "Glicko2Rating": "Glicko-2 で1つの参加者の強さを表す（rating・RD・volatility）" },
  "フィールド": {
    "rating": "強さの推定値。公式の尺度（既定 1500 が中心）",
    "deviation": "RD（rating deviation）。推定の不確かさ。正の有限値",
    "volatility": "σ（volatility）。成績のぶれの大きさ。正の有限値"
  },
  "補足": ["公式の reference（glicko.net）と同じ尺度で扱う。内部では 173.7178 で割った μ・φ に変換する"]
}
*/
struct Glicko2Rating {
    double rating{1500.0};
    double deviation{350.0};
    double volatility{0.06};
};

/*
{
  "責務": { "Glicko2Game": "rating period の中で1回の対局結果（相手の rating と得点）を表す" },
  "フィールド": {
    "opponent": "対局相手の rating 時点の値",
    "score": "自分の得点。勝ち 1.0、引き分け 0.5、負け 0.0"
  },
  "補足": ["相手の値は対局前の値を使う。同じ period 内で更新された値を使ってはならない"]
}
*/
struct Glicko2Game {
    Glicko2Rating opponent;
    double score{};
};

// 系の定数 τ の既定値。公式の reference 例と同じ 0.5 を使う（推奨範囲は 0.3 から 1.2）
inline constexpr double kGlicko2DefaultTau = 0.5;

/*
{
  "責務": { "glicko2_update": "1 rating period の対局結果で1参加者を更新する（公式の Glicko-2 手順）" },
  "処理": [
    "入力の有限性と範囲を検査し、不正なら例外にする",
    "games が空の時は rating を変えず、RD を sqrt(φ² + σ²) で広げる",
    "games があれば、v・Δ・新しい σ（反復法）・φ'・μ' を計算する"
  ],
  "引数": {
    "player": "更新前の参加者の値",
    "games": "同じ rating period の対局結果。順序に依存しない",
    "tau": "系の定数 τ。volatility の変化の抑え方を決める"
  },
  "戻り値": "更新後の Glicko2Rating",
  "エラー": "入力が不正、または計算結果が有限でない時は例外にする",
  "補足": ["league は現在 1対局を1 period として呼ぶ。複数対局の period も同じ関数で扱える"]
}
*/
[[nodiscard]] Glicko2Rating glicko2_update(const Glicko2Rating& player, const std::vector<Glicko2Game>& games,
                                           double tau = kGlicko2DefaultTau);

} // namespace kadoka::othello
