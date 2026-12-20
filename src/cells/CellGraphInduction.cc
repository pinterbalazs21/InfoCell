#include "CellGraphInduction.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <memory>
#include <numeric>
#include <set>
#include <tuple>

#include "ToolFinder.h"
#include "World.h"
#include "util/Log.h"

namespace infocell::cells::graph {

namespace {

using E = ExprNode;
using P = PredNode;

bool isScalar(SlotType t)
{
    return t == SlotType::Int || t == SlotType::Coord || t == SlotType::Bool || t == SlotType::Color || t == SlotType::Nominal;
}

bool isNumeric(SlotType t)
{
    return t == SlotType::Int || t == SlotType::Coord;
}

double literalCost(SlotType kind, int64_t v)
{
    return kind == SlotType::Color ? 0.0 : 0.1 * std::log2(1.0 + static_cast<double>(std::abs(v)));
}

int64_t valueOf(const Val& v)
{
    return v.kind == ValKind::Int || v.kind == ValKind::Bool ? v.num : kNoValue;
}

std::vector<const CellArena*> arenasOf(const std::vector<CellRef>& cells)
{
    std::vector<const CellArena*> out;
    for (auto& c : cells)
        if (std::find(out.begin(), out.end(), c.arena) == out.end())
            out.push_back(c.arena);
    return out;
}

bool isVar(const ExprPtr& e, const std::string& var)
{
    return e && e->kind == ExprKind::VarRef && e->name == var;
}

struct Evaluator
{
    std::map<std::tuple<const CellArena*, std::string, int, std::string, CellId>, std::vector<CellId>> populations;
    struct RankShape
    {
        bool fast    = true;
        bool grouped = false;
        SlotId slot  = kNullSlot;
        SlotId group = kNullSlot;
        int family   = 0;
    };
    using RankTable = std::map<int64_t, std::vector<int64_t>>;
    std::map<const ExprNode*, RankShape> shapes;
    std::map<std::tuple<std::string, QueryScope, SlotId, SlotId>, int> families;
    std::map<std::tuple<int, const CellArena*, CellId>, RankTable> ranks;
    SlotId ownerSlot = kNullSlot;
    struct Hop
    {
        std::vector<size_t> at;
        std::vector<std::pair<const CellArena*, CellId>> targets;
    };
    std::map<std::string, Hop> hops;

    SlotId sceneOwner(const CellArena& a)
    {
        if (ownerSlot == kNullSlot)
            ownerSlot = a.findSlot("sceneOwner");
        return ownerSlot;
    }

    const std::vector<CellId>& population(const CellArena* a, const QueryNode& q, CellId owner)
    {
        auto key = std::make_tuple(a, q.typeName, static_cast<int>(q.scope), q.scopeSlot, owner);
        auto it  = populations.find(key);
        if (it == populations.end())
            it = populations.emplace(key, owner ? a->inScene(owner, q.typeName) : a->queryScoped(q.scope, q.typeName, q.scopeSlot)).first;
        return it->second;
    }

    Val resolve(const ExprPtr& e, const CellArena& a, CellId cell, const std::string& var, bool& handled)
    {
        if (isVar(e, var))
            return Val::makeRef(cell);
        if (e && e->kind == ExprKind::GetSlot) {
            Val b = resolve(e->lhs, a, cell, var, handled);
            if (!handled)
                return Val::empty();
            if (b.kind == ValKind::Set)
                return e->name == "count" ? Val::makeInt(static_cast<int64_t>(b.items.size())) : Val::empty();
            if (b.isEmpty())
                return e->name == "count" ? Val::makeInt(0) : Val::empty();
            if (b.kind != ValKind::Ref)
                return Val::empty();
            return a.get(b.asRef(), e->name);
        }
        handled = false;
        return Val::empty();
    }

    const RankShape* rankShape(const ExprPtr& e, const CellArena& a, const std::string& var)
    {
        if (e->kind != ExprKind::Aggregate || !isVar(e->lhs, var) || (e->agg != AggOp::RankDesc && e->agg != AggOp::RankAsc && e->agg != AggOp::CountEq))
            return nullptr;
        auto [it, fresh] = shapes.try_emplace(e.get());
        auto& shape      = it->second;
        if (fresh) {
            auto w = e->query.where;
            if (w && (w->kind != PredKind::Compare || w->cmp != CmpOp::Eq || !w->lhs || !w->rhs || w->lhs->kind != ExprKind::GetSlot || w->rhs->kind != ExprKind::GetSlot
                      || !isVar(w->lhs->lhs, "$") || !isVar(w->rhs->lhs, var) || w->lhs->name != w->rhs->name))
                shape.fast = false;
            shape.slot    = a.findSlot(e->name);
            shape.group   = w && shape.fast ? a.findSlot(w->lhs->name) : kNullSlot;
            shape.grouped = w != nullptr;
            shape.family  = families.try_emplace({ e->query.typeName, e->query.scope, shape.slot, shape.group }, static_cast<int>(families.size())).first->second;
        }
        return shape.fast ? &shape : nullptr;
    }

    const RankTable& rankTable(const ExprPtr& e, const RankShape& shape, const CellArena& a, CellId owner)
    {
        auto [it, fresh] = ranks.try_emplace({ shape.family, &a, owner });
        if (fresh) {
            for (CellId c : population(&a, e->query, owner))
                if (int64_t x = valueOf(a.get(c, shape.slot)); x != kNoValue)
                    it->second[shape.grouped ? valueOf(a.get(c, shape.group)) : 0].push_back(x);
            for (auto& [_, xs] : it->second)
                std::sort(xs.begin(), xs.end());
        }
        return it->second;
    }

    std::vector<int64_t> rankColumn(const ExprPtr& e, const RankShape& shape, const std::vector<CellRef>& cells)
    {
        std::vector<int64_t> out;
        out.reserve(cells.size());
        const CellArena* arena = nullptr;
        CellId owner           = kNullCell;
        const RankTable* table = nullptr;
        for (auto& c : cells) {
            int64_t s = valueOf(c.arena->get(c.id, shape.slot));
            if (s == kNoValue) {
                out.push_back(kNoValue);
                continue;
            }
            CellId in = e->query.scope == QueryScope::ActiveScene ? c.arena->get(c.id, sceneOwner(*c.arena)).asRef() : kNullCell;
            if (!table || c.arena != arena || in != owner)
                table = &rankTable(e, shape, *(arena = c.arena), owner = in);
            auto group = table->find(shape.grouped ? valueOf(c.arena->get(c.id, shape.group)) : 0);
            if (group == table->end()) {
                out.push_back(0);
                continue;
            }
            auto& xs         = group->second;
            auto [low, high] = std::equal_range(xs.begin(), xs.end(), s);
            out.push_back(e->agg == AggOp::RankDesc ? xs.end() - high : e->agg == AggOp::RankAsc ? low - xs.begin() : high - low);
        }
        return out;
    }

