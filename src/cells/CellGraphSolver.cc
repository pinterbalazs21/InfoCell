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

struct CellSample
{
    const CellArena* arena = nullptr;
    CellId id              = kNullCell;
};

std::vector<PredPtr> candidateAtomicPreds(std::string_view typeName, const std::string& varName, const std::vector<CellSample>& pos)
{
    std::vector<PredPtr> atoms;
    if (pos.empty()) return atoms;
    ExprPtr v = ExprNode::var(varName);

    std::vector<std::string_view> boolSlots;
    std::vector<std::string_view> intSlots;
    std::vector<std::string_view> hasSlots;

    if (typeName == "Panel") {
        boolSlots = { "isLargest", "isSmallest", "hasMostFg", "hasLeastFg", "hasUniqueFgCount", "hasUniqueColorSet" };
        intSlots  = { "distinctColors", "uniqueColor", "width", "height", "fgArea" };
        hasSlots  = { "uniqueColor" };
    } else if (typeName == "Object") {
        boolSlots = { "isSmallest", "isLargest", "isHollowFrame", "isSquare", "isRect", "isLine", "touchesBorder", "isRarestColor", "isMostCommonColor", "hasTwin", "hasLargerSameColor" };
        intSlots  = { "color", "colors", "holeCount", "area", "width", "height" };
        hasSlots  = { "twinColor", "holes", "inside", "inBbox", "panel" };
    } else if (typeName == "Hole") {
        boolSlots = { "isSmallest", "isLargest", "isSquare" };
        intSlots  = { "area", "width", "height", "islandCount" };
        hasSlots  = { "islands" };
    } else if (typeName == "Pair") {
        intSlots = { "from", "to", "dx", "dy" };
    }

    for (std::string_view bs : boolSlots) {
        bool allTrue  = true;
        bool allFalse = true;
        for (const auto& s : pos) {
            Val val = s.arena->get(s.id, bs);
            if (val.kind != ValKind::Bool) {
                allTrue = allFalse = false;
                break;
            }
            if (val.asBool()) allFalse = false;
            else allTrue = false;
        }
        if (allTrue) atoms.push_back(PredNode::compare(CmpOp::Eq, ExprNode::get(v, std::string(bs)), ExprNode::litBool(true)));
        if (allFalse) atoms.push_back(PredNode::compare(CmpOp::Eq, ExprNode::get(v, std::string(bs)), ExprNode::litBool(false)));
    }

    for (std::string_view hs : hasSlots) {
        bool allHas  = true;
        bool noneHas = true;
        for (const auto& s : pos) {
            Val val   = s.arena->get(s.id, hs);
            bool hasV = (val.kind == ValKind::Set) ? !val.items.empty() : !val.isEmpty();
            if (hasV) noneHas = false;
            else allHas = false;
        }
        if (allHas) atoms.push_back(PredNode::has(v, std::string(hs)));
        if (noneHas) atoms.push_back(PredNode::not_(PredNode::has(v, std::string(hs))));
    }

    for (std::string_view is : intSlots) {
        bool valid = true;
        int64_t mn = INT64_MAX, mx = INT64_MIN;
        std::set<int64_t> vals;
        for (const auto& s : pos) {
            Val val = s.arena->get(s.id, is);
            if (val.kind != ValKind::Int) {
                valid = false;
                break;
            }
            int64_t iv = val.asInt();
            vals.insert(iv);
            mn = std::min(mn, iv);
            mx = std::max(mx, iv);
        }
        if (!valid) continue;
        if (vals.size() == 1 && std::abs(*vals.begin()) <= 16) {
            atoms.push_back(PredNode::compare(CmpOp::Eq, ExprNode::get(v, std::string(is)), ExprNode::litInt(*vals.begin())));
        }
        if (is != "color" && is != "uniqueColor" && is != "from" && is != "to") {
            if (mn >= 1 && mn <= 9) atoms.push_back(PredNode::compare(CmpOp::Ge, ExprNode::get(v, std::string(is)), ExprNode::litInt(mn)));
            if (mx >= 0 && mx <= 9) atoms.push_back(PredNode::compare(CmpOp::Le, ExprNode::get(v, std::string(is)), ExprNode::litInt(mx)));
        }
    }

    if (typeName == "Object") {
        std::set<int64_t> posColors;
        for (const auto& s : pos) posColors.insert(s.arena->get(s.id, "color").asInt(-1));
        for (int c = 0; c < 10; ++c) {
            if (!posColors.contains(c)) {
                atoms.push_back(PredNode::compare(CmpOp::Ne, ExprNode::get(v, "color"), ExprNode::litInt(c)));
            }
        }
    }

    return atoms;
}

