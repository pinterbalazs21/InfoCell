#include "LoopCommands.h"
#include "LoopCompose.h"
#include "LoopCorrespondence.h"
#include "LoopInduction.h"
#include "LoopDimensions.h"
#include "LoopEmerge.h"
#include "LoopFeatures.h"
#include "LoopObjects.h"
#include "LoopRelational.h"
#include "LoopScript.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include <CLI/CLI.hpp>
#include <nlohmann/json.hpp>

#include "arc/ProgramSearch.h"
#include "cells/Compiler.h"
#include "cells/Library.h"
#include "cells/ToolFinder.h"
#include "cells/World.h"
#include "util/Log.h"

namespace infocell {
namespace cli {

using namespace infocell::cells;

namespace {

using Grid    = std::vector<std::vector<int>>;
using Pairs   = std::vector<std::pair<Grid, Grid>>;
using Key     = std::array<int, 2>;
using Groups  = std::map<Key, std::set<int>>;
using SetPair = std::pair<std::set<int>, std::set<int>>;
using Tool    = ToolFinder::ElementTool;

const char* kSlots[]   = { "x", "y", "color" };
const char* kGetters[] = { "width", "height" };

void silenceLoggers()
{
    spdlog::apply_all([](std::shared_ptr<spdlog::logger> l) { l->set_level(spdlog::level::off); });
}

int height(const Grid& g) { return static_cast<int>(g.size()); }
int width(const Grid& g) { return static_cast<int>(g[0].size()); }
int getter(const Grid& g, int which) { return which == 0 ? width(g) : height(g); }

Groups groups(const Grid& g, int slot)
{
    Groups ret;
    for (int y = 0; y < height(g); ++y) {
        for (int x = 0; x < width(g); ++x) {
            std::array<int, 3> p { x, y, g[y][x] };
            ret[{ p[slot == 0 ? 1 : 0], p[slot == 2 ? 1 : 2] }].insert(p[slot]);
        }
    }
    return ret;
}

std::array<int, 3> pixel(const Key& key, int slot, int value)
{
    std::array<int, 3> p {};
    p[slot]               = value;
    p[slot == 0 ? 1 : 0] = key[0];
    p[slot == 2 ? 1 : 2] = key[1];
    return p;
}

bool sameShape(const Tool& a, const Tool& b)
{
    return a.m_tool == b.m_tool && a.m_valueSlot == b.m_valueSlot && a.m_constantFirst == b.m_constantFirst && !a.m_constant == !b.m_constant && a.m_table.empty() == b.m_table.empty();
}

std::string describe(const Tool& t, const std::string& value, const std::string& constant)
{
    if (!t.m_table.empty()) {
        std::string s = "table{";
        for (auto& [k, v] : t.m_table) {
            s += k->label() + ":" + v->label() + " ";
        }
        return s + "}[" + value + "]";
    }
    if (!t.m_tool) {
        return value;
    }
    if (!t.m_constant) {
        return t.m_tool->label() + "(" + value + ")";
    }
    return t.m_tool->label() + "(" + (t.m_constantFirst ? constant + ", " + value : value + ", " + constant) + ")";
}

struct Lift
{
    bool fixed = true;
    int c      = 0;
    int getter = -1;
    Tool outer;
};

std::string describe(const Lift& l)
{
    return l.fixed ? std::to_string(l.c) : describe(l.outer, kGetters[l.getter], l.outer.m_constant ? l.outer.m_constant->label() : "");
}

struct SlotProgram
{
    int slot = 0;
    Tool inner;
    Lift lift;
    double cost = 1.5;
};

struct Axis
{
    int src   = 0;
    int shape = 0;
    Lift lift;
};

using GeoMap = std::array<Axis, 2>;

struct GeoProgram
{
    std::vector<GeoMap> maps;
    double cost = 2.0;
};

struct BlockProgram
{
    int kx      = 1;
    int ky      = 1;
    int sep     = 0;
    Tool table;
    double cost = 4.0;
};

class TableExecAst : public AstHelper
{
public:
    TableExecAst(World& w, Ast::Scope& scope, CellI& setType) :
        AstHelper(w)
    {
        auto mapType = [&]() -> Ast::TemplatedType& {
            return tt_("std::Map", "keyType", _(std.Number), "valueType", _(std.Number));
        };
        auto& runner = scope.add<Struct>("Runner").members(member("table", mapType()));
        runner.addMethod("constructor")
            .instructions(m_("table") = new_(mapType(), "constructor"));
        runner.addMethod("put")
            .parameters(parameter("key", _(std.Number)), parameter("value", _(std.Number)))
            .instructions(m_("table")("add")("key", p_("key"))("value", p_("value")));
        runner.addMethod("lookupSet")
            .parameters(parameter("keys", _(setType)))
            .returnType(mapType())
            .instructions(
                var_("ret") = new_(mapType(), "constructor"),
                for_("k").in(p_("keys"))(
                    if_(m_("table")("hasKey")("key", *var_("k")))
                        .then_(var_("ret")("add")("key", *var_("k"))("value", m_("table")("getValue")("key", *var_("k"))))),
                return_(*var_("ret")));
    }
};

class TableExecLib : public Library
{
public:
    TableExecLib(World& w, Ast::Scope& parentScope, CellI& setType) :
        Library(w, parentScope, "tableExec"),
        m_scope(parentScope.add<Ast::Scope>("tableExec"))
    {
        TableExecAst ast(w, m_scope, setType);
    }
    Ast::Scope& m_scope;
};

class LoopSolver
{
public:
    explicit LoopSolver(World& w) :
        w(w),
        tf(w.stdLib().toolFinder()),
        m_probeSet(w, w.std.Number),
        m_execRoot(w, "loopExecRoot"),
        m_execCompiler(w),
        m_execLib(w, m_execRoot, m_probeSet.__type__())
    {
        m_execLib.include(w.stdLib());
        m_execLib.include(w.arcLib());
        m_execCompiler.compile(m_execLib);
        m_runnerStruct = &m_execLib.getStruct("tableExec::Runner");
    }

