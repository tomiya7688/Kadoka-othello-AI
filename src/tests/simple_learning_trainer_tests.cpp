#include <cmath>
#include <cstdint>
#include <cstring>
#include <random>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "simple_learning/artifact.hpp"
#include "simple_learning/mlp10.hpp"
#include "simple_learning/trainer.hpp"
#include "simple_learning/training.hpp"

#include "test_support.hpp"

using namespace kadoka::othello;
using namespace kadoka::othello::simple_learning;

namespace fs = std::filesystem;

namespace {

// 一時ディレクトリを作り、終了時に消す
/*
{
  "責務": { "TempDir": "テスト用の一時ディレクトリを一意な名前で作り、終了時に消す（#314）" },
  "フィールド": { "path": "ディレクトリの場所" }
}
*/
struct TempDir {
    fs::path path;
    explicit TempDir(const std::string& name) {
        // 同じ名前の一時ディレクトリを別の実行と共有しないよう、毎回一意な名前にする
        std::random_device rd;
        const unsigned long long token = (static_cast<unsigned long long>(rd()) << 32) ^ rd();
        path = kadoka::othello::test::temp_root() /
               ("kadoka_simple_learning_trainer_" + name + "_" + std::to_string(token));
        fs::remove_all(path);
    }
    ~TempDir() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
};

/*
{
  "責務": { "read_text": "テキストファイルを丸ごと読む（#314）" },
  "引数": { "path": "読むファイル" },
  "戻り値": { "string": "内容" }
}
*/
std::string read_text(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    KADOKA_REQUIRE(static_cast<bool>(in));
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return buffer.str();
}

/*
{
  "責務": { "write_text": "テキストをファイルへ丸ごと書く（#314）" },
  "引数": { "path": "書く先", "text": "内容" },
  "副作用": "ファイルを上書きする"
}
*/
void write_text(const fs::path& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    KADOKA_REQUIRE(static_cast<bool>(out));
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}

/*
{
  "責務": { "bitwise_equal_network": "二つの重みがビット単位で一致するかを調べる（#314）" },
  "引数": { "a": "重み", "b": "重み" },
  "戻り値": { "bool": "全要素のビットが一致する時 true" }
}
*/
bool bitwise_equal_network(const Network& a, const Network& b) {
    const std::vector<float> fa = flatten_network(a);
    const std::vector<float> fb = flatten_network(b);
    return fa.size() == fb.size() && std::memcmp(fa.data(), fb.data(), fa.size() * sizeof(float)) == 0;
}

/*
{
  "責務": { "bitwise_equal_losses": "損失の履歴がビット単位で一致するかを調べる（#314）" },
  "引数": { "a": "損失の履歴", "b": "損失の履歴" },
  "戻り値": { "bool": "本数とビットが一致する時 true" }
}
*/
bool bitwise_equal_losses(const std::vector<double>& a, const std::vector<double>& b) {
    return a.size() == b.size() && std::memcmp(a.data(), b.data(), a.size() * sizeof(double)) == 0;
}

/*
{
  "責務": { "base_config": "テスト用の学習 run の設定を返す（#314）" },
  "戻り値": { "TrainingRunConfig": "3 epoch・L2 あり・holdout は 3 局ごとの設定" }
}
*/
TrainingRunConfig base_config() {
    TrainingRunConfig config;
    config.model_id = "test-model";
    config.dataset_recipe = "synthetic_selfplay:seed=41:games=6:holdout_period=3";
    config.root_seed = 9;
    config.learning_rate = 0.02f;
    config.value_loss_weight = 0.25f;
    config.l2_weight_decay = 1e-4f;
    config.epochs = 3;
    config.holdout_period = 3;
    return config;
}

/*
{
  "責務": { "base_games": "テスト用の局ごとの合成の学習例を返す（#314）" },
  "戻り値": { "vector<vector<TrainingExample>>": "6 局の合成データ" }
}
*/
std::vector<std::vector<TrainingExample>> base_games() {
    return make_synthetic_games(41, 6);
}

/*
{
  "責務": { "expect_any_throw": "関数が何らかの例外を投げることを確かめる（#314）" },
  "引数": { "fn": "呼び出す関数" }
}
*/
template <typename Fn>
void expect_any_throw(Fn&& fn) {
    try {
        fn();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("例外が出るはずが出なかった");
}

/*
{
  "責務": { "flip_char_after": "ファイル内の目印の直後の 1 文字を別の 16 進数字に変える（改ざんの模擬・#314）" },
  "引数": { "path": "対象のファイル", "marker": "目印の文字列" },
  "副作用": "ファイルを書き換える"
}
*/
void flip_char_after(const fs::path& path, const std::string& marker) {
    std::string text = read_text(path);
    const std::size_t pos = text.find(marker);
    KADOKA_REQUIRE(pos != std::string::npos);
    char& c = text[pos + marker.size()];
    c = (c == '0') ? '1' : '0';
    write_text(path, text);
}

// 用途ごとの seed が同じ root seed でも独立で、同じ root seed なら再現することを確かめる
/*
{
  "責務": { "test_stream_seeds_are_separated_and_reproducible": "用途ごとの乱数 stream が独立で、再現することを確かめる（#314・#455）" }
}
*/
void test_stream_seeds_are_separated_and_reproducible() {
    const RunStreamSeeds a = derive_run_stream_seeds(7);
    const RunStreamSeeds b = derive_run_stream_seeds(7);
    KADOKA_REQUIRE(a.parameter_init == b.parameter_init);
    KADOKA_REQUIRE(a.dataset_shuffle == b.dataset_shuffle);
    KADOKA_REQUIRE(a.minibatch_sampling == b.minibatch_sampling);
    // 同じ root seed でも、用途が違えば stream は共有しない
    KADOKA_REQUIRE(a.parameter_init != a.dataset_shuffle);
    KADOKA_REQUIRE(a.dataset_shuffle != a.minibatch_sampling);
    KADOKA_REQUIRE(a.parameter_init != a.minibatch_sampling);
    // root seed が違えば、同じ用途でも値が変わる
    const RunStreamSeeds c = derive_run_stream_seeds(8);
    KADOKA_REQUIRE(c.dataset_shuffle != a.dataset_shuffle);
    KADOKA_REQUIRE(c.parameter_init != a.parameter_init);
}

// 局単位の分け方: 同じ局の例は必ず片方だけに入り、周期の規則どおりに分かれる
/*
{
  "責務": { "test_split_by_game_keeps_games_whole_and_disjoint": "局単位の holdout 分離で、同じ局が混ざらないことを確かめる（#314）" }
}
*/
void test_split_by_game_keeps_games_whole_and_disjoint() {
    // 局 g の例は g+2 個。入力の先頭に局の番号を書き、どの局の例かを後で識別する
    std::vector<std::vector<TrainingExample>> games(7);
    for (std::size_t g = 0; g < games.size(); ++g) {
        for (std::size_t k = 0; k < g + 2; ++k) {
            TrainingExample example;
            example.input[0] = static_cast<float>(g);
            games[g].push_back(example);
        }
    }
    // 周期 3 なら局 2 と 5 が holdout（4 + 7 = 11 個）、残りの 24 個が train
    const HoldoutSplit split = split_by_game(games, 3);
    KADOKA_REQUIRE(split.holdout.size() == 11);
    KADOKA_REQUIRE(split.train.size() == 24);
    for (const TrainingExample& example : split.holdout) {
        const auto game = static_cast<std::size_t>(example.input[0]);
        KADOKA_REQUIRE(game == 2 || game == 5);
    }
    for (const TrainingExample& example : split.train) {
        const auto game = static_cast<std::size_t>(example.input[0]);
        KADOKA_REQUIRE(game != 2 && game != 5);
    }
    expect_any_throw([&] { return split_by_game(games, 1); });
}

// run の fingerprint は、同一性に関わる項目で変わり、epoch 数では変わらないことを確かめる
/*
{
  "責務": { "test_run_fingerprint_follows_identity": "run の fingerprint が、同一性の項目で変わり、epoch 数では変わらないことを確かめる（#314）" }
}
*/
void test_run_fingerprint_follows_identity() {
    const HoldoutSplit split = split_by_game(base_games(), 3);
    const std::string dataset = compute_dataset_fingerprint(split.train, split.holdout);
    const TrainingRunConfig config = base_config();
    const std::string fp = compute_run_fingerprint(config, dataset);
    KADOKA_REQUIRE(fp.rfind("sha256:", 0) == 0 && fp.size() == 7 + 64);
    KADOKA_REQUIRE(fp == compute_run_fingerprint(config, dataset));

    // epoch 数は fingerprint に入らない（延長して再開できるように）
    TrainingRunConfig changed = config;
    changed.epochs = 9;
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) == fp);