std::vector<PredPtr> synthesizeBongardSelectors(
    std::string_view typeName,
    const std::string& varName,
    const std::vector<CellSample>& pos,
    const std::vector<CellSample>& neg,
    int limit = 4)
{
    std::vector<PredPtr> out;
    if (pos.empty()) return out;
    if (neg.empty()) {
        out.push_back(nullptr);
        return out;
    }

    auto atoms = candidateAtomicPreds(typeName, varName, pos);
    struct ScoredAtom
    {
        PredPtr pred;
        double cost = 0.0;
        std::vector<char> excluded;
        int exCount = 0;
    };
    std::vector<ScoredAtom> usable;
    for (const auto& a : atoms) {
        bool allPos = true;
        for (const auto& ps : pos) {
            if (!matchesCell(*ps.arena, a, varName, ps.id)) {
                allPos = false;
                break;
            }
        }
        if (!allPos) continue;
        std::vector<char> ex(neg.size(), 0);
        int cnt = 0;
        for (size_t j = 0; j < neg.size(); ++j) {
            if (!matchesCell(*neg[j].arena, a, varName, neg[j].id)) {
                ex[j] = 1;
                ++cnt;
            }
        }
        if (cnt == 0) continue;
        OpProgram dummy { OpNode::if_(a, OpNode::erase(ExprNode::env(), "x")) };
        bool negated = a->kind == PredKind::Not || (a->kind == PredKind::Compare && a->rhs && a->rhs->kind == ExprKind::LitBool && !a->rhs->boolVal);
        usable.push_back({ a, programCost(dummy) + (negated ? 0.1 : 0), std::move(ex), cnt });
    }

    std::stable_sort(usable.begin(), usable.end(), [](const ScoredAtom& x, const ScoredAtom& y) {
        if (std::abs(x.cost - y.cost) > 1e-6) return x.cost < y.cost;
        return x.exCount > y.exCount;
    });

    std::vector<std::pair<double, PredPtr>> cands;
    int totalNeg = static_cast<int>(neg.size());
    for (const auto& u : usable) {
        if (u.exCount == totalNeg) {
            cands.push_back({ u.cost, u.pred });
        }
    }

    if (static_cast<int>(cands.size()) < limit) {
        size_t cap = std::min<size_t>(usable.size(), 24);
        for (size_t i = 0; i < cap; ++i) {
            if (usable[i].exCount == totalNeg) continue;
            for (size_t j = i + 1; j < cap; ++j) {
                if (usable[j].exCount == totalNeg) continue;
                bool coversAll = true;
                for (size_t k = 0; k < neg.size(); ++k) {
                    if (!usable[i].excluded[k] && !usable[j].excluded[k]) {
                        coversAll = false;
                        break;
                    }
                }
                if (coversAll) {
                    cands.push_back({ usable[i].cost + usable[j].cost + 0.3, PredNode::and_(usable[i].pred, usable[j].pred) });
                }
            }
        }
    }

    std::stable_sort(cands.begin(), cands.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::set<std::string> seenText;
    for (auto& [c, p] : cands) {
        OpProgram tmp { OpNode::if_(p, OpNode::erase(ExprNode::env(), "x")) };
        std::string key = formatProgram(tmp);
        if (seenText.insert(key).second) {
            out.push_back(std::move(p));
            if (static_cast<int>(out.size()) >= limit) break;
        }
    }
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
            bestPos.push_back({ &a, winner });
            for (auto id : a.inScene(a.activeScene(), typeName))
                if (id != winner)
                    bestNeg.push_back({ &a, id });
        }
        bool singleDimMatchPerDemo = true;
        for (size_t i = 0; i < train.size(); ++i) {
            if (dimMatching[i].size() != 1) singleDimMatchPerDemo = false;
        }
        if (singleDimMatchPerDemo) {
            std::vector<CellSample> pos, neg;
            for (size_t i = 0; i < train.size(); ++i) {
                pos.push_back({ &inArenas[i], dimMatching[i][0] });
                for (CellId nm : dimNonMatching[i]) neg.push_back({ &inArenas[i], nm });
            }
            for (const auto& sel : synthesizeBongardSelectors(typeName, "_", pos, neg, 3)) {
                tryEmitCrop(sel);
            }
        } else {
            if (bestPos.size() == train.size())
                for (auto sel : synthesizeBongardSelectors(typeName, "_", bestPos, bestNeg, 3))
                    tryEmitCrop(sel);
            for (std::string_view prefBool : { "isLargest", "hasMostFg", "hasLeastFg", "hasUniqueFgCount", "hasUniqueColorSet", "isHollowFrame", "isSmallest" }) {
                tryEmitCrop(PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), std::string(prefBool)), ExprNode::litBool(true)));
            }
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

    binds.push_back(OpNode::set(ExprNode::env(), "reg0", ExprNode::get(ExprNode::unique("Grid", nullptr, QueryScope::ActiveScene), "leastFgColor")));
    binds.push_back(OpNode::set(ExprNode::env(), "reg0", ExprNode::get(ExprNode::unique("Grid", nullptr, QueryScope::ActiveScene), "mostFgColor")));
    binds.push_back(OpNode::set(
        ExprNode::env(),
        "reg0",
        ExprNode::get(ExprNode::unique("Object", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "area"), ExprNode::litInt(1))), "color")));
    binds.push_back(OpNode::set(
        ExprNode::env(),
        "reg0",
        ExprNode::get(ExprNode::unique("Object", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "isSmallest"), ExprNode::litBool(true))), "color")));
    binds.push_back(OpNode::set(
        ExprNode::env(),
        "reg0",
        ExprNode::get(ExprNode::unique("Object", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "isRarestColor"), ExprNode::litBool(true))), "color")));

    if (static_cast<int>(binds.size()) > caps.maxForwardBinds) binds.resize(static_cast<size_t>(caps.maxForwardBinds));
    return binds;
}

