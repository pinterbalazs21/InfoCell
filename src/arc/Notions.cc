#include "Notions.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "arc/Grid.h"
#include "arc/hybridcells/Grid.h"
#include "cells/Compiler.h"
#include "cells/Library.h"
#include "cells/World.h"

using namespace infocell::cells;

namespace infocell {
namespace arc {

namespace {

class NotionsAst : public AstHelper
{
public:
    NotionsAst(World& w, Ast::Scope& scope);

private:
    Ast::TemplatedType& PixelSet() { return tt_("std::Set", "valueType", "arc::Pixel"); }
    Ast::TemplatedType& SetList() { return tt_("std::List", "valueType", tt_("std::Set", "valueType", "arc::Pixel")); }
    Ast::TemplatedType& Paint() { return tt_("std::Map", "keyType", "arc::Pixel", "valueType", "arc::Color"); }

    Ast::Base& eachPixel(const std::string& v, Ast::Base& body) { return eachPixelFrom(v, (m_("grid") / "pixels") / "first", body); }

    Ast::Base& eachPixelFrom(const std::string& v, Ast::Base& firstNode, Ast::Base& body)
    {
        const std::string node = v + "Node", more = v + "More";
        return block(
            var_(node) = firstNode,
            var_(more) = true_(),
            while_(same(*var_(more), true_()))
                .do_(block(
                    var_(v) = *var_(node) / "value",
                    body,
                    if_(missing(*var_(node), "next"))
                        .then_(var_(more) = false_())
                        .else_(var_(node) = *var_(node) / "next"))));
    }

    Ast::Base& eachIn(const std::string& v, Ast::Base& list, Ast::Base& body)
    {
        const std::string lst = v + "List", node = v + "Node", more = v + "More";
        return block(
            var_(lst)  = list,
            var_(more) = false_(),
            if_(not_(missing(*var_(lst), "first")))
                .then_(block(
                    var_(node) = *var_(lst) / "first",
                    var_(more) = true_())),
            while_(same(*var_(more), true_()))
                .do_(block(
                    var_(v) = *var_(node) / "value",
                    body,
                    if_(missing(*var_(node), "next"))
                        .then_(var_(more) = false_())
                        .else_(var_(node) = *var_(node) / "next"))));
    }

    Ast::Base& diagonals(const std::function<Ast::Base&(CellI& first, CellI& second)>& fn)
    {
        auto& d = id.directions;
        return block(fn(d.up, d.left), fn(d.up, d.right), fn(d.down, d.left), fn(d.down, d.right));
    }