    // それ以外の同一性の項目は、変えると fingerprint が変わる
    changed = config;
    changed.learning_rate = 0.03f;
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) != fp);
    changed = config;
    changed.root_seed = 10;
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) != fp);
    changed = config;
    changed.dataset_recipe = "other-recipe";
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) != fp);
    changed = config;
    changed.l2_weight_decay = 0.0f;
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) != fp);
    changed = config;
    changed.value_loss_weight = 0.5f;
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) != fp);
    changed = config;
    changed.holdout_period = 2;
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) != fp);
    changed = config;
    changed.model_id = "other-model";
    KADOKA_REQUIRE(compute_run_fingerprint(changed, dataset) != fp);
    KADOKA_REQUIRE(compute_run_fingerprint(config, dataset + "x") != fp);

    // 例の内容が一つでも違えば dataset の fingerprint が変わる
    std::vector<TrainingExample> train2 = split.train;
    train2[0].value_target = train2[0].value_target == 0.0f ? 0.5f : 0.0f;
    KADOKA_REQUIRE(compute_dataset_fingerprint(train2, split.holdout) != dataset);

    TrainingRunConfig no_recipe = config;
    no_recipe.dataset_recipe.clear();
    expect_any_throw([&] { return compute_run_fingerprint(no_recipe, dataset); });
}

