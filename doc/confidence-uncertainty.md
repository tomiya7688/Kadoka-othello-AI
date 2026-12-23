# Confidence / Uncertainty / 再評価優先度

> この文書は日本語正本。文書言語方針は `doc/document-language-policy.md`。

## 要約

学習sampleの信頼度（confidence）・不確実性（uncertainty）・再評価優先度を、差替え可能な計算とAI Creator側の予算計画として扱う。raw factorを正本にし、式・重み・閾値は差替え可能な初期値とする。再評価計画は件数・計算量・source/slice quotaの予算内で、理由付きの候補を選び、source飢餓を防ぐ。実装は `src/kadoka_othello/confidence.hpp` と `src/confidence.cpp` にある。

## 目的

学習sampleのどこを再評価（relabel・exact solver・追加探索）へ回すかを、再現可能な規則で決める。どの候補がなぜ選ばれたかをprovenanceとして残し、計算量を予算内に抑える。

## 状態

実装済み。Core APIには入らず、Creator/Datasetの内部で使う。

最終確認日: 2026-12-04

この機能はAI Creator / Dataset Tooling側で、学習sample・局面・候補評価の「どの程度信用できるか」と「追加計算をどこへ使うか」を扱う。

Core APIのfieldではない。

## 設計原則

**正本はraw factor。confidenceの計算式は差し替え可能。**

```text
Game Record / Dataset / AI analysis
  -> raw confidence factors
  -> IConfidenceCalculator
  -> confidence / uncertainty / reanalysis priority
  -> priority sampler
  -> relabel / exact solver / additional search
```

`BaselineConfidenceCalculator` は初期reference implementationであり、将来の学習型calculatorやmodel別calculatorを固定しない。

## Sample format

```text
format = kadoka.confidence_sample.v1
```

例:

```json
{
  "format": "kadoka.confidence_sample.v1",
  "game_id": "01ARZ3NDEKTSV4RRFFQ69G5FAV",
  "ply": 24,
  "board_size": 8,
  "factors": {
    "source_rating_deviation": 70,
    "search_depth": 11,
    "nodes": 150000,
    "top_candidate_gap": 0.08,
    "policy_entropy": 0.73,
    "multi_ai_move_disagreement": 0.5,
    "monte_carlo_variance": 0.12,
    "empty_count": 36
  }
}
```

factor objectはnumeric key/value map。

未知factorを保存・round-trip可能にし、新factor追加でschemaを毎回breaking changeしない。

API:

- `ConfidenceFactors::set()`
- `ConfidenceFactors::get()`
- `confidence_sample_to_json()`
- `parse_confidence_sample_json()`

## Raw signal provider

raw factorの供給元は `IRawSignalProvider` として差し替え可能にする。

- `id()`: provider識別子（provenance用）
- `provide(sample)`: sampleから導出できるfactorだけを `ConfidenceFactors` で返す

providerはconfidence式を持たない。導出できないfactorは返さず、0で埋めない（欠損は `get()` で `nullopt`）。

`merge_raw_signals(sample, provider)` はproviderの結果をsampleへ補完する。

- sampleに既に存在するkeyは上書きしない（source値を優先する）
- 追加する値は `ConfidenceFactors::set()` で有限値・空でないkeyを検証する

### Schema version と検証

- `format = kadoka.confidence_sample.v1` 以外は解析時に拒否する
- `board_size` は 6 / 8 / 10 のみ受け付ける
- 非有限値（NaN・無限大）と空keyは `set()` と解析で拒否する
- 未知factorは保存・round-tripする

## 標準factor

### 生成元 / 探索量

- `source_rating`
- `source_rating_deviation`
- `search_depth`
- `simulations`
- `nodes`
- `search_time_ms`

### candidate / policy

- `top_candidate_gap`
- `policy_entropy`
- `multi_ai_move_disagreement`
- `multi_ai_value_disagreement`
- `eval_model_disagreement`
- `monte_carlo_variance`

### 局面複雑度

- `legal_move_count`
- `mobility_self`
- `mobility_opponent`
- `potential_mobility_self`
- `potential_mobility_opponent`
- `frontier_self`
- `frontier_opponent`
- `corner_risk`
- `x_square_risk`
- `c_square_risk`
- `parity_damage`
- `region_parity_uncertainty`
- `stable_discs_self`
- `stable_discs_opponent`

### 終盤 / 結果

- `empty_count`
- `exact_endgame_available`
- `exact_endgame_agreement`
- `result_consistency`

すべて必須ではない。

生成できるfactorだけ保存し、calculatorが存在する要素から推定する。

## Disagreement helper

### Policy entropy

`normalized_policy_entropy()`

policyを正規化し、0〜1へnormalizeしたentropyを返す。

- 0: ほぼ1手へ集中
- 1: uniformに近い