    Ast::Base& fourWays(const std::function<Ast::Base&(CellI& dir)>& fn)
    {
        return block(fn(id.directions.up), fn(id.directions.down), fn(id.directions.left), fn(id.directions.right));
    }
};

NotionsAst::NotionsAst(World& w, Ast::Scope& scope) :
    AstHelper(w)
{
    auto& scene = scope.add<Struct>("Scene")
                      .members(member("grid", "arc::Grid"));

    scene.addMethod("constructor")
        .parameters(parameter("grid", "arc::Grid"))
        .instructions(m_("grid") = p_("grid"));

    // colorClass(c) = { p | same(p.color, c) }
    scene.addMethod("colorClass")
        .parameters(parameter("color", "arc::Color"))
        .returnType(PixelSet())
        .instructions(
            var_("result") = new_(PixelSet(), "constructor"),
            eachPixel("p",
                if_(same(*var_("p") / "color", p_("color")))
                    .then_(var_("result")("add")("value", *var_("p")))),
            return_(*var_("result")));

    // complement(S) = { p | not S.contains(p) }
    scene.addMethod("complement")
        .parameters(parameter("set", PixelSet()))
        .returnType(PixelSet())
        .instructions(
            var_("result") = new_(PixelSet(), "constructor"),
            eachPixel("p",
                if_(not_(p_("set")("contains")("value", *var_("p"))))
                    .then_(var_("result")("add")("value", *var_("p")))),
            return_(*var_("result")));

    // spread: one step of closure through the neighbour link `direction`
    scene.addMethod("spread")
        .parameters(
            parameter("pixel", "arc::Pixel"),
            parameter("direction", _(std.Direction)),
            parameter("allowed", PixelSet()),
            parameter("reached", PixelSet()),
            parameter("todo", PixelSet()))
        .instructions(
            if_(has(p_("pixel"), p_("direction")))
                .then_(block(
                    var_("next") = p_("pixel") / p_("direction"),
                    if_(p_("allowed")("contains")("value", *var_("next")))
                        .then_(if_(not_(p_("reached")("contains")("value", *var_("next"))))
                                .then_(p_("todo")("add")("value", *var_("next")))))));

    // spreadDiagonal: a diagonal neighbour is two link steps
    scene.addMethod("spreadDiagonal")
        .parameters(
            parameter("pixel", "arc::Pixel"),
            parameter("first", _(std.Direction)),
            parameter("second", _(std.Direction)),
            parameter("allowed", PixelSet()),
            parameter("reached", PixelSet()),
            parameter("todo", PixelSet()))
        .instructions(
            if_(has(p_("pixel"), p_("first")))
                .then_(self()("spread")("pixel", p_("pixel") / p_("first"))("direction", p_("second"))("allowed", p_("allowed"))("reached", p_("reached"))("todo", p_("todo"))));

    // closure(seed, A, eight) = smallest set holding seed, closed under neighbour steps inside A; diagonal steps too when eight
    scene.addMethod("closure")
        .parameters(
            parameter("seed", "arc::Pixel"),
            parameter("allowed", PixelSet()),
            parameter("eight", _(std.Boolean)))
        .returnType(PixelSet())
        .instructions(
            var_("reached") = new_(PixelSet(), "constructor"),
            var_("todo")    = new_(PixelSet(), "constructor"),
            var_("todo")("add")("value", p_("seed")),
            while_(not_(var_("todo")("empty")))
                .do_(block(
                    var_("p") = var_("todo")("first"),
                    var_("todo")("remove")("value", *var_("p")),
                    var_("reached")("add")("value", *var_("p")),
                    fourWays([&](CellI& d) -> Ast::Base& {
                        return self()("spread")("pixel", *var_("p"))("direction", _(d))("allowed", p_("allowed"))("reached", *var_("reached"))("todo", *var_("todo"));
                    }),
                    if_(same(p_("eight"), true_()))
                        .then_(diagonals([&](CellI& a, CellI& b) -> Ast::Base& {
                            return self()("spreadDiagonal")("pixel", *var_("p"))("first", _(a))("second", _(b))("allowed", p_("allowed"))("reached", *var_("reached"))("todo", *var_("todo"));
                        })))),
            return_(*var_("reached")));

    // components(A) = the closures that partition A
    scene.addMethod("components")
        .parameters(parameter("allowed", PixelSet()))
        .returnType(SetList())
        .instructions(
            var_("result") = new_(SetList(), "constructor"),
            var_("work")   = new_(PixelSet(), "constructor"),
            eachPixel("p",
                if_(p_("allowed")("contains")("value", *var_("p")))
                    .then_(var_("work")("add")("value", *var_("p")))),
            while_(not_(var_("work")("empty")))
                .do_(block(
                    var_("c") = self()("closure")("seed", var_("work")("first"))("allowed", p_("allowed"))("eight", false_()),
                    var_("result")("add")("value", *var_("c")),
                    eachPixel("q",
                        if_(var_("c")("contains")("value", *var_("q")))
                            .then_(var_("work")("remove")("value", *var_("q")))))),
            return_(*var_("result")));

    // touchesEdge(S) = some p in S misses a neighbour link
    scene.addMethod("touchesEdge")
        .parameters(parameter("set", PixelSet()))
        .returnType(_(std.Boolean))
        .instructions(
            var_("result") = false_(),
            eachPixel("p",
                if_(p_("set")("contains")("value", *var_("p")))
                    .then_(fourWays([&](CellI& d) -> Ast::Base& {
                        return if_(missing(*var_("p"), _(d))).then_(var_("result") = true_());
                    }))),
            return_(*var_("result")));

    // region(p) = closure(p, colorClass(p.color))
    scene.addMethod("region")
        .parameters(parameter("seed", "arc::Pixel"))
        .returnType(PixelSet())
        .instructions(
            return_(self()("closure")("seed", p_("seed"))("allowed", self()("colorClass")("color", p_("seed") / "color"))("eight", false_())));

    // regions = { region(p) | p }, each once
    scene.addMethod("regions")
        .returnType(SetList())
        .instructions(
            var_("result") = new_(SetList(), "constructor"),
            var_("seen")   = new_(PixelSet(), "constructor"),
            eachPixel("p",
                if_(not_(var_("seen")("contains")("value", *var_("p"))))
                    .then_(block(
                        var_("r") = self()("region")("seed", *var_("p")),
                        var_("result")("add")("value", *var_("r")),
                        eachPixel("q",
                            if_(var_("r")("contains")("value", *var_("q")))
                                .then_(var_("seen")("add")("value", *var_("q"))))))),
            return_(*var_("result")));

    scene.addMethod("colorOf")
        .parameters(parameter("set", PixelSet()))
        .returnType("arc::Color")
        .instructions(return_(p_("set")("first") / "color"));

    // area(S) = |S|
    scene.addMethod("area")
        .parameters(parameter("set", PixelSet()))
        .returnType(_(std.Number))
        .instructions(return_(p_("set")("size")));

    scene.addMethod("newGridList")
        .returnType(tt_("std::List", "valueType", "arc::Grid"))
        .instructions(return_(new_(tt_("std::List", "valueType", "arc::Grid"), "constructor")));

    scene.addMethod("addGrid")
        .parameters(
            parameter("grids", tt_("std::List", "valueType", "arc::Grid")),
            parameter("grid", "arc::Grid"))
        .instructions(p_("grids")("add")("value", p_("grid")));

    // backgroundOver(G) = the color with the most pixels over all grids of a task
    scene.addMethod("backgroundOver")
        .parameters(parameter("grids", tt_("std::List", "valueType", "arc::Grid")))
        .returnType("arc::Color")
        .instructions(
            var_("counts") = new_(tt_("std::Map", "keyType", "arc::Color", "valueType", "std::Number"), "constructor"),
            var_("colors") = new_(tt_("std::List", "valueType", "arc::Color"), "constructor"),
            eachIn("g", p_("grids"),
                eachPixelFrom("p", (*var_("g") / "pixels") / "first", block(
                    var_("c") = *var_("p") / "color",
                    if_(var_("counts")("hasKey")("key", *var_("c")))
                        .then_(block(
                            var_("n") = var_("counts")("getValue")("key", *var_("c")),
                            var_("counts")("remove")("key", *var_("c")),
                            var_("counts")("add")("key", *var_("c"))("value", add(*var_("n"), _(_1_)))))
                        .else_(block(
                            var_("counts")("add")("key", *var_("c"))("value", _(_1_)),
                            var_("colors")("add")("value", *var_("c"))))))),
            var_("best")      = _(_0_),
            var_("bestColor") = (*var_("colors") / "first") / "value",
            eachIn("k", *var_("colors"), block(
                var_("m") = var_("counts")("getValue")("key", *var_("k")),
                if_(greaterThan(*var_("m"), *var_("best")))
                    .then_(block(
                        var_("best")      = *var_("m"),
                        var_("bestColor") = *var_("k"))))),
            return_(*var_("bestColor")));

    // object(p) = closure(p, colorClass(p.color), eight): the figure is 8-connected
    scene.addMethod("object")
        .parameters(parameter("seed", "arc::Pixel"))
        .returnType(PixelSet())
        .instructions(
            return_(self()("closure")("seed", p_("seed"))("allowed", self()("colorClass")("color", p_("seed") / "color"))("eight", true_())));

    // objects(bg) = { object(p) | p.color != bg }, each once
    scene.addMethod("objects")
        .parameters(parameter("background", "arc::Color"))
        .returnType(SetList())
        .instructions(
            var_("result") = new_(SetList(), "constructor"),
            var_("seen")   = new_(PixelSet(), "constructor"),
            eachPixel("p",
                if_(notSame(*var_("p") / "color", p_("background")))
                    .then_(if_(not_(var_("seen")("contains")("value", *var_("p"))))
                            .then_(block(
                                var_("o") = self()("object")("seed", *var_("p")),
                                var_("result")("add")("value", *var_("o")),
                                eachPixel("q",
                                    if_(var_("o")("contains")("value", *var_("q")))
                                        .then_(var_("seen")("add")("value", *var_("q")))))))),
            return_(*var_("result")));

    // exposed(p, d, S) = p has no neighbour at d, or that neighbour is outside S
    scene.addMethod("exposed")
        .parameters(
            parameter("pixel", "arc::Pixel"),
            parameter("direction", _(std.Direction)),
            parameter("set", PixelSet()))
        .returnType(_(std.Boolean))
        .instructions(
            if_(missing(p_("pixel"), p_("direction")))
                .then_(return_(true_())),
            return_(not_(p_("set")("contains")("value", p_("pixel") / p_("direction")))));

    // border(S) = { p in S | exposed in some direction }
    scene.addMethod("border")
        .parameters(parameter("set", PixelSet()))
        .returnType(PixelSet())
        .instructions(
            var_("result") = new_(PixelSet(), "constructor"),
            eachPixel("p",
                if_(p_("set")("contains")("value", *var_("p")))
                    .then_(fourWays([&](CellI& d) -> Ast::Base& {
                        return if_(self()("exposed")("pixel", *var_("p"))("direction", _(d))("set", p_("set")))
                            .then_(var_("result")("add")("value", *var_("p")));
                    }))),
            return_(*var_("result")));

    // holes(O) = { c in components(complement(O)) | not touchesEdge(c) }
    scene.addMethod("holes")
        .parameters(parameter("object", PixelSet()))
        .returnType(SetList())
        .instructions(
            var_("result") = new_(SetList(), "constructor"),
            eachIn("c", self()("components")("allowed", self()("complement")("set", p_("object"))),
                if_(not_(self()("touchesEdge")("set", *var_("c"))))
                    .then_(var_("result")("add")("value", *var_("c")))),
            return_(*var_("result")));

    // holeCount(O) = |holes(O)|
    scene.addMethod("holeCount")
        .parameters(parameter("object", PixelSet()))
        .returnType(_(std.Number))
        .instructions(return_(self()("holes")("object", p_("object"))("size")));

    // fill(S, c): every p in S gets color c on the paint layer
    scene.addMethod("fill")
        .parameters(
            parameter("set", PixelSet()),
            parameter("color", "arc::Color"),
            parameter("paint", Paint()))
        .instructions(
            eachPixel("p",
                if_(p_("set")("contains")("value", *var_("p")))
                    .then_(p_("paint")("add")("key", *var_("p"))("value", p_("color")))));

    scene.addMethod("painted")
        .parameters(
            parameter("paint", Paint()),
            parameter("pixel", "arc::Pixel"))
        .returnType("arc::Color")
        .instructions(
            if_(p_("paint")("hasKey")("key", p_("pixel")))
                .then_(return_(p_("paint")("getValue")("key", p_("pixel")))),
            return_(p_("pixel") / "color"));

    // fillHoles(c, bg): fill(h, c) for every hole h of every object
    scene.addMethod("fillHoles")
        .parameters(
            parameter("color", "arc::Color"),
            parameter("background", "arc::Color"))
        .returnType(Paint())
        .instructions(
            var_("paint") = new_(Paint(), "constructor"),
            eachIn("o", self()("objects")("background", p_("background")),
                eachIn("h", self()("holes")("object", *var_("o")),
                    self()("fill")("set", *var_("h"))("color", p_("color"))("paint", *var_("paint")))),
            return_(*var_("paint")));

    // at(x, y): walk right x times and down y times from the first pixel
    scene.addMethod("at")
        .parameters(
            parameter("x", _(std.Number)),
            parameter("y", _(std.Number)))
        .returnType("arc::Pixel")
        .instructions(
            var_("p") = ((m_("grid") / "pixels") / "first") / "value",
            var_("i") = _(_0_),
            while_(lessThan(*var_("i"), p_("x")))
                .do_(block(
                    var_("p") = *var_("p") / _(id.directions.right),
                    var_("i") = add(*var_("i"), _(_1_)))),
            var_("i") = _(_0_),
            while_(lessThan(*var_("i"), p_("y")))
                .do_(block(
                    var_("p") = *var_("p") / _(id.directions.down),
                    var_("i") = add(*var_("i"), _(_1_)))),
            return_(*var_("p")));

    // squared(X, Y): the grid as a pattern of itself; block (X/w, Y/h) empty -> background, else the inner pixel (X mod w, Y mod h)
    scene.addMethod("squared")
        .parameters(
            parameter("x", _(std.Number)),
            parameter("y", _(std.Number)),
            parameter("background", "arc::Color"))
        .returnType("arc::Color")
        .instructions(
            var_("bx") = divide(p_("x"), m_("grid") / "width"),
            var_("by") = divide(p_("y"), m_("grid") / "height"),
            var_("ix") = subtract(p_("x"), multiply(*var_("bx"), m_("grid") / "width")),
            var_("iy") = subtract(p_("y"), multiply(*var_("by"), m_("grid") / "height")),
            if_(same(self()("at")("x", *var_("bx"))("y", *var_("by")) / "color", p_("background")))
                .then_(return_(p_("background"))),
            return_(self()("at")("x", *var_("ix"))("y", *var_("iy")) / "color"));

    // filled(bx, by, n): block (bx, by) of size n holds a non-background pixel
    scene.addMethod("filled")
        .parameters(
            parameter("bx", _(std.Number)),
            parameter("by", _(std.Number)),
            parameter("n", _(std.Number)),
            parameter("background", "arc::Color"))
        .returnType(_(std.Boolean))
        .instructions(
            var_("y") = _(_0_),
            while_(lessThan(*var_("y"), p_("n")))
                .do_(block(
                    var_("x") = _(_0_),
                    while_(lessThan(*var_("x"), p_("n")))
                        .do_(block(
                            if_(notSame(self()("at")("x", add(multiply(p_("bx"), p_("n")), *var_("x")))("y", add(multiply(p_("by"), p_("n")), *var_("y"))) / "color", p_("background")))
                                .then_(return_(true_())),
                            var_("x") = add(*var_("x"), _(_1_)))),
                    var_("y") = add(*var_("y"), _(_1_)))),
            return_(false_()));

    // selfSimilar(n): the block pattern equals the pixel pattern inside every filled block
    scene.addMethod("selfSimilar")
        .parameters(
            parameter("n", _(std.Number)),
            parameter("background", "arc::Color"))
        .returnType(_(std.Boolean))
        .instructions(
            var_("side") = multiply(p_("n"), p_("n")),
            if_(notSame(m_("grid") / "width", *var_("side")))
                .then_(return_(false_())),
            if_(notSame(m_("grid") / "height", *var_("side")))
                .then_(return_(false_())),
            var_("Y") = _(_0_),
            while_(lessThan(*var_("Y"), *var_("side")))
                .do_(block(
                    var_("X") = _(_0_),
                    while_(lessThan(*var_("X"), *var_("side")))
                        .do_(block(
                            var_("bx")     = divide(*var_("X"), p_("n")),
                            var_("by")     = divide(*var_("Y"), p_("n")),
                            var_("ix")     = subtract(*var_("X"), multiply(*var_("bx"), p_("n"))),
                            var_("iy")     = subtract(*var_("Y"), multiply(*var_("by"), p_("n"))),
                            var_("expect") = false_(),
                            if_(self()("filled")("bx", *var_("bx"))("by", *var_("by"))("n", p_("n"))("background", p_("background")))
                                .then_(var_("expect") = self()("filled")("bx", *var_("ix"))("by", *var_("iy"))("n", p_("n"))("background", p_("background"))),
                            var_("is") = notSame(self()("at")("x", *var_("X"))("y", *var_("Y")) / "color", p_("background")),
                            if_(notSame(*var_("is"), *var_("expect")))
                                .then_(return_(false_())),
                            var_("X") = add(*var_("X"), _(_1_)))),
                    var_("Y") = add(*var_("Y"), _(_1_)))),
            return_(true_()));
}

class NotionsLib : public Library
{
public:
    NotionsLib(World& w, Ast::Scope& parentScope) :
        Library(w, parentScope, "notions")
    {
        NotionsAst ast(w, parentScope.add<Ast::Scope>("notions"));
    }
};

// ---------------------------------------------------------------------------
// Independent reference, plain C++, used only to check the derived cells.

struct Ref
{
    int w = 0, h = 0;
    std::vector<int> c;