    std::map<int, int> runTableCellLoop(const std::map<int, int>& tableSpec, const std::set<int>& queriedKeys)
    {
        std::map<int, int> resolved;
        if (queriedKeys.empty()) {
            return resolved;
        }
        Object runner(w, *m_runnerStruct, w.name("constructor"));
        for (auto& [k, v] : tableSpec) {
            runner.method(w.name("put"), Param { "key", number(k) }, Param { "value", number(v) });
        }
        Set keysCell(w, w.std.Number);
        for (int k : queriedKeys) {
            keysCell.add(number(k));
        }
        Object& outMap = static_cast<Object&>(runner.method(w.name("lookupSet"), Param { "keys", keysCell }));
        for (int k : queriedKeys) {
            CellI& kn = number(k);
            if (&outMap.method(w.name("hasKey"), Param { "key", kn }) == &w.true_) {
                CellI& vn   = outMap.method(w.name("getValue"), Param { "key", kn });
                resolved[k] = value(vn);
            }
        }
        return resolved;
    }

    std::vector<SlotProgram> solveSlot(const Pairs& train, int slot)
    {
        std::vector<SlotProgram> found;
        std::vector<std::vector<SetPair>> data;
        for (auto& [in, out] : train) {
            if (height(in) != height(out) || width(in) != width(out)) {
                return found;
            }
            Groups gi = groups(in, slot);
            Groups go = groups(out, slot);
            if (gi.size() != go.size()) {
                return found;
            }
            std::vector<SetPair> d;
            for (auto& [key, values] : gi) {
                auto it = go.find(key);
                if (it == go.end()) {
                    return found;
                }
                d.push_back({ values, it->second });
            }
            data.push_back(std::move(d));
        }

        auto& [in0, out0] = data[0][0];
        std::vector<Tool> shapes;
        for (int o : out0) {
            for (const Tool& t : tools(*in0.begin(), o)) {
                addShape(shapes, t);
            }
        }
        for (const Tool& shape : shapes) {
            std::vector<int> constants;
            for (auto& pairData : data) {
                auto c = constantFor(shape, pairData);
                if (!c) {
                    break;
                }
                constants.push_back(*c);
            }
            if (constants.size() != data.size()) {
                continue;
            }
            for (const Lift& lift : lifts(train, constants, !shape.m_constant)) {
                found.push_back({ slot, shape, lift, 1.5 });
            }
        }

        if (slot == 2 && found.empty()) {
            Tool table;
            std::map<int, int> learned;
            bool changes = false;
            for (auto& pairData : data) {
                for (auto& [in, out] : pairData) {
                    if (in.size() != 1 || out.size() != 1) {
                        return found;
                    }
                    auto [it, added] = learned.insert({ *in.begin(), *out.begin() });
                    if (it->second != *out.begin()) {
                        return found;
                    }
                    changes = changes || *in.begin() != *out.begin();
                }
            }
            if (!changes) {
                return found;
            }
            for (auto& [k, v] : learned) {
                table.m_table.push_back({ &number(k), &number(v) });
            }
            found.push_back({ slot, table, Lift {}, 1.8 + 0.25 * static_cast<double>(learned.size()) });
        }
        return found;
    }

    std::optional<Grid> predict(const SlotProgram& s, const Grid& in)
    {
        if (!s.inner.m_table.empty()) {
            std::map<int, int> spec;
            for (auto& [k, v] : s.inner.m_table) {
                spec[value(*k)] = value(*v);
            }
            std::set<int> queried;
            for (auto& row : in) {
                for (int col : row) {
                    queried.insert(col);
                }
            }
            auto resolved = runTableCellLoop(spec, queried);
            if (resolved.size() != queried.size()) {
                return {};
            }
            Grid out = in;
            for (auto& row : out) {
                for (int& col : row) {
                    col = resolved[col];
                }
            }
            return out;
        }
        auto c = lifted(s.lift, in);
        if (!c) {
            return {};
        }
        Object& loop = cachedSetLoop(s.inner);
        Grid out(height(in), std::vector<int>(width(in), -1));
        for (auto& [key, values] : groups(in, s.slot)) {
            Set from(w, w.std.Number);
            for (int v : values) {
                from.add(number(v));
            }
            Object& result = tf.runSetLoop(loop, from, number(*c));
            for (CellI* v : ToolFinder::setValues(result)) {
                auto p = pixel(key, s.slot, value(*v));
                if (p[0] < 0 || p[0] >= width(in) || p[1] < 0 || p[1] >= height(in) || p[2] < 0 || p[2] > 9) {
                    return {};
                }
                int& cell = out[p[1]][p[0]];
                if (cell != -1 && cell != p[2]) {
                    return {};
                }
                cell = p[2];
            }
        }
        return complete(out);
    }

    std::string text(const SlotProgram& s)
    {
        return std::string("for each pixel group: ") + kSlots[s.slot] + " := " + describe(s.inner, kSlots[s.slot], describe(s.lift));
    }

