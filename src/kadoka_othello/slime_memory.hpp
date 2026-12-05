#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/position_identity.hpp"
#include "kadoka_othello/types.hpp"

namespace kadoka::othello::slime {

// 魔素（mana）ノードの識別子。0 から node_count-1 までの連番
using NodeId = std::uint32_t;
// 記憶の識別子。0 は無効値で、記憶は 1 から連番で作られる
using MemoryId = std::uint64_t;
// 乱数源。種を同じにすれば配置・忘却・フォールバックが再現する
using SlimeRng = std::mt19937_64;

inline constexpr NodeId kNoNode = 0xFFFFFFFFu;
inline constexpr MemoryId kNoMemory = 0;
inline constexpr std::uint32_t kSlimeMemoryFormatVersion = 1;
inline constexpr const char* kSlimeMemoryFormatHeader = "kadoka.slime_memory.v1";
// 経路の既定上限。これを超える経路は、これ以上の押し出しができない（忘却の対象）
inline constexpr std::size_t kDefaultMaxPathLength = 8;
// 新規記憶の経路長の範囲（2〜3魔素）
inline constexpr std::size_t kMinNewPathLength = 2;
inline constexpr std::size_t kMaxNewPathLength = 3;
// 1回の挿入で衝突時に試す開始点の最大数。尽きたら配置に失敗する
inline constexpr std::size_t kMaxTargetAttempts = 32;

/*
{
  "責務": { "ExperienceSource": "記憶の由来（教師データか自己の出力か）を表す" },
  "補足": [
    "保存時は teacher / self / unknown の文字列で書く",
    "由来は学習の重み付けには使わず、記録と検査のために保持する"
  ]
}
*/
enum class ExperienceSource : std::uint8_t {
    Teacher,
    Self,
    Unknown,
};

/*
{
  "責務": { "experience_source_name": "由来を保存用の文字列にする" },
  "引数": { "source": "変換する由来" },
  "戻り値": { "string_view": "teacher, self, unknown のいずれか" }
}
*/
[[nodiscard]] std::string_view experience_source_name(ExperienceSource source) noexcept;

/*
{
  "責務": { "parse_experience_source": "保存用の文字列を由来に戻す" },
  "引数": { "text": "teacher, self, unknown のいずれか" },
  "戻り値": { "ExperienceSource": "解析した由来" },
  "エラー": { "std::invalid_argument": "未知の文字列" }
}
*/
[[nodiscard]] ExperienceSource parse_experience_source(std::string_view text);

/*
{
  "責務": { "MemoryPayload": "記憶が表す「局面と指し手」の組。記憶の中身であり、経路とは独立している" },
  "フィールド": {
    "position": "局面の同一性（規則・盤面寸法・手番・盤面）",
    "move": "その局面で記憶された指し手（手番と座標）"
  }
}
*/
struct MemoryPayload {
    PositionIdentity position;
    Move move{};
};

/*
{
  "責務": { "payload_key": "局面と指し手から、記憶の同一性を表す文字列を作る" },
  "引数": { "payload": "局面と指し手の組" },
  "戻り値": { "string": "同じ局面・同じ指し手なら必ず同じ文字列になるキー" },
  "補足": [
    "手順や由来は含めない（同一記憶の再経験を判定するため）",
    "手番と指し手の手番は、局面の手番と食い違っていても別物として扱う"
  ]
}
*/
[[nodiscard]] std::string payload_key(const MemoryPayload& payload);

/*
{
  "責務": { "SlimeMemory": "1件の記憶。局面と指し手を、魔素ノードの経路で保持する" },
  "フィールド": {
    "id": "記憶の識別子",
    "key": "payload_key の結果。同一記憶の判定に使う",
    "payload": "局面と指し手",
    "path": "経路の魔素ノード。先頭が入口（想起の開始点）で、連続する要素同士がリンクされる",
    "source": "記憶の由来",
    "exposure_count": "この記憶が経験された回数（初回と再経験の合計）"
  },
  "補足": [
    "経路の各ノードは高々1つの記憶に属する",
    "経路は同じノードを2回含まない（循環の防止）"
  ]
}
*/
struct SlimeMemory {
    MemoryId id{kNoMemory};
    std::string key;
    MemoryPayload payload;
    std::vector<NodeId> path;
    ExperienceSource source{ExperienceSource::Unknown};
    std::uint64_t exposure_count{0};
};

/*
{
  "責務": { "InsertStatus": "挿入・再経験の結果の種類" },
  "補足": [
    "Inserted: 新しい記憶を配置した",
    "Refreshed: 既存の記憶を再経験し、経路を張り直した",
    "NoPlacement: 試行回数内に配置できず、記憶は残らなかった"
  ]
}
*/
enum class InsertStatus : std::uint8_t {
    Inserted,
    Refreshed,
    NoPlacement,
};

/*
{
  "責務": { "InsertResult": "挿入・再経験の結果を、記憶の識別子と共に返す" },
  "フィールド": {
    "status": "結果の種類",
    "id": "対象の記憶の識別子。NoPlacement の時は kNoMemory"
  }
}
*/
struct InsertResult {
    InsertStatus status{InsertStatus::NoPlacement};
    MemoryId id{kNoMemory};
};

/*
{
  "責務": { "ForgetReason": "記憶を忘れた理由" },
  "補足": [
    "DisplacementBlocked: 衝突した記憶を押し出せず（退避先がない）、忘れた",
    "Unplaceable: 再経験で経路を張り直せず、記憶が消えた"
  ]
}
*/
enum class ForgetReason : std::uint8_t {
    DisplacementBlocked,
    Unplaceable,
};

/*
{
  "責務": { "SlimeEventCounters": "配置の出来事（衝突・押し出し・忘却・再経験）の累計" },
  "フィールド": {
    "collisions": "新規配置で、開始点が既存記憶の魔素に当たった回数",
    "displacements": "押し出しで、既存記憶の経路へ退避用の魔素を追加した回数",
    "forgets": "忘却した記憶の数",
    "reexperiences": "既存記憶の再経験を行った回数",
    "forgets_displacement_blocked": "退避できないため忘れた記憶の数",
    "forgets_unplaceable": "再経験で経路を張れず消えた記憶の数"
  }
}
*/
struct SlimeEventCounters {
    std::uint64_t collisions{0};
    std::uint64_t displacements{0};
    std::uint64_t forgets{0};
    std::uint64_t reexperiences{0};
    std::uint64_t forgets_displacement_blocked{0};
    std::uint64_t forgets_unplaceable{0};
};

/*
{
  "責務": { "RecallOutcome": "想起の結果の種類" },
  "補足": [
    "Hit: 思考期限内に、記憶された指し手を想起できた",
    "Miss: 局面の記憶が無かった",
    "RememberedNotRecalled: 記憶はあったが、思考期限内に想起できなかった（記憶の状態は残る）"
  ]
}
*/
enum class RecallOutcome : std::uint8_t {
    Hit,
    Miss,
    RememberedNotRecalled,
};

/*
{
  "責務": { "SlimeRecallCounters": "想起の結果の累計と、想起までに要した仮想時間の合計" },
  "フィールド": {
    "hits": "想起に成功した回数",
    "misses": "記憶が無かった回数",
    "timeouts": "記憶はあったが期限内に想起できなかった回数",
    "hit_ticks_total": "想起に成功した時の仮想時間の合計",
    "hit_ticks_samples": "想起時間を計測した回数（成功回数と同じ）"
  }
}
*/
struct SlimeRecallCounters {
    std::uint64_t hits{0};
    std::uint64_t misses{0};
    std::uint64_t timeouts{0};
    std::uint64_t hit_ticks_total{0};
    std::uint64_t hit_ticks_samples{0};
};

/*
{
  "責務": { "SlimeMemoryStore": "魔素ノードの容量を管理し、記憶の配置・再経験・忘却・保存を行う" },
  "フィールド": {
    "node_count_": "魔素ノードの総数（総魔素量）",
    "max_path_length_": "経路長の上限。押し出しで、これ以上伸ばせない場合は忘却する",
    "owner_": "各ノードの所有記憶。0 は空きを表す",
    "memories_": "識別子順に並んだ記憶の表",
    "key_index_": "同一記憶の判定用の key から識別子への索引",
    "next_id_": "次に割り当てる記憶の識別子",
    "rng_": "配置に使う乱数源",
    "event_counters_": "衝突・押し出し・忘却・再経験の累計",
    "recall_counters_": "想起の累計（想起側が記録する）"
  },
  "処理": [
    "挿入: 同一記憶なら再経験、新規なら開始点を選んで配置する",
    "衝突: 開始点が既存記憶なら、退避用の空きノードを経路の先頭へ足す（押し出し）",
    "押し出し不能: 空きが無いか経路上限に達していれば、その記憶を忘れて空きを作る",
    "保存と読込: 版付きのテキストにし、読込時に不変条件を検査する"
  ],
  "補足": [
    "総魔素量を超えて記憶を持つことはない（used + free = node_count）",
    "時間経過による削除は行わない。忘却は衝突による押し出し不能の時だけ起きる"
  ]
}
*/
class SlimeMemoryStore {
public:
    /*
    {
      "責務": { "SlimeMemoryStore": "空の記憶表を作る" },
      "処理": ["魔素ノードを全て空きにする", "乱数源を種で初期化する"],
      "引数": {
        "node_count": "総魔素量。1以上",
        "seed": "配置用の乱数の種",
        "max_path_length": "経路長の上限。kMaxNewPathLength 以上"
      },
      "エラー": { "std::invalid_argument": "node_count が0、または経路上限が新規経路長より小さい" }
    }
    */
    SlimeMemoryStore(std::size_t node_count, std::uint64_t seed,
                     std::size_t max_path_length = kDefaultMaxPathLength);

