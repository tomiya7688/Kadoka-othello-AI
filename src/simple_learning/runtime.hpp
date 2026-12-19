#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "kadoka_othello/board.hpp"
#include "kadoka_othello/input_contract.hpp"
#include "kadoka_othello/types.hpp"
#include "simple_learning/artifact.hpp"
#include "simple_learning/mlp10.hpp"

namespace kadoka::othello::simple_learning {

// 推論の失敗を表す安定したコード。分岐はこの文字列で行う（Random fallback はしない）
inline constexpr std::string_view kErrorInvalidInput = "simple_learning.invalid_input";
inline constexpr std::string_view kErrorUnsupportedBoard = "simple_learning.unsupported_board";
inline constexpr std::string_view kErrorUnsupportedRules = "simple_learning.unsupported_rules";
inline constexpr std::string_view kErrorNonFiniteOutput = "simple_learning.non_finite_output";
inline constexpr std::string_view kErrorInferenceFailed = "simple_learning.inference_failed";

// package の model.json の形式の識別名（seed から作る固定の重み）
inline constexpr std::string_view kPackageModelFormatV1 = "kadoka.simple_learning.package_model.v1";
// 固定の重みの fingerprint を読む時の接頭辞（sha256:<64桁>）
inline constexpr std::string_view kSha256Prefix = "sha256:";

/*
{
  "責務": { "compute_legal_mask": "盤面から手番側の合法手を、動的な確保なしで 100 マスの合法性マスクにする（#315）" },
  "処理": [
    "空きマスごとに 8 方向を見て、相手の石を挟んで自石で終わる方向が 1 つでもあれば合法とする",
    "マスクの添字は row-major（row × 10 + col）。pass（100）は立てない",
    "合法手の数を返す。0 なら pass、1 なら推論を省く判断に使う"
  ],
  "引数": {
    "board": "盤面（一辺は 10 でなければならない）",
    "side": "手番側",
    "legal": "結果を書く合法性マスク（呼び出し前の内容は捨てる）"
  },
  "戻り値": { "size_t": "合法手の数" },
  "補足": ["rules::legal_moves と同じ結果になることを tests で固定する"]
}
*/
[[nodiscard]] std::size_t compute_legal_mask(const Board& board, Player side, LegalMask& legal);

/*
{
  "責務": { "encode_into": "盤面と合法性マスクから 301 次元の入力を、呼び出し側の固定バッファへ書く（#315）" },
  "処理": [
    "自石・相手石・合法手マスク・段階（空きマス ÷ 100）を mlp10 の並びで書く",
    "encode_position と同じ値を書く（tests で固定する）"
  ],
  "引数": {
    "board": "盤面（一辺は 10）",
    "side": "手番側",
    "legal": "compute_legal_mask が作った合法性マスク",
    "input": "書き込み先の固定バッファ（全要素を書き直す）"
  },
  "副作用": "input の内容を書き換える。動的な確保はしない"
}
*/
void encode_into(const Board& board, Player side, const LegalMask& legal, EncodedInput& input);

/*
{
  "責務": { "SimpleLearningTelemetry": "推論経路の計測値を保持する。手ごとの判断の内訳を後から読めるようにする（#315・#451）" },
  "フィールド": {
    "think_calls": "think が呼ばれた回数",
    "inference_calls": "ネットワークの推論を行った回数",
    "forced_moves": "合法手が 1 つで推論を省いた回数",
    "passes": "合法手が無く pass を返した回数",
    "errors": "安定したコードで失敗を返した回数",
    "last_inference_ns": "直近の推論（符号化・推論・選択）の経過時間（ナノ秒）。推論が無い時は 0"
  },
  "補足": ["経過時間は Runtime が外側で測る値で、AI 自身が報告する値ではない"]
}
*/
struct SimpleLearningTelemetry {
    std::uint64_t think_calls{0};
    std::uint64_t inference_calls{0};
    std::uint64_t forced_moves{0};
    std::uint64_t passes{0};
    std::uint64_t errors{0};
    std::uint64_t last_inference_ns{0};
};

/*
{
  "責務": { "SimpleLearningModel": "読み込み検査を通った、読み取り専用の固定の重みと fingerprint を保持する（#315）" },
  "処理": [
    "コンストラクタで形と有限性を検査し、違えば例外を投げる（wrong-size のモデルは読み込み時に拒否する）",
    "生成後は変更しない。package の対局の間で共有してよい"
  ],
  "フィールド": {
    "network": "検査済みの重み（読み取り専用）",
    "model_id": "モデルの識別名",
    "weights_fingerprint": "重みの fingerprint（sha256:<64桁>。canonical tensor order の little-endian f32）",
    "identity_fingerprint": "盤面サイズ・入力契約・MoveEncoding・architecture・重みから作る model の識別子（sha256:<64桁>・#316）"
  },
  "補足": ["入力契約（kadoka.core_state.v1・301 次元）は architecture に固定されている", "盤面は 10 のみ。識別子に盤面サイズを含めるので、8x8 の model と混ざらない（#316）"]
}
*/
class SimpleLearningModel {
public:
    /*
    {
      "責務": { "SimpleLearningModel": "重みと識別名から作り、形と有限性を検査する（#315・#316）" },
      "処理": ["重みの fingerprint と、盤面サイズ・入力契約・MoveEncoding・architecture を合わせた identity fingerprint を作る"],
      "引数": {
        "network": "重み",
        "model_id": "モデルの識別名（空は不可）",
        "weights_fingerprint": "重みの fingerprint（sha256:<64桁>）。空の時は重みから計算する"
      },
      "エラー": {
        "invalid_argument": "形が一致しない時、または model_id が空の時",
        "runtime_error": "重みに NaN・Inf がある時"
      }
    }
    */
    SimpleLearningModel(Network network, std::string model_id, std::string weights_fingerprint = {});

