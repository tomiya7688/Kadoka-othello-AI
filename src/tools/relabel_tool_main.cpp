#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

#include "kadoka_othello/cli_number.hpp"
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

/*
{
  "責務": { "next_nonempty_line": "空行を読み飛ばして次の1行を読む（#209）" },
  "引数": {
    "input": "読む入力",
    "line": "読んだ行を受け取る"
  },
  "戻り値": { "bool": "行を読めたら true。入力の終わりなら false" },
  "副作用": "入力を読み進める"
}
*/
bool next_nonempty_line(
    std::istream& input,
    std::string& line) {
    while (std::getline(input, line)) {
        if (!line.empty()) return true;
    }
    return false;
}

/*
{
  "責務": { "PairedStats": "BoardState と confidence の対応読みの集計を保持する（#209）" },
  "フィールド": {
    "rows": "訪問した（重複を除いた）対応の件数",
    "duplicates": "同じ対局で同じ ply が続いたため、重複として除外した件数"
  }
}
*/
struct PairedStats {
    std::size_t rows{};
    std::size_t duplicates{};
};

/*
{
  "責務": { "for_each_paired_input": "BoardState と confidence を1件ずつ対応させて読み、visitor へ渡す（#209 bounded memory）" },
  "処理": [
    "両方のファイルから空行を除いて1行ずつ読み、同じ位置の (game_id, ply) が一致することを確かめる。一致しなければ行番号つきで失敗する",
    "同じ対局の中で同じ ply が続いたら重複として数えて渡さない。ply が減ったら順序違いとして失敗する",
    "渡す順番の番号（0 始まり、重複を除く）を ordinal として visitor へ渡す"
  ],
  "引数": {
    "board_path": "BoardState JSONL のパス",
    "confidence_path": "confidence JSONL のパス",
    "visitor": "1件ずつ受け取る関数（ordinal・BoardState・confidence）"
  },
  "戻り値": { "PairedStats": "渡した件数と除外した重複の件数" },
  "副作用": "両方のファイルを先頭から読む",
  "エラー": "ファイルを開けない・行数が違う・対応や順序が不正な時は std::runtime_error",
  "補足": [
    "メモリは1行と直前の1件だけで決まり、局面数に比例しない",
    "離れた位置に戻る同じ対局は検出できない。選ばれた局面の中の重複は呼び出し側で検出する"
  ]
}
*/
template <typename Visitor>
PairedStats for_each_paired_input(
    const std::string& board_path,
    const std::string& confidence_path,
    Visitor&& visitor) {
    std::ifstream board_input(board_path);
    if (!board_input) {
        throw std::runtime_error(
            "failed to open BoardState JSONL: " + board_path);
    }
    std::ifstream confidence_input(confidence_path);
    if (!confidence_input) {
        throw std::runtime_error(
            "failed to open confidence JSONL: " + confidence_path);
    }

    PairedStats stats;
    std::string board_line;
    std::string confidence_line;
    std::size_t line_number = 0;
    bool has_previous = false;
    std::string previous_game_id;
    std::size_t previous_ply = 0;
    while (true) {
        const bool has_board =
            next_nonempty_line(board_input, board_line);
        const bool has_confidence =
            next_nonempty_line(confidence_input, confidence_line);
        if (!has_board || !has_confidence) {
            if (has_board != has_confidence) {
                throw std::runtime_error(
                    "BoardState と confidence の行数が一致しません");
            }
            break;
        }
        ++line_number;

        BoardStateRecord board =
            parse_board_state_record_json(board_line);
        ConfidenceSample sample =
            parse_confidence_sample_json(confidence_line);
        if (sample.game_id != board.game_id ||
            sample.ply != board.ply) {
            throw std::runtime_error(
                "confidence が BoardState と同じ順に並んでいません（行 " +
                std::to_string(line_number) + "）");
        }
        if (has_previous && board.game_id == previous_game_id) {
            if (board.ply == previous_ply) {
                ++stats.duplicates;
                continue;
            }
            if (board.ply < previous_ply) {
                throw std::runtime_error(
                    "同じ対局の ply が増えていません（行 " +
                    std::to_string(line_number) + "）");
            }
        }
        has_previous = true;
        previous_game_id = board.game_id;
        previous_ply = board.ply;

        visitor(stats.rows, std::move(board), std::move(sample));
        ++stats.rows;
    }
    return stats;
}

