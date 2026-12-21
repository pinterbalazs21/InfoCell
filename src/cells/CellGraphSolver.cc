#include "CellGraphSolver.h"
#include "CellGraphSources.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <tuple>

namespace infocell::cells::graph {

SynthCapabilities capabilitiesFor(const SynthConfig& cfg)
{
    SynthCapabilities caps;
    caps.matchedMaps     = cfg.matchedMaps;
    caps.maxStates       = cfg.maxStates;
    caps.maxForwardBinds = cfg.maxForwardBinds;
    caps.rounds          = cfg.rounds;
    caps.beam            = cfg.beam;
    caps.slack           = cfg.slack;
    switch (cfg.arm) {
    case SynthArm::ArmA_GridOnly:
        caps.eraseInputOnCrop = true;
        caps.direction        = SearchDirection::None;
        break;
    case SynthArm::ArmB_ImmutableInput:
        caps.allowOriginalInputScope = true;
        caps.direction               = SearchDirection::None;
        break;
    case SynthArm::ArmC_ForwardBindings:
        caps.allowForwardBindings  = true;
        caps.allowTemplateBindings = true;
        caps.direction             = SearchDirection::Forward;
        break;
    case SynthArm::ArmD_DemandObligations:
        caps.allowDemandBindings   = true;
        caps.allowTemplateBindings = true;
        caps.direction             = SearchDirection::Backward;
        break;
    }
    return caps;
}

const char* synthArmName(SynthArm arm)
{
    switch (arm) {
    case SynthArm::ArmA_GridOnly: return "A_grid_only";
    case SynthArm::ArmB_ImmutableInput: return "B_immutable_input";
    case SynthArm::ArmC_ForwardBindings: return "C_forward_bindings";
    case SynthArm::ArmD_DemandObligations: return "D_demand_obligations";
    }
    return "unknown";
}

std::optional<SynthArm> parseSynthArm(std::string_view text)
{
    if (text == "A" || text == "a" || text == "A_grid_only" || text == "grid") return SynthArm::ArmA_GridOnly;
    if (text == "B" || text == "b" || text == "B_immutable_input" || text == "input") return SynthArm::ArmB_ImmutableInput;
    if (text == "C" || text == "c" || text == "C_forward_bindings" || text == "forward") return SynthArm::ArmC_ForwardBindings;
    if (text == "D" || text == "d" || text == "D_demand_obligations" || text == "demand") return SynthArm::ArmD_DemandObligations;
    return std::nullopt;
}

GraphDelta diffScenes(const CellArena& cur, const CellArena& target)
{
    GraphDelta d;
    auto x = cur.extractGrid(), y = target.extractGrid();
    if (!x || !y || x->empty() || y->empty()) {
        d.dimErr = 1;
        d.error  = 2;
        return d;
    }
    int w = static_cast<int>(x->front().size()), h = static_cast<int>(x->size());
    int tw = static_cast<int>(y->front().size()), th = static_cast<int>(y->size());
    d.dimErr = std::abs(w - tw) + std::abs(h - th);
    if (d.dimErr) {
        d.error = 1.0 + double(d.dimErr) / (tw + th);
        return d;
    }
    auto bg = cur.get(cur.activeScene(), "bg").asInt();
    std::set<CellId> changed, missing;
    auto a = cur.get(cur.activeScene(), "pixels"), b = target.get(target.activeScene(), "pixels");
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) {
            if ((*x)[j][i] == (*y)[j][i])
                continue;
            ++d.pxErr;
            if ((*x)[j][i] != bg)
                d.backgroundOnly = false;
            if (auto c = cur.get(a.items[j * w + i], "owner").asRef())
                changed.insert(c);
            if (auto c = target.get(b.items[j * w + i], "owner").asRef())
                missing.insert(c);
        }
    d.changedObjects.assign(changed.begin(), changed.end());
    d.unmatchedTargets.assign(missing.begin(), missing.end());
    d.error = double(d.pxErr) / (w * h);
    return d;
}

