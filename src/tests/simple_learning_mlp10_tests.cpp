#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"
#include "kadoka_othello/model_data.hpp"
#include "kadoka_othello/rules.hpp"
#include "kadoka_othello/sha256.hpp"
#include "simple_learning/artifact.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/rng.hpp"
#include "simple_learning/training.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::simple_learning;

namespace {

// 一時ディレクトリを作り、終了時に消す
/*
{
  "責務": {
    "TempDir": "テスト用の一時ディレクトリを作り、終了時に消す（#313）"
  },
  "フィールド": {
    "path": "一時ディレクトリのパス"
  },
  "副作用": "生成時に同名のディレクトリを消し、破棄時にも消す"
}
*/
struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const std::string& name) {
        path = kadoka::othello::test::temp_root() / ("kadoka_simple_learning_" + name);
        std::filesystem::remove_all(path);
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(path, ignored);
    }
};

// 指定した例外が投げられることを確かめ、メッセージを返す
/*
{
  "責務": {
    "expect_throw": "関数が例外を投げることを確かめ、そのメッセージを返す（#313）"
  },
  "引数": {
    "fn": "呼び出す関数"
  },
  "戻り値": {
    "string": "例外のメッセージ"
  },
  "エラー": {
    "test requirement": "例外が投げられなかった時"
  }
}
*/
template <typename Fn>
std::string expect_throw(Fn&& fn) {
    try {
        fn();
    } catch (const std::exception& error) {
        return error.what();
    }
    KADOKA_REQUIRE(false);
    return {};
}

// 盤面の全マスの色を反転する（黒と白を入れ替える）
/*
{
  "責務": {
    "flip_colors": "盤面の全マスの色（黒と白）を入れ替えた盤面を返す（#313）"
  },
  "戻り値": {
    "Board": "色反転した盤面"
  }
}
*/
Board flip_colors(const Board& board) {
    Board flipped(board.size());
    for (std::size_t row = 0; row < board.size(); ++row) {
        for (std::size_t col = 0; col < board.size(); ++col) {
            Cell cell = board.at({row, col});
            if (cell == Cell::Black) cell = Cell::White;
            else if (cell == Cell::White) cell = Cell::Black;
            flipped.set({row, col}, cell);
        }
    }
    return flipped;
}

// 固定 seed で合成の局面を一つ作る（序盤の数手を進めた局面）
/*
{
  "責務": {
    "sample_board": "固定 seed のランダムな合法手で数手進めた局面を作る（#313）"
  },
  "引数": {
    "seed": "乱数の seed",
    "plies": "進める手数",
    "side_out": "局面の手番側を返す"
  },
  "戻り値": {
    "Board": "局面"
  }
}
*/
Board sample_board(std::uint64_t seed, std::size_t plies, Player& side_out) {
    Board board(kBoardSize10);
    board.reset();
    Player side = Player::Black;
    SplitMix64 rng{seed};
    for (std::size_t ply = 0; ply < plies; ++ply) {
        const std::vector<Position> moves = rules::legal_moves(board, side);
        if (moves.empty()) {
            side = opponent(side);
            continue;
        }
        rules::apply_move(board, moves[rng.next_index(moves.size())], side);
        side = opponent(side);
    }
    side_out = side;
    return board;
}

// 2 つの重みが全要素でビット一致するかを返す
/*
{
  "責務": {
    "bitwise_equal": "2 つの重みが全要素でビット一致するかを返す（#313）"
  },
  "戻り値": {
    "bool": "一致すれば true"
  }
}
*/
bool bitwise_equal(const Network& a, const Network& b) {
    const std::vector<float> fa = flatten_network(a);
    const std::vector<float> fb = flatten_network(b);
    return fa.size() == fb.size() &&
           std::memcmp(fa.data(), fb.data(), fa.size() * sizeof(float)) == 0;
}

// テキスト中の from を全て to に置き換える（改ざんのテスト用）
/*
{
  "責務": {
    "replace_all": "文字列中の from を全て to に置き換える（改ざんのテスト用）（#313）"
  },
  "戻り値": {
    "string": "置き換えた文字列"
  }
}
*/
std::string replace_all(std::string text, const std::string& from, const std::string& to) {
    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
    return text;
}

