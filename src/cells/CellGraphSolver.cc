#include "CellGraphSolver.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <set>
#include <tuple>

namespace infocell::cells::graph {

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

namespace {

int gridH(const GridData& g) { return static_cast<int>(g.size()); }
int gridW(const GridData& g) { return g.empty() ? 0 : static_cast<int>(g[0].size()); }

void collectReadBindingsExpr(const ExprPtr& e, std::set<std::string>& readSlots);

void collectReadBindingsPred(const PredPtr& p, std::set<std::string>& readSlots)
{
    if (!p) return;
    collectReadBindingsExpr(p->lhs, readSlots);
    collectReadBindingsExpr(p->rhs, readSlots);
    collectReadBindingsExpr(p->extra, readSlots);
    collectReadBindingsPred(p->p1, readSlots);
    collectReadBindingsPred(p->p2, readSlots);
}

void collectReadBindingsExpr(const ExprPtr& e, std::set<std::string>& readSlots)
{
    if (!e) return;
    if (e->kind == ExprKind::GetSlot && e->lhs && e->lhs->kind == ExprKind::EnvRef) {
        if (e->name != "scene" && e->name != "input") readSlots.insert(e->name);
        return;
    }
    if (e->kind == ExprKind::Unique) {
        if (e->query.scope == QueryScope::EnvSlot && !e->query.scopeSlot.empty()) {
            readSlots.insert(e->query.scopeSlot);
        }
        collectReadBindingsPred(e->query.where, readSlots);
    }
    collectReadBindingsExpr(e->lhs, readSlots);
    collectReadBindingsExpr(e->rhs, readSlots);
}

void collectReadBindingsOp(const OpPtr& op, std::set<std::string>& readSlots)
{
    if (!op) return;
    switch (op->kind) {
    case OpKind::Seq:
        for (const auto& s : op->steps) collectReadBindingsOp(s, readSlots);
        break;
    case OpKind::SetSlot:
        if (!(op->e1 && op->e1->kind == ExprKind::EnvRef)) collectReadBindingsExpr(op->e1, readSlots);
        collectReadBindingsExpr(op->e2, readSlots);
        break;
    case OpKind::EraseSlot:
        if (!(op->e1 && op->e1->kind == ExprKind::EnvRef)) collectReadBindingsExpr(op->e1, readSlots);
        break;
    case OpKind::MapSet:
        collectReadBindingsExpr(op->e2, readSlots);
        collectReadBindingsExpr(op->e3, readSlots);
        break;
    case OpKind::If:
        collectReadBindingsPred(op->cond, readSlots);
        collectReadBindingsOp(op->body, readSlots);
        collectReadBindingsOp(op->alt, readSlots);
        break;
    case OpKind::For:
        if (op->query.scope == QueryScope::EnvSlot && !op->query.scopeSlot.empty()) {
            readSlots.insert(op->query.scopeSlot);
        }
        collectReadBindingsPred(op->query.where, readSlots);
        collectReadBindingsOp(op->body, readSlots);
        break;
    case OpKind::Repeat:
        collectReadBindingsPred(op->cond, readSlots);
        collectReadBindingsOp(op->body, readSlots);
        break;
    case OpKind::CropToCell:
        collectReadBindingsExpr(op->e1, readSlots);
        break;
    case OpKind::StepObject:
        collectReadBindingsExpr(op->e1, readSlots);
        collectReadBindingsExpr(op->e2, readSlots);
        collectReadBindingsExpr(op->e3, readSlots);
        collectReadBindingsExpr(op->e4, readSlots);
        break;
    case OpKind::StringAppend:
        collectReadBindingsExpr(op->e1, readSlots);
        break;
    case OpKind::StringReplace:
        break;
    }
}

int countConsumedBindings(const OpProgram& prog)
{
    std::set<std::string> slots;
    collectReadBindingsOp(prog.root, slots);
    return static_cast<int>(slots.size());
}

struct CellSample
{
    const CellArena* arena = nullptr;
    CellId id              = kNullCell;
};

bool evalPredOnCell(const PredPtr& pred, const std::string& varName, const CellArena& arena, CellId cid)
{
    if (!pred) return true;
    CellArena copy = arena;
    OpProgram probe {
        OpNode::if_(
            pred,
            OpNode::set(ExprNode::env(), "__hit", ExprNode::litBool(true)))
    };
    std::function<PredPtr(const PredPtr&)> bindVarP;
    std::function<ExprPtr(const ExprPtr&)> bindVarE = [&](const ExprPtr& e) -> ExprPtr {
        if (!e) return nullptr;
        if (e->kind == ExprKind::VarRef && e->name == varName) return ExprNode::cellConst(cid);
        auto cl = std::make_shared<ExprNode>(*e);
        cl->lhs = bindVarE(e->lhs);
        cl->rhs = bindVarE(e->rhs);
        if (e->kind == ExprKind::Unique) cl->query.where = bindVarP(e->query.where);
        return cl;
    };
    bindVarP = [&](const PredPtr& p) -> PredPtr {
        if (!p) return nullptr;
        auto cl   = std::make_shared<PredNode>(*p);
        cl->lhs   = bindVarE(p->lhs);
        cl->rhs   = bindVarE(p->rhs);
        cl->extra = bindVarE(p->extra);
        cl->p1    = bindVarP(p->p1);
        cl->p2    = bindVarP(p->p2);
        return cl;
    };
    OpProgram boundProbe { OpNode::if_(bindVarP(pred), OpNode::set(ExprNode::env(), "__hit", ExprNode::litBool(true))) };
    if (!executeProgram(copy, boundProbe, 256)) return false;
    return copy.get(copy.env(), "__hit").asBool();
}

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
        boolSlots = { "isSmallest", "isLargest", "isHollowFrame", "isSquare", "isRect", "isLine", "touchesBorder", "isRarestColor", "isMostCommonColor", "hasTwin" };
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
            if (!evalPredOnCell(a, varName, *ps.arena, ps.id)) {
                allPos = false;
                break;
            }
        }
        if (!allPos) continue;
        std::vector<char> ex(neg.size(), 0);
        int cnt = 0;
        for (size_t j = 0; j < neg.size(); ++j) {
            if (!evalPredOnCell(a, varName, *neg[j].arena, neg[j].id)) {
                ex[j] = 1;
                ++cnt;
            }
        }
        if (cnt == 0) continue;
        OpProgram dummy { OpNode::if_(a, OpNode::erase(ExprNode::env(), "x")) };
        usable.push_back({ a, programCost(dummy), std::move(ex), cnt });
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
                    if (evalPredOnCell(sel, "_", inArenas[i], cid)) hits.push_back(cid);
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
            for (std::string_view prefBool : { "isLargest", "hasMostFg", "hasLeastFg", "hasUniqueFgCount", "hasUniqueColorSet", "isHollowFrame", "isSmallest" }) {
                tryEmitCrop(PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), std::string(prefBool)), ExprNode::litBool(true)));
            }
        }
    }

    std::stable_sort(frames.begin(), frames.end(), [](const FrameHypothesis& a, const FrameHypothesis& b) { return a.cost < b.cost; });
    if (static_cast<int>(frames.size()) > maxFrames) frames.resize(static_cast<size_t>(maxFrames));
    return frames;
}

