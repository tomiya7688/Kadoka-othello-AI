#include "misere/learner.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/board_size.hpp"

namespace kadoka::othello::misere {
namespace {

constexpr const char* kCheckpointFormat = "kadoka.misere.checkpoint.v1";
constexpr std::size_t kDim = kFeatureCount;

/*
{
  "責務": { "board_from_cells": "マスの並びから盤面を作る" },
  "引数": { "size": "盤面の一辺", "cells": "マスの並び（行優先）" },
  "戻り値": { "Board": "復元した盤面" },
  "エラー": { "invalid_argument": "マス数が盤面サイズと合わない時" }
}
*/
Board board_from_cells(std::size_t size, const std::vector<Cell>& cells) {
    if (cells.size() != square_cell_count(size)) {
        throw std::invalid_argument("cell count does not match the board size");
    }
    Board board(size);
    for (std::size_t r = 0; r < size; ++r) {
        for (std::size_t c = 0; c < size; ++c) {
            board.set(Position{r, c}, cells[r * size + c]);
        }
    }
    return board;
}

/*
{
  "責務": { "dot": "特徴量と重みの内積を返す" },
  "引数": { "weights": "重みの行", "features": "特徴量" },
  "戻り値": { "double": "内積" }
}
*/
double dot(const std::array<double, kDim>& weights, const FeatureVector& features) {
    double total = 0.0;
    for (std::size_t i = 0; i < kDim; ++i) total += weights[i] * features.values[i];
    return total;
}

/*
{
  "責務": { "solve_linear_system": "正方行列 A と右辺 b の連立方程式を部分ピボットのガウス消去で解く" },
  "処理": [
    "各列で絶対値最大の行を選んで入れ替える",
    "前進消去の後に後退代入で解を求める"
  ],
  "引数": {
    "a": "係数行列（kDim × kDim、行優先）。変更される",
    "b": "右辺。解で上書きされる"
  },
  "戻り値": { "array": "解" },
  "エラー": { "runtime_error": "特異（ほぼ 0 のピボット）な時" }
}
*/
std::array<double, kDim> solve_linear_system(
    std::array<double, kDim * kDim> a,
    std::array<double, kDim> b) {
    for (std::size_t col = 0; col < kDim; ++col) {
        std::size_t pivot = col;
        for (std::size_t row = col + 1; row < kDim; ++row) {
            if (std::fabs(a[row * kDim + col]) > std::fabs(a[pivot * kDim + col])) pivot = row;
        }
        if (std::fabs(a[pivot * kDim + col]) < 1e-12) {
            throw std::runtime_error("ridge system is singular");
        }
        if (pivot != col) {
            for (std::size_t k = 0; k < kDim; ++k) std::swap(a[pivot * kDim + k], a[col * kDim + k]);
            std::swap(b[pivot], b[col]);
        }
        for (std::size_t row = col + 1; row < kDim; ++row) {
            const double factor = a[row * kDim + col] / a[col * kDim + col];
            for (std::size_t k = col; k < kDim; ++k) a[row * kDim + k] -= factor * a[col * kDim + k];
            b[row] -= factor * b[col];
        }
    }

    std::array<double, kDim> x{};
    for (std::size_t i = kDim; i-- > 0;) {
        double sum = b[i];
        for (std::size_t k = i + 1; k < kDim; ++k) sum -= a[i * kDim + k] * x[k];
        x[i] = sum / a[i * kDim + i];
    }
    return x;
}

/*
{
  "責務": { "format_double": "JSON 用に実数を 17 桁で書く（往復で値が変わらないようにする）" },
  "引数": { "value": "書く実数" },
  "戻り値": { "string": "JSON の数値" },
  "エラー": { "invalid_argument": "NaN または無限大の時" }
}
*/
std::string format_double(double value) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument("checkpoint values must be finite");
    }
    char buffer[40];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return buffer;
}

/*
{
  "責務": { "read_number_array": "JSON の配列を実数の列として読む" },
  "引数": { "value": "読む JSON 値", "expected": "要素数" },
  "戻り値": { "vector": "実数の列" },
  "エラー": { "invalid_argument": "配列でない、または要素数が違う時" }
}
*/
std::vector<double> read_number_array(const JsonValue* value, std::size_t expected) {
    if (value == nullptr || value->kind != JsonValue::Kind::Array || value->array.size() != expected) {
        throw std::invalid_argument("checkpoint array has an unexpected shape");
    }
    std::vector<double> out;
    out.reserve(expected);
    for (const JsonValue& item : value->array) {
        if (item.kind != JsonValue::Kind::Number) {
            throw std::invalid_argument("checkpoint array must contain numbers");
        }
        out.push_back(item.number);
    }
    return out;
}

}  // namespace