namespace {

using CellSample = CellRef;

thread_local InductionStats* activeStats = nullptr;

std::vector<PredPtr> synthesizeBongardSelectors(
    std::string_view typeName,
    const std::string& varName,
    const std::vector<CellSample>& pos,
    const std::vector<CellSample>& neg,
    int limit = 4)
{
    return induceSelectors(typeName, varName, pos, neg, limit, activeStats);
}

struct FrameHypothesis
{
    OpPtr cropOp;
    ParseMode mode = ParseMode::Parts4;
    std::vector<CropBox> cropBoxes;
    double cost = 0.0;
};

std::vector<FrameHypothesis> discoverFrames(
    const GridPairs& train,
    ParseMode mode,
    const std::vector<CellArena>& inArenas,
    int maxFrames = 5)
{
    std::vector<FrameHypothesis> frames;
    bool sameDims = true;
    for (const auto& [inG, outG] : train) {
        if (gridH(inG) != gridH(outG) || gridW(inG) != gridW(outG)) {
            sameDims = false;
            break;
        }
    }
    if (sameDims) {
        frames.push_back(FrameHypothesis { nullptr, mode, std::vector<CropBox>(train.size()), 0.0 });
    }

    for (std::string_view typeName : { "Panel", "Object", "Hole" }) {
        std::vector<std::vector<CellId>> dimMatching(train.size());
        std::vector<std::vector<CellId>> dimNonMatching(train.size());
        bool everyDemoHasCandidate = true;

        for (size_t i = 0; i < train.size(); ++i) {
            int wantW = gridW(train[i].second);
            int wantH = gridH(train[i].second);
            if (wantW == gridW(train[i].first) && wantH == gridH(train[i].first)) {
                everyDemoHasCandidate = false;
                break;
            }
            auto cells = inArenas[i].queryScoped(QueryScope::ActiveScene, typeName);
            for (CellId cid : cells) {
                int cw = static_cast<int>(inArenas[i].get(cid, "width").asInt());
                int ch = static_cast<int>(inArenas[i].get(cid, "height").asInt());
                if (cw == wantW && ch == wantH) dimMatching[i].push_back(cid);
                else dimNonMatching[i].push_back(cid);
            }
            if (dimMatching[i].empty()) {
                everyDemoHasCandidate = false;
                break;
            }
        }
        if (!everyDemoHasCandidate) continue;

        auto tryEmitCrop = [&](const PredPtr& sel) {
            std::vector<CropBox> boxes(train.size());
            ExprPtr uniq = ExprNode::unique(std::string(typeName), sel, QueryScope::ActiveScene);
            OpPtr cOp    = OpNode::crop(uniq, mode);
            for (size_t i = 0; i < train.size(); ++i) {
                std::vector<CellId> hits;
                for (CellId cid : inArenas[i].queryScoped(QueryScope::ActiveScene, typeName)) {
                    if (matchesCell(inArenas[i], sel, "_", cid))
                        hits.push_back(cid);
                }
                if (hits.size() != 1) return;
                CellId h   = hits[0];
                int cw     = static_cast<int>(inArenas[i].get(h, "width").asInt());
                int ch     = static_cast<int>(inArenas[i].get(h, "height").asInt());
                if (cw != gridW(train[i].second) || ch != gridH(train[i].second)) return;
                boxes[i] = CropBox {
                    static_cast<int>(inArenas[i].get(h, "left").asInt()),
                    static_cast<int>(inArenas[i].get(h, "top").asInt()),
                    static_cast<int>(inArenas[i].get(h, "right").asInt()),
                    static_cast<int>(inArenas[i].get(h, "bottom").asInt()),
                };
            }
            OpProgram dummy { cOp, mode };
            frames.push_back(FrameHypothesis { cOp, mode, std::move(boxes), programCost(dummy) });
        };

        bool uniqueByTypeAlone = true;
        for (size_t i = 0; i < train.size(); ++i) {
            if (dimMatching[i].size() != 1 || !dimNonMatching[i].empty()) uniqueByTypeAlone = false;
        }
        if (uniqueByTypeAlone) {
            tryEmitCrop(nullptr);
        }

        std::vector<CellSample> bestPos, bestNeg;
        for (size_t i = 0; i < train.size(); ++i) {
            auto& a       = inArenas[i];
            auto& [x, y]  = train[i];
            int best      = INT_MAX;
            CellId winner = kNullCell;
            for (auto id : dimMatching[i]) {
                int left = static_cast<int>(a.get(id, "left").asInt()), top = static_cast<int>(a.get(id, "top").asInt());
                int distance = 0;
                for (int j = 0; j < gridH(y); ++j)
                    for (int k = 0; k < gridW(y); ++k)
                        distance += x[top + j][left + k] != y[j][k];
                if (distance == best)
                    winner = kNullCell;
                if (distance < best) {
                    best   = distance;
                    winner = id;
                }
            }
            if (!winner)
                break;
            bestPos.push_back({ &a, winner, i });
            for (auto id : a.inScene(a.activeScene(), typeName))
                if (id != winner)
                    bestNeg.push_back({ &a, id, i });
        }
        bool singleDimMatchPerDemo = true;
        for (size_t i = 0; i < train.size(); ++i) {
            if (dimMatching[i].size() != 1) singleDimMatchPerDemo = false;
        }
        if (singleDimMatchPerDemo) {
            std::vector<CellSample> pos, neg;
            for (size_t i = 0; i < train.size(); ++i) {
                pos.push_back({ &inArenas[i], dimMatching[i][0], i });
                for (CellId nm : dimNonMatching[i]) neg.push_back({ &inArenas[i], nm, i });
            }
            for (const auto& sel : synthesizeBongardSelectors(typeName, "_", pos, neg, 3)) {
                tryEmitCrop(sel);
            }
        } else {
            if (bestPos.size() == train.size())
                for (auto sel : synthesizeBongardSelectors(typeName, "_", bestPos, bestNeg, 3))
                    tryEmitCrop(sel);
            double chance = 1;
            for (auto& m : dimMatching)
                chance /= static_cast<double>(m.size());
            int tested = 0;
            for (auto sel : extremalSelectors(arenaPointers(inArenas), typeName, "_"))
                if (++tested * chance < 1)
                    tryEmitCrop(sel);
        }
    }

    if (!sameDims) {
        auto hollow = PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "isHollowFrame"), ExprNode::litBool(true));
        std::vector<CropBox> boxes;
        bool overlay = true;
        for (size_t i = 0; i < train.size(); ++i) {
            auto& a     = inArenas[i];
            auto panels = a.inScene(a.activeScene(), "Panel");
            if (panels.size() < 2)
                overlay = false;
            for (auto p : panels)
                if (a.get(p, "width").asInt() != gridW(train[i].second) || a.get(p, "height").asInt() != gridH(train[i].second))
                    overlay = false;
            for (auto c : a.inScene(a.activeScene(), "Object")) {
                if (!a.get(c, "isHollowFrame").asBool())
                    continue;
                if (a.get(c, "width").asInt() != 2 + gridW(train[i].second) || a.get(c, "height").asInt() != 2 + gridH(train[i].second))
                    continue;
                boxes.push_back({ static_cast<int>(a.get(c, "left").asInt()) + 1, static_cast<int>(a.get(c, "top").asInt()) + 1,
                                  static_cast<int>(a.get(c, "right").asInt()) - 1, static_cast<int>(a.get(c, "bottom").asInt()) - 1 });
            }
        }
        if (boxes.size() == train.size()) {
            auto crop  = OpNode::crop(ExprNode::unique("Object", hollow), mode);
            crop->inner = true;
            frames.push_back({ crop, mode, boxes, programCost({ crop, mode }) });
        }
        if (overlay)
            for (auto reduction : { Reduction::Or, Reduction::And, Reduction::Xor, Reduction::Diff }) {
                auto op = OpNode::overlayPanels(reduction);
                frames.push_back({ op, mode, std::vector<CropBox>(train.size()), programCost({ op, mode }) });
            }
    }

    std::stable_sort(frames.begin(), frames.end(), [](const FrameHypothesis& a, const FrameHypothesis& b) { return a.cost < b.cost; });
    if (static_cast<int>(frames.size()) > maxFrames) frames.resize(static_cast<size_t>(maxFrames));
    return frames;
}