    int64_t value(const ExprPtr& e, const CellArena& a, CellId cell, const std::string& var)
    {
        bool handled = true;
        Val v        = resolve(e, a, cell, var, handled);
        if (handled)
            return valueOf(v);
        if (auto* shape = rankShape(e, a, var))
            return rankColumn(e, *shape, { { &a, cell, 0 } }).front();
        return valueOf(evaluateExpr(a, e, var, cell));
    }
};

bool slotPath(const ExprPtr& e, const std::string& var, std::vector<std::string>& path)
{
    if (isVar(e, var))
        return true;
    if (!e || e->kind != ExprKind::GetSlot || !slotPath(e->lhs, var, path))
        return false;
    path.push_back(e->name);
    return true;
}

std::vector<int64_t> column(Evaluator& ev, const ExprPtr& e, const std::vector<CellRef>& cells, const std::string& var)
{
    std::vector<int64_t> out;
    out.reserve(cells.size());
    std::vector<std::string> path;
    if (slotPath(e, var, path) && path.size() == 2 && path[1] != "count") {
        auto& hop = ev.hops[path[0]];
        if (hop.at.empty()) {
            std::map<std::pair<const CellArena*, CellId>, size_t> index;
            for (auto& c : cells) {
                Val v = c.arena->get(c.id, path[0]);
                if (v.kind != ValKind::Ref) {
                    hop.at.push_back(SIZE_MAX);
                    continue;
                }
                auto [it, fresh] = index.try_emplace({ c.arena, v.asRef() }, hop.targets.size());
                if (fresh)
                    hop.targets.emplace_back(c.arena, v.asRef());
                hop.at.push_back(it->second);
            }
        }
        std::vector<int64_t> values;
        const CellArena* resolved = nullptr;
        SlotId slot               = kNullSlot;
        for (auto& [arena, id] : hop.targets) {
            if (arena != resolved)
                slot = (resolved = arena)->findSlot(path[1]);
            values.push_back(valueOf(arena->get(id, slot)));
        }
        for (size_t at : hop.at)
            out.push_back(at == SIZE_MAX ? kNoValue : values[at]);
        return out;
    }
    path.clear();
    if (slotPath(e, var, path) && !path.empty()) {
        std::vector<SlotId> ids;
        const CellArena* resolved = nullptr;
        for (auto& c : cells) {
            if (c.arena != resolved) {
                resolved = c.arena;
                ids.clear();
                for (auto& name : path)
                    ids.push_back(name == "count" ? kNullSlot : c.arena->findSlot(name));
            }
            Val v = Val::makeRef(c.id);
            int64_t result = kNoValue;
            for (size_t k = 0; k < ids.size(); ++k) {
                if (path[k] == "count" && k + 1 == ids.size()) {
                    result = v.kind == ValKind::Set ? static_cast<int64_t>(v.items.size()) : v.isEmpty() ? 0 : kNoValue;
                    break;
                }
                if (v.kind != ValKind::Ref) {
                    v = Val::empty();
                    break;
                }
                v = c.arena->get(v.asRef(), ids[k]);
                if (k + 1 == ids.size())
                    result = valueOf(v);
            }
            out.push_back(result);
        }
        return out;
    }
    if (!cells.empty())
        if (auto* shape = ev.rankShape(e, *cells.front().arena, var))
            return ev.rankColumn(e, *shape, cells);
    for (auto& c : cells)
        out.push_back(ev.value(e, *c.arena, c.id, var));
    return out;
}

bool sameClass(SlotType a, SlotType b)
{
    if (a == SlotType::Color || b == SlotType::Color)
        return a == b;
    return a == b && isNumeric(a);
}

std::optional<int64_t> applyRelation(const NumericRelation& r, int64_t x)
{
    int64_t a = r.constantFirst ? r.constant : x, b = r.constantFirst ? x : r.constant;
    switch (r.op) {
    case ArithOp::Add: return a + b;
    case ArithOp::Sub: return a - b;
    case ArithOp::Mul: return a * b;
    case ArithOp::Div: return b == 0 || a % b ? std::nullopt : std::optional<int64_t>(a / b);
    case ArithOp::Mod: return std::nullopt;
    }
    return std::nullopt;
}

ExprPtr relationExpr(const NumericRelation& r, ExprPtr x)
{
    auto c = E::litInt(r.constant);
    return r.constantFirst ? E::binary(r.op, c, x) : E::binary(r.op, x, c);
}

bool outside(const Box& b, int64_t left, int64_t top)
{
    return b[0] < 0 || left < b[0] || left > b[2] || top < b[1] || top > b[3];
}

bool affineCandidate(const std::set<std::pair<int64_t, int64_t>>& pairs)
{
    auto consistent = [&](auto f) {
        std::optional<int64_t> k;
        for (auto& [x, y] : pairs) {
            auto v = f(x, y);
            if (!v || (k && *k != *v))
                return false;
            k = v;
        }
        return true;
    };
    auto exact = [](int64_t a, int64_t b) { return b != 0 && a % b == 0 ? std::optional<int64_t>(a / b) : std::nullopt; };
    return consistent([](int64_t x, int64_t y) { return std::optional<int64_t>(y - x); })
        || consistent([](int64_t x, int64_t y) { return std::optional<int64_t>(x + y); })
        || consistent([&](int64_t x, int64_t y) { return exact(y, x); })
        || consistent([&](int64_t x, int64_t y) { return exact(x, y); })
        || consistent([](int64_t x, int64_t y) { return std::optional<int64_t>(x * y); });
}

std::vector<ExprPtr> numericFromToolFinder(const std::vector<Term>& terms, const std::vector<std::vector<int64_t>>& values, const std::vector<int64_t>& goal, int limit, InductionStats* stats)
{
    std::vector<ExprPtr> out;
    int asked = 0;
    for (size_t t = 0; t < terms.size() && asked < 10 && static_cast<int>(out.size()) < limit; ++t) {
        if (!isNumeric(terms[t].type))
            continue;
        auto& vals = values[t];
        std::set<std::pair<int64_t, int64_t>> distinct;
        bool ok = true;
        for (size_t i = 0; i < goal.size() && ok; ++i) {
            ok = vals[i] != kNoValue && std::abs(vals[i]) <= 64 && std::abs(goal[i]) <= 64;
            distinct.emplace(vals[i], goal[i]);
        }
        if (!ok || distinct.size() < 2 || vals == goal || !affineCandidate(distinct))
            continue;
        ++asked;
        if (stats)
            ++stats->toolFinderCalls;
        for (auto& r : toolFinderRelations({ distinct.begin(), distinct.end() })) {
            bool fits = true;
            for (size_t i = 0; i < goal.size() && fits; ++i) {
                auto y = applyRelation(r, vals[i]);
                fits   = y && *y == goal[i];
            }
            if (!fits)
                continue;
            out.push_back(relationExpr(r, terms[t].expr));
            if (stats)
                ++stats->toolFinderHits;
            break;
        }
    }
    return out;
}

} // namespace

void recordResidual(InductionStats* stats, const std::string& need)
{
    if (stats)
        ++stats->residuals[need];
}

std::vector<TypedSlot> discoverSchema(const std::vector<const CellArena*>& scenes, std::string_view type, QueryScope scope)
{
    std::vector<TypedSlot> out;
    if (scenes.empty())
        return out;
    std::set<std::string> seen;
    bool linked = type == "Pixel" && std::all_of(scenes.begin(), scenes.end(), [](const CellArena* a) { return a->sourceOf(a->activeScene()) != kNullCell; });
    for (auto& d : scenes.front()->declaredSlots(type)) {
        seen.insert(d.slot);
        if (!linked && CellArena::isLinkSlot(d.slot) && type == "Pixel")
            continue;
        if (d.type != SlotType::Hidden && d.type != SlotType::Unknown)
            out.push_back({ d.slot, d.type, d.target });
    }
    for (auto* a : scenes) {
        auto cells = a->queryScoped(scope, type);
        for (size_t k = 0; k < cells.size() && k < 64; ++k)
            for (auto& entry : a->slotsOf(cells[k])) {
                const auto& name = a->slotName(entry.slot);
                if (name == "sceneOwner" || !seen.insert(name).second)
                    continue;
                switch (entry.val.kind) {
                case ValKind::Int: out.push_back({ name, SlotType::Int, "" }); break;
                case ValKind::Bool: out.push_back({ name, SlotType::Bool, "" }); break;
                case ValKind::Ref: out.push_back({ name, SlotType::Ref, a->typeName(a->typeOf(entry.val.asRef())) }); break;
                case ValKind::Set: out.push_back({ name, SlotType::Set, entry.val.items.empty() ? "" : a->typeName(a->typeOf(entry.val.items.front())) }); break;
                case ValKind::Empty: break;
                }
            }
    }
    return out;
}

std::vector<Term> cellTerms(const std::vector<const CellArena*>& scenes, std::string_view type, const std::string& var)
{
    std::vector<Term> out;
    auto v      = E::var(var);
    auto schema = discoverSchema(scenes, type);
    auto add    = [&](ExprPtr e, SlotType t, int depth) { out.push_back({ e, exprCostOf(e), t, depth }); };
    for (auto& s : schema) {
        if (isScalar(s.type))
            add(E::get(v, s.slot), s.type, 1);
        else if (s.type == SlotType::Set)
            add(E::get(E::get(v, s.slot), "count"), SlotType::Int, 1);
        else if (s.type == SlotType::Ref && !s.target.empty())
            for (auto& s2 : discoverSchema(scenes, s.target))
                if (isScalar(s2.type))
                    add(E::get(E::get(v, s.slot), s2.slot), s2.type, 2);
    }
    QueryNode all { std::string(type), nullptr, QueryScope::ActiveScene, "" };
    for (auto& s : schema) {
        if (isNumeric(s.type)) {
            add(E::aggregate(AggOp::RankDesc, all, s.slot, v), SlotType::Int, 2);
            add(E::aggregate(AggOp::RankAsc, all, s.slot, v), SlotType::Int, 2);
        }
        if (isScalar(s.type) && s.type != SlotType::Bool)
            add(E::aggregate(AggOp::CountEq, all, s.slot, v), SlotType::Int, 2);
    }
    for (auto& g : schema) {
        if (g.type != SlotType::Color && g.type != SlotType::Nominal)
            continue;
        QueryNode group { std::string(type), P::compare(CmpOp::Eq, E::get(E::var("$"), g.slot), E::get(v, g.slot)), QueryScope::ActiveScene, "" };
        for (auto& s : schema)
            if (s.type == SlotType::Int) {
                add(E::aggregate(AggOp::RankDesc, group, s.slot, v), SlotType::Int, 3);
                add(E::aggregate(AggOp::RankAsc, group, s.slot, v), SlotType::Int, 3);
            }
    }
    std::stable_sort(out.begin(), out.end(), [](const Term& a, const Term& b) { return a.cost < b.cost; });
    return out;
}

std::vector<Term> sceneTerms(const std::vector<const CellArena*>& scenes, QueryScope scope)
{
    std::vector<Term> out;
    auto add  = [&](ExprPtr e, SlotType t) { out.push_back({ e, exprCostOf(e), t, 1 }); };
    auto grid = E::unique("Grid", nullptr, scope);
    for (auto& s : discoverSchema(scenes, "Grid"))
        if (isScalar(s.type))
            add(E::get(grid, s.slot), s.type);
    for (std::string type : { "Object", "Hole", "Panel", "Pair" }) {
        QueryNode all { type, nullptr, scope, "" };
        add(E::aggregate(AggOp::Count, all, ""), SlotType::Int);
        for (auto& s : discoverSchema(scenes, type))
            if (s.type == SlotType::Int) {
                add(E::aggregate(AggOp::Max, all, s.slot), SlotType::Int);
                add(E::aggregate(AggOp::Min, all, s.slot), SlotType::Int);
            }
    }
    std::stable_sort(out.begin(), out.end(), [](const Term& a, const Term& b) { return a.cost < b.cost; });
    return out;
}

std::vector<int64_t> evaluateCells(const Term& term, const std::vector<CellRef>& cells, const std::string& var)
{
    Evaluator ev;
    return column(ev, term.expr, cells, var);
}

std::vector<int64_t> evaluateScenes(const Term& term, const std::vector<const CellArena*>& scenes)
{
    std::vector<int64_t> out;
    for (auto* a : scenes)
        out.push_back(valueOf(evaluateExpr(*a, term.expr, "", kNullCell)));
    return out;
}

std::vector<PredPtr> extremalSelectors(const std::vector<const CellArena*>& scenes, std::string_view type, const std::string& var)
{
    std::vector<std::pair<double, PredPtr>> out;
    auto v = E::var(var);
    QueryNode all { std::string(type), nullptr, QueryScope::ActiveScene, "" };
    for (auto& s : discoverSchema(scenes, type)) {
        auto add = [&](PredPtr p) { out.emplace_back(predCostOf(p), p); };
        if (s.type == SlotType::Bool)
            add(P::compare(CmpOp::Eq, E::get(v, s.slot), E::litBool(true)));
        if (isNumeric(s.type)) {
            add(P::compare(CmpOp::Eq, E::aggregate(AggOp::RankDesc, all, s.slot, v), E::litInt(0)));
            add(P::compare(CmpOp::Eq, E::aggregate(AggOp::RankAsc, all, s.slot, v), E::litInt(0)));
        }
        if (isScalar(s.type) && s.type != SlotType::Bool)
            add(P::compare(CmpOp::Eq, E::aggregate(AggOp::CountEq, all, s.slot, v), E::litInt(1)));
    }
    std::stable_sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<PredPtr> preds;
    for (auto& [_, p] : out)
        preds.push_back(p);
    return preds;
}

CellTable indexCells(std::string_view type, const std::string& var, std::vector<CellRef> cells, InductionStats* stats, const std::set<std::string>* slots)
{
    CellTable table { std::string(type), var, std::move(cells) };
    auto scenes  = arenasOf(table.cells);
    table.schema = discoverSchema(scenes, type);
    table.terms  = cellTerms(scenes, type, var);
    if (slots) {
        std::erase_if(table.terms, [&](const Term& t) {
            std::vector<std::string> path;
            return !slotPath(t.expr, var, path) || path.empty() || !slots->contains(path.front());
        });
        for (auto& s : table.schema)
            if (!slots->contains(s.slot))
                s.type = SlotType::Hidden;
    }
    Evaluator ev;
    for (auto& t : table.terms)
        table.values.push_back(column(ev, t.expr, table.cells, var));
    for (auto& s : table.schema) {
        auto& link = table.links.emplace_back();
        if (s.type != SlotType::Ref && s.type != SlotType::Set)
            continue;
        for (auto& c : table.cells) {
            Val x = c.arena->get(c.id, s.slot);
            link.push_back(x.kind == ValKind::Set ? (x.items.empty() ? kNoValue : 1) : x.isEmpty() ? kNoValue : static_cast<int64_t>(x.asRef()));
        }
    }
    for (auto& st : sceneTerms(scenes, QueryScope::ActiveScene)) {
        if (st.type != SlotType::Color || st.expr->kind != ExprKind::GetSlot)
            continue;
        std::map<const CellArena*, int64_t> perArena;
        for (auto* a : scenes)
            perArena[a] = valueOf(evaluateExpr(*a, st.expr, "", kNullCell));
        auto& vals = table.sceneValues.emplace_back();
        for (auto& c : table.cells)
            vals.push_back(perArena[c.arena]);
        table.sceneColors.push_back(st);
    }
    if (stats)
        stats->termsIndexed += static_cast<int>(table.terms.size());
    return table;
}

std::vector<PredPtr> induceSelectors(std::string_view type, const std::string& var, const std::vector<CellRef>& pos, const std::vector<CellRef>& neg, int limit, InductionStats* stats)
{
    if (pos.empty())
        return {};
    if (neg.empty())
        return { nullptr };
    std::vector<CellRef> all = pos;
    all.insert(all.end(), neg.begin(), neg.end());
    std::vector<size_t> yes(pos.size()), no(neg.size());
    std::iota(yes.begin(), yes.end(), 0);
    std::iota(no.begin(), no.end(), pos.size());
    return induceSelectors(indexCells(type, var, std::move(all), stats), yes, no, limit);
}

const AtomMasks& atomsOf(const CellTable& table)
{
    if (table.atoms)
        return *table.atoms;
    auto out     = std::make_shared<AtomMasks>();
    auto& terms  = table.terms;
    auto& schema = table.schema;
    size_t n     = table.cells.size();
    size_t words = out->words = (n + 63) / 64;
    auto add = [&](Atom::Kind kind, size_t a, size_t b, int64_t v, double cost) {
        out->atoms.push_back({ kind, static_cast<uint32_t>(a), static_cast<uint32_t>(b), v, cost });
        out->bits.resize(out->bits.size() + words);
        return out->bits.data() + out->bits.size() - words;
    };
    auto fill = [&](uint64_t* bits, auto&& holds) {
        for (size_t i = 0; i < n; ++i)
            if (holds(i))
                bits[i / 64] |= uint64_t { 1 } << (i % 64);
    };
    auto literal = [](int64_t v) { return exprCostOf(E::litInt(v)); };
    static const std::array<double, 17> literals = [&] {
        std::array<double, 17> c {};
        for (int v = 0; v < 17; ++v)
            c[static_cast<size_t>(v)] = literal(v);
        return c;
    }();
    static const double boolean = exprCostOf(E::litBool(true));
    static const double equal = predCostOf(P::compare(CmpOp::Eq, nullptr, nullptr)), unequal = predCostOf(P::compare(CmpOp::Ne, nullptr, nullptr));
    static const double negation = predCostOf(P::not_(nullptr));
    auto lit = [&](int64_t v) { return literals[static_cast<size_t>(std::abs(v))]; };

    for (size_t t = 0; t < terms.size(); ++t) {
        auto& vals = table.values[t];
        auto kind  = terms[t].type;
        double at  = terms[t].cost;
        if (kind == SlotType::Nominal)
            continue;
        std::map<int64_t, std::vector<uint64_t>> groups;
        std::vector<uint64_t>* group = nullptr;
        for (size_t i = 0; i < n; ++i) {
            if (vals[i] == kNoValue)
                continue;
            if (!group || i == 0 || vals[i] != vals[i - 1]) {
                group = &groups[vals[i]];
                group->resize(words);
            }
            (*group)[i / 64] |= uint64_t { 1 } << (i % 64);
        }
        std::vector<uint64_t> every(words), below(words);
        for (auto& [_, mask] : groups)
            for (size_t w = 0; w < words; ++w)
                every[w] |= mask[w];
        auto put = [&](Atom::Kind k, int64_t v, double cost, auto&& word) {
            uint64_t* bits = add(k, t, 0, v, cost);
            for (size_t w = 0; w < words; ++w)
                bits[w] = word(w);
        };
        if (kind == SlotType::Bool) {
            for (bool b : { false, true })
                fill(add(Atom::Is, t, 0, b, equal + at + boolean + (b ? 0.0 : 0.1)), [&](size_t i) { return vals[i] != kNoValue && (vals[i] != 0) == b; });
            continue;
        }
        for (auto& [v, mask] : groups)
            if (std::abs(v) <= 16)
                put(Atom::Eq, v, equal + at + lit(v) + literalCost(kind, v), [&](size_t w) { return mask[w]; });
        if (kind == SlotType::Int)
            for (auto& [v, mask] : groups) {
                if (v >= 1 && v <= 9)
                    put(Atom::Ge, v, unequal + at + lit(v) + literalCost(kind, v), [&](size_t w) { return every[w] & ~below[w]; });
                for (size_t w = 0; w < words; ++w)
                    below[w] |= mask[w];
                if (v >= 0 && v <= 9)
                    put(Atom::Le, v, unequal + at + lit(v) + literalCost(kind, v), [&](size_t w) { return below[w]; });
            }
        if (kind == SlotType::Int || (kind == SlotType::Color && terms[t].depth == 1))
            for (auto& [v, mask] : groups)
                if (std::abs(v) <= 9 && (kind != SlotType::Color || v >= 0))
                    put(Atom::Ne, v, unequal + at + lit(v) + (kind == SlotType::Color ? 0.1 : 0.05 + literalCost(kind, v)), [&](size_t w) { return every[w] & ~mask[w]; });
    }
    out->relational = out->atoms.size();

    auto v       = E::var(table.var);
    auto present = [&](size_t slot, const std::vector<int64_t>& vals) {
        double cost = predCostOf(P::has(v, schema[slot].slot));
        fill(add(Atom::Has, slot, 0, 0, cost), [&](size_t i) { return vals[i] != kNoValue; });
        fill(add(Atom::HasNot, slot, 0, 0, cost + negation + 0.1), [&](size_t i) { return vals[i] == kNoValue; });
    };
    for (size_t s = 0; s < schema.size(); ++s)
        if (!table.links[s].empty())
            present(s, table.links[s]);
    for (size_t t = 0; t < terms.size(); ++t)
        if (terms[t].depth == 1 && terms[t].expr->kind == ExprKind::GetSlot && isVar(terms[t].expr->lhs, table.var))
            for (size_t s = 0; s < schema.size(); ++s)
                if (schema[s].slot == terms[t].expr->name)
                    present(s, table.values[t]);

    auto relate = [&](Atom::Kind kind, size_t a, const std::vector<int64_t>& va, size_t b, const std::vector<int64_t>& vb, double cost) {
        fill(add(kind, a, b, 0, equal + cost), [&](size_t i) { return va[i] != kNoValue && va[i] == vb[i]; });
        fill(add(static_cast<Atom::Kind>(kind + 1), a, b, 0, unequal + cost + 0.1), [&](size_t i) { return va[i] != kNoValue && vb[i] != kNoValue && va[i] != vb[i]; });
    };
    for (size_t a = 0; a < schema.size(); ++a)
        for (size_t b = a + 1; b < schema.size(); ++b)
            if (schema[a].type == SlotType::Ref && schema[b].type == SlotType::Ref && schema[a].target == schema[b].target && !table.links[a].empty() && !table.links[b].empty())
                relate(Atom::SameRef, a, table.links[a], b, table.links[b], exprCostOf(E::get(v, schema[a].slot)) + exprCostOf(E::get(v, schema[b].slot)));

    std::vector<size_t> related;
    auto linkColor = [&](size_t t) {
        auto& e = terms[t].expr;
        return e->kind == ExprKind::GetSlot && e->name == "color" && e->lhs->kind == ExprKind::GetSlot && CellArena::isLinkSlot(e->lhs->name);
    };
    for (size_t t = 0; t < terms.size(); ++t)
        if (linkColor(t))
            related.push_back(t);
    int colors = static_cast<int>(related.size()), numbers = 0;
    for (size_t t = 0; t < terms.size(); ++t)
        if (terms[t].depth <= 2 && terms[t].expr->kind == ExprKind::GetSlot && !linkColor(t) && (isNumeric(terms[t].type) || terms[t].type == SlotType::Color) && ++(terms[t].type == SlotType::Color ? colors : numbers) <= 24)
            related.push_back(t);
    std::vector<std::string> owner;
    for (size_t t : related)
        owner.push_back(formatExpr(terms[t].expr->lhs));
    for (size_t i = 0; i < related.size(); ++i) {
        auto& a = terms[related[i]];
        for (size_t j = i + 1; j < related.size(); ++j) {
            auto& b = terms[related[j]];
            if (!sameClass(a.type, b.type) || (isNumeric(a.type) && a.expr->name != b.expr->name && (a.type == SlotType::Coord || owner[i] != owner[j])))
                continue;
            relate(Atom::Same, related[i], table.values[related[i]], related[j], table.values[related[j]], a.cost + b.cost);
        }
        if (a.type == SlotType::Color)
            for (size_t s = 0; s < table.sceneColors.size(); ++s)
                relate(Atom::SameScene, related[i], table.values[related[i]], s, table.sceneValues[s], a.cost + table.sceneColors[s].cost);
    }
    table.atoms = out;
    return *out;
}

PredPtr atomPred(const CellTable& table, const Atom& a)
{
    auto v    = E::var(table.var);
    auto slot = [&](size_t s) { return E::get(v, table.schema[s].slot); };
    switch (a.kind) {
    case Atom::Is: return P::compare(CmpOp::Eq, table.terms[a.a].expr, E::litBool(a.value != 0));
    case Atom::Eq: return P::compare(CmpOp::Eq, table.terms[a.a].expr, E::litInt(a.value));
    case Atom::Ge: return P::compare(CmpOp::Ge, table.terms[a.a].expr, E::litInt(a.value));
    case Atom::Le: return P::compare(CmpOp::Le, table.terms[a.a].expr, E::litInt(a.value));
    case Atom::Ne: return P::compare(CmpOp::Ne, table.terms[a.a].expr, E::litInt(a.value));
    case Atom::Has: return P::has(v, table.schema[a.a].slot);
    case Atom::HasNot: return P::not_(P::has(v, table.schema[a.a].slot));
    case Atom::SameRef: return P::compare(CmpOp::Eq, slot(a.a), slot(a.b));
    case Atom::OtherRef: return P::compare(CmpOp::Ne, slot(a.a), slot(a.b));
    case Atom::Same: return P::compare(CmpOp::Eq, table.terms[a.a].expr, table.terms[a.b].expr);
    case Atom::Other: return P::compare(CmpOp::Ne, table.terms[a.a].expr, table.terms[a.b].expr);
    case Atom::SameScene: return P::compare(CmpOp::Eq, table.terms[a.a].expr, table.sceneColors[a.b].expr);
    case Atom::OtherScene: return P::compare(CmpOp::Ne, table.terms[a.a].expr, table.sceneColors[a.b].expr);
    }
    return nullptr;
}

std::vector<PredPtr> induceSelectors(const CellTable& table, const std::vector<size_t>& pos, const std::vector<size_t>& neg, int limit, bool rejectChance)
{
    if (pos.empty())
        return {};
    if (neg.empty())
        return { nullptr };
    auto& index  = atomsOf(table);
    size_t words = index.words;
    std::vector<uint64_t> yes(words), no(words);
    for (size_t i : pos)
        yes[i / 64] |= uint64_t { 1 } << (i % 64);
    for (size_t i : neg)
        no[i / 64] |= uint64_t { 1 } << (i % 64);
    struct Hit
    {
        const Atom* atom;
        std::vector<uint64_t> left;
        bool excludes = false;
    };
    std::vector<Hit> hits;
    double tested = 1 + static_cast<double>(index.atoms.size() - index.relational);
    for (size_t a = 0; a < index.atoms.size(); ++a) {
        const uint64_t* bits = index.bits.data() + a * words;
        bool covers          = true;
        for (size_t w = 0; w < words && covers; ++w)
            covers = !(yes[w] & ~bits[w]);
        if (!covers)
            continue;
        tested += a < index.relational;
        Hit hit { &index.atoms[a], std::vector<uint64_t>(words) };
        bool separates = false, any = false;
        for (size_t w = 0; w < words; ++w) {
            hit.left[w] = no[w] & bits[w];
            any         = any || hit.left[w];
            separates   = separates || hit.left[w] != no[w];
        }
        hit.excludes = !any;
        if (separates)
            hits.push_back(std::move(hit));
    }
    double n = static_cast<double>(pos.size() + neg.size()), k = static_cast<double>(pos.size());
    double evidence = rejectChance ? (std::lgamma(n + 1) - std::lgamma(k + 1) - std::lgamma(n - k + 1)) / std::log(2.0) : INFINITY;
    if (evidence <= std::log2(tested))
        return {};
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& x, const Hit& y) { return x.atom->cost < y.atom->cost; });
    std::map<std::vector<uint64_t>, int> kept;
    std::vector<std::pair<double, PredPtr>> cands;
    std::vector<const Hit*> partial;
    for (auto& h : hits) {
        int order = kept[h.left]++;
        if (h.excludes && order < 2)
            cands.emplace_back(h.atom->cost + 0.05 * order, atomPred(table, *h.atom));
        else if (!h.excludes && order == 0 && partial.size() < 32)
            partial.push_back(&h);
    }
    if (static_cast<int>(cands.size()) < limit && evidence > 2 * std::log2(tested) - 1)
        for (size_t i = 0; i < partial.size(); ++i)
            for (size_t j = i + 1; j < partial.size(); ++j) {
                bool disjoint = true;
                for (size_t w = 0; w < words && disjoint; ++w)
                    disjoint = !(partial[i]->left[w] & partial[j]->left[w]);
                if (disjoint)
                    cands.emplace_back(partial[i]->atom->cost + partial[j]->atom->cost + 0.3, P::and_(atomPred(table, *partial[i]->atom), atomPred(table, *partial[j]->atom)));
            }
    std::stable_sort(cands.begin(), cands.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<PredPtr> out;
    std::set<std::string> seen;
    for (auto& [_, p] : cands)
        if (seen.insert(formatPred(p)).second) {
            out.push_back(p);
            if (static_cast<int>(out.size()) >= limit)
                break;
        }
    return out;
}