    /*
    {
      "責務": { "node_count": "総魔素量を返す" },
      "戻り値": { "size_t": "魔素ノードの総数" }
    }
    */
    [[nodiscard]] std::size_t node_count() const noexcept;
    /*
    {
      "責務": { "max_path_length": "経路長の上限を返す" },
      "戻り値": { "size_t": "経路長の上限" }
    }
    */
    [[nodiscard]] std::size_t max_path_length() const noexcept;
    /*
    {
      "責務": { "used_node_count": "記憶に使われている魔素の数を返す" },
      "戻り値": { "size_t": "使用中の魔素数" }
    }
    */
    [[nodiscard]] std::size_t used_node_count() const noexcept;
    /*
    {
      "責務": { "free_node_count": "空きの魔素の数を返す" },
      "戻り値": { "size_t": "空きの魔素数（総魔素量から使用中を引いた値）" }
    }
    */
    [[nodiscard]] std::size_t free_node_count() const noexcept;
    /*
    {
      "責務": { "memory_count": "記憶の件数を返す" },
      "戻り値": { "size_t": "記憶の件数" }
    }
    */
    [[nodiscard]] std::size_t memory_count() const noexcept;
    /*
    {
      "責務": { "find": "識別子から記憶を探す" },
      "引数": { "id": "記憶の識別子" },
      "戻り値": { "SlimeMemory*": "見つかった記憶。無ければ nullptr" }
    }
    */
    [[nodiscard]] const SlimeMemory* find(MemoryId id) const noexcept;
    /*
    {
      "責務": { "find_by_key": "同一記憶の key から記憶を探す" },
      "引数": { "key": "payload_key の結果" },
      "戻り値": { "SlimeMemory*": "見つかった記憶。無ければ nullptr" }
    }
    */
    [[nodiscard]] const SlimeMemory* find_by_key(const std::string& key) const;
    /*
    {
      "責務": { "memories": "識別子順の記憶の表を返す" },
      "戻り値": { "map": "識別子から記憶への表（読み取り専用）" }
    }
    */
    [[nodiscard]] const std::map<MemoryId, SlimeMemory>& memories() const noexcept;
    /*
    {
      "責務": { "owner_of": "魔素ノードを所有している記憶を返す" },
      "引数": { "node": "調べる魔素ノード" },
      "戻り値": { "MemoryId": "所有する記憶の識別子。空きなら kNoMemory" },
      "エラー": { "std::out_of_range": "node が総魔素量以上" }
    }
    */
    [[nodiscard]] MemoryId owner_of(NodeId node) const;
    /*
    {
      "責務": { "event_counters": "配置の出来事の累計を返す" },
      "戻り値": { "SlimeEventCounters": "累計（読み取り専用）" }
    }
    */
    [[nodiscard]] const SlimeEventCounters& event_counters() const noexcept;
    /*
    {
      "責務": { "recall_counters": "想起の累計を返す" },
      "戻り値": { "SlimeRecallCounters": "累計（読み取り専用）" }
    }
    */
    [[nodiscard]] const SlimeRecallCounters& recall_counters() const noexcept;
    /*
    {
      "責務": { "record_recall": "想起の結果を累計に加える" },
      "処理": [
        "Hit なら成功回数と仮想時間を加える",
        "Miss なら不在回数を、RememberedNotRecalled なら期限切れ回数を加える"
      ],
      "引数": {
        "outcome": "想起の結果",
        "ticks": "想起に要した仮想時間（Hit の時だけ使う）"
      },
      "副作用": { "recall_counters_": "累計が増える" }
    }
    */
    void record_recall(RecallOutcome outcome, std::uint64_t ticks) noexcept;
    /*
    {
      "責務": { "rng": "配置・想起に使う乱数源を返す" },
      "戻り値": { "SlimeRng&": "乱数源（呼び出し側が進める）" }
    }
    */
    [[nodiscard]] SlimeRng& rng() noexcept;

