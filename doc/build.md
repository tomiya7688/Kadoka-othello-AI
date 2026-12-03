# Build

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## Windows

リポジトリ直下の `build.bat` を実行する。

```bat
build.bat
```

処理内容:

1. CMake configure
2. Kadoka rule checker
3. Release build
4. CTest実行

Rule checkerはCMakeの `kadoka_othello_runtime` 依存として組み込まれているため、`cmake --build` を直接実行した場合もRuntimeコンパイル前に実行される。

必要条件:

- CMake 3.20以上
- C++17対応コンパイラ
- Python 3（Kadoka rule checker用）
- CMakeから利用可能なVisual Studio Build Tools等

Checker成功時:

```text
Kadoka check: OK
```

違反時:

```text
src/example.cpp:12 KAD101 runtime must not include creator header: kadoka_othello/ai_creator.hpp
Kadoka check: 1 error(s)
```

詳細は `tools/kadoka_rule_checker/README.md` を参照。

## Headless Runner

ビルド後の `kadoka_othello_headless` を使用する。

基本引数:

```text
kadoka_othello_headless \
  <games> <board_size> <legacy-state-output|-> <seed> \
  <black-manifest|-> <white-manifest|-> \
  <board-state.jsonl|-> <game-aux.jsonl|->
```

legacy stateだけ出す例:

```bat
build\Release\kadoka_othello_headless.exe 10000 8 dataset.jsonl 12345
```

Game Record v1だけ出す例:

```bat
build\Release\kadoka_othello_headless.exe 100 8 - 12345 - - board-state.jsonl game-aux.jsonl
```

- `games`: 対局数
- `board_size`: 6 / 8 / 10等の偶数size
- `legacy-state-output`: compatibility用canonical state JSONL。不要なら `-`
- `seed`: 0ならnon-deterministic、固定値なら再現可能
- black/white manifest: 省略または `-` でRandom AI
- BoardState/GameAux: Game Record v1。2本同時指定する

Record仕様は `doc/game-record-v1.md`。

## CI: LeakSanitizerの動作確認

対象: `.github/workflows/cpp-memory-safety.yml` の「Verify LeakSanitizer is active」ステップ。

目的: ASan/LSanが有効で、意図的なリークを実際に検出できることを確認する。

手順:

1. `leak_probe.cpp`（`new int[8]()` を解放せずに終了する）を `-fsanitize=address,undefined` でビルドする。
2. `ASAN_OPTIONS="${ASAN_OPTIONS}:exitcode=23"` を付けて実行する。
3. 終了コードが **23** で、かつログに `LeakSanitizer: detected memory leaks` があれば成功とする。どちらか一方でも満たさなければCIを失敗させる。

注記（LeakSanitizerの既定終了コードは版で変わる）:

- リークを検出した時のLSanの既定終了コードは、コンパイラ版やランタイム版で異なる前提で扱う。本リポジトリの検証（Ubuntu 24.04、g++ 13.3.0、clang++ 18.1.3、`libclang-rt-18-dev`）では既定が **1** だった。版による既定値の保証はないため、CIでは終了コードを明示的に23へ固定している。
- 固定に使うのは `exitcode=23`。`LSAN_OPTIONS` だけでも同じ結果になるが、ジョブ共通の `LSAN_OPTIONS` に依存せず、判定対象の probe 実行行で `ASAN_OPTIONS` に指定する。
- 判定を「0以外」に緩めない。0以外では、ASan/UBSanの別種のエラーやprobe自体のクラッシュも成功扱いになり、LSanが無効化された場合の検出漏れを見逃すため。
- 同じ理由で、終了コードの一致とログ文言の両方を要求する。
- 対照確認: リークしないプログラムに同じ設定を付けると終了コードは0になり、判定は失敗しない（失敗扱いはリーク検出時だけ）。

ローカル再現（既定値の確認）:

```bash
cat > leak_probe.cpp <<'EOF'
int main() {
    int* leaked = new int[8]();
    leaked[0] = 17;
    return leaked[0] == 17 ? 0 : 1;
}
EOF
g++ -g -fsanitize=address,undefined -fno-omit-frame-pointer leak_probe.cpp -o probe && ./probe; echo $?
ASAN_OPTIONS="exitcode=23" ./probe; echo $?
```

`clang++` の場合は `libclang-rt-18-dev` が必要になる。