### move disagreement

`move_disagreement()`

複数AIのselected moveから、最頻手以外の割合を0〜1で返す。

全AI同じ手なら0。

### value disagreement

`value_disagreement_stddev()`

複数engine valueのpopulation standard deviation。

各engineの詳細結果・model versionはMulti-engine Relabeling側で別途provenance保存する。

### Monte Carlo variance

`sample_variance()` を提供する。

rollout result等からvarianceを計算し `monte_carlo_variance` factorへ保存できる。

## Calculator

`IConfidenceCalculator`:

```text
ConfidenceSample
+ ConfidenceBoardParameters
  -> ConfidenceEstimate
```

`ConfidenceEstimate`:

- `confidence`
- `uncertainty`
- `reanalysis_priority`
- `exact_endgame_candidate`

### Baseline calculator

`BaselineConfidenceCalculator` は初期reference。

利用可能なfactorだけを正規化してconfidenceを作り、以下をpriorityへ加味する。

- uncertainty
- multi-AI disagreement
- value disagreement
- Monte Carlo variance
- policy entropy
- candidate gapの小ささ
- midgame重点
- exact endgame候補
- exact resultとの不一致

このweight/scaleを「正しいconfidence定義」とみなさない。

後からcalculatorを差し替えてよい。

raw factorを保存する理由はこのため。

## Score policy / Calibrator

raw factorから未校正のscore一式を `IScorePolicy` で計算し、総合値だけを `IScoreCalibrator` で校正します。routingへ渡せるのは校正済みの `CalibratedRoutingScore` だけで、未校正のdoubleや診断値は型として渡せません。

```text
raw factors
  -> IScorePolicy（未校正）       ScorePolicyOutput
  -> IScoreCalibrator（総合値のみ） CalibratedRoutingScore
  -> route_to_trusted_lane()
```

### 出力

`ScorePolicyOutput` は次の値を0〜1で持ちます。

- `value_confidence`: 価値評価の信頼度。高いほど信頼
- `best_move_confidence`: 最善手選択の信頼度。高いほど信頼
- `policy_uncertainty`: policy分布の不確実性。高いほど不確実
- `search_instability`: 探索結果のぶれ。高いほど不安定
- `disagreement`: AI・評価器間の不一致。高いほど不一致
- `epistemic_uncertainty`: モデル知識の不足による不確実性。高いほど不確実
- `ood_score`: 学習分布からの外れ度。高いほど外れ
- `uncalibrated_routing_score`: 校正前の総合値。診断専用で、routingには使いません

各出力は関係するfactorを0〜1へ正規化した値の平均です。信頼側（`value_confidence`・`best_move_confidence`）は欠損だけなら0、不確実側（それ以外）は欠損だけなら1にします。不明な値は安全側（不確実側）へ倒します。

`uncalibrated_routing_score` は信頼側の出力の最小値です。最も弱い観点で総合値が決まるようにし、どの出力が決めたかを診断へ残します。

### Policy I/F

`IScorePolicy` は `id()`・`version()`・`evaluate()` を持ちます。`BaselineScorePolicy`（`kadoka.score_policy.baseline.v1`）を既定とし、別policyへ差し替えられます。policyは校正を行いません。

### Calibrator I/F

`IScoreCalibrator` は `id()`・`version()`・`calibrate()` を持ちます。

- `LogisticCalibrator(slope, intercept)`: Platt scaling。logit空間で線形変換します。
- `TemperatureCalibrator(temperature)`: temperature scaling。logitを温度で割ります。温度が1より大きいと0.5側へ寄ります。

routing用の `IScoreCalibrator` へのisotonic・board-size/phase bucketの追加は未実装です。isotonic・bucketの校正器は、確率的riskの校正（後述の「リスク校正と閾値profile」）で実装しています。追加時は同じI/Fを実装します。`version()` には校正parameterを含め、設定変更がhashへ反映されるようにします。

### 必須metadata

`calculate_confidence_scores()` は `CalibrationMetadata` を必ず付けます。

- `policy_id` / `policy_version`
- `calibrator_id` / `calibrator_version`
- `calibration_dataset_id`: 空の時は結果を作りません
- `board_size`
- `phase`: `opening`・`midgame`・`endgame` のいずれか。盤面parameterの `midgame_ply_begin` / `midgame_ply_end` から決めます
- `teacher_quality_min`: 0〜1
- `config_hash`: policy・calibrator・盤面parameterを固定順に直列化したFNV-1a 64bitの16桁16進数

### 検証と決定性

- 同じ入力と設定から同じ結果を返します（副作用なし）。
- policyの各出力、診断の寄与、calibratorの出力は有限値かつ0〜1でなければ拒否します（`std::invalid_argument`）。
- 盤面サイズがparameterと一致しない時、校正datasetが空の時、品質下限が0〜1外の時は拒否します。

