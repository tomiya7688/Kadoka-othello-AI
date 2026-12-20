#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "kadoka_othello/package.hpp"

namespace kadoka::othello {

struct AIPackageImportRequest {
    std::string source_path;
    std::string destination_directory;
    std::string id;
    std::string name;
    std::string version{"0.1.0"};
    AIPackageInterface interface_type{AIPackageInterface::ExternalProcess};
    std::vector<std::size_t> board_sizes{6, 8, 10};
    bool copy_source{true};
};

/*
{
  "責務": { "import_ai_package": "外部の AI 実体を package directory に manifest.json として宣言し、その manifest path を返す" },
  "処理": [
    "source の存在と通常ファイルであることを確かめる",
    "copy_source=true なら source を package directory へ copy し、entry は basename とする",
    "copy_source=false なら source をコピーせず、entry に絶対 path を書く",
    "manifest.json を書き、その path を返す"
  ],
  "引数": { "request": "import 元・先・id・名前・interface・copy_source などの要求" },
  "戻り値": { "manifest_path": "書き出した manifest.json の path" },
  "副作用": {
    "package directory": "作成し、copy_source=true の時のみ source を copy する",
    "manifest.json": "生成して上書きする"
  },
  "エラー": {
    "std::invalid_argument": "source・destination・id・name のいずれかが空",
    "std::runtime_error": "source が無い、通常ファイルでない、manifest を作れない"
  },
  "補足": [
    "copy_source=false の manifest は source の絶対 path に依存するため、package directory だけ移動すると解決できない",
    "copy_source=false で package 外の source を使う場合は、source の移動・削除・配布時に別途コピーが必要"
  ]
}
*/
[[nodiscard]] std::string import_ai_package(const AIPackageImportRequest& request);

}  // namespace kadoka::othello