std::vector<FrameHypothesis> discoverCanvases(const GridPairs& train, ParseMode mode, const std::vector<CellArena>& inputs)
{
    std::vector<int64_t> widths, heights, fills;
    bool resized = false;
    for (auto& [x, y] : train) {
        resized |= gridH(x) != gridH(y) || gridW(x) != gridW(y);
        widths.push_back(gridW(y));
        heights.push_back(gridH(y));
        std::array<int, 10> count {};
        for (auto& row : y)
            for (int c : row)
                ++count[static_cast<size_t>(c)];
        fills.push_back(std::max_element(count.begin(), count.end()) - count.begin());
    }
    if (!resized)
        return {};
    auto scenes = arenaPointers(inputs);
    auto ws = solveSizes(scenes, widths, "width", 2, activeStats), hs = solveSizes(scenes, heights, "height", 2, activeStats);
    if (ws.empty() || hs.empty())
        return {};
    ExprPtr fill = ExprNode::get(ExprNode::unique("Grid", nullptr), "bg");
    if (evaluateScenes({ fill }, scenes) != fills) {
        if (std::all_of(fills.begin(), fills.end(), [&](int64_t f) { return f == fills.front(); }))
            fill = ExprNode::litInt(fills.front());
        else if (auto solved = solveSceneValue(scenes, fills, QueryScope::ActiveScene, nullptr, activeStats))
            fill = *solved;
    }
    std::vector<FrameHypothesis> out;
    for (size_t i = 0; i < std::max(ws.size(), hs.size()); ++i) {
        auto op   = OpNode::canvas(ws[std::min(i, ws.size() - 1)], hs[std::min(i, hs.size() - 1)], fill);
        auto text = formatProgram({ op, mode });
        if (mode != ParseMode::Parts4 && text.find("Object") == std::string::npos && text.find("Hole") == std::string::npos)
            continue;
        out.push_back({ op, mode, std::vector<CropBox>(train.size()), programCost({ op, mode }) });
    }
    return out;
}

std::vector<OpPtr> buildForwardBindingPrefixes(const std::vector<CellArena>& inArenas, const SynthCapabilities& caps)
{
    std::vector<OpPtr> binds;
    binds.push_back(nullptr);

    bool hasPairs = true;
    for (const auto& a : inArenas) {
        if (a.queryScoped(QueryScope::ActiveScene, "Pair").empty()) hasPairs = false;
    }
    if (hasPairs) {
        binds.push_back(OpNode::forEach(
            "d",
            QueryNode { "Pair", nullptr, QueryScope::ActiveScene, "" },
            OpNode::mapSet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::get(ExprNode::var("d"), "from"), ExprNode::get(ExprNode::var("d"), "to"))));
        binds.push_back(OpNode::forEach(
            "d",
            QueryNode { "Pair", nullptr, QueryScope::ActiveScene, "" },
            OpNode::mapSet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::get(ExprNode::var("d"), "to"), ExprNode::get(ExprNode::var("d"), "from"))));
    }

    if (caps.allowTemplateBindings) {
        bool hasMulti = true;
        for (const auto& a : inArenas) {
            bool found = false;
            for (CellId id : a.inScene(a.activeScene(), "Object")) {
                if (a.get(id, "colors").asInt() >= 2) {
                    found = true;
                    break;
                }
            }
            if (!found) {
                hasMulti = false;
                break;
            }
        }
        if (hasMulti) {
            binds.push_back(OpNode::set(ExprNode::env(), "reg0", ExprNode::get(ExprNode::unique("Grid", nullptr, QueryScope::ActiveScene), "objects")));
        }
    }

    auto scenes = arenaPointers(inArenas);
    for (auto& t : sceneTerms(scenes, QueryScope::ActiveScene))
        if (t.type == SlotType::Color && t.expr->kind == ExprKind::GetSlot)
            binds.push_back(OpNode::set(ExprNode::env(), "reg0", t.expr));
    for (auto& sel : extremalSelectors(scenes, "Object", "_")) {
        bool unique = std::all_of(scenes.begin(), scenes.end(), [&](const CellArena* a) {
            auto objects = a->queryScoped(QueryScope::ActiveScene, "Object");
            return std::count_if(objects.begin(), objects.end(), [&](CellId c) { return matchesCell(*a, sel, "_", c); }) == 1;
        });
        if (unique)
            binds.push_back(OpNode::set(ExprNode::env(), "reg0", ExprNode::get(ExprNode::unique("Object", sel), "color")));
    }

    if (static_cast<int>(binds.size()) > caps.maxForwardBinds) binds.resize(static_cast<size_t>(caps.maxForwardBinds));
    return binds;
}