/*
{
  "責務": {
    "read_bytes": "ファイルの内容をバイト列として読む（テスト用）（#313）"
  }
}
*/
std::string read_bytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/*
{
  "責務": {
    "write_bytes": "バイト列をファイルへ書く（テスト用）（#313）"
  },
  "副作用": "ファイルを上書きする"
}
*/
void write_bytes(const std::filesystem::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

// manifest.json を現在のファイルから作り直す（改ざん後も sha256 の検査を通すため）
/*
{
  "責務": {
    "refresh_manifest": "manifest.json を現在のファイルから作り直す（改ざん後も sha256 の検査を通すため）（#313）"
  },
  "副作用": "manifest.json を書き換える"
}
*/
void refresh_manifest(const std::filesystem::path& dir) {
    const std::vector<std::string> names = {
        "model.json", "metadata.json", "input_contract.json", "network.json", "weights.f32"};
    std::string files;
    for (const std::string& name : names) {
        const std::string bytes = read_bytes(dir / name);
        if (!files.empty()) files += ",\n";
        files += "{\"path\":\"" + name + "\",\"bytes\":" + std::to_string(bytes.size()) +
                 ",\"sha256\":\"sha256:" + sha256_hex(bytes) + "\"}";
    }
    write_bytes(dir / "manifest.json",
                "{\"format\":\"kadoka.simple_learning.manifest.v1\","
                "\"engine\":\"kadoka.simple_learning.v1\",\"files\":[" + files + "]}");
}

// 指定ファイル中の文字列を置き換えてから manifest を作り直す
/*
{
  "責務": {
    "tamper_text": "指定したファイル中の文字列を置き換え、manifest を作り直す（改ざんのテスト用）（#313）"
  },
  "エラー": {
    "test requirement": "置き換え対象が無い時"
  }
}
*/
void tamper_text(const std::filesystem::path& dir, const std::string& name,
                 const std::string& from, const std::string& to) {
    const std::string text = read_bytes(dir / name);
    const std::string replaced = replace_all(text, from, to);
    KADOKA_REQUIRE(replaced != text);
    write_bytes(dir / name, replaced);
    refresh_manifest(dir);
}

// 固定の基本の artifact を作る（以降の改ざんの元にする）
/*
{
  "責務": {
    "sample_metadata": "テスト用の基本の metadata を返す（#313）"
  },
  "戻り値": {
    "ArtifactMetadata": "固定の値を持つ metadata"
  }
}
*/
ArtifactMetadata sample_metadata() {
    ArtifactMetadata metadata;
    metadata.model_id = "test-mlp10-v1";
    metadata.init_seed = 20260101;
    metadata.training_seed = 7;
    metadata.training_examples = 3;
    metadata.training_updates = 9;
    return metadata;
}

/*
{
  "責務": {
    "test_architecture_constants": "固定 architecture の定数と要素数・識別名の一致を確かめる"
  }
}
*/
void test_architecture_constants() {
    // 固定 shape の要素数の合計がパラメータ数と一致する（static_assert と二重に確かめる）
    const std::size_t total = kInputSize * kHidden1Size + kHidden1Size +
                              kHidden1Size * kHidden2Size + kHidden2Size +
                              kHidden2Size * kPolicySize + kPolicySize +
                              kHidden2Size + 1;
    KADOKA_REQUIRE(total == kParameterCount);
    KADOKA_REQUIRE(kInputSize == 301);
    KADOKA_REQUIRE(kPolicySize == 101);
    KADOKA_REQUIRE(kPassIndex == 100);
    // runtime 側に写した識別名（MoveEncoding・入力契約）が Creator 側の定義と一致する
    KADOKA_REQUIRE(kSimpleLearningMoveEncodingV1 == kMoveEncodingRowColV1);
    KADOKA_REQUIRE(kSimpleLearningInputContractV1 == kInputContractCoreStateV1);

    const Network network = initialize_network(1);
    validate_network_shapes(network);
    KADOKA_REQUIRE(flatten_network(network).size() == kParameterCount);
    // unflatten は flatten の逆
    KADOKA_REQUIRE(bitwise_equal(unflatten_network(flatten_network(network)), network));
}

/*
{
  "責務": {
    "test_seeded_initialization_is_reproducible": "固定 seed の初期化が再現し、Xavier の範囲に入ることを確かめる"
  }
}
*/
void test_seeded_initialization_is_reproducible() {
    const Network a = initialize_network(42);
    const Network b = initialize_network(42);
    const Network c = initialize_network(43);
    KADOKA_REQUIRE(bitwise_equal(a, b));
    KADOKA_REQUIRE(!bitwise_equal(a, c));
    KADOKA_REQUIRE(network_is_finite(a));

    // Xavier の範囲に入り、偏りは 0
    const double limit = std::sqrt(6.0 / static_cast<double>(kInputSize + kHidden1Size));
    for (float w : a.dense1_weight) {
        KADOKA_REQUIRE(std::fabs(static_cast<double>(w)) <= limit);
    }
    for (float bias : a.dense1_bias) {
        KADOKA_REQUIRE(bias == 0.0f);
    }
}

/*
{
  "責務": {
    "test_encoding_counts_and_phase": "初期局面の符号化（石数・合法手・段階）と盤面サイズの拒否を確かめる"
  }
}
*/
void test_encoding_counts_and_phase() {
    Board board(kBoardSize10);
    board.reset();
    const EncodedPosition encoded = encode_position(board, Player::Black);

    // 初期局面: 自石 2・相手石 2・空 96。段階は 96 / 100
    float own = 0.0f;
    float opp = 0.0f;
    float legal_squares = 0.0f;
    for (std::size_t i = 0; i < kSquareCount; ++i) {
        own += encoded.input[kOwnOffset + i];
        opp += encoded.input[kOpponentOffset + i];
        legal_squares += encoded.input[kLegalOffset + i];
    }
    KADOKA_REQUIRE(own == 2.0f);
    KADOKA_REQUIRE(opp == 2.0f);
    KADOKA_REQUIRE(legal_squares == static_cast<float>(rules::legal_moves(board, Player::Black).size()));
    KADOKA_REQUIRE(std::fabs(encoded.input[kPhaseOffset] - 0.96f) < 1e-6f);

    // 合法な手だけが選べる（pass は手が有る時は選べない）
    std::size_t selectable = 0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (encoded.legal[i]) ++selectable;
    }
    KADOKA_REQUIRE(selectable == rules::legal_moves(board, Player::Black).size());
    KADOKA_REQUIRE(!encoded.legal[kPassIndex]);

    // 盤面の一辺が 10 でなければ拒否する
    Board eight(8);
    eight.reset();
    const std::string message = expect_throw([&] { return encode_position(eight, Player::Black); });
    KADOKA_REQUIRE(!message.empty());
}