### 診断

`ScoreDiagnostic` は、どの出力へどのfactorがどれだけ寄与したかを記録します。寄与の合計は出力値と一致します。欠損factorは寄与に含めず、出力全体に寄与が無い時だけ `defaulted` を立てます。低confidenceの理由はこの内訳から説明します。

### Routing

`route_to_trusted_lane(CalibratedRoutingScore, threshold)` は校正済みの総合値だけを閾値と比べます。`CalibratedRoutingScore` は集成体で、doubleから暗黙に作れません。そのため未校正値をhard routingへ使うと型で防げます。

### 判断

- 既定の重みや閾値は正しい定義ではなく、差替え可能な初期値です。
- 校正は総合値だけに適用します。他の出力は未校正のまま診断に出します。
- 評価器の不一致factor（`eval_model_disagreement`）が無いsampleは、epistemic_uncertaintyが1（不明）になり、総合値は0になります。多評価器のデータが無いsampleを信頼レーンへ入れないための安全側の既定値です。

## 校正評価（holdout）と regression gate

exact solverまたはstrong searchを教師にしたholdoutで、校正済みの総合信頼度が本当に「高いほど正しい」かを定量検証します（#202）。実装は `src/kadoka_othello/calibration_eval.hpp` と `src/calibration_eval.cpp` にあります。

```text
教師付き holdout（exact・strong search）
  -> evaluate_calibration_holdout()   全体と slice 別の指標（CalibrationEvalReport）
  -> calibration_report_to_json()     artifact（kadoka.calibration_report.v1）
  -> compare_calibration_reports()    候補 calibrator と基準の regression gate
```

### 教師と holdout

`TeacherLevel` は教師の品質を低い順に表します（game_result・single_engine・multi_engine_agreement・strong_search・exact）。holdout評価は `CalibrationEvalContext::min_teacher_level` 以上の教師だけを使い、既定は strong_search です。下限未満のsampleは捨てずに `excluded_low_teacher_count` へ件数を残します。

教師条件を満たすsampleが1件も無い時は報告を作りません。校正を評価しないまま信頼レーンへ進めないための安全側の既定値です。`sample_id` の重複も拒否します。

### 指標

`compute_calibration_metrics()` は1群の指標を計算します。群は全体・`board_size=8`・`phase=midgame`・`teacher=exact`・`tag=exact_endgame` などの slice です。

| 指標 | 意味 |
| --- | --- |
| ECE | 信頼度の区間（既定10）ごとに、正答率と平均confidenceの差の絶対値を件数で重み付けした平均 |
| Brier | confidence と正誤（1・0）の二乗誤差の平均 |
| NLL | 負の対数尤度の平均。確率は1e-6〜1-1e-6に丸める |
| AUROC | 信頼度の低さで誤りを検出する能力。正誤の両方が無い群では無し |
| 高confidence誤り率 | confidence が `high_confidence_threshold` 以上の中の誤りの割合 |
| false-safe | 信頼レーン（confidence が `trust_threshold` 以上）へ入ったのに誤っていた件数と、全件数に対する割合 |
| false-risk | 信頼レーン外へ回ったのに正しかった件数と、全件数に対する割合（再評価の無駄） |
| reliability bins | 区間ごとの件数・誤りの件数・平均confidence・正答率 |

件数0の群は指標を0にします（AUROCは無し）。slice には同じ `tag` を重ねて持つsampleを1回だけ入れます。

### Artifact

`calibration_report_to_json()` は次を書き出します。

- format（`kadoka.calibration_report.v1`）、calibrator の識別子と版、dataset の版、教師の下限
- 分割数と閾値、入力件数、除外件数
- 全体と各sliceの指標（reliability bin を含む）

ファイルの保存先は呼び出し側が決めます。計算自体は副作用を持ちません。同じholdoutからは同じJSONを返すように、sampleは `sample_id` 順に集計します。

### Regression gate

`compare_calibration_reports(candidate, baseline, profile)` は、新しいcalibratorや policy を旧版と比べ、次のどれかが起きたら失敗にします。

1. dataset の版・分割数・閾値が基準と違う（比べられないため失敗）
2. 必須 slice（既定は `teacher=exact`）が候補に件数を満たして無い
3. 全体の高confidence誤り率、または全体のECEが基準より悪化した
4. 基準で件数を満たす各sliceで、ECEが基準より増えた（既定 +0.01 まで）
5. 基準で件数を満たす各sliceで、候補のECEが絶対上限（既定 0.15）を超えた
6. 基準で件数を満たす各sliceで、高confidence誤り率が基準より増えた（既定は増加を許さない）
7. 基準にあるsliceが候補に無い、または候補の件数が足りない

