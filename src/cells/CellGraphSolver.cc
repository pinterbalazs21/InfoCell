#include "CellGraphSolver.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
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

int gridH(const GridData& g) { return static_cast<int>(g.size()); }
int gridW(const GridData& g) { return g.empty() ? 0 : static_cast<int>(g[0].size()); }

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

std::vector<const CellArena*> arenaPointers(const std::vector<CellArena>& scenes)
{
    std::vector<const CellArena*> out;
    for (auto& a : scenes)
        out.push_back(&a);
    return out;
}

struct CropBox
{
    int l = -1, t = -1, r = -1, b = -1;
    bool contains(int x, int y) const { return x >= l && x <= r && y >= t && y <= b; }
};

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

std::vector<Box> toBoxes(const std::vector<CropBox>& boxes)
{
    std::vector<Box> out;
    for (auto& b : boxes)
        out.push_back({ b.l, b.t, b.r, b.b });
    return out;
}

std::vector<ExprPtr> abduceInputScalarExprs(
    const std::vector<CellArena>& inArenas,
    const std::vector<CropBox>& cropBoxes,
    const std::vector<int64_t>& obligation,
    QueryScope emitScope,
    int limit = 2)
{
    auto boxes = toBoxes(cropBoxes);
    return solveSceneValues(arenaPointers(inArenas), obligation, emitScope, &boxes, limit, activeStats);
}

std::vector<OpPtr> abduceMapBuilders(
    const std::vector<CellArena>& inArenas,
    const std::vector<CropBox>* cropBoxes,
    const std::vector<std::map<int64_t, int64_t>>& reqMaps,
    SynthTelemetry& tel,
    int limit = 2)
{
    std::vector<OpPtr> out;
    std::vector<Box> boxes;
    if (cropBoxes)
        boxes = toBoxes(*cropBoxes);
    for (auto& src : solveMapSources(arenaPointers(inArenas), reqMaps, cropBoxes ? &boxes : nullptr, activeStats)) {
        if (static_cast<int>(out.size()) >= limit)
            break;
        ++tel.producerAttempts;
        auto builder = src.builder();
        OpProgram p { builder };
        bool ok = true;
        for (size_t i = 0; i < inArenas.size() && ok; ++i) {
            if (reqMaps[i].empty())
                continue;
            CellArena test = inArenas[i];
            ExecutionTrace trace;
            ok = executeProgram(test, p, 4000, &trace);
            tel.vmTicks += trace.ticks;
            CellId mapId = ok ? test.get(test.env(), "map0").asRef() : kNullCell;
            ok = ok && test.alive(mapId);
            for (auto it = reqMaps[i].begin(); ok && it != reqMaps[i].end(); ++it) {
                Val got = test.mapGet(mapId, it->first);
                ok      = got.kind == ValKind::Int && got.asInt() == it->second;
            }
        }
        if (ok)
            out.push_back(builder);
    }
    return out;
}

OpPtr combineSteps(const std::vector<OpPtr>& parts)
{
    std::vector<OpPtr> clean;
    for (const auto& p : parts) {
        if (!p) continue;
        if (p->kind == OpKind::Seq) {
            for (const auto& s : p->steps) {
                if (s) clean.push_back(s);
            }
        } else {
            clean.push_back(p);
        }
    }
    if (clean.empty()) return OpNode::seq({});
    if (clean.size() == 1) return clean[0];
    return OpNode::seq(std::move(clean));
}

using E      = ExprNode;
using P      = PredNode;
using O      = OpNode;
using Scenes = std::vector<CellArena>;

std::vector<MapSource> mapSources(const Scenes& inputs, const std::vector<CropBox>& boxes, size_t limit = 6)
{
    auto b   = toBoxes(boxes);
    auto all = mapSourceCatalog(arenaPointers(inputs), &b);
    if (all.size() > limit)
        all.resize(limit);
    return all;
}

struct Island
{
    Scenes scenes;
    OpPtr prefix;
    OpPtr frame;
    OpPtr tail;
    std::vector<CropBox> boxes;
    std::vector<GraphDelta> delta;
    double score = 0;
    int round    = 0;
    OpPtr pending;
    std::vector<GridData> goals;
    int slack = 0;
};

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

PredPtr colorIs(int c)
{
    return P::compare(CmpOp::Eq, E::get(E::var("_"), "color"), E::litInt(c));
}

