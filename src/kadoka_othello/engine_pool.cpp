#include "kadoka_othello/engine_pool.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::othello {

void validate_relabel_engine_spec(const RelabelEngineSpec& spec) {
    // 空の manifest_path は読み込み先が無いため拒否する
    if (spec.manifest_path.empty()) {
        throw std::invalid_argument("relabel engine manifest_path must not be empty");
    }
    // 有限でない rating は順位付けを壊すため拒否する
    if (!std::isfinite(spec.rating)) {
        throw std::invalid_argument("relabel engine rating must be finite");
    }
    // RD は正の有限値だけを使う。0 以下や無限大は不確かさとして意味を持たない
    if (!std::isfinite(spec.rating_deviation) || spec.rating_deviation <= 0.0) {
        throw std::invalid_argument(
            "relabel engine rating_deviation must be finite and positive");
    }
}

}  // namespace kadoka::othello
