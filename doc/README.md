# 設計書の目次

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

- 目的: 設計書の入口として、機能別の親ページと全文書へのリンクを一覧にする。
- 状態: 機能ごとの親ページを表にまとめた。新しい文書を追加したら、この表にも行を足す。
- 最終確認日: 2026-12-20

## 使い方

読みたい機能の行を選び、リンク先の要約から読み始めてください。

## 機能別設計の表

| 文書 | 何が分かるか |
| --- | --- |
| [AI Creator](ai-creator.md) | （要約なし） |
| [AI League](ai-league.md) | （要約なし） |
| [AI Package仕様](ai-package.md) | （要約なし） |
| [AI Protocol](ai-protocol.md) | （要約なし） |
| [対局の時間制御](match-time-control.md) | 一手時間制と持ち時間制の選択、超過時の負けと自動の手の扱い、決定期限の伝え方（設計、未実装。#454 の続き） |
| [Kadoka Othello AI Architecture](architecture.md) | （要約なし） |
| [Advanced Model Pack](advanced-model-pack.md) | Advanced model の宣言（資源・区分・成果物）、登録と一覧、導入・検証・選択・benchmark・CI の設計と実装範囲（Parent #173） |
| [Advanced Model 配布方式](advanced-model-distribution.md) | 重量級モデルの重みの置き場所（Release asset）、サイズの目安、checksum、取得の方式と、Git に入れない方針（Parent #173） |
| [Artifact Identity Contract](artifact-identity-contract.md) | 成果物の同一性・系譜・昇格・保持・実行環境の契約の地図（#397〜#438 の整理） |
| [Artifact Envelope](artifact-envelope.md) | （要約なし） |
| [AI Instance Lifecycle](ai-instance-lifecycle.md) | AI の実体の段階と、対局ごとの状態の境界（#409） |
| [Config Precedence](config-precedence.md) | 設定の鍵の規則・上書きの順序・同じ段の重複の拒否（#432） |
| [Move Encoding](move-encoding.md) | policy の添字と手の位置の対応（盤面の大きさごと・#407） |
| [Input Contract](input-contract.md) | モデルの入力契約と、学習と実行の drift の検査（#406） |
| [Build](build.md) | （要約なし） |
| [PR workflow（自動commitの範囲）](pr-workflow.md) | PR workflow が commit してよい変更の規則（--include で明示した対象だけ）と操作手順（Issue #30） |
| [Capability Descriptor](capability.md) | （要約なし） |
| [Character target-band gate](character-band-gate.md) | character AI（Obake Maru・Obake Kadoka）の強さが、狙った帯の中にあるかを rating で判定する gate を定める（Parent #84・#8 |
| [Coding Rules](coding-rules.md) | （要約なし） |
| [Confidence / Uncertainty / 再評価優先度](confidence-uncertainty.md) | （要約なし） |
| [Context Routing](context-routing.md) | （要約なし） |
| [Canonical Core API](core-api.md) | （要約なし） |
| [Pure Tree（node/edge 統計・保存形式・更新器）](pure-tree.md) | 経路で識別する木のノード統計（訪問数・W/D/L・石差）、辺と子への link、対局結果の差分更新、版つき保存（kadoka.pure_tree.v1）と復元の検査、局面の同一性方針（#113）、木だけで手を選ぶ実行時（PureTreeAI・未知局面の fallback）、Random 超えの判定の仕組み（#114。実対局の実測は未了） |
| [Tuned Tree（UCT/PUCT・prior/value・分散つき選択）](tuned-tree.md) | Pure Tree の木を使う PUCT 形の選択、任意の policy prior と value、分散項、試行上限と計測値、seed による決定性（#115）。同予算で Pure Tree を統計的に上回るかの判定の仕組み（Wilson 下限・同予算の検査）を #117 で入れた。実対局の測定は未了 |
| [Tree の exact 連携と探索内部 Dataset 出力](tree-exact-bridge.md) | 木の終盤ノードを exact solver で引き、厳密な結果を TrainingSample（exact・T0）として JSON Lines へ書き出す経路。投入判定は exact_handoff（#207）、solver は ExactSolver 契約を再利用（#116）。盤サイズ 10 と実対局の大量収集は未了 |
| [MCGS（transposition を DAG で共有する探索・実験）](mcgs.md) | 同一局面を 1 ノードへ統合する DAG 探索。辺の訪問数・値の集計・prior を分けて持つ。Tuned Tree と同条件で完全一致する ablation、多親・非循環・パスの不変条件（#168）。対局の強さとメモリの測定は未了 |
| [Batched Neural Search（breadth-first の波と batch 推論）](batched-search.md) | 葉を波ごとに集めて 1 回の batch 推論にまとめる探索、posterior policy、deadline・メモリ上限、batch と逐次の同値性（合成推論器、#167。強さの比較は未了） |
| [現在実装](current-state.md) | （要約なし） |
| [Model Data Conversion](data-conversion.md) | （要約なし） |
| [State / Dataset Format](data-format.md) | （要約なし） |
| [有段者型AI の候補単位 diagnostics と human-style fixture](dan-diagnostics.md) | 有段者型AIの候補ごとの trace（phase・中盤・parity・終盤・選択）の形式と、特徴の関係で検査する fixture の形式、完了条件の状況（#332） |
| [有段者型AI の strength gate（target-band・League 基準）](dan-strength-gate.md) | 有段者型AIが Random・Obake・#80 に対して明確に上回るか、phase slice の誤魔化しや計算量・探索非依存を守れているかを判定する規則と、人間校正（#441）の併記を定める（Issue #333）。実対局の測定値による判定は保留。 |
| [Dataset Pool / Dataset Recipe](dataset-pool.md) | （要約なし） |
| [文書言語ポリシー](document-language-policy.md) | （要約なし） |
| [External AI Protocol](external-ai-protocol.md) | （要約なし） |
| [Persistent External AI Session](external-ai-session.md) | （要約なし） |
| [Kadoka AI Family Model Metadata](family-model-metadata.md) | （要約なし） |
| [Game Record v1](game-record-v1.md) | （要約なし） |
| [負けオセロ AI（Misère Othello）](misere-ai.md) | 負けオセロ（石が少ない側が勝ち）専用の評価関数・自己対戦・学習・浅い探索 AI を作る（Parent #158、子 #318〜#325）。標準オセロの評価を符号反転して使わない。 |
| [Simple Learning 10x10 軽量モデル（mlp10）](simple-learning.md) | 10x10 向けの固定 architecture（301→128→64、policy 101、value 1）の推論・CPU 学習・artifact の save/load と互換性検査（Issue #313）。学習 run の再現情報・checkpoint と再開・局単位の holdout 評価・artifact の version（Parent #155、Issue #314）。 |
| [KLENT 型 regularized self-play（Candidate 学習器）](klent-candidate.md) | 逆 KL・エントロピーで正則化した目標方策、λ-return、action-Q head と joint 損失の学習、正則化した方策からの合成の自己対局（Issue #171）。Network の artifact は変えない。 |
| [10x10 の 4 family regression suite](regression-10x10.md) | 10x10 の Evaluate Learning・Simple Learning・Obake Kadoka・Obake Maru の strength・character・性能を、開始局面 64・色の入れ替え・seed 集合で測り、結果 artifact（kadoka.10x10_regression.v1）と gate の判定を残す（Issue #317） |
| [Kadoka Model Record v2](model-data.md) | （要約なし） |
| [Kadoka Model Format](model-format.md) | （要約なし） |
| [Multi-engine Relabeling / Active Re-evaluation](multi-engine-relabeling.md) | （要約なし） |
| [Obake Kadoka AI](obake-kadoka.md) | （要約なし） |
| [Obake Maru AI](obake-maru.md) | （要約なし） |
| [AI family の一覧（親子 Issue・強さの profile）](ai-family-catalog.md) | 全 AI family の親子 Issue・状態・分かっている強さの位置（#126）。未確認の欄は未確認と書く |
| [おばけモードの演出層（Presentation）](obake-presentation.md) | 着手の決定と Board 反映を分け、キャラクターを演出層で解決する I/F（#130）。描画は未対応 |
| [定石 adapter（general opening book）](opening-book-adapter.md) | 8x8 の序盤で定石を引き、候補を選び、外れたら midgame へ渡す adapter の設計を定める（Issue #326）。定石の中身と contract（#440・#391）は未実装で保留。 |
| [特定定石 book の schema と lookup](custom-opening-book.md) | source/runtime の 2 層、局面キーと checksum、6・8・10 の正準形の lookup と対称変換の戻し（Issue #284・#285）。hit で固定手を返す `CustomOpeningBookAI`、版の表示と固定（#64）。定石データと対局中の再入場 policy は範囲外。 |
| [特定定石 seed route の文書・validator・book 化](seed-opening-routes.md) | 座標 transcript を正本にした seed 文書（入口 3・後攻牛の分岐 2）の読み込み、全手順の合法手 replay、合流の固定手の一致検査、正準形への変換と版の出力（Issue #65）。同梱の seed は合成 fixture で、定石の正本ではない。 |
| [特定定石 book の対局中の滞在・離脱の計測](book-session-telemetry.md) | 対局中の book 滞在・最初の離脱局面・直前の相手の着手を 1 行の JSON で記録する（Issue #66・#477）。frontier の観測への集計は [frontier 優先サンプリング](frontier-sampling.md) で実装済み。Dataset 接続と実データの集計は未了。 |
| [frontier 優先サンプリングと専門 Dataset Recipe](frontier-sampling.md) | Book frontier の観測から、頻度・不確実性・不一致・離脱後の悪化を生の要因のまま持ち、Recipe の重みと route quota・anchor の下限で優先サンプルを選ぶ。派生 Dataset 6 種・対称形と分割の跨がりの監査・model metadata を合成の入力で検証（Issue #67）。学習器と実データは未了。 |
| [特定定石 AI の relabel・提案・学習・bundle](specialized-opening-pipeline.md) | 候補スコア bundle（complete・partial・unresolved、exact の分離）と Book 提案（eligible・hold・reject、衝突、差分）を実装した範囲（Issue #286・#287）。fallback 学習の Recipe と分割（#288）、bundle の manifest・atomic 切替・rollback（#289）、段階実行と再開（#290）を実装。fallback model の学習器本体は未実装。 |
| [防御型AI の regression gate](defensive-regression-gate.md) | major-blunder・collapse の低減、false-safe、強さの非劣性、exact endgame accuracy の退行、過剰防御、latency を profile で判定し、昇格可否と機械可読な理由を返す（Issue #283。親 #122 の gate 条件）。exact/holdout の実測と #5 への書き出しは未実装。 |
| [特定定石 Book の Candidate → Champion 昇格 gate](book-promotion-gate.md) | route 別の回帰・非命中の後の成績・holdout frontier の paired A/B・global 非劣性・latency を profile で判定し、昇格可否と機械可読な理由を返す（Issue #70。親 #15）。version 固定と coverage のみの増加を reject。実対局の集計と Book の切替は未実装。 |
| [Phase Profile（局面 phase と評価 weight の blend）](phase-profile.md) | 有段者型AIの序盤・中盤・偶数理論・終盤の切り替えを、root position から決まる phase と連続 blend として定める（Issue #327）。評価器（#328〜#330）と strategy asset（#439）は未実装で、注入の形に留める。 |
| [手動 weight 調整と変更根拠の記録](manual-weight-tuning.md) | 線形 evaluator の weight を人間が調整し、差分・根拠・採否を検証つきで残す（Issue #190）。自動探索は対象外。 |
| [中盤評価器（解放度中心の midgame evaluator）](midgame-evaluator.md) | 有段者型AIの中盤の主評価器を、解放度（unique 数を標準、sum は別名）を中心に定める。候補ごとの raw feature・寄与・診断を純粋関数で出し、深い探索は使わない（Issue #328）。IAIEngine への接続と stable primitive（#394）は未接続。 |
| [中盤評価器の feature ablation と採否の判定](midgame-ablation.md) | 中盤評価器の 19 項目の weight を 1 つずつ 0 にして、参照手の一致の対を符号検定で比べ、slice の条件つきで採否を決める仕組みを定める。実対局は行わず合成局面で検査する（Issue #105）。 |
| [偶数理論 / parity evaluator（空き領域分解と parity heuristic）](parity-evaluator.md) | 有段者型AIの終盤の偶数理論を、4 近傍の空き領域分解・着手後の再分解・相手の到達可能性・即時 pass・逆 parity の信頼度で定量化する。候補ごとの score と診断を純粋関数で出す（Issue #329）。weight の最終値は #333、共通 primitive は #394 へ委ねる。 |
| [隅・X/C・辺の評価器（edge-corner evaluator）](edge-corner-evaluator.md) | 隅のアクセス（取得・譲渡・拒否・脅し）、文脈付き X/C の安全性、辺の連結・空き・危険な石を、人間の定義した区分だけで候補ごとに数える評価器を定める（Issue #177）。weight の最終値と midgame・parity への組み込みは後続。 |
| [終盤評価器（late evaluator）](late-evaluator.md) | 有段者型AIの最終盤だけで石差・確定石・parity・強制列と終局の exact 結果を加える軽量評価器を、候補ごとの raw feature・寄与・診断・ScoreValue として定める（Issue #330）。確定石は #394 の正式版、score semantics は #384、weight の最終値は #333 へ委ねる。 |
| [mobility 評価（相手の選択肢・pass 強制）](mobility-features.md) | 合法手数・潜在 mobility・着手後の相手の選択肢・pass 強制・強制手の圧力を、盤面から派生する純粋関数で raw と正規化値として求める（Issue #175）。重み付けと score breakdown は #174 へ委ね、未接続。 |
| [Hyper Fast の差分盤面 runtime（incremental board と合法手キャッシュ）](hyper-fast-runtime.md) | 着手と取り消しを固定長バッファで差分更新し、合法手キャッシュを変わったマス周りだけ直す runtime の設計、rules との一致検証、割り当て 0 回の確認、1手読みの直接選択（Issue #98）。探索・評価への接続と速度改善は後続。 |
| [前線石・露出の評価（frontier features）](frontier-features.md) | 前線石（空きマスに接する石）の差・割合の差・手番側の露出を、盤面から派生する非学習 feature として evaluator_core に接続する（Issue #176）。 |
| [非学習 Evaluator の共通基盤（feature I/F・phase・weight schema・score breakdown）](evaluator-core.md) | 手書き評価 feature の共通 I/F、空きマス数 phase と weight の線形補間、盤面サイズ別 profile、interaction、設定の round-trip・検査・hash、候補ごとの score 内訳を定める（Issue #174）。個別 feature の接続は各 Issue で行う。 |
| [安定石評価（stable evaluator: 確定石・角から連なる辺・推定安定石）](stable-evaluator.md) | 確定石と安定辺を、証明済み（exact）と推定（heuristic）に分けて数え、石数差と正規化 score・診断を純粋関数で出す（Issue #178）。#174 の共通 I/F と #177 の角評価への接続は未接続。 |
| [手書き評価の weight schema（全 feature の接続と検査）](handwritten-evaluator.md) | #174〜#179 の手書き feature（mobility・frontier・corner・stable・parity・tempo）を 1 つの weight schema（handwritten_v1）に接続し、6・8・10 の profile と interaction を人が決めた固定値で持つ。学習済み値は読まず、転置・色反転・内訳の総和・候補ごとの内訳を検査する（Issue #92）。 |
| [handcrafted feature の ablation runner と比較 report](feature-ablation.md) | feature と interaction を 1 つずつ無効化し、盤面 score の差・符号変化・判定を盤面サイズ別に集計する runner と report を定める。対局・League/Glicko は後続（Issue #188）。 結果を固定の baseline（JSON）として保存し、`--compare` で今回の結果と比べる仕組みを含む（Issue #94）。 |
| [tempo・石差・空きマス数の評価器（tempo disc evaluator）](tempo-disc-evaluator.md) | 有段者型AIの終盤で、空きマス数・領域の偶奇・即時 pass による tempo・石差・最後の手の推定を、候補ごとの heuristic feature として純粋関数で出す（Issue #179）。late weight は呼び出し側が渡す。weight の最終値は #333、#174 の集約への接続は未実施。 |
| [Randomizer AI の promotion gate（多様性と大悪手の両立）](randomizer-promotion-gate.md) | Randomizer の候補を昇格させる判定。目標の強さの帯（Wilson 区間）・多様性の下限・大悪手率の上限と base からの増加の上限・deterministic base との一致を、色と盤面サイズ別に全条件検査する純粋関数。合成データだけで検査し、実対局は行わない（Issue #108）。 |
| [Kadoka Best の総合最強 promotion gate（Champion suite と Hall of Fame）](kadoka-best-promotion-gate.md) | Champion suite に同じ時間 profile で上回ること（Wilson 下限）・Hall of Fame に退行しないこと・Glicko 優位・序盤/中盤/終盤と色・盤面サイズ別の重大な弱点なし・既存 gate の合否の束ねを判定する純粋関数。合成の成績だけで検査し、実対局は行わない（Issue #112）。 |
| [候補手の randomizer（top-candidate weighted randomizer と seed replay）](candidate-randomizer.md) | 有段者型AIの候補 score から、eligibility cutoff と softmax / rank 重み（決定論モードを含む）で 1 手を選ぶ純粋関数を定める。安定順・one-move fast path・`candidate_choice` の seed stream・確率の診断を持つ（Issue #331）。明確差では不発、近似候補だけに作用する（Issue #106）。強さ帯 profile（deterministic・low・medium・high）と Glicko-2 による校正の仕組みを持つ（Issue #107）。IAIEngine への接続、実対局の rating 測定と強さの最終調整（#333・#441）は未実装。 |
| [プロジェクト入口（README）の設計](project-entry.md) | README を初見利用者向けの入口として再構成する方針と構成（Issue #20） |
| [Position Identity](position-identity.md) | （要約なし） |
| [盤面8対称性の augmentation と canonicalization](symmetry-augmentation.md) | D4 の8変換で盤面・候補手・経路を一貫して写し、学習モード（なし・1像・8像・正準形）を split の後の train 側に適用する（Issue #138）。学習の ablation と #103 への接続は未実施。 |
| [外部棋譜（PGN）の取り込み](external-game-import.md) | PGN の棋譜を、合法性を確かめながら GameRecord に変換する。未終局は既定で捨て、件数を集計する。実データ約13.9万局の集計（非合法 0・未終局 413）を記録する。 |
| [Random AI](random-ai.md) | Random AI（`kadoka.random`）を、合法手の一様 sampler として固定し、他の character AI と比べる基準（control）にする（Paren |
| [Pure Monte Carlo AI](pure-monte-carlo.md) | 評価関数・定石・通常探索を使わず、一様ランダム playout の勝率だけで着手を決める純粋モンテカルロ AI（`kadoka.pure_monte_carlo`）と、後続 Monte Carlo 系が再利用する共通 playout 基盤を定める（#139）。 |
| [Selective Monte Carlo](selective-monte-carlo.md) | 全合法手への初期均等 sampling の後、TopK か ConfidenceBound の policy で候補を段階的に絞る選択的 Monte Carlo（既定無効・#89）。 |
| [AI Runtime / AI Creator境界](runtime-creator-boundary.md) | （要約なし） |
| [ScoreValue](score-value.md) | （要約なし） |
| [Script Evaluator Runtime](script-evaluator-runtime.md) | （要約なし） |
| [Script Evaluator](script-evaluator.md) | （要約なし） |
| [SearchBudget / SearchDeadline](search-budget.md) | （要約なし） |
| [時間 profile と計算資源の配分（Kadoka Best）](time-allocation.md) | fast・5sec・strongest/offline の時間 profile、1手の決定期限、探索・MC・exact への配分、序盤の節約の持ち越し、時間超過の回帰検査（Issue #111。実時間は測らず、Kadoka Best への接続は未実装） |
| [置換表（Zobrist hash と Transposition Table）](transposition-table.md) | 反復深化探索で同じ局面の結果を再利用する置換表の設計と計測（Issue #182） |
| [探索の回帰 suite（cross-check・決定性・診断 schema）](search-regression-suite.md) | 固定の合成局面で、探索経路どうしの一致・決定性・診断の形を検査する回帰 suite（Issue #186） |
| [非学習の手の並べ替え（Move Ordering）](move-ordering.md) | 置換表の最善手・前の反復の PV・角・相手のパス・相手の合法手数で読む順を決め、学習値を使わずに枝刈りを早める（既定は無効。根の値・最善手は変えない）（Issue #184） |
| [反復深化探索（PVS / NegaScout・aspiration window）](iterative-deepening.md) | 同じ探索量で深く読む PVS・窓つき反復深化の設計と計測（Issue #183） |
| [根並列の反復深化探索（root parallel）](root-parallel-search.md) | 根の候補を複数スレッドで読む並列化の baseline。値・最善手は逐次と一致させる。既定は逐次（Issue #164） |
| [上位候補の verification lane（PVS・NWS による再検証）](candidate-verification.md) | 浅い全窓の読みで並べた上位候補を、深い PVS・NWS で読み直し、最善手の一致と値の差を報告する。未完了の検証は最善手にしない。Kadoka Best への接続と強さ gate は未実装（Issue #160）。 |
| [転置局面 consistency と State / Path 分離 head](path-state-separation.md) | 転置局面の群の検査（D4 の family）、経路を入力に含めない State と経路の残差 head の分離、経路 dropout と shuffle の対照（Issue #137。合成データのみ、artifact は未接続）。学習の入力 variant（position-only・last-N・route identity）の定義（Issue #102）。path-history 系 variant の採否 gate（Issue #103。判定規則のみ、実測は未実施） |
| [経路（PathHistory）の schema・pass と手数・直列化](path-history-schema.md) | 座標で持つ経路の schema（盤面の一辺 4〜32）、pass は明示の手で手番は交互、手数は pass を含む、版付き JSON の直列化と読み戻し、route identity の hook（Issue #249。合成の局面のみ、学習・artifact は未接続） |
| [SeedContext と Seed 導出](seed-context.md) | （要約なし） |
| [兄弟プロジェクト連携方針](sibling-project-alignment.md) | 兄弟プロジェクト間で共有する思想・境界・手法と、共有しない固有部分の方針。Issue #13 の実装原則と相互導入レビューの手順を定める。 |
| [兄弟手法の移植履歴](sibling-method-provenance.md) | 兄弟プロジェクト由来の手法・設計を採用・検討した経緯と状態を記録する。 |
| [スライムAI: 魔素記憶（Core）](slime-memory.md) | 局面と指し手の記憶を、有限の魔素（mana）ノードの経路として保持する。記憶の配置・再経験・忘却・想起時間・棋譜の取り込み・保存・検査を、乱数の種で再現できる形で実装する。 |
| [standard ExactSolver 契約](exact-solver.md) | standard Othello の完全読みの入力・出力・符号・WDL・最善手集合・pass・打ち切り・provenance を1つの契約に固定する。ビットボード版アダプタを実装済み。確定石の枝刈りと奇数領域の並べ替えを追加（Issue #163、値は変えずノード数だけを減らす）。misère は別契約で、consumer の切り替えは未実装（Issue #382）。 |
| [weak-solved 結果の検証用 book と teacher dataset への取り込み](weak-solved-import.md) | weak-solved の値を検証 oracle・exact 教師として使う部品。出所・ライセンス・checksum を記録し、自前の完全読みと照合できる時だけ取り込む。外部データは取り込まない（Issue #172）。 |
| [固定 benchmark corpus](benchmark-corpus.md) | 回帰・ablation 専用の固定局面 corpus（6x6・8x8・10x10、分類ごとの期待 feature・安全手・exact annotation）を、seed 固定の生成と再計算の検査で定める。training 投入は DataRole::Benchmark で拒否する（Issue #187）。学習レシピ本体への接続は未実装。 |
| [探索の ablation と nodes/latency benchmark runner](search-ablation-benchmark.md) | 固定 benchmark corpus の上で、置換表の on/off を fixed-depth・fixed-node・fixed-time の3条件で比べ、ノード数・経過時間・完了深さを機械可読な JSON で出す runner。回帰の閾値は設定可能。PVS 等は未実装として報告する（Issue #189）。 |
| [Hot path の latency profile と p95 regression gate](hot-path-latency-profile.md) | hot path（position_mobility・frontier）の p50・p95・p99・max と throughput を、cold・warm を分けて固定 corpus で測る。基準 profile に対する warm p95 の相対比（上限比は引数、既定 1.5）で regression を判定する。games/sec は未実装（Issue #99）。 |
| [fast profile の速度と強さの複合 gate（Champion の判定）](fast-profile-gate.md) | fast profile の候補を、盤サイズごとに速度の上限を先に見て、合格した時だけ強さの下限（Wilson 下限）で判定する規則を定める（Issue #100）。合成の計測値と勝敗で検査し、実測と Champion の確定は保留。 |
| [校正済み Multi-ProbCut（selective pruning）](multi-probcut.md) | 浅い探索と深い探索の校正（合成局面の最小二乗と sigma）から、探索の一部を安全側の条件で切る MPC を既定無効で実装する。監査・根の比較実験の記録を含む。偽の切りが約18%のため採用は未了（Issue #162）。 |
| [Teacher Label（教師品質・派生値・昇格履歴）](teacher-label.md) | relabel 記録から、教師の品質（T0〜T4）・候補ごとの regret / policy / rank を派生し、より強い教師への昇格を履歴付きで残す。 |
| [学習の例（TrainingSample）と教師の目標の契約](training-sample.md) | 教師ラベルから学習の1例を作る契約。目標の出所（exact / search / terminal）・policy と value の検査・盤面サイズ 6・8・10・JSON の往復（Issue #235）。 |
| [蒸留目標（DistillTarget）：探索・exact の結果を policy・Q・value の教師へ変換する](distill-target.md) | 教師ラベルの候補値から、規則（recipe）つきで policy（教師方策・Q の softmax・訪問数・同点一様）・Q・value・代替手・出所を作る（Issue #170）。 |
| [防御型ラベル（badness / risk / collapse）](defensive-label.md) | 教師ラベルの候補ごとに、悪さ・危険・壊滅の目標と信頼度・出所（exact / strong search / multi-engine / single engine）を作り、JSON Lines の書式と往復を定める。盤面サイズ 6・8・10。盤面由来の特徴量と実データへの接続は #275・#276（Issue #118）。 |
| [盤面由来の防御型特徴量](defensive-board-features.md) | 候補の手ごとに、隅・X/C・mobility・frontier・stable・parity の手前後の差を求め、盤面サイズで正規化した board_badness と risk を作る。合成の盤面だけで検証済み。ラベル行への書き込みと実データは #276（Issue #275）。 |
| [防御型 model の training pipeline（badness / risk / collapse）](defensive-model.md) | 3 出力（badness 回帰・risk と collapse の logistic）の小さい線形 model を、全例の勾配降下で決定的に学習し、JSON・ファイルの checkpoint から途中再開する。Platt 校正と holdout の評価を含む。合成データだけで検証済み。実データの特徴量と実測は #275・#276・#278・#279（Issue #120）。 |
| [hard-example 再学習ループ](hard-example-loop.md) | hard example の採点（複数理由）、適応的な再評価の段階と予算、混合 replay の比率、1周（選ぶ→再評価→データ更新→候補→holdout gate）を定める。合成データで1周を検証済み。実 engine の再評価・NN の再学習・大規模実行は未了（Issue #140）。 |
| [責任の割り当て（blame assignment）](blame-assignment.md) | 崩壊の手から前段の手へ、blame horizon 別の責任・根拠（exact・counterfactual・delta proxy）・信頼度を割り当てる純粋関数。合成の軌跡で検証。実対局の軌跡と学習への接続は #277（Issue #119）。 |

## 正本と更新ルール

設計変更と同じ作業で、該当文書を更新してください。文書の検査は `python3 tools/check_docs.py`、リンクの検査は `python3 tools/check_links.py doc/*.md` で行います。