基準の件数が `min_slice_count`（既定30）未満のsliceは比較せず `skipped_slice_count` に数えます。基準に高confidenceのsampleが無いsliceでは誤り率の比較を行いません。候補に高confidenceのsampleが無いことは、基準にある時だけ失敗にします。

閾値は `CalibrationGateProfile` で管理する差替え可能な初期値であり、正しい定義ではありません。テストは既定値を固定して、閾値が変わった時に気付けるようにします。

### 合成データでの検証

テスト `src/tests/calibration_eval_tests.cpp` は、盤面サイズ 6・8・10 と段階 opening・midgame・endgame の合成 exact holdout（各群40件、計360件）を作ります。次を確かめます。

- 盤面サイズ3群・段階3群・teacher=exact・tag=exact_endgame の計8 slice が揃い、JSON に出る。
- 同じ校正の候補は gate を通り、8 slice すべてを比較する。
- 10x10 だけ、または endgame だけ悪化した候補は、その slice の失敗として検出され、他の盤面サイズ・段階は失敗にならない。

合成データは実データの代わりではありません。学習データは使わず、リポジトリにも入れません。

### 残件（#202 のチェックボックスは未了のまま）

- exact solver・strong search の結果から holdout sample を生成する処理（教師付きの実データ）は未実装です。Multi-engine Relabelingの実装後に接続します。
- 6x6 / 8x8 / 10x10 と phase の実データの report と、3 盤面の regression 実行は、holdout の生成後に行います。
- routing用の `IScoreCalibrator` へ isotonic・board-size/phase別の校正器を追加する場合は、同じ gate へかけます（確率的riskの校正側は #280 で実装済みです）。

## リスク校正と閾値profile（#280）

確率的なrisk出力（壊滅的な手の確率と、regret閾値内の安全な手の確率）を、教師の正解に合わせて校正し、hard reject・soft penalty・信頼ガードの閾値判定へ使えるようにします。実装は `src/kadoka_othello/risk_calibration.hpp` と `src/risk_calibration.cpp` にあります。総合信頼度の校正（前節）とは別の経路で、既存の `LogisticCalibrator`・`TemperatureCalibrator`・`evaluate_calibration_holdout()` を再利用します。

```text
raw risk（未校正）     校正用dataset（training と分離）
  -> fit_risk_calibration_model()   Platt・温度・isotonic の校正器（targetごと、bucket別も可）
  -> calibrate_risk_score()         RiskScoreRecord（raw と calibrated を別フィールドで保存）
  -> decide_risk_filter()           CalibratedRiskScore と CalibratedRoutingScore だけを受け取る
  -> evaluate_risk_calibration()    holdoutでの指標と reliability artifact
```

### 出力と型

- `RiskRawScore` は未校正の `p_catastrophic` と `p_safe_within_regret` を持ちます。
- `CalibratedRiskScore` は校正済みの値だけを持つ別の型で、未校正の値から直接作れません。閾値判定の入力は、この型と `CalibratedRoutingScore` だけです。
- `RiskScoreRecord` は raw と calibrated を別フィールドで保存し、target ごとに使った bucket 名（`board=8;phase=midgame`、無ければ `global`）も残します。
- 任意項目の「expected regret 区間」は未実装です（残件）。

### 校正器

| 方式 | 内容 | fit |
| --- | --- | --- |
| Platt | logit空間の傾きと切片 | Newton法（正則化つき、傾き・切片は±50で挟む） |
| temperature | logitを温度で割る | 黄金分割探索（温度の対数を0.05〜20で探す） |
| isotonic | 単調増加の階段関数 | pool adjacent violators |

`RiskCalibrationOptions::use_buckets` が真なら、board_size と phase の bucket ごとに別の校正器を作ります。bucket の件数が `min_bucket_samples`（既定30）未満、または正誤の片方しか無い時は、その bucket を作らず global の校正器へ落とします。Platt と温度は既存の校正器クラスへ委譲し、式を二重実装しません。

### 校正 dataset と training dataset の分離

`fit_risk_calibration_model()` は次を拒否します。

- 校正 dataset と training dataset の版が同じ
- 学習に使った `sample_id`（`RiskFitContext::training_sample_ids`）が校正 sample に含まれる
- `sample_id` の重複
- 版・識別子の空

未校正の score で hard reject しないため、閾値判定は校正済みの型だけを受け取ります。

### Threshold profile

`RiskThresholdProfile` の項目と既定値（すべて差替え可能な初期値であり、正しい定義ではありません）は次の通りです。

