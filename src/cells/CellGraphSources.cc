#include "CellGraphSources.h"

#include <algorithm>
#include <array>
#include <climits>
#include <map>
#include <numeric>
#include <set>
#include <unordered_map>

namespace infocell::cells::graph {

using CellSample = CellRef;
using E          = ExprNode;
using P          = PredNode;
using O          = OpNode;

std::vector<const CellArena*> arenaPointers(const Scenes& scenes)
{
    std::vector<const CellArena*> out;
    for (auto& a : scenes)
        out.push_back(&a);
    return out;
}

std::vector<Box> toBoxes(const std::vector<CropBox>& boxes)
{
    std::vector<Box> out;
    for (auto& b : boxes)
        out.push_back({ b.l, b.t, b.r, b.b });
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

namespace {

OpPtr paint(const std::string& type, PredPtr sel, ExprPtr value)
{
    auto op          = O::forEach("x", { type, std::move(sel) }, O::set(E::var("x"), "color", std::move(value)));
    op->refreshScene = true;
    return op;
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
    for (auto& src : solveMapSources(arenaPointers(inArenas), reqMaps, cropBoxes ? &boxes : nullptr, &tel.induction)) {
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

struct Rows
{
    std::vector<CellRef> cells;
    std::vector<int64_t> now, goal;
    std::vector<char> mixed;
    CellTable table;

    static constexpr int64_t kFree = -1;
    size_t size() const { return cells.size(); }
    bool wrong(size_t i, int64_t value) const { return mixed[i] || (goal[i] != kFree && goal[i] != value); }
    bool changed(size_t i) const { return !mixed[i] && goal[i] != kFree && goal[i] != now[i]; }
    void add(const CellRef& cell, int64_t color, int64_t want, bool conflict)
    {
        cells.push_back(cell);
        now.push_back(color);
        goal.push_back(want);
        mixed.push_back(conflict);
    }
};

struct KeyHash
{
    size_t operator()(const std::vector<int64_t>& key) const
    {
        uint64_t h = 1469598103934665603ULL;
        for (int64_t v : key)
            h = (h ^ static_cast<uint64_t>(v)) * 1099511628211ULL;
        return static_cast<size_t>(h ^ (h >> 32));
    }
};

Rows pixelRows(const Scenes& seen, const Island& node, InductionStats* stats, const std::set<std::string>* slots = nullptr)
{
    Rows rows;
    auto schema = discoverSchema(arenaPointers(seen), "Pixel");
    for (size_t i = 0; i < seen.size(); ++i) {
        auto& a = seen[i];
        std::vector<SlotId> ids;
        for (auto& s : schema)
            if (!slots || slots->contains(s.slot))
                ids.push_back(a.findSlot(s.slot));
        std::unordered_map<std::vector<int64_t>, size_t, KeyHash> index;
        auto pixels = a.get(a.activeScene(), "pixels").items;
        int width   = gridW(node.goals[i]);
        if (static_cast<int>(pixels.size()) != width * gridH(node.goals[i]))
            return {};
        SlotId color = a.findSlot("color");
        for (size_t j = 0; j < pixels.size(); ++j) {
            int goal = node.goals[i][j / width][j % width];
            if (goal < 0)
                continue;
            int64_t now = node.scenes[i].get(pixels[j], color).asInt();
            std::vector<int64_t> key { now };
            for (auto s : ids) {
                Val v = a.get(pixels[j], s);
                key.push_back(v.isEmpty() ? kNoValue : v.kind == ValKind::Ref ? static_cast<int64_t>(v.asRef()) : v.num);
            }
            auto [it, fresh] = index.emplace(std::move(key), rows.size());
            if (fresh)
                rows.add({ &a, pixels[j], i }, now, goal, false);
            else if (rows.goal[it->second] != goal)
                rows.mixed[it->second] = true;
        }
    }
    rows.table = indexCells("Pixel", "x", rows.cells, stats, slots);
    return rows;
}

Rows partRows(const std::string& type, const Island& node, InductionStats* stats)
{
    Rows rows;
    for (size_t i = 0; i < node.scenes.size(); ++i) {
        auto& a = node.scenes[i];
        for (auto id : a.inScene(a.activeScene(), type)) {
            int64_t goal  = Rows::kFree;
            bool conflict = false, touched = false;
            for (auto px : a.get(id, "pixels").items) {
                int c = node.goals[i][a.get(px, "y").asInt()][a.get(px, "x").asInt()];
                if (c < 0)
                    continue;
                conflict = conflict || (goal >= 0 && c != goal);
                touched  = touched || c != a.get(px, "color").asInt();
                goal     = c;
            }
            rows.add({ &a, id, i }, touched ? Rows::kFree : goal, goal, conflict);
        }
    }
    if (rows.size())
        rows.table = indexCells(type, "x", rows.cells, stats);
    return rows;
}

struct Board
{
    const SearchContext& ctx;
    const Island& node;
    InductionStats* stats = nullptr;
    size_t support        = 1;
    std::map<std::string, Rows> tables;

    Board(const SearchContext& c, const Island& n) : ctx(c), node(n), stats(&c.tel.induction), support(std::min<size_t>(2, n.scenes.size())) { }

    const Rows& rows(const std::string& type)
    {
        auto it = tables.find(type);
        if (it == tables.end())
            it = tables.emplace(type, type == "Pixel" ? pixelRows(node.scenes, node, stats) : partRows(type, node, stats)).first;
        return it->second;
    }

    std::vector<PredPtr> select(const std::string& type, const std::vector<CellRef>& pos, const std::vector<CellRef>& neg, int limit)
    {
        auto& all = rows(type).cells;
        auto find = [&](const std::vector<CellRef>& cells) {
            std::vector<size_t> out;
            for (auto& c : cells)
                out.push_back(static_cast<size_t>(std::find_if(all.begin(), all.end(), [&](const CellRef& o) { return o.id == c.id && o.arena == c.arena; }) - all.begin()));
            return out;
        };
        return induceSelectors(rows(type).table, find(pos), find(neg), limit);
    }

    std::vector<ExprPtr> sceneValues(const Scenes& scenes, const std::vector<CropBox>& cropBoxes, const std::vector<int64_t>& goal, QueryScope scope, int limit = 2) const
    {
        auto boxes = toBoxes(cropBoxes);
        return solveSceneValues(arenaPointers(scenes), goal, scope, &boxes, limit, stats);
    }
};

void explainColors(Board& board, const std::string& type, const Emit& emit)
{
    auto& node = board.node;
    auto& ctx  = board.ctx;
    auto& rows = board.rows(type);
    bool pixel = type == "Pixel";
    std::vector<size_t> changed;
    std::vector<int64_t> goals;
    std::set<int64_t> colors;
    for (size_t i = 0; i < rows.size(); ++i)
        if (rows.changed(i)) {
            changed.push_back(i);
            goals.push_back(rows.goal[i]);
            colors.insert(rows.goal[i]);
        }
    if (changed.empty())
        return;

    auto x    = E::var("x");
    auto wide = [&](const std::vector<size_t>& part) {
        std::set<size_t> demos;
        for (size_t i : part)
            demos.insert(rows.cells[i].demo);
        return demos.size() >= board.support;
    };
    std::vector<ExprPtr> sources;
    std::vector<std::vector<char>> wrongs;
    std::set<std::pair<std::vector<size_t>, std::vector<size_t>>> seen;
    auto cover = [&](const std::vector<ExprPtr>& values, const std::vector<int64_t>& column, int limit) -> std::vector<PredPtr> {
        std::vector<size_t> pos, neg;
        std::vector<char> wrong;
        for (size_t i = 0; i < rows.size(); ++i) {
            wrong.push_back(rows.wrong(i, column[i]));
            if (wrong.back())
                neg.push_back(i);
            else if (rows.changed(i))
                pos.push_back(i);
        }
        if (values.empty() || !wide(pos) || !seen.emplace(pos, neg).second)
            return {};
        sources.push_back(values.front());
        wrongs.push_back(std::move(wrong));
        auto sels = induceSelectors(rows.table, pos, neg, limit, pixel || (pos.size() < changed.size() && values.front()->kind != ExprKind::LitInt));
        for (auto& value : values)
            for (auto& sel : sels)
                emit(nullptr, paint(type, sel, value));
        if (sels.empty())
            for (auto& [sel, part] : partialSelectors(rows.table, pos, neg, 2))
                if (wide(part))
                    emit(nullptr, paint(type, sel, values.front()));
        return sels;
    };
    auto combine = [&]() {
        std::vector<char> moved;
        for (size_t i = 0; i < rows.size(); ++i)
            moved.push_back(rows.changed(i));
        auto list = orderedCover(rows.table, wrongs, moved, board.support, 5, pixel);
        if (list.size() < 2)
            return;
        OpPtr chain;
        for (auto rule = list.rbegin(); rule != list.rend(); ++rule) {
            auto set = O::set(x, "color", sources[rule->source]);
            chain    = rule->where ? O::if_(rule->where, set, chain) : set;
        }
        auto op          = O::forEach("x", { type, nullptr }, chain);
        op->refreshScene = true;
        emit(nullptr, op);
    };

    if (colors.size() <= 6)
        for (int64_t c : colors)
            cover({ E::litInt(c) }, std::vector<int64_t>(rows.size(), c), colors.size() == 1 ? 3 : 2);
    if (colors.size() < 2)
        return combine();

    for (auto& value : solveCellValues(rows.table, changed, goals, 2, board.stats)) {
        if (value->kind == ExprKind::LitInt)
            continue;
        std::vector<int64_t> column;
        for (auto& c : rows.cells)
            column.push_back(evaluateExpr(*c.arena, value, "x", c.id).asInt(kNoValue));
        cover({ value }, column, 2);
    }
    std::vector<std::tuple<size_t, double, ExprPtr, const std::vector<int64_t>*>> offers;
    auto offer = [&](const Term& term, const std::vector<int64_t>& column) {
        size_t right = 0;
        for (size_t k = 0; k < changed.size(); ++k)
            right += column[changed[k]] == goals[k];
        if (right)
            offers.emplace_back(right, term.cost, term.expr, &column);
    };
    for (size_t t = 0; t < rows.table.terms.size(); ++t)
        if (rows.table.terms[t].type == SlotType::Color)
            offer(rows.table.terms[t], rows.table.values[t]);
    for (size_t s = 0; s < rows.table.sceneColors.size(); ++s)
        offer(rows.table.sceneColors[s], rows.table.sceneValues[s]);
    std::stable_sort(offers.begin(), offers.end(), [](auto& a, auto& b) { return std::get<0>(a) != std::get<0>(b) ? std::get<0>(a) > std::get<0>(b) : std::get<1>(a) < std::get<1>(b); });
    if (offers.size() > 24)
        offers.resize(24);
    for (auto& [_, cost, value, column] : offers)
        cover({ value }, *column, 1);
    combine();
    if (pixel)
        return;

    std::vector<int64_t> scalar(ctx.train.size(), kNoValue);
    bool uniform = true;
    for (size_t i : changed) {
        auto& s = scalar[rows.cells[i].demo];
        uniform = uniform && (s == kNoValue || s == rows.goal[i]);
        s       = rows.goal[i];
    }
    if (uniform && std::find(scalar.begin(), scalar.end(), kNoValue) == scalar.end()) {
        auto values = board.sceneValues(node.scenes, std::vector<CropBox>(ctx.train.size()), scalar, QueryScope::ActiveScene);
        auto reg    = E::get(E::env(), "reg0");
        if (node.prefix)
            values.push_back(reg);
        std::vector<int64_t> column;
        std::vector<size_t> pos, neg;
        for (size_t i = 0; i < rows.size(); ++i) {
            column.push_back(scalar[rows.cells[i].demo]);
            if (rows.wrong(i, column.back()))
                neg.push_back(i);
            else if (rows.changed(i))
                pos.push_back(i);
        }
        auto sels = induceSelectors(rows.table, pos, neg, 3);
        for (auto& value : values)
            for (auto& sel : sels)
                emit(nullptr, paint(type, sel, value));
        if (!sels.empty() && node.frame && !node.prefix && (ctx.caps.allowOriginalInputScope || ctx.caps.allowDemandBindings)) {
            bool direct = ctx.caps.allowOriginalInputScope;
            ++ctx.tel.producerAttempts;
            for (auto& value : board.sceneValues(ctx.inputs, node.boxes, scalar, direct ? QueryScope::OriginalInput : QueryScope::ActiveScene))
                for (auto& sel : sels)
                    emit(direct ? nullptr : O::set(E::env(), "reg0", value), paint(type, sel, direct ? value : reg));
        }
    }
    if (type != "Object")
        return;
    std::vector<CellRef> pos;
    for (size_t i : changed)
        pos.push_back(rows.cells[i]);
    auto map = E::get(E::env(), "map0");
    for (auto& key : functionalKeys(type, "x", pos, goals, ctx.train.size(), 6)) {
        auto k     = key.term.expr;
        auto apply = paint(type, P::mapHas(map, k), E::mapGet(map, k));
        if (node.prefix) {
            if (node.scenes.front().has(node.scenes.front().env(), "map0"))
                emit(nullptr, apply);
            continue;
        }
        if (key.constant && key.merged.size() <= 10)
            emit(nullptr, combineSteps({ literalTable(key.merged), apply }));
        if (!node.frame) {
            if (!node.pending)
                for (auto& b : abduceMapBuilders(node.scenes, nullptr, key.required, ctx.tel, 1))
                    emit(nullptr, combineSteps({ b, apply }));
            continue;
        }
        if (ctx.caps.allowOriginalInputScope) {
            auto boxes = toBoxes(node.boxes);
            auto found = solveMapSources(arenaPointers(ctx.inputs), key.required, &boxes, board.stats);
            std::vector<size_t> rest;
            for (size_t i = 0; i < rows.size(); ++i)
                if (!rows.changed(i) && (rows.mixed[i] || rows.goal[i] != Rows::kFree))
                    rest.push_back(i);
            if (!found.empty())
                for (auto& sel : induceSelectors(rows.table, changed, rest, 3))
                    emit(nullptr, paint(type, sel, found.front().lookup(k, QueryScope::OriginalInput)));
        }
        if (ctx.caps.allowDemandBindings)
            for (auto& b : abduceMapBuilders(ctx.inputs, &node.boxes, key.required, ctx.tel))
                emit(b, apply);
    }
}

void explainGrowth(Board& board, const Emit& emit)
{
    static const std::array<std::string, 8> neighbors { "leftColor", "rightColor", "upColor", "downColor", "upLeftColor", "upRightColor", "downLeftColor", "downRightColor" };
    auto& node   = board.node;
    auto& ctx    = board.ctx;
    size_t demos = node.scenes.size();
    std::vector<std::vector<CellId>> pixels(demos);
    std::map<std::pair<int, int>, std::set<size_t>> writes;
    Scenes finished = node.scenes;
    for (size_t i = 0; i < demos; ++i) {
        auto& a   = node.scenes[i];
        pixels[i] = a.get(a.activeScene(), "pixels").items;
        int width = gridW(node.goals[i]);
        if (static_cast<int>(pixels[i].size()) != width * gridH(node.goals[i]))
            return;
        finished[i].has(pixels[i].front(), "seenLeft");
        for (size_t j = 0; j < pixels[i].size(); ++j) {
            int from = static_cast<int>(a.get(pixels[i][j], "color").asInt()), to = node.goals[i][j / width][j % width];
            if (to < 0 || to == from)
                continue;
            writes[{ from, to }].insert(i);
            finished[i].set(pixels[i][j], "color", Val::makeInt(to));
        }
    }
    std::erase_if(writes, [&](auto& w) { return w.second.size() < board.support; });
    if (writes.empty() || writes.size() > 4)
        return;
    std::set<std::string> usable(neighbors.begin(), neighbors.end());
    for (auto& s : discoverSchema(arenaPointers(finished), "Pixel"))
        if (s.type == SlotType::Ref && s.slot != "owner")
            usable.insert(s.slot);
    auto rows = pixelRows(finished, node, board.stats, &usable);

    auto x = E::var("x");
    for (auto& [write, where] : writes) {
        auto [from, to] = write;
        std::vector<std::pair<double, PredPtr>> clauses;
        for (auto& side : neighbors) {
            std::map<int64_t, std::pair<std::vector<size_t>, std::vector<size_t>>> byColor;
            for (size_t i = 0; i < rows.size(); ++i)
                if (rows.now[i] == from)
                    if (Val v = rows.cells[i].arena->get(rows.cells[i].id, side); !v.isEmpty() && v.num != from)
                        (rows.goal[i] == to && !rows.mixed[i] ? byColor[v.num].first : byColor[v.num].second).push_back(i);
            for (auto& [color, split] : byColor) {
                std::set<size_t> support;
                for (size_t i : split.first)
                    support.insert(rows.cells[i].demo);
                if (support.size() < board.support)
                    continue;
                for (auto& extra : induceSelectors(rows.table, split.first, split.second, 2, true)) {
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
                if (!executeProgram(a, { op, ctx.mode, ctx.bg }))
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

void explainMotion(Board& board, const Emit& emit)
{
    auto& node    = board.node;
    auto& targets = board.ctx.targets;
    auto& caps    = board.ctx.caps;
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
        auto o    = E::var("x");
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
        for (auto sel : board.select("Object", pos, neg, 2))
            emit(bind, O::forEach("x", { "Object", sel }, act, { OrderKind::Sequential, "" }));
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
    if (moving.size() >= 2) {
        std::vector<size_t> rows;
        std::vector<CellSample> pos;
        std::vector<int64_t> wantX, wantY;
        for (auto& [sample, matches] : candidates)
            if (matches.size() == 1) {
                rows.push_back(static_cast<size_t>(std::find_if(all.begin(), all.end(), [&](auto& c) { return c.id == sample.id && c.arena == sample.arena; }) - all.begin()));
                pos.push_back(sample);
                wantX.push_back(matches.begin()->first);
                wantY.push_back(matches.begin()->second);
            }
        auto docks = [&](const char* slot, const std::vector<int64_t>& want) {
            for (size_t k = 0; k < pos.size(); ++k)
                if (pos[k].arena->get(pos[k].id, slot).asInt(kNoValue) != want[k])
                    return false;
            return !pos.empty();
        };
        if (docks("dockDx", wantX) && docks("dockDy", wantY))
            send(pos, E::get(E::var("x"), "dockDx"), E::get(E::var("x"), "dockDy"), false, EdgePolicy::Stop, false, nullptr);
        if (groups.size() > 1) {
            auto table = indexCells("Object", "x", all, board.stats);
            auto xs = solveCellValues(table, rows, wantX, 1, board.stats), ys = solveCellValues(table, rows, wantY, 1, board.stats);
            if (!xs.empty() && !ys.empty() && (xs.front()->kind != ExprKind::LitInt || ys.front()->kind != ExprKind::LitInt))
                send(pos, xs.front(), ys.front(), false, EdgePolicy::Stop, false, nullptr);
        }
    }
    if (unique && node.frame && !node.prefix && caps.allowDemandBindings) {
        auto resolve = [&](const std::vector<int64_t>& vs) -> ExprPtr {
            if (std::all_of(vs.begin(), vs.end(), [&](auto v) { return v == vs.front(); }))
                return E::litInt(vs.front());
            auto found = board.sceneValues(board.ctx.inputs, node.boxes, vs, QueryScope::ActiveScene, 1);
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

void explainStamps(Board& board, const Emit& emit)
{
    auto& node   = board.node;
    auto& inputs = board.ctx.inputs;
    auto& caps   = board.ctx.caps;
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
    auto selsT    = induceSelectors("Object", "t", pos, neg, 3, board.stats);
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
            for (auto sel : induceSelectors("Object", "_", pos, neg, 3, board.stats)) {
                auto bind = O::set(E::env(), "reg0", E::unique("Object", sel));
                for (int c : common)
                    emit(bind, O::stampAtAnchor(E::get(E::env(), "reg0"), E::litInt(c)));
            }
        }
    }
}

void explainFills(Board& board, const Emit& emit)
{
    auto& node = board.node;
    std::set<int64_t> walls { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    for (size_t i = 0; i < node.scenes.size(); ++i) {
        if (node.delta[i].pxErr == 0)
            continue;
        auto& a = node.scenes[i];
        std::set<int64_t> present;
        for (auto px : a.get(a.activeScene(), "pixels").items)
            present.insert(a.get(px, "color").asInt());
        std::erase_if(walls, [&](int64_t c) { return c == board.ctx.bg || !present.contains(c); });
    }
    for (auto wall : walls)
        for (bool enclosed : { true, false })
            emit(nullptr, O::fillRegionFromSeed(P::compare(CmpOp::Eq, E::get(E::var("_"), "color"), E::litInt(wall)), enclosed));
}

} // namespace

void explain(const SearchContext& ctx, const Island& node, const Emit& emit)
{
    Board board(ctx, node);
    for (std::string type : { "Object", "Hole", "Pixel" })
        explainColors(board, type, emit);
    if (node.pending)
        return;
    explainGrowth(board, emit);
    if (ctx.caps.allowTemplateBindings && node.frame && (ctx.mode == ParseMode::Multi8 || ctx.mode == ParseMode::Figs8))
        explainStamps(board, emit);
    if (node.prefix && !node.tail)
        return;
    explainMotion(board, emit);
    if (ctx.mode == ParseMode::Parts4 && std::all_of(node.delta.begin(), node.delta.end(), [](const auto& d) { return d.backgroundOnly; }))
        explainFills(board, emit);
}

} // namespace infocell::cells::graph