using E      = ExprNode;
using P      = PredNode;
using O      = OpNode;

std::vector<MapSource> mapSources(const Scenes& inputs, const std::vector<CropBox>& boxes, size_t limit = 6)
{
    auto b   = toBoxes(boxes);
    auto all = mapSourceCatalog(arenaPointers(inputs), &b);
    if (all.size() > limit)
        all.resize(limit);
    return all;
}

int consensus(const GridPairs& train)
{
    std::array<int, 10> votes { }, total { };
    for (const auto& [g, y] : train) {
        std::array<int, 10> count { };
        for (const auto& row : g)
            for (int c : row)
                if (c >= 0 && c < 10) {
                    ++count[c];
                    ++total[c];
                }
        ++votes[std::max_element(count.begin(), count.end()) - count.begin()];
    }
    int bg = 0;
    for (int c = 1; c < 10; ++c)
        if (std::tie(votes[c], total[c]) > std::tie(votes[bg], total[bg]))
            bg = c;
    return votes[bg] * 2 > static_cast<int>(train.size()) ? bg : -1;
}

std::optional<std::vector<GridData>> projectGoals(const OpPtr& frame, const std::vector<CropBox>& boxes, const Scenes& inputs, const GridPairs& train)
{
    if (!frame || (frame->kind != OpKind::CropToCell && !(frame->kind == OpKind::OverlayPanels && frame->reduction == Reduction::Or)))
        return std::nullopt;
    std::vector<GridData> goals;
    for (size_t i = 0; i < train.size(); ++i) {
        auto& [x, y] = train[i];
        GridData g(x.size(), std::vector<int>(x.front().size(), -1));
        if (frame->kind == OpKind::CropToCell) {
            auto& b = boxes[i];
            if (b.l < 0 || b.r - b.l + 1 != gridW(y) || b.b - b.t + 1 != gridH(y))
                return std::nullopt;
            for (int j = 0; j < gridH(y); ++j)
                for (int k = 0; k < gridW(y); ++k)
                    g[b.t + j][b.l + k] = y[j][k];
        } else {
            auto& a = inputs[i];
            int bg  = static_cast<int>(a.get(a.activeScene(), "bg").asInt(0));
            for (CellId p : a.inScene(a.activeScene(), "Panel")) {
                int left = static_cast<int>(a.get(p, "left").asInt()), top = static_cast<int>(a.get(p, "top").asInt());
                if (a.get(p, "width").asInt() != gridW(y) || a.get(p, "height").asInt() != gridH(y))
                    return std::nullopt;
                for (int j = 0; j < gridH(y); ++j)
                    for (int k = 0; k < gridW(y); ++k) {
                        int now = x[top + j][left + k], want = y[j][k];
                        g[top + j][left + k] = want == bg ? bg : now == bg ? -1 : now == want ? want : bg;
                    }
            }
        }
        goals.push_back(std::move(g));
    }
    return goals;
}

std::string identity(const OpProgram& p)
{
    return programToJson(p).dump();
}

int64_t elapsedUs(std::chrono::steady_clock::time_point t0)
{
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t0).count();
}

bool run(CellArena& a, const OpProgram& p, SynthTelemetry& tel, ExecutionTrace* result = nullptr)
{
    uint64_t detBefore = a.pageDetaches();
    ExecutionTrace t;
    bool ok = executeProgram(a, p, 20000, &t);
    tel.vmTicks += t.ticks;
    tel.pageDetaches += (a.pageDetaches() - detBefore);
    tel.peakArenaCells = std::max(tel.peakArenaCells, a.cellCount());
    if (result)
        *result = std::move(t);
    return ok;
}

struct ParsedCache
{
    int bg = -1;
    std::map<ParseMode, std::pair<Scenes, Scenes>> byMode;
};

bool validGridPairs(const GridPairs& train)
{
    if (train.empty()) return false;
    for (auto& pair : train)
        for (auto grid : { &pair.first, &pair.second }) {
            if (grid->empty() || grid->front().empty() || gridH(*grid) > 30 || gridW(*grid) > 30)
                return false;
            for (auto& row : *grid)
                if (row.size() != grid->front().size())
                    return false;
        }
    return true;
}

ParsedCache buildParsedCache(const GridPairs& train, int bg, SynthTelemetry& tel)
{
    ParsedCache cache;
    cache.bg = bg;
    auto t0  = std::chrono::steady_clock::now();
    for (auto mode : { ParseMode::Parts4, ParseMode::Figs8, ParseMode::Multi8, ParseMode::ByColor }) {
        auto& [inputs, targets] = cache.byMode[mode];
        inputs.reserve(train.size());
        targets.reserve(train.size());
        for (const auto& [x, y] : train) {
            inputs.emplace_back().loadGrid(x, mode, true, cache.bg);
            targets.emplace_back().loadGrid(y, mode, true, cache.bg);
            tel.peakArenaCells = std::max(tel.peakArenaCells, inputs.back().cellCount());
        }
    }
    tel.parseUs += elapsedUs(t0);
    return cache;
}