std::vector<OpPtr> buildForwardBindingPrefixes(const std::vector<CellArena>& inArenas, int limit)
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

    if (static_cast<int>(binds.size()) > limit) binds.resize(static_cast<size_t>(limit));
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
                            if (evalPredOnCell(sel, "_", inArenas[i], cid)) ++hits;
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
    std::string_view consumerKeySlot)
{
    auto verifyBuilder = [&](const OpPtr& builderOp) -> bool {
        OpProgram p { builderOp };
        for (size_t i = 0; i < inArenas.size(); ++i) {
            if (reqMaps[i].empty()) continue;
            CellArena test = inArenas[i];
            if (!executeProgram(test, p, 4000)) return false;
            CellId mapId = test.get(test.env(), "map0").asRef();
            if (!test.alive(mapId)) return false;
            for (const auto& [rk, rv] : reqMaps[i]) {
                Val got = test.mapGet(mapId, rk);
                if (got.kind != ValKind::Int || got.asInt() != rv) return false;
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

bool verifyFullReplay(const OpProgram& prog, const GridPairs& train, SynthArm arm)
{
    for (const auto& [inG, outG] : train) {
        auto pred = predictWithArm(prog, inG, arm);
        if (!pred || *pred != outG) return false;
    }
    return true;
}

std::vector<SynthCandidate> synthesizeCore(const GridPairs& train, const SynthConfig& cfg, SynthTelemetry* tel)
{
    std::vector<SynthCandidate> found;
    if (train.empty()) return found;
    for (const auto& [inG, outG] : train) {
        if (inG.empty() || inG[0].empty() || outG.empty() || outG[0].empty()) return found;
        if (gridH(inG) > 30 || gridW(inG) > 30 || gridH(outG) > 30 || gridW(outG) > 30) return found;
    }

    int statesUsed   = 0;
    size_t peakCells = 0;
    int candsTried   = 0;
    std::set<std::string> seenDsl;

    auto recordCandidate = [&](OpPtr prefix, OpPtr frameOp, OpPtr postOp, ParseMode mode) {
        ++candsTried;
        OpProgram prog { combineSteps({ prefix, frameOp, postOp }), mode };
        std::string dsl = formatProgram(prog);
        if (!seenDsl.insert(dsl).second) return;
        if (!verifyFullReplay(prog, train, cfg.arm)) return;
        found.push_back(SynthCandidate { prog, std::move(dsl), programCost(prog), countConsumedBindings(prog) });
    };

    for (ParseMode mode : { ParseMode::Parts4, ParseMode::Figs8, ParseMode::Multi8 }) {
        if (statesUsed >= cfg.maxStates) break;

        std::vector<CellArena> inArenas(train.size());
        for (size_t i = 0; i < train.size(); ++i) {
            inArenas[i].loadGrid(train[i].first, mode, true);
            peakCells = std::max(peakCells, inArenas[i].liveCount());
        }

        auto frames = discoverFrames(train, mode, inArenas, 4);
        for (const auto& fh : frames) {
            if (statesUsed >= cfg.maxStates) break;

            std::vector<OpPtr> prefixes { nullptr };
            if (cfg.arm == SynthArm::ArmC_ForwardBindings && fh.cropOp != nullptr) {
                prefixes = buildForwardBindingPrefixes(inArenas, cfg.maxForwardBinds);
            }

            for (const auto& fwdBind : prefixes) {
                if (statesUsed >= cfg.maxStates) break;
                ++statesUsed;

                std::vector<CellArena> activeArenas = inArenas;
                bool frameOk                        = true;
                for (size_t i = 0; i < train.size(); ++i) {
                    if (fwdBind) {
                        OpProgram bp { fwdBind, mode };
                        if (!executeProgram(activeArenas[i], bp, 4000)) {
                            frameOk = false;
                            break;
                        }
                    }
                    if (fh.cropOp) {
                        OpProgram cp { fh.cropOp, mode };
                        if (!executeProgram(activeArenas[i], cp, 4000)) {
                            frameOk = false;
                            break;
                        }
                        if (cfg.arm == SynthArm::ArmA_GridOnly || cfg.arm == SynthArm::ArmC_ForwardBindings) {
                            activeArenas[i].erase(activeArenas[i].env(), "input");
                        }
                    }
                    peakCells = std::max(peakCells, activeArenas[i].liveCount());
                    auto curG = activeArenas[i].extractGrid();
                    if (!curG || gridH(*curG) != gridH(train[i].second) || gridW(*curG) != gridW(train[i].second)) {
                        frameOk = false;
                        break;
                    }
                }
                if (!frameOk) continue;

                bool alreadyExact = true;
                for (size_t i = 0; i < train.size(); ++i) {
                    if (*activeArenas[i].extractGrid() != train[i].second) {
                        alreadyExact = false;
                        break;
                    }
                }
                if (alreadyExact && fh.cropOp != nullptr && fwdBind == nullptr) {
                    recordCandidate(nullptr, fh.cropOp, nullptr, mode);
                    continue;
                }

                for (std::string_view targetType : { "Object", "Hole" }) {
                    bool onlyTargetPixelsChanged = true;
                    std::vector<CellSample> changedPos, unchangedNeg;
                    std::vector<std::pair<CellSample, int>> changedTargets;
                    std::vector<int64_t> perDemoScalar(train.size(), -1);
                    bool uniformPerDemoScalar = true;

                    for (size_t i = 0; i < train.size() && onlyTargetPixelsChanged; ++i) {
                        GridData curG     = *activeArenas[i].extractGrid();
                        const GridData& y = train[i].second;
                        int h             = gridH(curG);
                        int w             = gridW(curG);
                        std::vector<char> covered(static_cast<size_t>(w * h), 0);

                        for (CellId cid : activeArenas[i].queryScoped(QueryScope::ActiveScene, targetType)) {
                            Val pxs      = activeArenas[i].get(cid, "pixels");
                            int uniformC = -1;
                            bool anyDiff = false;
                            for (CellId px : pxs.items) {
                                int pxX = static_cast<int>(activeArenas[i].get(px, "x").asInt());
                                int pxY = static_cast<int>(activeArenas[i].get(px, "y").asInt());
                                int yc  = y[static_cast<size_t>(pxY)][static_cast<size_t>(pxX)];
                                int cc  = curG[static_cast<size_t>(pxY)][static_cast<size_t>(pxX)];
                                if (yc != cc) anyDiff = true;
                                if (uniformC == -1) uniformC = yc;
                                else if (uniformC != yc) uniformC = -2;
                            }
                            if (!anyDiff) {
                                unchangedNeg.push_back({ &activeArenas[i], cid });
                            } else if (uniformC >= 0) {
                                changedPos.push_back({ &activeArenas[i], cid });
                                changedTargets.push_back({ { &activeArenas[i], cid }, uniformC });
                                for (CellId px : pxs.items) {
                                    int pxX = static_cast<int>(activeArenas[i].get(px, "x").asInt());
                                    int pxY = static_cast<int>(activeArenas[i].get(px, "y").asInt());
                                    covered[static_cast<size_t>(pxY * w + pxX)] = 1;
                                }
                                if (perDemoScalar[i] == -1) perDemoScalar[i] = uniformC;
                                else if (perDemoScalar[i] != uniformC) uniformPerDemoScalar = false;
                            } else {
                                onlyTargetPixelsChanged = false;
                                break;
                            }
                        }

                        for (int py = 0; py < h && onlyTargetPixelsChanged; ++py) {
                            for (int px = 0; px < w; ++px) {
                                if (curG[static_cast<size_t>(py)][static_cast<size_t>(px)] != y[static_cast<size_t>(py)][static_cast<size_t>(px)] && !covered[static_cast<size_t>(py * w + px)]) {
                                    onlyTargetPixelsChanged = false;
                                    break;
                                }
                            }
                        }
                        if (perDemoScalar[i] < 0) uniformPerDemoScalar = false;
                    }

                    if (!onlyTargetPixelsChanged || changedPos.empty()) continue;

                    std::vector<PredPtr> targetSels = synthesizeBongardSelectors(targetType, "x", changedPos, unchangedNeg, 3);
                    if (uniformPerDemoScalar) {
                        bool harmlessOnUnchanged = true;
                        for (size_t i = 0; i < train.size(); ++i) {
                            for (CellId cid : activeArenas[i].queryScoped(QueryScope::ActiveScene, targetType)) {
                                if (activeArenas[i].get(cid, "color").asInt(-99) != perDemoScalar[i]) {
                                    bool wasChanged = false;
                                    for (const auto& cp : changedPos) {
                                        if (cp.arena == &activeArenas[i] && cp.id == cid) wasChanged = true;
                                    }
                                    if (!wasChanged) harmlessOnUnchanged = false;
                                }
                            }
                        }
                        if (harmlessOnUnchanged) targetSels.insert(targetSels.begin(), nullptr);
                    }

                    if (uniformPerDemoScalar) {
                        bool isConstantLiteral = true;
                        for (size_t i = 1; i < train.size(); ++i) {
                            if (perDemoScalar[i] != perDemoScalar[0]) isConstantLiteral = false;
                        }
                        for (const auto& tSel : targetSels) {
                            if (isConstantLiteral) {
                                recordCandidate(
                                    fwdBind,
                                    fh.cropOp,
                                    OpNode::forEach("x", QueryNode { std::string(targetType), tSel, QueryScope::ActiveScene, "" }, OpNode::set(ExprNode::var("x"), "color", ExprNode::litInt(perDemoScalar[0]))),
                                    mode);
                            }

                            if (auto activeExpr = abduceInputScalarExpr(activeArenas, std::vector<CropBox>(train.size()), perDemoScalar, QueryScope::ActiveScene)) {
                                recordCandidate(
                                    fwdBind,
                                    fh.cropOp,
                                    OpNode::forEach("x", QueryNode { std::string(targetType), tSel, QueryScope::ActiveScene, "" }, OpNode::set(ExprNode::var("x"), "color", *activeExpr)),
                                    mode);
                            }

                            if (cfg.arm == SynthArm::ArmC_ForwardBindings && fwdBind != nullptr) {
                                bool regMatches = true;
                                for (size_t i = 0; i < train.size(); ++i) {
                                    if (activeArenas[i].get(activeArenas[i].env(), "reg0").asInt(-99) != perDemoScalar[i]) regMatches = false;
                                }
                                if (regMatches) {
                                    recordCandidate(
                                        fwdBind,
                                        fh.cropOp,
                                        OpNode::forEach("x", QueryNode { std::string(targetType), tSel, QueryScope::ActiveScene, "" }, OpNode::set(ExprNode::var("x"), "color", ExprNode::get(ExprNode::env(), "reg0"))),
                                        mode);
                                }
                            }

                            if (cfg.arm == SynthArm::ArmB_ImmutableInput && fh.cropOp != nullptr) {
                                if (auto inpExpr = abduceInputScalarExpr(inArenas, fh.cropBoxes, perDemoScalar, QueryScope::OriginalInput)) {
                                    recordCandidate(
                                        nullptr,
                                        fh.cropOp,
                                        OpNode::forEach("x", QueryNode { std::string(targetType), tSel, QueryScope::ActiveScene, "" }, OpNode::set(ExprNode::var("x"), "color", *inpExpr)),
                                        mode);
                                }
                            }

                            if (cfg.arm == SynthArm::ArmD_DemandObligations && !isConstantLiteral && fh.cropOp != nullptr) {
                                if (auto preExpr = abduceInputScalarExpr(inArenas, fh.cropBoxes, perDemoScalar, QueryScope::ActiveScene)) {
                                    OpPtr bindOp = OpNode::set(ExprNode::env(), "reg0", *preExpr);
                                    recordCandidate(
                                        bindOp,
                                        fh.cropOp,
                                        OpNode::forEach("x", QueryNode { std::string(targetType), tSel, QueryScope::ActiveScene, "" }, OpNode::set(ExprNode::var("x"), "color", ExprNode::get(ExprNode::env(), "reg0"))),
                                        mode);
                                }
                            }
                        }
                    }

                    if (targetType == "Object") {
                        bool allHaveTwinCol = true;
                        for (const auto& [cs, wantC] : changedTargets) {
                            Val tc = cs.arena->get(cs.id, "twinColor");
                            if (tc.kind != ValKind::Int || tc.asInt() != wantC) {
                                allHaveTwinCol = false;
                                break;
                            }
                        }
                        if (allHaveTwinCol) {
                            for (const auto& tSel : targetSels) {
                                recordCandidate(
                                    fwdBind,
                                    fh.cropOp,
                                    OpNode::forEach("x", QueryNode { "Object", tSel, QueryScope::ActiveScene, "" }, OpNode::set(ExprNode::var("x"), "color", ExprNode::get(ExprNode::var("x"), "twinColor"))),
                                    mode);
                            }
                        }
                    } else if (targetType == "Hole") {
                        bool allMatchContainer = true;
                        for (const auto& [cs, wantC] : changedTargets) {
                            CellId cont = cs.arena->get(cs.id, "container").asRef();
                            if (!cs.arena->alive(cont) || cs.arena->get(cont, "color").asInt(-1) != wantC) {
                                allMatchContainer = false;
                                break;
                            }
                        }
                        if (allMatchContainer) {
                            for (const auto& tSel : targetSels) {
                                recordCandidate(
                                    fwdBind,
                                    fh.cropOp,
                                    OpNode::forEach(
                                        "x",
                                        QueryNode { "Hole", tSel, QueryScope::ActiveScene, "" },
                                        OpNode::set(ExprNode::var("x"), "color", ExprNode::get(ExprNode::get(ExprNode::var("x"), "container"), "color"))),
                                    mode);
                            }
                        }
                    }

                    if (targetType == "Object") {
                        for (std::string_view keySlot : { "color", "holeCount", "area", "width", "height", "d8ShapeHash" }) {
                            std::vector<std::map<int64_t, int64_t>> reqMaps(train.size());
                            bool consistentPerDemo = true;
                            for (size_t i = 0; i < train.size() && consistentPerDemo; ++i) {
                                for (const auto& [cs, wantC] : changedTargets) {
                                    if (cs.arena != &activeArenas[i]) continue;
                                    Val kv = cs.arena->get(cs.id, keySlot);
                                    if (kv.kind != ValKind::Int) {
                                        consistentPerDemo = false;
                                        break;
                                    }
                                    auto [it, ins] = reqMaps[i].emplace(kv.asInt(), wantC);
                                    if (!ins && it->second != wantC) {
                                        consistentPerDemo = false;
                                        break;
                                    }
                                }
                            }
                            if (!consistentPerDemo) continue;

                            ExprPtr mapRef  = ExprNode::get(ExprNode::env(), "map0");
                            ExprPtr keyExpr = ExprNode::get(ExprNode::var("x"), std::string(keySlot));
                            OpPtr applyMap  = OpNode::forEach(
                                "x",
                                QueryNode { "Object", PredNode::mapHas(mapRef, keyExpr), QueryScope::ActiveScene, "" },
                                OpNode::set(ExprNode::var("x"), "color", ExprNode::mapGet(mapRef, keyExpr)));

                            if (auto activeBuilder = abducePreCropMapBuilder(activeArenas, std::vector<CropBox>(train.size()), reqMaps, keySlot)) {
                                recordCandidate(fwdBind, fh.cropOp, combineSteps({ *activeBuilder, applyMap }), mode);
                            }

                            if (cfg.arm == SynthArm::ArmC_ForwardBindings && fwdBind != nullptr && keySlot == "color") {
                                recordCandidate(fwdBind, fh.cropOp, applyMap, mode);
                            }

                            if (cfg.arm == SynthArm::ArmB_ImmutableInput && fh.cropOp != nullptr && keySlot == "color") {
                                ExprPtr uniqPair = ExprNode::unique(
                                    "Pair",
                                    PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "from"), ExprNode::get(ExprNode::var("x"), "color")),
                                    QueryScope::OriginalInput);
                                for (const auto& tSel : targetSels) {
                                    recordCandidate(
                                        nullptr,
                                        fh.cropOp,
                                        OpNode::forEach(
                                            "x",
                                            QueryNode { "Object", tSel, QueryScope::ActiveScene, "" },
                                            OpNode::set(ExprNode::var("x"), "color", ExprNode::get(uniqPair, "to"))),
                                        mode);
                                }
                            }

                            if (cfg.arm == SynthArm::ArmD_DemandObligations && fh.cropOp != nullptr) {
                                if (auto preBuilder = abducePreCropMapBuilder(inArenas, fh.cropBoxes, reqMaps, keySlot)) {
                                    recordCandidate(*preBuilder, fh.cropOp, applyMap, mode);
                                }
                            }
                        }
                    }
                }

                constexpr std::array<std::pair<int, int>, 4> kCardDirs { { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } } };
                for (auto [dx, dy] : kCardDirs) {
                    for (bool leaveTrail : { false, true }) {
                        for (bool repeatToEdge : { true, false }) {
                            ExprPtr oVar   = ExprNode::var("o");
                            ExprPtr dxE    = ExprNode::litInt(dx);
                            ExprPtr dyE    = ExprNode::litInt(dy);
                            ExprPtr stampE = leaveTrail ? ExprNode::get(oVar, "color") : nullptr;
                            OpPtr step     = OpNode::stepObject(oVar, dxE, dyE, EdgePolicy::Stop, stampE);
                            OpPtr act      = repeatToEdge ? OpNode::repeat(step, PredNode::canStep(oVar, dxE, dyE), 30) : step;
                            OpPtr loop     = OpNode::forEach("o", QueryNode { "Object", nullptr, QueryScope::ActiveScene, "" }, act, OrderSpec { OrderKind::Sequential, "" });
                            recordCandidate(fwdBind, fh.cropOp, loop, mode);
                        }
                    }
                }

                if (cfg.arm == SynthArm::ArmD_DemandObligations && fh.cropOp != nullptr) {
                    std::vector<int64_t> reqDx(train.size(), 0), reqDy(train.size(), 0);
                    bool foundPerDemoDir = true;
                    bool fixedMoveKind   = false;
                    bool useTrail        = false;

                    for (bool trailOpt : { false, true }) {
                        bool allFit = true;
                        for (size_t i = 0; i < train.size(); ++i) {
                            bool hitDir = false;
                            for (auto [dx, dy] : kCardDirs) {
                                ExprPtr oVar   = ExprNode::var("o");
                                ExprPtr stampE = trailOpt ? ExprNode::get(oVar, "color") : nullptr;
                                OpPtr step     = OpNode::stepObject(oVar, ExprNode::litInt(dx), ExprNode::litInt(dy), EdgePolicy::Stop, stampE);
                                OpProgram testP {
                                    OpNode::forEach("o", QueryNode { "Object", nullptr, QueryScope::ActiveScene, "" }, OpNode::repeat(step, PredNode::canStep(oVar, ExprNode::litInt(dx), ExprNode::litInt(dy)), 30), OrderSpec { OrderKind::Sequential, "" }),
                                    mode
                                };
                                CellArena probe = activeArenas[i];
                                if (executeProgram(probe, testP, 4000) && *probe.extractGrid() == train[i].second) {
                                    reqDx[i] = dx;
                                    reqDy[i] = dy;
                                    hitDir   = true;
                                    break;
                                }
                            }
                            if (!hitDir) {
                                allFit = false;
                                break;
                            }
                        }
                        if (allFit) {
                            fixedMoveKind = true;
                            useTrail      = trailOpt;
                            break;
                        }
                    }
                    foundPerDemoDir = fixedMoveKind;
                    if (foundPerDemoDir) {
                        auto dxExpr = abduceInputScalarExpr(inArenas, fh.cropBoxes, reqDx, QueryScope::ActiveScene);
                        auto dyExpr = abduceInputScalarExpr(inArenas, fh.cropBoxes, reqDy, QueryScope::ActiveScene);
                        if (dxExpr && dyExpr) {
                            OpPtr bindVec  = combineSteps({ OpNode::set(ExprNode::env(), "reg0", *dxExpr), OpNode::set(ExprNode::env(), "reg1", *dyExpr) });
                            ExprPtr oVar   = ExprNode::var("o");
                            ExprPtr rDx    = ExprNode::get(ExprNode::env(), "reg0");
                            ExprPtr rDy    = ExprNode::get(ExprNode::env(), "reg1");
                            ExprPtr stampE = useTrail ? ExprNode::get(oVar, "color") : nullptr;
                            OpPtr step     = OpNode::stepObject(oVar, rDx, rDy, EdgePolicy::Stop, stampE);
                            OpPtr loop     = OpNode::forEach("o", QueryNode { "Object", nullptr, QueryScope::ActiveScene, "" }, OpNode::repeat(step, PredNode::canStep(oVar, rDx, rDy), 30), OrderSpec { OrderKind::Sequential, "" });
                            recordCandidate(bindVec, fh.cropOp, loop, mode);
                        }
                    }
                }
            }
        }
    }

    std::stable_sort(found.begin(), found.end(), [](const SynthCandidate& a, const SynthCandidate& b) {
        if (std::abs(a.cost - b.cost) > 1e-6) return a.cost < b.cost;
        return a.dsl < b.dsl;
    });

    if (tel) {
        tel->arm                 = cfg.arm;
        tel->candidatesGenerated = candsTried;
        tel->statesExpanded      = statesUsed;
        tel->peakArenaCells      = peakCells;
        if (!found.empty()) {
            tel->bindingsConsumed = found.front().bindingsConsumed;
            tel->winningCost      = found.front().cost;
            tel->winningDsl       = found.front().dsl;
        }
    }
    return found;
}

} // namespace