// holdout の評価は、直接の計算と一致し、指標の関係（Huber は MAE 以下）を満たす
/*
{
  "責務": { "test_holdout_metrics_match_direct_computation": "holdout の集計が直接の計算と一致し、指標の関係を満たすことを確かめる（#314）" }
}
*/
void test_holdout_metrics_match_direct_computation() {
    const Network network = initialize_network(77);
    const HoldoutSplit split = split_by_game(base_games(), 3);
    const HoldoutMetrics metrics = evaluate_holdout(network, split.holdout);

    // 直接の計算（一致・誤差・件数）
    std::size_t agreed = 0;
    double mae = 0.0;
    double huber = 0.0;
    for (const TrainingExample& example : split.holdout) {
        const ForwardOutput output = forward(network, example.input);
        const std::size_t chosen = select_legal_index(output, example.legal);
        if (example.policy_target[chosen] > 0.0f) {
            ++agreed;
        }
        const double diff = static_cast<double>(output.value) - static_cast<double>(example.value_target);
        mae += std::fabs(diff);
        huber += std::fabs(diff) <= 1.0 ? 0.5 * diff * diff : std::fabs(diff) - 0.5;
    }
    const auto n = static_cast<double>(split.holdout.size());
    KADOKA_REQUIRE(metrics.count == split.holdout.size());
    KADOKA_REQUIRE(metrics.policy_top1_agreement == static_cast<double>(agreed) / n);
    KADOKA_REQUIRE(std::fabs(metrics.value_mae - mae / n) < 1e-12);
    KADOKA_REQUIRE(std::fabs(metrics.value_huber - huber / n) < 1e-12);

    // 指標の関係: 割合は 0 以上 1 以下、交差エントロピーは 0 以上、Huber は絶対誤差の平均以下
    KADOKA_REQUIRE(metrics.policy_top1_agreement >= 0.0 && metrics.policy_top1_agreement <= 1.0);
    KADOKA_REQUIRE(std::isfinite(metrics.policy_cross_entropy) && metrics.policy_cross_entropy >= 0.0);
    KADOKA_REQUIRE(metrics.value_huber <= metrics.value_mae + 1e-12);

    expect_any_throw([&] { return evaluate_holdout(network, {}); });
}

