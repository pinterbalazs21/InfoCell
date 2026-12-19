#include <chrono>
#include <gtest/gtest.h>

#include "cells/CellArena.h"
#include "cells/World.h"
#include "util/Log.h"

namespace {

using namespace infocell::cells::graph;

void silenceTestLogs()
{
    spdlog::apply_all([](std::shared_ptr<spdlog::logger> l) { l->set_level(spdlog::level::off); });
}

TEST(CellArenaTest, PrimitiveSetGetHasNewEraseAndCloneSpeed)
{
    GridData g(30, std::vector<int>(30, 0));
    for (int i = 2; i < 28; i += 5) {
        g[i][i]     = 2;
        g[i][i + 1] = 2;
        g[i + 1][i] = 2;
    }
    CellArena arena;
    CellId grid = arena.loadGrid(g, ParseMode::Parts4, true);
    ASSERT_TRUE(arena.alive(grid));
    EXPECT_EQ(arena.get(grid, "width").asInt(), 30);
    EXPECT_EQ(arena.get(grid, "height").asInt(), 30);

    CellId note = arena.create("Note");
    EXPECT_FALSE(arena.has(note, "tag"));
    arena.set(note, "tag", Val::makeInt(42));
    EXPECT_TRUE(arena.has(note, "tag"));
    EXPECT_EQ(arena.get(note, "tag").asInt(), 42);
    arena.erase(note, "tag");
    EXPECT_FALSE(arena.has(note, "tag"));

    auto t0          = std::chrono::steady_clock::now();
    uint64_t hashSum = 0;
    for (int k = 0; k < 200; ++k) {
        CellArena copy = arena;
        copy.set(copy.env(), "reg0", Val::makeInt(k + 1));
        hashSum = hashSum * 1315423911ULL + copy.stateHash();
    }
    auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    EXPECT_NE(hashSum, 0u);
    EXPECT_LT(elapsedMs, 500);
}

TEST(CellArenaTest, JointStateHashPreservesZeroPixelBindings)
{
    GridData g = { { 0, 2, 0 }, { 2, 0, 2 }, { 0, 2, 0 } };
    CellArena a1, a2, a3;
    a1.loadGrid(g);
    a2.loadGrid(g);
    a3.loadGrid(g);

    CellId m1 = a1.create("Map");
    a1.mapPut(m1, 2, Val::makeInt(4));
    a1.set(a1.env(), "map0", Val::makeRef(m1));

    CellId m2 = a2.create("Map");
    a2.mapPut(m2, 2, Val::makeInt(7));
    a2.set(a2.env(), "map0", Val::makeRef(m2));

    a3.create("ScratchDummy");
    CellId m3 = a3.create("Map");
    a3.mapPut(m3, 2, Val::makeInt(4));
    a3.set(a3.env(), "map0", Val::makeRef(m3));

    EXPECT_EQ(*a1.extractGrid(), *a2.extractGrid());
    EXPECT_NE(a1.stateHash(), a2.stateHash());
    EXPECT_EQ(a1.stateHash(), a3.stateHash());
}

TEST(CellArenaTest, BidirectionalFigureGroundHoles)
{
    GridData g = {
        { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
        { 0, 2, 2, 2, 0, 3, 3, 3, 0, 0 },
        { 0, 2, 0, 2, 0, 3, 0, 3, 0, 0 },
        { 0, 2, 2, 2, 0, 3, 3, 3, 0, 0 },
        { 0, 0, 0, 0, 0, 3, 0, 3, 0, 0 },
        { 0, 4, 4, 4, 0, 3, 3, 3, 0, 0 },
        { 0, 4, 0, 0, 0, 0, 0, 0, 0, 0 },
        { 0, 4, 4, 4, 0, 0, 0, 0, 0, 0 },
    };
    CellArena arena;
    arena.loadGrid(g, ParseMode::Parts4, true);

    auto objs  = arena.ofType("Object");
    auto holes = arena.ofType("Hole");
    ASSERT_EQ(objs.size(), 3u);
    ASSERT_EQ(holes.size(), 3u);

    for (CellId obj : objs) {
        int col   = static_cast<int>(arena.get(obj, "color").asInt());
        Val hSet  = arena.get(obj, "holes");
        int count = (hSet.kind == ValKind::Set) ? static_cast<int>(hSet.items.size()) : 0;
        if (col == 2) {
            EXPECT_EQ(count, 1);
            EXPECT_TRUE(arena.get(obj, "isHollowFrame").asBool());
            EXPECT_EQ(arena.get(hSet.items[0], "container").asRef(), obj);
        } else if (col == 3) {
            EXPECT_EQ(count, 2);
            for (CellId hid : hSet.items) EXPECT_EQ(arena.get(hid, "container").asRef(), obj);
        } else if (col == 4) {
            EXPECT_EQ(count, 0);
        }
    }

    OpProgram recolorOneHole {
        OpNode::forEach(
            "o",
            QueryNode { "Object", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::get(ExprNode::var("o"), "holes"), "count"), ExprNode::litInt(1)) },
            OpNode::set(ExprNode::var("o"), "color", ExprNode::litInt(8)))
    };
    ASSERT_TRUE(executeProgram(arena, recolorOneHole));
    auto out = arena.extractGrid();
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ((*out)[1][1], 8);
    EXPECT_EQ((*out)[1][5], 3);
    EXPECT_EQ((*out)[5][1], 4);
}

