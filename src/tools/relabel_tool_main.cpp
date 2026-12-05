#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kadoka_othello/confidence.hpp"
#include "kadoka_othello/game_record.hpp"
#include "kadoka_othello/relabel.hpp"
#include "kadoka_othello/relabel_record_schema.hpp"

namespace {

using namespace kadoka::othello;

std::string key_for(
    const std::string& game_id,
    std::size_t ply) {
    return game_id + "#" + std::to_string(ply);
}

std::vector<BoardStateRecord> load_board_states(
    const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error(
            "failed to open BoardState JSONL: " + path);
    }

    std::vector<BoardStateRecord> records;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        records.push_back(
            parse_board_state_record_json(line));
    }
    return records;
}

std::unordered_map<std::string, RelabelOriginalLabel>
load_original_labels(
    const std::string& path) {
    std::unordered_map<
        std::string,
        RelabelOriginalLabel> labels;
    if (path == "-") return labels;

    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error(
            "failed to open GameAux JSONL: " + path);
    }

    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        const GameAuxRecord event =
            parse_game_aux_record_json(line);
        if (event.event_type != "accepted_move" ||
            event.ply == 0 ||
            !event.action ||
            event.action->type !=
                GameAuxActionType::Move ||
            !event.action->move) {
            continue;
        }

        RelabelOriginalLabel label;
        label.selected_move =
            event.action->move;
        label.source =
            "game_aux:accepted_move";
        labels[key_for(
            event.game_id,
            event.ply - 1)] =
            std::move(label);
    }
    return labels;
}

std::unordered_map<std::string, ConfidenceSample>
load_confidence(
    const std::string& path) {
    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error(
            "failed to open confidence JSONL: " + path);
    }

    std::unordered_map<
        std::string,
        ConfidenceSample> samples;
    std::string line;
    while (std::getline(input, line)) {
        if (line.empty()) continue;
        ConfidenceSample sample =
            parse_confidence_sample_json(line);
        const std::string key =
            key_for(sample.game_id, sample.ply);
        if (!samples.emplace(
                key,
                std::move(sample)).second) {
            throw std::runtime_error(
                "duplicate confidence sample: " + key);
        }
    }
    return samples;
}

std::vector<std::string> split(
    const std::string& value,
    char delimiter) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos =
            value.find(delimiter, start);
        if (pos == std::string::npos) {
            parts.push_back(value.substr(start));
            break;
        }
        parts.push_back(
            value.substr(start, pos - start));
        start = pos + 1;
    }
    return parts;
}

RelabelEngineSpec parse_engine_spec(
    const std::string& text) {
    const auto parts = split(text, ',');
    if (parts.empty() || parts[0].empty()) {
        throw std::invalid_argument(
            "engine spec requires manifest path");
    }
    if (parts.size() > 5) {
        throw std::invalid_argument(
            "engine spec accepts at most 5 comma-separated fields");
    }

    RelabelEngineSpec spec;
    spec.manifest_path = parts[0];
    if (parts.size() >= 2 && !parts[1].empty()) {
        spec.rating = std::strtod(
            parts[1].c_str(), nullptr);
    }
    if (parts.size() >= 3 && !parts[2].empty()) {
        spec.rating_deviation = std::strtod(
            parts[2].c_str(), nullptr);
    }
    if (parts.size() >= 4 && !parts[3].empty()) {
        spec.seed = std::strtoull(
            parts[3].c_str(), nullptr, 10);
    }
    if (parts.size() >= 5) {
        spec.search_config = parts[4];
    }
    return spec;
}

void print_usage() {
    std::cout
        << "Kadoka Multi-engine Relabel Tool\n"
        << "  kadoka_relabel_tool "
        << "<board-state.jsonl> <game-aux.jsonl|-> "
        << "<confidence.jsonl> <output.jsonl> "
        << "<source-dataset-id|-> "
        << "<max-positions> <max-engine-calls> "
        << "<max-exact-nodes> <max-elapsed-ms> "
        << "<all|top-k|coverage> <top-k> <sampler-seed> "
        << "[--checkpoint=<path>] "
        << "[manifest[,rating,rd,seed,search-config] ...]\n"
        << "  --checkpoint=<path> は中断再開を有効にする（既定は無効）。"
        << "既存の checkpoint は再開に使い、完了済みの work item は再実行しない\n";
}

}  // namespace