| 項目 | 既定 | 意味 |
| --- | --- | --- |
| `hard_reject_threshold` | 0.9 | 校正済み `p_catastrophic` がこれ以上で hard reject の候補 |
| `soft_penalty_threshold` | 0.5 | 校正済み `p_catastrophic` がこれ以上で soft penalty（hard 以下であること） |
| `minimum_confidence` | 0.5 | routingの校正済み総合信頼度がこれ未満なら hard reject せず soft penalty に留める |
| `safe_probability_threshold` | 0.5 | 校正済み `p_safe_within_regret` がこれ以上の手を安全手とする |
| `minimum_safe_moves` | 1 | hard reject 後に残すべき安全手の最低数 |
| `least_bad_fallback` | `lowest_catastrophic` | 安全手が足りない時、全候補の中で `p_catastrophic` が最小の手を選ぶ |

`RiskThresholdProfileSet` は既定 profile と上書きを持ちます。上書きのキーは `board=8;phase=midgame`・`board=8`・`phase=endgame` の形式で、選択は両方一致、盤面のみ、段階のみ、既定の順に最も具体的なものを使います。

`decide_risk_filter()` の規則は次の通りです。

1. 総合信頼度が `minimum_confidence` 以上の候補だけ hard reject の判定を信頼する。
2. 信頼済みで `p_catastrophic` が `hard_reject_threshold` 以上の候補を hard reject する。
3. hard reject されず `p_safe_within_regret` が閾値以上の候補を安全手とする。
4. 安全手が `minimum_safe_moves` 以上あれば、残りから安全手を優先して選ぶ。
5. 足りなければ least_bad fallback として、全候補の中で `p_catastrophic` が最小の手を選ぶ。

### 評価指標と reliability artifact

`evaluate_risk_calibration()` は、壊滅的 target と安全 target のそれぞれについて、校正前後の指標を `CalibrationEvalReport` で作ります。指標は Brier・ECE・NLL・reliability bin を含みます。壊滅的 target は「安全である」を正解にして信頼度 `1 - p_catastrophic` で評価します。

hard reject の指標（`RiskHardMetrics`）は次を数えます。

- precision と recall（壊滅的な手を基準にする）
- coverage（hard filter された手の割合）
- false-safe（壊滅的なのに hard reject されず残った件数と割合。最も危険な誤り）
- false-risk（hard reject されたのに壊滅的でなかった件数と割合）

`risk_calibration_report_to_json()` は `kadoka.risk_calibration_report.v1` を書き、校正前後の `CalibrationEvalReport` を既存の `calibration_report_to_json()` の出力のまま埋め込みます。reliability artifact は bin を含みます。

### 方式の比較と決定性

`compare_risk_calibration_methods()` は同じ calibration と holdout で Platt・温度・isotonic を fit し、校正後の Brier・ECE・NLL を方式ごとに並べます。同じ入力からは同じモデルと報告を返します。

### JSON の往復

- `risk_calibration_model_to_json()` と `parse_risk_calibration_model()`（`kadoka.risk_calibration_model.v1`）
- `risk_threshold_profiles_to_json()` と `parse_risk_threshold_profiles()`（`kadoka.risk_threshold_profile.v1`）

数値は17桁で書き、読み直して書き直すと同じ文字列になります。非有限の数値は書き出しを拒否します。

### 残件

- expected regret 区間の校正（任意項目）は未実装です。
- 実データの holdout（exact・strong search を教師にした sample）への接続と、6x6・8x8・10x10 の全 phase での評価は、holdout の生成後に行います。
- 既定の閾値（0.9・0.5 など）は実データで決めるまでの初期値です。

## 防御的な候補選択（#281）

合法手の候補群に #280 の `decide_risk_filter()` を適用し、危険な手を候補から外して1手を選ぶ層です。実装は `src/kadoka_othello/defensive_selection.hpp` と `src/defensive_selection.cpp` にあります。閾値判定そのものは #280 の規則を再利用し、ここでは候補集合の作成・同点の扱い・診断だけを追加します。

```text
合法手の候補（DefensiveCandidate: 位置・校正済み risk・routing・任意の通常評価値）
  -> decide_risk_filter()          hard reject・安全手・least_bad（#280 の規則）
  -> 同点の tie-break               任意。通常評価値の高い手を選ぶ
  -> 除外後の候補集合               hard reject されずに残った候補（least_bad 時は全候補）
  -> AIDecision（Move）・診断・JSON  kadoka.defensive_selection.v1
```

### 規則

- 候補が空の時は合法手が無いものとして `Pass` を返します。候補集合が空になるのはこの場合だけです。
- hard reject された候補は候補集合から除きます。ただし全候補が危険（all-risky）の時や、安全手が `minimum_safe_moves` に足りない時は least_bad fallback になり、全候補を残したうえで `p_catastrophic` が最小の手を選びます。
- 同点の扱いは次の通りです。
  - 既定では、同じ順序キーの候補のうち盤上の添字が最も小さい手を選ぶ。
  - `use_normal_value_tie_break` が真で、同点の全候補に通常評価値がある時は、その評価値が最大の手を選ぶ（同値なら添字の小さい方）。
  - least_bad の同点も同じ規則で決まり、決定的です。