std::optional<GridData> predictWithArm(const OpProgram& prog, const GridData& input, SynthArm arm)
{
    nlohmann::json j = programToJson(prog);
    OpProgram clean  = programFromJson(j);
    CellArena arena;
    arena.loadGrid(input, clean.parseMode, true);

    if (arm == SynthArm::ArmA_GridOnly && clean.root) {
        if (clean.root->kind == OpKind::CropToCell) {
            if (!executeProgram(arena, clean)) return std::nullopt;
            arena.erase(arena.env(), "input");
            return arena.extractGrid();
        }
        if (clean.root->kind == OpKind::Seq) {
            for (const auto& step : clean.root->steps) {
                OpProgram sp { step, clean.parseMode };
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
    auto raw = synthesizeCore(train, cfg, telemetry);
    if (raw.empty()) return raw;

    if (cfg.verifyLopo && train.size() >= 2) {
        SynthConfig foldCfg = cfg;
        foldCfg.verifyLopo  = false;
        std::vector<SynthCandidate> verified;

        int misses = 0;
        for (size_t k = 0; k < train.size(); ++k) {
            GridPairs rest;
            rest.reserve(train.size() - 1);
            for (size_t j = 0; j < train.size(); ++j) {
                if (j != k) rest.push_back(train[j]);
            }
            bool foldHit = false;
            for (const auto& fc : synthesizeCore(rest, foldCfg, nullptr)) {
                auto pred = predictWithArm(fc.program, train[k].first, cfg.arm);
                if (pred && *pred == train[k].second) {
                    foldHit = true;
                    break;
                }
            }
            if (!foldHit) ++misses;
        }
        if (misses * 2 > static_cast<int>(train.size()) || (train.size() == 2 && misses == 2)) {
            if (telemetry) {
                telemetry->bindingsConsumed = 0;
                telemetry->winningCost      = 0.0;
                telemetry->winningDsl.clear();
            }
            return {};
        }
        for (auto& c : raw) {
            c.cost += 3.0 * static_cast<double>(misses);
            CellArena astCheck;
            CellId astId  = materializeProgramInArena(astCheck, c.program);
            OpProgram rec = reconstructProgramFromArena(astCheck, astId);
            if (programToJson(rec) == programToJson(c.program)) {
                verified.push_back(std::move(c));
            }
        }
        raw = std::move(verified);
        std::stable_sort(raw.begin(), raw.end(), [](const SynthCandidate& a, const SynthCandidate& b) { return a.cost < b.cost; });
    }

    if (telemetry && !raw.empty()) {
        telemetry->bindingsConsumed = raw.front().bindingsConsumed;
        telemetry->winningCost      = raw.front().cost;
        telemetry->winningDsl       = raw.front().dsl;
    }
    return raw;
}

} // namespace infocell::cells::graph
