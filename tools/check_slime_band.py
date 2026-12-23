#!/usr/bin/env python3
"""スライムAI の強さ帯（Maru < Kadoka < Slime）を League の集計から判定する（#309）。

使い方: python3 tools/check_slime_band.py <league-summary.json> <artifact.json|->

League 集計（kadoka.league_summary.v1）から、決定的な項目だけを抜き出した artifact を作り、
強さ帯の判定を付ける。思考時間（think_us など）と、それを含むゲームログの指紋は実行ごとに変わるので artifact に含めない。

判定:
- 各境界（下位 < 上位）は直接対決の勝敗（引き分けを除く）の符号検定で判定する。
- z = (上位の勝数 - 下位の勝数) / sqrt(勝数の和)。z >= 2 なら met、z <= -2 なら not_met、
  その間は undetermined（差が雑音の範囲で、帯を判定できない）。
- 帯全体は、境界の中で最も弱い判定にする。
"""

import json
import math
import sys

SCHEMA = "kadoka.slime_league_artifact.v1"
Z_THRESHOLD = 2.0
# 下位から上位へ並べた強さ帯。参加者は package の id（@ より前）で照合する
BAND = [
    ("kadoka.obake_maru", "kadoka.obake_kadoka"),
    ("kadoka.obake_kadoka", "kadoka.slime"),
]
RANK = {"undetermined": 0, "not_met": -1, "met": 1}


def family(participant_id):
    """
    {
      "責務": { "family": "参加者の id から package の名前（@ より前）を取り出す" },
      "引数": { "participant_id": "League の参加者 id" },
      "戻り値": { "str": "kadoka.slime などの package の名前" }
    }
    """
    return participant_id.split("@", 1)[0]


def head_to_head(pairs, lower, upper):
    """
    {
      "責務": { "head_to_head": "2 つの package の直接対決を、下位側・上位側の勝数で返す" },
      "処理": ["両側の順序を問わず pairs を探し、下位の立場で勝敗を読み替える"],
      "引数": {
        "pairs": "League 集計の pairs",
        "lower": "下位の package の名前",
        "upper": "上位の package の名前"
      },
      "戻り値": { "dict|None": "games・lower_wins・upper_wins・draws。対局が無ければ None" },
      "エラー": { "KeyError": "pairs の項目に必要なキーが無い時" }
    }
    """
    for pair in pairs:
        first, second = family(pair["first"]), family(pair["second"])
        if {first, second} != {lower, upper}:
            continue
        if first == lower:
            lower_wins, upper_wins = pair["first_wins"], pair["second_wins"]
        else:
            lower_wins, upper_wins = pair["second_wins"], pair["first_wins"]
        return {
            "games": pair["games"],
            "lower_wins": lower_wins,
            "upper_wins": upper_wins,
            "draws": pair["draws"],
        }
    return None


def judge_boundary(pairs, lower, upper):
    """
    {
      "責務": { "judge_boundary": "下位 < 上位 の境界を、直接対決の符号検定で判定する" },
      "処理": [
        "勝数の差を、引き分けを除いた勝敗の数の平方根で割り z を求める",
        "z が閾値以上なら met、以下の負なら not_met、それ以外は undetermined"
      ],
      "引数": {
        "pairs": "League 集計の pairs",
        "lower": "下位の package の名前",
        "upper": "上位の package の名前"
      },
      "戻り値": { "dict": "境界の判定（games・勝数・z・judgement）。直接対決が無ければ judgement は missing" }
    }
    """
    record = head_to_head(pairs, lower, upper)
    if record is None:
        return {"lower": lower, "upper": upper, "judgement": "missing"}
    decisive = record["lower_wins"] + record["upper_wins"]
    if decisive == 0:
        z = 0.0
    else:
        z = (record["upper_wins"] - record["lower_wins"]) / math.sqrt(decisive)
    if z >= Z_THRESHOLD:
        judgement = "met"
    elif z <= -Z_THRESHOLD:
        judgement = "not_met"
    else:
        judgement = "undetermined"
    return {
        "lower": lower,
        "upper": upper,
        "games": record["games"],
        "lower_wins": record["lower_wins"],
        "upper_wins": record["upper_wins"],
        "draws": record["draws"],
        "z": round(z, 3),
        "judgement": judgement,
    }


def judge_band(summary):
    """
    {
      "責務": { "judge_band": "League 集計から、強さ帯の判定を作る" },
      "処理": [
        "BAND の各境界を judge_boundary で判定する",
        "帯全体の判定は、境界の中で最も弱いものにする"
      ],
      "引数": { "summary": "League 集計（kadoka.league_summary.v1）" },
      "戻り値": { "dict": "schema・閾値・境界ごとの判定・帯全体の判定" }
    }
    """
    checks = [judge_boundary(summary["pairs"], lower, upper) for lower, upper in BAND]
    weakest = min(checks, key=lambda check: RANK.get(check["judgement"], -1))
    participants = [
        {
            "id": entry["participant_id"],
            "games": entry["games"],
            "wins": entry["overall"]["wins"],
            "losses": entry["overall"]["losses"],
            "draws": entry["overall"]["draws"],
            "score": round(entry["score"], 6),
            "disc_difference": entry["disc_difference"],
        }
        for entry in summary["participants"]
    ]
    pairs = [
        {
            "first": pair["first"],
            "second": pair["second"],
            "games": pair["games"],
            "first_wins": pair["first_wins"],
            "second_wins": pair["second_wins"],
            "draws": pair["draws"],
            "first_disc_difference": pair["first_disc_difference"],
        }
        for pair in summary["pairs"]
    ]
    return {
        "schema": SCHEMA,
        "source_schema": summary["format"],
        "participants": participants,
        "pairs": pairs,
        "z_threshold": Z_THRESHOLD,
        "checks": checks,
        "band": weakest["judgement"],
    }


def main(argv):
    """
    {
      "責務": { "main": "League 集計から artifact と強さ帯の判定を作る" },
      "引数": { "argv": "summary.json と、出力先（- は標準出力）" },
      "戻り値": "終了コード。使い方の誤りは 2、それ以外は 0",
      "副作用": { "出力先": "artifact の JSON を書く" }
    }
    """
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    with open(argv[1], encoding="utf-8") as handle:
        summary = json.load(handle)
    result = judge_band(summary)
    text = json.dumps(result, ensure_ascii=False, indent=2, sort_keys=True) + "\n"
    if argv[2] == "-":
        sys.stdout.write(text)
    else:
        with open(argv[2], "w", encoding="utf-8", newline="\n") as handle:
            handle.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