TEST(CellArenaTest, TraceA_BindDominoMapCropPanelAndRecolor)
{
    OpProgram prog;
    prog.parseMode = ParseMode::Parts4;
    prog.root = OpNode::seq({
        OpNode::forEach(
            "d",
            QueryNode { "Pair", nullptr },
            OpNode::mapSet(
                ExprNode::get(ExprNode::env(), "map0"),
                ExprNode::get(ExprNode::var("d"), "from"),
                ExprNode::get(ExprNode::var("d"), "to"))),
        OpNode::crop(
            ExprNode::unique("Panel", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "isLargest"), ExprNode::litBool(true))),
            ParseMode::Parts4),
        OpNode::forEach(
            "o",
            QueryNode { "Object", PredNode::mapHas(ExprNode::get(ExprNode::env(), "map0"), ExprNode::get(ExprNode::var("o"), "color")) },
            OpNode::set(
                ExprNode::var("o"),
                "color",
                ExprNode::mapGet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::get(ExprNode::var("o"), "color"))))
    });

    auto makeInput = [](int map2To, int map4To) {
        return GridData {
            { 0, 2, map2To, 0, 4, map4To },
            { 0, 0, 0, 0, 0, 0 },
            { 5, 5, 5, 5, 5, 5 },
            { 0, 2, 2, 0, 0, 0 },
            { 0, 2, 0, 0, 4, 4 },
            { 0, 0, 0, 0, 4, 4 },
            { 0, 0, 0, 0, 0, 0 },
        };
    };

    nlohmann::json serialized = programToJson(prog);

    auto out1 = replayGridProgramJson(serialized, makeInput(9, 7));
    auto out2 = replayGridProgramJson(serialized, makeInput(6, 1));
    ASSERT_TRUE(out1.has_value());
    ASSERT_TRUE(out2.has_value());

    GridData expected1 = {
        { 0, 9, 9, 0, 0, 0 },
        { 0, 9, 0, 0, 7, 7 },
        { 0, 0, 0, 0, 7, 7 },
        { 0, 0, 0, 0, 0, 0 },
    };
    GridData expected2 = {
        { 0, 6, 6, 0, 0, 0 },
        { 0, 6, 0, 0, 1, 1 },
        { 0, 0, 0, 0, 1, 1 },
        { 0, 0, 0, 0, 0, 0 },
    };
    EXPECT_EQ(*out1, expected1);
    EXPECT_EQ(*out2, expected2);

    CellArena inspectArena;
    CellId astCell = materializeProgramInArena(inspectArena, prog);
    EXPECT_TRUE(inspectArena.alive(astCell));
    EXPECT_GT(inspectArena.ofType("OpAst").size(), 3u);
    EXPECT_GT(programCost(prog), 1.0);
    EXPECT_FALSE(formatProgram(prog).empty());
}