bool supported(const OpPtr& op, const std::map<const OpNode*, int>& counts, int need)
{
    if (!op)
        return true;
    if (op->kind == OpKind::For || op->kind == OpKind::Repeat) {
        auto it = counts.find(op.get());
        if (it == counts.end() || it->second < need)
            return false;
    }
    for (auto s : op->steps)
        if (!supported(s, counts, need))
            return false;
    return supported(op->body, counts, need) && supported(op->alt, counts, need);
}

std::vector<SynthCandidate> synthesizeCore(const GridPairs& train, const SynthCapabilities& caps, SynthTelemetry& tel, int bg, const ParsedCache* cache = nullptr, const std::vector<size_t>* indices = nullptr)
{
    std::vector<SynthCandidate> found;
    if (caps.rounds <= 0 || !validGridPairs(train))
        return found;
    bool useCache = cache && indices && indices->size() == train.size() && cache->bg == bg;
    std::set<std::string> seen;
    struct StatsScope
    {
        InductionStats* saved;
        explicit StatsScope(InductionStats* now) : saved(activeStats) { activeStats = now; }
        ~StatsScope() { activeStats = saved; }
    } statsScope(&tel.induction);
    struct Parse
    {
        Scenes inputs, targets;
    };
    std::map<ParseMode, Parse> parses;
    struct Entry
    {
        ParseMode mode;
        Island island;
    };
    std::vector<Entry> frontier;
    std::map<std::vector<uint64_t>, std::vector<size_t>> buckets;
    std::vector<Entry> next;
    auto measure = [&](ParseMode mode, const CellArena& scene, const OpPtr& pending, size_t i) -> std::optional<GraphDelta> {
        auto projected = scene;
        if (pending && !run(projected, { pending, mode, bg }, tel))
            return std::nullopt;
        auto d = diffScenes(projected, parses.at(mode).targets[i]);
        return d.dimErr ? std::nullopt : std::optional(std::move(d));
    };
    auto sumError = [](const Island& node) {
        return std::accumulate(node.delta.begin(), node.delta.end(), 0.0, [](double sum, const GraphDelta& d) { return sum + d.error; });
    };
    auto accept = [&](ParseMode mode, Island node, const Island* parent) {
        auto& parse = parses.at(mode);
        for (size_t i = node.delta.size(); i < train.size(); ++i) {
            auto d = measure(mode, node.scenes[i], node.pending, i);
            if (!d)
                return;
            node.delta.push_back(std::move(*d));
        }
        double err = sumError(node), prior = parent ? sumError(*parent) : 0;
        double mean = err / static_cast<double>(train.size());
        if (!parent && !node.pending && (tel.startError < 0 || mean < tel.startError))
            tel.startError = mean;
        if (tel.bestError < 0 || mean < tel.bestError) {
            tel.bestError   = mean;
            tel.bestProgram = formatProgram({ combineSteps({ node.prefix, node.frame, node.tail, node.pending }), mode, bg });
        }
        if (parent && err >= prior) {
            if (parent->slack <= 0 || err > 1.5 * prior)
                return;
            node.slack = parent->slack - 1;
            ++tel.slackSteps;
        }
        auto root = combineSteps({ node.prefix, node.frame, node.tail, node.pending });
        OpProgram p { root, mode, bg };
        node.score = programCost(p) + 10 * err + (node.pending ? 0.5 : 0.0);
        if (!err) {
            if (!node.frame && !node.tail)
                return;
            auto tr = std::chrono::steady_clock::now();
            CellArena storage;
            auto ast = reconstructProgramFromArena(storage, materializeProgramInArena(storage, p));
            if (identity(ast) != identity(p)) {
                tel.replayUs += elapsedUs(tr);
                return;
            }
            auto replay = programFromJson(programToJson(ast));
            if (identity(replay) != identity(p)) {
                tel.replayUs += elapsedUs(tr);
                return;
            }
            std::set<std::string> reads;
            std::map<const OpNode*, int> counts;
            bool necessary = false;
            for (size_t i = 0; i < train.size(); ++i) {
                ++tel.replayed;
                auto a = parse.inputs[i];
                ExecutionTrace trace;
                if (!run(a, replay, tel, &trace) || a.extractGrid() != train[i].second) {
                    tel.replayUs += elapsedUs(tr);
                    return;
                }
                for (auto op : std::set<const OpNode*>(trace.activeLoops.begin(), trace.activeLoops.end()))
                    ++counts[op];
                reads.insert(trace.reads.begin(), trace.reads.end());
                if (node.prefix && !necessary) {
                    auto b    = parse.inputs[i];
                    necessary = !run(b, { combineSteps({ node.frame, node.tail, node.pending }), mode, bg }, tel) || b.extractGrid() != train[i].second;
                }
            }
            tel.replayUs += elapsedUs(tr);
            if (node.prefix && (!necessary || reads.empty()))
                return;
            if (!supported(replay.root, counts, static_cast<int>(std::min<size_t>(2, train.size()))))
                return;
            found.push_back({ p, formatProgram(p), programCost(p), necessary ? static_cast<int>(reads.size()) : 0 });
            return;
        }
        if (node.round >= caps.rounds)
            return;
        auto th = std::chrono::steady_clock::now();
        std::vector<uint64_t> key { static_cast<uint64_t>(mode) };
        for (auto& a : node.scenes)
            key.push_back(a.stateHash());
        key.push_back(node.pending ? std::hash<std::string> {}(identity({ node.pending, mode, bg })) : 0);
        auto& bucket = buckets[key];
        for (size_t index : bucket) {
            auto& prev = next[index].island;
            bool equal = true;
            for (size_t i = 0; i < train.size(); ++i)
                if (!prev.scenes[i].structurallyEqual(node.scenes[i])) {
                    equal = false;
                    break;
                }
            if (equal) {
                if (node.score < prev.score)
                    prev = std::move(node);
                tel.hashUs += elapsedUs(th);
                return;
            }
        }
        bucket.push_back(next.size());
        next.push_back({ mode, std::move(node) });
        tel.hashUs += elapsedUs(th);
    };

    for (auto mode : { ParseMode::Parts4, ParseMode::Figs8, ParseMode::Multi8, ParseMode::ByColor }) {
        if (tel.statesExpanded >= caps.maxStates) {
            tel.exhausted = true;
            break;
        }
        auto& [inputs, targets] = parses[mode];
        if (useCache) {
            const auto& [cIn, cOut] = cache->byMode.at(mode);
            inputs.reserve(indices->size());
            targets.reserve(indices->size());
            for (size_t idx : *indices) {
                inputs.push_back(cIn[idx]);
                targets.push_back(cOut[idx]);
            }
        } else {
            auto tp = std::chrono::steady_clock::now();
            for (const auto& [x, y] : train) {
                inputs.emplace_back().loadGrid(x, mode, true, bg);
                targets.emplace_back().loadGrid(y, mode, true, bg);
                tel.peakArenaCells = std::max(tel.peakArenaCells, inputs.back().cellCount());
            }
            tel.parseUs += elapsedUs(tp);
        }
        ++tel.statesExpanded;
        auto ts     = std::chrono::steady_clock::now();
        auto frames = discoverFrames(train, mode, inputs, 8);
        bool cropFits = std::any_of(frames.begin(), frames.end(), [](auto& f) { return f.cropOp && f.cropOp->kind == OpKind::CropToCell; });
        auto layered  = std::all_of(train.begin(), train.end(), [](auto& pair) {
            auto parts = [](int whole, int part) {
                for (int gap : { 0, 1 })
                    if ((whole + gap) % (part + gap) == 0)
                        return (whole + gap) / (part + gap);
                return 0;
            };
            int n = parts(gridW(pair.first), gridW(pair.second)) * parts(gridH(pair.first), gridH(pair.second));
            return n >= 2 && n <= 4;
        });
        if (!caps.eraseInputOnCrop && (!cropFits || layered))
            for (auto& canvas : discoverCanvases(train, mode, inputs))
                frames.push_back(std::move(canvas));
        for (auto& f : frames)
            if (f.cropOp)
                tel.frames.push_back({ f.cropOp, mode, bg });
        tel.selectUs += elapsedUs(ts);
        std::set<std::string> uniqueFrames;
        for (auto& fh : frames) {
            if (!uniqueFrames.insert(identity({ fh.cropOp, mode, bg })).second)
                continue;
            std::vector<OpPtr> prefixes { nullptr };
            if (fh.cropOp && caps.allowForwardBindings)
                prefixes = buildForwardBindingPrefixes(inputs, caps);
            if (caps.matchedMaps && fh.cropOp && caps.allowForwardBindings) {
                std::erase_if(prefixes, [](auto p) { return p && p->kind == OpKind::For; });
                for (auto& src : mapSources(inputs, fh.cropBoxes))
                    prefixes.push_back(src.builder());
            }
            for (auto pre : prefixes) {
                if (fh.cropOp) {
                    ++tel.candidatesGenerated;
                    if (pre)
                        ++tel.producerAttempts;
                }
                Island node { inputs, pre, fh.cropOp, nullptr, fh.cropBoxes };
                node.slack = caps.slack;
                for (auto& pair : train)
                    node.goals.push_back(pair.second);
                if (!fh.cropOp)
                    for (auto& a : node.scenes)
                        a.preserveInput();
                node.round = fh.cropOp ? (fh.cropOp->kind == OpKind::Seq ? static_cast<int>(fh.cropOp->steps.size()) : 1) : 0;
                if (node.round > caps.rounds)
                    continue;
                auto tb = std::chrono::steady_clock::now();
                bool ok = true;
                for (auto& a : node.scenes) {
                    if ((pre && !run(a, { pre, mode, bg }, tel)) || (fh.cropOp && !run(a, { fh.cropOp, mode, bg }, tel))) {
                        ok = false;
                        break;
                    }
                }
                tel.branchUs += elapsedUs(tb);
                if (ok)
                    accept(mode, std::move(node), nullptr);
            }
            if (caps.rounds < 2 || !fh.cropOp)
                continue;
            if (auto goals = projectGoals(fh.cropOp, fh.cropBoxes, inputs, train)) {
                Island node { inputs, nullptr, nullptr, nullptr, std::vector<CropBox>(train.size()) };
                node.pending = fh.cropOp;
                node.goals   = std::move(*goals);
                node.round   = 1;
                node.slack   = caps.slack;
                ++tel.projectedIslands;
                accept(mode, std::move(node), nullptr);
            }
        }
    }
    auto prune = [&]() {
        std::stable_sort(next.begin(), next.end(), [](auto& x, auto& y) { return x.island.score < y.island.score; });
        std::set<size_t> chosen;
        for (int j = 0; j < caps.beam && j < static_cast<int>(next.size()); ++j)
            chosen.insert(j);
        for (size_t i = 0; i < train.size() && !next.empty(); ++i) {
            size_t best = 0;
            for (size_t j = 1; j < next.size(); ++j)
                if (next[j].island.delta[i].error < next[best].island.delta[i].error)
                    best = j;
            chosen.insert(best);
        }
        std::set<std::string> memory;
        std::set<ParseMode> projected;
        for (size_t j = 0; j < next.size(); ++j) {
            auto& island = next[j].island;
            if (island.prefix && memory.insert(identity({ island.prefix, next[j].mode })).second)
                chosen.insert(j);
            if (island.pending && projected.insert(next[j].mode).second)
                chosen.insert(j);
        }
        frontier.clear();
        for (auto j : chosen)
            frontier.push_back(std::move(next[j]));
        next.clear();
        buckets.clear();
    };
    prune();
    while (!frontier.empty()) {
        for (auto& [mode, node] : frontier) {
            if (tel.statesExpanded >= caps.maxStates) {
                tel.exhausted = true;
                break;
            }
            ++tel.statesExpanded;
            tel.deepestRound        = std::max(tel.deepestRound, node.round + 1);
            auto& [inputs, targets] = parses.at(mode);
            auto emit               = [&](OpPtr bind, OpPtr step) {
                if (bind && (node.prefix || node.pending))
                    return;
                auto prefix  = bind ? bind : node.prefix;
                auto tail    = combineSteps({ node.tail, step });
                auto program = OpProgram { combineSteps({ prefix, node.frame, tail, node.pending }), mode, bg };
                if (!seen.insert(identity(program)).second)
                    return;
                ++tel.candidatesGenerated;
                auto tb = std::chrono::steady_clock::now();
                Island child { bind ? inputs : node.scenes, prefix, node.frame, tail, node.boxes };
                child.round   = node.round + 1;
                child.pending = node.pending;
                child.goals   = node.goals;
                child.slack   = node.slack;
                double err = 0, prior = sumError(node);
                bool alive = true;
                for (size_t i = 0; i < train.size() && alive; ++i) {
                    alive  = run(child.scenes[i], bind ? program : OpProgram { step, mode, bg }, tel);
                    auto d = alive ? measure(mode, child.scenes[i], node.pending, i) : std::nullopt;
                    alive  = d.has_value();
                    if (alive) {
                        err += d->error;
                        alive = node.slack > 0 ? err <= 1.5 * prior : err < prior;
                        child.delta.push_back(std::move(*d));
                    }
                }
                tel.branchUs += elapsedUs(tb);
                if (alive)
                    accept(mode, std::move(child), &node);
            };
            int64_t subBefore = tel.branchUs + tel.hashUs + tel.replayUs;
            auto ts           = std::chrono::steady_clock::now();
            explain({ inputs, targets, train, caps, tel, bg, mode }, node, emit);
            int64_t subAfter = tel.branchUs + tel.hashUs + tel.replayUs;
            tel.selectUs += std::max<int64_t>(0, elapsedUs(ts) - (subAfter - subBefore));
        }
        prune();
    }
    std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) {
        return std::tie(a.cost, a.dsl) < std::tie(b.cost, b.dsl);
    });
    return found;
}

} // namespace