/*
{
  "責務": {
    "test_pass_is_the_only_choice_when_no_move": "合法手が無い局面では pass だけが選べることを確かめる"
  }
}
*/
void test_pass_is_the_only_choice_when_no_move() {
    // 全て黒で埋まった盤面: 両側とも合法手が無く、pass だけが選べる
    Board full(kBoardSize10);
    for (std::size_t row = 0; row < kBoardSize10; ++row) {
        for (std::size_t col = 0; col < kBoardSize10; ++col) {
            full.set({row, col}, Cell::Black);
        }
    }
    const EncodedPosition encoded = encode_position(full, Player::Black);
    KADOKA_REQUIRE(encoded.legal[kPassIndex]);
    for (std::size_t i = 0; i < kSquareCount; ++i) {
        KADOKA_REQUIRE(!encoded.legal[i]);
    }
    KADOKA_REQUIRE(encoded.input[kPhaseOffset] == 0.0f);
}

/*
{
  "責務": {
    "test_encoding_symmetry_under_color_and_turn_flip": "色反転と手番反転をした局面の符号化が一致することを確かめる（対称性）"
  }
}
*/
void test_encoding_symmetry_under_color_and_turn_flip() {
    // 色反転と手番反転をした同じ局面は、同じ入力と同じ合法性マスクになる
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        Player side = Player::Black;
        const Board board = sample_board(seed, 6 + seed, side);
        const EncodedPosition original = encode_position(board, side);
        const EncodedPosition flipped = encode_position(flip_colors(board), opponent(side));
        KADOKA_REQUIRE(std::memcmp(original.input.data(), flipped.input.data(),
                                   kInputSize * sizeof(float)) == 0);
        KADOKA_REQUIRE(original.legal == flipped.legal);
    }
}

/*
{
  "責務": {
    "test_forward_is_deterministic_and_bounded": "推論の決定性・value の範囲・合法手の選択を確かめる"
  }
}
*/
void test_forward_is_deterministic_and_bounded() {
    const Network network = initialize_network(5);
    Player side = Player::White;
    const Board board = sample_board(9, 10, side);
    const EncodedPosition encoded = encode_position(board, side);

    const ForwardOutput first = forward(network, encoded.input);
    const ForwardOutput second = forward(network, encoded.input);
    KADOKA_REQUIRE(std::memcmp(first.logits.data(), second.logits.data(),
                               kPolicySize * sizeof(float)) == 0);
    KADOKA_REQUIRE(first.value == second.value);
    KADOKA_REQUIRE(first.value >= -1.0f && first.value <= 1.0f);
    for (float logit : first.logits) {
        KADOKA_REQUIRE(std::isfinite(logit));
    }

    // 選択は合法な添字の中の最大 logit で、同点なら小さい添字
    const std::size_t chosen = select_legal_index(first, encoded.legal);
    KADOKA_REQUIRE(encoded.legal[chosen]);
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (encoded.legal[i]) {
            KADOKA_REQUIRE(first.logits[chosen] >= first.logits[i]);
        }
    }
    LegalMask none{};
    expect_throw([&] { return select_legal_index(first, none); });
    KADOKA_REQUIRE(index_to_square(0).row == 0 && index_to_square(0).col == 0);
    KADOKA_REQUIRE(index_to_square(99).row == 9 && index_to_square(99).col == 9);
    expect_throw([&] { return index_to_square(100); });
}

