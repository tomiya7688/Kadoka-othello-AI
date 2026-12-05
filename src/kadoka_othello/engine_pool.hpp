#pragma once

#include <cstddef>
#include <exception>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>

#include "kadoka_othello/relabel.hpp"

namespace kadoka::othello {

/*
{
  "責務": { "EnginePoolStats": "engine pool の読み込み・再利用・失敗の回数を保持する（#204）" },
  "フィールド": {
    "loads": "package を実際に読み込んだ回数（key ごとに1回だけ増える）",
    "reuses": "読み込み済みの package を再利用した回数",
    "failures": "読み込みに失敗した key の数。失敗した key は再試行しない"
  }
}
*/
struct EnginePoolStats {
    std::size_t loads{};
    std::size_t reuses{};
    std::size_t failures{};
};

/*
{
  "責務": { "validate_relabel_engine_spec": "engine の metadata が有限で妥当かを検査する（#204）" },
  "処理": [
    "manifest_path が空でないことを確かめる",
    "rating が有限であることを確かめる",
    "rating_deviation が有限で正であることを確かめる（Glicko-2 の RD として扱えない値を拒否する）"
  ],
  "引数": { "spec": "検査する engine の指定" },
  "エラー": { "invalid_argument": "上記のいずれかを満たさない" },
  "副作用": "なし"
}
*/
void validate_relabel_engine_spec(const RelabelEngineSpec& spec);

/*
{
  "責務": { "EngineAdapterPool": "engine の package を key ごとに1回だけ読み込み、再利用する（#204）" },
  "処理": [
    "初回の acquire で loader を呼び、読み込んだ package を保持する",
    "同じ key の以後の acquire は保持している package を返す（局面ごとの再読込をしない）",
    "読み込みに失敗した key は失敗として記録し、以後は再試行せず失敗を返す。他の key には影響しない（失敗の隔離）"
  ],
  "型引数": { "Package": "読み込んだ package の型。移動できること" },
  "フィールド": {
    "loader_": "key から package を読み込む関数",
    "packages_": "読み込み済みの package。node を使うため返した参照は pool が生きている間有効",
    "failures_": "読み込みに失敗した key と理由",
    "stats_": "読み込み・再利用・失敗の回数"
  },
  "副作用": "loader を呼ぶ。読み込み済み・失敗の状態を変える",
  "補足": ["pool は relabel の1 run に1つ作り、局面ごとに作り直さない"]
}
*/
template <class Package>
class EngineAdapterPool {
public:
    using Loader = std::function<Package(const std::string& key)>;

    explicit EngineAdapterPool(Loader loader) : loader_(std::move(loader)) {}

    /*
    {
      "責務": { "try_acquire": "key の package を返す。読み込めない時は失敗を理由と共に返し、例外を投げない" },
      "処理": [
        "読み込み済みなら再利用として返す",
        "失敗済みの key なら、再試行せず記録した理由を返す",
        "未読込なら loader で読み込み、成功すれば保持して返す。失敗なら理由を記録する"
      ],
      "引数": {
        "key": "engine の識別子（manifest の id と version から作る）",
        "error": "失敗した時の理由の受け取り先"
      },
      "戻り値": { "Package*": "利用できる package。失敗時は nullptr" },
      "副作用": "未読込の key では loader を呼び、統計と状態を更新する"
    }
    */
    [[nodiscard]] Package* try_acquire(const std::string& key, std::string& error) {
        const auto loaded = packages_.find(key);
        if (loaded != packages_.end()) {
            ++stats_.reuses;
            return &loaded->second;
        }
        const auto failed = failures_.find(key);
        if (failed != failures_.end()) {
            error = failed->second;
            return nullptr;
        }
        try {
            auto inserted = packages_.emplace(key, loader_(key));
            ++stats_.loads;
            return &inserted.first->second;
        } catch (const std::exception& exception) {
            error = exception.what();
            failures_.emplace(key, error);
            ++stats_.failures;
            return nullptr;
        }
    }

    /*
    {
      "責務": { "stats": "読み込み・再利用・失敗の回数を返す" },
      "戻り値": { "EnginePoolStats": "現在の統計" }
    }
    */
    [[nodiscard]] EnginePoolStats stats() const noexcept { return stats_; }

private:
    Loader loader_;
    std::map<std::string, Package> packages_;
    std::map<std::string, std::string> failures_;
    EnginePoolStats stats_{};
};

}  // namespace kadoka::othello
