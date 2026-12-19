#include "CellGraphCommands.h"

#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>

#include "cells/CellArena.h"

namespace infocell::cli {

void addCellGraphCommands(CLI::App& app)
{
    static std::string inspectTaskPath;
    static std::string inspectString;
    static std::string replayProgramPath;
    static std::string replayTaskPath;

    auto* cmd = app.add_subcommand("cellgraph", "Inspect CellArena perceptual scene graphs or replay serialized SET/GET/NEW OpCell programs");
    cmd->add_option("--inspect", inspectTaskPath, "ARC task JSON file to inspect in CellArena")->check(CLI::ExistingFile);
    cmd->add_option("--string", inspectString, "Formal string to load into CellArena");
    cmd->add_option("--replay", replayProgramPath, "Serialized OpProgram JSON file to replay")->check(CLI::ExistingFile);
    cmd->add_option("--task", replayTaskPath, "ARC task JSON file for --replay")->check(CLI::ExistingFile);

    cmd->callback([]() {
        using namespace infocell::cells::graph;

        if (!inspectString.empty()) {
            CellArena arena;
            arena.loadString(inspectString);
            nlohmann::json out = {
                { "string", *arena.extractString() },
                { "symbols", arena.ofType("Symbol").size() },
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

            bool trainAllMatch = true;
            int trainIdx       = 0;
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