// 途中で止めて再開した結果は、一括で学習した結果とビット一致する（決定性）
/*
{
  "責務": { "test_interrupted_and_resumed_run_matches_straight_run": "一括の学習と、途中で止めて再開した学習がビット一致することを確かめる（#314）" }
}
*/
void test_interrupted_and_resumed_run_matches_straight_run() {
    const auto games = base_games();
    const TrainingRunConfig config = base_config();

    TempDir straight_dir("straight");
    const TrainingRunResult straight = run_training(straight_dir.path.string(), games, config, TrainingRunOptions{});
    KADOKA_REQUIRE(straight.completed);
    KADOKA_REQUIRE(straight.epochs_completed == 3 && straight.generation == 3);
    KADOKA_REQUIRE(straight.epoch_data_loss.size() == 3);

    // 1 epoch ずつ 3 回に分けて止めて再開する（その間に一時 directory の残骸を置いても読まれないこと）
    TempDir resumed_dir("resumed");
    const fs::path root = resumed_dir.path;
    const TrainingRunResult first = run_training(root.string(), games, config, TrainingRunOptions{1});
    KADOKA_REQUIRE(!first.completed && first.epochs_completed == 1 && first.generation == 1);
    fs::create_directories(root / "checkpoints" / ".tmp-gen-000002");
    write_text(root / "checkpoints" / ".tmp-gen-000002" / "weights.f32", "partial");
    const TrainingRunResult second = run_training(root.string(), games, config, TrainingRunOptions{1});
    KADOKA_REQUIRE(!second.completed && second.epochs_completed == 2);
    const TrainingRunResult resumed = run_training(root.string(), games, config, TrainingRunOptions{});
    KADOKA_REQUIRE(resumed.completed && resumed.epochs_completed == 3 && resumed.generation == 3);

    KADOKA_REQUIRE(bitwise_equal_network(straight.network, resumed.network));
    KADOKA_REQUIRE(bitwise_equal_losses(straight.epoch_data_loss, resumed.epoch_data_loss));
    KADOKA_REQUIRE(straight.updates == resumed.updates);
    KADOKA_REQUIRE(straight.run_fingerprint == resumed.run_fingerprint);
    KADOKA_REQUIRE(straight.dataset_fingerprint == resumed.dataset_fingerprint);
    KADOKA_REQUIRE(straight.holdout.count == resumed.holdout.count);
    KADOKA_REQUIRE(straight.holdout.policy_top1_agreement == resumed.holdout.policy_top1_agreement);
    KADOKA_REQUIRE(straight.holdout.policy_cross_entropy == resumed.holdout.policy_cross_entropy);
    KADOKA_REQUIRE(straight.holdout.value_huber == resumed.holdout.value_huber);
    KADOKA_REQUIRE(straight.holdout.value_mae == resumed.holdout.value_mae);

    // generation は epoch ごとに 1 つ、一時 directory は残らない。run.json は completed になる
    KADOKA_REQUIRE(fs::exists(root / "checkpoints" / "gen-000001"));
    KADOKA_REQUIRE(fs::exists(root / "checkpoints" / "gen-000003"));
    KADOKA_REQUIRE(!fs::exists(root / "checkpoints" / ".tmp-gen-000002"));
    KADOKA_REQUIRE(read_text(root / "run.json").find("\"status\": \"completed\"") != std::string::npos);

    // 完了した run をもう一度呼んでも、重みは変わらない
    const TrainingRunResult again = run_training(root.string(), games, config, TrainingRunOptions{});
    KADOKA_REQUIRE(again.completed && bitwise_equal_network(straight.network, again.network));
}

// 別の run・別の学習例・改ざんされた checkpoint・欠けた run.json は拒否する
/*
{
  "責務": { "test_resume_rejects_other_runs_and_tampered_files": "再開の条件（fingerprint・contract・sha256・run.json）を満たさない時に拒否することを確かめる（#314）" }
}
*/
void test_resume_rejects_other_runs_and_tampered_files() {
    const auto games = base_games();
    const TrainingRunConfig config = base_config();

    TempDir base_dir("reject_base");
    const std::string base = base_dir.path.string();
    static_cast<void>(run_training(base, games, config, TrainingRunOptions{1}));

    // 学習率・root seed・学習例が違う run は、同じ出力先で再開できない
    TrainingRunConfig other_lr = config;
    other_lr.learning_rate = 0.03f;
    expect_any_throw([&] { return run_training(base, games, other_lr, TrainingRunOptions{}); });
    TrainingRunConfig other_seed = config;
    other_seed.root_seed = 10;
    expect_any_throw([&] { return run_training(base, games, other_seed, TrainingRunOptions{}); });
    expect_any_throw([&] { return run_training(base, make_synthetic_games(42, 6), config, TrainingRunOptions{}); });

    // 重みの 1 バイトを変えた generation は、sha256 の検査で拒否する
    TempDir weights_dir("reject_weights");
    static_cast<void>(run_training(weights_dir.path.string(), games, config, TrainingRunOptions{1}));
    const fs::path weights = weights_dir.path / "checkpoints" / "gen-000001" / "weights.f32";
    std::string bytes = read_text(weights);
    bytes[0] = static_cast<char>(bytes[0] ^ 0x01);
    write_text(weights, bytes);
    expect_any_throw([&] { return run_training(weights_dir.path.string(), games, config, TrainingRunOptions{}); });

    // checkpoint.json の run の fingerprint を変えたものは拒否する
    TempDir checkpoint_dir("reject_checkpoint");
    static_cast<void>(run_training(checkpoint_dir.path.string(), games, config, TrainingRunOptions{1}));
    flip_char_after(checkpoint_dir.path / "checkpoints" / "gen-000001" / "checkpoint.json",
                    "\"run_fingerprint\": \"sha256:");
    expect_any_throw([&] {
        return run_training(checkpoint_dir.path.string(), games, config, TrainingRunOptions{});
    });

    // run.json の fingerprint を変えたものは、この出力先を使えない
    TempDir run_dir("reject_run_json");
    static_cast<void>(run_training(run_dir.path.string(), games, config, TrainingRunOptions{1}));
    flip_char_after(run_dir.path / "run.json", "\"run_fingerprint\": \"sha256:");
    expect_any_throw([&] { return run_training(run_dir.path.string(), games, config, TrainingRunOptions{}); });

    // checkpoint があるのに run.json が無い出力先は、壊れたものとして拒否する
    TempDir missing_dir("reject_missing_run_json");
    static_cast<void>(run_training(missing_dir.path.string(), games, config, TrainingRunOptions{1}));
    fs::remove(missing_dir.path / "run.json");
    expect_any_throw([&] { return run_training(missing_dir.path.string(), games, config, TrainingRunOptions{}); });

    // 目標の epoch 数を下げて、既に進んだ checkpoint を使うことはできない
    TempDir lower_dir("reject_lower_target");
    static_cast<void>(run_training(lower_dir.path.string(), games, config, TrainingRunOptions{2}));
    TrainingRunConfig lower = config;
    lower.epochs = 1;
    expect_any_throw([&] { return run_training(lower_dir.path.string(), games, lower, TrainingRunOptions{}); });
}