- 盤上の位置の重複、通常評価値の非有限、profile の不正は `std::invalid_argument` で拒否します。
- 入力を変更せず、同じ入力からは同じ結果を返します。

### 診断

`DefensiveSelectionResult` は次を持ちます。

- `decision`（Move または Pass）。`validate_ai_decision()` の不変条件を満たします。
- `chosen_index`・`remaining_indices`（除外後の候補の添字）。
- `candidates`（候補ごとの `reason`（`hard_reject`・`soft_penalty`・`safe`・`neutral`）、`removed`、判定フラグ）。
- `diagnostics`（使った閾値、候補・信頼・hard reject・soft penalty・安全・残りの件数、`all_risky`、`least_bad_used`）。

`defensive_selection_to_json()` は上の内容を `kadoka.defensive_selection.v1` の JSON 文字列にします。

### 検証

`kadoka_defensive_selection_tests` は次を確かめます。

- 危険な手の除外と安全手の選択、信頼できない高リスクは除外しないこと。
- all-risky の fixture で最小 risk の手を選び、候補集合を空にしないこと。
- 安全手が最低数に足りない時の least_bad。
- 通常評価値の tie-break の有効・無効と、一部だけ評価値がある時に使わないこと。
- 同じ入力で同じ結果になること、合法手が無い時の Pass、不正な入力の拒否、JSON の内容。

## 悲観的な浅い探索と CVaR 方式（#282）

根の合法手を、相手の報復を見た悲観的なスコアで評価する層です。実装は `src/kadoka_othello/pessimistic_search.hpp` と `src/pessimistic_search.cpp` にあります。局面の評価は外から渡す `PositionValueFunction` に任せ、本層は探索・スコア化・予算・診断だけを持ちます。危険手の除外は #280 の `decide_risk_filter()` と #281 の `select_defensive_move()` を再利用します。

```text
根の合法手
  -> 1手評価（相手の応手を見ない。予算の対象外）  探索順と fallback に使う
  -> 相手の応手ごとの葉（depth 2 では自分の最善の返し）  予算と期限で有界
  -> スコア（normal_value・worst_case・lower_quantile・cvar）
  -> 破局の証明（catastrophe_threshold 以下）
  -> apply_pessimistic_risk_filter()  学習 risk と合わせ、#281 の規則で危険手を除く
```

### 方式

- `normal_value`: 1手評価そのものをスコアにする比較用の既定方式。探索をしません。
- `worst_case`: 相手の全応手の中で最も悪い値（worst-case baseline）。
- `lower_quantile`: 応手の値を昇順に並べた時の `quantile_alpha` 分位の値（alpha が 0 なら最悪値）。
- `cvar`: 最悪側 `quantile_alpha` 割の平均（最低1件）。alpha が 0 のものは不正として拒否します。

方式は `PessimisticOptions::scoring` で差し替えます。同じ入力で方式だけを替えると、選ぶ手が変わり得ます。

### 報復の深さ

- `punishment_depth` が 1 の時は、相手の応手の後の評価を見ます。
- 2 の時は、加えて相手の応手の後に根の側が返せる手のうち、最善の返しの評価を見ます（返せない時は応手の後の評価）。
- 1 か 2 以外は `std::invalid_argument` で拒否します。

### 有界性

- 探索のノード数は `SearchBudget::max_nodes`、時間は `max_time_ms`（期限が無い時だけ開始時刻から換算）と `SearchDeadline` で制限します。判定は `decide_completion()` を葉ごとに行います。
- 1手評価は合法手の件数分だけ行い、予算の対象外です（`one_ply_evaluations` として計上）。
- 途中で止まった候補は破棄し、スコアを持たせません。確定した候補が1件も無い時は、1手評価の最大の手を fallback として使い `fallback_used` を真にします。
- 結果は `status`（`CompletionStatus`）を持ち、`is_exact()` は `Complete` の時だけ真です。

### 選択と risk filter への統合

- 候補の選択は、確定した候補のうち破局と証明されていないものを優先し、その中でスコアが最大の手を選びます（同点は盤上の添字が小さい方）。
- `catastrophe_threshold` 以下のスコアの手は破局と証明されます。`apply_pessimistic_risk_filter()` では、その手の `p_catastrophic` を 1、`p_safe_within_regret` を 0 に上書きします。これは学習モデルの校正値ではなく探索の結果による上書きです。
- 探索が途中で止まっていた時は、学習 risk との統合を行わず `std::nullopt` を返します。呼び出し側は `search.decision`（fallback を含む）を使います。
- 全手が危険な時（least_bad）は #281 の結果をそのまま使います。