    /*
    {
      "責務": { "insert": "記憶を挿入する。同一記憶なら再経験し、新規なら魔素を配置する" },
      "処理": [
        "payload_key で同一記憶を探し、あれば reexperience を行う",
        "無ければ新規の識別子を振り、place_new で配置する",
        "配置できなければ記憶を残さず NoPlacement を返す"
      ],
      "引数": {
        "payload": "局面と指し手",
        "source": "記憶の由来（新規の時だけ使う）"
      },
      "戻り値": { "InsertResult": "結果の種類と記憶の識別子" },
      "副作用": { "memories_": "記憶が増える、または経路が張り直される", "owner_": "魔素の所有が変わる" }
    }
    */
    InsertResult insert(const MemoryPayload& payload, ExperienceSource source);

    /*
    {
      "責務": { "reexperience": "既存記憶を再経験し、古い経路を外して短い経路を張り直す" },
      "処理": [
        "古い経路の魔素を全て空きにする",
        "経験回数を1増やす",
        "place_new で2〜3魔素の新しい経路を張る",
        "張れなければ記憶を忘れる（Unplaceable）"
      ],
      "引数": { "id": "再経験する記憶の識別子" },
      "戻り値": { "InsertResult": "Refreshed、または張れなかった時は NoPlacement" },
      "副作用": { "memories_": "経路が張り直される。張れなければ記憶が消える", "event_counters_": "再経験・忘却が増える" },
      "エラー": { "std::invalid_argument": "識別子の記憶が無い" }
    }
    */
    InsertResult reexperience(MemoryId id);

