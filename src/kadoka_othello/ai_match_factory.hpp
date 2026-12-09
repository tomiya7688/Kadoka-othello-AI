#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "kadoka_othello/ai_instance_lifecycle.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "PackageDescriptor": "AI パッケージの不変の識別情報（識別名と fingerprint）。共有しても状態を持たない（#444）" },
  "フィールド": {
    "package_id": "パッケージの識別名。空は不可",
    "package_fingerprint": "パッケージの内容の fingerprint（fnv1a64:<16桁> など）。空は不可"
  },
  "補足": ["このヘッダの値は、対局の間で変えない。対局ごとの状態は AIMatchFactory が作る実体に持たせる"]
}
*/
struct PackageDescriptor {
    std::string package_id;
    std::string package_fingerprint;
};

/*
{
  "責務": { "AIMatchFactory": "パッケージから、対局ごとに別の AI の実体を作る。実体の状態は対局の間で共有しない（#444・#409）" },
  "処理": [
    "パッケージの識別情報を不変に保持する",
    "begin_match で、対局番号つきの一意な識別名の実体を作り、対局を始める",
    "実体の識別名は対局番号を含むので、同じパッケージでも対局ごとに別の実体になる"
  ],
  "補足": ["実体はパッケージの状態を引き継がない。状態は対局の境界で必ず区切られる（AIInstanceLifecycle）"]
}
*/
class AIMatchFactory {
public:
    /*
    {
      "責務": { "AIMatchFactory 初期化": "パッケージの識別情報を検査して保持する" },
      "引数": { "descriptor": "パッケージの識別情報" },
      "エラー": { "invalid_argument": "識別名または fingerprint が空の時" }
    }
    */
    explicit AIMatchFactory(PackageDescriptor descriptor);

    /*
    {
      "責務": { "begin_match": "対局番号つきの新しい実体を作り、対局を始める（#444）" },
      "処理": [
        "対局番号を進め、識別名を「パッケージ名#対局番号」にする",
        "実体を作り start_match で対局を始める（seed を記録する）"
      ],
      "引数": { "match_seed": "この対局の seed" },
      "戻り値": { "AIInstanceLifecycle": "対局中の実体" }
    }
    */
    [[nodiscard]] AIInstanceLifecycle begin_match(std::uint64_t match_seed);

    [[nodiscard]] const PackageDescriptor& descriptor() const noexcept { return descriptor_; }
    [[nodiscard]] std::uint64_t matches_started() const noexcept { return matches_started_; }

private:
    PackageDescriptor descriptor_;
    std::uint64_t matches_started_{0};
};

}  // namespace kadoka::othello