/*
{
  "責務": { "evaluate": "盤面を指定側視点で評価する（高いほど side に有利）" },
  "処理": ["WDL 重みと石数重みの内積を、(1 − disc_mix) : disc_mix で混ぜて返す"],
  "引数": { "board": "評価する盤面", "side": "評価する側" },
  "戻り値": { "double": "局面値" }
}
*/
double LearnedEvaluator::evaluate(const Board& board, Player side) const {
    const FeatureVector features = extract_features(board, side);
    const std::size_t phase = phase_index(board);
    const double wdl = dot(wdl_weights[phase], features);
    const double disc = dot(disc_weights[phase], features);
    return (1.0 - disc_mix) * wdl + disc_mix * disc;
}

/*
{
  "責務": { "is_holdout_game": "対局が保留（学習に使わない評価用）かを判定する（#321）" },
  "処理": ["game_index を kHoldoutModulus で割った余りが kHoldoutModulus - 1 なら保留とする"],
  "引数": { "provenance": "対局の出所" },
  "戻り値": { "bool": "保留なら真" }
}
*/
bool is_holdout_game(const Provenance& provenance) noexcept {
    return provenance.game_index % kHoldoutModulus == kHoldoutModulus - 1;
}

/*
{
  "責務": { "accumulate_training_games": "学習対象の対局（保留を除く）を統計量に加え、checkpoint を進める（#321）" },
  "処理": [
    "保留対局は統計量に入れず、消費数だけ数える",
    "学習対象の各局面について、特徴量を抽出して段階別の統計量に加える（XᵀX, Xᵀy）"
  ],
  "引数": {
    "checkpoint": "進める checkpoint",
    "games": "追加する対局の記録（生成順）"
  },
  "戻り値": { "TrainingCheckpoint": "更新後の checkpoint" }
}
*/
TrainingCheckpoint accumulate_training_games(
    TrainingCheckpoint checkpoint,
    const std::vector<MisereGameRecord>& games) {
    for (const MisereGameRecord& game : games) {
        ++checkpoint.games_consumed;
        if (is_holdout_game(game.provenance)) continue;

        for (const TrainingSample& sample : build_training_samples(game)) {
            const Board board = board_from_cells(game.provenance.board_size, sample.cells);
            const FeatureVector x = extract_features(board, sample.side_to_move);
            const std::size_t phase = phase_index(board);
            auto& stats = checkpoint.stats;
            for (std::size_t i = 0; i < kDim; ++i) {
                for (std::size_t j = 0; j < kDim; ++j) {
                    stats.xtx[phase][i * kDim + j] += x.values[i] * x.values[j];
                }
                stats.xty_wdl[phase][i] += x.values[i] * static_cast<double>(sample.wdl);
                stats.xty_disc[phase][i] += x.values[i] * sample.disc_diff_target;
            }
            ++stats.count[phase];
        }
    }
    return checkpoint;
}

/*
{
  "責務": { "solve_ridge": "統計量からリッジ回帰の解を求め、学習済み評価器を作る（#321）" },
  "処理": [
    "段階ごとに (XᵀX + lambda I) w = Xᵀy を解く",
    "WDL 目的と石数目的の二つの重み表を作る"
  ],
  "引数": { "checkpoint": "学習の途中経過" },
  "戻り値": { "LearnedEvaluator": "学習済み評価器" },
  "エラー": {
    "invalid_argument": "lambda が正でない、または混合率が 0〜1 の外の時",
    "runtime_error": "連立方程式が特異な時"
  }
}
*/
LearnedEvaluator solve_ridge(const TrainingCheckpoint& checkpoint) {
    if (!(checkpoint.lambda > 0.0)) {
        throw std::invalid_argument("lambda must be positive");
    }
    if (!(checkpoint.disc_mix >= 0.0 && checkpoint.disc_mix <= 1.0)) {
        throw std::invalid_argument("disc_mix must be in [0, 1]");
    }

    LearnedEvaluator evaluator;
    evaluator.model_version = checkpoint.model_version;
    evaluator.disc_mix = checkpoint.disc_mix;
    for (std::size_t phase = 0; phase < kPhaseCount; ++phase) {
        std::array<double, kDim * kDim> a = checkpoint.stats.xtx[phase];
        for (std::size_t i = 0; i < kDim; ++i) a[i * kDim + i] += checkpoint.lambda;
        evaluator.wdl_weights[phase] = solve_linear_system(a, checkpoint.stats.xty_wdl[phase]);
        evaluator.disc_weights[phase] = solve_linear_system(a, checkpoint.stats.xty_disc[phase]);
    }
    return evaluator;
}