std::optional<ExprPtr> abduceInputScalarExpr(
    const std::vector<CellArena>& inArenas,
    const std::vector<CropBox>& cropBoxes,
    const std::vector<int64_t>& obligation,
    QueryScope emitScope)
{
    for (std::string_view gSlot : { "leastFgColor", "mostFgColor", "objectCount", "holeCount" }) {
        bool ok = true;
        for (size_t i = 0; i < inArenas.size(); ++i) {
            CellId g = inArenas[i].activeScene();
            Val v    = inArenas[i].get(g, gSlot);
            if (v.kind != ValKind::Int || v.asInt() != obligation[i]) {
                ok = false;
                break;
            }
        }
        if (ok) {
            return ExprNode::get(ExprNode::unique("Grid", nullptr, emitScope), std::string(gSlot));
        }
    }

    for (std::string_view typeName : { "Object", "Panel", "Pair", "Hole" }) {
        std::vector<std::string_view> valSlots;
        if (typeName == "Object") valSlots = { "color", "area", "width", "height", "holeCount" };
        else if (typeName == "Panel") valSlots = { "uniqueColor", "fgArea", "distinctColors" };
        else if (typeName == "Pair") valSlots = { "to", "from", "dx", "dy" };
        else valSlots = { "area", "islandCount" };

        for (std::string_view vSlot : valSlots) {
            for (int preferOutside : { 1, 0 }) {
                std::vector<CellSample> pos, neg;
                bool possible = true;
                for (size_t i = 0; i < inArenas.size(); ++i) {
                    auto all = inArenas[i].queryScoped(QueryScope::ActiveScene, typeName);
                    std::vector<CellId> matching;
                    std::vector<CellId> nonMatching;
                    for (CellId cid : all) {
                        int cx = static_cast<int>(inArenas[i].get(cid, "left").asInt(-1));
                        int cy = static_cast<int>(inArenas[i].get(cid, "top").asInt(-1));
                        bool outside = (cropBoxes[i].l < 0) || !cropBoxes[i].contains(cx, cy);
                        Val sv       = inArenas[i].get(cid, vSlot);
                        if (sv.kind == ValKind::Int && sv.asInt() == obligation[i] && (!preferOutside || outside)) {
                            matching.push_back(cid);
                        } else {
                            nonMatching.push_back(cid);
                        }
                    }
                    if (matching.size() != 1) {
                        possible = false;
                        break;
                    }
                    pos.push_back({ &inArenas[i], matching[0] });
                    for (CellId nm : nonMatching) neg.push_back({ &inArenas[i], nm });
                }
                if (!possible) continue;
                auto sels = synthesizeBongardSelectors(typeName, "_", pos, neg, 2);
                for (const auto& sel : sels) {
                    bool exactUnique = true;
                    for (size_t i = 0; i < inArenas.size(); ++i) {
                        int hits = 0;
                        for (CellId cid : inArenas[i].queryScoped(QueryScope::ActiveScene, typeName)) {
                            if (matchesCell(inArenas[i], sel, "_", cid))
                                ++hits;
                        }
                        if (hits != 1) {
                            exactUnique = false;
                            break;
                        }
                    }
                    if (exactUnique) {
                        return ExprNode::get(ExprNode::unique(std::string(typeName), sel, emitScope), std::string(vSlot));
                    }
                }
            }
        }
    }
    return std::nullopt;
}