// 完了した学習 run の結果は、version と fingerprint を含む artifact になり、読み直すと一致する
/*
{
  "責務": { "test_artifact_records_run_version_and_fingerprint": "artifact が run の version と fingerprint を持ち、読み直して一致することを確かめる（#314）" }
}
*/
void test_artifact_records_run_version_and_fingerprint() {
    const auto games = base_games();
    const TrainingRunConfig config = base_config();

    TempDir run_dir("artifact_run");
    const TrainingRunResult result = run_training(run_dir.path.string(), games, config, TrainingRunOptions{});
    const ArtifactMetadata metadata = make_artifact_metadata(config, result);
    KADOKA_REQUIRE(metadata.trainer_version == kTrainerVersionV1);
    KADOKA_REQUIRE(metadata.run_id == result.run_id && result.run_id.size() == 16);
    KADOKA_REQUIRE(metadata.run_fingerprint == result.run_fingerprint);

    TempDir out_dir("artifact_out");
    const std::string out = (out_dir.path / "model").string();
    save_artifact(out, result.network, metadata);
    const LoadedArtifact loaded = load_artifact(out);
    KADOKA_REQUIRE(bitwise_equal_network(loaded.network, result.network));
    KADOKA_REQUIRE(loaded.metadata.trainer_version == kTrainerVersionV1);
    KADOKA_REQUIRE(loaded.metadata.run_id == result.run_id);
    KADOKA_REQUIRE(loaded.metadata.run_fingerprint == result.run_fingerprint);
    KADOKA_REQUIRE(loaded.metadata.training_examples == result.train_examples);
    KADOKA_REQUIRE(loaded.metadata.training_updates == result.updates);

    // 途中の run の結果からは artifact を作らない
    TempDir partial_dir("artifact_partial");
    const TrainingRunResult partial = run_training(partial_dir.path.string(), games, config, TrainingRunOptions{1});
    expect_any_throw([&] { return make_artifact_metadata(config, partial); });

    // 学習 run の情報は 3 つとも設定するか、3 つとも空にする
    ArtifactMetadata half;
    half.model_id = "half";
    half.run_id = "0123456789abcdef";
    TempDir half_dir("artifact_half");
    expect_any_throw([&] { save_artifact((half_dir.path / "m").string(), result.network, half); });

    // #313 の形式（学習 run の情報なし）は従来どおり保存でき、読むと情報は空
    ArtifactMetadata plain;
    plain.model_id = "plain";
    const std::string plain_out = (half_dir.path / "plain").string();
    save_artifact(plain_out, result.network, plain);
    const LoadedArtifact plain_loaded = load_artifact(plain_out);
    KADOKA_REQUIRE(plain_loaded.metadata.trainer_version.empty());
    KADOKA_REQUIRE(plain_loaded.metadata.run_fingerprint.empty());
}

}  // namespace

int main() {
    try {
        test_stream_seeds_are_separated_and_reproducible();
        test_split_by_game_keeps_games_whole_and_disjoint();
        test_run_fingerprint_follows_identity();
        test_holdout_metrics_match_direct_computation();
        test_interrupted_and_resumed_run_matches_straight_run();
        test_resume_rejects_other_runs_and_tampered_files();
        test_artifact_records_run_version_and_fingerprint();
    } catch (const std::exception& error) {
        std::cerr << "simple learning trainer tests failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "simple learning trainer tests passed\n";
    return 0;
}