    std::vector<GeoProgram> solveGeo(const Pairs& train)
    {
        m_shapes   = { Tool {} };
        int maxDim = 0;
        for (auto& [in, out] : train) {
            maxDim = std::max({ maxDim, width(out), height(out) });
        }
        for (int t = 0; t < maxDim; ++t) {
            for (const Tool& tool : tools(1, t)) {
                addShape(m_shapes, tool);
            }
        }

        using Sig = std::array<int, 4>;
        std::vector<std::map<Sig, std::set<std::pair<int, int>>>> consistent(train.size());
        for (size_t i = 0; i < train.size(); ++i) {
            auto& [in, out] = train[i];
            std::array<std::vector<std::tuple<int, int, int, std::vector<int>>>, 2> axes;
            for (int a = 0; a < 2; ++a) {
                int outDim = getter(out, a);
                for (int src = 0; src < 2; ++src) {
                    for (int k = 0; k < static_cast<int>(m_shapes.size()); ++k) {
                        for (int c : constantsFor(k, outDim)) {
                            auto f = mapping(k, c, getter(in, src), outDim);
                            if (f) {
                                axes[a].push_back({ src, k, c, *f });
                            }
                        }
                    }
                }
            }
            for (auto& [sx, kx, cx, fx] : axes[0]) {
                for (auto& [sy, ky, cy, fy] : axes[1]) {
                    bool ok = true;
                    for (int y = 0; y < height(in) && ok; ++y) {
                        for (int x = 0; x < width(in) && ok; ++x) {
                            ok = out[fy[sy == 0 ? x : y]][fx[sx == 0 ? x : y]] == in[y][x];
                        }
                    }
                    if (ok) {
                        consistent[i][{ sx, kx, sy, ky }].insert({ cx, cy });
                    }
                }
            }
        }

        std::vector<GeoMap> maps;
        std::set<std::vector<std::pair<int, int>>> seen;
        for (auto& [sig, constants0] : consistent[0]) {
            for (auto& [cx0, cy0] : constants0) {
                for (const Lift& lx : liftsFrom(cx0, train, m_shapes[sig[1]])) {
                    for (const Lift& ly : liftsFrom(cy0, train, m_shapes[sig[3]])) {
                        std::vector<std::pair<int, int>> behaviour;
                        bool ok = true;
                        for (size_t i = 0; i < train.size() && ok; ++i) {
                            auto cx = lifted(lx, train[i].first);
                            auto cy = lifted(ly, train[i].first);
                            auto it = consistent[i].find(sig);
                            ok      = cx && cy && it != consistent[i].end() && it->second.count({ *cx, *cy });
                            if (ok) {
                                behaviour.push_back({ *cx, *cy });
                            }
                        }
                        if (ok && seen.insert(behaviour).second) {
                            maps.push_back({ Axis { sig[0], sig[1], lx }, Axis { sig[2], sig[3], ly } });
                        }
                    }
                }
            }
        }

        std::vector<std::vector<std::vector<char>>> cover(maps.size());
        for (size_t m = 0; m < maps.size(); ++m) {
            for (auto& [in, out] : train) {
                std::vector<char> cells(width(out) * height(out), 0);
                for (auto& [x, y] : place(maps[m], in).value_or(std::vector<std::pair<int, int>> {})) {
                    cells[y * width(out) + x] = 1;
                }
                cover[m].push_back(std::move(cells));
            }
        }

        std::vector<GeoProgram> found;
        for (int depth = 1; depth <= 4 && found.empty(); ++depth) {
            std::vector<int> chosen;
            std::function<void()> search = [&]() {
                if (!found.empty()) {
                    return;
                }
                for (size_t i = 0; i < train.size(); ++i) {
                    int n = width(train[i].second) * height(train[i].second);
                    for (int cell = 0; cell < n; ++cell) {
                        if (std::any_of(chosen.begin(), chosen.end(), [&](int m) { return cover[m][i][cell]; })) {
                            continue;
                        }
                        if (static_cast<int>(chosen.size()) == depth) {
                            return;
                        }
                        for (size_t m = 0; m < maps.size(); ++m) {
                            if (cover[m][i][cell]) {
                                chosen.push_back(static_cast<int>(m));
                                search();
                                chosen.pop_back();
                            }
                        }
                        return;
                    }
                }
                GeoProgram g;
                for (int m : chosen) {
                    g.maps.push_back(maps[m]);
                }
                g.cost = 1.4 + 0.5 * static_cast<double>(g.maps.size());
                found.push_back(g);
            };
            search();
        }
        return found;
    }

    std::optional<Grid> predict(const GeoProgram& g, const Grid& in)
    {
        std::vector<std::pair<std::pair<int, int>, int>> cells;
        int h = 0, wd = 0;
        for (const GeoMap& m : g.maps) {
            auto placed = place(m, in);
            if (!placed) {
                return {};
            }
            size_t i = 0;
            for (int y = 0; y < height(in); ++y) {
                for (int x = 0; x < width(in); ++x, ++i) {
                    auto [px, py] = (*placed)[i];
                    if (px < 0 || py < 0) {
                        return {};
                    }
                    wd = std::max(wd, px + 1);
                    h  = std::max(h, py + 1);
                    cells.push_back({ { px, py }, in[y][x] });
                }
            }
        }
        if (h > 30 || wd > 30) {
            return {};
        }
        Grid out(h, std::vector<int>(wd, -1));
        for (auto& [p, color] : cells) {
            int& cell = out[p.second][p.first];
            if (cell != -1 && cell != color) {
                return {};
            }
            cell = color;
        }
        return complete(out);
    }

    std::string text(const GeoProgram& g)
    {
        std::string s = "union of loops over pixels:";
        for (const GeoMap& m : g.maps) {
            s += " (x := " + describe(m_shapes[m[0].shape], kSlots[m[0].src], describe(m[0].lift)) + ", y := " + describe(m_shapes[m[1].shape], kSlots[m[1].src], describe(m[1].lift)) + ")";
        }
        return s;
    }

