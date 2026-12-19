#pragma once

#include <cstddef>

namespace kadoka::othello::presentation {

/*
{
  "責務": { "TurnState": "1 手の演出の段階を表す。入力と次の手番の開始は Idle だけで受け付ける（#131）" },
  "値": {
    "Idle": "手番待ち。入力と次の着手を受け付ける",
    "MoveSelected": "着手が決まった。キャラクターを呼ぶ前",
    "CharacterEntering": "キャラクターが対象マスへ向かっている",
    "PlacingStone": "石を置く瞬間の直前・直後。反映はまだ行わない",
    "ApplyingBoard": "Board に着手を反映する段階（1 手に 1 回だけ）",
    "CharacterLeaving": "キャラクターが待機位置へ戻っている",
    "TurnComplete": "この手の演出と反映が終わった。次の Idle へ戻す前",
    "GameFinished": "最終手の後。次の手番は始めない"
  }
}
*/
enum class TurnState {
    Idle,
    MoveSelected,
    CharacterEntering,
    PlacingStone,
    ApplyingBoard,
    CharacterLeaving,
    TurnComplete,
    GameFinished,
};

/*
{
  "責務": { "TurnStateMachine": "1 手ごとの演出の段階を進める state machine。入力ロック・二重着手の防止・skip を担う（#131）" },
  "処理": [
    "begin_move は Idle の時だけ受け付け、それ以外は拒否して拒否回数を増やす",
    "パスは着手の演出（キャラクター）を通さず ApplyingBoard へ直接進む",
    "skip は反映の前のどの段階からでも ApplyingBoard へ進める。反映の回数は 1 手につき 1 回",
    "最終手の後は GameFinished へ進み、次の手番を始めない"
  ],
  "フィールド": {
    "state_": "現在の段階",
    "has_character_": "この手がキャラクターの演出を通すか",
    "applied_for_move_": "この手で反映の要求をもう出したか（二重適用の防止）",
    "rejected_inputs_": "Idle 以外で受け取った着手の回数"
  },
  "補足": ["時間や描画は持たない。段階の遷移だけを決める。Core と AI は参照しない"]
}
*/
class TurnStateMachine {
public:
    /*
    {
      "責務": { "TurnStateMachine": "Idle から始める" }
    }
    */
    TurnStateMachine() = default;

    /*
    {
      "責務": { "state": "現在の段階を返す" },
      "戻り値": { "TurnState": "現在の段階" }
    }
    */
    [[nodiscard]] TurnState state() const noexcept;

    /*
    {
      "責務": { "accepts_input": "今、着手の入力を受けてよいか" },
      "戻り値": { "bool": "Idle の時だけ真" }
    }
    */
    [[nodiscard]] bool accepts_input() const noexcept;

    /*
    {
      "責務": { "rejected_inputs": "Idle 以外で拒否した着手の回数" },
      "戻り値": { "size_t": "拒否した回数" }
    }
    */
    [[nodiscard]] std::size_t rejected_inputs() const noexcept;

    /*
    {
      "責務": { "begin_move": "着手を受け付け、この手の演出を始める" },
      "処理": [
        "Idle 以外なら拒否し、拒否回数を増やして false を返す",
        "パスなら ApplyingBoard へ、キャラクターがあれば MoveSelected へ進む"
      ],
      "引数": {
        "has_character": "この手がキャラクターの演出を通すか（OFF・パスなら false）",
        "is_pass": "パスか"
      },
      "戻り値": { "bool": "受け付けたか" }
    }
    */
    bool begin_move(bool has_character, bool is_pass);

    /*
    {
      "責務": { "advance": "演出の次の段階へ進める（反映の段階は apply_done で進む）" },
      "処理": [
        "MoveSelected → CharacterEntering → PlacingStone → ApplyingBoard の順",
        "CharacterLeaving → TurnComplete。キャラクターが無い時は ApplyingBoard の後に TurnComplete"
      ],
      "戻り値": { "bool": "進めたか（ApplyingBoard・Idle などでは進まない）" }
    }
    */
    bool advance();

    /*
    {
      "責務": { "request_apply": "ApplyingBoard で反映を1回だけ要求する" },
      "処理": [
        "ApplyingBoard の時、この手で未要求なら要求済みにして真を返す",
        "2 回目以降や別の段階では偽を返す（二重適用を防ぐ）"
      ],
      "戻り値": { "bool": "呼び出し側が Board を変えてよいか" }
    }
    */
    bool request_apply();

    /*
    {
      "責務": { "skip": "演出を飛ばして反映の段階へ進める（cancel と同じ扱い）" },
      "処理": [
        "反映の前の段階（MoveSelected・CharacterEntering・PlacingStone・CharacterLeaving）から ApplyingBoard へ",
        "反映の後・Idle では何もしない"
      ],
      "戻り値": { "bool": "進めたか" }
    }
    */
    bool skip();

    /*
    {
      "責務": { "finish_turn": "反映の後にこの手を終え、次の手番へ戻すか、終局へ進める" },
      "処理": [
        "TurnComplete の時だけ受け付ける",
        "game_finished なら GameFinished、そうでなければ Idle へ進む"
      ],
      "引数": { "game_finished": "この手で対局が終わったか" },
      "戻り値": { "bool": "終えられたか" }
    }
    */
    bool finish_turn(bool game_finished);

private:
    TurnState state_{TurnState::Idle};
    bool has_character_{false};
    bool applied_for_move_{false};
    std::size_t rejected_inputs_{0};
};

}  // namespace kadoka::othello::presentation
