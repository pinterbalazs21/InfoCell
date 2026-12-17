#include "LoopCorrespondence.h"

#include <algorithm>
#include <array>
#include <compare>
#include <cstdlib>
#include <iostream>
#include <map>
#include <set>
#include <tuple>

namespace infocell::cli::correspondence {
namespace {
using script::Grid;
using Point = std::pair<int, int>;
using Part = std::vector<Point>;
using Parts = std::vector<Part>;

Parts components(const Grid& g, int color, int connectivity)
{
    Grid seen = g;
    Parts parts;
    for (int y = 0; y < int(g.size()); ++y)
        for (int x = 0; x < int(g[y].size()); ++x) {
            if (seen[y][x] != color) continue;
            Part p { { x, y } };
            seen[y][x] = -1;
            for (size_t i = 0; i < p.size(); ++i) {
                auto [a, b] = p[i];
                for (int j = std::max(0, b - 1); j <= b + 1 && j < int(g.size()); ++j)
                    for (int k = std::max(0, a - 1); k <= a + 1 && k < int(g[j].size()); ++k) {
                        if (connectivity == 4 && j != b && k != a) continue;
                        if (seen[j][k] != color) continue;
                        seen[j][k] = -1;
                        p.emplace_back(k, j);
                    }
            }
            parts.push_back(std::move(p));
        }
    return parts;
}

struct View
{
    Grid mask;
    Part addresses;
};

Grid transpose(const Grid& g)
{
    Grid out(g.front().size(), std::vector<int>(g.size()));
    for (size_t y = 0; y < g.size(); ++y)
        for (size_t x = 0; x < g[y].size(); ++x) out[x][y] = g[y][x];
    return out;
}

void compressRows(View& v)
{
    std::vector<int> index;
    Grid rows;
    for (auto& row : v.mask) {
        if (rows.empty() || row != rows.back()) rows.push_back(row);
        index.push_back(int(rows.size()) - 1);
    }
    for (auto& [x, y] : v.addresses) {
        y = index[y];
        std::swap(x, y);
    }
    v.mask = transpose(rows);
}

View project(const Part& p, bool compress)
{
    auto [x0, y0] = p.front();
    int x1 = x0, y1 = y0;
    for (auto [x, y] : p) {
        x0 = std::min(x, x0);
        y0 = std::min(y, y0);
        x1 = std::max(x, x1);
        y1 = std::max(y, y1);
    }
    View v { Grid(y1 - y0 + 1, std::vector<int>(x1 - x0 + 1)), {} };
    for (auto [x, y] : p) {
        v.mask[y - y0][x - x0] = 1;
        v.addresses.emplace_back(x - x0, y - y0);
    }
    if (compress) {
        compressRows(v);
        compressRows(v);
    }
    return v;
}

Part arrangement(const Parts& parts)
{
    Part centers;
    std::set<int> xs, ys;
    for (auto& p : parts) {
        auto [xmin, xmax] = std::minmax_element(p.begin(), p.end());
        auto [ymin, ymax] = std::minmax_element(p.begin(), p.end(), [](Point a, Point b) { return a.second < b.second; });
        int x = xmin->first + xmax->first, y = ymin->second + ymax->second;
        centers.emplace_back(x, y);
        xs.insert(x);
        ys.insert(y);
    }
    for (auto& [x, y] : centers) {
        x = int(std::distance(xs.begin(), xs.find(x)));
        y = int(std::distance(ys.begin(), ys.find(y)));
    }
    return centers;
}

struct Template
{
    Grid mask;
    Grid colors;
};

Template makeTemplate(const Grid& g, const Part& p, bool compress)
{
    auto v = project(p, compress);
    Template t { v.mask, v.mask };
    for (size_t i = 0; i < p.size(); ++i) {
        auto [x, y] = p[i];
        auto [a, b] = v.addresses[i];
        t.colors[b][a] = g[y][x];
    }
    return t;
}

Grid transform(Grid grid, int pose)
{
    constexpr int order[] = { 0, 5, 3, 6, 1, 2, 4, 7 };
    pose = order[pose];
    if (pose & 4) grid = transpose(grid);
    if (pose & 2) std::reverse(grid.begin(), grid.end());
    if (pose & 1)
        for (auto& row : grid) std::reverse(row.begin(), row.end());
    return grid;
}

enum class ViewKind { Exact, Stretch, Group, Complete, Elastic, LocalElastic, Anchor, Address, Segment, Boxes, Panels, Legend, Periodic, PeriodicCrop };

enum class Axis { X, Y, Sum, Difference, EdgeX, EdgeY, Layer, Diamond };
constexpr const char* axisNames[] = { "x", "y", "x+y", "x-y", "edge-x", "edge-y", "layer", "diamond" };

struct Rule
{
    ViewKind kind;
    int conn, source, target, symmetry;
    auto operator<=>(const Rule&) const = default;

