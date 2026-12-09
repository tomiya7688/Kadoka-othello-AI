#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::othello {

/*
{
  "責務": { "MetricDescriptor": "AI の指標1つの名前空間・単位・版と、家族をまたいで比べてよいかを表す（#413）" },
  "フィールド": {
    "ns": "名前空間（例: ai.time・ai.search）。空は不可",
    "name": "指標の名前（snake_case）。空は不可",
    "unit": "単位（例: us・nodes・plies）。空は不可",
    "version": "指標の定義の版。1 以上",
    "comparable_across_families": "探索の家族（family）が違っても比べてよいか"
  }
}
*/
struct MetricDescriptor {
    std::string ns;
    std::string name;
    std::string unit;
    std::uint32_t version{1};
    bool comparable_across_families{false};
};

/*
{
  "責務": { "metric_key": "指標の識別子（名前空間・名前・版）を canonical な文字列にする（#413）" },
  "戻り値": { "string": "例: ai.time.total_ai_think_us@v1" }
}
*/
[[nodiscard]] std::string metric_key(const MetricDescriptor& descriptor);

/*
{
  "責務": { "validate_metric_descriptor": "指標の宣言が、名前・単位・版の規則を満たすかを確かめる（#413）" },
  "処理": [
    "名前空間と名前と単位が空でないこと。名前は英小文字・数字・アンダースコアだけであること",
    "版が 1 以上であること"
  ],
  "引数": { "descriptor": "確かめる指標" },
  "エラー": { "invalid_argument": "どれかの規則を満たさない時" }
}
*/
void validate_metric_descriptor(const MetricDescriptor& descriptor);

/*
{
  "責務": { "comparability_problem": "2 つの指標の値を比べてよいかを判定し、比べられない理由を返す（#413）" },
  "処理": [
    "識別子（名前空間・名前）が違えば、そもそも別の指標として理由を返す",
    "単位が違えば理由を返す。版が違えば理由を返す",
    "家族が違い、どちらかが家族をまたいで比べられない指標なら理由を返す"
  ],
  "引数": {
    "lhs・rhs": "比べる 2 つの指標",
    "same_family": "2 つの値が同じ探索の家族から来たか"
  },
  "戻り値": { "string": "比べられるなら空。比べられない時は理由（report の警告に使う）" }
}
*/
[[nodiscard]] std::string comparability_problem(
    const MetricDescriptor& lhs,
    const MetricDescriptor& rhs,
    bool same_family);

/*
{
  "責務": { "builtin_metric_registry": "リーグの診断で使う指標の登録簿を返す（#413）" },
  "戻り値": { "vector<MetricDescriptor>": "名前空間・名前・単位・版が一意な指標の一覧" }
}
*/
[[nodiscard]] std::vector<MetricDescriptor> builtin_metric_registry();

/*
{
  "責務": { "comparison_warnings": "家族をまたぐ比較で使えない指標を、report に出す警告の文字列にする（#413）" },
  "処理": [
    "same_family が true なら警告は出さない",
    "家族をまたいで比べられない指標（comparable_across_families が false）ごとに、指標の識別子を含む警告を1つ返す"
  ],
  "引数": {
    "metrics": "report に載せる指標の並び",
    "same_family": "比較の対象が同じ探索の家族か"
  },
  "戻り値": { "vector<string>": "警告の並び。警告が無ければ空" }
}
*/
[[nodiscard]] std::vector<std::string> comparison_warnings(
    const std::vector<MetricDescriptor>& metrics,
    bool same_family);

/*
{
  "責務": { "league_metric_for_field": "リーグの対局記録の項目名（JSON の名前）から、登録簿の指標を引く（#413・既存の診断との対応）" },
  "引数": { "field": "リーグの対局記録の項目名（例: total_ai_think_us）" },
  "戻り値": { "optional<MetricDescriptor>": "対応する指標。登録が無い項目は空" }
}
*/
[[nodiscard]] std::optional<MetricDescriptor> league_metric_for_field(const std::string& field);

/*
{
  "責務": { "MetricReading": "指標の1つの測定値（登録簿の指標と、その値）（#413）" },
  "フィールド": {
    "descriptor": "測定した指標",
    "value": "測定値。有限で 0 以上であること（負・NaN・Inf は拒否する）"
  }
}
*/
struct MetricReading {
    MetricDescriptor descriptor;
    double value{0.0};
};

/*
{
  "責務": { "metric_report_lines": "測定値を、単位と警告つきの報告の行にする（#413・report の単位と警告）" },
  "処理": [
    "各測定値を確かめる（有限で 0 以上、指標の宣言が正しいこと）",
    "各行は '識別子 = 値 単位' の形で書く",
    "家族をまたぐ比較の警告（comparison_warnings）を、行の後ろに続けて書く"
  ],
  "引数": {
    "readings": "報告する測定値の並び",
    "same_family": "測定値が同じ探索の家族から来たか"
  },
  "戻り値": { "vector<string>": "報告の行" },
  "エラー": { "invalid_argument": "値が負・NaN・Inf の時、または指標の宣言が不正な時" }
}
*/
[[nodiscard]] std::vector<std::string> metric_report_lines(
    const std::vector<MetricReading>& readings,
    bool same_family);

}  // namespace kadoka::othello
