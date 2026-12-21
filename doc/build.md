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

build typeの扱い:

- configure時に `-DCMAKE_BUILD_TYPE=Release` を常に渡す。Ninja・NMake・MinGW Makefiles等のsingle-config generatorはこの値で構成が決まる。Visual Studio等のmulti-config generatorはこの値を無視し、`--config Release` で構成を選ぶ（CMakeが「未使用の変数」警告を出すが想定どおり）。
- configure後に `build\CMakeCache.txt` を確認する。multi-configならそのまま `--config Release` でbuildする。single-configで `CMAKE_BUILD_TYPE` が `Release` でなければ、Releaseとして扱わずエラーで止まる（古いbuild directoryの残りを避けるため `build` を削除して再実行する）。
- 既存のbuild directoryとgeneratorが違う場合、CMakeのconfigureがエラーになり `build.bat` も失敗する（別generatorの結果を誤って使わない）。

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

- CI の `C++ memory safety`（ASan/LSan/UBSan、g++・clang++）は、テストを `ctest -j4` で並列に実行し、job の上限は 120 分とする（#502、main での再検証で 90 分では不足したため延長）。サニタイザー付き Debug では `kadoka_bitboard_exact_tests` だけで既定の 1500 秒（25 分）を超えるため、テスト単位の上限をサニタイザー付きビルドだけ 5400 秒に延ばす（main の CI では 3000 秒の上限で Timeout したため）（下の「サニタイザー付きテストの調整」を参照）。テストは削らず、時間の上限を延ばして全件を実行する。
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

## CI: サニタイザー付きテストの調整（#502）

ASan/LSan/UBSan 付きビルドで `ctest` が失敗する原因と、その対応を記します。テストを skip や除外にする対応は使わず、測定条件だけを変えます。

| テスト | 原因 | 対応 |
| --- | --- | --- |
| `kadoka_bitboard_exact_tests` | サニタイザー付き Debug では実行時間が通常ビルド（約 513 秒）の数倍になり、既定の 1500 秒を超えた。ランナーや並列実行の負荷で 2873 秒〜3000 秒超まで揺れた | CMake で `-fsanitize=` を含むビルドのときだけ、このテストの `TIMEOUT` を 5400 秒にする。通常ビルドの上限は変えない |
| `kadoka_relabel_bounded_memory` | ASan の quarantine（既定 256MB）と shadow メモリが `ru_maxrss` に乗り、局面数 500 と 20000 の差が約 300MB になって、上限 8MB を超えた | サニタイザー付きビルドのときだけ、このテストの実行に `ASAN_OPTIONS` の `quarantine_size_mb=1` を付ける。RSS は CLI 自身のヒープを反映する。閾値（`MAX_GROWTH_KB`）とアサーションは変えない |

- 設定はテスト単位に限る。CI の job 全体の `ASAN_OPTIONS` に quarantine を入れると、他のテストで解放直後のメモリを使う不具合（use-after-free）の検出が弱くなるため。
- 判定の条件は `string(FIND ... "-fsanitize=")` で、`CMAKE_CXX_FLAGS` か `CMAKE_EXE_LINKER_FLAGS` に `-fsanitize=` があるときを「サニタイザー付き」とみなす。
- 検証: Ubuntu 24.04 の g++ 13.3 で、quarantine を付けない場合は増分 312728 KB で失敗し、付けた場合は増分が約 0 KB（上限 8192 KB 以内）で通ることを確かめた。

## Windows CI のテスト差分（テスト側の対応）

Windows の `build` ジョブ（MSVC、autocrlf 付き checkout）で、テストを Windows でも通すための対応を記す。テストを skip する対応は使わず、原因を直す。Random AI と League の対局順は、処理系の乱数分布に依らないよう変えた（下の `kadoka_slime_band_matches_fixture` の行。POSIX の League 結果も変わるため、その fixture を再生成した）。