    std::vector<BlockProgram> solveBlocks(const Pairs& train)
    {
        std::vector<BlockProgram> found;
        for (int sep = 1; sep >= 0; --sep) {
            for (auto [kx, ky] : std::initializer_list<std::pair<int, int>> { { 2, 1 }, { 1, 2 }, { 3, 1 }, { 1, 3 }, { 4, 1 }, { 1, 4 }, { 2, 2 } }) {
                BlockProgram b { kx, ky, sep };
                std::map<int, int> learned;
                bool ok = true;
                for (auto& [in, out] : train) {
                    auto keys = blockKeys(b, in);
                    if (!keys || keys->size() != out.size() || (*keys)[0].size() != out[0].size()) {
                        ok = false;
                        break;
                    }
                    for (int y = 0; y < height(out) && ok; ++y) {
                        for (int x = 0; x < width(out) && ok; ++x) {
                            auto [it, added] = learned.insert({ (*keys)[y][x], out[y][x] });
                            ok               = it->second == out[y][x];
                        }
                    }
                    if (!ok) {
                        break;
                    }
                }
                if (!ok) {
                    continue;
                }
                for (auto& [k, v] : learned) {
                    b.table.m_table.push_back({ &number(k), &number(v) });
                }
                b.cost = 3.2 + 0.65 * static_cast<double>(learned.size()) + (sep == 0 ? 0.5 : 0.0);
                found.push_back(b);
            }
        }
        return found;
    }

    std::optional<Grid> predict(const BlockProgram& b, const Grid& in)
    {
        auto keys = blockKeys(b, in);
        if (!keys) {
            return {};
        }
        std::map<int, int> spec;
        for (auto& [k, v] : b.table.m_table) {
            spec[value(*k)] = value(*v);
        }
        std::set<int> queried;
        for (auto& row : *keys) {
            for (int cell : row) {
                queried.insert(cell);
            }
        }
        auto resolved = runTableCellLoop(spec, queried);
        if (resolved.size() != queried.size()) {
            return {};
        }
        Grid out = *keys;
        for (auto& row : out) {
            for (int& cell : row) {
                cell = resolved[cell];
            }
        }
        return out;
    }

    std::string text(const BlockProgram& b)
    {
        std::string key = "block0";
        for (int i = 1, mul = 10; i < b.kx * b.ky; ++i, mul *= 10) {
            key += " + " + std::to_string(mul) + " * block" + std::to_string(i);
        }
        return "blocks " + std::to_string(b.kx) + "x" + std::to_string(b.ky) + " separator " + std::to_string(b.sep) + ", for each pixel: color := " + describe(b.table, key, "");
    }

    std::optional<Grid> predict(const features::Program& p, const Grid& in, bool allowFallback, bool* usedFallback = nullptr)
    {
        std::set<int> queried;
        features::predict(p, in, [&](int key) -> std::optional<int> {
            queried.insert(key);
            if (!p.key.empty()) {
                queried.insert((key / 32) * 32 + 31);
            }
            return 0;
        }, true);
        auto resolved = runTableCellLoop(p.table, queried);
        return features::predict(p, in, [&](int key) -> std::optional<int> {
            auto it = resolved.find(key);
            if (it != resolved.end()) {
                return it->second;
            }
            return {};
        }, allowFallback, usedFallback);
    }

private:
    Object& cachedSetLoop(const Tool& inner)
    {
        auto sig = std::make_tuple(inner.m_tool, inner.m_valueSlot, inner.m_constantFirst, inner.m_constant != nullptr);
        auto it  = m_loopCache.find(sig);
        if (it != m_loopCache.end()) {
            return *it->second;
        }
        Object& compiled = tf.compileSetLoop(m_probeSet.__type__(), &inner, nullptr);
        m_loopCache[sig] = &compiled;
        return compiled;
    }

    static std::optional<Grid> blockKeys(const BlockProgram& b, const Grid& in)
    {
        int sx = b.kx > 1 ? b.sep : 0;
        int sy = b.ky > 1 ? b.sep : 0;
        if ((width(in) + sx) % b.kx || (height(in) + sy) % b.ky) {
            return {};
        }
        int bw = (width(in) + sx) / b.kx - sx;
        int bh = (height(in) + sy) / b.ky - sy;
        if (bw < 1 || bh < 1) {
            return {};
        }
        for (int bx = 1; bx < b.kx && sx; ++bx) {
            for (int y = 0; y < height(in); ++y) {
                if (in[y][bx * (bw + 1) - 1] != in[0][bw]) {
                    return {};
                }
            }
        }
        for (int by = 1; by < b.ky && sy; ++by) {
            for (int x = 0; x < width(in); ++x) {
                if (in[by * (bh + 1) - 1][x] != in[bh][0]) {
                    return {};
                }
            }
        }
        Grid keys(bh, std::vector<int>(bw, 0));
        for (int y = 0; y < bh; ++y) {
            for (int x = 0; x < bw; ++x) {
                int mul = 1;
                for (int by = 0; by < b.ky; ++by) {
                    for (int bx = 0; bx < b.kx; ++bx, mul *= 10) {
                        keys[y][x] += in[by * (bh + sy) + y][bx * (bw + sx) + x] * mul;
                    }
                }
            }
        }
        return keys;
    }

    CellI& number(int n) { return w.pools.numbers.get(n); }
    static int value(CellI& c) { return static_cast<Number&>(c).value(); }

    static std::optional<Grid> complete(const Grid& out)
    {
        for (auto& row : out) {
            if (std::find(row.begin(), row.end(), -1) != row.end()) {
                return {};
            }
        }
        return out;
    }

    static void addShape(std::vector<Tool>& shapes, const Tool& t)
    {
        if (std::none_of(shapes.begin(), shapes.end(), [&](const Tool& s) { return sameShape(s, t); })) {
            shapes.push_back(t);
        }
    }