    /*
    {
      "責務": { "forget": "記憶を消し、使っていた魔素を空きに戻す" },
      "処理": ["経路の魔素を全て空きにする", "表と索引から記憶を外す", "理由ごとに忘却件数を数える"],
      "引数": {
        "id": "忘れる記憶の識別子",
        "reason": "忘れた理由"
      },
      "戻り値": { "bool": "消した時 true。識別子の記憶が無ければ false" },
      "副作用": { "memories_": "記憶が1件減る", "owner_": "経路の魔素が空きになる", "event_counters_": "忘却件数が増える" }
    }
    */
    bool forget(MemoryId id, ForgetReason reason);

    /*
    {
      "責務": { "check_invariants": "記憶表と魔素の所有の整合性を検査する" },
      "処理": [
        "経路が空でなく、経路上限以下で、同じノードを2回含まないことを確かめる",
        "各経路のノードの所有者が記憶の識別子と一致することを確かめる",
        "使用中の魔素数が経路の合計と一致し、総魔素量を超えないことを確かめる",
        "索引と表が1対1に対応することを確かめる"
      ],
      "引数": { "reason": "違反した理由を書く先。nullptr なら書かない" },
      "戻り値": { "bool": "全て満たせば true" }
    }
    */
    [[nodiscard]] bool check_invariants(std::string* reason = nullptr) const;