    int cost() const
    {
        if (kind == ViewKind::Address || kind == ViewKind::Complete) return 4;
        if (kind > ViewKind::Group) return 6 + (kind == ViewKind::LocalElastic || kind == ViewKind::PeriodicCrop);
        int attributes = (source >= 0) + (target >= 0);
        int transforms = symmetry == 1 ? 0 : symmetry == 4 ? 1 : 2;
        return 4 + (kind != ViewKind::Exact) + 3 * attributes + transforms;
    }

    std::string text() const
    {
        const char* names[] = { "exact", "stretch", "group", "union", "elastic", "elastic-local" };
        if (kind == ViewKind::Periodic) return "correspond by minimal period";
        if (kind == ViewKind::PeriodicCrop) return "correspond by minimal period, largest hidden panel";
        if (kind == ViewKind::Boxes) return source ? "correspond boxes center" : "correspond boxes origin";
        if (kind == ViewKind::Panels) return "correspond overlay panels";
        if (kind == ViewKind::Legend) return "correspond legend by color";
        if (kind == ViewKind::Anchor) return "correspond anchor conn=" + std::to_string(conn);
        if (kind == ViewKind::Address) return "correspond by " + std::string(axisNames[source]);
        if (kind == ViewKind::Segment) return "correspond by boundary segment pose=" + std::to_string(source);
        if (kind >= ViewKind::Complete) return std::string("correspond ") + names[int(kind)];
        return std::string("correspond ") + names[int(kind)] + " conn=" + std::to_string(conn)
            + " source=" + (source < 0 ? "remaining" : std::to_string(source))
            + " target=" + (target < 0 ? "largest foreground" : std::to_string(target))
            + " poses=" + std::to_string(symmetry);
    }
};

using Predictions = std::map<Rule, Grid>;

bool transport(Grid& out, const Parts& parts, const std::vector<View>& views, const std::vector<Template>& variants, int poses, bool group)
{
    bool found = false;
    for (size_t i = 0; i < views.size(); ++i) {
        const View& v = views[i];
        const Grid* colors = nullptr;
        for (int k = 0; k < poses; ++k) {
            if (variants[k].mask != v.mask) continue;
            if (colors && *colors != variants[k].colors) return false;
            colors = &variants[k].colors;
        }
        if (!colors) continue;
        found = true;
        for (size_t j = 0; j < v.addresses.size(); ++j) {
            auto [a, b] = v.addresses[j];
            if (group) {
                for (auto [x, y] : parts[j]) out[y][x] = (*colors)[b][a];
            } else {
                auto [x, y] = parts[i][j];
                out[y][x] = (*colors)[b][a];
            }
        }
    }
    return found;
}

std::optional<Grid> complete(const Grid& g, const std::array<Part, 10>& colors, int bg)
{
    std::set<Point> occupied;
    std::vector<std::tuple<int, int, int>> origins;
    for (int c = 0; c < 10; ++c) {
        if (c == bg || colors[c].empty()) continue;
        auto& p = colors[c];
        auto v = project(p, false);
        origins.emplace_back(p[0].first - v.addresses[0].first, p[0].second - v.addresses[0].second, c);
        occupied.insert(v.addresses.begin(), v.addresses.end());
    }
    if (origins.size() < 2) return {};
    Grid out = g;
    for (auto [x, y, c] : origins)
        for (auto [a, b] : occupied) {
            if (y + b >= int(g.size()) || x + a >= int(g[0].size())) return {};
            int& cell = out[y + b][x + a];
            if (cell != bg && cell != c) return {};
            cell = c;
        }
    return out;
}

template<class T>
bool resizeRuns(std::vector<T>& values, int n)
{
    if (int(values.size()) == n) return true;
    int start = 0, length = 0;
    for (int a = 0, b; a < int(values.size()); a = b) {
        b = a + 1;
        while (b < int(values.size()) && values[b] == values[a]) ++b;
        int center = int(values.size());
        int distance = std::abs(a + b - center);
        if (b - a > length || (b - a == length && distance < std::abs(2 * start + length - center))) {
            start = a;
            length = b - a;
        }
    }
    int delta = n - int(values.size());
    if (length + delta <= 0) return false;
    if (delta > 0) {
        T value = values[start];
        values.insert(values.begin() + start, delta, value);
    } else {
        values.erase(values.begin() + start, values.begin() + start - delta);
    }
    return true;
}

std::optional<Grid> elastic(const Grid& g, int bg, bool local)
{
    Grid binary = g;
    for (auto& row : binary)
        for (auto& c : row) c = c != bg;
    auto parts = components(binary, 1, 4);
    if (parts.size() < 2) return {};
    Grid pattern;
    std::vector<std::tuple<int, int, int, int, int>> targets;
    for (auto& p : parts) {
        auto view = project(p, false);
        int h = int(view.mask.size()), w = int(view.mask[0].size());
        int x = p[0].first, y = p[0].second;
        if (view.addresses[0] != Point { 0, 0 }) return {};
        int c = g[y][x];
        Grid patch(h, std::vector<int>(w));
        bool plain = true;
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) {
                if (!view.mask[j][i] && (!i || !j || i == w - 1 || j == h - 1)) return {};
                patch[j][i] = g[y + j][x + i];
                plain &= patch[j][i] == c;
            }
        if (plain)
            targets.emplace_back(p[0].first, p[0].second, w, h, c);
        else if (pattern.empty())
            pattern = std::move(patch);
        else
            return {};
    }
    if (pattern.empty() || targets.empty()) return {};
    Grid out = g;
    for (auto [x, y, w, h, color] : targets) {
        Grid patch = pattern;
        for (int n : { h, w }) {
            if (local) {
                patch = transpose(patch);
                for (auto& row : patch)
                    if (!resizeRuns(row, n)) return {};
            } else {
                auto start = patch.begin(), end = patch.end();
                auto plain = [&](auto& row) { return std::all_of(row.begin(), row.end(), [&](int v) { return v == pattern[0][0]; }); };
                while (start != end && plain(*start)) ++start;
                while (end != start && plain(*(end - 1))) --end;
                Grid core(start, end);
                int size = n - int(patch.size() - core.size());
                if (size <= 0 || core.empty() || !resizeRuns(core, size)) return {};
                auto pos = patch.erase(start, end);
                patch.insert(pos, core.begin(), core.end());
                patch = transpose(patch);
            }
        }
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i)
                out[y + j][x + i] = patch[j][i] == pattern[0][0] ? color : patch[j][i];
    }
    return out;
}