| テスト | 原因 | 対応 |
|---|---|---|
| `model_pack_release_selftest` / `model_pack_standard_source_has_no_weights` | Python の既定出力が cp1252 で日本語を出せない（UnicodeEncodeError） | CMake で `PYTHONUTF8=1` と `PYTHONIOENCODING=utf-8` を Windows のみ付与 |
| `kadoka_benchmark_corpus_tests` | 固定 corpus が CRLF の checkout になり、LF の生成結果と比べて不一致 | テスト側で CRLF を LF に揃えてから比べる（POSIX は LF のままで変化なし） |
| `kadoka_evaluator_core_tests` | `__FILE__` の区切りが `\` で、`tests/` の位置を探せない | 区切りを `/` に揃えてから探す |
| `kadoka_regression_10x10_tests` | immutable 書き出しの `"wx"` がテキストモードで CRLF を書く | `"wbx"`（バイナリ）で書く。上書き禁止の動作は同じ |
| `kadoka_league_regression_run_a` / `_b`（`_reproducible` は依存で Not Run） | 読み込み用の `ifstream` を開いたまま registry を置き換え、Windows で `Access is denied` | 読み終えてから閉じ、その後で保存する |
| `kadoka_regression_10x10_tests`（`test_behavior_fixture`） | 固定 fixture が autocrlf 付き checkout で CRLF になり、`read_text`（バイナリ読み）の結果が生成値（LF）と一致しない。生成値の振る舞い trace は Windows の CI ログでも fixture と一致していた | `.gitattributes` で `src/tests/fixtures/**` を `text eol=lf` に固定する。比較は POSIX と同じ厳密比較 |
| `kadoka_slime_band_matches_fixture` | League の対局順（`std::shuffle`）と Random AI の手（`std::uniform_int_distribution`）が処理系の分布実装に依存し、MSVC と libstdc++ で対局結果が違う。`--ignore-eol` では解消しなかった（CRLF ではなく内容の差） | 両方を `std::mt19937_64` の値の剰余で決める（mt19937_64 の出力は規格で決まる）。Fisher-Yates で対局順を並べる。POSIX の League 結果が変わるため、`src/tests/fixtures/slime/strength-band-artifact-001.json` を `tools/check_slime_band.py` の出力で再生成した。比較は厳密のまま |
| `kadoka_relabel_bounded_memory` | `os.fork` と POSIX の rusage に依存する検査（`tools/relabel_bounded_memory_check.py`） | Windows では登録しない（意図的な除外）。Linux CI では従来どおり実行 |

### `kadoka_external_ai_session_test`（Windows の 0xc0000409）

- 原因: 子プロセスが応答の途中で終わったとき（`--mode=exit`）、POSIX では `read == 0` を `ExternalAIProcessExitError` にしていた。Windows では `PeekNamedPipe` / `ReadFile` が `ERROR_BROKEN_PIPE` で失敗し、汎用の `std::runtime_error` になっていた。テストは `ExternalAIProcessExitError` だけを捕捉するため、例外が `main` の外へ出て `std::terminate` → `abort` となり、Windows では 0xc0000409 で終わる。`PeekNamedPipe` が `WaitForSingleObject` より先に失敗する競合があるため、結果も不安定になりうる。
- 対応: `src/external_ai_session.cpp` の `#ifdef _WIN32` 側で、`ERROR_BROKEN_PIPE`（読み込み・Peek）と `ERROR_BROKEN_PIPE` / `ERROR_NO_DATA`（書き込み）を `ExternalAIProcessExitError` にする。`ReadFile` が 0 バイトを返した場合も POSIX と同じく終了扱いにする。POSIX の挙動は変えていない。
- CMake: Windows でも `kadoka_external_ai_session_test` を登録する（skip はしない）。
- 検証: Windows 実機は無いため、CI の `build` ジョブの結果で確認する。

### 未解決の項目

- 現時点で、この PR の範囲に未解決の項目は無い（`kadoka_relabel_bounded_memory` の Windows 除外は上の表のとおり、`os.fork` と POSIX の rusage に依存するための意図的な除外）。
