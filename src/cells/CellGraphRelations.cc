#include "CellGraphRelations.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>

namespace infocell::cells::relations {

namespace {

NumPtr node(Num::Op op, NumPtr a = nullptr, NumPtr b = nullptr, int value = 0)
{
    return std::make_shared<const Num>(Num { op, value, std::move(a), std::move(b) });
}

NumPtr k(int v) { return node(Num::Const, nullptr, nullptr, v); }
NumPtr var(Num::Op op) { return node(op); }
NumPtr operator+(NumPtr a, NumPtr b) { return node(Num::Add, std::move(a), std::move(b)); }
NumPtr operator-(NumPtr a, NumPtr b) { return node(Num::Sub, std::move(a), std::move(b)); }
NumPtr operator*(NumPtr a, NumPtr b) { return node(Num::Mul, std::move(a), std::move(b)); }
NumPtr operator/(NumPtr a, NumPtr b) { return node(Num::Div, std::move(a), std::move(b)); }
NumPtr operator%(NumPtr a, NumPtr b) { return node(Num::Mod, std::move(a), std::move(b)); }
NumPtr eq(NumPtr a, NumPtr b) { return node(Num::Eq, std::move(a), std::move(b)); }
NumPtr le(NumPtr a, NumPtr b) { return node(Num::Le, std::move(a), std::move(b)); }
NumPtr both(NumPtr a, NumPtr b) { return node(Num::And, std::move(a), std::move(b)); }

RelPtr make(Rel r) { return std::make_shared<const Rel>(std::move(r)); }

RelPtr at(Grid grid, NumPtr x, NumPtr y, Read read = Read::Cell, NumPtr when = nullptr)
{
    Rel r;
    r.kind = Rel::At, r.grid = grid, r.read = read, r.x = std::move(x), r.y = std::move(y), r.when = std::move(when);
    return make(std::move(r));
}

RelPtr ray(int dx, int dy, Stop stop, Read read)
{
    Rel r;
    r.kind = Rel::Ray, r.dx = dx, r.dy = dy, r.stop = stop, r.read = read;
    return make(std::move(r));
}

RelPtr group(Rel::Kind kind, std::vector<RelPtr> parts, bool all = false, NumPtr when = nullptr)
{
    Rel r;
    r.kind = kind, r.parts = std::move(parts), r.all = all, r.when = std::move(when);
    return make(std::move(r));
}

RelPtr pick(Population population)
{
    Rel r;
    r.kind = Rel::Pick, r.pick = population;
    return make(std::move(r));
}

RelPtr value(NumPtr x)
{
    Rel r;
    r.kind = Rel::Value, r.x = std::move(x);
    return make(std::move(r));
}

RelPtr lattice()
{
    Rel r;
    r.kind = Rel::Lattice;
    return make(std::move(r));
}

constexpr int kVars = Num::Bg - Num::X + 1;
using Vars          = std::array<int64_t, kVars>;

int64_t eval(const Num& n, const Vars& v)
{
    if (n.op == Num::Const)
        return n.value;
    if (n.op <= Num::Bg)
        return v[static_cast<size_t>(n.op - Num::X)];
    if (!n.a || !n.b)
        return kNone;
    int64_t a = eval(*n.a, v), b = eval(*n.b, v);
    if (a == kNone || b == kNone)
        return kNone;
    switch (n.op) {
    case Num::Add: return a + b;
    case Num::Sub: return a - b;
    case Num::Mul: return a * b;
    case Num::Div: return b ? a / b : kNone;
    case Num::Mod: return b ? a % b : kNone;
    case Num::Eq: return a == b;
    case Num::Le: return a <= b;
    default: return a && b;
    }
}

bool variesByPixel(const Num* n)
{
    return n && (n->op == Num::X || n->op == Num::Y || n->op == Num::Color ||
                 variesByPixel(n->a.get()) || variesByPixel(n->b.get()));
}

bool usesColor(const Num* n)
{
    return n && (n->op == Num::Color || usesColor(n->a.get()) || usesColor(n->b.get()));
}

size_t numBits(const Num* n)
{
    if (!n)
        return 0;
    size_t own = 5 + (n->op == Num::Const ? 1 + static_cast<size_t>(std::bit_width(static_cast<unsigned>(std::abs(n->value)))) : 0);
    return own + numBits(n->a.get()) + numBits(n->b.get());
}

struct Eval
{
    const Frame& f;
    const std::vector<int>& colors;
    size_t n() const { return f.pixels.size(); }