std::optional<OpPtr> abducePreCropMapBuilder(
    const std::vector<CellArena>& inArenas,
    const std::vector<CropBox>& cropBoxes,
    const std::vector<std::map<int64_t, int64_t>>& reqMaps,
    std::string_view consumerKeySlot, SynthTelemetry& tel)
{
    auto verifyBuilder = [&](const OpPtr& builderOp) -> bool {
        ++tel.producerAttempts;
        OpProgram p { builderOp };
        for (size_t i = 0; i < inArenas.size(); ++i) {
            if (reqMaps[i].empty())
                continue;
            CellArena test = inArenas[i];
            ExecutionTrace trace;
            bool ok = executeProgram(test, p, 4000, &trace);
            tel.vmTicks += trace.ticks;
            if (!ok)
                return false;
            CellId mapId = test.get(test.env(), "map0").asRef();
            if (!test.alive(mapId))
                return false;
            for (const auto& [rk, rv] : reqMaps[i]) {
                Val got = test.mapGet(mapId, rk);
                if (got.kind != ValKind::Int || got.asInt() != rv)
                    return false;
            }
        }
        return true;
    };

    if (consumerKeySlot == "color") {
        OpPtr domFwd = OpNode::forEach(
            "d",
            QueryNode { "Pair", nullptr, QueryScope::ActiveScene, "" },
            OpNode::mapSet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::get(ExprNode::var("d"), "from"), ExprNode::get(ExprNode::var("d"), "to")));
        if (verifyBuilder(domFwd)) return domFwd;

        OpPtr domRev = OpNode::forEach(
            "d",
            QueryNode { "Pair", nullptr, QueryScope::ActiveScene, "" },
            OpNode::mapSet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::get(ExprNode::var("d"), "to"), ExprNode::get(ExprNode::var("d"), "from")));
        if (verifyBuilder(domRev)) return domRev;
    }

    std::vector<CellSample> outsidePos, insideNeg;
    bool hasOutsideSplit = true;
    for (size_t i = 0; i < inArenas.size(); ++i) {
        if (cropBoxes[i].l < 0) {
            hasOutsideSplit = false;
            break;
        }
        bool anyOut = false;
        for (CellId cid : inArenas[i].queryScoped(QueryScope::ActiveScene, "Object")) {
            int ox = static_cast<int>(inArenas[i].get(cid, "left").asInt());
            int oy = static_cast<int>(inArenas[i].get(cid, "top").asInt());
            if (!cropBoxes[i].contains(ox, oy)) {
                Val kv = inArenas[i].get(cid, consumerKeySlot);
                Val cv = inArenas[i].get(cid, "color");
                auto it = reqMaps[i].find(kv.asInt(INT64_MIN));
                if (kv.kind == ValKind::Int && cv.kind == ValKind::Int && it != reqMaps[i].end() && it->second == cv.asInt()) {
                    outsidePos.push_back({ &inArenas[i], cid });
                    anyOut = true;
                } else {
                    insideNeg.push_back({ &inArenas[i], cid });
                }
            } else {
                insideNeg.push_back({ &inArenas[i], cid });
            }
        }
        if (!anyOut) hasOutsideSplit = false;
    }

    std::vector<PredPtr> preFilters { nullptr };
    if (hasOutsideSplit && !outsidePos.empty()) {
        for (auto& s : synthesizeBongardSelectors("Object", "s", outsidePos, insideNeg, 3)) {
            if (s) preFilters.push_back(std::move(s));
        }
    }

    for (const auto& pf : preFilters) {
        OpPtr objMap = OpNode::forEach(
            "s",
            QueryNode { "Object", pf, QueryScope::ActiveScene, "" },
            OpNode::mapSet(
                ExprNode::get(ExprNode::env(), "map0"),
                ExprNode::get(ExprNode::var("s"), std::string(consumerKeySlot)),
                ExprNode::get(ExprNode::var("s"), "color")));
        if (verifyBuilder(objMap)) return objMap;
    }

    return std::nullopt;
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