OpPtr paint(const std::string& type, PredPtr sel, ExprPtr value)
{
    auto op  = O::forEach("x", { type, sel }, O::set(E::var("x"), "color", value));
    op->refreshScene = true;
    return op;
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

using Emit = std::function<void(OpPtr, OpPtr)>;

void proposePaint(const Island& node, const Scenes& inputs, const GridPairs& train, const SynthCapabilities& caps, const Emit& emit, SynthTelemetry& tel)
{
    auto& scenes = node.scenes;
    for (std::string type : { "Object", "Hole" }) {
        std::vector<CellSample> cells;
        std::vector<int> wanted;
        std::set<int> colors;
        for (size_t i = 0; i < scenes.size(); ++i) {
            auto& a = scenes[i];
            for (auto id : a.inScene(a.activeScene(), type)) {
                int value    = -1;
                bool changed = false, conflict = false;
                for (auto px : a.get(id, "pixels").items) {
                    int c = node.goals[i][a.get(px, "y").asInt()][a.get(px, "x").asInt()];
                    if (c < 0)
                        continue;
                    if (value >= 0 && c != value) {
                        conflict = true;
                        break;
                    }
                    value = c;
                    changed |= c != a.get(px, "color").asInt();
                }
                cells.push_back({ &a, id, i });
                wanted.push_back(conflict ? -1 : value < 0 ? -2 : changed ? value : -1);
                if (wanted.back() >= 0)
                    colors.insert(value);
            }
        }
        if (colors.empty())
            continue;
        std::vector<CellSample> pos, neg;
        std::vector<int64_t> scalar(train.size(), -1), goal;
        bool uniform = true;
        for (size_t k = 0; k < cells.size(); ++k) {
            auto s = cells[k];
            if (wanted[k] == -2)
                continue;
            if (wanted[k] < 0) {
                neg.push_back(s);
                continue;
            }
            pos.push_back(s);
            goal.push_back(wanted[k]);
            if (scalar[s.demo] >= 0 && scalar[s.demo] != wanted[k])
                uniform = false;
            scalar[s.demo] = wanted[k];
        }
        auto sels = synthesizeBongardSelectors(type, "x", pos, neg, 3);
        if (colors.size() == 1) {
            bool safe = true;
            for (auto s : neg)
                if (s.arena->get(s.id, "color").asInt(-1) != *colors.begin())
                    safe = false;
            if (safe && !neg.empty())
                sels.insert(sels.begin(), nullptr);
            for (auto sel : sels)
                emit(nullptr, paint(type, sel, E::litInt(*colors.begin())));
        } else {
            for (int c : colors) {
                std::vector<CellSample> yes, no;
                for (size_t k = 0; k < cells.size(); ++k)
                    if (wanted[k] != -2)
                        (wanted[k] == c ? yes : no).push_back(cells[k]);
                for (auto sel : synthesizeBongardSelectors(type, "x", yes, no, 2))
                    emit(nullptr, paint(type, sel, E::litInt(c)));
            }
        }
        if (type == "Object" && pos.size() > 1) {
            std::map<std::pair<int, int>, std::vector<CellSample>> byColor;
            for (size_t k = 0; k < cells.size(); ++k)
                if (wanted[k] >= 0) {
                    auto s = cells[k];
                    byColor[{ static_cast<int>(s.arena->get(s.id, "color").asInt()), wanted[k] }].push_back(s);
                }
            if (byColor.size() > 1)
                for (auto& [pair, subset] : byColor) {
                    if (subset.size() < std::min<size_t>(2, train.size()))
                        continue;
                    auto sel = P::compare(CmpOp::Eq, E::get(E::var("x"), "color"), E::litInt(pair.first));
                    emit(nullptr, paint(type, sel, E::litInt(pair.second)));
                }
        }
        auto keepsNegatives = [&](const ExprPtr& value) {
            return std::all_of(neg.begin(), neg.end(), [&](const CellSample& s) {
                return evaluateExpr(*s.arena, value, "x", s.id) == s.arena->get(s.id, "color");
            });
        };
        if (colors.size() > 1)
            for (auto& value : solveCellValues(type, "x", pos, goal, 2, activeStats)) {
                if (value->kind == ExprKind::LitInt)
                    continue;
                if (keepsNegatives(value))
                    emit(nullptr, paint(type, nullptr, value));
                for (auto sel : sels)
                    emit(nullptr, paint(type, sel, value));
            }

        if (!sels.empty() && uniform && colors.size() > 1 && std::find(scalar.begin(), scalar.end(), -1) == scalar.end()) {
            auto send = [&](ExprPtr val, OpPtr bind = nullptr) {
                for (auto sel : sels)
                    emit(bind, paint(type, sel, val));
            };
            for (auto& expr : abduceInputScalarExprs(scenes, std::vector<CropBox>(train.size()), scalar, QueryScope::ActiveScene)) {
                send(expr);
                if (keepsNegatives(expr))
                    emit(nullptr, paint(type, nullptr, expr));
            }
            if (node.prefix)
                send(E::get(E::env(), "reg0"));
            if (node.frame && !node.prefix && (caps.allowOriginalInputScope || caps.allowDemandBindings)) {
                bool direct = caps.allowOriginalInputScope;
                ++tel.producerAttempts;
                for (auto& expr : abduceInputScalarExprs(inputs, node.boxes, scalar, direct ? QueryScope::OriginalInput : QueryScope::ActiveScene)) {
                    if (direct)
                        send(expr);
                    else
                        send(E::get(E::env(), "reg0"), O::set(E::env(), "reg0", expr));
                }
            }
        }
        if (type != "Object" || colors.size() < 2)
            continue;
        auto map = E::get(E::env(), "map0");
        for (auto& key : functionalKeys(type, "x", pos, goal, train.size(), 6)) {
            auto k     = key.term.expr;
            auto apply = paint(type, P::mapHas(map, k), E::mapGet(map, k));
            if (node.prefix) {
                if (scenes.front().has(scenes.front().env(), "map0"))
                    emit(nullptr, apply);
                continue;
            }
            if (key.constant && key.merged.size() <= 10)
                emit(nullptr, combineSteps({ literalTable(key.merged), apply }));
            if (!node.frame) {
                if (!node.pending)
                    for (auto& b : abduceMapBuilders(scenes, nullptr, key.required, tel, 1))
                        emit(nullptr, combineSteps({ b, apply }));
                continue;
            }
            if (caps.allowOriginalInputScope) {
                auto boxes = toBoxes(node.boxes);
                for (auto& src : solveMapSources(arenaPointers(inputs), key.required, &boxes, activeStats)) {
                    for (auto sel : sels)
                        emit(nullptr, paint(type, sel, src.lookup(k, QueryScope::OriginalInput)));
                    break;
                }
            }
            if (caps.allowDemandBindings)
                for (auto& b : abduceMapBuilders(inputs, &node.boxes, key.required, tel))
                    emit(b, apply);
        }
    }
}

void proposeBridges(const Island& node, const GridPairs& train, const Emit& emit)
{
    if (!std::all_of(node.delta.begin(), node.delta.end(), [](auto& d) { return d.backgroundOnly; }))
        return;
    std::vector<const CellArena*> scenes;
    for (auto& a : node.scenes)
        scenes.push_back(&a);
    for (auto& [slot, kind, target] : discoverSchema(scenes, "Pixel")) {
        if (kind != SlotType::Color || slot == "color")
            continue;
        int literal   = -1;
        bool constant = true, copy = true;
        int support = 0;
        for (size_t i = 0; i < train.size() && (copy || constant); ++i) {
            auto& a      = node.scenes[i];
            auto pixels  = a.get(a.activeScene(), "pixels");
            auto& target = train[i].second;
            int width    = gridW(target);
            bool acted   = false;
            for (size_t j = 0; j < pixels.items.size(); ++j) {
                auto source = a.get(pixels.items[j], slot);
                if (source.isEmpty())
                    continue;
                int c = target[j / width][j % width];
                if (c == a.get(pixels.items[j], "color").asInt()) {
                    copy = constant = false;
                    break;
                }
                acted = true;
                if (literal == -1)
                    literal = c;
                constant &= literal == c;
                copy &= source.asInt() == c;
            }
            support += acted;
        }
        if (support < static_cast<int>(std::min<size_t>(2, train.size())))
            continue;
        auto x = E::var("x");
        if (copy)
            emit(nullptr, paint("Pixel", P::has(x, slot), E::get(x, slot)));
        if (constant)
            emit(nullptr, paint("Pixel", P::has(x, slot), E::litInt(literal)));
    }
}

void proposePixels(const Island& node, const Emit& emit)
{
    struct PixelClass
    {
        CellSample cell;
        int color    = 0;
        int goal     = -1;
        bool mixed   = false;
        bool changed() const { return !mixed && goal >= 0 && goal != color; }
    };
    auto scenes = arenaPointers(node.scenes);
    auto schema = discoverSchema(scenes, "Pixel");
    std::vector<PixelClass> classes;
    std::set<int> colors;
    for (size_t i = 0; i < scenes.size(); ++i) {
        auto& a = *scenes[i];
        std::vector<SlotId> slots;
        for (auto& s : schema)
            slots.push_back(a.findSlot(s.slot));
        std::map<std::vector<int64_t>, size_t> index;
        auto pixels = a.get(a.activeScene(), "pixels").items;
        int width   = gridW(node.goals[i]);
        if (static_cast<int>(pixels.size()) != width * gridH(node.goals[i]))
            return;
        for (size_t j = 0; j < pixels.size(); ++j) {
            int goal = node.goals[i][j / width][j % width];
            if (goal < 0)
                continue;
            std::vector<int64_t> key;
            for (auto s : slots) {
                Val v = a.get(pixels[j], s);
                key.push_back(v.isEmpty() ? kNoValue : v.kind == ValKind::Ref ? static_cast<int64_t>(v.asRef()) : v.num);
            }
            auto [it, fresh] = index.emplace(std::move(key), classes.size());
            if (fresh)
                classes.push_back({ { &a, pixels[j], i }, static_cast<int>(a.get(pixels[j], "color").asInt()), goal });
            else if (classes[it->second].goal != goal)
                classes[it->second].mixed = true;
        }
    }
    std::vector<CellSample> cells, changed;
    std::vector<int64_t> goals;
    for (auto& c : classes) {
        cells.push_back(c.cell);
        if (c.changed()) {
            colors.insert(c.goal);
            changed.push_back(c.cell);
            goals.push_back(c.goal);
        }
    }
    if (changed.empty())
        return;

    using Indices  = std::vector<size_t>;
    auto x         = E::var("x");
    auto table     = indexCells("Pixel", "x", cells, activeStats);
    size_t support = std::min<size_t>(2, scenes.size());
    std::vector<std::pair<OpPtr, Indices>> rules;
    auto combine = [&]() {
        std::vector<OpPtr> steps;
        std::set<size_t> covered;
        while (steps.size() < 4) {
            size_t best = 0, gain = 0;
            for (size_t r = 0; r < rules.size(); ++r) {
                size_t fresh = static_cast<size_t>(std::count_if(rules[r].second.begin(), rules[r].second.end(), [&](size_t i) { return !covered.contains(i); }));
                if (fresh > gain)
                    best = r, gain = fresh;
            }
            if (!gain)
                break;
            steps.push_back(rules[best].first);
            covered.insert(rules[best].second.begin(), rules[best].second.end());
        }
        if (steps.size() > 1)
            emit(nullptr, combineSteps(steps));
    };
    auto cover     = [&](const Indices& pos, const Indices& neg, const ExprPtr& value, int limit) {
        std::set<size_t> demos;
        for (size_t i : pos)
            demos.insert(cells[i].demo);
        if (demos.size() < support)
            return false;
        auto sels = induceSelectors(table, pos, neg, limit, true);
        for (auto& sel : sels)
            emit(nullptr, paint("Pixel", sel, value));
        if (!sels.empty())
            rules.emplace_back(paint("Pixel", sels.front(), value), pos);
        return !sels.empty();
    };

    for (int color : colors.size() <= 6 ? colors : std::set<int> {}) {
        Indices pos, neg;
        for (size_t i = 0; i < classes.size(); ++i)
            if (classes[i].changed() && classes[i].goal == color)
                pos.push_back(i);
            else if (classes[i].mixed || classes[i].goal != color)
                neg.push_back(i);
        if (cover(pos, neg, E::litInt(color), 2))
            continue;
        for (auto& s : schema) {
            if (s.type != SlotType::Ref && !s.slot.ends_with("ridge") && s.slot != "bridgeColor")
                continue;
            Indices part;
            for (size_t i : pos)
                if (cells[i].arena->has(cells[i].id, s.slot))
                    part.push_back(i);
            if (!part.empty() && part.size() < pos.size())
                cover(part, neg, E::litInt(color), 1);
        }
    }
    if (colors.size() < 2)
        return combine();
    auto copyColumn = [&](const ExprPtr& value, const std::vector<int64_t>& column, int limit) {
        Indices pos, neg;
        for (size_t i = 0; i < classes.size(); ++i) {
            int64_t got = column[i];
            if (classes[i].mixed || got != classes[i].goal)
                neg.push_back(i);
            else if (classes[i].changed())
                pos.push_back(i);
        }
        cover(pos, neg, value, limit);
    };
    auto copy = [&](const ExprPtr& value, int limit) {
        std::vector<int64_t> column;
        for (auto& c : cells)
            column.push_back(evaluateExpr(*c.arena, value, "x", c.id).asInt(-1));
        copyColumn(value, column, limit);
    };
    for (auto& value : solveCellValues("Pixel", "x", changed, goals, 2, activeStats))
        if (value->kind != ExprKind::LitInt)
            copy(value, 2);
    for (auto& s : schema) {
        if (s.slot == "color")
            continue;
        if (s.type == SlotType::Color)
            copy(E::get(x, s.slot), 1);
        else if (s.type == SlotType::Ref && s.target == "Object")
            copy(E::get(E::get(x, s.slot), "color"), 1);
    }
    std::vector<std::pair<size_t, size_t>> linked;
    for (size_t t = 0; t < table.terms.size(); ++t) {
        auto& e = table.terms[t].expr;
        if (table.terms[t].type != SlotType::Color || e->kind != ExprKind::GetSlot || e->lhs->kind != ExprKind::GetSlot || !CellArena::isLinkSlot(e->lhs->name))
            continue;
        size_t right = 0;
        for (size_t i = 0; i < classes.size(); ++i)
            right += classes[i].changed() && table.values[t][i] == classes[i].goal;
        if (right)
            linked.emplace_back(right, t);
    }
    std::stable_sort(linked.begin(), linked.end(), [](auto& a, auto& b) { return a.first > b.first; });
    for (size_t k = 0; k < linked.size() && k < 8; ++k)
        copyColumn(table.terms[linked[k].second].expr, table.values[linked[k].second], 1);
    combine();
}

void proposeGrowth(const Island& node, int bg, ParseMode mode, const Emit& emit)
{
    static const std::array<std::string, 8> neighbors { "leftColor", "rightColor", "upColor", "downColor", "upLeftColor", "upRightColor", "downLeftColor", "downRightColor" };
    size_t demos = node.scenes.size();
    std::vector<std::vector<CellId>> pixels(demos);
    std::map<std::pair<int, int>, std::set<size_t>> writes;
    for (size_t i = 0; i < demos; ++i) {
        auto& a   = node.scenes[i];
        pixels[i] = a.get(a.activeScene(), "pixels").items;
        int width = gridW(node.goals[i]);
        if (static_cast<int>(pixels[i].size()) != width * gridH(node.goals[i]))
            return;
        for (size_t j = 0; j < pixels[i].size(); ++j) {
            int from = static_cast<int>(a.get(pixels[i][j], "color").asInt()), to = node.goals[i][j / width][j % width];
            if (to >= 0 && to != from)
                writes[{ from, to }].insert(i);
        }
    }
    std::erase_if(writes, [&](auto& w) { return w.second.size() < std::min<size_t>(2, demos); });
    if (writes.empty() || writes.size() > 4)
        return;

    Scenes finished = node.scenes;
    for (size_t i = 0; i < demos; ++i) {
        finished[i].has(pixels[i].front(), "seenLeft");
        int width = gridW(node.goals[i]);
        for (size_t j = 0; j < pixels[i].size(); ++j)
            if (int to = node.goals[i][j / width][j % width]; to >= 0)
                finished[i].set(pixels[i][j], "color", Val::makeInt(to));
    }
    std::set<std::string> usable(neighbors.begin(), neighbors.end());
    for (auto& s : discoverSchema(arenaPointers(finished), "Pixel"))
        if (s.type == SlotType::Ref && s.slot != "owner")
            usable.insert(s.slot);

    auto x = E::var("x");
    for (auto& [write, where] : writes) {
        auto [from, to] = write;
        std::vector<CellSample> cells;
        std::vector<char> painted, mixed;
        for (size_t i = 0; i < demos; ++i) {
            std::map<std::vector<int64_t>, size_t> index;
            std::vector<SlotId> slots;
            for (auto& s : usable)
                slots.push_back(finished[i].findSlot(s));
            for (CellId px : pixels[i]) {
                if (node.scenes[i].get(px, "color").asInt() != from)
                    continue;
                std::vector<int64_t> key;
                for (auto s : slots) {
                    Val v = finished[i].get(px, s);
                    key.push_back(v.isEmpty() ? kNoValue : v.kind == ValKind::Ref ? static_cast<int64_t>(v.asRef()) : v.num);
                }
                bool paint       = finished[i].get(px, "color").asInt() == to;
                auto [it, fresh] = index.emplace(std::move(key), cells.size());
                if (fresh) {
                    cells.push_back({ &finished[i], px, i });
                    painted.push_back(paint);
                    mixed.push_back(false);
                } else if (painted[it->second] != static_cast<char>(paint)) {
                    mixed[it->second] = true;
                }
            }
        }
        auto table = indexCells("Pixel", "x", cells, activeStats);
        keepSlots(table, usable);
        std::vector<std::pair<double, PredPtr>> clauses;
        for (auto& side : neighbors) {
            std::map<int64_t, std::pair<std::vector<size_t>, std::vector<size_t>>> byColor;
            for (size_t i = 0; i < cells.size(); ++i)
                if (Val v = cells[i].arena->get(cells[i].id, side); !v.isEmpty() && v.num != from)
                    (painted[i] && !mixed[i] ? byColor[v.num].first : byColor[v.num].second).push_back(i);
            for (auto& [color, split] : byColor) {
                std::set<size_t> support;
                for (size_t i : split.first)
                    support.insert(cells[i].demo);
                if (support.size() < std::min<size_t>(2, demos))
                    continue;
                for (auto& extra : induceSelectors(table, split.first, split.second, 2, true)) {
                    auto clause = P::and_(P::compare(CmpOp::Eq, E::get(x, "color"), E::litInt(from)), P::compare(CmpOp::Eq, E::get(x, side), E::litInt(color)));
                    if (extra)
                        clause = P::and_(clause, extra);
                    clauses.emplace_back(predCostOf(clause), clause);
                }
            }
        }
        std::stable_sort(clauses.begin(), clauses.end(), [](auto& a, auto& b) { return a.first < b.first; });
        if (clauses.size() > 12)
            clauses.resize(12);

        auto grow = [&](const std::vector<PredPtr>& chosen) {
            std::vector<OpPtr> steps;
            for (auto& c : chosen)
                steps.push_back(O::forEach("x", { "Pixel", c }, O::set(x, "color", E::litInt(to))));
            auto op          = O::repeat(combineSteps(steps), P::lit(true), 0);
            op->refreshScene = true;
            return op;
        };
        auto reach = [&](const std::vector<PredPtr>& chosen) {
            auto op          = grow(chosen);
            op->refreshScene = false;
            int fixed        = 0;
            for (size_t i = 0; i < demos; ++i) {
                CellArena a = node.scenes[i];
                if (!executeProgram(a, { op, mode, bg }))
                    return -1;
                int width = gridW(node.goals[i]);
                for (size_t j = 0; j < pixels[i].size(); ++j) {
                    auto now = a.get(pixels[i][j], "color").asInt();
                    if (now == node.scenes[i].get(pixels[i][j], "color").asInt())
                        continue;
                    if (now != node.goals[i][j / width][j % width])
                        return -1;
                    ++fixed;
                }
            }
            return fixed;
        };
        std::map<PredPtr, int> alone;
        std::erase_if(clauses, [&](auto& c) { return (alone[c.second] = reach({ c.second })) < 0; });
        std::vector<PredPtr> chosen;
        int best = 0;
        for (bool progress = true; progress && chosen.size() < 4;) {
            progress = false;
            PredPtr pick;
            for (auto& [_, clause] : clauses) {
                if (std::find(chosen.begin(), chosen.end(), clause) != chosen.end())
                    continue;
                auto trial = chosen;
                trial.push_back(clause);
                if (int got = chosen.empty() ? alone[clause] : reach(trial); got > best) {
                    best     = got;
                    pick     = clause;
                    progress = true;
                }
            }
            if (pick) {
                chosen.push_back(pick);
                emit(nullptr, grow(chosen));
            }
        }
        for (size_t i = 0; i < chosen.size() && chosen.size() > 1;) {
            auto trial = chosen;
            trial.erase(trial.begin() + static_cast<std::ptrdiff_t>(i));
            if (reach(trial) == best) {
                chosen = std::move(trial);
                emit(nullptr, grow(chosen));
            } else {
                ++i;
            }
        }
    }
}

void proposeMotion(const Island& node, const Scenes& targets, const Scenes& inputs, const SynthCapabilities& caps, const Emit& emit)
{
    using Vector = std::pair<int, int>;
    std::map<Vector, std::vector<CellSample>> groups;
    std::vector<CellSample> all, moving;
    std::vector<int64_t> dxs, dys;
    std::vector<std::pair<CellSample, std::set<Vector>>> candidates;
    std::map<Vector, int> votes;
    for (size_t i = 0; i < targets.size(); ++i) {
        auto& a = node.scenes[i];
        auto& b = targets[i];
        for (auto id : a.inScene(a.activeScene(), "Object")) {
            CellSample sample { &a, id, i };
            all.push_back(sample);
            if (node.delta[i].unmatchedTargets.empty())
                continue;
            std::set<Vector> matches;
            for (auto dest : node.delta[i].unmatchedTargets) {
                if (a.get(id, "color") != b.get(dest, "color") || a.get(id, "shapeHash") != b.get(dest, "shapeHash"))
                    continue;
                int dx = static_cast<int>(b.get(dest, "left").asInt() - a.get(id, "left").asInt());
                int dy = static_cast<int>(b.get(dest, "top").asInt() - a.get(id, "top").asInt());
                if (dx || dy)
                    matches.emplace(dx, dy);
            }
            for (auto v : matches)
                ++votes[v];
            if (!matches.empty())
                candidates.emplace_back(sample, std::move(matches));
        }
    }
    std::vector<std::set<Vector>> directions(targets.size());
    for (auto& [sample, matches] : candidates) {
        auto best = *matches.begin();
        bool tie  = false;
        for (auto v : matches)
            if (votes[v] > votes[best]) {
                best = v;
                tie  = false;
            } else if (v != best && votes[v] == votes[best]) {
                tie = true;
            }
        if (tie)
            continue;
        auto [dx, dy] = best;
        int len       = std::gcd(std::abs(dx), std::abs(dy));
        Vector dir { dx / len, dy / len };
        groups[dir].push_back(sample);
        if (len > 1)
            groups[{ dx, dy }].push_back(sample);
        directions[sample.demo].insert(dir);
        moving.push_back(sample);
    }
    bool unique = true;
    for (auto& d : directions) {
        if (d.size() != 1) {
            unique = false;
            break;
        }
        dxs.push_back(d.begin()->first);
        dys.push_back(d.begin()->second);
    }
    auto send = [&](const std::vector<CellSample>& pos, ExprPtr dx, ExprPtr dy, bool repeat, EdgePolicy edge, bool trail, OpPtr bind) {
        std::vector<CellSample> neg;
        for (auto s : all)
            if (std::none_of(pos.begin(), pos.end(), [&](auto p) { return p.id == s.id && p.arena == s.arena; }))
                neg.push_back(s);
        auto o    = E::var("o");
        auto step = O::stepObject(o, dx, dy, edge, trail ? E::get(o, "color") : nullptr);
        OpPtr init;
        if (repeat && edge == EdgePolicy::Bounce) {
            init = O::seq({ O::set(o, "dx", dx), O::set(o, "dy", dy) });
            dx   = E::get(o, "dx");
            dy   = E::get(o, "dy");
            step = O::stepObject(o, dx, dy, edge);
        }
        auto act = repeat ? O::repeat(step, P::canStep(o, dx, dy, edge), 0) : step;
        if (init)
            act = combineSteps({ init, act });
        for (auto sel : synthesizeBongardSelectors("Object", "o", pos, neg, 2))
            emit(bind, O::forEach("o", { "Object", sel }, act, { OrderKind::Sequential, "" }));
    };
    for (auto& [dir, pos] : groups) {
        auto [x, y] = dir;
        if (pos.size() < std::min<size_t>(2, targets.size()))
            continue;
        send(pos, E::litInt(x), E::litInt(y), false, EdgePolicy::Stop, false, nullptr);
        if (pos.size() < all.size())
            send(all, E::litInt(x), E::litInt(y), false, EdgePolicy::Stop, false, nullptr);
        if (std::max(std::abs(x), std::abs(y)) == 1) {
            send(pos, E::litInt(x), E::litInt(y), true, EdgePolicy::Stop, false, nullptr);
            for (auto edge : { EdgePolicy::Wrap, EdgePolicy::Bounce }) {
                send(pos, E::litInt(-x), E::litInt(-y), false, edge, false, nullptr);
                send(pos, E::litInt(-x), E::litInt(-y), true, edge, false, nullptr);
            }
        }
    }
    if (unique && node.frame && !node.prefix && caps.allowDemandBindings) {
        auto resolve = [&](const std::vector<int64_t>& vs) -> ExprPtr {
            if (std::all_of(vs.begin(), vs.end(), [&](auto v) { return v == vs.front(); }))
                return E::litInt(vs.front());
            auto found = abduceInputScalarExprs(inputs, node.boxes, vs, QueryScope::ActiveScene, 1);
            return found.empty() ? nullptr : found.front();
        };
        auto x = resolve(dxs), y = resolve(dys);
        if (x && y && (x->kind != ExprKind::LitInt || y->kind != ExprKind::LitInt))
            send(moving, E::get(E::env(), "reg0"), E::get(E::env(), "reg1"), true, EdgePolicy::Stop, false,
                 combineSteps({ O::set(E::env(), "reg0", x), O::set(E::env(), "reg1", y) }));
    }
    if (std::all_of(node.delta.begin(), node.delta.end(), [](const auto& d) { return d.unmatchedTargets.empty(); }) || all.empty() || all.size() > 24 * targets.size())
        return;
    bool trail = std::all_of(node.delta.begin(), node.delta.end(), [](const auto& d) { return d.backgroundOnly; });
    for (auto [dx, dy] : { Vector { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }) {
        if (!trail && !groups.empty() && !groups.contains({ dx, dy }))
            continue;
        send(all, E::litInt(dx), E::litInt(dy), true, EdgePolicy::Stop, trail, nullptr);
        send(all, E::litInt(dx), E::litInt(dy), false, EdgePolicy::Stop, trail, nullptr);
    }
}

void proposeStamp(const Island& node, const Scenes& inputs, const SynthCapabilities& caps, const Emit& emit)
{
    bool hasBoundObjectSet = node.prefix && node.scenes.front().get(node.scenes.front().env(), "reg0").kind == ValKind::Set;
    if (node.prefix && !hasBoundObjectSet)
        return;
    if (!node.prefix && !caps.allowDemandBindings)
        return;

    std::vector<CellSample> pos, neg;
    bool allSingle = true;
    std::set<int> common;
    for (size_t i = 0; i < inputs.size(); ++i) {
        auto& a  = inputs[i];
        auto& b  = node.scenes[i];
        auto box = node.boxes[i];
        if (box.l < 0)
            return;
        std::vector<CellId> candidates;
        auto objects = a.inScene(a.activeScene(), "Object");
        for (auto id : objects) {
            bool outside = a.get(id, "right").asInt() < box.l || a.get(id, "left").asInt() > box.r || a.get(id, "bottom").asInt() < box.t || a.get(id, "top").asInt() > box.b;
            if (outside && a.get(id, "colors").asInt() >= 2) {
                candidates.push_back(id);
                pos.push_back({ &a, id, i });
            } else {
                neg.push_back({ &a, id, i });
            }
        }
        if (candidates.empty())
            return;
        if (candidates.size() != 1) {
            allSingle = false;
            continue;
        }
        std::set<int> colors, present;
        for (auto px : b.get(b.activeScene(), "pixels").items)
            present.insert(static_cast<int>(b.get(px, "color").asInt()));
        for (auto px : a.get(candidates[0], "pixels").items) {
            int c = static_cast<int>(a.get(px, "color").asInt());
            if (present.contains(c) && (!i || common.contains(c)))
                colors.insert(c);
        }
        common = colors;
    }

    OpPtr setBind = hasBoundObjectSet ? nullptr : O::set(E::env(), "reg0", E::get(E::unique("Grid", nullptr), "objects"));
    auto selsT    = synthesizeBongardSelectors("Object", "t", pos, neg, 3);
    for (auto sel : selsT) {
        auto templates = QueryNode { "Object", sel, QueryScope::EnvSlot, "reg0" };
        auto stamp     = O::stampAtAnchor(E::var("t"), E::litInt(-1));
        emit(setBind, O::forEach("t", templates, stamp, { OrderKind::SequentialDesc, "area" }));
        emit(setBind, O::forEach("t", templates, stamp, { OrderKind::Sequential, "" }));
    }

    if (allSingle) {
        common.insert(-1);
        if (hasBoundObjectSet) {
            for (auto sel : selsT) {
                auto templates = QueryNode { "Object", sel, QueryScope::EnvSlot, "reg0" };
                for (int c : common)
                    emit(nullptr, O::forEach("t", templates, O::stampAtAnchor(E::var("t"), E::litInt(c)), { OrderKind::Sequential, "" }));
            }
        } else if (caps.allowDemandBindings) {
            for (auto sel : synthesizeBongardSelectors("Object", "_", pos, neg, 3)) {
                auto bind = O::set(E::env(), "reg0", E::unique("Object", sel));
                for (int c : common)
                    emit(bind, O::stampAtAnchor(E::get(E::env(), "reg0"), E::litInt(c)));
            }
        }
    }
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

ParsedCache buildParsedCache(const GridPairs& train, SynthTelemetry& tel)
{
    ParsedCache cache;
    cache.bg = consensus(train);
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

std::vector<SynthCandidate> synthesizeCore(const GridPairs& train, const SynthCapabilities& caps, SynthTelemetry& tel, const ParsedCache* cache = nullptr, const std::vector<size_t>* indices = nullptr)
{
    std::vector<SynthCandidate> found;
    if (caps.rounds <= 0 || !validGridPairs(train))
        return found;
    int bg = (cache && cache->bg == consensus(train)) ? cache->bg : consensus(train);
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
    auto accept = [&](ParseMode mode, Island node, const Island* parent) {
        auto& parse = parses.at(mode);
        double err = 0, prior = 0;
        for (size_t i = 0; i < train.size(); ++i) {
            GraphDelta d;
            if (node.pending) {
                CellArena projected = node.scenes[i];
                if (!run(projected, { node.pending, mode, bg }, tel))
                    return;
                d = diffScenes(projected, parse.targets[i]);
            } else {
                d = diffScenes(node.scenes[i], parse.targets[i]);
            }
            if (d.dimErr)
                return;
            err += d.error;
            if (parent)
                prior += parent->delta[i].error;
            node.delta.push_back(std::move(d));
        }
        double mean = err / static_cast<double>(train.size());
        if (!parent && !node.pending && (tel.startError < 0 || mean < tel.startError))
            tel.startError = mean;
        if (tel.bestError < 0 || mean < tel.bestError)
            tel.bestError = mean;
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
        if (!caps.eraseInputOnCrop && !cropFits)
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
                for (auto& a : child.scenes)
                    if (!run(a, bind ? program : OpProgram { step, mode, bg }, tel)) {
                        tel.branchUs += elapsedUs(tb);
                        return;
                    }
                tel.branchUs += elapsedUs(tb);
                accept(mode, std::move(child), &node);
            };
            int64_t subBefore = tel.branchUs + tel.hashUs + tel.replayUs;
            auto ts           = std::chrono::steady_clock::now();
            proposePaint(node, inputs, train, caps, emit, tel);
            proposePixels(node, emit);
            if (!node.pending)
                proposeGrowth(node, bg, mode, emit);
            if (node.pending) {
                tel.selectUs += std::max<int64_t>(0, elapsedUs(ts) - (tel.branchUs + tel.hashUs + tel.replayUs - subBefore));
                continue;
            }
            if (caps.allowTemplateBindings && node.frame && (mode == ParseMode::Multi8 || mode == ParseMode::Figs8))
                proposeStamp(node, inputs, caps, emit);
            if (!node.prefix || node.tail) {
                proposeMotion(node, targets, inputs, caps, emit);
                bool allBgOnly = std::all_of(node.delta.begin(), node.delta.end(), [](const auto& d) { return d.backgroundOnly; });
                if (mode == ParseMode::Parts4 && allBgOnly) {
                    proposeBridges(node, train, emit);
                    std::set<int> walls;
                    bool firstActive = true;
                    for (size_t i = 0; i < node.scenes.size(); ++i) {
                        if (node.delta[i].pxErr == 0)
                            continue;
                        std::set<int> demoWalls;
                        auto grid = node.scenes[i].extractGrid();
                        if (!grid)
                            continue;
                        for (auto& row : *grid)
                            for (int c : row)
                                if (c != bg)
                                    demoWalls.insert(c);
                        if (firstActive) {
                            walls       = std::move(demoWalls);
                            firstActive = false;
                        } else {
                            std::set<int> inter;
                            for (int c : walls)
                                if (demoWalls.contains(c))
                                    inter.insert(c);
                            walls = std::move(inter);
                        }
                    }
                    for (int wall : walls)
                        for (bool enclosed : { true, false })
                            emit(nullptr, O::fillRegionFromSeed(colorIs(wall), enclosed));
                }
            }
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

std::vector<SynthCandidate> synthesizePrograms(const GridPairs& train, const SynthConfig& cfg, SynthTelemetry* telemetry)
{
    SynthTelemetry local;
    auto& tel = telemetry ? *telemetry : local;
    tel       = { };
    tel.arm   = cfg.arm;
    if (!validGridPairs(train))
        return { };
    ParsedCache cache = buildParsedCache(train, tel);
    auto caps         = capabilitiesFor(cfg);
    std::vector<size_t> allIdx(train.size());
    std::iota(allIdx.begin(), allIdx.end(), 0);
    auto raw = synthesizeCore(train, caps, tel, &cache, &allIdx);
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
            auto programs = synthesizeCore(rest, caps, fold, &cache, &foldIdx);
            tel.foldStates += fold.statesExpanded;
            tel.foldCandidates += fold.candidatesGenerated;
            tel.vmTicks += fold.vmTicks;
            tel.producerAttempts += fold.producerAttempts;
            tel.replayed += fold.replayed;
            tel.pageDetaches += fold.pageDetaches;
            tel.parseUs += fold.parseUs;
            tel.selectUs += fold.selectUs;
            tel.branchUs += fold.branchUs;
            tel.hashUs += fold.hashUs;
            tel.replayUs += fold.replayUs;
            tel.peakArenaCells = std::max(tel.peakArenaCells, fold.peakArenaCells);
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
} // namespace infocell::cells::graph