### 遅延の指標

`PessimisticSearchResult::metrics`（`PessimisticLatencyMetrics`）は次を持ちます。

- `elapsed_ms`: 探索の開始から終了までの経過時間（`now` 関数で測る）。
- `root_move_count`・`one_ply_evaluations`・`search_nodes`・`evaluated_candidates`: 合法手、1手評価、葉の評価、確定した候補の件数。

`pessimistic_search_to_json()` は上の内容を `kadoka.pessimistic_search.v1` の JSON 文字列にします。

### 検証

`kadoka_pessimistic_search_tests` は次を確かめます。

- 方式の差し替えで選ぶ手が変わること（通常評価と worst-case の違いを、隅を奪う応手がある決定的な局面で確かめる）。
- 分位と CVaR の alpha が 0 に近い時、worst-case と一致すること。
- 深さ 2 が深さ 1 より多くの葉を評価し、完了した深さを 2 と報告すること。
- ノード数の上限と期限（fake clock）で止まり、fallback を返すこと。`max_time_ms` が期限の無い時に換算されること。
- 遅延の指標が件数と経過時間を返すこと。合法手が無い時の Pass。
- 探索が証明した破局が、安全な校正値を持っていても risk filter で選ばれないこと。
- 途中で止まった探索は学習 risk と統合されないこと。
- 不正な設定と非有限の評価値の拒否、JSON の内容。

### 残件

- 報復の深さは 1 と 2 のみです。より深い探索は、有界性の規則を保ったまま別に設計します。
- 既定の alpha（0.25）と破局の閾値は、実データで決めるまでの初期値です。
- 実際の学習モデルの risk と評価関数（script evaluator）の接続は、評価を行う層で別に行います。

## 盤面size別parameter

`ConfidenceBoardParameters` を6x6 / 8x8 / 10x10で別設定できる。

設定例:

- exact solver候補とするempty count閾値
- midgame ply範囲
- high-confidence audit threshold/rate
- depth/nodes/simulations normalize scale
- disagreement/variance scale

`default_confidence_board_parameters()` は初期値を返す。

現在のexact empty threshold初期値:

- 6x6: 12
- 8x8: 14
- 10x10: 10

これらはsolver性能や計算環境に合わせて変更可能なparameterであり、Game ruleではない。

### 設定の検証（#31）

`ConfidenceBoardParameters` は、評価と選択の入口で次の条件を検証します。違反した時は `std::invalid_argument` を投げ、評価・選択・計画器は結果を返しません。

- `depth_scale` / `nodes_scale` / `simulations_scale` / `candidate_gap_scale` / `value_disagreement_scale` / `eval_disagreement_scale` / `monte_carlo_variance_scale` は有限かつ0より大きい。priority の除算に使うため、0・負数・NaN・無限大を拒否する。
- `high_confidence_threshold` と `high_confidence_audit_rate` は有限かつ0〜1。
- `midgame_ply_begin` は `midgame_ply_end` 以下。

検証は `BaselineConfidenceCalculator::evaluate()`、`select_reanalysis_samples()`、`ReanalysisStreamPlanner` の構築時に行い、有効な設定では `confidence`・`uncertainty`・`reanalysis_priority` が常に有限になります。

## Priority sampler

`select_reanalysis_samples()` はbudget `max_samples` 内で再評価対象を選ぶ。

基本順:

1. sampleごとにcalculatorでestimate
2. high-confidence sampleを設定確率でrandom audit。監査の件数は `ceil(既定の audit_max_budget_share × max_samples)` で上限を決め、抽選値の小さい順に取る
3. 残り枠を `reanalysis_priority` 降順で埋める（同じ priority なら入力の番号が小さい方）

high-confidenceの母集団が大きくても監査は上限で止まるため、priority の枠が0になりません。抽選値は候補の source・game・ply と seed から決まる値（FNV-1a + splitmix64）で、入力の並び順に依りません。同じ候補・seedなら同じ結果を返します。

random auditはexplicit seedを受け、test/experimentを再現可能にする。

### 予算つき再評価計画

`plan_reanalysis_queue()` は、候補一覧から件数・計算量・quotaの予算内で再評価対象を選び、選択理由を `ReanalysisPlan` に残します。既存の `select_reanalysis_samples()` は件数だけの互換APIとして残します。

```text
ReanalysisInput（source_id・sample・compute_cost）
  -> IConfidenceCalculator で推定
  -> 理由の判定（low-confidence・disagreement・close-candidate・exact-solvable）
  -> ranking_score = reanalysis_priority + 理由加点
  -> 並べ替え（同点は source_id・game_id・ply の順）
  -> random audit -> source飢餓防止 -> 残り枠を ranking 順に埋める
  -> ReanalysisPlan（選択順と provenance）
```

#### 理由