/*
{
  "責務": {
    "test_save_load_round_trip_is_bitwise": "save/load の往復がビット一致し、既存の artifact を上書きしないことを確かめる"
  }
}
*/
void test_save_load_round_trip_is_bitwise() {
    TempDir dir("round_trip");
    const Network network = initialize_network(11);
    const ArtifactMetadata metadata = sample_metadata();
    save_artifact(dir.path.string(), network, metadata);

    const LoadedArtifact loaded = load_artifact(dir.path.string());
    KADOKA_REQUIRE(bitwise_equal(loaded.network, network));
    KADOKA_REQUIRE(loaded.metadata.model_id == metadata.model_id);
    KADOKA_REQUIRE(loaded.metadata.init_seed == metadata.init_seed);
    KADOKA_REQUIRE(loaded.metadata.training_seed == metadata.training_seed);
    KADOKA_REQUIRE(loaded.metadata.training_examples == metadata.training_examples);
    KADOKA_REQUIRE(loaded.metadata.training_updates == metadata.training_updates);
    KADOKA_REQUIRE(loaded.weights_sha256.rfind("sha256:", 0) == 0);

    // 推論の結果も保存前後で一致する
    Player side = Player::Black;
    const Board board = sample_board(3, 8, side);
    const EncodedPosition encoded = encode_position(board, side);
    const ForwardOutput before = forward(network, encoded.input);
    const ForwardOutput after = forward(loaded.network, encoded.input);
    KADOKA_REQUIRE(std::memcmp(before.logits.data(), after.logits.data(),
                               kPolicySize * sizeof(float)) == 0);
    KADOKA_REQUIRE(before.value == after.value);

    // 既存の artifact は上書きしない
    expect_throw([&] { save_artifact(dir.path.string(), network, metadata); });
}

/*
{
  "責務": {
    "test_artifact_size_is_under_one_mib": "artifact の合計サイズが 1 MiB 未満であることを確かめる"
  }
}
*/
void test_artifact_size_is_under_one_mib() {
    TempDir dir("size");
    save_artifact(dir.path.string(), initialize_network(12), sample_metadata());
    std::uintmax_t total = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir.path)) {
        total += std::filesystem::file_size(entry.path());
    }
    KADOKA_REQUIRE(total < kArtifactSizeLimitBytes);
    // weights.f32 は要素数 × 4 バイト
    KADOKA_REQUIRE(std::filesystem::file_size(dir.path / "weights.f32") == kParameterCount * 4);
}

/*
{
  "責務": {
    "test_save_rejects_invalid_inputs": "保存が NaN の重みと空の model_id を拒否することを確かめる"
  }
}
*/
void test_save_rejects_invalid_inputs() {
    TempDir dir("save_reject");
    Network network = initialize_network(13);
    network.dense2_weight[3] = std::nanf("");
    expect_throw([&] { save_artifact(dir.path.string(), network, sample_metadata()); });
    ArtifactMetadata empty_id = sample_metadata();
    empty_id.model_id.clear();
    expect_throw([&] { save_artifact(dir.path.string(), initialize_network(13), empty_id); });
}

/*
{
  "責務": {
    "test_rejects_incompatible_contracts": "盤面サイズ・MoveEncoding・入力契約・tensor の形・model_id の不一致を load が拒否することを確かめる"
  }
}
*/
void test_rejects_incompatible_contracts() {
    // 盤面サイズ・MoveEncoding の版・入力契約の名前・tensor の形を、load 時に拒否する
    {
        TempDir dir("reject_board");
        save_artifact(dir.path.string(), initialize_network(14), sample_metadata());
        tamper_text(dir.path, "input_contract.json", "\"board_size\": 10", "\"board_size\": 8");
        const std::string message = expect_throw([&] { return load_artifact(dir.path.string()); });
        KADOKA_REQUIRE(message.find("盤面の一辺") != std::string::npos);
    }
    {
        TempDir dir("reject_move");
        save_artifact(dir.path.string(), initialize_network(14), sample_metadata());
        tamper_text(dir.path, "network.json", "kadoka.move.row_col.v1", "kadoka.move.row_col.v0");
        expect_throw([&] { return load_artifact(dir.path.string()); });
    }
    {
        TempDir dir("reject_contract");
        save_artifact(dir.path.string(), initialize_network(14), sample_metadata());
        tamper_text(dir.path, "input_contract.json", "kadoka.core_state.v1", "kadoka.core_state.v9");
        expect_throw([&] { return load_artifact(dir.path.string()); });
    }
    {
        TempDir dir("reject_shape");
        save_artifact(dir.path.string(), initialize_network(14), sample_metadata());
        tamper_text(dir.path, "network.json", "[128,301]", "[128,300]");
        expect_throw([&] { return load_artifact(dir.path.string()); });
    }
    {
        TempDir dir("reject_model_id");
        save_artifact(dir.path.string(), initialize_network(14), sample_metadata());
        tamper_text(dir.path, "metadata.json", "test-mlp10-v1", "other-model");
        expect_throw([&] { return load_artifact(dir.path.string()); });
    }
}