std::vector<std::pair<PredPtr, std::vector<size_t>>> partialSelectors(const CellTable& table, const std::vector<size_t>& pos, const std::vector<size_t>& neg, int limit)
{
    std::vector<std::pair<PredPtr, std::vector<size_t>>> out;
    auto& index = atomsOf(table);
    std::vector<uint64_t> open(index.words), no(index.words);
    for (size_t i : pos)
        open[i / 64] |= uint64_t { 1 } << (i % 64);
    for (size_t i : neg)
        no[i / 64] |= uint64_t { 1 } << (i % 64);
    auto own = [&](const Atom& a) {
        std::vector<std::string> path;
        return a.kind == Atom::Eq && slotPath(table.terms[a.a].expr, table.var, path) && path == std::vector<std::string> { "color" };
    };
    while (static_cast<int>(out.size()) < limit) {
        size_t best = 0;
        int gain    = 0;
        for (size_t a = 0; a < index.atoms.size(); ++a) {
            const uint64_t* bits = index.bits.data() + a * index.words;
            int hits             = 0;
            bool clean           = true;
            for (size_t w = 0; w < index.words && clean; ++w) {
                clean = !(bits[w] & no[w]);
                hits += std::popcount(bits[w] & open[w]);
            }
            if (!clean || hits == 0 || hits < gain || (hits == gain && index.atoms[a].cost >= index.atoms[best].cost))
                continue;
            double n = static_cast<double>(neg.size() + static_cast<size_t>(hits)), k = hits;
            if (!own(index.atoms[a]) && (std::lgamma(n + 1) - std::lgamma(k + 1) - std::lgamma(n - k + 1)) / std::log(2.0) <= std::log2(1.0 + static_cast<double>(index.atoms.size())))
                continue;
            best = a;
            gain = hits;
        }
        if (!gain)
            break;
        const uint64_t* bits = index.bits.data() + best * index.words;
        std::vector<size_t> part;
        for (size_t i : pos)
            if (bits[i / 64] >> (i % 64) & 1)
                part.push_back(i);
        for (size_t w = 0; w < index.words; ++w)
            open[w] &= ~bits[w];
        out.emplace_back(atomPred(table, index.atoms[best]), std::move(part));
    }
    return out;
}

