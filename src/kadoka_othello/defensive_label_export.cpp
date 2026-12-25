#include "kadoka_othello/defensive_label_export.hpp"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "kadoka_othello/teacher_label.hpp"
#include "kadoka_othello/teacher_quality.hpp"

namespace kadoka::othello {

DefensiveLabelExport build_defensive_label_export(
    const std::vector<RelabelRecord>& records) {
    DefensiveLabelExport exported;
    for (const RelabelRecord& record : records) {
        // label_id は記録の位置を一意に表す。同じ対局の同じ手数は同じ ID になる
        const std::string label_id =
            "relabel:" + record.game_id + ":" + std::to_string(record.ply);
        const TeacherLabel label = build_teacher_label(record, label_id);

        // 候補が無い（T4）記録からは防御型ラベルを作れないので数えるだけにする
        if (label.quality == TeacherQuality::T4OutcomeOnly) {
            ++exported.skipped_t4;
            continue;
        }

        DefensiveLabelBuild built = build_defensive_label_rows(label);
        exported.skipped_without_regret += built.skipped_without_regret;
        for (DefensiveLabelRow& row : built.rows) {
            exported.rows.push_back(std::move(row));
        }
    }
    return exported;
}

void write_defensive_label_jsonl(
    const std::string& path,
    const std::vector<DefensiveLabelRow>& rows) {
    if (path.empty()) {
        throw std::invalid_argument("防御型ラベルの書き出し先が空です");
    }

    // 行の文字列を先に全部作る。検査に通らない行があれば、ファイルを作る前に拒否する
    std::string text;
    for (const DefensiveLabelRow& row : rows) {
        text += defensive_label_row_to_json(row);
        text += '\n';
    }

    const std::filesystem::path target(path);
    const std::filesystem::path temporary = path + ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        if (!out) {
            throw std::runtime_error("防御型ラベルの一時ファイルを作れません: " + temporary.string());
        }
        out << text;
        out.flush();
        if (!out) {
            throw std::runtime_error("防御型ラベルの一時ファイルへ書けません: " + temporary.string());
        }
    }

    std::error_code error;
    std::filesystem::rename(temporary, target, error);
    if (error) {
        std::filesystem::remove(temporary, error);
        throw std::runtime_error("防御型ラベルのファイルを置き換えられません: " + target.string());
    }
}

}  // namespace kadoka::othello