    /*
    {
      "責務": { "serialize": "記憶表と累計を、版付きのテキストにする" },
      "処理": [
        "版の見出しと総魔素量、経路上限、採番、乱数の状態を書く",
        "累計を書く",
        "識別子順に記憶を1行ずつ書く（経路は連続する魔素の列）"
      ],
      "戻り値": { "string": "保存用のテキスト" }
    }
    */
    [[nodiscard]] std::string serialize() const;

    /*
    {
      "責務": { "deserialize": "serialize の結果を読み、記憶表を復元する" },
      "処理": [
        "版の見出しを確かめる",
        "各行の項目を解析し、未知や欠落の項目を拒否する",
        "経路と所有の整合性を検査してから復元する"
      ],
      "引数": { "text": "serialize の結果" },
      "戻り値": { "SlimeMemoryStore": "復元した記憶表" },
      "エラー": { "std::invalid_argument": "版が違う、項目が壊れている、不変条件に反する" }
    }
    */
    [[nodiscard]] static SlimeMemoryStore deserialize(std::string_view text);

private:
    /*
    {
      "責務": { "place_new": "記憶を経路として配置する。衝突時は押し出すか忘れて空きを作る" },
      "処理": [
        "試行ごとに、ランダムな開始点を総魔素の中から選ぶ",
        "開始点が空きなら、残りの経路を空きから選んで記憶を登録する",
        "開始点が既存記憶なら衝突として数え、退避できれば経路の先頭へ退避用の空きを足す",
        "退避できなければ、その記憶を忘れて空きを作り、同じ試行で配置を続ける",
        "試行回数を使い切れば失敗を返す"
      ],
      "引数": { "memory": "配置する記憶。識別子と由来と経験回数が設定済み。成功時は経路が入る" },
      "戻り値": { "bool": "配置できた時 true" },
      "副作用": { "owner_": "魔素の所有が変わる", "memories_": "記憶が登録される、または押し出し・忘却で変わる", "event_counters_": "衝突・押し出し・忘却が増える" },
      "補足": [
        "経路長は 2〜3 の乱数だが、空きが足りない時は短くなる",
        "押し出しで伸びた経路も、経路上限を超えない"
      ]
    }
    */
    bool place_new(SlimeMemory& memory);

    /*
    {
      "責務": { "retreat_possible": "記憶の経路へ退避用の空きを足せるかを判定する" },
      "処理": ["空きノードが1つ以上あるかを見る", "経路が上限に達していないかを見る"],
      "引数": { "memory": "押し出される側の記憶" },
      "戻り値": { "bool": "足せる時 true" }
    }
    */
    [[nodiscard]] bool retreat_possible(const SlimeMemory& memory) const;