std::vector<CoverRule> orderedCover(const CellTable& table, const std::vector<std::vector<char>>& wrong, const std::vector<char>& changed, size_t support, size_t limit, bool rejectChance)
{
    using Mask   = std::vector<uint64_t>;
    auto& index  = atomsOf(table);
    size_t words = index.words, n = table.cells.size();
    auto maskOf = [&](auto&& holds) {
        Mask m(words);
        for (size_t i = 0; i < n; ++i)
            if (holds(i))
                m[i / 64] |= uint64_t { 1 } << (i % 64);
        return m;
    };
    std::vector<Mask> bad, demos;
    for (auto& w : wrong)
        bad.push_back(maskOf([&](size_t i) { return w[i] != 0; }));
    for (size_t d = 0, i = 0; i < n; ++d) {
        demos.push_back(maskOf([&](size_t k) { return table.cells[k].demo == d; }));
        while (i < n && table.cells[i].demo <= d)
            ++i;
    }
    Mask open = maskOf([](size_t) { return true; }), todo = maskOf([&](size_t i) { return changed[i] != 0; });
    const Mask all = open;
    std::vector<CoverRule> out;
    while (out.size() < limit) {
        struct
        {
            size_t source = 0, atom = SIZE_MAX;
            int gain    = 0;
            double cost = 0;
            PredPtr where;
            Mask bits;
        } best;
        for (size_t s = 0; s < bad.size(); ++s) {
            auto offer = [&](const uint64_t* bits, double cost) {
                int gain = 0;
                for (size_t w = 0; w < words; ++w) {
                    if (bits[w] & open[w] & bad[s][w])
                        return false;
                    gain += std::popcount(bits[w] & todo[w]);
                }
                if (gain == 0 || gain < best.gain || (gain == best.gain && cost >= best.cost))
                    return false;
                size_t seen = 0;
                for (auto& d : demos) {
                    uint64_t any = 0;
                    for (size_t w = 0; w < words; ++w)
                        any |= bits[w] & todo[w] & d[w];
                    seen += any != 0;
                }
                if (seen < support)
                    return false;
                if (rejectChance && bits != all.data()) {
                    int against = 0;
                    for (size_t w = 0; w < words; ++w)
                        against += std::popcount(open[w] & bad[s][w]);
                    double k = gain, m = gain + against;
                    if ((std::lgamma(m + 1) - std::lgamma(k + 1) - std::lgamma(m - k + 1)) / std::log(2.0) <= std::log2(1.0 + static_cast<double>(index.atoms.size() * bad.size())))
                        return false;
                }
                best.source = s;
                best.gain   = gain;
                best.cost   = cost;
                best.bits.assign(bits, bits + words);
                return true;
            };
            if (offer(all.data(), 0))
                best.atom = SIZE_MAX;
            for (size_t a = 0; a < index.atoms.size(); ++a)
                if (offer(index.bits.data() + a * words, index.atoms[a].cost))
                    best.atom = a;
        }
        if (!best.gain)
            break;
        out.push_back({ best.source, best.atom == SIZE_MAX ? nullptr : atomPred(table, index.atoms[best.atom]) });
        for (size_t w = 0; w < words; ++w) {
            open[w] &= ~best.bits[w];
            todo[w] &= ~best.bits[w];
        }
        if (std::all_of(todo.begin(), todo.end(), [](uint64_t w) { return !w; }))
            break;
    }
    return out;
}

