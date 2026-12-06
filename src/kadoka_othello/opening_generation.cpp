#include "kadoka_othello/opening_generation.hpp"

#include <exception>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/json_reader.hpp"
#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::opening_generation {

namespace {

// 文字列の sha256 を sha256:<hex> の形で返す
std::string sha256_tagged(const std::string& text) {
    Sha256Hasher hasher;
    hasher.update(reinterpret_cast<const unsigned char*>(text.data()), text.size());
    return "sha256:" + hasher.finish_hex();
}

}  // namespace

/*
{
  "責務": { "stage_kind_name": "StageKind を書式用の snake_case 文字列にする（#290）" },
  "引数": { "kind": "段階の種類" },
  "戻り値": { "string": "段階の名前" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string stage_kind_name(StageKind kind) {
    switch (kind) {
        case StageKind::Collect: return "collect";
        case StageKind::Aggregate: return "aggregate";
        case StageKind::Mine: return "mine";
        case StageKind::Relabel: return "relabel";
        case StageKind::WorstReplyAudit: return "worst_reply_audit";
        case StageKind::Propose: return "propose";
        case StageKind::Train: return "train";
        case StageKind::BuildBundle: return "build_bundle";
        case StageKind::Benchmark: return "benchmark";
        case StageKind::Gate: return "gate";
        case StageKind::Promote: return "promote";
    }
    throw std::invalid_argument("opening generation: 未知の段階です");
}

/*
{
  "責務": { "stage_state_name": "StageState を書式用の文字列にする（#290）" },
  "引数": { "state": "状態" },
  "戻り値": { "string": "pending・running・succeeded・failed・blocked・skipped のいずれか" },
  "エラー": { "std::invalid_argument": "未知の値の時" }
}
*/
std::string stage_state_name(StageState state) {
    switch (state) {
        case StageState::Pending: return "pending";
        case StageState::Running: return "running";
        case StageState::Succeeded: return "succeeded";
        case StageState::Failed: return "failed";
        case StageState::Blocked: return "blocked";
        case StageState::Skipped: return "skipped";
    }
    throw std::invalid_argument("opening generation: 未知の状態です");
}

/*
{
  "責務": { "stage_id_of": "段階の識別子を、種類・入力の checksum・設定の hash・コードの版から作る（#290）" },
  "処理": ["固定の書式の文字列を sha256 で hash にする。同じ入力なら同じ値になる"],
  "引数": { "kind": "段階の種類", "input_checksums": "入力の checksum", "config_hash": "設定の hash", "code_version": "コードの版" },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし"
}
*/
std::string stage_id_of(StageKind kind, const std::vector<std::string>& input_checksums,
                        const std::string& config_hash, const std::string& code_version) {
    std::ostringstream text;
    text << stage_kind_name(kind) << "|";
    for (const auto& c : input_checksums) text << c << ",";
    text << "|" << config_hash << "|" << code_version;
    return sha256_tagged(text.str());
}