    /*
    {
      "責務": { "pick_free_node": "空きの魔素から乱数で1つ選ぶ" },
      "処理": ["空きの一覧を作る", "一覧から乱数で1つ選んで取り除く"],
      "引数": { "excluded": "除外する魔素（既に経路に入れた魔素など）" },
      "戻り値": { "optional<NodeId>": "選んだ魔素。空きが無ければ nullopt" }
    }
    */
    [[nodiscard]] std::optional<NodeId> pick_free_node(const std::vector<NodeId>& excluded);

    /*
    {
      "責務": { "release_path": "記憶の経路の魔素を全て空きに戻す" },
      "処理": ["経路の各ノードの所有者を空きにする"],
      "引数": { "memory": "経路を外す記憶" },
      "副作用": { "owner_": "経路のノードが空きになる" }
    }
    */
    void release_path(const SlimeMemory& memory);

    /*
    {
      "責務": { "register_memory": "配置済みの記憶を表と索引に登録する" },
      "処理": ["経路の各ノードの所有者を記憶の識別子にする", "表と索引へ登録する"],
      "引数": { "memory": "経路が設定済みの記憶" },
      "副作用": { "owner_": "経路のノードが記憶の所有になる", "memories_": "表に登録される", "key_index_": "索引に登録される" }
    }
    */
    void register_memory(SlimeMemory memory);

    std::size_t node_count_;
    std::size_t max_path_length_;
    std::vector<MemoryId> owner_;
    std::map<MemoryId, SlimeMemory> memories_;
    std::map<std::string, MemoryId> key_index_;
    MemoryId next_id_{1};
    SlimeRng rng_;
    SlimeEventCounters event_counters_;
    SlimeRecallCounters recall_counters_;
    std::size_t used_nodes_{0};
};

/*
{
  "責務": { "SlimeMemoryMetrics": "記憶表の状態と累計を、読み取り専用の要約にまとめる" },
  "フィールド": {
    "node_count": "総魔素量",
    "used_mana": "使用中の魔素数",
    "free_mana": "空きの魔素数",
    "memory_count": "記憶の件数",
    "average_path_length": "記憶の平均経路長。記憶が無ければ 0",
    "path_length_histogram": "経路長ごとの記憶の件数",
    "collisions": "衝突の累計",
    "displacements": "押し出しの累計",
    "forgets": "忘却の累計",
    "reexperiences": "再経験の累計",
    "recall_hits": "想起の成功回数",
    "recall_misses": "記憶が無かった回数",
    "recall_timeouts": "期限切れ回数",
    "average_recall_ticks": "想起成功時の平均仮想時間。成功が無ければ 0"
  }
}
*/
struct SlimeMemoryMetrics {
    std::size_t node_count{0};
    std::size_t used_mana{0};
    std::size_t free_mana{0};
    std::size_t memory_count{0};
    double average_path_length{0.0};
    std::map<std::size_t, std::size_t> path_length_histogram;
    std::uint64_t collisions{0};
    std::uint64_t displacements{0};
    std::uint64_t forgets{0};
    std::uint64_t reexperiences{0};
    std::uint64_t recall_hits{0};
    std::uint64_t recall_misses{0};
    std::uint64_t recall_timeouts{0};
    double average_recall_ticks{0.0};
};

/*
{
  "責務": { "inspect_slime_memory": "記憶表の状態を、想起の挙動を変えずに読み取る" },
  "処理": ["魔素の使用量と経路長の分布を数える", "累計をそのまま写す"],
  "引数": { "store": "調べる記憶表" },
  "戻り値": { "SlimeMemoryMetrics": "要約" },
  "副作用": { "なし": "store も乱数の状態も変えない" }
}
*/
[[nodiscard]] SlimeMemoryMetrics inspect_slime_memory(const SlimeMemoryStore& store);

}  // namespace kadoka::othello::slime