/*
{
  "責務": { "evaluate_holdout": "保留対局のサンプルで予測精度を測る（#321）" },
  "処理": [
    "WDL・石数それぞれの予測と目的値の平均二乗誤差を求める",
    "引き分け以外のサンプルで、混合値の符号と勝敗の符号が一致した割合を求める"
  ],
  "引数": {
    "evaluator": "評価する学習済み評価器",
    "samples": "保留対局から作った学習用サンプル"
  },
  "戻り値": { "HoldoutMetrics": "精度指標" }
}
*/
HoldoutMetrics evaluate_holdout(
    const LearnedEvaluator& evaluator,
    const std::vector<TrainingSample>& samples) {
    HoldoutMetrics metrics;
    metrics.samples = samples.size();
    std::size_t decided = 0;
    std::size_t correct = 0;
    for (const TrainingSample& sample : samples) {
        const Board board = board_from_cells(
            // 盤面一辺は行数から求める
            static_cast<std::size_t>(std::llround(std::sqrt(static_cast<double>(sample.cells.size())))),
            sample.cells);
        const FeatureVector x = extract_features(board, sample.side_to_move);
        const std::size_t phase = phase_index(board);
        const double pred_wdl = dot(evaluator.wdl_weights[phase], x);
        const double pred_disc = dot(evaluator.disc_weights[phase], x);
        const double wdl_error = pred_wdl - static_cast<double>(sample.wdl);
        const double disc_error = pred_disc - sample.disc_diff_target;
        metrics.wdl_mse += wdl_error * wdl_error;
        metrics.disc_mse += disc_error * disc_error;

        if (sample.wdl != 0) {
            ++decided;
            const double value = evaluator.evaluate(board, sample.side_to_move);
            if ((value > 0.0) == (sample.wdl > 0)) ++correct;
        }
    }
    if (!samples.empty()) {
        metrics.wdl_mse /= static_cast<double>(samples.size());
        metrics.disc_mse /= static_cast<double>(samples.size());
    }
    if (decided > 0) {
        metrics.wdl_sign_accuracy = static_cast<double>(correct) / static_cast<double>(decided);
    }
    return metrics;
}

/*
{
  "責務": { "evaluate_baseline_holdout": "固定基準（baseline_weights）の保留精度を、符号一致率で測る（#321）" },
  "処理": ["基準評価の値の符号と勝敗の符号が一致した割合を求める。MSE は比較対象外として 0 にする"],
  "引数": { "samples": "保留対局から作った学習用サンプル" },
  "戻り値": { "HoldoutMetrics": "基準評価の精度指標" }
}
*/
HoldoutMetrics evaluate_baseline_holdout(const std::vector<TrainingSample>& samples) {
    HoldoutMetrics metrics;
    metrics.samples = samples.size();
    const PhaseWeights weights = baseline_weights();
    std::size_t decided = 0;
    std::size_t correct = 0;
    for (const TrainingSample& sample : samples) {
        if (sample.wdl == 0) continue;
        const std::size_t size = static_cast<std::size_t>(std::llround(std::sqrt(static_cast<double>(sample.cells.size()))));
        const Board board = board_from_cells(size, sample.cells);
        ++decided;
        const double value = evaluate_linear(weights, board, sample.side_to_move);
        if ((value > 0.0) == (sample.wdl > 0)) ++correct;
    }
    if (decided > 0) {
        metrics.wdl_sign_accuracy = static_cast<double>(correct) / static_cast<double>(decided);
    }
    return metrics;
}