/*
{
  "責務": {
    "test_rejects_truncated_extra_and_non_finite_weights": "切り詰め・余分なバイト・NaN・欠落を load が拒否することを確かめる"
  }
}
*/
void test_rejects_truncated_extra_and_non_finite_weights() {
    {
        // 切り詰め（sha256 の検査より前に、サイズの検査で拒否される）
        TempDir dir("reject_truncated");
        save_artifact(dir.path.string(), initialize_network(15), sample_metadata());
        const std::string bytes = read_bytes(dir.path / "weights.f32");
        write_bytes(dir.path / "weights.f32", bytes.substr(0, bytes.size() - 4));
        expect_throw([&] { return load_artifact(dir.path.string()); });
    }
    {
        // 余分なバイト
        TempDir dir("reject_extra");
        save_artifact(dir.path.string(), initialize_network(15), sample_metadata());
        const std::string bytes = read_bytes(dir.path / "weights.f32");
        write_bytes(dir.path / "weights.f32", bytes + std::string(4, '\0'));
        expect_throw([&] { return load_artifact(dir.path.string()); });
    }
    {
        // NaN を書き込み、manifest と network.json の sha256 も作り直す（NaN の検査そのものを通す）
        TempDir dir("reject_nan");
        const Network network = initialize_network(15);
        save_artifact(dir.path.string(), network, sample_metadata());
        const std::string old_sha = "sha256:" + sha256_hex(read_bytes(dir.path / "weights.f32"));

        std::string bytes = read_bytes(dir.path / "weights.f32");
        // 先頭の要素を NaN のビットパターン（0x7FC00000）にする（little-endian）
        const unsigned char nan_bits[4] = {0x00, 0x00, 0xC0, 0x7F};
        std::memcpy(&bytes[0], nan_bits, 4);
        write_bytes(dir.path / "weights.f32", bytes);
        const std::string new_sha = "sha256:" + sha256_hex(bytes);
        tamper_text(dir.path, "network.json", old_sha, new_sha);
        const std::string message = expect_throw([&] { return load_artifact(dir.path.string()); });
        KADOKA_REQUIRE(message.find("NaN") != std::string::npos);
    }
    {
        // 重みのファイルを消すと拒否する
        TempDir dir("reject_missing");
        save_artifact(dir.path.string(), initialize_network(15), sample_metadata());
        std::filesystem::remove(dir.path / "weights.f32");
        expect_throw([&] { return load_artifact(dir.path.string()); });
    }
}

// 1 例の損失（policy の交差エントロピー + value の二乗誤差）を double で求める（勾配の検査用）
/*
{
  "責務": {
    "example_loss": "1 例の損失（policy 交差エントロピー + 重み付き value 二乗誤差）を double で求める（勾配の検査用）（#313）"
  },
  "戻り値": {
    "double": "損失"
  }
}
*/
double example_loss(const Network& network, const TrainingExample& example, double value_weight) {
    const ForwardOutput output = forward(network, example.input);
    double max_logit = -1e300;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (example.legal[i] && output.logits[i] > max_logit) max_logit = output.logits[i];
    }
    double partition = 0.0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (example.legal[i]) partition += std::exp(static_cast<double>(output.logits[i]) - max_logit);
    }
    double loss = 0.0;
    for (std::size_t i = 0; i < kPolicySize; ++i) {
        if (example.legal[i] && example.policy_target[i] > 0.0f) {
            const double log_p = (static_cast<double>(output.logits[i]) - max_logit) - std::log(partition);
            loss -= static_cast<double>(example.policy_target[i]) * log_p;
        }
    }
    const double diff = static_cast<double>(output.value) - static_cast<double>(example.value_target);
    return loss + value_weight * diff * diff;
}

