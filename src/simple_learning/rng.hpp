#pragma once

#include <cstddef>
#include <cstdint>

namespace kadoka::othello::simple_learning {

/*
{
  "責務": { "SplitMix64": "処理系の分布実装に依らない、決定的な 64bit 乱数を作る（#313）" },
  "フィールド": { "state": "内部状態（seed から始まり、呼び出しごとに進む）" },
  "補足": "std::uniform_real_distribution などは処理系で結果が違うため使わない"
}
*/
struct SplitMix64 {
    std::uint64_t state{0};

    // 次の 64bit の値を返し、内部状態を進める
/*
{
  "責務": {
    "next": "次の 64bit の値を返し、内部状態を進める（#313）"
  },
  "戻り値": {
    "uint64": "次の乱数"
  }
}
*/
    [[nodiscard]] std::uint64_t next() noexcept {
        // 定数は SplitMix64 の標準値（加算と三回の xor-shift-multiply）
        state += 0x9E3779B97F4A7C15ULL;
        std::uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }

    // [0, 1) の一様な double を返す（上位 53bit を使う）
/*
{
  "責務": {
    "next_unit": "[0, 1) の一様な double を返す（#313）"
  },
  "戻り値": {
    "double": "上位 53bit から作った値"
  }
}
*/
    [[nodiscard]] double next_unit() noexcept {
        return static_cast<double>(next() >> 11) * (1.0 / 9007199254740992.0);
    }

    // [0, bound) の一様な添字を返す。bound は 1 以上であること
/*
{
  "責務": {
    "next_index": "[0, bound) の一様な添字を返す（#313）"
  },
  "引数": {
    "bound": "1 以上の上限"
  },
  "戻り値": {
    "size_t": "添字",
    "補足": [
      "剰余を使うため、上限が 2^64 に近い時だけ偏りが出る"
    ]
  }
}
*/
    [[nodiscard]] std::size_t next_index(std::size_t bound) noexcept {
        return static_cast<std::size_t>(next() % static_cast<std::uint64_t>(bound));
    }
};

}  // namespace kadoka::othello::simple_learning