std::optional<Grid> anchored(const Grid& g, int bg, int conn)
{
    Grid binary = g;
    for (auto& row : binary)
        for (auto& c : row) c = c != bg;
    Parts parts = components(binary, 1, conn);
    std::array<std::vector<std::pair<size_t, Point>>, 10> index;
    for (size_t i = 0; i < parts.size(); ++i)
        if (parts[i].size() > 1)
            for (auto [x, y] : parts[i]) index[g[y][x]].push_back({ i, { x, y } });
    Grid out = g;
    bool changed = false;
    for (auto& p : parts) {
        if (p.size() != 1) continue;
        auto [x, y] = p.front();
        auto& candidates = index[g[y][x]];
        if (candidates.empty()) continue;
        std::optional<std::map<Point, int>> agreed;
        for (auto [id, origin] : candidates) {
            std::map<Point, int> edits;
            bool valid = true;
            for (auto [a, b] : parts[id]) {
                int i = a + x - origin.first, j = b + y - origin.second;
                if (i < 0 || j < 0 || j >= int(g.size()) || i >= int(g[0].size())) continue;
                if (g[j][i] == bg) edits[{ i, j }] = g[b][a];
                else if (g[j][i] != g[b][a]) valid = false;
            }
            if (!valid) continue;
            if (agreed && *agreed != edits) return {};
            agreed = std::move(edits);
        }
        if (!agreed) return {};
        for (auto [pos, color] : *agreed) {
            auto [i, j] = pos;
            if (out[j][i] != bg && out[j][i] != color) return {};
            out[j][i] = color;
            changed = true;
        }
    }
    if (!changed) return {};
    return out;
}