/*
{
  "責務": { "run_generation": "世代の計画を順に実行する。成功済みは再利用し、失敗・ゲート不合格の後は昇格しない（#290）" },
  "処理": [
    "計画の順に段階を見る。前段が failed・blocked なら以降は blocked にする",
    "stage_id を入力から作り、store に成功済みがあれば実行せず再利用する",
    "mine が 0 件でも audit は実行する。coverage は unverified にして完全とは扱わない",
    "build_bundle の seed が config の seed と違えば failed（seed_route_changed）にする",
    "promote は、直前の gate が promotable の時だけ実行する。gate が無ければ blocked（gate_missing）、不合格なら blocked（gate_rejected）",
    "dry_run の時は promote を skipped にし、decision を dry_run にする"
  ],
  "引数": { "plan": "段階の計画", "store": "成果物の保存先", "config_hash": "設定の hash", "code_version": "コードの版", "seed_checksum": "config の seed の checksum", "dry_run": "true なら promote しない" },
  "戻り値": { "GenerationRun": "実行の結果" },
  "副作用": "store に成功した段階の出力を追加する。champion の pointer は promote の executor だけが変える",
  "エラー": { "std::invalid_argument": "計画が空、または promote が最後でない時" }
}
*/
GenerationRun run_generation(const std::vector<StagePlan>& plan, ArtifactStore& store,
                             const std::string& config_hash, const std::string& code_version,
                             const std::string& seed_checksum, bool dry_run) {
    if (plan.empty()) {
        throw std::invalid_argument("opening generation: 計画が空です");
    }
    for (std::size_t i = 0; i + 1 < plan.size(); ++i) {
        if (plan[i].kind == StageKind::Promote) {
            throw std::invalid_argument("opening generation: promote は最後の段階にしてください");
        }
    }

    GenerationRun run;
    std::string prev_output;  // 直前の段階の成果物の checksum（最初の段階は空）
    bool blocked = false;
    std::string block_reason;
    bool gate_seen = false;
    bool gate_ok = false;
    bool failed_any = false;
    std::vector<std::string> ids;

    for (const StagePlan& stage : plan) {
        StageRecord rec;
        rec.kind = stage.kind;
        const std::vector<std::string> inputs = prev_output.empty() ? std::vector<std::string>{}
                                                                    : std::vector<std::string>{prev_output};
        rec.stage_id = stage_id_of(stage.kind, inputs, config_hash, code_version);
        ids.push_back(rec.stage_id);

        if (blocked) {
            rec.state = StageState::Blocked;
            rec.failure = block_reason;
            run.records.push_back(rec);
            continue;
        }
        if (stage.kind == StageKind::Promote) {
            if (dry_run) {
                rec.state = StageState::Skipped;
                rec.failure = "dry_run";
                run.records.push_back(rec);
                run.decision = "dry_run";
                continue;
            }
            if (!gate_seen || !gate_ok) {
                rec.state = StageState::Blocked;
                rec.failure = gate_seen ? "gate_rejected" : "gate_missing";
                run.records.push_back(rec);
                blocked = true;
                block_reason = rec.failure;
                run.decision = gate_seen ? "rejected" : "blocked";
                continue;
            }
        }

        // 成功済みの成果物があれば再実行しない（resume・二重登録の防止）
        const auto hit = store.succeeded.find(rec.stage_id);
        StageOutput out;
        if (hit != store.succeeded.end()) {
            out = hit->second;
            rec.reused = true;
        } else {
            StageInput input{rec.stage_id, inputs, config_hash, code_version};
            try {
                out = stage.run(input);
            } catch (const std::exception& ex) {
                rec.state = StageState::Failed;
                rec.failure = ex.what();
                run.records.push_back(rec);
                blocked = true;
                failed_any = true;
                block_reason = "upstream_failed";
                continue;
            }
            if (stage.kind == StageKind::BuildBundle && out.seed_checksum != seed_checksum) {
                rec.state = StageState::Failed;
                rec.failure = "seed_route_changed";
                run.records.push_back(rec);
                blocked = true;
                failed_any = true;
                block_reason = "upstream_failed";
                continue;
            }
            store.succeeded[rec.stage_id] = out;
        }

        rec.state = StageState::Succeeded;
        rec.output_checksum = out.artifact_checksum;
        rec.summary = out.summary;
        run.records.push_back(rec);

        if (stage.kind == StageKind::Mine) run.frontier_count = out.frontier_count;
        if (stage.kind == StageKind::Gate) {
            gate_seen = true;
            gate_ok = out.promotable;
        }
        if (stage.kind == StageKind::Promote) {
            run.decision = rec.reused ? "accepted_previously" : "accepted";
            run.champion_changed = !rec.reused;
        }
        prev_output = out.artifact_checksum;
    }

    if (failed_any) run.decision = "failed";
    if (run.decision.empty()) run.decision = "incomplete";
    run.coverage = run.frontier_count > 0 ? "covered" : "unverified";

    std::string joined;
    for (const auto& id : ids) joined += id + "|";
    run.generation_id = sha256_tagged(joined + config_hash + "|" + seed_checksum);
    return run;
}

/*
{
  "責務": { "generation_run_to_json": "実行の結果を kadoka.generation_manifest.v1 の JSON にする（#290）" },
  "引数": { "run": "実行の結果" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
std::string generation_run_to_json(const GenerationRun& run) {
    std::ostringstream out;
    out << "{\n  \"format\": " << json_quote(kGenerationManifestFormat) << ",\n";
    out << "  \"generation_id\": " << json_quote(run.generation_id) << ",\n";
    out << "  \"decision\": " << json_quote(run.decision) << ",\n";
    out << "  \"champion_changed\": " << (run.champion_changed ? "true" : "false") << ",\n";
    out << "  \"frontier_count\": " << run.frontier_count << ",\n";
    out << "  \"coverage\": " << json_quote(run.coverage) << ",\n";
    out << "  \"stages\": [\n";
    for (std::size_t i = 0; i < run.records.size(); ++i) {
        const auto& r = run.records[i];
        out << "    {\"stage_id\": " << json_quote(r.stage_id)
            << ", \"kind\": " << json_quote(stage_kind_name(r.kind))
            << ", \"state\": " << json_quote(stage_state_name(r.state))
            << ", \"reused\": " << (r.reused ? "true" : "false")
            << ", \"output_checksum\": " << json_quote(r.output_checksum)
            << ", \"failure\": " << json_quote(r.failure) << "}"
            << (i + 1 == run.records.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::opening_generation