TEST(CellArenaTest, TraceB_GuardedRepeatStampAndWrapBouncePolicies)
{
    GridData g(2, std::vector<int>(8, 0));
    g[0][0] = 3;
    g[1][0] = 3;

    OpProgram stampRepeat {
        OpNode::forEach(
            "o",
            QueryNode { "Object", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("o"), "color"), ExprNode::litInt(3)) },
            OpNode::repeat(
                OpNode::stepObject(ExprNode::var("o"), ExprNode::litInt(2), ExprNode::litInt(0), EdgePolicy::Stop, ExprNode::litInt(3)),
                PredNode::canStep(ExprNode::var("o"), ExprNode::litInt(2), ExprNode::litInt(0)),
                16))
    };

    CellArena a1;
    a1.loadGrid(g);
    ASSERT_TRUE(executeProgram(a1, stampRepeat));
    auto res1 = a1.extractGrid();
    ASSERT_TRUE(res1.has_value());
    GridData wantStamp = {
        { 3, 0, 3, 0, 3, 0, 3, 0 },
        { 3, 0, 3, 0, 3, 0, 3, 0 },
    };
    EXPECT_EQ(*res1, wantStamp);

    GridData wrapIn = { { 0, 0, 0, 0, 2 } };
    OpProgram wrapStep {
        OpNode::forEach(
            "o",
            QueryNode { "Object", nullptr },
            OpNode::stepObject(ExprNode::var("o"), ExprNode::litInt(1), ExprNode::litInt(0), EdgePolicy::Wrap))
    };
    CellArena a2;
    a2.loadGrid(wrapIn);
    ASSERT_TRUE(executeProgram(a2, wrapStep));
    EXPECT_EQ((*a2.extractGrid())[0][0], 2);
    EXPECT_EQ((*a2.extractGrid())[0][4], 0);

    GridData bounceIn = { { 0, 0, 2 } };
    OpProgram bounceTwoSteps {
        OpNode::forEach(
            "o",
            QueryNode { "Object", nullptr },
            OpNode::seq({
                OpNode::set(ExprNode::var("o"), "dx", ExprNode::litInt(1)),
                OpNode::stepObject(ExprNode::var("o"), ExprNode::get(ExprNode::var("o"), "dx"), ExprNode::litInt(0), EdgePolicy::Bounce),
                OpNode::stepObject(ExprNode::var("o"), ExprNode::get(ExprNode::var("o"), "dx"), ExprNode::litInt(0), EdgePolicy::Bounce),
            }))
    };
    CellArena a3;
    a3.loadGrid(bounceIn);
    ASSERT_TRUE(executeProgram(a3, bounceTwoSteps));
    EXPECT_EQ((*a3.extractGrid())[0][0], 2);
    EXPECT_EQ((*a3.extractGrid())[0][2], 0);
}

TEST(CellArenaTest, TraceC_CrossDomainFormalStrings_AnBn_Tq_Miu)
{
    OpProgram anbnProg {
        OpNode::seq({
            OpNode::mapSet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::litInt('a'), ExprNode::litInt('b')),
            OpNode::forEach(
                "s",
                QueryNode { "Symbol", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("s"), "ch"), ExprNode::litInt('a')) },
                OpNode::strAppend(ExprNode::mapGet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::get(ExprNode::var("s"), "ch"))),
                OrderSpec { OrderKind::Sequential, "" })
        })
    };
    auto anbnOut = replayStringProgramJson(programToJson(anbnProg), "aaaa");
    ASSERT_TRUE(anbnOut.has_value());
    EXPECT_EQ(*anbnOut, "aaaabbbb");

    OpProgram tqMulProg {
        OpNode::seq({
            OpNode::set(ExprNode::env(), "reg0", ExprNode::litInt(3)),
            OpNode::repeat(
                OpNode::seq({
                    OpNode::strAppend(ExprNode::litInt('-')),
                    OpNode::strAppend(ExprNode::litInt('-')),
                    OpNode::set(ExprNode::env(), "reg0", ExprNode::binary(ArithOp::Sub, ExprNode::get(ExprNode::env(), "reg0"), ExprNode::litInt(1))),
                }),
                PredNode::compare(CmpOp::Gt, ExprNode::get(ExprNode::env(), "reg0"), ExprNode::litInt(0)),
                20)
        })
    };
    auto tqOut = replayStringProgramJson(programToJson(tqMulProg), "");
    ASSERT_TRUE(tqOut.has_value());
    EXPECT_EQ(*tqOut, "------");

    OpProgram miuRewrite {
        OpNode::repeat(
            OpNode::strReplace("III", "U"),
            PredNode::lit(true),
            10)
    };
    auto miuOut = replayStringProgramJson(programToJson(miuRewrite), "MIIIIIII");
    ASSERT_TRUE(miuOut.has_value());
    EXPECT_EQ(*miuOut, "MUUI");
}

