#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

#include "kadoka_othello/game.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::presentation {

// 演出の対象（キャラクター）の名前。Core と AI はこの中身を知らず、演出層だけが解決する（#130）
using CharacterId = std::string;

/*
{
  "責務": { "PresentationSettings": "おばけモードの有効・無効と、黒白に割り当てるキャラクターを保持する（#130）" },
  "フィールド": {
    "obake_mode": "おばけモードが有効か。既定は無効（OFF の時は既存の経路をそのまま使う）",
    "black_character": "黒の着手に使うキャラクターの名前",
    "white_character": "白の着手に使うキャラクターの名前"
  },
  "補足": ["既定の名前は演出層の設定だけに置き、Core と AI には書かない"]
}
*/
struct PresentationSettings {
    bool obake_mode{false};
    CharacterId black_character{"kadoka"};
    CharacterId white_character{"maru"};
};

/*
{
  "責務": { "CharacterResolver": "手番の色から、その着手で演出するキャラクターを解決する（#130）" },
  "処理": [
    "resolve(side) は、おばけモードが OFF なら何も返さない（既存の経路へ戻す）",
    "ON なら、黒は black_character、白は white_character を返す"
  ],
  "補足": ["Core と AI はこの型を知らない。演出層の実装だけが使う"]
}
*/
class CharacterResolver {
public:
    virtual ~CharacterResolver() = default;

    /*
    {
      "責務": { "resolve": "手番の色からキャラクターの名前を返す" },
      "引数": { "side": "着手する側（黒・白）" },
      "戻り値": { "optional<CharacterId>": "演出するキャラクター。演出しない時は空" }
    }
    */
    [[nodiscard]] virtual std::optional<CharacterId> resolve(Player side) const = 0;
};

/*
{
  "責務": { "SettingsCharacterResolver": "PresentationSettings から CharacterResolver を作る既定の実装（#130）" },
  "フィールド": { "settings": "解決に使う設定の写し" }
}
*/
class SettingsCharacterResolver final : public CharacterResolver {
public:
    /*
    {
      "責務": { "SettingsCharacterResolver": "設定を写して解決器を作る" },
      "引数": { "settings": "おばけモードの設定" }
    }
    */
    explicit SettingsCharacterResolver(PresentationSettings settings);

    /*
    {
      "責務": { "resolve": "OFF なら空、ON なら黒白に割り当てた名前を返す" },
      "補足": ["名前が空の時は演出しない扱いにする（設定の欠けを既存経路で補う）"]
    }
    */
    [[nodiscard]] std::optional<CharacterId> resolve(Player side) const override;

private:
    PresentationSettings settings_;
};

/*
{
  "責務": { "MoveDecision": "検証済みの着手。Board はまだ変えていない（決定と反映の境界）（#130）" },
  "フィールド": {
    "move": "決まった着手（手番と位置）",
    "ply": "この着手の手数（反映前の値）",
    "actor_character": "演出するキャラクター。OFF の時は空"
  }
}
*/
struct MoveDecision {
    Move move{};
    std::size_t ply{};
    std::optional<CharacterId> actor_character;
};

/*
{
  "責務": { "PresentationEvent": "演出層へ送るイベント。着手決定と Board 反映を別々に送る（#130）" },
  "値": {
    "MoveDecided": "着手が決まった（Board はまだ変わっていない）",
    "BoardApplied": "Board に着手が反映された"
  }
}
*/
enum class PresentationEventType {
    MoveDecided,
    BoardApplied,
};

/*
{
  "責務": { "PresentationEventRecord": "演出イベント1件。種類・着手・キャラクターを持つ" },
  "フィールド": {
    "type": "イベントの種類",
    "decision": "対象の着手（決定と反映の両方で同じ内容）",
    "actor_character": "演出するキャラクター。空なら既存の経路"
  }
}
*/
struct PresentationEventRecord {
    PresentationEventType type{PresentationEventType::MoveDecided};
    MoveDecision decision{};
};

/*
{
  "責務": { "PresentationSink": "演出イベントを受ける口。描画・UI は実装側が持つ（#130）" },
  "補足": ["C++ 側に描画は無い。この口の実装は GUI のある側が作る", "Core と AI はこの型を参照しない"]
}
*/
class PresentationSink {
public:
    virtual ~PresentationSink() = default;

    /*
    {
      "責務": { "on_event": "演出イベントを1件受ける" },
      "引数": { "event": "決定または反映のイベント" }
    }
    */
    virtual void on_event(const PresentationEventRecord& event) = 0;
};

/*
{
  "責務": { "PresentationDispatcher": "人間・AI・AI 対 AI の着手を同じ経路で決定・反映する入口（#130）" },
  "処理": [
    "decide は Game の合法手一覧で合法性を確かめ、Game は変えない（コピーは作らない）",
    "apply は本物の Game へ着手を反映し、反映イベントを送る",
    "OFF の時は演出イベントを送らず、Game::play だけを使う（既存の経路）"
  ],
  "フィールド": {
    "resolver": "キャラクターを解決する口（参照を保持）",
    "sink": "イベントを受ける口（空なら送らない）"
  },
  "補足": ["Core の Game は変えない。合法性と状態遷移の権限は Game にある"]
}
*/
class PresentationDispatcher {
public:
    /*
    {
      "責務": { "PresentationDispatcher": "解決器と送り先を受けて入口を作る" },
      "引数": {
        "resolver": "キャラクターの解決器（寿命は呼び出し側が持つ）",
        "sink": "イベントの送り先（空でもよい）"
      }
    }
    */
    PresentationDispatcher(const CharacterResolver& resolver, PresentationSink* sink);

    /*
    {
      "責務": { "decide": "着手を検証し、決定を返す。盤面は変えない" },
      "処理": [
        "Game の合法手一覧に含まれれば決定を作る（コピーは作らない）",
        "OFF の時も決定は作る（演出の対象だけが空になる）"
      ],
      "引数": {
        "game": "現在の対局（変更しない）",
        "position": "着手の位置（人間・AI の提案の区別なし）"
      },
      "戻り値": { "optional<MoveDecision>": "合法なら決定、不正なら空" },
      "副作用": "決定イベント MoveDecided を送る（sink がある時のみ）"
    }
    */
    [[nodiscard]] std::optional<MoveDecision> decide(const Game& game, Position position);

    /*
    {
      "責務": { "apply": "決定を本物の Game へ反映する" },
      "処理": [
        "game.play で反映し、成功した時だけ BoardApplied を送る",
        "決定と現在の盤面が合わない時は false を返し、何もしない"
      ],
      "引数": {
        "game": "反映先の対局",
        "decision": "decide が返した決定"
      },
      "戻り値": { "bool": "反映できたか" },
      "副作用": "成功時に BoardApplied を送る（sink がある時のみ）",
      "エラー": "例外は投げない。不一致は false で返す"
    }
    */
    bool apply(Game& game, const MoveDecision& decision);

    /*
    {
      "責務": { "submit": "人間・AI の着手を、決定と反映の順で1回に行う（同期の経路）" },
      "処理": [
        "decide で検証し、合法なら apply する",
        "OFF の時と同じ結果になるよう、盤面は Game::play の結果だけで決まる"
      ],
      "引数": {
        "game": "対局",
        "position": "着手の位置"
      },
      "戻り値": { "bool": "着手できたか" }
    }
    */
    bool submit(Game& game, Position position);

private:
    void emit(PresentationEventType type, const MoveDecision& decision) const;

    const CharacterResolver* resolver_;
    PresentationSink* sink_;
};

}  // namespace kadoka::othello::presentation