| 理由 | 判定 | 既定の加点 |
| --- | --- | --- |
| `low_confidence` | confidence が `low_confidence_threshold`（0.5）未満 | 0.25 |
| `disagreement` | 不一致factor（move・value・eval）のどれかが `disagreement_threshold`（0.5）以上 | 0.25 |
| `close_candidate` | `top_candidate_gap` が `close_candidate_gap`（0.1）未満 | 0.1 |
| `exact_solvable` | exact候補で `exact_endgame_agreement` が未取得 | 0.25 |
| `random_audit` | 高confidenceのsampleを設定確率で選んだ（explicit seed） | 加点なし |

加点は並べ替えにだけ使い、confidence・校正値・routingには影響させません。

#### 予算

`ReanalysisBudget` は次の上限を持ちます。

- `max_samples`: 選ぶ最大件数
- `max_compute_cost`: 選んだ候補の `compute_cost` の合計上限（既定は無制限）
- `quota.max_per_source`: 1つのsourceから選ぶ最大件数（0は無制限）
- `quota.max_per_slice`: 1つのsliceから選ぶ最大件数（0は無制限）

sliceは盤面sizeと段階の組で、`8x8/midgame` の形式です。予算に収まらない候補は飛ばし、残りの予算で収まる候補を選びます。`compute_cost` は呼び出し側が与える見積もりで、計画は実測時間を見ません。

#### 飢餓防止

件数の予算がある限り、sourceごとに最低1件を選びます。ranking上位の候補だけで枠が埋まり、一部のsourceが一度も選ばれない状態を防ぎます。件数がsource数より少ない時は、ranking上位のsourceから順に選びます。選択段階は `source_floor` として記録します。

#### 監査（random audit）の上限・下限と分離

高confidenceのsampleを監査へ回す件数は、`ReanalysisPolicy` の次の値で挟みます。

- `audit_rate_floor` / `audit_rate_ceiling`（0〜1、既定は0と1）: 盤面parameterの `high_confidence_audit_rate` を、この範囲へ収めて使います。上限0なら監査しません。下限1なら全件を監査します。
- `audit_max_budget_share`（0〜1、既定0.25）: 監査に使う件数の上限を `ceil(audit_max_budget_share × max_samples)` で決めます。0なら監査しません。

監査は抽選値の小さい順（入力の並びに依らない）に取るため、監査の上限を決めておけば残りの枠は low-confidence などの priority に残ります。監査は `source` と `slice`（盤面size×段階）のquotaにも従うので、1つのsourceや盤面sizeへ偏りません。

同じ候補・設定・seedでは、監査の選択も含めて同じ計画を返します。入力順を変えても結果は変わりません（テストで確かめています）。

#### 決定性とprovenance

- 同じ候補・設定・seedからは同じ計画を返します。候補の入力順を変えても、選ばれる候補と順序は変わりません。
- `reanalysis_plan_to_json()` は、選択項目ごとに game_id・ply・source_id・slice_id・段階（`random_audit`・`source_floor`・`priority`）・理由・ranking_score・推定値・compute_cost・calculator_id を書き出します。
- JSONの保存先は呼び出し側が決めます。計画自体はファイルを書きません。

#### 判断

- 理由の閾値と加点は差替え可能な初期値であり、正しい定義ではありません。
- 件数だけの `select_reanalysis_samples()` と違い、予算は件数・計算量・quotaの3つで決めます。
- 既存の random audit は計画の最初の段階として残し、高confidenceを完全には信用しない方針を変えません。

## High-confidence audit

高confidenceを完全には信用しない。

`high_confidence_threshold` 以上のsampleも `high_confidence_audit_rate` の確率で再評価対象へ入れる。

これにより、

- confidence model自体の系統誤差
- Dataset shift
- 未知の難局
- 「自信満々に間違う」sample

を継続監査できる。

## Exact endgame routing

次のいずれかで `exact_endgame_candidate` にできる。

- `empty_count <= exact_endgame_empty_threshold`
- `exact_endgame_available >= 0.5`

exact candidateで `exact_endgame_agreement` がまだ無い場合、baseline priorityを上げる。

exact result取得後はagreementをfactorへ保存し、推定評価との一致度を後から再計算できる。

## Core / Runtime境界

confidence factorはCore stateへ追加しない。

Coreからの正規入力は引き続き:

- board
- side-to-move
- time

legal moves、mobility、candidate、confidence等はCreator/Dataset/AI内部で派生する。

大量対局のRuntime hot pathへconfidence calculator/samplerを依存させない。

## 次工程

#3 Multi-engine Relabelingはこのsample/factor/samplerを利用して、

- AI間で割れた局面
- Monte Carlo varianceの高い局面
- exact候補
- low-confidence局面
- random audit局面

へ再評価budgetを集中できる。