    Vars vars(size_t i) const
    {
        int64_t x = static_cast<int64_t>(i % static_cast<size_t>(f.w)), y = static_cast<int64_t>(i / static_cast<size_t>(f.w));
        return { x, y, f.w, f.h, f.sw, f.sh, f.pw, f.ph, colors.empty() ? kNone : colors[i], f.bg };
    }

    int64_t read(Read r, size_t origin, size_t target) const
    {
        switch (r) {
        case Read::Cell: return f.pixels[target];
        case Read::Color: return colors[target];
        default: return f.owners[target] && f.owners[target] != f.owners[origin] ? f.owners[target] : kNone;
        }
    }

    Column at(const Rel& r) const
    {
        Column out(n(), kNone);
        if (!r.x || !r.y)
            return out;
        int gw = r.grid == Grid::Self ? f.w : r.grid == Grid::Source ? f.sw : f.pw;
        int gh = r.grid == Grid::Self ? f.h : r.grid == Grid::Source ? f.sh : f.ph;
        if (gw <= 0 || gh <= 0)
            return out;
        for (size_t i = 0; i < n(); ++i) {
            Vars v    = vars(i);
            int64_t x = eval(*r.x, v), y = eval(*r.y, v);
            if (x == kNone || y == kNone || x < 0 || y < 0 || x >= gw || y >= gh)
                continue;
            auto j = static_cast<size_t>(y * gw + x);
            out[i] = r.grid == Grid::Self ? read(r.read, i, j) : r.grid == Grid::Source ? f.sourcePixels[j] : f.panels[j];
        }
        return out;
    }

    Column ray(const Rel& r) const
    {
        Column out(n(), kNone);
        if (r.dx == 0 && r.dy == 0)
            return out;
        auto inside = [&](int64_t x, int64_t y) { return x >= 0 && y >= 0 && x < f.w && y < f.h; };
        if (r.stop == Stop::OtherOwner) {
            for (size_t i = 0; i < n(); ++i) {
                int64_t own = f.owners[i];
                for (int64_t x = static_cast<int64_t>(i) % f.w + r.dx, y = static_cast<int64_t>(i) / f.w + r.dy; inside(x, y); x += r.dx, y += r.dy) {
                    auto j = static_cast<size_t>(y * f.w + x);
                    if (f.owners[j] && f.owners[j] != own) {
                        out[i] = read(r.read, i, j);
                        break;
                    }
                }
            }
            return out;
        }
        std::vector<char> done(n(), 0);
        std::vector<size_t> chain;
        for (size_t i = 0; i < n(); ++i) {
            chain.clear();
            int64_t found = kNone;
            for (size_t c = i;;) {
                if (done[c]) {
                    found = out[c];
                    break;
                }
                chain.push_back(c);
                int64_t x = static_cast<int64_t>(c) % f.w + r.dx, y = static_cast<int64_t>(c) / f.w + r.dy;
                if (!inside(x, y))
                    break;
                auto j = static_cast<size_t>(y * f.w + x);
                if (colors[j] != f.bg) {
                    found = read(r.read, c, j);
                    break;
                }
                c = j;
            }
            for (size_t c : chain)
                out[c] = found, done[c] = 1;
        }
        return out;
    }

    Column pick(const Rel& r) const
    {
        Column out(n(), kNone);
        if (r.pick == Population::Member) {
            for (const auto& [id, members] : f.holes)
                for (int64_t i : members)
                    if (i >= 0 && static_cast<size_t>(i) < n())
                        out[static_cast<size_t>(i)] = id;
            return out;
        }
        std::vector<int64_t> best(n(), INT64_MAX);
        for (const Box& b : f.objects) {
            int64_t area = (b.right - b.left + 1) * (b.bottom - b.top + 1);
            for (int64_t y = std::max<int64_t>(b.top, 0); y <= b.bottom && y < f.h; ++y)
                for (int64_t x = std::max<int64_t>(b.left, 0); x <= b.right && x < f.w; ++x) {
                    auto i = static_cast<size_t>(y * f.w + x);
                    if (f.owners[i] == b.id || area > best[i])
                        continue;
                    out[i]  = area == best[i] ? kNone : b.id;
                    best[i] = area;
                }
        }
        return out;
    }

