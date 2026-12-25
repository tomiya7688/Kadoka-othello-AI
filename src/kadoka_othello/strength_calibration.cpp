#include "kadoka_othello/strength_calibration.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "kadoka_othello/artifact_fingerprint.hpp"

namespace kadoka::othello::strength {
namespace {

/*
{
  "責務": { "ordered_names": "強さ帯 profile の名前を強い順に並べて持つ。校正結果の順序にも使う（#107）" },
  "戻り値": "deterministic・low・medium・high の一覧（強い順）",
  "副作用": "なし（初回呼び出しで静的な一覧を作る）",
  "エラー": "なし"
}
*/
const std::vector<std::string>& ordered_names() {
    static const std::vector<std::string> names = {"deterministic", "low", "medium", "high"};
    return names;
}

/*
{
  "責務": { "is_strength_profile": "名前が強さ帯 profile のいずれかかを確かめる（#107）" },
  "引数": { "name": "確かめる profile 名" },
  "戻り値": "強さ帯の名前なら true",
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_strength_profile(std::string_view name) {
    for (const std::string& known : ordered_names()) {
        if (known == name) return true;
    }
    return false;
}

/*
{
  "責務": { "is_valid_score": "得点が 0・0.5・1 のいずれかかを確かめる（#107）" },
  "処理": ["浮動小数の比較は厳密な値だけを認める"],
  "引数": { "score": "確かめる得点" },
  "戻り値": "0・0.5・1 のいずれかなら true",
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_valid_score(double score) {
    return score == 0.0 || score == 0.5 || score == 1.0;
}

/*
{
  "責務": { "is_valid_anchor": "基準の参加者の値が有限で、RD と σ が正かを確かめる（#107）" },
  "引数": { "anchor": "確かめる Glicko-2" },
  "戻り値": "有効なら true",
  "副作用": "なし",
  "エラー": "なし"
}
*/
bool is_valid_anchor(const Glicko2Rating& anchor) {
    return std::isfinite(anchor.rating) && std::isfinite(anchor.deviation) && anchor.deviation > 0.0 &&
           std::isfinite(anchor.volatility) && anchor.volatility > 0.0;
}

}  // namespace

std::vector<std::string> strength_profile_names() {
    return ordered_names();
}

std::vector<randomizer::RandomizerProfile> make_strength_profile_set() {
    std::vector<randomizer::RandomizerProfile> profiles;
    for (const std::string& name : ordered_names()) {
        randomizer::RandomizerProfile profile = randomizer::make_default_profile(name);
        randomizer::validate_profile(profile);
        profiles.push_back(profile);
    }
    return profiles;
}

std::string strength_profile_set_fingerprint(const std::vector<randomizer::RandomizerProfile>& profiles) {
    // 版・順序・各 profile の設定を区切り文字で連結する。区切りは profile_fingerprint に現れない文字にする
    std::string text = kStrengthProfileSetVersion;
    for (const randomizer::RandomizerProfile& profile : profiles) {
        text += "\n";
        text += randomizer::profile_fingerprint(profile);
    }
    return fingerprint_bytes(text);
}

std::vector<ProfileRatingEstimate> calibrate_profile_ratings(const std::vector<AnchorGame>& games,
                                                             const Glicko2Rating& anchor) {
    if (!is_valid_anchor(anchor)) {
        throw std::invalid_argument("基準の rating・RD・σ は有限で、RD と σ は正にしてください");
    }

    // profile ごとに基準との対局を集める。未知の名前・不正な得点はここで拒否する
    std::vector<std::vector<Glicko2Game>> per_profile(ordered_names().size());
    std::vector<ProfileRatingEstimate> estimates(ordered_names().size());
    for (std::size_t i = 0; i < ordered_names().size(); ++i) {
        estimates[i].profile_id = ordered_names()[i];
        estimates[i].profile_version = randomizer::make_default_profile(ordered_names()[i]).profile_version;
    }

    for (const AnchorGame& game : games) {
        if (!is_strength_profile(game.profile_id)) {
            throw std::invalid_argument("未知の強さ帯 profile です: " + game.profile_id);
        }
        if (!is_valid_score(game.profile_score)) {
            throw std::invalid_argument("得点は 0・0.5・1 のいずれかにしてください");
        }
        for (std::size_t i = 0; i < ordered_names().size(); ++i) {
            if (ordered_names()[i] != game.profile_id) continue;
            per_profile[i].push_back(Glicko2Game{anchor, game.profile_score});
            ProfileRatingEstimate& estimate = estimates[i];
            ++estimate.games;
            if (game.profile_score == 1.0) {
                ++estimate.wins;
            } else if (game.profile_score == 0.0) {
                ++estimate.losses;
            } else {
                ++estimate.draws;
            }
            break;
        }
    }

    // 各 profile を 1 つの rating period として更新する。対局がなければ初期値のまま RD が広がる
    for (std::size_t i = 0; i < estimates.size(); ++i) {
        estimates[i].rating = glicko2_update(Glicko2Rating{}, per_profile[i], kGlicko2DefaultTau);
    }
    return estimates;
}

}  // namespace kadoka::othello::strength