struct MapSource
{
    std::string type, key, value, consumer;
    PredPtr filter;
    OpPtr bind() const
    {
        auto src = E::var("_");
        return O::forEach("_", { type, filter }, O::mapSet(E::get(E::env(), "map0"), E::get(src, key), E::get(src, value)));
    }
};

std::vector<MapSource> mapSources(const Scenes& inputs, const std::vector<CropBox>& boxes)
{
    std::vector<MapSource> result;
    if (std::all_of(inputs.begin(), inputs.end(), [](const CellArena& a) { return !a.inScene(a.activeScene(), "Pair").empty(); })) {
        result.push_back({ "Pair", "from", "to", "color", nullptr });
        result.push_back({ "Pair", "to", "from", "color", nullptr });
    }
    std::vector<CellSample> pos, neg;
    for (size_t i = 0; i < inputs.size(); ++i) {
        auto& a = inputs[i];
        if (boxes[i].l < 0)
            return result;
        for (auto id : a.inScene(a.activeScene(), "Object")) {
            bool outside = a.get(id, "right").asInt() < boxes[i].l || a.get(id, "left").asInt() > boxes[i].r || a.get(id, "bottom").asInt() < boxes[i].t || a.get(id, "top").asInt() > boxes[i].b;
            (outside ? pos : neg).push_back({ &a, id });
        }
    }
    auto filters = synthesizeBongardSelectors("Object", "_", pos, neg, 2);
    filters.push_back(nullptr);
    for (auto f : filters)
        for (std::string key : { "holeCount", "area", "width", "height", "d8ShapeHash" })
            result.push_back({ "Object", key, "color", key, f });
    return result;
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
                bool changed = false;
                for (auto px : a.get(id, "pixels").items) {
                    int c = train[i].second[a.get(px, "y").asInt()][a.get(px, "x").asInt()];
                    if (value >= 0 && c != value) {
                        value = -1;
                        break;
                    }
                    value = c;
                    changed |= c != a.get(px, "color").asInt();
                }
                cells.push_back({ &a, id });
                wanted.push_back(changed ? value : -1);
                if (changed && value >= 0)
                    colors.insert(value);
            }
        }
        if (colors.empty())
            continue;
        std::vector<CellSample> pos, neg;
        std::vector<int64_t> scalar(train.size(), -1);
        bool uniform = true;
        for (size_t k = 0; k < cells.size(); ++k) {
            auto s = cells[k];
            if (wanted[k] < 0) {
                neg.push_back(s);
                continue;
            }
            pos.push_back(s);
            size_t i = s.arena - scenes.data();
            if (scalar[i] >= 0 && scalar[i] != wanted[k])
                uniform = false;
            scalar[i] = wanted[k];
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
        std::map<std::vector<int64_t>, ExprPtr> equations;
        for (std::string path : { "container.color", "twinColor", "area", "width", "height", "holeCount", "islandCount", "left", "top", "right", "bottom", "fgArea" }) {
            auto dot         = path.find('.');
            std::string slot = path.substr(dot + 1);
            auto expr        = E::var("x");
            if (dot != std::string::npos)
                expr = E::get(expr, path.substr(0, dot));
            std::vector<int64_t> values;
            for (auto s : pos) {
                auto src = dot == std::string::npos ? s.id : s.arena->get(s.id, path.substr(0, dot)).asRef();
                auto v   = s.arena->get(src, slot);
                if (v.kind != ValKind::Int)
                    break;
                values.push_back(v.asInt());
            }
            if (values.size() == pos.size())
                equations.try_emplace(values, E::get(expr, slot));
        }
        std::vector<int64_t> goal;
        for (int c : wanted)
            if (c >= 0)
                goal.push_back(c);
        if (auto it = equations.find(goal); it != equations.end())
            for (auto sel : sels)
                emit(nullptr, paint(type, sel, it->second));

        if (!sels.empty() && uniform && colors.size() > 1 && std::find(scalar.begin(), scalar.end(), -1) == scalar.end()) {
            auto send = [&](ExprPtr val, OpPtr bind = nullptr) {
                for (auto sel : sels)
                    emit(bind, paint(type, sel, val));
            };
            if (auto expr = abduceInputScalarExpr(scenes, std::vector<CropBox>(train.size()), scalar, QueryScope::ActiveScene))
                send(*expr);
            if (node.prefix)
                send(E::get(E::env(), "reg0"));
            if (node.frame && !node.prefix && (caps.allowOriginalInputScope || caps.allowDemandBindings)) {
                bool direct = caps.allowOriginalInputScope;
                ++tel.producerAttempts;
                if (auto expr = abduceInputScalarExpr(inputs, node.boxes, scalar, direct ? QueryScope::OriginalInput : QueryScope::ActiveScene)) {
                    if (direct)
                        send(*expr);
                    else
                        send(E::get(E::env(), "reg0"), O::set(E::env(), "reg0", *expr));
                }
            }
        }
        if (type != "Object" || colors.size() < 2)
            continue;
        for (std::string key : { "color", "holeCount", "area", "width", "height", "d8ShapeHash" }) {
            std::vector<std::map<int64_t, int64_t>> required(train.size());
            bool valid = true;
            for (size_t k = 0; k < cells.size(); ++k) {
                if (wanted[k] < 0)
                    continue;
                auto s = cells[k];
                auto v = s.arena->get(s.id, key);
                if (v.kind != ValKind::Int) {
                    valid = false;
                    break;
                }
                auto [it, fresh] = required[s.arena - scenes.data()].emplace(v.asInt(), wanted[k]);
                if (!fresh && it->second != wanted[k]) {
                    valid = false;
                    break;
                }
            }
            if (!valid)
                continue;
            auto map = E::get(E::env(), "map0"), k = E::get(E::var("x"), key);
            auto apply = paint(type, P::mapHas(map, k), E::mapGet(map, k));
            if (node.prefix) {
                if (scenes.front().has(scenes.front().env(), "map0")) {
                    if (caps.matchedMaps && node.prefix->kind == OpKind::For) {
                        auto& source = node.prefix->body->e2->name;
                        if ((source == "from" || source == "to" ? "color" : source) != key)
                            continue;
                    }
                    emit(nullptr, apply);
                }
                continue;
            }
            if (key == "color" && !scenes.front().inScene(scenes.front().activeScene(), "Pair").empty()) {
                if (auto b = abducePreCropMapBuilder(scenes, std::vector<CropBox>(train.size()), required, key, tel))
                    emit(nullptr, combineSteps({ *b, apply }));
            }
            if (!node.frame)
                continue;
            if (caps.matchedMaps) {
                for (auto& src : mapSources(inputs, node.boxes)) {
                    if (src.consumer != key)
                        continue;
                    if (caps.allowOriginalInputScope) {
                        auto match = P::compare(CmpOp::Eq, E::get(E::var("_"), src.key), k);
                        if (src.filter)
                            match = P::and_(src.filter, match);
                        auto direct = E::uniqueValue({ src.type, match, QueryScope::OriginalInput }, src.value);
                        for (auto sel : sels)
                            emit(nullptr, paint(type, sel, direct));
                    } else if (caps.allowDemandBindings) {
                        ++tel.producerAttempts;
                        emit(src.bind(), apply);
                    }
                }
                continue;
            }
            if (caps.allowOriginalInputScope && key == "color") {
                auto pair = E::unique("Pair", P::compare(CmpOp::Eq, E::get(E::var("_"), "from"), k), QueryScope::OriginalInput);
                for (auto sel : sels)
                    emit(nullptr, paint(type, sel, E::get(pair, "to")));
            }
            if (caps.allowDemandBindings) {
                if (auto b = abducePreCropMapBuilder(inputs, node.boxes, required, key, tel))
                    emit(*b, apply);
            }
        }
    }
}