    Column parts(const Rel& r) const
    {
        if (r.kind == Rel::Cases && std::none_of(r.parts.begin(), r.parts.end(),
                [](const auto& p) { return variesByPixel(p->when.get()); })) {
            for (const auto& p : r.parts)
                if (!p->when || eval(*p->when, vars(0)) > 0)
                    return run(*p, true);
            return Column(n(), kNone);
        }
        std::vector<Column> cols;
        for (const auto& p : r.parts)
            cols.push_back(run(*p));
        Column out(n(), kNone);
        for (size_t i = 0; i < n(); ++i) {
            if (r.kind == Rel::Cases) {
                Vars v = vars(i);
                for (size_t p = 0; p < cols.size(); ++p)
                    if (!r.parts[p]->when || eval(*r.parts[p]->when, v) > 0) {
                        out[i] = cols[p][i];
                        break;
                    }
                continue;
            }
            int64_t agreed = kNone;
            bool ok        = true;
            for (const auto& c : cols) {
                if (c[i] == kNone) {
                    ok = ok && !r.all && r.kind == Rel::Agree;
                    continue;
                }
                if (r.kind == Rel::First) {
                    agreed = c[i];
                    break;
                }
                ok     = ok && (agreed == kNone || agreed == c[i]);
                agreed = c[i];
            }
            out[i] = r.kind == Rel::First || ok ? agreed : kNone;
        }
        return out;
    }