int address(Axis axis, int x, int y, int w, int h)
{
    int a = std::min(x, w - 1 - x), b = std::min(y, h - 1 - y);
    switch (axis) {
    case Axis::X: return x;
    case Axis::Y: return y;
    case Axis::Sum: return x + y;
    case Axis::Difference: return x - y;
    case Axis::EdgeX: return a;
    case Axis::EdgeY: return b;
    case Axis::Layer: return std::min(a, b);
    case Axis::Diamond: return a + b;
    }
    return 0;
}

void propagate(Predictions& answers, const Grid& g, int bg)
{
    int h = int(g.size()), w = int(g[0].size());
    for (int a = 0; a < int(std::size(axisNames)); ++a) {
        std::vector<int> table(2 * (w + h), -1);
        auto key = [&](int x, int y) { return address(Axis(a), x, y, w, h) + h; };
        bool valid = true;
        for (int y = 0; y < h && valid; ++y)
            for (int x = 0; x < w; ++x) {
                if (g[y][x] == bg) continue;
                auto& value = table[key(x, y)];
                if (value >= 0 && value != g[y][x]) {
                    valid = false;
                    break;
                }
                value = g[y][x];
            }
        if (!valid) continue;
        Grid out = g;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                if (table[key(x, y)] >= 0) out[y][x] = table[key(x, y)];
        if (out != g) answers[{ ViewKind::Address, 0, a, -1, 1 }] = std::move(out);
    }
    for (int k : { 0, 2, 4, 6 }) {
        auto out = transform(g, k);
        for (size_t x = 0; x < out[0].size(); ++x) {
            int value = out[0][x];
            if (value == bg) continue;
            for (auto& row : out) {
                if (row[x] == bg) row[x] = value;
                else value = row[x];
            }
        }
        out = transform(out, k);
        if (out != g) answers[{ ViewKind::Segment, 0, k, -1, 1 }] = std::move(out);
    }
}

void overlay(Predictions& answers, const Grid& g, const std::array<Part, 10>& colors, int bg)
{
    std::vector<std::tuple<int, int, int>> boxes;
    int w = 0, h = 0;
    for (int c = 0; c < 10; ++c) {
        if (c == bg || colors[c].empty()) continue;
        auto v = project(colors[c], false);
        int a = int(v.mask[0].size()), b = int(v.mask.size());
        boxes.emplace_back(a, b, c);
        w = std::max(w, a);
        h = std::max(h, b);
    }
    if (boxes.size() < 2) return;
    std::sort(boxes.begin(), boxes.end(), std::greater<>());
    for (size_t i = 1; i < boxes.size(); ++i)
        if (std::get<0>(boxes[i]) == std::get<0>(boxes[i - 1]) || std::get<1>(boxes[i]) > std::get<1>(boxes[i - 1])) return;
    for (int center : { 0, 1 }) {
        Grid out(h, std::vector<int>(w));
        for (auto [a, b, c] : boxes) {
            int dx = center * ((w - a) / 2), dy = center * ((h - b) / 2);
            for (int y = 0; y < b; ++y)
                std::fill_n(out[y + dy].begin() + dx, a, c);
        }
        answers[{ ViewKind::Boxes, 0, center, -1, 1 }] = std::move(out);
    }
}

