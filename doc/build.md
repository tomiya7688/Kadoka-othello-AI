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

## Linux

CIのLinux検証と同じ手順で、configure → build → CTest → headless smokeを行う。

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure
./build/kadoka_othello_headless 2 8 "" 12345
```

Runtime-only（AI Creator無効）ビルド:

```bash
cmake -S . -B build-runtime -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON -DKADOKA_BUILD_AI_CREATOR=OFF
cmake --build build-runtime --config Release --target kadoka_othello_headless kadoka_othello_core_tests --parallel 4
ctest --test-dir build-runtime -C Release -R '^kadoka_othello_core_tests$' --output-on-failure
./build-runtime/kadoka_othello_headless 2 8 "" 12345
```

サニタイザー付きDebugビルド（ASan / LeakSanitizer / UBSan）:

```bash
cmake -S . -B build-safety -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON -DKADOKA_BUILD_AI_CREATOR=ON \
  -DCMAKE_CXX_COMPILER=g++ \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all -D_GLIBCXX_ASSERTIONS" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all" \
  -DCMAKE_SHARED_LINKER_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all"
cmake --build build-safety --config Debug --parallel 4
ctest --test-dir build-safety -C Debug --output-on-failure
```

clang++で行う場合は `-DCMAKE_CXX_COMPILER=clang++` に変え、ビルド先を `build-safety-clang` などに分ける。clang++のサニタイザーはclang用のASanランタイム（Ubuntuでは `libclang-rt-18-dev` 等）が必要。

- 生成したビルドディレクトリ（`build*/`）は追跡しない。`.gitignore` で除外している。
- LeakSanitizerの既定終了コードはコンパイラ・ランタイムの版で変わる（Ubuntu 24.04のg++ 13.3では既定1）。CIのLeakSanitizer probeは `ASAN_OPTIONS=exitcode=23` を明示して終了コード23を期待するため、ランタイムの既定値に依存しない。ローカルで probe を再現する場合も同じ指定を付ける。

## Headless Runner

ビルド後の `kadoka_othello_headless` を使用する。

基本引数:

```text
kadoka_othello_headless \
  <games> <board_size> <legacy-state-output|-> <seed> \
  <black-manifest|-> <white-manifest|-> \
  <board-state.jsonl|-> <game-aux.jsonl|-> [role|-]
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
- role: 省略または `-` で `player`（通常の対局）。10x10 のプレイヤーは許可一覧の AI だけで、random は `not_player_selectable` で拒否される。内部用途は `benchmark` などを明示する（[Capability Descriptor](capability.md)）
- BoardState/GameAux: Game Record v1。2本同時指定する

Record仕様は `doc/game-record-v1.md`。