std::optional<GridData> predictWithArm(const OpProgram& prog, const GridData& input, SynthArm arm)
{
    nlohmann::json j = programToJson(prog);
    OpProgram clean  = programFromJson(j);
    CellArena arena;
    arena.loadGrid(input, clean.parseMode, true, clean.forcedBg);

    SynthConfig tmpCfg;
    tmpCfg.arm = arm;
    auto caps  = capabilitiesFor(tmpCfg);
    if (caps.eraseInputOnCrop && clean.root) {
        if (clean.root->kind == OpKind::CropToCell) {
            if (!executeProgram(arena, clean)) return std::nullopt;
            arena.erase(arena.env(), "input");
            return arena.extractGrid();
        }
        if (clean.root->kind == OpKind::Seq) {
            for (const auto& step : clean.root->steps) {
                OpProgram sp { step, clean.parseMode, clean.forcedBg };
                if (!executeProgram(arena, sp)) return std::nullopt;
                if (step && step->kind == OpKind::CropToCell) {
                    arena.erase(arena.env(), "input");
                }
            }
            return arena.extractGrid();
        }
    }

    if (!executeProgram(arena, clean)) return std::nullopt;
    return arena.extractGrid();
}

static void addExecutionWork(SynthTelemetry& total, const SynthTelemetry& run)
{
    total.vmTicks += run.vmTicks;
    total.producerAttempts += run.producerAttempts;
    total.replayed += run.replayed;
    total.pageDetaches += run.pageDetaches;
    total.parseUs += run.parseUs;
    total.selectUs += run.selectUs;
    total.branchUs += run.branchUs;
    total.hashUs += run.hashUs;
    total.replayUs += run.replayUs;
    total.peakArenaCells = std::max(total.peakArenaCells, run.peakArenaCells);
}

