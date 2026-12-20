#include "CellGraphRecovery.h"

#include <functional>
#include <random>

namespace infocell::cells::graph {

namespace {

using E = ExprNode;
using P = PredNode;
using O = OpNode;

struct Family
{
    std::string name;
    int minColors = 1, maxColors = 9;
    int minSide = 1, maxSide = 3;
    std::function<OpProgram(std::mt19937&, const GridData&)> program;
    bool uniqueExtremes = false;
};

bool uniqueExtremes(const GridData& g)
{
    CellArena a;
    a.loadGrid(g, ParseMode::Parts4, true, 0);
    std::vector<int64_t> areas;
    for (auto o : a.inScene(a.activeScene(), "Object"))
        areas.push_back(a.get(o, "area").asInt());
    std::sort(areas.begin(), areas.end());
    return areas.size() >= 3 && areas[0] < areas[1] && areas[areas.size() - 2] < areas.back();
}

OpPtr paint(PredPtr sel, ExprPtr value)
{
    return O::forEach("x", { "Object", sel }, O::set(E::var("x"), "color", value));
}

PredPtr rankIs(AggOp op, std::string slot, int64_t value, CmpOp cmp = CmpOp::Eq, PredPtr where = nullptr)
{
    return P::compare(cmp, E::aggregate(op, { "Object", std::move(where) }, std::move(slot), E::var("_")), E::litInt(value));
}

PredPtr xRankIs(AggOp op, std::string slot, int64_t value, CmpOp cmp = CmpOp::Eq, PredPtr where = nullptr)
{
    return P::compare(cmp, E::aggregate(op, { "Object", std::move(where) }, std::move(slot), E::var("x")), E::litInt(value));
}

std::vector<int> colorsIn(const GridData& g)
{
    std::vector<int> out;
    for (auto& row : g)
        for (int c : row)
            if (c && std::find(out.begin(), out.end(), c) == out.end())
                out.push_back(c);
    return out;
}

int pick(std::mt19937& rng, int lo, int hi)
{
    return std::uniform_int_distribution<int>(lo, hi)(rng);
}

std::vector<Family> families(bool validation)
{
    std::vector<Family> dev {
        { "recolor_largest", 1, 9, 1, 3, [](std::mt19937& rng, const GridData&) {
             return OpProgram { paint(xRankIs(AggOp::RankDesc, "area", 0), E::litInt(pick(rng, 1, 9))) };
         } },
        { "delete_color", 2, 4, 1, 3, [](std::mt19937& rng, const GridData& g) {
             auto cs = colorsIn(g);
             return OpProgram { paint(P::compare(CmpOp::Eq, E::get(E::var("x"), "color"), E::litInt(cs[pick(rng, 0, static_cast<int>(cs.size()) - 1)])), E::litInt(0)) };
         } },
        { "move", 1, 9, 1, 2, [](std::mt19937& rng, const GridData&) {
             int dx = 0, dy = 0;
             while (!dx && !dy) {
                 dx = pick(rng, -2, 2);
                 dy = pick(rng, -2, 2);
             }
             return OpProgram { O::forEach("o", { "Object", nullptr }, O::stepObject(E::var("o"), E::litInt(dx), E::litInt(dy)), { OrderKind::Sequential, "" }) };
         } },
        { "color_map", 2, 3, 1, 3, [](std::mt19937& rng, const GridData&) {
             std::vector<int> from { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
             std::shuffle(from.begin(), from.end(), rng);
             std::vector<OpPtr> steps;
             for (int c = 1; c <= 9; ++c)
                 steps.push_back(O::mapSet(E::get(E::env(), "map0"), E::litInt(c), E::litInt(from[c - 1])));
             auto map = E::get(E::env(), "map0"), key = E::get(E::var("x"), "color");
             steps.push_back(paint(P::mapHas(map, key), E::mapGet(map, key)));
             return OpProgram { O::seq(std::move(steps)) };
         } },
        { "crop_smallest", 1, 9, 1, 3, [](std::mt19937&, const GridData&) {
             return OpProgram { O::crop(E::unique("Object", rankIs(AggOp::RankAsc, "area", 0))) };
         } },
        { "crop_recolor_by_marker", 2, 9, 1, 4, [](std::mt19937&, const GridData&) {
             auto marker = E::get(E::unique("Object", rankIs(AggOp::RankAsc, "area", 0)), "color");
             return OpProgram { O::seq({ O::set(E::env(), "reg0", marker), O::crop(E::unique("Object", rankIs(AggOp::RankDesc, "area", 0))), paint(nullptr, E::get(E::env(), "reg0")) }) };
         }, true },
    };
    std::vector<Family> held {
        { "recolor_square", 1, 9, 1, 3, [](std::mt19937& rng, const GridData&) {
             return OpProgram { paint(P::compare(CmpOp::Eq, E::get(E::var("x"), "width"), E::get(E::var("x"), "height")), E::litInt(pick(rng, 1, 9))) };
         } },
        { "recolor_by_area", 1, 9, 1, 3, [](std::mt19937&, const GridData&) {
             return OpProgram { paint(nullptr, E::get(E::var("x"), "area")) };
         } },
        { "hide_smaller_same_color", 2, 3, 1, 3, [](std::mt19937&, const GridData&) {
             auto same = P::compare(CmpOp::Eq, E::get(E::var("$"), "color"), E::get(E::var("x"), "color"));
             return OpProgram { paint(xRankIs(AggOp::RankDesc, "area", 0, CmpOp::Ne, same), E::litInt(0)) };
         } },
        { "crop_unique_color", 2, 4, 1, 3, [](std::mt19937&, const GridData&) {
             return OpProgram { O::crop(E::unique("Object", rankIs(AggOp::CountEq, "color", 1))) };
         } },
        { "recolor_by_object_count", 1, 9, 1, 3, [](std::mt19937&, const GridData&) {
             auto count = E::aggregate(AggOp::Count, { "Object", nullptr }, "");
             return OpProgram { paint(nullptr, count) };
         } },
    };
    return validation ? held : dev;
}

std::vector<int> palette(std::mt19937& rng, const Family& f)
{
    std::vector<int> colors { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    std::shuffle(colors.begin(), colors.end(), rng);
    colors.resize(static_cast<size_t>(pick(rng, f.minColors, f.maxColors)));
    return colors;
}

std::optional<GridData> scene(std::mt19937& rng, const Family& f, const std::vector<int>& palette)
{
    int h = pick(rng, 7, 11), w = pick(rng, 7, 11), k = pick(rng, 3, 6);
    GridData g(static_cast<size_t>(h), std::vector<int>(static_cast<size_t>(w), 0));
    int placed = 0;
    for (int attempt = 0; attempt < 200 && placed < k; ++attempt) {
        int ow = pick(rng, f.minSide, f.maxSide), oh = pick(rng, f.minSide, f.maxSide);
        int x = pick(rng, 0, w - ow), y = pick(rng, 0, h - oh);
        bool free = true;
        for (int j = y - 1; j <= y + oh && free; ++j)
            for (int i = x - 1; i <= x + ow && free; ++i)
                free = j < 0 || i < 0 || j >= h || i >= w || g[j][i] == 0;
        if (!free)
            continue;
        int c = palette[static_cast<size_t>(pick(rng, 0, static_cast<int>(palette.size()) - 1))];
        for (int j = y; j < y + oh; ++j)
            for (int i = x; i < x + ow; ++i)
                g[j][i] = c;
        ++placed;
    }
    return placed >= 3 && (!f.uniqueExtremes || uniqueExtremes(g)) ? std::optional<GridData>(g) : std::nullopt;
}

} // namespace

std::vector<std::string> recoveryFamilies(bool validation)
{
    std::vector<std::string> out;
    for (auto& f : families(validation))
        out.push_back(f.name);
    return out;
}

std::vector<RecoveryTask> generateRecoveryTasks(int perFamily, uint32_t seed, bool validation)
{
    std::vector<RecoveryTask> out;
    std::mt19937 rng(seed * 2654435761u + (validation ? 97u : 13u));
    for (auto& f : families(validation)) {
        int made = 0;
        for (int attempt = 0; made < perFamily && attempt < perFamily * 50; ++attempt) {
            auto colors = palette(rng, f);
            auto first  = scene(rng, f, colors);
            if (!first)
                continue;
            OpProgram prog = f.program(rng, *first);
            prog.forcedBg  = 0;
            auto json      = programToJson(prog);
            std::optional<nlohmann::json> shorter;
            if (prog.root->kind == OpKind::Seq && prog.root->steps.size() > 1) {
                auto steps = prog.root->steps;
                steps.pop_back();
                shorter = programToJson(OpProgram { O::seq(std::move(steps)), prog.parseMode, prog.forcedBg });
            }
            RecoveryTask task { f.name, {}, {}, {}, formatProgram(prog) };
            bool ok = true;
            for (int k = 0; k < 4 && ok; ++k) {
                auto in = k == 0 ? first : scene(rng, f, colors);
                if (!in) {
                    ok = false;
                    break;
                }
                auto y = replayGridProgramJson(json, *in);
                ok     = y && *y != *in && !y->empty() && !y->front().empty() && (!shorter || replayGridProgramJson(*shorter, *in) != y);
                if (!ok)
                    break;
                if (k < 3)
                    task.train.push_back({ *in, *y });
                else {
                    task.testIn  = *in;
                    task.testOut = *y;
                }
            }
            if (!ok)
                continue;
            out.push_back(std::move(task));
            ++made;
        }
    }
    return out;
}

} // namespace infocell::cells::graph