    const std::vector<Tool>& tools(int a, int b)
    {
        auto it = m_memo.find({ a, b });
        if (it != m_memo.end()) {
            return it->second;
        }
        return m_memo[{ a, b }] = tf.findElementTools(number(a), number(b));
    }

    std::optional<int> apply(const Tool& t, int v, int c)
    {
        auto key = std::make_tuple(t.m_tool, t.m_valueSlot, t.m_constantFirst, t.m_constant != nullptr, v, c);
        if (t.m_table.empty()) {
            auto it = m_applied.find(key);
            if (it != m_applied.end()) {
                return it->second;
            }
        }
        std::optional<int> r;
        if (!(t.m_tool == &w.std.op.Divide && (c == 0 || v == 0))) {
            try {
                r = value(tf.applyElementTool(t, number(v), number(c)));
            } catch (const char*) {
            }
        }
        if (t.m_table.empty()) {
            m_applied[key] = r;
        }
        return r;
    }

    std::optional<int> lifted(const Lift& l, const Grid& in)
    {
        if (l.fixed) {
            return l.c;
        }
        return apply(l.outer, getter(in, l.getter), l.outer.m_constant ? value(*l.outer.m_constant) : 0);
    }

    std::vector<Lift> liftsFrom(int c0, const Pairs& train, const Tool& shape)
    {
        std::vector<Lift> ret { Lift { true, c0 } };
        if (!shape.m_constant) {
            return ret;
        }
        for (int g = 0; g < 2; ++g) {
            for (const Tool& outer : tools(getter(train[0].first, g), c0)) {
                ret.push_back(Lift { false, 0, g, outer });
            }
        }
        return ret;
    }

    std::vector<Lift> lifts(const Pairs& train, const std::vector<int>& constants, bool noConstant)
    {
        std::vector<Lift> ret;
        for (const Lift& l : liftsFrom(constants[0], train, noConstant ? Tool {} : Tool { nullptr, &number(0) })) {
            bool ok = true;
            for (size_t i = 0; i < train.size() && ok; ++i) {
                auto c = lifted(l, train[i].first);
                ok     = c && *c == constants[i];
            }
            if (ok) {
                ret.push_back(l);
                break;
            }
        }
        return ret;
    }

    std::vector<int> constantsFor(int shape, int outDim)
    {
        const Tool& s = m_shapes[shape];
        if (!s.m_constant) {
            return { 0 };
        }
        std::set<int> cs;
        for (int t = 0; t < outDim; ++t) {
            for (const Tool& tool : tools(1, t)) {
                if (sameShape(tool, s)) {
                    cs.insert(value(*tool.m_constant));
                }
            }
        }
        return { cs.begin(), cs.end() };
    }

    std::optional<std::vector<int>> mapping(int shape, int c, int srcDim, int outDim)
    {
        std::vector<int> f(srcDim);
        for (int v = 0; v < srcDim; ++v) {
            auto r = apply(m_shapes[shape], v, c);
            if (!r || *r < 0 || *r >= outDim) {
                return {};
            }
            f[v] = *r;
        }
        return f;
    }

    std::optional<std::vector<std::pair<int, int>>> place(const GeoMap& m, const Grid& in)
    {
        auto cx = lifted(m[0].lift, in);
        auto cy = lifted(m[1].lift, in);
        if (!cx || !cy) {
            return {};
        }
        std::vector<std::pair<int, int>> ret;
        for (int y = 0; y < height(in); ++y) {
            for (int x = 0; x < width(in); ++x) {
                auto px = apply(m_shapes[m[0].shape], m[0].src == 0 ? x : y, *cx);
                auto py = apply(m_shapes[m[1].shape], m[1].src == 0 ? x : y, *cy);
                if (!px || !py) {
                    return {};
                }
                ret.push_back({ *px, *py });
            }
        }
        return ret;
    }

    World& w;
    ToolFinder& tf;
    Set m_probeSet;
    Ast::Scope m_execRoot;
    Compiler m_execCompiler;
    TableExecLib m_execLib;
    CellI* m_runnerStruct = nullptr;
    std::vector<Tool> m_shapes;
    std::map<std::pair<int, int>, std::vector<Tool>> m_memo;
    std::map<std::tuple<CellI*, CellI*, bool, bool, int, int>, std::optional<int>> m_applied;
    std::map<std::tuple<CellI*, CellI*, bool, bool>, Object*> m_loopCache;

    bool fits(const Tool& t, int c, const std::vector<SetPair>& pairData)
    {
        for (auto& [in, out] : pairData) {
            std::set<int> mapped;
            for (int v : in) {
                auto r = apply(t, v, c);
                if (!r) {
                    return false;
                }
                mapped.insert(*r);
            }
            if (mapped != out) {
                return false;
            }
        }
        return true;
    }