/*
{
  "責務": { "write_text_atomically": "テキストを一時ファイル（path + .tmp）へ書いてから path へ置き換える（#209）" },
  "処理": [
    "path + .tmp へ書き、書き込みの失敗を確かめる",
    "rename で path に置き換える。失敗時は一時ファイルを消す"
  ],
  "引数": {
    "path": "置き換える先のパス",
    "text": "書き出す全文"
  },
  "戻り値": "なし",
  "副作用": "path と、その隣の一時ファイルを書き換える。失敗時は path を変えない",
  "エラー": "一時ファイルの作成・書き込み・置き換えの失敗は std::runtime_error",
  "補足": ["途中で落ちても path には前回の完成した内容が残る"]
}
*/
void write_text_atomically(
    const std::string& path,
    const std::string& text) {
    const std::string temporary_path = path + ".tmp";
    {
        std::ofstream output(
            temporary_path,
            std::ios::out | std::ios::trunc | std::ios::binary);
        if (!output) {
            throw std::runtime_error(
                "failed to create temporary file: " + temporary_path);
        }
        output << text;
        output.flush();
        if (!output) {
            std::error_code ignored;
            std::filesystem::remove(temporary_path, ignored);
            throw std::runtime_error(
                "failed to write temporary file: " + temporary_path);
        }
    }

    std::error_code ec;
    std::filesystem::rename(temporary_path, path, ec);
    if (ec) {
        std::filesystem::remove(temporary_path, ec);
        throw std::runtime_error(
            "failed to replace file: " + path);
    }
}

/*
{
  "責務": { "RecordLine": "出力1行ぶんの記録。(game_id, ply) の key と JSON 1行を保持する（#209）" },
  "フィールド": {
    "key": "game_id と ply を @ で結んだ文字列（タブを含まないので保存行の区切りに使える）。局面の重複を見分けるために使う",
    "json": "relabel_record_to_json の1行"
  }
}
*/
struct RecordLine {
    std::string key;
    std::string json;
};

/*
{
  "責務": { "record_key": "記録の (game_id, ply) を重複判定用の key にする（#209）" },
  "引数": { "record": "key を作る記録" },
  "戻り値": { "string": "game_id と @ と ply の文字列" },
  "副作用": "なし"
}
*/
std::string record_key(const RelabelRecord& record) {
    return record.game_id + "@" + std::to_string(record.ply);
}

/*
{
  "責務": { "load_record_sidecar": "checkpoint と一緒に保存した記録の一覧を読む（#209）" },
  "処理": [
    "ファイルが無ければ空の一覧を返す（初回の run、または記録が無い場合）",
    "各行を key TAB json として読み、空行は読み飛ばす"
  ],
  "引数": { "path": "記録の一覧のファイル" },
  "戻り値": { "vector<RecordLine>": "保存されていた記録の一覧（書かれた順）" },
  "副作用": "ファイルを読むだけ",
  "エラー": "行の形式が不正（タブが無い）な時は std::runtime_error"
}
*/
std::vector<RecordLine> load_record_sidecar(
    const std::string& path) {
    std::vector<RecordLine> lines;
    std::ifstream input(path);
    if (!input) return lines;
    std::string text;
    while (std::getline(input, text)) {
        if (text.empty()) continue;
        const std::size_t tab = text.find('\t');
        if (tab == std::string::npos) {
            throw std::runtime_error(
                "record sidecar の形式が不正です: " + path);
        }
        lines.push_back(RecordLine{
            text.substr(0, tab),
            text.substr(tab + 1),
        });
    }
    return lines;
}