/*
{
  "責務": {
    "test_backprop_matches_numerical_gradient": "逆伝播の解析的勾配が有限差分の勾配と一致することを確かめる"
  }
}
*/
void test_backprop_matches_numerical_gradient() {
    // 1 回の SGD 更新の変化量 = -lr × 勾配 なので、有限差分の勾配と比べて逆伝播を確かめる
    Player side = Player::Black;
    const Board board = sample_board(21, 7, side);
    const std::vector<Position> moves = rules::legal_moves(board, side);
    KADOKA_REQUIRE(!moves.empty());
    const std::size_t best = moves.front().row * kBoardSize10 + moves.front().col;
    const TrainingExample example = make_training_example(board, side, {best, moves.back().row * kBoardSize10 + moves.back().col}, -0.5);

    const double value_weight = 0.7;
    const float learning_rate = 1e-2f;
    const Network start = initialize_network(22);

    Network stepped = start;
    TrainOptions options;
    options.learning_rate = learning_rate;
    options.epochs = 1;
    options.value_loss_weight = static_cast<float>(value_weight);
    static_cast<void>(train(stepped, {example}, options));

    // 重みの各テンソルから数個ずつ選び、解析的勾配と有限差分の勾配を比べる
    struct Probe {
        const char* name;
        std::vector<float> Network::*tensor;
        std::size_t index;
    };
    // ReLU が活性なユニットを選ぶ（不活性だと勾配が 0 になり検査が空振りする）
    const ForwardCache cache = forward_cached(start, example.input);
    std::size_t k = 0;
    while (k + 1 < kHidden1Size && cache.hidden1[k] <= 0.0f) ++k;
    std::size_t j = 0;
    while (j + 1 < kHidden2Size && cache.hidden2[j] <= 0.0f) ++j;
    const Probe probes[] = {
        // 中央のマス（44）は序盤から常に石があるので、入力が 1 になる
        {"dense1.weight", &Network::dense1_weight, k * kInputSize + 44},
        {"dense1.bias", &Network::dense1_bias, k},
        {"dense2.weight", &Network::dense2_weight, j * kHidden1Size + k},
        {"dense2.bias", &Network::dense2_bias, j},
        // 教師が選んだ手の行は必ず勾配を持つ
        {"policy.weight", &Network::policy_weight, best * kHidden2Size + j},
        {"policy.bias", &Network::policy_bias, best},
        {"value.weight", &Network::value_weight, j},
        {"value.bias", &Network::value_bias, 0},
    };
    const double eps = 1e-3;
    std::size_t nonzero = 0;
    for (const Probe& probe : probes) {
        const float before = (start.*probe.tensor)[probe.index];
        const float after = (stepped.*probe.tensor)[probe.index];
        const double analytic = (static_cast<double>(before) - static_cast<double>(after)) / learning_rate;

        Network plus = start;
        Network minus = start;
        (plus.*probe.tensor)[probe.index] = before + static_cast<float>(eps);
        (minus.*probe.tensor)[probe.index] = before - static_cast<float>(eps);
        const double numeric = (example_loss(plus, example, value_weight) -
                                example_loss(minus, example, value_weight)) /
                               (2.0 * eps);
        if (std::fabs(analytic) > 1e-6) ++nonzero;
        // 浮動小数の誤差と ReLU の折れ目を許す
        if (std::fabs(analytic - numeric) > 2e-3 + 2e-2 * std::fabs(numeric)) {
            std::cerr << "gradient mismatch: " << probe.name << " analytic=" << analytic
                      << " numeric=" << numeric << '\n';
            KADOKA_REQUIRE(false);
        }
    }
    // 検査が空振りでないよう、非零の勾配を持つ probe が十分あることを確かめる
    KADOKA_REQUIRE(nonzero >= 6);
}

/*
{
  "責務": {
    "test_training_is_deterministic_and_reduces_loss": "学習の決定性・損失の減少・不正な設定の拒否を確かめる"
  }
}
*/
void test_training_is_deterministic_and_reduces_loss() {
    const std::vector<TrainingExample> examples = make_synthetic_examples(31, 3);
    KADOKA_REQUIRE(!examples.empty());
    // 同じ seed で合成データは同じ
    const std::vector<TrainingExample> again = make_synthetic_examples(31, 3);
    KADOKA_REQUIRE(again.size() == examples.size());
    KADOKA_REQUIRE(std::memcmp(again.front().input.data(), examples.front().input.data(),
                               kInputSize * sizeof(float)) == 0);

    TrainOptions options;
    options.learning_rate = 0.02f;
    options.epochs = 4;
    options.shuffle_seed = 5;

    Network a = initialize_network(33);
    Network b = initialize_network(33);
    const TrainReport report_a = train(a, examples, options);
    const TrainReport report_b = train(b, examples, options);
    KADOKA_REQUIRE(bitwise_equal(a, b));
    KADOKA_REQUIRE(report_a.updates == examples.size() * options.epochs);
    KADOKA_REQUIRE(report_a.epoch_loss.size() == options.epochs);
    for (double loss : report_a.epoch_loss) {
        KADOKA_REQUIRE(std::isfinite(loss));
    }
    KADOKA_REQUIRE(network_is_finite(a));
    // 小さい合成データでも、損失は初回より最後の epoch で小さくなる
    KADOKA_REQUIRE(report_a.epoch_loss.back() < report_a.epoch_loss.front());

    // 学習の入力の検査: 不正な設定・不正な例は拒否する
    TrainOptions bad = options;
    bad.learning_rate = 0.0f;
    expect_throw([&] { return train(a, examples, bad); });
    expect_throw([&] { return train(a, {}, options); });
    TrainingExample broken = examples.front();
    broken.value_target = 2.0f;
    expect_throw([&] { return train(a, {broken}, options); });
}

