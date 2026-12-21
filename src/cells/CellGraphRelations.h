#pragma once

#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <vector>

namespace infocell::cells::relations {

constexpr int64_t kNone = std::numeric_limits<int64_t>::min();

struct Num;
using NumPtr = std::shared_ptr<const Num>;

struct Num
{
    enum Op : uint8_t
    {
        Const,
        X,
        Y,
        W,
        H,
        SW,
        SH,
        PW,
        PH,
        Color,
        Bg,
        Add,
        Sub,
        Mul,
        Div,
        Mod,
        Eq,
        Le,
        And
    };
    Op op     = Const;
    int value = 0;
    NumPtr a, b;
};

enum class Grid : uint8_t
{
    Self,
    Source,
    Panels
};

enum class Read : uint8_t
{
    Cell,
    Owner,
    Color
};

enum class Stop : uint8_t
{
    OtherOwner,
    Foreground
};

enum class Population : uint8_t
{
    SmallestBox,
    Member
};

struct Rel;
using RelPtr = std::shared_ptr<const Rel>;

struct Rel
{
    enum Kind : uint8_t
    {
        At,
        Ray,
        Agree,
        Cases,
        First,
        Pick,
        Value,
        Lattice
    };
    Kind kind       = At;
    Grid grid       = Grid::Self;
    Read read       = Read::Cell;
    Stop stop       = Stop::OtherOwner;
    Population pick = Population::SmallestBox;
    int dx = 0, dy = 0;
    bool all = false;
    NumPtr x, y, when;
    std::vector<RelPtr> parts;
};

enum class Out : uint8_t
{
    Ref,
    Int,
    LiveColor
};

struct Relation
{
    std::string slot;
    RelPtr term;
    Out out = Out::Ref;
};

struct Box
{
    int64_t id = 0;
    int64_t left = 0, top = 0, right = 0, bottom = 0;
};

struct Frame
{
    int w = 0, h = 0, sw = 0, sh = 0, pw = 0, ph = 0, bg = 0;
    std::vector<int64_t> pixels, owners, sourcePixels, panels;
    std::vector<Box> objects;
    std::vector<std::pair<int64_t, std::vector<int64_t>>> holes;
};

using Column = std::vector<int64_t>;

const std::vector<Relation>& catalogue();
bool readsColor(const Rel& r);
size_t bits(const Rel& r);
Column evaluate(const Rel& r, const Frame& f, const std::vector<int>& colors);
std::vector<int8_t> periodicPattern(const std::vector<int>& g, int w, int h);

}
