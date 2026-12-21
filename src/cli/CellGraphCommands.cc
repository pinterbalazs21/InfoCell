#include "CellGraphCommands.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>

#include "cells/CellArena.h"
#include "cells/CellGraphRecovery.h"
#include "cells/CellGraphSolver.h"

namespace infocell::cli {

void addCellGraphCommands(CLI::App& app)
{
    static const cells::graph::SynthConfig defaults;
    static std::string inspectTaskPath;
    static std::string inspectString;
    static std::string replayProgramPath;
    static std::string replayTaskPath;
    static bool matchedMaps = false;
    static bool solveMode = false;
    static std::string dataFolder;
    static std::vector<std::string> taskIds;
    static std::string armStr = "D";
    static int stateBudget    = 64;
    static int slack          = 0;
    static int beam           = defaults.beam;
    static bool ungated       = false;
    static bool auditFolds    = false;
    static int recovery       = 0;
    static uint32_t seed      = 1;
    static std::string recoverySplit = "dev";

    auto* cmd = app.add_subcommand("cellgraph", "Inspect CellArena perceptual scene graphs, replay OpCell ASTs, or run 4-arm SET/GET/NEW synthesis");
    cmd->add_option("--inspect", inspectTaskPath, "ARC task JSON file to inspect in CellArena")->check(CLI::ExistingFile);
    cmd->add_option("--string", inspectString, "Formal string to load into CellArena");
    cmd->add_option("--replay", replayProgramPath, "Serialized OpProgram JSON file to replay")->check(CLI::ExistingFile);
    cmd->add_option("--task", replayTaskPath, "ARC task JSON file for --replay")->check(CLI::ExistingFile);
    cmd->add_flag("--matched-maps", matchedMaps, "Use a common map producer catalog and direct distinct-value lookup");
    cmd->add_flag("--solve", solveMode, "Synthesize OpProgram ASTs on ARC tasks");
    cmd->add_option("-d,--data", dataFolder, "Folder of ARC task JSON files for --solve")->check(CLI::ExistingDirectory);
    cmd->add_option("-i,--ids", taskIds, "Optional subset of task IDs for --solve");
    cmd->add_option("--arm", armStr, "Experimental synthesis arm: A (grid), B (input), C (forward), D (demand)");
    cmd->add_option("--budget", stateBudget, "Search state budget per task (identical across arms)");
    cmd->add_option("--beam", beam, "States kept per search round");
    cmd->add_option("--slack", slack, "Non-monotonic steps allowed per search path");
    cmd->add_flag("--audit-folds", auditFolds, "Report every fold program and whether it predicts the held-out demo");
    cmd->add_flag("--ungated", ungated, "Report programs that fit every demo without the leave-one-out gate");
    cmd->add_option("--recovery", recovery, "Generated program-recovery tasks per family");
    cmd->add_option("--seed", seed, "Seed for --recovery");
    cmd->add_option("--split", recoverySplit, "Recovery families: dev, validation, or depth (1 to 4 combined rules on the inputs in --data)");

    cmd->callback([]() {
        using namespace infocell::cells::graph;

        if (recovery > 0) {
            auto armOpt = parseSynthArm(armStr);
            if (!armOpt)
                throw "Invalid --arm value (expected A, B, C, or D)";
            SynthConfig cfg;
            cfg.arm       = *armOpt;
            cfg.maxStates = stateBudget;
            cfg.slack      = slack;
            cfg.beam       = beam;
            cfg.verifyLopo = !ungated;
            std::map<std::string, std::array<int, 3>> byFamily;
            std::vector<RecoveryTask> tasks;
            if (recoverySplit == "depth") {
                std::vector<std::filesystem::path> files;
                for (const auto& entry : std::filesystem::directory_iterator(dataFolder))
                    if (entry.path().extension() == ".json")
                        files.push_back(entry.path());
                std::sort(files.begin(), files.end());
                std::vector<std::vector<GridData>> scenes;
                for (const auto& f : files) {
                    std::ifstream in(f);
                    auto task   = nlohmann::json::parse(in);
                    auto& grids = scenes.emplace_back();
                    for (auto part : { "train", "test" })
                        for (const auto& p : task.at(part))
                            if (auto g = p.at("input").get<GridData>(); g.size() * g.front().size() <= 256)
                                grids.push_back(std::move(g));
                }
                tasks = generateDepthTasks(scenes, recovery, 4, seed);
            } else {
                tasks = generateRecoveryTasks(recovery, seed, recoverySplit == "validation");
            }
            for (auto& task : tasks) {
                auto t0    = std::chrono::steady_clock::now();
                SynthTelemetry tel;
                auto cands = synthesizePrograms(task.train, cfg, &tel);
                std::vector<GridData> distinct;
                std::string verdict = cands.empty() ? "none" : "wrong";
                for (auto& c : cands) {
                    auto pred = replayGridProgramJson(programToJson(c.program), task.testIn);
                    if (!pred || std::find(distinct.begin(), distinct.end(), *pred) != distinct.end())
                        continue;
                    distinct.push_back(*pred);
                    if (*pred == task.testOut) {
                        verdict = "correct";
                        break;
                    }
                    if (distinct.size() >= 2)
                        break;
                }
                auto& counts = byFamily[task.family];
                ++counts[verdict == "correct" ? 0 : verdict == "wrong" ? 1 : 2];
                nlohmann::json rec { { "family", task.family }, { "arm", synthArmName(cfg.arm) }, { "test", verdict }, { "truth", task.truth },
                                     { "program", cands.empty() ? "" : cands.front().dsl }, { "best_error", tel.bestError }, { "best_program", tel.bestProgram }, { "background", tel.background }, { "start_error", tel.startError }, { "states", tel.statesExpanded },
                                     { "ms", std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count() } };
                std::cout << rec.dump() << std::endl;
            }
            nlohmann::json summary { { "split", recoverySplit }, { "arm", synthArmName(cfg.arm) }, { "seed", seed } };
            int correct = 0, total = 0;
            for (auto& [family, c] : byFamily) {
                summary["families"][family] = { { "correct", c[0] }, { "wrong", c[1] }, { "none", c[2] } };
                correct += c[0];
                total += c[0] + c[1] + c[2];
            }
            summary["correct"] = correct;
            summary["total"]   = total;
            std::cout << summary.dump() << std::endl;
            return;
        }

        if (solveMode && !dataFolder.empty()) {
            auto armOpt = parseSynthArm(armStr);
            if (!armOpt) {
                throw "Invalid --arm value (expected A, B, C, or D)";
            }
            SynthConfig cfg;
            cfg.arm        = *armOpt;
            cfg.matchedMaps = matchedMaps;
            cfg.maxStates  = stateBudget;
            cfg.slack      = slack;
            cfg.verifyLopo = !ungated;
            cfg.auditFolds = auditFolds;
            cfg.beam       = beam;

            std::vector<std::filesystem::path> files;
            for (const auto& entry : std::filesystem::directory_iterator(dataFolder)) {
                if (entry.path().extension() == ".json") files.push_back(entry.path());
            }
            std::sort(files.begin(), files.end());

            std::map<std::string, int64_t> totals;
            double solvedCostSum = 0.0;
            int solvedCostCount  = 0;

            for (const auto& f : files) {
                std::string id = f.stem().string();
                if (!taskIds.empty() && std::find(taskIds.begin(), taskIds.end(), id) == taskIds.end()) continue;

                auto t0 = std::chrono::steady_clock::now();
                nlohmann::json rec = { { "task", id }, { "arm", synthArmName(cfg.arm) }, { "test", "none" }, { "top1", "none" } };

                try {
                    std::ifstream in(f);
                    nlohmann::json task = nlohmann::json::parse(in);
                    GridPairs train;
                    for (const auto& p : task.at("train")) {
                        train.push_back({ p.at("input").get<GridData>(), p.at("output").get<GridData>() });
                    }

                    SynthTelemetry tel;
                    auto cands = synthesizePrograms(train, cfg, &tel);
                    if (auditFolds) {
                        auto rows = nlohmann::json::array();
                        for (auto& fit : tel.foldFits)
                            rows.push_back({ { "fold", fit.fold }, { "cost", fit.cost }, { "hit", fit.hit }, { "program", programToJson(fit.program) } });
                        rec["demos"]     = train.size();
                        rec["fold_fits"] = std::move(rows);
                    }

                    struct DistinctPred
                    {
                        std::vector<GridData> outs;
                        SynthCandidate best;
                    };
                    std::vector<DistinctPred> groups;

                    for (const auto& cand : cands) {
                        std::vector<GridData> preds;
                        bool ok = true;
                        for (const auto& tp : task.at("test")) {
                            auto g = predictWithArm(cand.program, tp.at("input").get<GridData>(), cfg.arm);
                            if (!g || g->empty() || (*g)[0].empty()) {
                                ok = false;
                                break;
                            }
                            preds.push_back(std::move(*g));
                        }
                        if (!ok) continue;
                        auto it = std::find_if(groups.begin(), groups.end(), [&](const DistinctPred& dp) { return dp.outs == preds; });
                        if (it == groups.end()) {
                            groups.push_back(DistinctPred { std::move(preds), cand });
                        }
                    }

                    rec["start_error"] = tel.startError;
                    rec["best_error"]  = tel.bestError;
                    rec["best_program"] = tel.bestProgram;
                    rec["background"]   = tel.background;
                    if (!tel.frames.empty()) {
                        std::string size = "right";
                        for (const auto& tp : task.at("test")) {
                            auto g = predictWithArm(tel.frames.front(), tp.at("input").get<GridData>(), SynthArm::ArmD_DemandObligations);
                            auto y = tp.at("output").get<GridData>();
                            if (!g || g->size() != y.size() || g->front().size() != y.front().size())
                                size = "wrong";
                        }
                        rec["size"] = size;
                    }
                    rec["candidates_generated"] = tel.candidatesGenerated;
                    rec["states_expanded"]      = tel.statesExpanded;
                    rec["peak_arena_cells"]     = tel.peakArenaCells;
                    rec["bindings_consumed"]    = 0;
                    rec["background_attempts"]  = tel.backgroundAttempts;
                    rec["vm_ticks"]             = tel.vmTicks;
                    rec["producer_attempts"]    = tel.producerAttempts;
                    rec["replays"]              = tel.replayed;
                    rec["lopo_states"]          = tel.foldStates;
                    rec["lopo_candidates"]      = tel.foldCandidates;
                    rec["lopo_top1"]            = tel.lopoTop1;
                    rec["lopo_pass2"]           = tel.lopoPass2;
                    rec["lopo_coverage"]        = tel.lopoCoverage;
                    rec["lopo_silent"]          = tel.lopoSilent;
                    rec["budget_exhausted"]     = tel.exhausted;
                    rec["depth"]                = tel.deepestRound;
                    rec["page_detaches"]        = tel.pageDetaches;
                    rec["parse_us"]             = tel.parseUs;
                    rec["select_us"]            = tel.selectUs;
                    rec["branch_us"]            = tel.branchUs;
                    rec["hash_us"]              = tel.hashUs;
                    rec["replay_us"]            = tel.replayUs;
                    rec["correct_rank"]         = 0;
                    rec["projected_islands"]    = tel.projectedIslands;
                    rec["slack_steps"]          = tel.slackSteps;
                    rec["terms_indexed"]        = tel.induction.termsIndexed;
                    rec["obligations"]          = tel.induction.obligations;
                    rec["obligations_solved"]   = tel.induction.solved;
                    rec["toolfinder_calls"]     = tel.induction.toolFinderCalls;
                    rec["toolfinder_hits"]      = tel.induction.toolFinderHits;
                    rec["residuals"]            = tel.induction.residuals;

                    totals["candidates_generated"] += tel.candidatesGenerated;
                    totals["states_expanded"] += tel.statesExpanded;
                    totals["peak_arena_cells"] = std::max<int64_t>(totals["peak_arena_cells"], static_cast<int64_t>(tel.peakArenaCells));

                    if (!groups.empty()) {
                        auto matchesExpected = [&](const std::vector<GridData>& preds) {
                            size_t idx = 0;
                            for (const auto& tp : task.at("test")) {
                                if (!tp.contains("output") || preds[idx++] != tp.at("output").get<GridData>()) return false;
                            }
                            return true;
                        };
                        bool hit1 = matchesExpected(groups[0].outs);
                        bool hit2 = groups.size() > 1 && matchesExpected(groups[1].outs);
                        const auto& chosen  = groups[0].best;
                        rec["correct_rank"] = hit1 ? 1 : hit2 ? 2
                                                              : 0;
                        rec["top1_program"] = programToJson(chosen.program);
                        if (groups.size() > 1)
                            rec["top2_program"] = programToJson(groups[1].best.program);
                        rec["solved_bindings"] = hit1 ? chosen.bindingsConsumed : hit2 ? groups[1].best.bindingsConsumed
                                                                                       : 0;

                        rec["program"]           = chosen.dsl;
                        rec["mdl_cost"]          = chosen.cost;
                        rec["bindings_consumed"] = chosen.bindingsConsumed;
                        rec["top1"]              = hit1 ? "correct" : "wrong";
                        rec["test"]              = (hit1 || hit2) ? "correct" : "wrong";

                        totals["bindings_consumed"] += chosen.bindingsConsumed;
                        if (hit1 || hit2) {
                            solvedCostSum += chosen.cost;
                            ++solvedCostCount;
                        }
                    }
                } catch (...) {
                    rec["test"] = "error";
                    rec["top1"] = "none";
                }

                int64_t ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                rec["ms"]  = ms;
                ++totals["tasks"];
                ++totals[rec["test"].get<std::string>()];
                if (rec["top1"] == "correct") ++totals["top1_correct"];
                totals["total_ms"] += ms;
                std::cout << rec.dump() << std::endl;
            }

            nlohmann::json summary(totals);
            summary["arm"]           = synthArmName(cfg.arm);
            summary["mean_mdl_cost"] = solvedCostCount > 0 ? (solvedCostSum / solvedCostCount) : 0.0;
            std::cout << summary.dump() << std::endl;
            return;
        }

        if (!inspectString.empty()) {
            CellArena arena;
            arena.loadString(inspectString);
            nlohmann::json out = {
                { "string", *arena.extractString() },
                { "symbols", arena.queryScoped(QueryScope::ActiveScene, "Symbol").size() },
                { "live_cells", arena.liveCount() },
                { "state_hash", arena.stateHash() },
            };
            std::cout << out.dump(2) << std::endl;
            return;
        }

        if (!inspectTaskPath.empty()) {
            std::ifstream in(inspectTaskPath);
            nlohmann::json task = nlohmann::json::parse(in);
            nlohmann::json rep  = nlohmann::json::array();
            int pairIdx         = 0;
            for (const auto& pair : task.at("train")) {
                GridData gIn  = pair.at("input").get<GridData>();
                GridData gOut = pair.at("output").get<GridData>();
                CellArena aIn, aOut;
                aIn.loadGrid(gIn, ParseMode::Parts4, true);
                aOut.loadGrid(gOut, ParseMode::Parts4, true);
                rep.push_back({
                    { "pair", pairIdx++ },
                    { "input", aIn.summaryJson() },
                    { "output", aOut.summaryJson() },
                });
            }
            std::cout << nlohmann::json { { "task_file", inspectTaskPath }, { "train", std::move(rep) } }.dump(2) << std::endl;
            return;
        }

        if (!replayProgramPath.empty() && !replayTaskPath.empty()) {
            std::ifstream pIn(replayProgramPath);
            std::ifstream tIn(replayTaskPath);
            nlohmann::json progJson = nlohmann::json::parse(pIn);
            nlohmann::json taskJson = nlohmann::json::parse(tIn);
            OpProgram prog          = programFromJson(progJson);

            bool trainAllMatch          = true;
            int trainIdx                = 0;
            nlohmann::json trainResults = nlohmann::json::array();
            for (const auto& pair : taskJson.at("train")) {
                GridData gIn  = pair.at("input").get<GridData>();
                GridData gOut = pair.at("output").get<GridData>();
                auto pred     = replayGridProgramJson(progJson, gIn);
                bool ok       = pred.has_value() && (*pred == gOut);
                trainAllMatch = trainAllMatch && ok;
                trainResults.push_back({ { "pair", trainIdx++ }, { "exact_match", ok } });
            }

            nlohmann::json testResults = nlohmann::json::array();
            int testIdx                = 0;
            for (const auto& pair : taskJson.at("test")) {
                GridData gIn = pair.at("input").get<GridData>();
                auto pred    = replayGridProgramJson(progJson, gIn);
                nlohmann::json entry { { "test", testIdx++ }, { "produced", pred.has_value() } };
                if (pred && pair.contains("output")) {
                    entry["exact_match"] = (*pred == pair.at("output").get<GridData>());
                }
                testResults.push_back(std::move(entry));
            }

            nlohmann::json summary = {
                { "dsl", formatProgram(prog) },
                { "cost", programCost(prog) },
                { "train_all_match", trainAllMatch },
                { "train", std::move(trainResults) },
                { "test", std::move(testResults) },
            };
            std::cout << summary.dump(2) << std::endl;
        }
    });
}

} // namespace infocell::cli