/*
{
  "責務": {
    "test_make_training_example_rejects_bad_targets": "学習の目標の検査（不正な添字・重複・空・範囲外）と同値最善手の一様配分を確かめる"
  }
}
*/
void test_make_training_example_rejects_bad_targets() {
    Board board(kBoardSize10);
    board.reset();
    const std::vector<Position> moves = rules::legal_moves(board, Player::Black);
    const std::size_t first = moves.front().row * kBoardSize10 + moves.front().col;
    // 合法でない添字・重複・空・範囲外の value は拒否する
    expect_throw([&] { return make_training_example(board, Player::Black, {kPassIndex}, 0.0); });
    expect_throw([&] { return make_training_example(board, Player::Black, {first, first}, 0.0); });
    expect_throw([&] { return make_training_example(board, Player::Black, {}, 0.0); });
    expect_throw([&] { return make_training_example(board, Player::Black, {first}, 1.5); });
    // 同値の最善手は一様に質量を配る
    KADOKA_REQUIRE(moves.size() >= 2);
    const std::size_t second = moves[1].row * kBoardSize10 + moves[1].col;
    const TrainingExample example = make_training_example(board, Player::Black, {first, second}, 0.0);
    KADOKA_REQUIRE(example.legal[first] && example.legal[second]);
    KADOKA_REQUIRE(std::fabs(example.policy_target[first] - 0.5f) < 1e-6f);
    KADOKA_REQUIRE(std::fabs(example.policy_target[second] - 0.5f) < 1e-6f);
}

}  // namespace

/*
{
  "責務": {
    "test_input_contract_fingerprint_is_checked_on_load": "入力契約の fingerprint が書かれ、内容と食い違う契約は manifest を作り直しても読み込みで拒否することを確かめる（#406）"
  }
}
*/
void test_input_contract_fingerprint_is_checked_on_load() {
    TempDir dir("contract_fingerprint");
    save_artifact(dir.path.string(), initialize_network(21), sample_metadata());
    const std::filesystem::path contract_path = dir.path / "input_contract.json";

    // 書かれた fingerprint は、読み直した契約から計算した値と一致する
    std::string text = read_bytes(contract_path);
    KADOKA_REQUIRE(text.find("\"contract_fingerprint\": \"fnv1a64:") != std::string::npos);
    KADOKA_REQUIRE(load_artifact(dir.path.string()).metadata.model_id == sample_metadata().model_id);

    // 盤面の一辺を変え、manifest を作り直しても、契約の照合で拒否する
    std::string changed = text;
    const std::string board_field = "\"board_size\": 10";
    changed.replace(changed.find(board_field), board_field.size(), "\"board_size\": 8");
    write_bytes(contract_path, changed);
    refresh_manifest(dir.path);
    expect_throw([&] { return load_artifact(dir.path.string()).metadata.model_id; });

    // fingerprint だけを書き換えた場合も、内容との食い違いとして拒否する
    write_bytes(contract_path, text);
    refresh_manifest(dir.path);
    std::string forged = text;
    const std::string marker = "\"contract_fingerprint\": \"fnv1a64:";
    const std::size_t at = forged.find(marker) + marker.size();
    forged[at] = forged[at] == '0' ? '1' : '0';
    write_bytes(contract_path, forged);
    refresh_manifest(dir.path);
    expect_throw([&] { return load_artifact(dir.path.string()).metadata.model_id; });
}

/*
{
  "責務": {
    "test_color_inversion_regression": "色を入れ替えた盤面を、手番も入れ替えて読むと同じ入力と合法性マスクになることを確かめる（#406）"
  }
}
*/
void test_color_inversion_regression() {
    for (std::uint64_t seed = 1; seed <= 5; ++seed) {
        Player side = Player::Black;
        const Board board = sample_board(seed, 10 + seed, side);
        Board inverted(kBoardSize10);
        for (std::size_t row = 0; row < kBoardSize10; ++row) {
            for (std::size_t col = 0; col < kBoardSize10; ++col) {
                const Position at{row, col};
                Cell cell = board.at(at);
                if (cell == Cell::Black) cell = Cell::White;
                else if (cell == Cell::White) cell = Cell::Black;
                inverted.set(at, cell);
            }
        }
        const EncodedPosition original = encode_position(board, side);
        const EncodedPosition swapped = encode_position(inverted, opponent(side));
        KADOKA_REQUIRE(original.input == swapped.input);
        KADOKA_REQUIRE(original.legal == swapped.legal);
    }
}

/*
{
  "責務": {
    "test_golden_feature_fixture": "初期局面の符号化結果の fingerprint が固定値と一致することを確かめ、入力の並び・値の変化を検出する（#406）"
  }
}
*/
constexpr const char* kGoldenInitialFeatureFingerprint = "fnv1a64:b0850a0758cf89ee";