    std::vector<int> nbrs(int i, bool eight) const
    {
        std::vector<int> r;
        const int x = i % w, y = i / w;
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                if ((dx == 0 && dy == 0) || (!eight && dx != 0 && dy != 0)) continue;
                if (x + dx >= 0 && x + dx < w && y + dy >= 0 && y + dy < h) r.push_back(i + dx + dy * w);
            }
        return r;
    }
    std::vector<std::set<int>> components(const std::set<int>& allowed, bool eight) const
    {
        std::vector<std::set<int>> out;
        std::set<int> seen;
        for (int s : allowed) {
            if (seen.count(s)) continue;
            std::set<int> comp { s };
            std::vector<int> st { s };
            while (!st.empty()) {
                const int p = st.back();
                st.pop_back();
                for (int q : nbrs(p, eight))
                    if (allowed.count(q) && !comp.count(q)) comp.insert(q), st.push_back(q);
            }
            seen.insert(comp.begin(), comp.end());
            out.push_back(comp);
        }
        return out;
    }
    std::vector<std::set<int>> sameColor(bool eight, int skip) const
    {
        std::vector<std::set<int>> out;
        for (int col = 0; col < 10; ++col) {
            if (col == skip) continue;
            std::set<int> cls;
            for (int i = 0; i < w * h; ++i)
                if (c[i] == col) cls.insert(i);
            for (auto& r : components(cls, eight)) out.push_back(r);
        }
        return out;
    }
    bool atEdge(int p) const { return p % w == 0 || p / w == 0 || p % w == w - 1 || p / w == h - 1; }
    int border(const std::set<int>& s) const
    {
        int n = 0;
        for (int p : s) {
            bool exposed = atEdge(p);
            for (int q : nbrs(p, false)) exposed = exposed || !s.count(q);
            n += exposed;
        }
        return n;
    }
    int holes(const std::set<int>& o) const
    {
        std::set<int> rest;
        for (int i = 0; i < w * h; ++i)
            if (!o.count(i)) rest.insert(i);
        int n = 0;
        for (auto& comp : components(rest, false)) {
            bool edge = false;
            for (int p : comp) edge = edge || atEdge(p);
            n += !edge;
        }
        return n;
    }
};

Ref refOf(const nlohmann::json& g)
{
    Ref r;
    r.h = (int)g.size();
    r.w = (int)g[0].size();
    for (auto& row : g)
        for (auto& v : row) r.c.push_back(v.get<int>());
    return r;
}

int refBackground(const std::vector<Ref>& grids)
{
    std::vector<int> order;
    std::map<int, int> n;
    for (auto& g : grids)
        for (int v : g.c)
            if (n[v]++ == 0) order.push_back(v);
    int best = 0, bc = order.front();
    for (int v : order)
        if (n[v] > best) best = n[v], bc = v;
    return bc;
}

std::string signature(std::vector<std::vector<int>> rows)
{
    std::sort(rows.begin(), rows.end());
    std::ostringstream s;
    for (auto& r : rows) {
        s << "(";
        for (size_t i = 0; i < r.size(); ++i) s << (i ? "," : "") << r[i];
        s << ")";
    }
    return s.str();
}

struct Cellular
{
    World& w;
    CellI& sceneStruct;
    std::vector<CellI*> colors;