/*
{
  "責務": { "checkpoint_to_json": "checkpoint を厳密な JSON 文字列にする（#321）" },
  "処理": [
    "統計量は段階ごとの配列として書き、数値は 17 桁で書く（往復で値が変わらない）",
    "形式名 kadoka.misere.checkpoint.v1 を先頭に入れる"
  ],
  "引数": { "checkpoint": "保存する checkpoint" },
  "戻り値": { "string": "kadoka.misere.checkpoint.v1 形式の JSON" },
  "エラー": { "invalid_argument": "NaN または無限大の値を含む時" }
}
*/
std::string checkpoint_to_json(const TrainingCheckpoint& checkpoint) {
    std::string out = "{";
    out += "\"format\":\"" + std::string(kCheckpointFormat) + "\"";
    out += ",\"model_version\":" + json_quote(checkpoint.model_version);
    out += ",\"lambda\":" + format_double(checkpoint.lambda);
    out += ",\"disc_mix\":" + format_double(checkpoint.disc_mix);
    out += ",\"games_consumed\":" + std::to_string(checkpoint.games_consumed);

    out += ",\"count\":[";
    for (std::size_t p = 0; p < kPhaseCount; ++p) {
        out += (p ? "," : "") + std::to_string(checkpoint.stats.count[p]);
    }
    out += "]";

    const auto write_matrix = [&out](const char* key, const auto& table) {
        out += ",\"" + std::string(key) + "\":[";
        for (std::size_t p = 0; p < kPhaseCount; ++p) {
            out += p ? ",[" : "[";
            for (std::size_t i = 0; i < table[p].size(); ++i) {
                out += (i ? "," : "") + format_double(table[p][i]);
            }
            out += "]";
        }
        out += "]";
    };
    write_matrix("xtx", checkpoint.stats.xtx);
    write_matrix("xty_wdl", checkpoint.stats.xty_wdl);
    write_matrix("xty_disc", checkpoint.stats.xty_disc);
    out += "}";
    return out;
}

/*
{
  "責務": { "checkpoint_from_json": "JSON 文字列から checkpoint を復元する（#321）" },
  "処理": [
    "形式名と配列の長さを検査してから値を読む",
    "未知の形式や欠けた項目は拒否する"
  ],
  "引数": { "text": "checkpoint_to_json の出力" },
  "戻り値": { "TrainingCheckpoint": "復元した checkpoint" },
  "エラー": { "invalid_argument": "形式・版・配列の長さが不正な時" }
}
*/
TrainingCheckpoint checkpoint_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("checkpoint must be a JSON object");
    }
    const JsonValue* format = root.find("format");
    if (format == nullptr || format->kind != JsonValue::Kind::String || format->string != kCheckpointFormat) {
        throw std::invalid_argument("unknown checkpoint format");
    }

    TrainingCheckpoint checkpoint;
    const JsonValue* version = root.find("model_version");
    if (version == nullptr || version->kind != JsonValue::Kind::String) {
        throw std::invalid_argument("checkpoint model_version is missing");
    }
    checkpoint.model_version = version->string;

    const JsonValue* lambda = root.find("lambda");
    const JsonValue* mix = root.find("disc_mix");
    const JsonValue* consumed = root.find("games_consumed");
    if (lambda == nullptr || mix == nullptr || consumed == nullptr ||
        lambda->kind != JsonValue::Kind::Number || mix->kind != JsonValue::Kind::Number ||
        consumed->kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("checkpoint scalar fields are missing");
    }
    checkpoint.lambda = lambda->number;
    checkpoint.disc_mix = mix->number;
    checkpoint.games_consumed = static_cast<std::size_t>(consumed->number);

    const auto counts = read_number_array(root.find("count"), kPhaseCount);
    for (std::size_t p = 0; p < kPhaseCount; ++p) {
        checkpoint.stats.count[p] = static_cast<std::size_t>(counts[p]);
    }

    const auto read_matrix = [&root](const char* key, auto& table) {
        const JsonValue* outer = root.find(key);
        if (outer == nullptr || outer->kind != JsonValue::Kind::Array || outer->array.size() != kPhaseCount) {
            throw std::invalid_argument("checkpoint statistics have an unexpected shape");
        }
        for (std::size_t p = 0; p < kPhaseCount; ++p) {
            const auto row = read_number_array(&outer->array[p], table[p].size());
            for (std::size_t i = 0; i < row.size(); ++i) table[p][i] = row[i];
        }
    };
    read_matrix("xtx", checkpoint.stats.xtx);
    read_matrix("xty_wdl", checkpoint.stats.xty_wdl);
    read_matrix("xty_disc", checkpoint.stats.xty_disc);
    return checkpoint;
}