/*
{
  "責務": { "write_relabel_artifact_atomically": "relabel の結果を schema 検査の後に出力し、checkpoint 有効時は前回までの記録と合わせて残す（#209）" },
  "処理": [
    "今回の記録を validate_relabel_record_schema で検査し、違反があれば何も書かず例外を投げる",
    "checkpoint が再開（resumed）の時だけ、保存済みの記録を先に並べる。それ以外は空から始める",
    "今回の記録は、同じ (game_id, ply) の前の記録があればそれを置き換え、件数を replaced_records に数える（前の run の部分的な記録を、保存済みの結果を含む完成した記録に替える）",
    "出力先へ JSONL を、checkpoint 有効時は記録の保存先へ、それぞれ一時ファイル経由で置き換える"
  ],
  "引数": {
    "result": "書き出す relabel の結果",
    "output_path": "出力先のパス",
    "checkpoint_path": "checkpoint のパス。空なら記録の保存をしない",
    "replaced_records": "前の記録を置き換えた件数（呼び出し側が報告に使う）"
  },
  "戻り値": "なし",
  "副作用": "出力先と記録の保存先（checkpoint_path + .records.jsonl）を置き換える",
  "エラー": "schema 違反や書き込み・置き換えの失敗は std::runtime_error",
  "補足": [
    "途中で落ちても出力先には前回の完成した内容が残る",
    "途中で止まった局面は、前の run では一部の engine の記録になる。再開した run は保存済みの engine 結果を戻して完成した記録を作るため、それで置き換える（#209）"
  ]
}
*/
void write_relabel_artifact_atomically(
    const RelabelBatchResult& result,
    const std::string& output_path,
    const std::string& checkpoint_path,
    std::size_t& replaced_records) {
    for (const auto& record : result.records) {
        const auto violations =
            validate_relabel_record_schema(record);
        if (!violations.empty()) {
            throw std::runtime_error(
                "relabel record が schema に違反しています: " +
                violations.front());
        }
    }

    const bool keeps_records = !checkpoint_path.empty();
    const std::string sidecar_path =
        checkpoint_path + ".records.jsonl";
    std::vector<RecordLine> lines;
    if (keeps_records &&
        result.checkpoint_status == "resumed") {
        lines = load_record_sidecar(sidecar_path);
    }

    std::map<std::string, std::size_t> index_by_key;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        index_by_key[lines[i].key] = i;
    }
    replaced_records = 0;
    for (const auto& record : result.records) {
        const std::string key = record_key(record);
        RecordLine line{
            key,
            relabel_record_to_json(record),
        };
        const auto found = index_by_key.find(key);
        if (found != index_by_key.end()) {
            // 前の run の記録は一部の engine だけを持つことがある。今回の記録は保存済みの結果を含む完成したものなので替える
            lines[found->second] = std::move(line);
            ++replaced_records;
            continue;
        }
        index_by_key[key] = lines.size();
        lines.push_back(std::move(line));
    }

    std::string output_text;
    for (const auto& line : lines) {
        output_text += line.json;
        output_text += '\n';
    }
    write_text_atomically(output_path, output_text);

    if (keeps_records) {
        std::string sidecar_text;
        for (const auto& line : lines) {
            sidecar_text += line.key;
            sidecar_text += '\t';
            sidecar_text += line.json;
            sidecar_text += '\n';
        }
        write_text_atomically(sidecar_path, sidecar_text);
    }
}

