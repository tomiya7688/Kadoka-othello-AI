#include "kadoka_othello/teacher_label_dataset.hpp"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace kadoka::othello {
namespace {

namespace fs = std::filesystem;

/*
{
  "責務": { "unique_game_ids_of_side": "指定した側のラベルの game_id を、入力の順に重複なく集める" },
  "処理": ["side が一致するラベルを順に見て、未登録の game_id を末尾に足す"],
  "引数": {
    "labels": "全ラベル",
    "sides": "labels と同じ順の側",
    "side": "集める側"
  },
  "戻り値": { "std::vector<std::string>": "重複の無い game_id の列" },
  "副作用": "なし"
}
*/
std::vector<std::string> unique_game_ids_of_side(
    const std::vector<TeacherLabel>& labels,
    const std::vector<FamilySplitSide>& sides,
    FamilySplitSide side) {
    std::vector<std::string> game_ids;
    for (std::size_t index = 0; index < labels.size(); ++index) {
        if (sides[index] != side) continue;
        const std::string& game_id = labels[index].game_id;
        if (std::find(game_ids.begin(), game_ids.end(), game_id) == game_ids.end()) {
            game_ids.push_back(game_id);
        }
    }
    return game_ids;
}

/*
{
  "責務": { "teacher_label_dataset_file_names": "派生 Entry の dataset_id から、書き出すファイル名の一式を決める" },
  "処理": ["train・validation の JSON Lines、分割の記録、派生 Entry の JSON Lines の名前を作る"],
  "引数": {
    "train_dataset_id": "train 側の dataset_id",
    "validation_dataset_id": "validation 側の dataset_id"
  },
  "戻り値": { "std::vector<std::string>": "[train の JSON Lines, validation の JSON Lines, 分割の記録, 派生 Entry の JSON Lines] の順" },
  "副作用": "なし"
}
*/
std::vector<std::string> teacher_label_dataset_file_names(
    const std::string& train_dataset_id,
    const std::string& validation_dataset_id) {
    return {
        train_dataset_id + kTeacherLabelRowsSuffix,
        validation_dataset_id + kTeacherLabelRowsSuffix,
        train_dataset_id + kTeacherLabelManifestSuffix,
        train_dataset_id + kTeacherLabelEntriesSuffix,
    };
}

}  // namespace

TeacherLabelDatasetEntries make_family_split_teacher_datasets(
    const DatasetEntry& parent,
    std::string train_dataset_id,
    std::string validation_dataset_id,
    std::string teacher_run_id,
    std::string created_at,
    const std::vector<TeacherLabel>& labels,
    const FamilySplitRule& rule) {
    if (labels.empty()) {
        throw std::invalid_argument("cannot create teacher label Dataset from empty labels");
    }
    if (train_dataset_id.empty() || validation_dataset_id.empty()) {
        throw std::invalid_argument("teacher label Dataset id must not be empty");
    }
    if (train_dataset_id == validation_dataset_id) {
        throw std::invalid_argument("train and validation Dataset ids must differ");
    }
    if (teacher_run_id.empty()) {
        throw std::invalid_argument("teacher_run_id must not be empty");
    }

    // 分割と跨がり検査は内部で行い、跨がりや family_id の欠落があればここで例外になる
    TeacherLabelSplitArtifact artifact = build_family_split_teacher_artifact(labels, rule);
    const std::vector<FamilySplitSide> sides = assign_teacher_label_splits(labels, rule);

    const std::vector<std::string> train_games =
        unique_game_ids_of_side(labels, sides, FamilySplitSide::Train);
    const std::vector<std::string> validation_games =
        unique_game_ids_of_side(labels, sides, FamilySplitSide::Validation);
    if (train_games.empty() || validation_games.empty()) {
        throw std::invalid_argument(
            "train and validation sides must each have at least one game (add more families)");
    }

    DatasetEntry train = derive_dataset(
        parent,
        train_dataset_id,
        kTeacherLabelDerivationTag,
        DatasetUsage::Training,
        created_at,
        train_games);
    DatasetEntry validation = derive_dataset(
        parent,
        validation_dataset_id,
        kTeacherLabelDerivationTag,
        DatasetUsage::Validation,
        created_at,
        validation_games);

    // 両側の派生 Entry に、同じ run と分割の記録を残す
    const std::string run_line =
        "run=" + teacher_run_id +
        ";format=kadoka.teacher_label.v1" +
        ";labels=" + std::to_string(labels.size());
    for (DatasetEntry* entry : {&train, &validation}) {
        entry->provenance.relabel_history.push_back(run_line);
        entry->provenance.relabel_history.push_back(artifact.relabel_history_line);
    }

    // 書き出すファイル名を artifacts へ入れる（側ごとの JSON Lines・分割の記録・派生 Entry の JSON Lines）
    const std::vector<std::string> names =
        teacher_label_dataset_file_names(train.dataset_id, validation.dataset_id);
    train.artifacts.push_back(names[0]);
    train.artifacts.push_back(names[2]);
    train.artifacts.push_back(names[3]);
    validation.artifacts.push_back(names[1]);
    validation.artifacts.push_back(names[2]);
    validation.artifacts.push_back(names[3]);

    TeacherLabelDatasetEntries result;
    result.train = std::move(train);
    result.validation = std::move(validation);
    result.artifact = std::move(artifact);
    return result;
}

void write_family_split_teacher_datasets(
    const std::string& directory,
    const TeacherLabelDatasetEntries& entries) {
    if (directory.empty()) {
        throw std::invalid_argument("teacher label Dataset directory must not be empty");
    }

    const std::vector<std::string> names =
        teacher_label_dataset_file_names(entries.train.dataset_id, entries.validation.dataset_id);
    const fs::path base(directory);

    // 書き出す内容を先に揃える（順序は names と同じ）
    const std::vector<std::string> contents = {
        entries.artifact.train_jsonl,
        entries.artifact.validation_jsonl,
        entries.artifact.split_manifest + "\n",
        dataset_entry_to_json(entries.train) + "\n" + dataset_entry_to_json(entries.validation) + "\n",
    };

    // 既存のファイルは上書きしない
    for (const std::string& name : names) {
        if (fs::exists(base / name)) {
            throw std::runtime_error("teacher label Dataset file already exists: " + name);
        }
    }

    std::error_code ec;
    fs::create_directories(base, ec);
    if (ec) {
        throw std::runtime_error("failed to create directory: " + directory);
    }

    // すべての一時ファイルを書いてから、まとめて正式な名前へ置き換える
    std::vector<fs::path> temporaries;
    auto discard_temporaries = [&temporaries]() {
        std::error_code ignored;
        for (const fs::path& temporary : temporaries) {
            fs::remove(temporary, ignored);
        }
    };
    try {
        for (std::size_t index = 0; index < names.size(); ++index) {
            const fs::path temporary = base / (names[index] + ".tmp");
            temporaries.push_back(temporary);
            std::ofstream output(temporary, std::ios::out | std::ios::trunc | std::ios::binary);
            if (!output) {
                throw std::runtime_error("failed to create temporary file: " + temporary.string());
            }
            output << contents[index];
            output.flush();
            if (!output) {
                throw std::runtime_error("failed to write temporary file: " + temporary.string());
            }
        }
    } catch (...) {
        discard_temporaries();
        throw;
    }

    for (std::size_t index = 0; index < names.size(); ++index) {
        fs::rename(temporaries[index], base / names[index], ec);
        if (ec) {
            discard_temporaries();
            throw std::runtime_error("failed to replace file: " + names[index]);
        }
    }
}

}  // namespace kadoka::othello