TEST(CellArenaTest, NativeOpActivatorLoweringBitExactParity)
{
    int liveBefore = infocell::cells::CellI::s_constructed - infocell::cells::CellI::s_destructed;
    {
        infocell::cells::World world(silenceTestLogs);

        auto setupArena = [](CellArena& a) {
            CellId item = a.create("Counter");
            a.set(item, "count", Val::makeInt(0));
            a.set(item, "acc", Val::makeInt(1));
            a.set(item, "temp", Val::makeInt(99));
            a.set(a.env(), "reg0", Val::makeRef(item));
        };

        ExprPtr reg0 = ExprNode::get(ExprNode::env(), "reg0");
        OpProgram prog {
            OpNode::seq({
                OpNode::if_(
                    PredNode::has(reg0, "temp"),
                    OpNode::erase(reg0, "temp")),
                OpNode::set(ExprNode::env(), "reg1", ExprNode::newCell("Marker")),
                OpNode::set(ExprNode::get(ExprNode::env(), "reg1"), "tag", ExprNode::litInt(7)),
                OpNode::repeat(
                    OpNode::seq({
                        OpNode::set(reg0, "count", ExprNode::binary(ArithOp::Add, ExprNode::get(reg0, "count"), ExprNode::litInt(1))),
                        OpNode::set(reg0, "acc", ExprNode::binary(ArithOp::Mul, ExprNode::get(reg0, "acc"), ExprNode::litInt(2))),
                    }),
                    PredNode::compare(CmpOp::Lt, ExprNode::get(reg0, "count"), ExprNode::litInt(5)),
                    16)
            })
        };

        CellArena fastArena;
        setupArena(fastArena);
        ASSERT_TRUE(executeProgram(fastArena, prog));

        CellArena nativeArena;
        setupArena(nativeArena);
        ASSERT_TRUE(executeCoreOnNativeOpActivator(world, nativeArena, prog));

        CellId fastItem   = fastArena.get(fastArena.env(), "reg0").asRef();
        CellId nativeItem = nativeArena.get(nativeArena.env(), "reg0").asRef();
        EXPECT_FALSE(fastArena.has(fastItem, "temp"));
        EXPECT_FALSE(nativeArena.has(nativeItem, "temp"));
        EXPECT_EQ(fastArena.get(fastItem, "count").asInt(), 5);
        EXPECT_EQ(nativeArena.get(nativeItem, "count").asInt(), 5);
        EXPECT_EQ(fastArena.get(fastItem, "acc").asInt(), 32);
        EXPECT_EQ(nativeArena.get(nativeItem, "acc").asInt(), 32);

        CellId fastMarker   = fastArena.get(fastArena.env(), "reg1").asRef();
        CellId nativeMarker = nativeArena.get(nativeArena.env(), "reg1").asRef();
        ASSERT_NE(fastMarker, kNullCell);
        ASSERT_NE(nativeMarker, kNullCell);
        EXPECT_EQ(fastArena.get(fastMarker, "tag").asInt(), 7);
        EXPECT_EQ(nativeArena.get(nativeMarker, "tag").asInt(), 7);
        EXPECT_EQ(fastArena.stateHash(), nativeArena.stateHash());

        int afterFirstRun = infocell::cells::CellI::s_constructed - infocell::cells::CellI::s_destructed;
        CellArena secondRun;
        setupArena(secondRun);
        ASSERT_TRUE(executeCoreOnNativeOpActivator(world, secondRun, prog));
        int afterSecondRun = infocell::cells::CellI::s_constructed - infocell::cells::CellI::s_destructed;
        EXPECT_EQ(afterSecondRun, afterFirstRun);
    }
    (void)liveBefore;
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
