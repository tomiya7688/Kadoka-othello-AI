#include "kadoka_othello/opening_cycle.hpp"

#include <algorithm>
#include <cstdio>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#include "kadoka_othello/sha256.hpp"

namespace kadoka::othello::opening_cycle {

namespace {

// 文字列を JSON の文字列リテラルにする（引用符・改行・制御文字を逃がす）
std::string json_quote(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(static_cast<unsigned char>(c)));
                    out += buf;
                } else {
                    out += c;
                }
        }
    }
    out += "\"";
    return out;
}

// 局面の座標を "行,列" の文字列にする（checksum の材料に使う）
std::string position_text(Position p) {
    return std::to_string(p.row) + "," + std::to_string(p.col);
}

// 段階の中身の checksum。段階の名前・前段の checksum・中身の正準形から決まる
std::string digest_of(const std::string& stage, const std::string& prev, const std::string& body) {
    return "sha256:" + sha256_hex(stage + "|" + prev + "|" + body);
}

// "a,b,c" を要素に分ける。空の要素は作らない
std::vector<std::string> split_routes(const std::string& joined) {
    std::vector<std::string> out;
    std::string cur;
    for (const char c : joined) {
        if (c == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

// 段階の入力に対応する中身を読む。無ければ resume の前提が崩れているので失敗にする
const CyclePayload& payload_of(const opening_generation::StageInput& input, const CyclePayloadStore& payloads) {
    if (input.input_checksums.empty()) throw std::runtime_error("input_checksum_missing");
    const auto it = payloads.find(input.input_checksums.front());
    if (it == payloads.end()) throw std::runtime_error("payload_missing");
    return it->second;
}

// 段階の成果物を保存し、checksum を返す。中身は checksum を鍵に残す
std::string save_payload(CyclePayloadStore& payloads, const std::string& stage, const std::string& prev,
                         const std::string& body, CyclePayload payload) {
    const std::string checksum = digest_of(stage, prev, body);
    payloads[checksum] = std::move(payload);
    return checksum;
}

}  // namespace

/*
{
  "責務": { "book_checksum_of": "book の entries から checksum を作る。局面キーの昇順に固定して hash にする（#71）" },
  "処理": ["局面キー・手の行・entry_id を昇順に連結し、sha256 にする。入力の順序には依らない"],
  "引数": { "entries": "局面キーから entry への対応" },
  "戻り値": { "string": "sha256:<64桁>" },
  "副作用": "なし"
}
*/
std::string book_checksum_of(const std::map<std::string, book_proposal::ChampionEntryView>& entries) {
    // std::map は昇順なので、そのまま連結すれば入力の順序に依らない
    std::string text;
    for (const auto& [key, entry] : entries) {
        text += key + "|" + position_text(entry.move) + "|" + entry.entry_id + "|" +
                (entry.seed_locked ? "1" : "0") + "\n";
    }
    return "sha256:" + sha256_hex(text);
}

/*
{
  "責務": { "run_opening_cycle": "collect から promote までの 1 周を、段階の中身を次の段階へ渡しながら実行する（#71）" },
  "処理": [
    "collect: off-book の観測だけを残し、合法手の無い観測は除く",
    "aggregate: 局面キーごとに頻度を合計し、不確かさは最大を取り、route を連結する",
    "mine: 頻度と不確かさの積で順位を付け、min_frequency 以上を budget の件数まで選ぶ",
    "relabel: 選んだ局面を run_relabel_batch で engine に評価させる",
    "worst_reply_audit: 危険フラグを frontier の局面に対応させ、未監査は危険扱いにする",
    "propose: make_proposal で提案を作り、resolve_conflicts で衝突を hold にする",
    "train: 呼び出し側の学習関数で model を作る。学習関数が無ければ失敗にする",
    "build_bundle: seed の checksum を確かめ、eligible の提案から bundle の checksum を作る",
    "gate: eligible が 1 件以上、holdout の改善が下限以上、global の退行が上限以下の時だけ合格にする",
    "promote（任意）: gate が合格の時だけ、eligible の提案を次の正式版へ反映する",
    "各段階の中身は checksum を鍵に payloads へ保存し、次の段階は前段の checksum から読む"
  ],
  "引数": {
    "observations": "対局から集めた観測の一覧",
    "champion": "周の開始時の正式版（checksum は entries から作り直す）",
    "options": "1 周の設定",
    "store": "段階の成果物の保存先（再実行時に同じ store を渡す）",
    "payloads": "成果物の中身の保存先（store と組で同じものを渡す）",
    "dry_run": "true なら promote しない"
  },
  "戻り値": { "OpeningCycleReport": "1 周の結果。champion は gate 合格の時だけ変わる" },
  "副作用": "store と payloads に成功した段階の情報を追加する。正式版の pointer は変えない（呼び出し側が champion_after を採用する）",
  "エラー": { "std::invalid_argument": "engine が空の時。train が未設定なら train の段階が失敗し、run の decision は failed になる" }
}
*/
OpeningCycleReport run_opening_cycle(const std::vector<Observation>& observations, const ChampionBook& champion,
                                     const CycleOptions& options, opening_generation::ArtifactStore& store,
                                     CyclePayloadStore& payloads, bool dry_run) {
    if (options.engines.empty()) throw std::invalid_argument("engines_empty");

    // 正式版の checksum は entries から作り直し、渡された値を信用しない
    ChampionBook start = champion;
    start.checksum = book_checksum_of(start.entries);

    // 段階の計画。各段階は前段の中身を checksum 経由で読み、自分の中身を次へ渡す
    std::vector<opening_generation::StagePlan> plan;

    // collect: off-book の観測だけを残す（合法手の無い観測は除く）
    plan.push_back({opening_generation::StageKind::Collect, false, [&](const opening_generation::StageInput& in) {
        CyclePayload cur;
        for (const Observation& o : observations) {
            if (o.on_book) continue;
            if (o.legal_moves.empty()) {
                ++cur.dropped_no_legal_moves;
                continue;
            }
            cur.observations.push_back(o);
        }
        cur.off_book_count = cur.observations.size();
        std::string body;
        for (const Observation& o : cur.observations) body += o.position_key + "|" + o.route_id + "\n";
        opening_generation::StageOutput out;
        out.summary = "off_book=" + std::to_string(cur.off_book_count);
        out.artifact_checksum = save_payload(payloads, "collect", "", body, cur);
        static_cast<void>(in);
        return out;
    }});

    // aggregate: 局面キーごとに頻度を合計し、不確かさは最大、route は連結する
    plan.push_back({opening_generation::StageKind::Aggregate, false, [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        std::map<std::string, Observation> merged;
        std::map<std::string, std::vector<std::string>> routes;
        for (const Observation& o : prev.observations) {
            auto [it, inserted] = merged.try_emplace(o.position_key, o);
            if (!inserted) {
                it->second.frequency += o.frequency;
                it->second.uncertainty = std::max(it->second.uncertainty, o.uncertainty);
            }
            routes[o.position_key].push_back(o.route_id);
        }
        CyclePayload cur = prev;
        cur.observations.clear();
        for (auto& [key, o] : merged) {
            auto& list = routes[key];
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
            std::string joined;
            for (const std::string& r : list) joined += (joined.empty() ? "" : ",") + r;
            o.route_id = joined;
            cur.observations.push_back(o);
        }
        std::string body;
        for (const Observation& o : cur.observations) {
            body += o.position_key + "|" + std::to_string(o.frequency) + "|" + o.route_id + "\n";
        }
        opening_generation::StageOutput out;
        out.summary = "aggregated=" + std::to_string(cur.observations.size());
        out.artifact_checksum = save_payload(payloads, "aggregate", in.input_checksums.front(), body, cur);
        return out;
    }});

    // mine: 頻度と不確かさの積で順位を付け、budget の件数まで選ぶ
    plan.push_back({opening_generation::StageKind::Mine, false, [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        std::vector<const Observation*> ranked;
        for (const Observation& o : prev.observations) {
            if (o.frequency >= options.min_frequency) ranked.push_back(&o);
        }
        std::stable_sort(ranked.begin(), ranked.end(), [](const Observation* a, const Observation* b) {
            const double sa = static_cast<double>(a->frequency) * a->uncertainty;
            const double sb = static_cast<double>(b->frequency) * b->uncertainty;
            if (sa != sb) return sa > sb;
            return a->position_key < b->position_key;
        });
        if (ranked.size() > options.max_frontier) ranked.resize(options.max_frontier);
        std::sort(ranked.begin(), ranked.end(), [](const Observation* a, const Observation* b) {
            return a->position_key < b->position_key;
        });
        CyclePayload cur = prev;
        cur.observations.clear();
        for (const Observation* o : ranked) cur.observations.push_back(*o);
        std::string body;
        for (const Observation& o : cur.observations) body += o.position_key + "\n";
        opening_generation::StageOutput out;
        out.frontier_count = cur.observations.size();
        out.summary = "frontier=" + std::to_string(out.frontier_count);
        out.artifact_checksum = save_payload(payloads, "mine", in.input_checksums.front(), body, cur);
        return out;
    }});

    // relabel: frontier の局面を engine の列で評価し、局面キーの昇順に bundle を作る
    plan.push_back({opening_generation::StageKind::Relabel, false, [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        std::vector<candidate_score::FrontierPosition> positions;
        for (const Observation& o : prev.observations) {
            candidate_score::FrontierPosition fp;
            fp.position_key = o.position_key;
            fp.book_version = start.checksum;
            fp.lineage_ids = split_routes(o.route_id);
            fp.legal_moves = o.legal_moves;
            fp.payload = o.payload;
            positions.push_back(std::move(fp));
        }
        CyclePayload cur = prev;
        cur.bundles = candidate_score::run_relabel_batch(std::move(positions), options.engines, nullptr, &cur.relabel);
        std::string body;
        for (const auto& b : cur.bundles) body += candidate_score::candidate_score_bundle_to_json(b) + "\n";
        opening_generation::StageOutput out;
        out.summary = "bundles=" + std::to_string(cur.bundles.size());
        out.artifact_checksum = save_payload(payloads, "relabel", in.input_checksums.front(), body, cur);
        return out;
    }});

    // worst_reply_audit: frontier の局面ごとに危険フラグを決める。未監査は危険扱い（安全側）
    plan.push_back({opening_generation::StageKind::WorstReplyAudit, false,
                    [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        CyclePayload cur = prev;
        cur.worst_reply_risk.clear();
        for (const Observation& o : prev.observations) {
            const auto it = options.worst_reply_risk.find(o.position_key);
            cur.worst_reply_risk[o.position_key] = it == options.worst_reply_risk.end() ? true : it->second;
        }
        std::string body;
        for (const auto& [key, risk] : cur.worst_reply_risk) body += key + "|" + (risk ? "1" : "0") + "\n";
        opening_generation::StageOutput out;
        out.summary = "audited=" + std::to_string(cur.worst_reply_risk.size());
        out.artifact_checksum = save_payload(payloads, "worst_reply_audit", in.input_checksums.front(), body, cur);
        return out;
    }});

    // propose: bundle から提案を作り、衝突は hold にする。Champion は変えない
    plan.push_back({opening_generation::StageKind::Propose, false, [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        book_proposal::ProposalContext ctx;
        ctx.champion_checksum = start.checksum;
        ctx.generation = start.generation + 1;
        ctx.champion = start.entries;
        ctx.worst_reply_risk = prev.worst_reply_risk;
        std::vector<book_proposal::BookProposal> proposals;
        for (const auto& bundle : prev.bundles) {
            proposals.push_back(book_proposal::make_proposal(bundle, ctx, options.profile));
        }
        CyclePayload cur = prev;
        cur.proposals = book_proposal::resolve_conflicts(std::move(proposals));
        cur.eligible_count = cur.hold_count = cur.reject_count = 0;
        std::string body;
        for (const auto& p : cur.proposals) {
            switch (p.eligibility) {
                case book_proposal::Eligibility::Eligible: ++cur.eligible_count; break;
                case book_proposal::Eligibility::Hold: ++cur.hold_count; break;
                case book_proposal::Eligibility::Reject: ++cur.reject_count; break;
            }
            body += p.proposal_id + "|" + p.position_key + "|" + position_text(p.proposed_move) + "|" +
                    book_proposal::eligibility_name(p.eligibility) + "\n";
        }
        opening_generation::StageOutput out;
        out.summary = "eligible=" + std::to_string(cur.eligible_count) + ",hold=" + std::to_string(cur.hold_count) +
                      ",reject=" + std::to_string(cur.reject_count);
        out.artifact_checksum = save_payload(payloads, "propose", in.input_checksums.front(), body, cur);
        return out;
    }});

    // train: 呼び出し側の学習関数で fallback model を作る。学習関数が無ければ失敗にする
    plan.push_back({opening_generation::StageKind::Train, false, [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        if (!options.train) throw std::runtime_error("trainer_not_configured");
        std::vector<book_proposal::BookProposal> eligible;
        for (const auto& p : prev.proposals) {
            if (p.eligibility == book_proposal::Eligibility::Eligible) eligible.push_back(p);
        }
        CyclePayload cur = prev;
        cur.model = options.train(eligible, start);
        std::string body = cur.model.checksum + "|" + std::to_string(cur.model.holdout_before) + "|" +
                           std::to_string(cur.model.holdout_after) + "|" +
                           std::to_string(cur.model.global_regression);
        opening_generation::StageOutput out;
        out.summary = "model=" + cur.model.checksum;
        out.artifact_checksum = save_payload(payloads, "train", in.input_checksums.front(), body, cur);
        return out;
    }});

    // build_bundle: seed の checksum を確かめ、eligible の提案と model から bundle の中身を作る
    plan.push_back({opening_generation::StageKind::BuildBundle, false,
                    [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        CyclePayload cur = prev;
        std::string body = cur.model.checksum + "\n";
        for (const auto& p : cur.proposals) {
            if (p.eligibility == book_proposal::Eligibility::Eligible) body += p.proposal_id + "\n";
        }
        opening_generation::StageOutput out;
        out.seed_checksum = options.seed_checksum;
        out.summary = "bundle_eligible=" + std::to_string(cur.eligible_count);
        out.artifact_checksum = save_payload(payloads, "build_bundle", in.input_checksums.front(), body, cur);
        return out;
    }});

    // gate: 合格は eligible が 1 件以上、holdout の改善が下限以上、global の退行が上限以下の時だけ
    plan.push_back({opening_generation::StageKind::Gate, false, [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        CyclePayload cur = prev;
        cur.gate_reasons.clear();
        if (cur.eligible_count == 0) cur.gate_reasons.push_back("no_eligible_proposal");
        if (cur.model.holdout_after - cur.model.holdout_before < options.min_holdout_gain) {
            cur.gate_reasons.push_back("holdout_gain_below_min");
        }
        if (cur.model.global_regression > options.max_global_regression) {
            cur.gate_reasons.push_back("global_regression_over_limit");
        }
        cur.promotable = cur.gate_reasons.empty();
        std::string body = std::string(cur.promotable ? "pass" : "fail");
        for (const auto& r : cur.gate_reasons) body += "|" + r;
        opening_generation::StageOutput out;
        out.promotable = cur.promotable;
        out.summary = cur.promotable ? "gate=pass" : "gate=fail";
        out.artifact_checksum = save_payload(payloads, "gate", in.input_checksums.front(), body, cur);
        return out;
    }});

    // promote（任意）: gate が合格の時だけ、eligible の提案を次の正式版にする
    plan.push_back({opening_generation::StageKind::Promote, true, [&](const opening_generation::StageInput& in) {
        const CyclePayload& prev = payload_of(in, payloads);
        if (!prev.promotable) throw std::runtime_error("gate_not_passed");
        CyclePayload cur = prev;
        cur.champion = start;
        cur.champion.generation = start.generation + 1;
        for (const auto& p : cur.proposals) {
            if (p.eligibility != book_proposal::Eligibility::Eligible) continue;
            cur.champion.entries[p.position_key] = book_proposal::ChampionEntryView{p.proposed_move, false, p.proposal_id};
        }
        cur.champion.checksum = book_checksum_of(cur.champion.entries);
        opening_generation::StageOutput out;
        out.summary = "champion=" + cur.champion.checksum;
        out.artifact_checksum = save_payload(payloads, "promote", in.input_checksums.front(), cur.champion.checksum, cur);
        return out;
    }});

    OpeningCycleReport report;
    report.champion_before = start;
    report.run = opening_generation::run_generation(plan, store, options.config_hash, options.code_version,
                                                    options.seed_checksum, dry_run);
    report.frontier_count = report.run.frontier_count;

    // 最後に成功した段階の中身を報告に残す。promote が成功した時だけ、次の正式版を採用する
    report.champion_after = start;
    for (const auto& rec : report.run.records) {
        if (rec.state != opening_generation::StageState::Succeeded) continue;
        const auto it = payloads.find(rec.output_checksum);
        if (it == payloads.end()) continue;
        report.payload = it->second;
        if (rec.kind == opening_generation::StageKind::Promote) report.champion_after = it->second.champion;
    }

    // coverage: frontier のうち entry がある割合を、周の前後で比べる
    if (!report.payload.observations.empty()) {
        std::size_t before = 0;
        std::size_t after = 0;
        for (const Observation& o : report.payload.observations) {
            if (start.entries.count(o.position_key) > 0) ++before;
            if (report.champion_after.entries.count(o.position_key) > 0) ++after;
        }
        const double n = static_cast<double>(report.payload.observations.size());
        report.coverage_before = static_cast<double>(before) / n;
        report.coverage_after = static_cast<double>(after) / n;
    }
    return report;
}

/*
{
  "責務": { "opening_cycle_report_to_json": "1 周の結果を kadoka.opening_cycle_report.v1 の JSON にする（#71）" },
  "処理": [
    "generation の識別子・判定・正式版の前後の checksum と世代を書く",
    "frontier の件数・coverage の前後・提案の件数（eligible・hold・reject）・model の holdout 精度と global の退行を書く",
    "段階の記録を計画の順に書く（reused・state・failure を含む）"
  ],
  "引数": { "report": "1 周の結果" },
  "戻り値": { "string": "JSON 文字列（キーの順序は固定）" },
  "副作用": "なし"
}
*/
std::string opening_cycle_report_to_json(const OpeningCycleReport& report) {
    const auto& run = report.run;
    const CyclePayload& p = report.payload;
    std::ostringstream out;
    out << std::setprecision(10);
    out << "{\n  \"format\": " << json_quote(kOpeningCycleReportFormat) << ",\n";
    out << "  \"generation_id\": " << json_quote(run.generation_id) << ",\n";
    out << "  \"decision\": " << json_quote(run.decision) << ",\n";
    out << "  \"champion_changed\": " << (run.champion_changed ? "true" : "false") << ",\n";
    out << "  \"book_version_before\": " << json_quote(report.champion_before.checksum) << ",\n";
    out << "  \"book_version_after\": " << json_quote(report.champion_after.checksum) << ",\n";
    out << "  \"book_generation_before\": " << report.champion_before.generation << ",\n";
    out << "  \"book_generation_after\": " << report.champion_after.generation << ",\n";
    out << "  \"frontier_count\": " << report.frontier_count << ",\n";
    out << "  \"coverage\": " << json_quote(run.coverage) << ",\n";
    out << "  \"coverage_before\": " << report.coverage_before << ",\n";
    out << "  \"coverage_after\": " << report.coverage_after << ",\n";
    out << "  \"off_book_count\": " << p.off_book_count << ",\n";
    out << "  \"dropped_no_legal_moves\": " << p.dropped_no_legal_moves << ",\n";
    out << "  \"relabel\": {\"total\": " << p.relabel.total << ", \"complete\": " << p.relabel.complete
        << ", \"partial\": " << p.relabel.partial << ", \"unresolved\": " << p.relabel.unresolved << "},\n";
    out << "  \"proposals\": {\"eligible\": " << p.eligible_count << ", \"hold\": " << p.hold_count
        << ", \"reject\": " << p.reject_count << "},\n";
    out << "  \"model\": {\"checksum\": " << json_quote(p.model.checksum)
        << ", \"holdout_before\": " << p.model.holdout_before
        << ", \"holdout_after\": " << p.model.holdout_after
        << ", \"global_regression\": " << p.model.global_regression << "},\n";
    out << "  \"promotable\": " << (p.promotable ? "true" : "false") << ",\n";
    out << "  \"gate_reasons\": [";
    for (std::size_t i = 0; i < p.gate_reasons.size(); ++i) {
        out << (i == 0 ? "" : ", ") << json_quote(p.gate_reasons[i]);
    }
    out << "],\n";
    out << "  \"stages\": [\n";
    for (std::size_t i = 0; i < run.records.size(); ++i) {
        const auto& r = run.records[i];
        out << "    {\"kind\": " << json_quote(opening_generation::stage_kind_name(r.kind))
            << ", \"state\": " << json_quote(opening_generation::stage_state_name(r.state))
            << ", \"reused\": " << (r.reused ? "true" : "false")
            << ", \"output_checksum\": " << json_quote(r.output_checksum)
            << ", \"failure\": " << json_quote(r.failure) << "}"
            << (i + 1 == run.records.size() ? "\n" : ",\n");
    }
    out << "  ]\n}\n";
    return out.str();
}

}  // namespace kadoka::othello::opening_cycle