/*
{
  "責務": { "load_selected_original_labels": "選ばれた局面の元の着手（GameAux の accepted_move）だけを、1行ずつ読んで集める（#209）" },
  "処理": [
    "path が - なら何も読まない",
    "accepted_move の着手だけを対象にし、key（game_id#ply-1）が選ばれた局面と一致した時だけ labels へ入れる"
  ],
  "引数": {
    "path": "GameAux JSONL のパス（- なら読まない）",
    "position_by_key": "選ばれた局面の key（game_id#ply）から、選択の位置への対応",
    "labels": "選択の位置ごとの元の着手（同じ位置の要素へ書く）"
  },
  "戻り値": "なし",
  "副作用": "labels を書き換える",
  "エラー": "ファイルを開けない・行の形式が不正な時は std::runtime_error",
  "補足": ["メモリは選ばれた局面の数で決まり、GameAux の件数に比例しない"]
}
*/
void load_selected_original_labels(
    const std::string& path,
    const std::map<std::string, std::size_t>& position_by_key,
    std::vector<RelabelOriginalLabel>& labels) {
    if (path == "-") return;

    std::ifstream input(path);
    if (!input) {
        throw std::runtime_error(
            "failed to open GameAux JSONL: " + path);
    }

    std::string line;
    while (next_nonempty_line(input, line)) {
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
        const auto found = position_by_key.find(
            key_for(event.game_id, event.ply - 1));
        if (found == position_by_key.end()) continue;

        RelabelOriginalLabel label;
        label.selected_move = event.action->move;
        label.source = "game_aux:accepted_move";
        labels[found->second] = std::move(label);
    }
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
        // rating は有限の実数に限る。NaN・無限大は選択を不定にするため拒否する（#53）
        spec.rating = cli::parse_finite_double_strict(
            "engine rating", parts[1].c_str(), -1000000.0, 1000000.0);
    }
    if (parts.size() >= 3 && !parts[2].empty()) {
        spec.rating_deviation = cli::parse_finite_double_strict(
            "engine rating deviation", parts[2].c_str(), 0.0, 1000000.0);
    }
    if (parts.size() >= 4 && !parts[3].empty()) {
        spec.seed = cli::parse_unsigned_strict(
            "engine seed", parts[3].c_str(), 0, cli::kUnsignedMax);
    }
    if (parts.size() >= 5) {
        spec.search_config = parts[4];
    }
    return spec;
}