/*
{
  "責務": { "evaluator_to_json": "学習済み評価器を kadoka.misere.model.v1 の JSON にする（#322）" },
  "処理": ["形式名・版・混合率・段階別の WDL 重みと石数重みを順に書く"],
  "引数": { "evaluator": "保存する評価器" },
  "戻り値": { "string": "モデルの JSON 文字列" },
  "エラー": { "invalid_argument": "NaN または無限大の重みを含む時" }
}
*/
std::string evaluator_to_json(const LearnedEvaluator& evaluator) {
    const auto write_table = [](std::string& out, const PhaseWeights& table) {
        out += "[";
        for (std::size_t p = 0; p < kPhaseCount; ++p) {
            out += p ? ",[" : "[";
            for (std::size_t i = 0; i < kFeatureCount; ++i) {
                out += (i ? "," : "") + format_double(table[p][i]);
            }
            out += "]";
        }
        out += "]";
    };

    std::string out = "{\"format\":\"kadoka.misere.model.v1\"";
    out += ",\"model_version\":" + json_quote(evaluator.model_version);
    out += ",\"disc_mix\":" + format_double(evaluator.disc_mix);
    out += ",\"wdl_weights\":";
    write_table(out, evaluator.wdl_weights);
    out += ",\"disc_weights\":";
    write_table(out, evaluator.disc_weights);
    out += "}";
    return out;
}

/*
{
  "責務": { "evaluator_from_json": "JSON から学習済み評価器を復元する（#322）" },
  "処理": ["形式名・段階数・特徴量数を検査してから重みを読む"],
  "引数": { "text": "evaluator_to_json の出力" },
  "戻り値": { "LearnedEvaluator": "復元した評価器" },
  "エラー": { "invalid_argument": "形式・寸法・値が不正な時" }
}
*/
LearnedEvaluator evaluator_from_json(std::string_view text) {
    const JsonValue root = parse_json_strict(text);
    if (root.kind != JsonValue::Kind::Object) {
        throw std::invalid_argument("model must be a JSON object");
    }
    const JsonValue* format = root.find("format");
    if (format == nullptr || format->kind != JsonValue::Kind::String || format->string != "kadoka.misere.model.v1") {
        throw std::invalid_argument("unknown model format");
    }
    const JsonValue* version = root.find("model_version");
    const JsonValue* mix = root.find("disc_mix");
    if (version == nullptr || version->kind != JsonValue::Kind::String ||
        mix == nullptr || mix->kind != JsonValue::Kind::Number) {
        throw std::invalid_argument("model header fields are missing");
    }
    if (!(mix->number >= 0.0 && mix->number <= 1.0)) {
        throw std::invalid_argument("model disc_mix must be in [0, 1]");
    }

    LearnedEvaluator evaluator;
    evaluator.model_version = version->string;
    evaluator.disc_mix = mix->number;

    const auto read_table = [&root](const char* key, PhaseWeights& table) {
        const JsonValue* outer = root.find(key);
        if (outer == nullptr || outer->kind != JsonValue::Kind::Array || outer->array.size() != kPhaseCount) {
            throw std::invalid_argument("model weight table has an unexpected shape");
        }
        for (std::size_t p = 0; p < kPhaseCount; ++p) {
            const auto row = read_number_array(&outer->array[p], kFeatureCount);
            for (std::size_t i = 0; i < kFeatureCount; ++i) table[p][i] = row[i];
        }
    };
    read_table("wdl_weights", evaluator.wdl_weights);
    read_table("disc_weights", evaluator.disc_weights);
    return evaluator;
}

/*
{
  "責務": { "comparison_report_json": "基準評価と学習済み評価の比較を、事前・事後の成果物として JSON にする（#321）" },
  "処理": [
    "基準と学習済みの保留精度を並べ、学習済みの符号一致率が基準を上回るかを記録する"
  ],
  "引数": {
    "baseline": "固定基準の保留精度",
    "learned": "学習済み評価の保留精度"
  },
  "戻り値": { "string": "比較結果の JSON" }
}
*/
std::string comparison_report_json(
    const HoldoutMetrics& baseline,
    const HoldoutMetrics& learned) {
    char buffer[512];
    std::snprintf(
        buffer,
        sizeof(buffer),
        "{\"format\":\"kadoka.misere.comparison.v1\","
        "\"baseline\":{\"samples\":%zu,\"wdl_sign_accuracy\":%.10g},"
        "\"learned\":{\"samples\":%zu,\"wdl_sign_accuracy\":%.10g,\"wdl_mse\":%.10g,\"disc_mse\":%.10g},"
        "\"learned_better_than_baseline\":%s}",
        baseline.samples,
        baseline.wdl_sign_accuracy,
        learned.samples,
        learned.wdl_sign_accuracy,
        learned.wdl_mse,
        learned.disc_mse,
        learned.wdl_sign_accuracy > baseline.wdl_sign_accuracy ? "true" : "false");
    return buffer;
}

}  // namespace kadoka::othello::misere