void panels(Predictions& answers, const Grid& g, int bg)
{
    Grid binary = g;
    for (auto& row : binary)
        for (auto& c : row) c = c != bg;
    std::vector<Grid> patches;
    std::vector<Point> origins;
    auto parts = components(binary, 1, 4);
    for (auto& p : parts) {
        auto t = makeTemplate(g, p, false);
        int h = int(t.mask.size()), w = int(t.mask[0].size());
        if (int(p.size()) != w * h || p.size() < 2) continue;
        origins.push_back(p[0]);
        patches.push_back(std::move(t.colors));
    }
    if (patches.size() >= 2 && patches.size() == parts.size()) {
        auto& first = patches[0];
        std::array<int, 10> count {};
        for (auto& patch : patches) {
            if (patch.size() != first.size() || patch[0].size() != first[0].size()) return;
            for (auto& row : patch)
                for (int c : row) ++count[c];
        }
        int empty = int(std::max_element(count.begin(), count.end()) - count.begin());
        Grid out = first;
        for (auto& patch : patches)
            for (size_t y = 0; y < out.size(); ++y)
                for (size_t x = 0; x < out[y].size(); ++x) {
                    int c = patch[y][x];
                    if (c == empty) continue;
                    if (out[y][x] != empty && out[y][x] != c) return;
                    out[y][x] = c;
                }
        answers[{ ViewKind::Panels, 0, -1, -1, 1 }] = std::move(out);
    }
    if (patches.empty()) return;
    size_t i = 0;
    auto area = [&](size_t j) { return patches[j].size() * patches[j][0].size(); };
    for (size_t j = 1; j < patches.size(); ++j)
        if (area(j) > area(i)) i = j;
    for (size_t j = 0; j < patches.size(); ++j)
        if (j != i && area(j) == area(i)) return;
    auto& legend = patches[i];
    auto [x0, y0] = origins[i];
    int h = int(legend.size()), w = int(legend[0].size());
    std::array<Part, 10> instances;
    for (int y = 0; y < int(g.size()); ++y)
        for (int x = 0; x < int(g[y].size()); ++x)
            if (x < x0 || y < y0 || x >= x0 + w || y >= y0 + h) instances[g[y][x]].emplace_back(x, y);
    Grid out(h, std::vector<int>(w, bg));
    bool changed = false;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            int c = legend[y][x];
            if (instances[c].empty()) continue;
            auto view = project(instances[c], false);
            for (auto [a, b] : view.addresses) {
                int u = x + a - int(view.mask[0].size()) / 2, v = y + b - int(view.mask.size()) / 2;
                if (u < 0 || v < 0 || u >= w || v >= h || out[v][u] != bg) return;
                out[v][u] = c;
                changed = true;
            }
        }
    if (changed) answers[{ ViewKind::Legend, 0, -1, -1, 1 }] = std::move(out);
}