int main(int argc, char** argv) {
    using namespace kadoka::othello;

    if (argc < 13) {
        print_usage();
        return 2;
    }

    try {
        const auto board_states =
            load_board_states(argv[1]);
        const auto original_labels =
            load_original_labels(argv[2]);
        const auto confidence =
            load_confidence(argv[3]);

        std::vector<RelabelInput> inputs;
        inputs.reserve(board_states.size());
        const std::string source_dataset_id =
            std::string(argv[5]) == "-"
                ? std::string{}
                : std::string(argv[5]);

        for (const auto& state : board_states) {
            const std::string key =
                key_for(state.game_id, state.ply);
            const auto confidence_it =
                confidence.find(key);
            if (confidence_it ==
                confidence.end()) {
                continue;
            }

            RelabelOriginalLabel before;
            const auto before_it =
                original_labels.find(key);
            if (before_it !=
                original_labels.end()) {
                before = before_it->second;
            }

            RelabelInput input;
            input.position =
                make_relabel_position(
                    state,
                    std::move(before),
                    source_dataset_id);
            input.confidence =
                confidence_it->second;
            inputs.push_back(std::move(input));
        }

        if (inputs.empty()) {
            throw std::runtime_error(
                "no BoardState rows matched confidence samples");
        }

        RelabelBudget budget;
        budget.max_positions =
            static_cast<std::size_t>(
                std::strtoull(
                    argv[6], nullptr, 10));
        budget.max_engine_calls =
            static_cast<std::size_t>(
                std::strtoull(
                    argv[7], nullptr, 10));
        budget.max_exact_nodes =
            std::strtoull(
                argv[8], nullptr, 10);
        budget.max_elapsed_ms =
            std::strtoull(
                argv[9], nullptr, 10);
        const std::string candidate_mode =
            argv[10];
        if (candidate_mode == "all") {
            budget.candidate_mode =
                RelabelCandidateMode::AllLegal;
        } else if (candidate_mode == "top-k") {
            budget.candidate_mode =
                RelabelCandidateMode::TopK;
        } else if (candidate_mode == "coverage") {
            budget.candidate_mode =
                RelabelCandidateMode::Coverage;
        } else {
            throw std::invalid_argument(
                "candidate mode must be all, top-k or coverage");
        }
        budget.top_k =
            static_cast<std::size_t>(
                std::strtoull(
                    argv[11], nullptr, 10));
        // coverage では <top-k> の引数を1局面あたりの候補上限（max_candidates）として使う
        budget.coverage_budget.max_candidates = budget.top_k;
        const std::uint64_t sampler_seed =
            std::strtoull(
                argv[12], nullptr, 10);

        std::vector<RelabelEngineSpec> engines;
        std::string checkpoint_path;
        constexpr std::string_view kCheckpointOption =
            "--checkpoint=";
        for (int i = 13; i < argc; ++i) {
            const std::string_view arg = argv[i];
            // --checkpoint= は引数の一覧の中でも受け付ける。エンジン指定ではない
            if (arg.substr(0, kCheckpointOption.size()) ==
                kCheckpointOption) {
                checkpoint_path = std::string(
                    arg.substr(kCheckpointOption.size()));
                if (checkpoint_path.empty()) {
                    throw std::invalid_argument(
                        "--checkpoint= の後にパスが必要です");
                }
                continue;
            }
            engines.push_back(
                parse_engine_spec(argv[i]));
        }
        if (!checkpoint_path.empty()) {
            budget.checkpoint.checkpoint_path =
                checkpoint_path;
            // CLI ではエンジン数の上限を、指定された engine の数にする
            const std::size_t engine_count =
                std::max<std::size_t>(1, engines.size());
            budget.checkpoint.position_limits.max_engines =
                engine_count;
            budget.checkpoint.run_limits.max_engines =
                engine_count;
        }

        BaselineConfidenceCalculator calculator;
        const RelabelBatchResult result =
            relabel_positions(
                inputs,
                engines,
                calculator,
                default_confidence_board_parameters(),
                default_relabel_board_parameters(),
                budget,
                sampler_seed);

        // 出力は schema を検査してから一時ファイル経由で置き換える（#209）。checkpoint 有効時は前回までの記録と合わせる
        std::size_t replaced_records = 0;
        write_relabel_artifact_atomically(
            result,
            argv[4],
            checkpoint_path,
            replaced_records);

        if (result.checkpoint_status != "disabled") {
            std::cout
                << "checkpoint_status="
                << result.checkpoint_status
                << " run_id=" << result.checkpoint_run_id
                << " skipped_work_items="
                << result.skipped_work_items
                << " completed_work_items="
                << result.completed_work_items
                << " budget_stop="
                << (result.budget_stop_reason.empty()
                        ? "none"
                        : result.budget_stop_reason)
                << " replaced_records=" << replaced_records
                << "\n";
        }

        std::cout
            << "matched_inputs=" << inputs.size()
            << " selected_positions="
            << result.selected_positions
            << " suppressed_inputs="
            << result.suppressed_inputs.size()
            << " records=" << result.records.size()
            << " engine_calls="
            << result.engine_calls
            << " exact_nodes="
            << result.exact_nodes
            << " engine_budget_exhausted="
            << (result.engine_budget_exhausted
                    ? "yes" : "no")
            << " exact_budget_exhausted="
            << (result.exact_node_budget_exhausted
                    ? "yes" : "no")
            << " elapsed_budget_exhausted="
            << (result.elapsed_budget_exhausted
                    ? "yes" : "no")
            << '\n';
    } catch (const std::exception& error) {
        std::cerr << "Relabel Tool error: "
                  << error.what() << '\n';
        return 1;
    }

    return 0;
}