void proposeBridges(const Island& node, const GridPairs& train, const Emit& emit)
{
    if (!std::all_of(node.delta.begin(), node.delta.end(), [](auto& d) { return d.backgroundOnly; }))
        return;
    for (std::string slot : { "bridgeColor", "rowBridge", "columnBridge", "diagonalBridge", "antiDiagonalBridge" }) {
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

void proposeMotion(const Island& node, const Scenes& targets, const Scenes& inputs, const SynthCapabilities& caps, const Emit& emit)
{
    using Vector = std::pair<int, int>;
    std::map<Vector, std::vector<CellSample>> groups;
    std::vector<CellSample> all, moving;
    std::vector<int64_t> dxs, dys;
    bool unique = true;
    for (size_t i = 0; i < targets.size(); ++i) {
        auto& a = node.scenes[i];
        auto& b = targets[i];
        std::set<Vector> directions;
        for (auto id : a.inScene(a.activeScene(), "Object")) {
            CellSample sample { &a, id };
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
            if (matches.size() != 1)
                continue;
            auto [dx, dy] = *matches.begin();
            int len       = std::gcd(std::abs(dx), std::abs(dy));
            Vector dir { dx / len, dy / len };
            groups[dir].push_back(sample);
            if (len > 1)
                groups[{ dx, dy }].push_back(sample);
            directions.insert(dir);
            moving.push_back(sample);
        }
        if (directions.size() != 1)
            unique = false;
        else {
            dxs.push_back(directions.begin()->first);
            dys.push_back(directions.begin()->second);
        }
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
            return abduceInputScalarExpr(inputs, node.boxes, vs, QueryScope::ActiveScene).value_or(nullptr);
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
                pos.push_back({ &a, id });
            } else {
                neg.push_back({ &a, id });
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
            auto d = diffScenes(node.scenes[i], parse.targets[i]);
            if (d.dimErr)
                return;
            err += d.error;
            if (parent)
                prior += parent->delta[i].error;
            node.delta.push_back(std::move(d));
        }
        if (parent && err >= prior)
            return;
        auto root = combineSteps({ node.prefix, node.frame, node.tail });
        OpProgram p { root, mode, bg };
        node.score = programCost(p) + 10 * err;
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
                    necessary = !run(b, { combineSteps({ node.frame, node.tail }), mode, bg }, tel) || b.extractGrid() != train[i].second;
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
                    prefixes.push_back(src.bind());
            }
            for (auto pre : prefixes) {
                if (fh.cropOp) {
                    ++tel.candidatesGenerated;
                    if (pre)
                        ++tel.producerAttempts;
                }
                Island node { inputs, pre, fh.cropOp, nullptr, fh.cropBoxes };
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
        for (size_t j = 0; j < next.size(); ++j) {
            auto& island = next[j].island;
            if (island.prefix && memory.insert(identity({ island.prefix, next[j].mode })).second)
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
                if (bind && node.prefix)
                    return;
                auto prefix  = bind ? bind : node.prefix;
                auto tail    = combineSteps({ node.tail, step });
                auto program = OpProgram { combineSteps({ prefix, node.frame, tail }), mode, bg };
                if (!seen.insert(identity(program)).second)
                    return;
                ++tel.candidatesGenerated;
                auto tb = std::chrono::steady_clock::now();
                Island child { bind ? inputs : node.scenes, prefix, node.frame, tail, node.boxes };
                child.round = node.round + 1;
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
    if (cfg.verifyLopo && train.size() >= 2 && !raw.empty()) {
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
            for (auto& key : hits)
                ++recovered[key];
        }
        if (tel.lopoPass2 != static_cast<int>(train.size()))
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