    [[nodiscard]] const Network& network() const noexcept { return network_; }
    [[nodiscard]] const std::string& model_id() const noexcept { return model_id_; }
    [[nodiscard]] const std::string& weights_fingerprint() const noexcept { return weights_fingerprint_; }
    // 盤面サイズ等を含む model の識別子（#316）。名前ではなく、この値で同一性を判定する
    [[nodiscard]] const std::string& identity_fingerprint() const noexcept { return identity_fingerprint_; }

private:
    Network network_;
    std::string model_id_;
    std::string weights_fingerprint_;
    std::string identity_fingerprint_;
};

/*
{
  "責務": { "simple_learning_runtime_contract": "この実装が読む入力契約（盤面 10・301 次元・row_col の版・side_to_move）を返す（#406・#316）" },
  "戻り値": { "InputContract": "実行時の入力契約。学習時の記録と fingerprint で照合する" },
  "副作用": "なし"
}
*/
[[nodiscard]] InputContract simple_learning_runtime_contract();

/*
{
  "責務": { "model_identity_fingerprint": "model の識別子を盤面サイズ・入力契約・MoveEncoding・architecture・重みから作る（#316）" },
  "処理": [
    "盤面の一辺・入力契約の fingerprint・MoveEncoding の版・architecture id・重みの fingerprint を固定の順の行にする",
    "行を連結して sha256 を求める（名前やパスは含めない）"
  ],
  "引数": {
    "board_size": "盤面の一辺",
    "input_contract_fingerprint": "入力契約の fingerprint",
    "move_encoding": "MoveEncoding の版",
    "architecture_id": "architecture id",
    "weights_fingerprint": "重みの fingerprint（sha256:<64桁>）"
  },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし",
  "補足": "どれか 1 つでも違えば別の識別子になる"
}
*/
[[nodiscard]] std::string model_identity_fingerprint(
    std::size_t board_size,
    const std::string& input_contract_fingerprint,
    std::string_view move_encoding,
    std::string_view architecture_id,
    const std::string& weights_fingerprint);

/*
{
  "責務": { "weights_fingerprint_of": "重みを canonical tensor order の little-endian f32 として sha256 にする（#315）" },
  "引数": { "network": "重み（形は検査済みであること）" },
  "戻り値": { "string": "sha256:<64桁>" },
  "エラー": { "invalid_argument": "形が一致しない時" }
}
*/
[[nodiscard]] std::string weights_fingerprint_of(const Network& network);

/*
{
  "責務": { "load_package_model": "package の model.json（seed から作る固定の重み）を読み、fingerprint の一致を確かめて重みを作る（#315）" },
  "処理": [
    "形式（kadoka.simple_learning.package_model.v1）を確かめる",
    "盤面サイズ（board_size）が 10 であることを確かめる。10 以外は unsupported_board で拒否する（#316）",
    "architecture id と入力契約の fingerprint（input_contract_fingerprint）が実行時の契約と一致することを確かめる",
    "init_seed から initialize_network で重みを作り、その fingerprint（weights_fingerprint）が宣言と一致するかを確かめる",
    "盤面サイズ・契約・architecture・重みから作る identity_fingerprint が宣言と一致するかを確かめる（#316）",
    "どこかで一致しなければ拒否する（名前やパスではなく fingerprint で判定する）"
  ],
  "引数": { "path": "model.json のパス" },
  "戻り値": { "SimpleLearningModel": "検査を通った固定の重み" },
  "副作用": "ファイルを読むだけ",
  "エラー": {
    "runtime_error": "ファイルを読めない・書式が違う・architecture が違う・fingerprint が一致しない時。メッセージは simple_learning.<code> で始まる"
  }
}
*/
[[nodiscard]] SimpleLearningModel load_package_model(const std::string& path);

/*
{
  "責務": { "model_from_artifact": "load_artifact で検査を通った artifact から、推論用のモデルを作る（#315）" },
  "引数": { "artifact": "load_artifact の結果" },
  "戻り値": { "SimpleLearningModel": "artifact の重みと model_id。fingerprint は artifact の weights_sha256" },
  "エラー": { "invalid_argument": "形が一致しない時", "runtime_error": "NaN・Inf がある時" }
}
*/
[[nodiscard]] SimpleLearningModel model_from_artifact(const LoadedArtifact& artifact);

}  // namespace kadoka::othello::simple_learning