// --teacher-plan= の値（教師レベルと任意の見込み）を計画の設定へ読む（#205）
/*
{
  "責務": { "parse_teacher_plan_option": "--teacher-plan= の値を計画の設定（RelabelTeacherPlanPolicy）へ読む" },
  "処理": [
    "先頭の要素を要求する教師レベル（T0〜T4）として読む",
    "残りの要素を key=value として読む。negatives（負例の数）、nodes-per-call、elapsed-ms-per-call、exact-nodes の4つを受け付ける",
    "1局面の上限は既定値（kDefaultPosition*）にし、engine の数だけを上限にする。run 全体の上限は別の引数で既に与えられている",
    "未知の key・不正な数値・未知の教師レベルは拒否する"
  ],
  "引数": {
    "value": "--teacher-plan= の後ろの文字列（例: T2,negatives=2）",
    "engine_count": "評価に使う engine の数（1局面の engine 数の上限に使う）"
  },
  "戻り値": { "RelabelTeacherPlanPolicy": "計画の設定" },
  "エラー": { "std::invalid_argument": "教師レベルが T0〜T4 以外、key が未知、数値が不正、または値が空の時" },
  "副作用": "なし"
}
*/
RelabelTeacherPlanPolicy parse_teacher_plan_option(
    const std::string& value,
    std::size_t engine_count) {
    const auto parts = split(value, ',');
    if (parts.empty() || parts[0].empty()) {
        throw std::invalid_argument("--teacher-plan= requires a teacher level (T0-T4)");
    }
    RelabelTeacherPlanPolicy policy;
    const std::string& level = parts[0];
    if (level == "T0") {
        policy.requested_level = TeacherQuality::T0Exact;
    } else if (level == "T1") {
        policy.requested_level = TeacherQuality::T1StrongDeterministic;
    } else if (level == "T2") {
        policy.requested_level = TeacherQuality::T2StrongEnsemble;
    } else if (level == "T3") {
        policy.requested_level = TeacherQuality::T3SingleEngine;
    } else if (level == "T4") {
        policy.requested_level = TeacherQuality::T4OutcomeOnly;
    } else {
        throw std::invalid_argument("teacher level must be T0, T1, T2, T3 or T4");
    }
    // 1局面の上限は既定値。engine の数だけは、指定された engine の数に合わせる
    policy.limits.max_engines = std::max<std::size_t>(1, engine_count);

    for (std::size_t i = 1; i < parts.size(); ++i) {
        const std::size_t equal = parts[i].find('=');
        if (equal == std::string::npos || equal == 0 || equal + 1 == parts[i].size()) {
            throw std::invalid_argument("--teacher-plan= options must be key=value: " + parts[i]);
        }
        const std::string key = parts[i].substr(0, equal);
        const std::string number = parts[i].substr(equal + 1);
        // 数値は厳密に parse する。0 は予算として無効なので、件数の negatives 以外は 1 以上に限る（#53）
        if (key == "negatives") {
            policy.negative_count = cli::parse_size_strict(
                "--teacher-plan= negatives", number.c_str(), 0, cli::kSizeMax);
        } else if (key == "nodes-per-call") {
            policy.nodes_per_engine_call = cli::parse_unsigned_strict(
                "--teacher-plan= nodes-per-call", number.c_str(), 1, cli::kUnsignedMax);
        } else if (key == "elapsed-ms-per-call") {
            policy.elapsed_ms_per_engine_call = cli::parse_unsigned_strict(
                "--teacher-plan= elapsed-ms-per-call", number.c_str(), 1, cli::kUnsignedMax);
        } else if (key == "exact-nodes") {
            policy.exact_nodes_estimate = cli::parse_unsigned_strict(
                "--teacher-plan= exact-nodes", number.c_str(), 1, cli::kUnsignedMax);
        } else {
            throw std::invalid_argument("unknown --teacher-plan= option: " + key);
        }
    }
    return policy;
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
        << "[--teacher-plan=<T0|T1|T2|T3|T4>[,negatives=N][,nodes-per-call=N][,elapsed-ms-per-call=N][,exact-nodes=N]] "
        << "[manifest[,rating,rd,seed,search-config] ...]\n"
        << "  --checkpoint=<path> は中断再開を有効にする（既定は無効）。"
        << "既存の checkpoint は再開に使い、完了済みの work item は再実行しない\n"
        << "  --teacher-plan=<level> は計画（教師レベル・候補モード・予算）を局面ごとに決める。"
        << "指定時は <all|top-k|coverage> と <top-k> の候補指定を使わず、engine を1つ以上指定すること。"
        << "checkpoint と併用できる\n"
        << "  BoardState と confidence は同じ順・同じ数で並んでいること（1件ずつ対応させて読む）\n";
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
    "key": "game_id と ply を @ で結んだ文字列（タブを含まないので保存行の区切りに使える）。局面の重複を見分けるため使う",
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
  "責務": { "write_relabel_artifact_atomically": "relabel の結果を schema 検査の後に出力し、checkpoint 有効時は前回までの記録と合わせる（#209）" },
  "処理": [
    "今回の記録を validate_relabel_record_schema で検査し、違反があれば何も書かず例外を投げる",
    "checkpoint が再開（resumed）の時だけ、保存済みの記録を先に並べる。それ以外は空から始める",
    "今回の記録は、同じ (game_id, ply) の前の記録があればそれを置き換え、件数を replaced_records に数える",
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
    "途中で止まった局面は、前の run では一部の engine の記録になる。再開した run は保存済みの engine 結果を戻して完成させる"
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
            // 前の run の記録は一部の engine だけを持つことがある。今回の記録は保存済みの結果を含む完成したものなので置き換える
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

/*
{
  "責務": { "main": "relabel CLI を実行する。入力を1件ずつ読み、選ばれた局面だけを教師に変換して出力する（#209 bounded memory）" },
  "処理": [
    "BoardState と confidence を1件ずつ対応させて数え、件数に応じた監査と上限の値を決める",
    "同じ読み方で再評価計画器へ1件ずつ渡し、選ばれた局面の番号と計画を得る",
    "GameAux を1回読み、選ばれた局面の元の着手だけを集める。BoardState と confidence をもう一度読み、選ばれた局面を集める",
    "選ばれた局面だけを relabel_selected_positions へ渡し、記録を schema 検査の後に書き出す"
  ],
  "引数": { "argc・argv": "CLI の引数（使い方は print_usage を参照）" },
  "戻り値": { "int": "成功は 0。使い方の誤りは 2、実行の失敗は 1" },
  "副作用": "出力先と（checkpoint 有効時は）checkpoint・記録の保存先を書き換える",
  "補足": ["メモリは選ばれた局面の数と計画器の保持量で決まり、入力の局面数に比例しない"]
}
*/
int main(int argc, char** argv) {
    using namespace kadoka::othello;

    if (argc < 13) {
        print_usage();
        return 2;
    }

    try {
        const std::string board_path = argv[1];
        const std::string aux_path = argv[2];
        const std::string confidence_path = argv[3];
        const std::string output_path = argv[4];
        const std::string source_dataset_id =
            std::string(argv[5]) == "-"
                ? std::string{}
                : std::string(argv[5]);

        // 予算の数値は厳密に parse する。0 や負数・文字混じりは予算として無効なので拒否する（#53）
        RelabelBudget budget;
        budget.max_positions = cli::parse_size_strict(
            "max-positions", argv[6], 1, cli::kSizeMax);
        budget.max_engine_calls = cli::parse_size_strict(
            "max-engine-calls", argv[7], 1, cli::kSizeMax);
        budget.max_exact_nodes = cli::parse_unsigned_strict(
            "max-exact-nodes", argv[8], 1, cli::kUnsignedMax);
        budget.max_elapsed_ms = cli::parse_unsigned_strict(
            "max-elapsed-ms", argv[9], 1, cli::kUnsignedMax);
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
        budget.top_k = cli::parse_size_strict(
            "top-k", argv[11], 1, cli::kSizeMax);
        // coverage では <top-k> の引数を1局面あたりの候補上限（max_candidates）として使う
        budget.coverage_budget.max_candidates = budget.top_k;
        const std::uint64_t sampler_seed = cli::parse_unsigned_strict(
            "sampler-seed", argv[12], 0, cli::kUnsignedMax);

        std::vector<RelabelEngineSpec> engines;
        std::string checkpoint_path;
        std::optional<std::string> teacher_plan_value;
        constexpr std::string_view kCheckpointOption =
            "--checkpoint=";
        constexpr std::string_view kTeacherPlanOption =
            "--teacher-plan=";
        for (int i = 13; i < argc; ++i) {
            const std::string_view arg = argv[i];
            // --teacher-plan= も引数の一覧の中で受け付ける。エンジン指定ではない（#205）
            if (arg.substr(0, kTeacherPlanOption.size()) ==
                kTeacherPlanOption) {
                teacher_plan_value = std::string(
                    arg.substr(kTeacherPlanOption.size()));
                if (teacher_plan_value->empty()) {
                    throw std::invalid_argument(
                        "--teacher-plan= の後に教師レベルが必要です");
                }
                continue;
            }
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
        if (teacher_plan_value) {
            budget.teacher_plan = parse_teacher_plan_option(
                *teacher_plan_value,
                engines.size());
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

        // 1. 件数を数える。同時に、各行が有効な入力かを検査する（全件は持たない）
        const auto counted = for_each_paired_input(
            board_path,
            confidence_path,
            [&source_dataset_id](
                std::size_t,
                BoardStateRecord&& board,
                ConfidenceSample&& sample) {
                RelabelInput input;
                input.position = make_relabel_position(
                    board,
                    RelabelOriginalLabel{},
                    source_dataset_id);
                input.confidence = std::move(sample);
                check_relabel_input(input);
            });
        if (counted.rows == 0) {
            throw std::runtime_error(
                "no BoardState rows matched confidence samples");
        }

        // 2. 再評価の選択を、1件ずつ計画器へ渡して決める。監査の上限は件数に合わせる（従来どおり）
        BaselineConfidenceCalculator calculator;
        ReanalysisBudget reanalysis_budget;
        reanalysis_budget.max_samples =
            std::min(budget.max_positions, counted.rows);
        reanalysis_budget.quota = budget.reanalysis_quota;
        // 旧方式の監査は順位の全体から乱数の並びが決まるため、順位の上位が選択を覆うまで倍にして読み直す（#50）
        ReanalysisPlan plan;
        std::size_t prefix_limit = 0;
        for (;;) {
            ReanalysisStreamPlanner planner(
                calculator,
                default_confidence_board_parameters(),
                budget.reanalysis_policy,
                reanalysis_budget,
                sampler_seed,
                prefix_limit);
            for_each_paired_input(
                board_path,
                confidence_path,
                [&planner, &source_dataset_id](
                    std::size_t,
                    BoardStateRecord&&,
                    ConfidenceSample&& sample) {
                    ReanalysisInput item;
                    // 来歴に使う source が無い入力は、まとめて既定の source として扱う
                    item.source_id = source_dataset_id.empty()
                        ? std::string("unspecified")
                        : source_dataset_id;
                    item.sample = std::move(sample);
                    item.compute_cost = 1.0;
                    planner.add(item);
                });
            bool walk_complete = false;
            plan = planner.finish(&walk_complete);
            if (walk_complete) break;
            prefix_limit = planner.prefix_limit() * 2;
        }
        const std::string reanalysis_plan_json =
            reanalysis_plan_to_json(plan);

        // 3. 選ばれた局面の番号を、選択の位置へ対応させる。同じ局面が離れて2回選ばれたら失敗する
        std::vector<std::size_t> ordinals;
        std::vector<ReanalysisSelection> selections;
        std::map<std::string, std::size_t> position_by_key;
        std::unordered_map<std::size_t, std::size_t> position_by_ordinal;
        ordinals.reserve(plan.items.size());
        selections.reserve(plan.items.size());
        for (std::size_t k = 0; k < plan.items.size(); ++k) {
            const ReanalysisPlanItem& item = plan.items[k];
            ReanalysisSelection selection;
            selection.sample_index = k;
            selection.estimate = item.estimate;
            selection.random_audit =
                item.stage == ReanalysisStage::kRandomAudit;
            selections.push_back(selection);
            ordinals.push_back(item.input_index);
            const std::string key =
                key_for(item.game_id, item.ply);
            if (!position_by_key.emplace(key, k).second) {
                throw std::runtime_error(
                    "同じ局面（game_id と ply）が離れた位置に2件あります: " + key);
            }
            position_by_ordinal.emplace(item.input_index, k);
        }

        // 4. 選ばれた局面の元の着手を GameAux から、BoardState と confidence を再度読んで選ばれた局面を集める
        std::vector<RelabelOriginalLabel> labels(plan.items.size());
        load_selected_original_labels(
            aux_path,
            position_by_key,
            labels);
        std::vector<RelabelInput> selected_inputs(plan.items.size());
        std::size_t filled = 0;
        for_each_paired_input(
            board_path,
            confidence_path,
            [&](std::size_t ordinal,
                BoardStateRecord&& board,
                ConfidenceSample&& sample) {
                const auto found = position_by_ordinal.find(ordinal);
                if (found == position_by_ordinal.end()) return;
                const std::size_t k = found->second;
                RelabelInput input;
                input.position = make_relabel_position(
                    board,
                    labels[k],
                    source_dataset_id);
                input.confidence = std::move(sample);
                selected_inputs[k] = std::move(input);
                ++filled;
            });
        if (filled != plan.items.size()) {
            throw std::runtime_error(
                "選ばれた局面を入力から読み戻せませんでした");
        }

        // 5. 選ばれた局面だけを実行する（checkpoint・engine・exact・記録）
        const RelabelBatchResult result =
            relabel_selected_positions(
                selected_inputs,
                ordinals,
                selections,
                {},
                reanalysis_plan_json,
                calculator.id(),
                engines,
                default_relabel_board_parameters(),
                budget,
                sampler_seed);

        // 出力は schema を検査してから一時ファイル経由で置き換える（#209）。checkpoint 有効時は前回までの記録と合わせる
        std::size_t replaced_records = 0;
        write_relabel_artifact_atomically(
            result,
            output_path,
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
            << "matched_inputs=" << counted.rows + counted.duplicates
            << " selected_positions="
            << result.selected_positions
            << " suppressed_inputs=" << counted.duplicates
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