    int colorIndex(CellI& c) const
    {
        for (int i = 0; i < (int)colors.size(); ++i)
            if (colors[i] == &c) return i;
        return -1;
    }
    static int num(CellI& c) { return static_cast<Number&>(c).value(); }

    template <typename Fn>
    void eachInList(CellI& list, Fn fn) const
    {
        if (!list.has(w.id.first)) return;
        CellI* node = &list[w.id.first];
        while (true) {
            fn((*node)[w.id.value]);
            if (!node->has(w.id.next)) break;
            node = &(*node)[w.id.next];
        }
    }
};

struct LoadedGrid
{
    std::string label;
    nlohmann::json json;
    Ref ref;
    std::unique_ptr<native::Grid> native;
    std::unique_ptr<cells::arc::Grid> cell;
};

std::unique_ptr<LoadedGrid> load(World& w, const std::string& label, const nlohmann::json& j)
{
    auto g    = std::make_unique<LoadedGrid>();
    g->label  = label;
    g->json   = j;
    g->ref    = refOf(j);
    g->native = std::make_unique<native::Grid>(label, j.dump());
    g->cell   = std::make_unique<cells::arc::Grid>(w, *g->native);
    return g;
}

} // namespace

nlohmann::json deriveNotions(World& w, const std::string& trainingDir, const std::vector<std::string>& taskIds)
{
    Ast::Scope rootScope(w, "notionsRoot");
    Compiler compiler(w);
    NotionsLib lib(w, rootScope);
    lib.include(w.stdLib());
    lib.include(w.arcLib());
    compiler.compile(lib);

    auto& C = w.arc.Color;
    Cellular d { w, lib.getStruct("notions::Scene"), { &C.black, &C.blue, &C.red, &C.green, &C.yellow, &C.grey, &C.fuschia, &C.orange, &C.teal, &C.brown } };

    nlohmann::json report = nlohmann::json::array();
    for (const std::string& taskId : taskIds) {
        std::ifstream in(trainingDir + "/" + taskId + ".json");
        if (!in) {
            report.push_back({ { "task", taskId }, { "error", "not found" } });
            continue;
        }
        const nlohmann::json task = nlohmann::json::parse(in);
        nlohmann::json taskOut    = { { "task", taskId }, { "grids", nlohmann::json::array() }, { "checks", nlohmann::json::object() } };
        try {
            std::vector<std::unique_ptr<LoadedGrid>> trainGrids;
            for (size_t i = 0; i < task["train"].size(); ++i) {
                trainGrids.push_back(load(w, "train " + std::to_string(i) + " input", task["train"][i]["input"]));
                trainGrids.push_back(load(w, "train " + std::to_string(i) + " output", task["train"][i]["output"]));
            }

            Object firstScene(w, d.sceneStruct, w.name("constructor"), Param { "grid", *trainGrids.front()->cell });
            CellI& gridList = firstScene.method(w.name("newGridList"));
            std::vector<Ref> refs;
            for (auto& g : trainGrids) {
                firstScene.method(w.name("addGrid"), Param { "grids", gridList }, Param { "grid", *g->cell });
                refs.push_back(g->ref);
            }
            CellI& bgCell     = firstScene.method(w.name("backgroundOver"), Param { "grids", gridList });
            const int bg      = d.colorIndex(bgCell);
            const int refBg   = refBackground(refs);
            taskOut["background"] = { { "derived", bg }, { "reference", refBg }, { "ok", bg == refBg } };

            for (auto& lg : trainGrids) {
                const auto t0 = std::chrono::steady_clock::now();
                nlohmann::json g = { { "grid", lg->label } };
                try {
                    const Ref& ref = lg->ref;
                    Object scene(w, d.sceneStruct, w.name("constructor"), Param { "grid", *lg->cell });
                    std::vector<std::vector<int>> mineRegions, refRegions, mineObjects, refObjects;
                    d.eachInList(scene.method(w.name("regions")), [&](CellI& r) {
                        mineRegions.push_back({ d.colorIndex(scene.method(w.name("colorOf"), Param { "set", r })), Cellular::num(scene.method(w.name("area"), Param { "set", r })) });
                    });
                    d.eachInList(scene.method(w.name("objects"), Param { "background", bgCell }), [&](CellI& o) {
                        mineObjects.push_back({ d.colorIndex(scene.method(w.name("colorOf"), Param { "set", o })),
                            Cellular::num(scene.method(w.name("area"), Param { "set", o })),
                            Cellular::num(scene.method(w.name("border"), Param { "set", o })[w.id.size]),
                            Cellular::num(scene.method(w.name("holeCount"), Param { "object", o })) });
                    });
                    for (auto& r : ref.sameColor(false, -1)) refRegions.push_back({ ref.c[*r.begin()], (int)r.size() });
                    for (auto& o : ref.sameColor(true, refBg)) refObjects.push_back({ ref.c[*o.begin()], (int)o.size(), ref.border(o), ref.holes(o) });
                    g["regions"] = { { "derived", signature(mineRegions) }, { "reference", signature(refRegions) } };
                    g["objects"] = { { "derived", signature(mineObjects) }, { "reference", signature(refObjects) } };
                    g["ok"]      = signature(mineRegions) == signature(refRegions) && signature(mineObjects) == signature(refObjects);
                } catch (const char* e) {
                    g["error"] = e;
                } catch (const std::exception& e) {
                    g["error"] = e.what();
                }
                g["ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                taskOut["grids"].push_back(g);
            }

            auto pairCheck = [&](const std::string& name, auto&& predict) {
                nlohmann::json pairs = nlohmann::json::array();
                bool all             = true;
                for (const char* part : { "train", "test" })
                    for (size_t i = 0; i < task[part].size(); ++i) {
                        if (!task[part][i].contains("output")) continue;
                        const std::string label = std::string(part) + " " + std::to_string(i);
                        try {
                            auto input  = load(w, label + " input", task[part][i]["input"]);
                            auto output = load(w, label + " output", task[part][i]["output"]);
                            const bool ok = predict(*input, *output);
                            pairs.push_back({ { "pair", label }, { "ok", ok } });
                            all = all && ok;
                        } catch (const char* e) {
                            pairs.push_back({ { "pair", label }, { "error", e } });
                            all = false;
                        }
                    }
                taskOut["checks"][name] = { { "ok", all }, { "pairs", pairs } };
            };

            pairCheck("output = fillHoles(input, yellow)", [&](LoadedGrid& in, LoadedGrid& out) {
                if (in.ref.w != out.ref.w || in.ref.h != out.ref.h) return false;
                Object scene(w, d.sceneStruct, w.name("constructor"), Param { "grid", *in.cell });
                CellI& paint = scene.method(w.name("fillHoles"), Param { "color", C.yellow }, Param { "background", bgCell });
                for (int y = 0; y < in.ref.h; ++y)
                    for (int x = 0; x < in.ref.w; ++x)
                        if (d.colorIndex(scene.method(w.name("painted"), Param { "paint", paint }, Param { "pixel", in.cell->getPixel(x, y) })) != out.ref.c[y * out.ref.w + x]) return false;
                return true;
            });

            pairCheck("output = squared(input)", [&](LoadedGrid& in, LoadedGrid& out) {
                if (out.ref.w != in.ref.w * in.ref.w || out.ref.h != in.ref.h * in.ref.h) return false;
                Object scene(w, d.sceneStruct, w.name("constructor"), Param { "grid", *in.cell });
                for (int y = 0; y < out.ref.h; ++y)
                    for (int x = 0; x < out.ref.w; ++x) {
                        CellI& c = scene.method(w.name("squared"), Param { "x", w.pools.numbers.get(x) }, Param { "y", w.pools.numbers.get(y) }, Param { "background", bgCell });
                        if (d.colorIndex(c) != out.ref.c[y * out.ref.w + x]) return false;
                    }
                return true;
            });

            pairCheck("selfSimilar(output)", [&](LoadedGrid&, LoadedGrid& out) {
                int n = 1;
                while (n * n < out.ref.w) ++n;
                Object scene(w, d.sceneStruct, w.name("constructor"), Param { "grid", *out.cell });
                return &scene.method(w.name("selfSimilar"), Param { "n", w.pools.numbers.get(n) }, Param { "background", bgCell }) == &w.true_;
            });

            pairCheck("selfSimilar(input)", [&](LoadedGrid& in, LoadedGrid&) {
                int n = 1;
                while (n * n < in.ref.w) ++n;
                Object scene(w, d.sceneStruct, w.name("constructor"), Param { "grid", *in.cell });
                return &scene.method(w.name("selfSimilar"), Param { "n", w.pools.numbers.get(n) }, Param { "background", bgCell }) == &w.true_;
            });
        } catch (const char* e) {
            taskOut["error"] = e;
        } catch (const std::exception& e) {
            taskOut["error"] = e.what();
        }
        report.push_back(taskOut);
    }
    return report;
}

} // namespace arc
} // namespace infocell
