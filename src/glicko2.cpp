#include "kadoka_othello/glicko2.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::othello {
namespace {

// 公式の尺度変換の定数。rating = 173.7178 μ + 1500
constexpr double kScale = 173.7178;
constexpr double kCenter = 1500.0;
// 反復法の収束判定（公式の推奨値）
constexpr double kConvergence = 0.000001;
// 反復法の上限。通常は数十回で収束するため、暴走の防止に使う
constexpr int kMaxIterations = 1000;

/*
{
  "責務": { "require_finite_rating": "rating・RD・σ が有限で、RD と σ が正であることを確かめる" },
  "引数": {
    "value": "検査する値",
    "name": "例外メッセージに出す名前（player や opponent）"
  },
  "副作用": "なし",
  "エラー": "条件を満たさない時は std::invalid_argument"
}
*/
void require_finite_rating(const Glicko2Rating& value, const char* name) {
    if (!std::isfinite(value.rating) || !std::isfinite(value.deviation) || value.deviation <= 0.0 ||
        !std::isfinite(value.volatility) || value.volatility <= 0.0) {
        throw std::invalid_argument(std::string("glicko2 ") + name +
                                    " must have finite rating and positive deviation and volatility");
    }
}

/*
{
  "責務": { "reduction_factor": "公式の g(φ) を返す。相手の RD が大きいほど、その対局の重みを小さくする" },
  "引数": { "phi": "相手の RD（スケール後）" },
  "戻り値": "g(φ)"
}
*/
double reduction_factor(double phi) noexcept {
    const double pi = 3.14159265358979323846;
    return 1.0 / std::sqrt(1.0 + 3.0 * phi * phi / (pi * pi));
}

/*
{
  "責務": { "expected_score": "公式の期待得点 E(μ, μj, φj) を返す" },
  "引数": {
    "mu": "自分の μ",
    "mu_opponent": "相手の μj",
    "phi_opponent": "相手の φj"
  },
  "戻り値": "期待得点（0 から 1）"
}
*/
double expected_score(double mu, double mu_opponent, double phi_opponent) noexcept {
    return 1.0 / (1.0 + std::exp(-reduction_factor(phi_opponent) * (mu - mu_opponent)));
}

/*
{
  "責務": { "next_volatility": "σ' を反復法で求める（公式の Step 5）" },
  "処理": [
    "f(x) の根を区間 [a - kτ, A] から挟み込み、二分法に近い方法で求める",
    "根が収束したら σ' = exp(A / 2) を返す"
  ],
  "引数": {
    "phi": "更新前の RD（スケール後）",
    "sigma": "更新前の volatility",
    "delta": "Δ",
    "variance": "v",
    "tau": "系の定数 τ"
  },
  "戻り値": "新しい volatility σ'",
  "エラー": "反復が収束しない時は std::runtime_error",
  "補足": ["f(x) は公式の定義どおり。値の符号だけを使うため、値の大きさの誤差に強い"]
}
*/
double next_volatility(double phi, double sigma, double delta, double variance, double tau) {
    const double a = std::log(sigma * sigma);
    const double phi2 = phi * phi;
    const double delta2 = delta * delta;
    const auto f = [&](double x) {
        const double ex = std::exp(x);
        const double denominator = phi2 + variance + ex;
        return ex * (delta2 - phi2 - variance - ex) / (2.0 * denominator * denominator) - (x - a) / (tau * tau);
    };

    double A = a;
    double B = 0.0;
    if (delta2 > phi2 + variance) {
        B = std::log(delta2 - phi2 - variance);
    } else {
        int k = 1;
        while (f(a - k * tau) < 0.0) {
            ++k;
            if (k > kMaxIterations) {
                throw std::runtime_error("glicko2 volatility bracket did not converge");
            }
        }
        B = a - k * tau;
    }

    double fA = f(A);
    double fB = f(B);
    int iterations = 0;
    while (std::fabs(B - A) > kConvergence) {
        if (++iterations > kMaxIterations) {
            throw std::runtime_error("glicko2 volatility iteration did not converge");
        }
        const double C = A + (A - B) * fA / (fB - fA);
        const double fC = f(C);
        if (fC * fB <= 0.0) {
            A = B;
            fA = fB;
        } else {
            fA /= 2.0;
        }
        B = C;
        fB = fC;
    }
    return std::exp(A / 2.0);
}

} // namespace

Glicko2Rating glicko2_update(const Glicko2Rating& player, const std::vector<Glicko2Game>& games, double tau) {
    require_finite_rating(player, "player");
    if (!std::isfinite(tau) || tau <= 0.0) {
        throw std::invalid_argument("glicko2 tau must be finite and positive");
    }
    for (const Glicko2Game& game : games) {
        require_finite_rating(game.opponent, "opponent");
        if (!std::isfinite(game.score) || game.score < 0.0 || game.score > 1.0) {
            throw std::invalid_argument("glicko2 score must be within [0, 1]");
        }
    }

    // 公式の尺度（μ・φ）に変換する
    const double mu = (player.rating - kCenter) / kScale;
    const double phi = player.deviation / kScale;
    const double sigma = player.volatility;

    if (games.empty()) {
        // 対局の無い period では rating を変えず、RD だけを広げる
        const double phi_star = std::sqrt(phi * phi + sigma * sigma);
        Glicko2Rating idle = player;
        idle.deviation = phi_star * kScale;
        return idle;
    }

    double variance_inverse = 0.0;
    double delta_sum = 0.0;
    for (const Glicko2Game& game : games) {
        const double mu_j = (game.opponent.rating - kCenter) / kScale;
        const double phi_j = game.opponent.deviation / kScale;
        const double g = reduction_factor(phi_j);
        const double e = expected_score(mu, mu_j, phi_j);
        variance_inverse += g * g * e * (1.0 - e);
        delta_sum += g * (game.score - e);
    }
    const double variance = 1.0 / variance_inverse;
    const double delta = variance * delta_sum;

    const double sigma_prime = next_volatility(phi, sigma, delta, variance, tau);
    const double phi_star = std::sqrt(phi * phi + sigma_prime * sigma_prime);
    const double phi_prime = 1.0 / std::sqrt(1.0 / (phi_star * phi_star) + 1.0 / variance);
    const double mu_prime = mu + phi_prime * phi_prime * delta_sum;

    Glicko2Rating next;
    next.rating = kScale * mu_prime + kCenter;
    next.deviation = kScale * phi_prime;
    next.volatility = sigma_prime;
    if (!std::isfinite(next.rating) || !std::isfinite(next.deviation) || !std::isfinite(next.volatility) ||
        next.deviation <= 0.0 || next.volatility <= 0.0) {
        throw std::runtime_error("glicko2 update produced a non-finite value");
    }
    return next;
}

} // namespace kadoka::othello