std::vector<ExprPtr> solveCellValues(std::string_view type, const std::string& var, const std::vector<CellRef>& cells, const std::vector<int64_t>& goal, int limit, InductionStats* stats)
{
    std::vector<size_t> rows(cells.size());
    std::iota(rows.begin(), rows.end(), 0);
    return cells.empty() || cells.size() != goal.size() ? std::vector<ExprPtr> {} : solveCellValues(indexCells(type, var, cells), rows, goal, limit, stats);
}

std::vector<ExprPtr> solveCellValues(const CellTable& table, const std::vector<size_t>& rows, const std::vector<int64_t>& goal, int limit, InductionStats* stats)
{
    std::vector<ExprPtr> out;
    if (rows.empty() || rows.size() != goal.size())
        return out;
    if (stats)
        ++stats->obligations;
    std::set<std::string> seen;
    auto push = [&](ExprPtr e) {
        if (static_cast<int>(out.size()) < limit && seen.insert(formatExpr(e)).second)
            out.push_back(e);
    };
    if (std::all_of(goal.begin(), goal.end(), [&](int64_t g) { return g == goal.front(); }))
        push(E::litInt(goal.front()));
    auto& terms = table.terms;
    std::vector<CellRef> cells;
    for (size_t r : rows)
        cells.push_back(table.cells[r]);
    std::vector<std::vector<int64_t>> values(terms.size());
    std::vector<char> total(terms.size(), 1);
    for (size_t t = 0; t < terms.size(); ++t) {
        for (size_t r : rows) {
            values[t].push_back(table.values[t][r]);
            total[t] = total[t] && values[t].back() != kNoValue;
        }
        if (total[t] && values[t] == goal)
            push(terms[t].expr);
    }

    std::map<size_t, int64_t> perDemo;
    bool demoConstant = true;
    for (size_t i = 0; i < cells.size() && demoConstant; ++i) {
        auto [it, fresh] = perDemo.emplace(cells[i].demo, goal[i]);
        demoConstant     = fresh || it->second == goal[i];
    }
    if (demoConstant && perDemo.size() > 1) {
        std::vector<const CellArena*> byDemo;
        std::vector<int64_t> demoGoal;
        for (auto& [d, g] : perDemo) {
            auto it = std::find_if(cells.begin(), cells.end(), [&](const CellRef& c) { return c.demo == d; });
            byDemo.push_back(it->arena);
            demoGoal.push_back(g);
        }
        for (auto& st : sceneTerms(byDemo, QueryScope::ActiveScene))
            if (evaluateScenes(st, byDemo) == demoGoal)
                push(st.expr);
    }

    std::vector<size_t> ints;
    for (size_t t = 0; t < terms.size() && ints.size() < 16 && !(demoConstant && perDemo.size() > 1); ++t)
        if (isNumeric(terms[t].type) && terms[t].depth == 1 && total[t])
            ints.push_back(t);
    for (size_t a = 0; a < ints.size() && static_cast<int>(out.size()) < limit; ++a)
        for (size_t b = 0; b < ints.size(); ++b)
            for (auto op : { ArithOp::Add, ArithOp::Sub, ArithOp::Mul }) {
                if (a == b || (op != ArithOp::Sub && b < a))
                    continue;
                bool fits = true;
                for (size_t i = 0; i < goal.size() && fits; ++i) {
                    int64_t x = values[ints[a]][i], y = values[ints[b]][i];
                    fits      = (op == ArithOp::Add ? x + y : op == ArithOp::Sub ? x - y : x * y) == goal[i];
                }
                if (fits)
                    push(E::binary(op, terms[ints[a]].expr, terms[ints[b]].expr));
            }

    if ((out.empty() || (out.size() == 1 && out.front()->kind == ExprKind::LitInt)) && !(demoConstant && perDemo.size() > 1))
        for (auto& e : numericFromToolFinder(terms, values, goal, limit, stats))
            push(e);
    if (out.empty())
        recordResidual(stats, "Need<" + table.type + ".value>");
    else if (stats)
        ++stats->solved;
    return out;
}