void test_golden_feature_fixture() {
    Board board(kBoardSize10);
    board.reset();
    const EncodedPosition encoded = encode_position(board, Player::Black);
    std::string bytes;
    bytes.reserve(encoded.input.size() * sizeof(float));
    for (const float value : encoded.input) {
        char raw[sizeof(float)];
        std::memcpy(raw, &value, sizeof(float));
        bytes.append(raw, sizeof(float));
    }
    // 固定値: 初期局面・黒番の入力（float の列）の fingerprint。入力契約の版を変えたら、この値も変わる
    KADOKA_REQUIRE(fingerprint_bytes(bytes) == std::string(kGoldenInitialFeatureFingerprint));
}

/*
{
  "責務": {
    "test_corner_and_edge_squares_map_to_expected_indices": "100 マスの角と辺の代表マスが、自石・相手石の入力の正しい添字（row × 10 + col）に入ることを確かめる（#156）"
  }
}
*/
void test_corner_and_edge_squares_map_to_expected_indices() {
    constexpr std::size_t kLast = kBoardSize10 - 1;
    // 角 4 つと辺の代表 4 つ、それぞれの行優先の添字
    const Position squares[8] = {{0, 0}, {0, kLast}, {kLast, 0}, {kLast, kLast},
                                 {0, 5}, {5, 0}, {kLast, 4}, {4, kLast}};
    const std::size_t indices[8] = {0, 9, 90, 99, 5, 50, 94, 49};

    // 空の 10x10 盤（Board の構築は初期配置を置くので、全マスを空にしてから使う）
    const auto empty_board = []() {
        Board board(kBoardSize10);
        for (std::size_t r = 0; r < kBoardSize10; ++r) {
            for (std::size_t c = 0; c < kBoardSize10; ++c) board.set(Position{r, c}, Cell::Empty);
        }
        return board;
    };

    for (std::size_t i = 0; i < 8; ++i) {
        // 黒番から見て、その 1 マスだけに自石を置いた局面
        Board own_board = empty_board();
        own_board.set(squares[i], Cell::Black);
        const EncodedPosition own = encode_position(own_board, Player::Black);
        float own_sum = 0.0f;
        float opp_sum = 0.0f;
        for (std::size_t k = 0; k < kSquareCount; ++k) {
            own_sum += own.input[kOwnOffset + k];
            opp_sum += own.input[kOpponentOffset + k];
        }
        KADOKA_REQUIRE(own_sum == 1.0f && opp_sum == 0.0f);
        KADOKA_REQUIRE(own.input[kOwnOffset + indices[i]] == 1.0f);

        // 同じ 1 マスに相手石を置けば、相手石の入力の同じ添字に入る
        Board opp_board = empty_board();
        opp_board.set(squares[i], Cell::White);
        const EncodedPosition opp = encode_position(opp_board, Player::Black);
        KADOKA_REQUIRE(opp.input[kOpponentOffset + indices[i]] == 1.0f);
    }
}

/*
{
  "責務": {
    "test_loader_is_read_only": "load_artifact が、ファイルの中身もディレクトリの内容も変えないことを確かめる（#401・runtime の読み込みは read-only）"
  }
}
*/
void test_loader_is_read_only() {
    TempDir dir("read_only");
    save_artifact(dir.path.string(), initialize_network(31), sample_metadata());

    // 読み込み前の全ファイルの内容と、ディレクトリの一覧を記録する
    const auto snapshot = [&dir]() {
        std::map<std::string, std::string> files;
        for (const auto& entry : std::filesystem::directory_iterator(dir.path)) {
            files[entry.path().filename().string()] = read_bytes(entry.path());
        }
        return files;
    };
    const std::map<std::string, std::string> before = snapshot();

    static_cast<void>(load_artifact(dir.path.string()));
    static_cast<void>(load_artifact(dir.path.string()));

    // 読み込みの後も、ファイルの一覧と内容は同じで、新しいファイルは増えていない
    KADOKA_REQUIRE(snapshot() == before);
}

int main() {
    try {
        test_architecture_constants();
        test_color_inversion_regression();
        test_corner_and_edge_squares_map_to_expected_indices();
        test_loader_is_read_only();
        test_golden_feature_fixture();
        test_input_contract_fingerprint_is_checked_on_load();
        test_seeded_initialization_is_reproducible();
        test_encoding_counts_and_phase();
        test_pass_is_the_only_choice_when_no_move();
        test_encoding_symmetry_under_color_and_turn_flip();
        test_forward_is_deterministic_and_bounded();
        test_save_load_round_trip_is_bitwise();
        test_artifact_size_is_under_one_mib();
        test_save_rejects_invalid_inputs();
        test_rejects_incompatible_contracts();
        test_rejects_truncated_extra_and_non_finite_weights();
        test_backprop_matches_numerical_gradient();
        test_training_is_deterministic_and_reduces_loss();
        test_make_training_example_rejects_bad_targets();
    } catch (const std::exception& error) {
        std::cerr << "simple learning mlp10 tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning mlp10 tests passed\n";
    return 0;
}