void SynthTelemetry::addBackgroundWork(const SynthTelemetry& other)
{
    addExecutionWork(*this, other);
    backgroundAttempts += other.backgroundAttempts;
    statesExpanded += other.statesExpanded;
    candidatesGenerated += other.candidatesGenerated;
    foldStates += other.foldStates;
    foldCandidates += other.foldCandidates;
    projectedIslands += other.projectedIslands;
    slackSteps += other.slackSteps;
    deepestRound = std::max(deepestRound, other.deepestRound);
    exhausted |= other.exhausted;
    induction.termsIndexed += other.induction.termsIndexed;
    induction.obligations += other.induction.obligations;
    induction.solved += other.induction.solved;
    induction.toolFinderCalls += other.induction.toolFinderCalls;
    induction.toolFinderHits += other.induction.toolFinderHits;
    for (const auto& [key, count] : other.induction.residuals)
        induction.residuals[key] += count;
}

static std::vector<SynthCandidate> synthesizeOn(const GridPairs& train, const SynthConfig& cfg, SynthTelemetry& tel, std::optional<int> forced)
{
    tel     = { };
    tel.arm = cfg.arm;
    auto background   = [&](const GridPairs& pairs) { return forced ? *forced : consensus(pairs); };
    ParsedCache cache = buildParsedCache(train, background(train), tel);
    tel.background    = cache.bg;
    tel.backgroundAttempts = 1;
    auto caps         = capabilitiesFor(cfg);
    std::vector<size_t> allIdx(train.size());
    std::iota(allIdx.begin(), allIdx.end(), 0);
    auto raw = synthesizeCore(train, caps, tel, cache.bg, &cache, &allIdx);
    if (train.size() >= 2 && (cfg.auditFolds || (cfg.verifyLopo && !raw.empty()))) {
        std::map<std::string, int> recovered;
        for (size_t k = 0; k < train.size(); ++k) {
            auto rest = train;
            rest.erase(rest.begin() + k);
            std::vector<size_t> foldIdx;
            foldIdx.reserve(train.size() - 1);
            for (size_t j = 0; j < train.size(); ++j)
                if (j != k) foldIdx.push_back(j);
            SynthTelemetry fold;
            auto programs = synthesizeCore(rest, caps, fold, background(rest), &cache, &foldIdx);
            tel.foldStates += fold.statesExpanded;
            tel.foldCandidates += fold.candidatesGenerated;
            addExecutionWork(tel, fold);
            std::vector<GridData> distinct;
            std::set<std::string> hits;
            int rank = 0;
            auto tr  = std::chrono::steady_clock::now();
            for (auto& fc : programs) {
                CellArena a;
                if (fc.program.forcedBg == cache.bg && cache.byMode.contains(fc.program.parseMode)) {
                    a = cache.byMode.at(fc.program.parseMode).first[k];
                } else {
                    a.loadGrid(train[k].first, fc.program.parseMode, true, fc.program.forcedBg);
                }
                if (!run(a, fc.program, tel))
                    continue;
                auto pred = a.extractGrid();
                if (!pred)
                    continue;
                if (cfg.auditFolds)
                    tel.foldFits.push_back({ k, fc.program, fc.cost, *pred == train[k].second });
                if (*pred != train[k].second && !raw.empty() && fc.cost > raw.front().cost)
                    continue;
                if (std::find(distinct.begin(), distinct.end(), *pred) == distinct.end())
                    distinct.push_back(*pred);
                if (*pred != train[k].second)
                    continue;
                if (!rank)
                    rank = static_cast<int>(distinct.size());
                if (rank <= 2)
                    hits.insert(identity(fc.program));
            }
            tel.replayUs += elapsedUs(tr);
            tel.lopoTop1 += rank == 1;
            tel.lopoPass2 += rank > 0 && rank <= 2;
            tel.lopoCoverage += rank > 0;
            tel.lopoSilent += distinct.empty();
            for (auto& key : hits)
                ++recovered[key];
        }
        for (auto& c : raw)
            if (auto it = recovered.find(identity(c.program)); it != recovered.end())
                c.foldsRecovered = it->second;
        if (!cfg.verifyLopo)
            return raw;
        if (!tel.lopoPass2 || tel.lopoPass2 + tel.lopoSilent != static_cast<int>(train.size()))
            return { };
        std::erase_if(raw,[&](const auto& c){ return !recovered.contains(identity(c.program)); });
        for (auto& c : raw)
            c.cost += 0.5 * (train.size() - recovered[identity(c.program)]);
        std::stable_sort(raw.begin(), raw.end(), [](auto& a, auto& b) { return a.cost < b.cost; });
    }
    if (!raw.empty()) {
        tel.bindingsConsumed = raw.front().bindingsConsumed;
        tel.winningCost      = raw.front().cost;
        tel.winningDsl       = raw.front().dsl;
    }
    return raw;
}

std::vector<SynthCandidate> synthesizePrograms(const GridPairs& train, const SynthConfig& cfg, SynthTelemetry* telemetry)
{
    SynthTelemetry local;
    auto& tel = telemetry ? *telemetry : local;
    tel       = { };
    tel.arm   = cfg.arm;
    if (!validGridPairs(train))
        return { };
    auto found = synthesizeOn(train, cfg, tel, std::nullopt);
    auto black = [](const auto& pair) { return std::any_of(pair.first.begin(), pair.first.end(), [](auto& row) { return std::find(row.begin(), row.end(), 0) != row.end(); }); };
    if (!found.empty() || tel.background == 0 || !std::all_of(train.begin(), train.end(), black))
        return found;
    SynthTelemetry second;
    found = synthesizeOn(train, cfg, second, 0);
    if (!found.empty() || (second.bestError >= 0 && (tel.bestError < 0 || second.bestError < tel.bestError)))
        std::swap(tel, second);
    tel.addBackgroundWork(second);
    return found;
}

} // namespace infocell::cells::graph