std::vector<ExprPtr> solveSceneValues(const std::vector<const CellArena*>& scenes, const std::vector<int64_t>& goal, QueryScope emitScope, const std::vector<Box>* boxes, int limit, InductionStats* stats)
{
    std::vector<ExprPtr> out;
    if (scenes.empty() || scenes.size() != goal.size())
        return out;
    if (stats)
        ++stats->obligations;
    auto full = [&]() { return static_cast<int>(out.size()) >= limit; };
    auto terms = sceneTerms(scenes, emitScope);
    std::vector<std::vector<int64_t>> values;
    for (auto& t : terms)
        values.push_back(evaluateScenes(t, scenes));
    for (size_t t = 0; t < terms.size(); ++t)
        if (values[t] == goal) {
            out.push_back(terms[t].expr);
            break;
        }
    for (std::string type : { "Object", "Panel", "Pair", "Hole" }) {
        if (full() || static_cast<int>(out.size()) > 1)
            break;
        size_t before = out.size();
        auto schema   = discoverSchema(scenes, type);
        for (auto& sel : extremalSelectors(scenes, type, "_")) {
            for (auto& slot : schema) {
                if (slot.type != SlotType::Color && !isNumeric(slot.type))
                    continue;
                bool fits = true, single = true;
                for (size_t i = 0; i < scenes.size() && fits; ++i) {
                    int n = 0;
                    for (CellId c : scenes[i]->queryScoped(QueryScope::ActiveScene, type))
                        if (matchesCell(*scenes[i], sel, "_", c)) {
                            ++n;
                            fits = fits && valueOf(scenes[i]->get(c, slot.slot)) == goal[i];
                        }
                    fits   = fits && n > 0;
                    single = single && n == 1;
                }
                if (!fits)
                    continue;
                out.push_back(single ? E::get(E::unique(type, sel, emitScope), slot.slot) : E::uniqueValue({ type, sel, emitScope }, slot.slot));
                break;
            }
            if (out.size() > before)
                break;
        }
    }
    for (std::string type : { "Object", "Panel", "Pair", "Hole" })
        for (auto& slot : discoverSchema(scenes, type)) {
            if (!out.empty())
                break;
            if (slot.type != SlotType::Color && !isNumeric(slot.type))
                continue;
            for (int preferOutside : { 1, 0 }) {
                std::vector<CellRef> pos, neg;
                bool possible = true;
                for (size_t i = 0; i < scenes.size() && possible; ++i) {
                    auto& a = *scenes[i];
                    std::vector<CellId> hits;
                    for (CellId c : a.queryScoped(QueryScope::ActiveScene, type)) {
                        bool out = !boxes || outside((*boxes)[i], a.get(c, "left").asInt(-1), a.get(c, "top").asInt(-1));
                        if (valueOf(a.get(c, slot.slot)) == goal[i] && (!preferOutside || out))
                            hits.push_back(c);
                        else
                            neg.push_back({ &a, c, i });
                    }
                    possible = hits.size() == 1;
                    if (possible)
                        pos.push_back({ &a, hits.front(), i });
                }
                if (!possible)
                    continue;
                for (auto& sel : induceSelectors(type, "_", pos, neg, 2, stats)) {
                    bool unique = true;
                    for (auto* a : scenes) {
                        int n = 0;
                        for (CellId c : a->queryScoped(QueryScope::ActiveScene, type))
                            n += matchesCell(*a, sel, "_", c);
                        unique = unique && n == 1;
                    }
                    if (unique) {
                        out.push_back(E::get(E::unique(type, sel, emitScope), slot.slot));
                        break;
                    }
                }
                if (!out.empty())
                    break;
            }
        }
    if (out.empty())
        for (auto& e : numericFromToolFinder(terms, values, goal, 1, stats))
            out.push_back(e);
    if (out.empty())
        recordResidual(stats, "Need<Scene.value>");
    else if (stats)
        ++stats->solved;
    if (static_cast<int>(out.size()) > limit)
        out.resize(static_cast<size_t>(limit));
    return out;
}