    std::optional<int> constantFor(const Tool& shape, const std::vector<SetPair>& pairData)
    {
        if (!shape.m_constant) {
            return fits(shape, 0, pairData) ? std::optional<int>(0) : std::nullopt;
        }
        auto& [in, out] = pairData[0];
        for (int o : out) {
            for (const Tool& t : tools(*in.begin(), o)) {
                if (sameShape(t, shape) && fits(t, value(*t.m_constant), pairData)) {
                    return value(*t.m_constant);
                }
            }
        }
        return {};
    }
};

arc::search::G packGrid(const Grid& grid)
{
    arc::search::G g(width(grid), height(grid));
    for (int y = 0; y < g.h; ++y)
        std::copy(grid[y].begin(), grid[y].end(), g.p.begin() + y * g.w);
    return g;
}

std::optional<Grid> unpackGrid(const std::optional<arc::search::G>& g)
{
    if (!g || g->w < 1 || g->h < 1 || g->w > 30 || g->h > 30) return {};
    Grid grid(g->h, std::vector<int>(g->w));
    for (int y = 0; y < g->h; ++y)
        std::copy_n(g->p.begin() + y * g->w, g->w, grid[y].begin());
    return grid;
}

struct Candidate
{
    std::string text;
    double cost = 0;
    std::vector<std::string> features;
    std::function<std::optional<std::pair<std::vector<Grid>, double>>(const std::vector<Grid>&)> eval;
    bool isSameTable = false;
};

std::optional<Grid> predictByFrequency(LoopSolver& solver, const features::Program& p, const Grid& in)
{
    features::Palette palette(in);
    auto encoded = palette.encode(in);
    if (!encoded) return {};
    auto result = solver.predict(p, *encoded, false);
    if (!result) return {};
    return palette.decode(std::move(*result));
}

std::optional<features::Program> frequencyConsensus(LoopSolver& solver, const Pairs& train, const std::vector<Grid>& tests, double maxCost)
{
    auto ranked = features::byFrequency(train);
    if (!ranked) return {};
    auto programs = features::solve(*ranked);
    if (programs.size() > 24) programs.resize(24);
    std::optional<features::Program> best;
    std::vector<Grid> agreed;
    std::set<std::vector<int>> keys;
    for (const auto& p : programs) {
        if (p.cost >= maxCost) break;
        auto lookup = [&](int key) -> std::optional<int> {
            auto it = p.table.find(key);
            if (it == p.table.end()) return {};
            return it->second;
        };
        if (!std::all_of(ranked->begin(), ranked->end(), [&](const auto& pair) {
                return features::predict(p, pair.first, lookup, false) == pair.second;
            })) continue;
        std::vector<Grid> outputs;
        for (const auto& test : tests) {
            auto result = predictByFrequency(solver, p, test);
            if (!result) break;
            outputs.push_back(std::move(*result));
        }
        if (outputs.size() != tests.size()) continue;
        if (best && outputs != agreed) return {};
        if (!best) {
            best = p;
            agreed = std::move(outputs);
        }
        auto key = p.key;
        std::sort(key.begin(), key.end());
        keys.insert(std::move(key));
    }
    if (keys.size() < 2) return {};
    return best;
}

bool gScriptOnly = false;
bool gCorrespondenceOnly = false;
bool gCorrespondence = false;
bool gInductionOnly = false;
bool gInduction = false;

nlohmann::json runTask(LoopSolver& solver, const std::string& id, const nlohmann::json& task, bool auditPool)
{
    Pairs train;
    for (auto& p : task["train"]) {
        train.push_back({ p["input"].get<Grid>(), p["output"].get<Grid>() });
    }
    std::vector<Grid> tests;
    for (auto& t : task["test"]) {
        tests.push_back(t["input"].get<Grid>());
    }

    std::vector<Candidate> pool;
    auto addSimple = [&](std::string desc, double cost, std::vector<std::string> feats, std::function<std::optional<Grid>(const Grid&)> fn) {
        pool.push_back({ std::move(desc), cost, std::move(feats), [fn = std::move(fn), cost](const std::vector<Grid>& ins) -> std::optional<std::pair<std::vector<Grid>, double>> {
                            std::vector<Grid> outs;
                            outs.reserve(ins.size());
                            for (const Grid& in : ins) {
                                auto g = fn(in);
                                if (!g) {
                                    return {};
                                }
                                outs.push_back(std::move(*g));
                            }
                            return std::make_pair(std::move(outs), cost);
                        } });
    };

    if (!gCorrespondenceOnly && !gInductionOnly) {
        for (const script::CandidateProgram& sp : script::solveAll(train)) {
            addSimple(sp.text, sp.cost, {}, sp.predict);
        }
    }
    compose::setExperimentalFinishers(gCorrespondence, gInduction);
    const bool fullSearch = !gScriptOnly && !gCorrespondenceOnly && !gInductionOnly;
    if (fullSearch) {
        for (int slot = 0; slot < 3; ++slot) {
            for (const SlotProgram& s : solver.solveSlot(train, slot)) {
                addSimple(solver.text(s), s.cost, {}, [&solver, s](const Grid& in) { return solver.predict(s, in); });
            }
        }
        for (const GeoProgram& g : solver.solveGeo(train)) {
            addSimple(solver.text(g), g.cost, {}, [&solver, g](const Grid& in) { return solver.predict(g, in); });
        }
        for (const features::Crop& c : features::solveCrops(train)) {
            addSimple(features::text(c), c.cost, {}, [c](const Grid& in) { return features::predict(c, in); });
        }
        auto cellExec = [&solver](const std::map<int, int>& tbl, const std::set<int>& keys) {
            return solver.runTableCellLoop(tbl, keys);
        };
        for (const dims::CandidateProgram& dp : dims::solveAll(train)) {
            addSimple(dp.text, dp.cost, {}, [dp, cellExec](const Grid& in) { return dp.predict(in, cellExec); });
        }
        for (const objects::CandidateProgram& op : objects::solveAll(train)) {
            addSimple(op.text, op.cost, {}, [op, cellExec](const Grid& in) { return op.predict(in, cellExec); });
        }
        for (const compose::CandidateProgram& cp : compose::solveAll(train)) {
            addSimple(cp.text, cp.cost, {}, [cp, cellExec](const Grid& in) { return cp.predict(in, cellExec); });
        }
        for (const relational::CandidateProgram& rp : relational::solveAll(train)) {
            addSimple(rp.text, rp.cost, {}, [rp, cellExec](const Grid& in) { return rp.predict(in, cellExec); });
        }
        for (const emerge::CandidateProgram& ep : emerge::solveAll(train)) {
            addSimple(ep.text, ep.cost, {}, [ep, cellExec](const Grid& in) { return ep.predict(in, cellExec); });
        }
        auto tables = features::solve(train);
        if (tables.size() > 24) {
            tables.resize(24);
        }
        for (const features::Program& p : tables) {
            bool sameTable = p.shape.frame == features::Frame::same;
            pool.push_back({ features::text(p), p.cost, features::featureNames(p), [&solver, p](const std::vector<Grid>& ins) -> std::optional<std::pair<std::vector<Grid>, double>> {
                                std::vector<Grid> outs;
                                outs.reserve(ins.size());
                                bool anyFallback = false;
                                for (const Grid& in : ins) {
                                    bool used = false;
                                    auto g    = solver.predict(p, in, true, &used);
                                    if (!g) {
                                        return {};
                                    }
                                    anyFallback = anyFallback || used;
                                    outs.push_back(std::move(*g));
                                }
                                return std::make_pair(std::move(outs), p.cost + (anyFallback ? 1.5 : 0.0));
                            }, sameTable });
        }
        for (const BlockProgram& b : solver.solveBlocks(train)) {
            addSimple(solver.text(b), b.cost, {}, [&solver, b](const Grid& in) { return solver.predict(b, in); });
        }
    }

    nlohmann::json rec = { { "task", id }, { "test", "none" }, { "top1", "none" } };

    struct AnswerGroup
    {
        std::vector<Grid> grids;
        double minCost = 1e18;
        double weight  = 0.0;
        std::string bestProgram;
        std::vector<std::string> bestFeatures;
        bool onlyOverfitSameTable = true;
    };
    constexpr double kBeta      = 1.0;
    constexpr double kDummyCost = 25.0;
    const double dummyMass      = std::pow(2.0, -kBeta * kDummyCost);

    std::vector<AnswerGroup> groups;
    auto consider = [&](const Candidate& cand) {
        auto res = cand.eval(tests);
        if (!res) {
            return;
        }
        auto& [preds, effCost] = *res;
        double w               = std::pow(2.0, -kBeta * effCost);
        bool overfitSame       = cand.isSameTable && effCost >= kDummyCost;
        auto it                = std::find_if(groups.begin(), groups.end(), [&](const AnswerGroup& g) { return g.grids == preds; });
        if (it == groups.end()) {
            groups.push_back({ std::move(preds), effCost, w, cand.text, cand.features, overfitSame });
        } else {
            it->weight += w;
            it->onlyOverfitSameTable = it->onlyOverfitSameTable && overfitSame;
            if (effCost < it->minCost) {
                it->minCost      = effCost;
                it->bestProgram  = cand.text;
                it->bestFeatures = cand.features;
            }
        }
    };
    for (const Candidate& cand : pool) consider(cand);
    auto stronger = [](const AnswerGroup& a, const AnswerGroup& b) {
        double scale = std::max(a.weight, b.weight);
        if (std::abs(a.weight - b.weight) > 1e-12 * scale) {
            return a.weight > b.weight;
        }
        return a.minCost < b.minCost;
    };
    std::stable_sort(groups.begin(), groups.end(), stronger);
    auto abstain = [&] { return groups.empty() || (groups.front().onlyOverfitSameTable && groups.front().weight < dummyMass); };
    if (fullSearch && train.size() >= 2 && (groups.size() < 2 || abstain())) {
        const bool keepFirst = !abstain();
        std::vector<arc::search::Pair> pairs;
        for (const auto& [in, out] : train) pairs.push_back({ packGrid(in), packGrid(out) });
        for (auto& cp : arc::search::ProgramSearch::structural(pairs)) {
            if (!cp.generalizes) continue;
            addSimple(cp.name, cp.complexity, {}, [predict = std::move(cp.predict)](const Grid& in) {
                return unpackGrid(predict(packGrid(in)));
            });
            consider(pool.back());
        }
        std::stable_sort(groups.begin() + (keepFirst ? 1 : 0), groups.end(), stronger);
    }
    if (fullSearch && train.size() >= 2 && (groups.empty() || !abstain())) {
        if (auto p = frequencyConsensus(solver, train, tests, kDummyCost)) {
            const size_t original = groups.size();
            addSimple("by frequency: " + features::text(*p), p->cost, features::featureNames(*p),
                      [&solver, program = *p](const Grid& in) { return predictByFrequency(solver, program, in); });
            consider(pool.back());
            if (original > 1 && groups.size() > original)
                std::rotate(groups.begin() + 1, groups.begin() + original, groups.begin() + original + 1);
        }
    }
    const bool weakPool = groups.empty() || abstain() || groups.front().minCost >= 5.0;
    if ((gCorrespondenceOnly || gCorrespondence) && (pool.empty() || weakPool)) {
        if (auto p = correspondence::solve(train)) {
            double c = p->cost + (gCorrespondenceOnly ? 0.0 : 1.5);
            addSimple(p->text, c, {}, p->predict);
            consider(pool.back());
            std::stable_sort(groups.begin(), groups.end(), stronger);
        }
    }
    const bool weakAfterCor = groups.empty() || abstain() || groups.front().minCost >= 5.0;
    if ((gInductionOnly || gInduction) && (groups.size() < 2 || weakAfterCor)) {
        const bool keepFirst = !weakAfterCor;
        for (auto& p : induction::solve(train)) {
            double c = p.cost + (gInductionOnly ? 0.0 : 1.5);
            addSimple(p.text, c, {}, p.predict);
            consider(pool.back());
        }
        if (groups.size() > (keepFirst ? 1u : 0u)) {
            std::stable_sort(groups.begin() + (keepFirst ? 1 : 0), groups.end(), stronger);
        }
    }
    if (auditPool) {
        rec["candidates"] = pool.size();
        rec["distinct_predictions"] = groups.size();
        rec["correct_rank"] = nullptr;
    }
    if (pool.empty()) return rec;
    if (groups.empty()) {
        rec["program"] = pool.front().text;
        rec["test"]    = "abstain";
        rec["top1"]    = "abstain";
        return rec;
    }

    auto matchesExpected = [&](const std::vector<Grid>& preds) {
        size_t i = 0;
        for (auto& t : task["test"]) {
            if (!t.contains("output") || preds[i++] != t["output"].get<Grid>()) {
                return false;
            }
        }
        return true;
    };

    if (auditPool) {
        auto match = std::find_if(groups.begin(), groups.end(), [&](const AnswerGroup& group) { return matchesExpected(group.grids); });
        if (match != groups.end()) rec["correct_rank"] = 1 + std::distance(groups.begin(), match);
    }
    if (abstain()) {
        rec["program"] = groups[0].bestProgram;
        rec["test"]    = "abstain";
        rec["top1"]    = "abstain";
        return rec;
    }

    bool hit1 = matchesExpected(groups[0].grids);
    bool hit2 = groups.size() > 1 && matchesExpected(groups[1].grids);

    rec["program"] = groups[0].bestProgram;
    if (groups.size() > 1) {
        rec["attempt2"] = groups[1].bestProgram;
    }
    const auto& winGroup = (!hit1 && hit2) ? groups[1] : groups[0];
    if (!winGroup.bestFeatures.empty()) {
        rec["features"] = winGroup.bestFeatures;
    }
    rec["top1"] = hit1 ? "correct" : "wrong";
    rec["test"] = (hit1 || hit2) ? "correct" : "wrong";
    return rec;
}

} // namespace

void addLoopCommands(CLI::App& app)
{
    static std::string data;
    static std::vector<std::string> ids;
    static std::string libraryPath;
    static std::string updateLibraryPath;
    static bool auditPool = false;
    auto loop = app.add_subcommand("loop", "Solve ARC tasks with the InfoCell ToolFinder: loops over pixels whose element tools are found by equation solving, as JSON lines");
    loop->add_option("-d,--data", data, "Folder of ARC task JSON files (a training set)")->required();
    loop->add_option("-i,--ids", ids, "Only these task ids");
    loop->add_option("-l,--library", libraryPath, "Read feature usage counts")->check(CLI::ExistingFile);
    loop->add_option("--update-library", updateLibraryPath, "Write feature usage counts from this labeled training run");
    loop->add_flag("--dump-pool-hit", auditPool, "Report final pool size, distinct predictions and correct rank on labeled development tasks");
    auto* scriptOnly = loop->add_flag("--script-only", gScriptOnly, "Only the script engine: shape programs proposed from the output difference");
    auto* only = loop->add_flag("--correspondence-only", gCorrespondenceOnly, "Only shared template and part correspondences")->excludes(scriptOnly);
    auto* cor = loop->add_flag("--correspondence", gCorrespondence, "Try correspondences when the candidate pool is empty")->excludes(scriptOnly)->excludes(only);
    auto* induced = loop->add_flag("--induction-only", gInductionOnly, "Only induced edits")->excludes(scriptOnly)->excludes(only)->excludes(cor);
    loop->add_flag("--induction", gInduction, "Propose induced edits for open attempts")->excludes(scriptOnly)->excludes(only)->excludes(induced);
    loop->callback([]() {
        try {
        World w(silenceLoggers);
        LoopSolver solver(w);
        std::vector<std::filesystem::path> files;
        for (auto& e : std::filesystem::directory_iterator(data)) {
            if (e.path().extension() == ".json") {
                files.push_back(e.path());
            }
        }
        std::sort(files.begin(), files.end());
        std::map<std::string, int> counts;
        std::map<std::string, int> used;
        if (!libraryPath.empty()) {
            std::ifstream lib(libraryPath);
            features::library() = nlohmann::json::parse(lib).get<std::map<std::string, int>>();
        }
        for (auto& f : files) {
            std::string id = f.stem().string();
            if (!ids.empty() && std::find(ids.begin(), ids.end(), id) == ids.end()) {
                continue;
            }
            nlohmann::json rec;
            auto start = std::chrono::steady_clock::now();
            try {
                std::ifstream in(f);
                rec = runTask(solver, id, nlohmann::json::parse(in), auditPool);
            } catch (const char* e) {
                rec = { { "task", id }, { "test", "none" }, { "top1", "none" }, { "error", e } };
            } catch (const std::exception& e) {
                rec = { { "task", id }, { "test", "none" }, { "top1", "none" }, { "error", e.what() } };
            }
            rec["ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
            ++counts["tasks"];
            ++counts[rec["test"].get<std::string>()];
            if (rec.value("top1", "") == "correct") {
                ++counts["top1_correct"];
            }
            if (rec["test"] == "correct" && rec.contains("features")) {
                for (auto& name : rec["features"]) {
                    ++used[name.get<std::string>()];
                }
            }
            std::cout << rec.dump() << std::endl;
        }
        std::cout << nlohmann::json(counts).dump() << std::endl;
        if (!updateLibraryPath.empty()) {
            std::ofstream lib;
            lib.exceptions(std::ios::badbit | std::ios::failbit);
            lib.open(updateLibraryPath);
            lib << nlohmann::json(used).dump(1) << std::endl;
            lib.close();
        }
        } catch (const char* e) {
            std::cerr << "InfoCell error: " << e << std::endl;
            throw;
        }
    });
}

} // namespace cli
} // namespace infocell