    Column run(const Rel& r, bool guardPassed = false) const
    {
        if (std::any_of(r.parts.begin(), r.parts.end(), [](const auto& p) { return !p; }))
            return Column(n(), kNone);
        if (!guardPassed && r.when && r.kind != Rel::Cases && !variesByPixel(r.when.get())) {
            if (eval(*r.when, vars(0)) <= 0)
                return Column(n(), kNone);
            guardPassed = true;
        }
        Column out;
        switch (r.kind) {
        case Rel::At: out = at(r); break;
        case Rel::Ray: out = ray(r); break;
        case Rel::Pick: out = pick(r); break;
        case Rel::Value:
            out.assign(n(), kNone);
            if (!r.x)
                return out;
            for (size_t i = 0; i < n(); ++i)
                out[i] = eval(*r.x, vars(i));
            break;
        case Rel::Lattice: {
            auto period = periodicPattern(colors, f.w, f.h);
            out.assign(n(), kNone);
            for (size_t i = 0; i < period.size() && i < n(); ++i)
                out[i] = period[i];
            break;
        }
        default: out = parts(r);
        }
        if (!guardPassed && r.when && r.kind != Rel::Cases)
            for (size_t i = 0; i < n(); ++i)
                if (out[i] != kNone && eval(*r.when, vars(i)) <= 0)
                    out[i] = kNone;
        return out;
    }
};

std::vector<Relation> build()
{
    auto X = var(Num::X), Y = var(Num::Y), W = var(Num::W), H = var(Num::H), SW = var(Num::SW), SH = var(Num::SH);
    auto one = k(1), zero = k(0);
    std::vector<Relation> c;
    const std::array<const char*, 8> seen { "seenLeft", "seenRight", "seenUp", "seenDown", "seenUpLeft", "seenUpRight", "seenDownLeft", "seenDownRight" };
    const std::array<const char*, 8> look { "leftColor", "rightColor", "upColor", "downColor", "upLeftColor", "upRightColor", "downLeftColor", "downRightColor" };
    constexpr std::array<int, 8> dx { -1, 1, 0, 0, -1, 1, -1, 1 }, dy { 0, 0, -1, 1, -1, -1, 1, 1 };
    for (size_t d = 0; d < 8; ++d)
        c.push_back({ seen[d], ray(dx[d], dy[d], Stop::OtherOwner, Read::Owner), Out::Ref });
    std::vector<RelPtr> beside;
    for (size_t d = 0; d < 4; ++d)
        beside.push_back(at(Grid::Self, X + k(dx[d]), Y + k(dy[d]), Read::Owner));
    c.push_back({ "touching", group(Rel::Agree, beside), Out::Ref });
    c.push_back({ "boxOf", pick(Population::SmallestBox), Out::Ref });
    c.push_back({ "hole", pick(Population::Member), Out::Ref });
    c.push_back({ "mirrorXColor", at(Grid::Self, W - one - X, Y), Out::LiveColor });
    c.push_back({ "mirrorYColor", at(Grid::Self, X, H - one - Y), Out::LiveColor });
    c.push_back({ "halfTurnColor", at(Grid::Self, W - one - X, H - one - Y), Out::LiveColor });
    c.push_back({ "transposeColor", at(Grid::Self, Y, X, Read::Cell, eq(W, H)), Out::LiveColor });
    for (size_t d = 0; d < 8; ++d)
        c.push_back({ look[d], at(Grid::Self, X + k(dx[d]), Y + k(dy[d])), Out::LiveColor });
    const std::array<const char*, 4> bridge { "rowBridge", "columnBridge", "diagonalBridge", "antiDiagonalBridge" };
    constexpr std::array<int, 4> bx { 1, 0, 1, 1 }, by { 0, 1, 1, -1 };
    std::vector<RelPtr> bridges;
    for (size_t d = 0; d < 4; ++d) {
        bridges.push_back(group(Rel::Agree, { ray(-bx[d], -by[d], Stop::Foreground, Read::Color), ray(bx[d], by[d], Stop::Foreground, Read::Color) }, true, eq(var(Num::Color), var(Num::Bg))));
        c.push_back({ bridge[d], bridges.back(), Out::Int });
    }
    c.push_back({ "bridgeColor", group(Rel::First, bridges), Out::Int });
    c.push_back({ "periodColor", lattice(), Out::Int });
    c.push_back({ "tile", at(Grid::Source, X % SW, Y % SH), Out::Ref });
    c.push_back({ "block", group(Rel::Cases, { at(Grid::Source, X / (W / SW), Y / (H / SH), Read::Cell, both(eq(W % SW, zero), eq(H % SH, zero))), at(Grid::Source, X * (SW / W), Y * (SH / H), Read::Cell, both(eq(SW % W, zero), eq(SH % H, zero))) }), Out::Ref });
    c.push_back({ "inset", at(Grid::Source, X - (W - SW) / k(2), Y - (H - SH) / k(2), Read::Cell, both(eq((W - SW) % k(2), zero), eq((H - SH) % k(2), zero))), Out::Ref });
    c.push_back({ "part", at(Grid::Panels, X, Y, Read::Cell, both(eq(var(Num::PW), W), eq(var(Num::PH), H))), Out::Ref });
    c.push_back({ "tileX", value(X / SW), Out::Int });
    c.push_back({ "tileY", value(Y / SH), Out::Int });
    auto bounce = [&](NumPtr p, NumPtr s) { return p % s + (p / s) % k(2) * (s - one - k(2) * (p % s)); };
    c.push_back({ "bounce", at(Grid::Source, bounce(X, SW), bounce(Y, SH)), Out::Ref });
    c.push_back({ "turned", at(Grid::Source, Y % SW, X % SH), Out::Ref });
    for (int layer = 0; layer < 4; ++layer) {
        std::vector<RelPtr> gaps;
        for (int gap : { 0, 1 }) {
            auto g = k(gap), across = (SW + g) / (W + g), down = (SH + g) / (H + g);
            auto fits = both(both(eq((SW + g) % (W + g), zero), eq((SH + g) % (H + g), zero)), both(le(k(2), across * down), le(across * down, k(4))));
            gaps.push_back(at(Grid::Source, X + k(layer) % across * (W + g), Y + k(layer) / across * (H + g), Read::Cell, fits));
        }
        c.push_back({ "layer" + std::to_string(layer), group(Rel::Cases, gaps), Out::Ref });
    }
    return c;
}

}

const std::vector<Relation>& catalogue()
{
    static const std::vector<Relation> c = build();
    return c;
}

bool readsColor(const Rel& r)
{
    if (r.kind == Rel::Lattice || (r.kind == Rel::Ray && r.stop == Stop::Foreground) || r.read == Read::Color)
        return true;
    if (usesColor(r.x.get()) || usesColor(r.y.get()) || usesColor(r.when.get()))
        return true;
    return std::any_of(r.parts.begin(), r.parts.end(), [](const RelPtr& p) { return p && readsColor(*p); });
}

size_t bits(const Rel& r)
{
    size_t total = 3 + numBits(r.x.get()) + numBits(r.y.get()) + numBits(r.when.get());
    switch (r.kind) {
    case Rel::At: total += 4; break;
    case Rel::Ray: total += 5; break;
    case Rel::Agree: total += 1; break;
    case Rel::Pick: total += 1; break;
    default: break;
    }
    for (const auto& p : r.parts)
        if (p)
            total += bits(*p);
    return total;
}

Column evaluate(const Rel& r, const Frame& f, const std::vector<int>& colors)
{
    if (f.w <= 0 || f.pixels.empty())
        return {};
    const auto n = f.pixels.size();
    if (f.h <= 0 || size_t(f.w) * f.h != n || f.owners.size() != n ||
        (colors.size() != n && (!colors.empty() || readsColor(r))) ||
        (f.sw > 0 && f.sh > 0 && size_t(f.sw) * f.sh > f.sourcePixels.size()) ||
        (f.pw > 0 && f.ph > 0 && size_t(f.pw) * f.ph > f.panels.size()))
        return Column(n, kNone);
    return Eval { f, colors }.run(r);
}

std::vector<int8_t> periodicPattern(const std::vector<int>& g, int w, int h)
{
    std::array<int, 10> present {};
    for (int c : g)
        if (c >= 0 && c < 10)
            ++present[static_cast<size_t>(c)];
    std::vector<int8_t> out;
    for (int mask = -1; mask < 10; ++mask) {
        if (mask >= 0 && !present[static_cast<size_t>(mask)])
            continue;
        auto periodic = [&](int period, int lines, int length, auto&& at) {
            std::vector<int> first(static_cast<size_t>(period));
            for (int line = 0; line < lines; ++line) {
                std::fill(first.begin(), first.end(), -1);
                for (int i = 0; i < length; ++i) {
                    int c = at(line, i);
                    if (c == mask)
                        continue;
                    auto& v = first[static_cast<size_t>(i % period)];
                    if (v >= 0 && v != c)
                        return false;
                    v = c;
                }
            }
            return true;
        };
        std::vector<char> across(static_cast<size_t>(w + 1)), down(static_cast<size_t>(h + 1));
        for (int pw = 1; pw <= w; ++pw)
            across[static_cast<size_t>(pw)] = periodic(pw, h, w, [&](int y, int x) { return g[static_cast<size_t>(y * w + x)]; });
        for (int ph = 1; ph <= h; ++ph)
            down[static_cast<size_t>(ph)] = periodic(ph, w, h, [&](int x, int y) { return g[static_cast<size_t>(y * w + x)]; });
        int best = INT32_MAX;
        for (int ph = 1; ph <= h; ++ph)
            for (int pw = 1; pw <= w; ++pw) {
                if (!across[static_cast<size_t>(pw)] || !down[static_cast<size_t>(ph)] || ph * pw >= best || ph * pw < 2 || 2 * ph * pw > w * h)
                    continue;
                std::vector<int8_t> cell(static_cast<size_t>(ph * pw), -1);
                bool ok = true;
                for (int y = 0; y < h && ok; ++y)
                    for (int x = 0; x < w && ok; ++x) {
                        int c = g[static_cast<size_t>(y * w + x)];
                        if (c == mask)
                            continue;
                        auto& v = cell[static_cast<size_t>(y % ph * pw + x % pw)];
                        ok      = v < 0 || v == c;
                        v       = static_cast<int8_t>(c);
                    }
                if (!ok || std::find(cell.begin(), cell.end(), -1) != cell.end() || std::all_of(cell.begin(), cell.end(), [&](int8_t v) { return v == cell.front(); }))
                    continue;
                best = ph * pw;
                out.resize(g.size());
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        out[static_cast<size_t>(y * w + x)] = cell[static_cast<size_t>(y % ph * pw + x % pw)];
            }
        if (!out.empty())
            return out;
    }
    return out;
}

}