std::vector<ExprPtr> solveSizes(const std::vector<const CellArena*>& scenes, const std::vector<int64_t>& goal, const std::string& axis, int limit, InductionStats* stats)
{
    if (scenes.empty() || scenes.size() != goal.size())
        return {};
    std::vector<std::pair<double, ExprPtr>> found;
    auto add      = [&](ExprPtr e, double prior = 0) { found.emplace_back(exprCostOf(e) + prior, e); };
    bool constant = std::all_of(goal.begin(), goal.end(), [&](int64_t g) { return g == goal.front(); });
    if (constant)
        add(E::litInt(goal.front()));
    std::vector<std::pair<ExprPtr, std::vector<int64_t>>> sizes;
    for (auto& t : sceneTerms(scenes, QueryScope::ActiveScene))
        if (isNumeric(t.type) && (!constant || (t.expr->kind == ExprKind::GetSlot && t.expr->name == axis)))
            sizes.emplace_back(t.expr, evaluateScenes(t, scenes));
    auto fits = [&](auto f) {
        for (size_t i = 0; i < goal.size(); ++i)
            if (f(i) != goal[i])
                return false;
        return true;
    };
    for (auto& [e, v] : sizes) {
        if (std::find(v.begin(), v.end(), kNoValue) != v.end())
            continue;
        int64_t g = goal.front(), x = v.front();
        double prior = e->kind != ExprKind::GetSlot ? 2 : e->name == axis ? 0 : 0.5;
        if (v == goal)
            add(e, prior);
        else if (x > 0 && g > x && g % x == 0 && fits([&](size_t i) { return v[i] * (g / x); }))
            add(E::binary(ArithOp::Mul, e, E::litInt(g / x)), prior);
        else if (g > 0 && x > g && x % g == 0 && fits([&](size_t i) { return v[i] % (x / g) ? -1 : v[i] / (x / g); }))
            add(E::binary(ArithOp::Div, e, E::litInt(x / g)), prior);
        else if (fits([&](size_t i) { return v[i] + g - x; }))
            add(g > x ? E::binary(ArithOp::Add, e, E::litInt(g - x)) : E::binary(ArithOp::Sub, e, E::litInt(x - g)), prior);
    }
    if (found.empty())
        for (auto& e : solveSceneValues(scenes, goal, QueryScope::ActiveScene, nullptr, limit, stats))
            add(e);
    if (found.empty())
        for (size_t a = 0; a < sizes.size(); ++a)
            for (size_t b = 0; b < sizes.size(); ++b)
                for (auto op : { ArithOp::Add, ArithOp::Sub, ArithOp::Mul }) {
                    if (a == b || (op != ArithOp::Sub && b < a))
                        continue;
                    auto &x = sizes[a].second, &y = sizes[b].second;
                    if (fits([&](size_t i) { return x[i] == kNoValue || y[i] == kNoValue ? -1 : op == ArithOp::Add ? x[i] + y[i] : op == ArithOp::Sub ? x[i] - y[i] : x[i] * y[i]; }))
                        add(E::binary(op, sizes[a].first, sizes[b].first));
                }
    std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<ExprPtr> out;
    for (auto& [_, e] : found)
        if (static_cast<int>(out.size()) < limit)
            out.push_back(e);
    return out;
}

std::optional<ExprPtr> solveSceneValue(const std::vector<const CellArena*>& scenes, const std::vector<int64_t>& goal, QueryScope emitScope, const std::vector<Box>* boxes, InductionStats* stats)
{
    auto all = solveSceneValues(scenes, goal, emitScope, boxes, 1, stats);
    return all.empty() ? std::nullopt : std::optional<ExprPtr>(all.front());
}

OpPtr MapSource::builder() const
{
    auto src = E::var("_");
    return OpNode::forEach("_", { type, filter }, OpNode::mapSet(E::get(E::env(), "map0"), E::get(src, key), E::get(src, value)));
}

ExprPtr MapSource::lookup(ExprPtr keyExpr, QueryScope scope) const
{
    auto match = P::compare(CmpOp::Eq, E::get(E::var("_"), key), keyExpr);
    return E::uniqueValue({ type, filter ? P::and_(filter, match) : match, scope }, value);
}