void periodic(Predictions& answers, const Grid& g, const std::array<Part, 10>& colors)
{
    int h = int(g.size()), w = int(g[0].size());
    std::array<bool, 10> hidden {};
    std::vector<std::tuple<int, int, int, int>> boxes;
    int missing = 0;
    for (int c = 0; c < 10; ++c) {
        auto& p = colors[c];
        if (p.size() < 4) continue;
        auto v = project(p, false);
        int a = int(v.mask[0].size()), b = int(v.mask.size());
        if (a < 2 || b < 2 || a * b != int(p.size())) continue;
        hidden[c] = true;
        missing += a * b;
        boxes.emplace_back(a * b, p[0].first, p[0].second, a);
    }
    if (boxes.empty() || missing == h * w) return;
    int best = (h * w - missing) / 2 + 1;
    Grid result;
    for (int dy = 1; dy <= h && dy <= best; ++dy)
        for (int dx = 1; dx <= w && dx * dy <= best; ++dx) {
            if (dx * dy * 2 > h * w - missing) break;
            Grid tile(dy, std::vector<int>(dx, -1));
            bool valid = true;
            for (int y = 0; y < h && valid; ++y)
                for (int x = 0; x < w; ++x) {
                    int c = g[y][x];
                    if (hidden[c]) continue;
                    int& value = tile[y % dy][x % dx];
                    if (value >= 0 && value != c) {
                        valid = false;
                        break;
                    }
                    value = c;
                }
            if (!valid) continue;
            Grid out = g;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    out[y][x] = tile[y % dy][x % dx];
                    if (out[y][x] < 0) valid = false;
                }
            if (!valid) continue;
            if (dx * dy == best && out != result) result.clear();
            else result = std::move(out);
            best = dx * dy;
        }
    if (result.empty()) return;
    answers[{ ViewKind::Periodic, 0, -1, -1, 1 }] = result;
    std::sort(boxes.rbegin(), boxes.rend());
    auto [area, x, y, width] = boxes.front();
    if (boxes.size() > 1 && std::get<0>(boxes[1]) == area) return;
    Grid patch;
    for (int j = y; j < y + area / width; ++j)
        patch.emplace_back(result[j].begin() + x, result[j].begin() + x + width);
    answers[{ ViewKind::PeriodicCrop, 0, -1, -1, 1 }] = std::move(patch);
}

Predictions enumerate(const Grid& g)
{
    Predictions answers;
    if (g.empty() || g[0].empty()) return answers;
    for (auto& row : g)
        if (row.size() != g[0].size() || std::any_of(row.begin(), row.end(), [](int c) { return c < 0 || c >= 10; })) return answers;
    std::array<Part, 10> byColor;
    for (int y = 0; y < int(g.size()); ++y)
        for (int x = 0; x < int(g[y].size()); ++x) byColor[g[y][x]].emplace_back(x, y);
    const auto smaller = [](const Part& a, const Part& b) { return a.size() < b.size(); };
    int bg = int(std::max_element(byColor.begin(), byColor.end(), smaller) - byColor.begin());
    periodic(answers, g, byColor);
    overlay(answers, g, byColor, bg);
    panels(answers, g, bg);
    propagate(answers, g, bg);
    for (int conn : { 4, 8 })
        if (auto out = anchored(g, bg, conn)) answers[{ ViewKind::Anchor, conn, -1, -1, 1 }] = std::move(*out);
    if (auto out = complete(g, byColor, bg)) answers[{ ViewKind::Complete, 0, -1, -1, 1 }] = std::move(*out);
    for (bool local : { false, true })
        if (auto out = elastic(g, g[0][0], local))
            answers[{ local ? ViewKind::LocalElastic : ViewKind::Elastic, 0, -1, -1, 1 }] = std::move(*out);
    size_t largest = 0;
    for (int c = 0; c < 10; ++c)
        if (c != bg) largest = std::max(largest, byColor[c].size());
    const bool unique = std::count_if(byColor.begin(), byColor.end(), [largest](const Part& p) { return p.size() == largest; }) == 1;
    for (int dst = 0; dst < 10; ++dst) {
        if (byColor[dst].size() < 2) continue;
        Part remaining;
        std::vector<int> sources;
        for (int c = 0; c < 10; ++c) {
            if (c == dst || byColor[c].empty()) continue;
            if (c != bg) remaining.insert(remaining.end(), byColor[c].begin(), byColor[c].end());
            if (byColor[c].size() >= 2) sources.push_back(c);
        }
        if (dst != bg && remaining.size() >= 2) sources.push_back(-1);
        for (int conn : { 4, 8 }) {
            auto parts = components(g, dst, conn);
            for (auto kind : { ViewKind::Exact, ViewKind::Stretch, ViewKind::Group }) {
                bool group = kind == ViewKind::Group, stretch = kind == ViewKind::Stretch;
                if (group && parts.size() < 2) continue;
                std::vector<View> views;
                if (group)
                    views.push_back(project(arrangement(parts), false));
                else
                    for (auto& p : parts) views.push_back(project(p, stretch));
                for (int src : sources) {
                    auto& pixels = src < 0 ? remaining : byColor[src];
                    if (group && pixels.size() != parts.size()) continue;

                    bool mono = src >= 0 || pixels.size() == byColor[g[pixels[0].second][pixels[0].first]].size();
                    auto t = makeTemplate(g, pixels, stretch && mono);
                    std::vector<Template> variants;
                    {
                        size_t area = t.mask.size() * t.mask[0].size();
                        if (std::none_of(views.begin(), views.end(), [area](auto& v) { return v.mask.size() * v.mask[0].size() == area; })) continue;
                        for (int k = 0; k < 8; ++k)
                            variants.push_back({ transform(t.mask, k), transform(t.colors, k) });
                    }
                    for (int poses : { 1, 4, 8 }) {
                        Grid out = g;
                        if (!transport(out, parts, views, variants, poses, group)) continue;
                        Rule rule { kind, conn, src, dst, poses };
                        if (dst != bg && unique && byColor[dst].size() == largest) {
                            rule.target = -1;
                            answers.emplace(rule, out);
                            rule.target = dst;
                        }
                        answers.emplace(rule, std::move(out));
                    }
                }
            }
        }
    }
    return answers;
}