std::vector<MapSource> mapSourceCatalog(const std::vector<const CellArena*>& scenes, const std::vector<Box>* boxes)
{
    std::vector<MapSource> out;
    for (std::string type : { "Pair", "Object", "Hole", "Panel" }) {
        if (std::any_of(scenes.begin(), scenes.end(), [&](const CellArena* a) { return a->queryScoped(QueryScope::ActiveScene, type).empty(); }))
            continue;
        auto schema = discoverSchema(scenes, type);
        std::vector<PredPtr> filters { nullptr };
        if (boxes) {
            std::vector<CellRef> pos, neg;
            for (size_t i = 0; i < scenes.size(); ++i)
                for (CellId c : scenes[i]->queryScoped(QueryScope::ActiveScene, type)) {
                    bool out = outside((*boxes)[i], scenes[i]->get(c, "left").asInt(-1), scenes[i]->get(c, "top").asInt(-1));
                    (out ? pos : neg).push_back({ scenes[i], c, i });
                }
            if (!pos.empty() && !neg.empty())
                for (auto& f : induceSelectors(type, "_", pos, neg, 2))
                    if (f)
                        filters.push_back(f);
        }
        for (auto& filter : filters)
            for (auto& key : schema) {
                if (key.type != SlotType::Color && key.type != SlotType::Nominal && key.type != SlotType::Int)
                    continue;
                for (auto& value : schema) {
                    if (value.type != SlotType::Color || value.slot == key.slot)
                        continue;
                    MapSource src { type, key.slot, value.slot, filter, 0, {} };
                    bool ok = true, identity = true;
                    for (size_t i = 0; i < scenes.size() && ok; ++i) {
                        std::map<int64_t, int64_t> m;
                        for (CellId c : scenes[i]->queryScoped(QueryScope::ActiveScene, type)) {
                            if (filter && !matchesCell(*scenes[i], filter, "_", c))
                                continue;
                            int64_t k = valueOf(scenes[i]->get(c, key.slot)), v = valueOf(scenes[i]->get(c, value.slot));
                            if (k == kNoValue || v == kNoValue)
                                continue;
                            auto [it, fresh] = m.emplace(k, v);
                            ok               = fresh || it->second == v;
                            identity         = identity && k == v;
                        }
                        ok = ok && !m.empty();
                        src.maps.push_back(std::move(m));
                    }
                    if (!ok || identity)
                        continue;
                    src.cost = 1.0 + predCostOf(filter) + (type == "Pair" ? 0.0 : 0.4);
                    out.push_back(std::move(src));
                }
            }
    }
    std::stable_sort(out.begin(), out.end(), [](const MapSource& a, const MapSource& b) { return a.cost < b.cost; });
    return out;
}

std::vector<MapSource> solveMapSources(const std::vector<const CellArena*>& scenes, const std::vector<std::map<int64_t, int64_t>>& required, const std::vector<Box>* boxes, InductionStats* stats)
{
    std::vector<MapSource> out;
    if (stats)
        ++stats->obligations;
    for (auto& src : mapSourceCatalog(scenes, boxes)) {
        bool covers = true;
        for (size_t i = 0; i < required.size() && covers; ++i)
            for (auto& [k, v] : required[i]) {
                auto it = src.maps[i].find(k);
                covers  = covers && it != src.maps[i].end() && it->second == v;
            }
        if (covers)
            out.push_back(src);
    }
    if (out.empty())
        recordResidual(stats, "Need<Map>");
    else if (stats)
        ++stats->solved;
    return out;
}

std::vector<KeyTerm> functionalKeys(std::string_view type, const std::string& var, const std::vector<CellRef>& cells, const std::vector<int64_t>& goal, size_t demos, int limit)
{
    std::vector<KeyTerm> out;
    auto scenes = arenasOf(cells);
    Evaluator ev;
    std::set<std::vector<std::map<int64_t, int64_t>>> seen;
    for (auto& t : cellTerms(scenes, type, var)) {
        if (t.type == SlotType::Bool || static_cast<int>(out.size()) >= limit)
            continue;
        KeyTerm key { t, std::vector<std::map<int64_t, int64_t>>(demos), {}, true };
        bool ok = true, identity = true;
        auto keys = column(ev, t.expr, cells, var);
        for (size_t i = 0; i < cells.size() && ok; ++i) {
            int64_t k = keys[i];
            ok        = k != kNoValue;
            identity  = identity && k == goal[i];
            if (!ok)
                break;
            auto [it, fresh] = key.required[cells[i].demo].emplace(k, goal[i]);
            ok               = fresh || it->second == goal[i];
            auto [mt, mfresh] = key.merged.emplace(k, goal[i]);
            key.constant      = key.constant && (mfresh || mt->second == goal[i]);
        }
        if (!ok || identity || !seen.insert(key.required).second)
            continue;
        out.push_back(std::move(key));
    }
    return out;
}

OpPtr literalTable(const std::map<int64_t, int64_t>& table)
{
    std::vector<OpPtr> steps;
    for (auto& [k, v] : table)
        steps.push_back(OpNode::mapSet(E::get(E::env(), "map0"), E::litInt(k), E::litInt(v)));
    return steps.size() == 1 ? steps.front() : OpNode::seq(std::move(steps));
}

std::vector<NumericRelation> pairRelations(int64_t x, int64_t y)
{
    static thread_local std::unique_ptr<World> world;
    static thread_local std::map<std::pair<int64_t, int64_t>, std::vector<NumericRelation>> memo;
    if (auto it = memo.find({ x, y }); it != memo.end())
        return it->second;
    std::vector<NumericRelation> out;
    try {
        if (!world)
            world = std::make_unique<World>([]() { spdlog::apply_all([](std::shared_ptr<spdlog::logger> l) { l->set_level(spdlog::level::off); }); });
        World& w = *world;
        auto& from = w.pools.numbers.get(static_cast<int>(x));
        auto& to   = w.pools.numbers.get(static_cast<int>(y));
        for (CellI& kv : w.stdLib().toolFinder().findConversionTools(from, to)) {
            std::vector<std::string> tokens;
            for (CellI& part : kv[w.id.key])
                tokens.push_back(part.label());
            auto opIt = std::find_if(tokens.begin(), tokens.end(), [](const std::string& t) { return t.starts_with("op::"); });
            auto lhs  = std::find(tokens.begin(), tokens.end(), "lhs");
            auto rhs  = std::find(tokens.begin(), tokens.end(), "rhs");
            if (opIt == tokens.end() || lhs == tokens.end() || rhs == tokens.end() || rhs < lhs)
                continue;
            std::vector<std::string> left(lhs + 1, rhs), right(rhs + 1, tokens.end());
            auto isVariable = [](const std::vector<std::string>& side) { return side.size() == 2 && side[1] == "variable"; };
            auto number     = [](const std::vector<std::string>& side) -> std::optional<int64_t> {
                if (side.size() != 1)
                    return std::nullopt;
                try {
                    size_t used = 0;
                    int64_t v   = std::stoll(side.front(), &used);
                    return used == side.front().size() ? std::optional<int64_t>(v) : std::nullopt;
                } catch (...) {
                    return std::nullopt;
                }
            };
            NumericRelation r;
            std::string op = opIt->substr(4);
            if (op == "Add") r.op = ArithOp::Add;
            else if (op == "Subtract") r.op = ArithOp::Sub;
            else if (op == "Multiply") r.op = ArithOp::Mul;
            else if (op == "Divide") r.op = ArithOp::Div;
            else continue;
            if (isVariable(left) && number(right)) {
                r.constant = *number(right);
            } else if (isVariable(right) && number(left)) {
                r.constant      = *number(left);
                r.constantFirst = true;
            } else {
                continue;
            }
            bool trivial = (r.op == ArithOp::Mul || r.op == ArithOp::Div) && r.constant == 1;
            if (!trivial && std::none_of(out.begin(), out.end(), [&](const NumericRelation& o) { return o.op == r.op && o.constant == r.constant && o.constantFirst == r.constantFirst; }))
                out.push_back(r);
        }
    } catch (...) {
    }
    memo.emplace(std::make_pair(x, y), out);
    return out;
}

std::vector<NumericRelation> toolFinderRelations(const std::vector<std::pair<int64_t, int64_t>>& pairs)
{
    std::vector<NumericRelation> out;
    if (pairs.empty())
        return out;
    for (auto& r : pairRelations(pairs.front().first, pairs.front().second))
        if (std::all_of(pairs.begin(), pairs.end(), [&](auto& p) {
                auto got = applyRelation(r, p.first);
                return got && *got == p.second;
            }))
            out.push_back(r);
    return out;
}

} // namespace infocell::cells::graph