using Rules = std::vector<Rule>;

std::optional<Grid> consensus(const Predictions& predictions, const Rules& rules)
{
    std::optional<Grid> answer;
    for (auto& r : rules) {
        auto it = predictions.find(r);
        if (it == predictions.end()) continue;
        if (answer && *answer != it->second) return {};
        answer = it->second;
    }
    return answer;
}
}

std::optional<script::CandidateProgram> solve(const script::Pairs& train)
{
    if (train.size() < 2) return {};
    for (auto& [g, out] : train)
        if (g.empty() || out.empty() || g == out) return {};
    std::vector<Predictions> scenes;
    scenes.reserve(train.size());
    for (auto& [g, out] : train) {
        scenes.push_back(enumerate(g));
        if (std::getenv("INFOCELL_CORRESPOND_TRACE")) {
            std::cerr << "demo " << scenes.size() << "\n";
            for (auto& [r, result] : scenes.back())
                if (result == out) std::cerr << r.text() << "\n";
        }
        if (std::none_of(scenes.back().begin(), scenes.back().end(), [&](auto& p) { return p.second == out; })) return {};
    }
    auto fit = [&](size_t skip) {
        Rules best;
        const size_t seed = skip == 0 ? 1 : 0;
        for (auto& [r, result] : scenes[seed]) {
            if (result != train[seed].second) continue;
            if (!best.empty() && r.cost() > best.front().cost()) continue;
            bool ok = true;
            for (size_t j = 0; j < train.size() && ok; ++j) {
                if (j == skip || j == seed) continue;
                auto it = scenes[j].find(r);
                ok = it != scenes[j].end() && it->second == train[j].second;
            }
            if (!ok) continue;
            if (!best.empty() && r.cost() < best.front().cost()) best.clear();
            best.push_back(r);
        }
        return best;
    };
    Rules rules = fit(train.size());
    if (rules.empty()) return {};
    for (size_t i = 0; i < train.size(); ++i)
        if (consensus(scenes[i], fit(i)) != train[i].second) return {};
    auto description = rules.front().text();
    for (size_t i = 1; i < rules.size(); ++i) description += " | " + rules[i].text();
    return script::CandidateProgram { description, double(rules.front().cost()),
        [rules](const Grid& g) { return consensus(enumerate(g), rules); } };
}
}
