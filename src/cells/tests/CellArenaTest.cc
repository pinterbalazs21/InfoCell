#include <chrono>
#include <random>

#include <gtest/gtest.h>

#include "cells/CellArena.h"
#include "cells/CellGraphInduction.h"
#include "cells/CellGraphRelations.h"
#include "cells/CellGraphSolver.h"
#include "cells/World.h"
#include "util/Log.h"

namespace {

using namespace infocell::cells::graph;

PredPtr rankIs(AggOp op, const std::string& type, const std::string& slot, int64_t rank, CmpOp cmp = CmpOp::Eq, PredPtr where = nullptr)
{
    return PredNode::compare(cmp, ExprNode::aggregate(op, { type, std::move(where) }, slot, ExprNode::var("_")), ExprNode::litInt(rank));
}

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
            ExprNode::unique("Panel", rankIs(AggOp::RankDesc, "Panel", "area", 0)),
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

TEST(CellArenaTest, ReviewerProbe1_ActiveSceneQueryScopeIsolatesHistoricalBindings)
{
    GridData g = {
        { 0, 2, 0, 3, 0, 4 },
        { 5, 5, 5, 5, 5, 5 },
        { 0, 6, 6, 0, 0, 0 },
        { 0, 0, 0, 0, 7, 7 },
        { 0, 0, 0, 0, 7, 7 },
        { 0, 0, 0, 0, 0, 0 },
    };

    OpProgram cropOnly {
        OpNode::crop(
            ExprNode::unique("Panel", rankIs(AggOp::RankDesc, "Panel", "area", 0)),
            ParseMode::Parts4)
    };

    OpProgram bindThenCrop {
        OpNode::seq({
            OpNode::set(
                ExprNode::env(),
                "reg0",
                ExprNode::unique("Object", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "color"), ExprNode::litInt(2)))),
            OpNode::crop(
                ExprNode::unique("Panel", rankIs(AggOp::RankDesc, "Panel", "area", 0)),
                ParseMode::Parts4),
        })
    };

    CellArena withoutBind, withBind;
    withoutBind.loadGrid(g);
    withBind.loadGrid(g);

    ASSERT_TRUE(executeProgram(withoutBind, cropOnly));
    ASSERT_TRUE(executeProgram(withBind, bindThenCrop));

    EXPECT_EQ(withoutBind.queryScoped(QueryScope::ActiveScene, "Object").size(), 2u);
    EXPECT_EQ(withBind.queryScoped(QueryScope::ActiveScene, "Object").size(), 2u);
    EXPECT_EQ(withoutBind.queryScoped(QueryScope::ActiveScene, "Pixel").size(), 24u);
    EXPECT_EQ(withBind.queryScoped(QueryScope::ActiveScene, "Pixel").size(), 24u);

    EXPECT_EQ(withBind.queryScoped(QueryScope::OriginalInput, "Object").size(), 6u);
    EXPECT_EQ(withBind.queryScoped(QueryScope::EnvSlot, "Object", "reg0").size(), 1u);
}

TEST(CellArenaTest, ReviewerProbe2_RepeatTracksNonPixelObjectSlotMutationsAndStructuralEq)
{
    GridData g = {
        { 0, 2, 2 },
        { 0, 2, 2 },
        { 0, 0, 0 },
    };
    CellArena arena;
    arena.loadGrid(g);
    auto objs = arena.queryScoped(QueryScope::ActiveScene, "Object");
    ASSERT_EQ(objs.size(), 1u);
    CellId obj = objs[0];
    arena.set(obj, "count", Val::makeInt(0));

    uint64_t hash0     = arena.stateHash();
    CellArena baseline = arena;
    EXPECT_TRUE(arena.structurallyEqual(baseline));

    OpProgram repeatNonPixel {
        OpNode::forEach(
            "o",
            QueryNode { "Object", nullptr, QueryScope::ActiveScene, "" },
            OpNode::repeat(
                OpNode::set(ExprNode::var("o"), "count", ExprNode::binary(ArithOp::Add, ExprNode::get(ExprNode::var("o"), "count"), ExprNode::litInt(1))),
                PredNode::compare(CmpOp::Lt, ExprNode::get(ExprNode::var("o"), "count"), ExprNode::litInt(4)),
                10))
    };

    ASSERT_TRUE(executeProgram(arena, repeatNonPixel));
    EXPECT_EQ(arena.get(obj, "count").asInt(), 4);
    EXPECT_NE(arena.stateHash(), hash0);
    EXPECT_FALSE(arena.structurallyEqual(baseline));
}

TEST(CellArenaTest, ReviewerProbe3_StrictSnapshotForRejectsConflictingMapSet)
{
    GridData conflictingDominoes = {
        { 2, 3, 0, 2, 4 },
        { 0, 0, 0, 0, 0 },
    };
    GridData consistentDominoes = {
        { 2, 3, 0, 2, 3 },
        { 0, 0, 0, 0, 0 },
    };

    OpProgram buildMapStrict {
        OpNode::forEach(
            "d",
            QueryNode { "Pair", nullptr, QueryScope::ActiveScene, "" },
            OpNode::mapSet(
                ExprNode::get(ExprNode::env(), "map0"),
                ExprNode::get(ExprNode::var("d"), "from"),
                ExprNode::get(ExprNode::var("d"), "to")),
            OrderSpec { OrderKind::StrictConflictFree, "" })
    };

    CellArena badArena;
    badArena.loadGrid(conflictingDominoes);
    EXPECT_FALSE(executeProgram(badArena, buildMapStrict));

    CellArena okArena;
    okArena.loadGrid(consistentDominoes);
    ASSERT_TRUE(executeProgram(okArena, buildMapStrict));
    CellId mapId = okArena.get(okArena.env(), "map0").asRef();
    ASSERT_NE(mapId, kNullCell);
    EXPECT_EQ(okArena.mapGet(mapId, 2).asInt(), 3);
}

TEST(CellArenaTest, ReviewerProbe4_NativeOpActivatorEnforcesRepeatMaxStepsAndCapabilityMatrix)
{
    infocell::cells::World world(silenceTestLogs);

    auto init = [](CellArena& a) {
        CellId ctr = a.create("Counter");
        a.set(ctr, "count", Val::makeInt(0));
        a.set(a.env(), "reg0", Val::makeRef(ctr));
    };

    ExprPtr reg0 = ExprNode::get(ExprNode::env(), "reg0");
    OpProgram boundedRepeat {
        OpNode::repeat(
            OpNode::set(reg0, "count", ExprNode::binary(ArithOp::Add, ExprNode::get(reg0, "count"), ExprNode::litInt(1))),
            PredNode::compare(CmpOp::Lt, ExprNode::get(reg0, "count"), ExprNode::litInt(5)),
            2)
    };

    std::string reason;
    EXPECT_EQ(checkNativeOpSupport(boundedRepeat, &reason), NativeSupport::FullParity);

    CellArena fastA, nativeA;
    init(fastA);
    init(nativeA);
    ASSERT_TRUE(executeProgram(fastA, boundedRepeat));
    ASSERT_TRUE(executeCoreOnNativeOpActivator(world, nativeA, boundedRepeat));

    EXPECT_EQ(fastA.get(fastA.get(fastA.env(), "reg0").asRef(), "count").asInt(), 2);
    EXPECT_EQ(nativeA.get(nativeA.get(nativeA.env(), "reg0").asRef(), "count").asInt(), 2);
    EXPECT_EQ(fastA.stateHash(), nativeA.stateHash());

    OpProgram unsupportedMapFor {
        OpNode::forEach(
            "d",
            QueryNode { "Pair", nullptr },
            OpNode::mapSet(ExprNode::get(ExprNode::env(), "map0"), ExprNode::litInt(1), ExprNode::litInt(2)))
    };
    EXPECT_EQ(checkNativeOpSupport(unsupportedMapFor, &reason), NativeSupport::UnsupportedConstruct);
    EXPECT_EQ(reason, "OpKind::For");
}

TEST(CellArenaTest, ReviewerProbe5_CopyOnWritePageSharingAndCheckpointRollback)
{
    GridData g(24, std::vector<int>(24, 0));
    g[3][3] = 4;
    CellArena base;
    base.loadGrid(g);

    CellArena clone = base;
    size_t totalPages = base.sharedPageCountWith(base);
    EXPECT_GT(totalPages, 8u);
    EXPECT_EQ(base.sharedPageCountWith(clone), totalPages);

    clone.set(clone.env(), "reg0", Val::makeInt(123));
    EXPECT_EQ(base.sharedPageCountWith(clone), totalPages - 1);
    EXPECT_FALSE(base.has(base.env(), "reg0"));

    uint64_t hashBefore = base.stateHash();
    auto cp             = base.checkpoint();
    CellId extra        = base.create("Scratch");
    base.set(extra, "v", Val::makeInt(9));
    base.set(base.env(), "reg1", Val::makeRef(extra));
    EXPECT_NE(base.stateHash(), hashBefore);

    base.rollback(cp);
    EXPECT_FALSE(base.alive(extra));
    EXPECT_FALSE(base.has(base.env(), "reg1"));
    EXPECT_EQ(base.stateHash(), hashBefore);
}

TEST(CellArenaTest, ReviewerProbe6_AstAsCellsLosslessRoundTrip)
{
    OpProgram progA;
    progA.parseMode = ParseMode::Multi8;
    progA.root = OpNode::forEach(
        "o",
        QueryNode { "Object", PredNode::compare(CmpOp::Gt, ExprNode::get(ExprNode::var("o"), "area"), ExprNode::litInt(2)), QueryScope::OriginalInput, "" },
        OpNode::set(ExprNode::var("o"), "tag", ExprNode::binary(ArithOp::Add, ExprNode::get(ExprNode::var("o"), "area"), ExprNode::litInt(3))),
        OrderSpec { OrderKind::BySlotDesc, "area" });

    OpProgram progB;
    progB.parseMode = ParseMode::Multi8;
    progB.root = OpNode::forEach(
        "o",
        QueryNode { "Object", PredNode::compare(CmpOp::Lt, ExprNode::get(ExprNode::var("o"), "area"), ExprNode::litInt(2)), QueryScope::ActiveScene, "" },
        OpNode::set(ExprNode::var("o"), "tag", ExprNode::binary(ArithOp::Mul, ExprNode::get(ExprNode::var("o"), "area"), ExprNode::litInt(3))),
        OrderSpec { OrderKind::StrictConflictFree, "" });

    CellArena astArena;
    CellId cellA = materializeProgramInArena(astArena, progA);
    CellId cellB = materializeProgramInArena(astArena, progB);

    OpProgram recA = reconstructProgramFromArena(astArena, cellA);
    OpProgram recB = reconstructProgramFromArena(astArena, cellB);

    EXPECT_EQ(programToJson(recA), programToJson(progA));
    EXPECT_EQ(programToJson(recB), programToJson(progB));
    EXPECT_NE(programToJson(recA), programToJson(recB));
    EXPECT_EQ(formatProgram(recA), formatProgram(progA));
    EXPECT_EQ(formatProgram(recB), formatProgram(progB));
}

TEST(CellArenaTest, Milestone2_FourArmComparison_DominoLegendCropAndRecolor)
{
    auto makeDemo = [](int c1, int d1, int c2, int d2, bool swapped = false) {
        int a = swapped ? c2 : c1, b = swapped ? c1 : c2, da = swapped ? d2 : d1, db = swapped ? d1 : d2;
        GridData inp = {
            { c1, d1, 0, c1, d1, 0, c2, d2 },
            { 0, 0, 0, 0, 0, 0, 0, 0 },
            { 5, 5, 5, 5, 5, 5, 5, 5 },
            { 0, a, a, 0, 0, 0, 0, 0 },
            { 0, a, 0, 0, b, b, 0, 0 },
            { 0, 0, 0, 0, b, b, 0, 0 },
            { 0, 0, 0, 0, 0, 0, 0, 0 },
        };
        GridData out = {
            { 0, da, da, 0, 0, 0, 0, 0 },
            { 0, da, 0, 0, db, db, 0, 0 },
            { 0, 0, 0, 0, db, db, 0, 0 },
            { 0, 0, 0, 0, 0, 0, 0, 0 },
        };
        return std::make_pair(std::move(inp), std::move(out));
    };

    GridPairs train = {
        makeDemo(2, 9, 4, 7),
        makeDemo(3, 6, 8, 1, true),
        makeDemo(1, 4, 7, 2),
    };
    auto [testIn, testOut] = makeDemo(6, 3, 9, 8);

    SynthTelemetry telA, telB, telC, telD;
    auto candsA = synthesizePrograms(train, SynthConfig { SynthArm::ArmA_GridOnly, 64, 8, true }, &telA);
    auto candsB = synthesizePrograms(train, SynthConfig { SynthArm::ArmB_ImmutableInput, 64, 8, true }, &telB);
    auto candsC = synthesizePrograms(train, SynthConfig { SynthArm::ArmC_ForwardBindings, 64, 8, true }, &telC);
    auto candsD = synthesizePrograms(train, SynthConfig { SynthArm::ArmD_DemandObligations, 64, 8, true }, &telD);

    EXPECT_TRUE(candsA.empty());
    ASSERT_FALSE(candsB.empty());
    ASSERT_FALSE(candsC.empty());
    ASSERT_FALSE(candsD.empty());

    EXPECT_EQ(*predictWithArm(candsB.front().program, testIn, SynthArm::ArmB_ImmutableInput), testOut);
    EXPECT_EQ(candsB.front().bindingsConsumed, 0);
    EXPECT_EQ(*predictWithArm(candsC.front().program, testIn, SynthArm::ArmC_ForwardBindings), testOut);
    EXPECT_EQ(*predictWithArm(candsD.front().program, testIn, SynthArm::ArmD_DemandObligations), testOut);
    EXPECT_GE(candsD.front().bindingsConsumed, 1);
    EXPECT_LT(telD.statesExpanded, telC.statesExpanded);
    for (auto arm : { SynthArm::ArmB_ImmutableInput, SynthArm::ArmC_ForwardBindings, SynthArm::ArmD_DemandObligations }) {
        SynthConfig cfg { arm };
        cfg.matchedMaps = true;
        auto candidates = synthesizePrograms(train, cfg);
        ASSERT_FALSE(candidates.empty()) << static_cast<int>(arm);
        EXPECT_EQ(predictWithArm(candidates.front().program, testIn, arm), testOut);
        EXPECT_EQ(candidates.front().bindingsConsumed, arm == SynthArm::ArmB_ImmutableInput ? 0 : 1);
    }
}

TEST(CellArenaTest, Milestone2_DemandAbductionOutperformsForwardAndInputOnRelationalHoleLegend)
{
    auto makeDemo = [](int colOneHole, int colTwoHoles) {
        GridData inp = {
            { colOneHole, colOneHole, colOneHole, 0, colTwoHoles, colTwoHoles, colTwoHoles, colTwoHoles, colTwoHoles },
            { colOneHole, 0, colOneHole, 0, colTwoHoles, 0, colTwoHoles, 0, colTwoHoles },
            { colOneHole, colOneHole, colOneHole, 0, colTwoHoles, colTwoHoles, colTwoHoles, colTwoHoles, colTwoHoles },
            { 5, 5, 5, 5, 5, 5, 5, 5, 5 },
            { 0, 8, 8, 8, 0, 0, 0, 0, 0 },
            { 0, 8, 0, 8, 0, 8, 8, 8, 0 },
            { 0, 8, 8, 8, 0, 8, 0, 8, 0 },
            { 0, 0, 0, 0, 0, 8, 8, 8, 0 },
            { 0, 0, 0, 0, 0, 8, 0, 8, 0 },
            { 0, 0, 0, 0, 0, 8, 8, 8, 0 },
        };
        GridData out = {
            { 0, colOneHole, colOneHole, colOneHole, 0, 0, 0, 0, 0 },
            { 0, colOneHole, 0, colOneHole, 0, colTwoHoles, colTwoHoles, colTwoHoles, 0 },
            { 0, colOneHole, colOneHole, colOneHole, 0, colTwoHoles, 0, colTwoHoles, 0 },
            { 0, 0, 0, 0, 0, colTwoHoles, colTwoHoles, colTwoHoles, 0 },
            { 0, 0, 0, 0, 0, colTwoHoles, 0, colTwoHoles, 0 },
            { 0, 0, 0, 0, 0, colTwoHoles, colTwoHoles, colTwoHoles, 0 },
        };
        return std::make_pair(std::move(inp), std::move(out));
    };

    GridPairs train = {
        makeDemo(2, 1),
        makeDemo(4, 3),
        makeDemo(7, 6),
    };
    auto [testIn, testOut] = makeDemo(9, 4);

    auto candsA = synthesizePrograms(train, SynthConfig { SynthArm::ArmA_GridOnly, 64, 8, true });
    auto candsB = synthesizePrograms(train, SynthConfig { SynthArm::ArmB_ImmutableInput, 64, 8, true });
    auto candsC = synthesizePrograms(train, SynthConfig { SynthArm::ArmC_ForwardBindings, 64, 8, true });
    auto candsD = synthesizePrograms(train, SynthConfig { SynthArm::ArmD_DemandObligations, 64, 8, true });

    EXPECT_TRUE(candsA.empty());
    ASSERT_FALSE(candsB.empty());
    EXPECT_TRUE(candsC.empty());
    ASSERT_FALSE(candsD.empty());
    EXPECT_EQ(*predictWithArm(candsB.front().program, testIn, SynthArm::ArmB_ImmutableInput), testOut);
    EXPECT_EQ(candsB.front().bindingsConsumed, 0);

    auto predD = predictWithArm(candsD.front().program, testIn, SynthArm::ArmD_DemandObligations);
    ASSERT_TRUE(predD.has_value());
    EXPECT_EQ(*predD, testOut);
    EXPECT_EQ(candsD.front().bindingsConsumed, 1);
}

TEST(CellArenaTest, Milestone2_ArmB_ImmutableInputSolvesDirectOutsideScalarCue)
{
    auto makeDemo = [](int markerCol) {
        GridData inp = {
            { 0, markerCol, 0, 0, 0 },
            { 5, 5, 5, 5, 5 },
            { 0, 8, 8, 0, 0 },
            { 0, 8, 0, 8, 0 },
            { 0, 0, 0, 8, 0 },
        };
        GridData out = {
            { 0, markerCol, markerCol, 0, 0 },
            { 0, markerCol, 0, markerCol, 0 },
            { 0, 0, 0, markerCol, 0 },
        };
        return std::make_pair(std::move(inp), std::move(out));
    };

    GridPairs train = { makeDemo(2), makeDemo(4), makeDemo(9) };
    auto [testIn, testOut] = makeDemo(3);

    auto candsA = synthesizePrograms(train, SynthConfig { SynthArm::ArmA_GridOnly, 64, 8, true });
    auto candsB = synthesizePrograms(train, SynthConfig { SynthArm::ArmB_ImmutableInput, 64, 8, true });
    auto candsD = synthesizePrograms(train, SynthConfig { SynthArm::ArmD_DemandObligations, 64, 8, true });

    ASSERT_FALSE(candsA.empty());
    ASSERT_FALSE(candsB.empty());
    ASSERT_FALSE(candsD.empty());

    auto& editThenCrop = candsA.front().program.root;
    ASSERT_EQ(editThenCrop->kind, OpKind::Seq);
    EXPECT_EQ(editThenCrop->steps.back()->kind, OpKind::CropToCell);
    EXPECT_EQ(*predictWithArm(candsA.front().program, testIn, SynthArm::ArmA_GridOnly), testOut);
    EXPECT_EQ(candsB.front().bindingsConsumed, 0);
    EXPECT_EQ(*predictWithArm(candsB.front().program, testIn, SynthArm::ArmB_ImmutableInput), testOut);
    EXPECT_EQ(*predictWithArm(candsD.front().program, testIn, SynthArm::ArmD_DemandObligations), testOut);
}

TEST(CellArenaTest, Milestone2_SameSizeHoleFillByContainerColorSynthesis)
{
    auto makeDemo = [](int c1, int c2) {
        GridData inp = {
            { 0, c1, c1, c1, 0, 0, 0, 0 },
            { 0, c1, 0, c1, 0, c2, c2, c2 },
            { 0, c1, c1, c1, 0, c2, 0, c2 },
            { 0, 0, 0, 0, 0, c2, c2, c2 },
        };
        GridData out = inp;
        out[1][2]    = c1;
        out[2][6]    = c2;
        return std::make_pair(std::move(inp), std::move(out));
    };

    GridPairs train = { makeDemo(2, 3), makeDemo(4, 8), makeDemo(6, 1) };
    auto [testIn, testOut] = makeDemo(9, 7);

    auto cands = synthesizePrograms(train, SynthConfig { SynthArm::ArmA_GridOnly, 64, 8, true });
    ASSERT_FALSE(cands.empty());
    EXPECT_EQ(*predictWithArm(cands.front().program, testIn, SynthArm::ArmA_GridOnly), testOut);
}

TEST(CellArenaTest, ExplicitWritesConflictAndHistoricalInputIsReadOnly)
{
    CellArena a;
    a.loadGrid({ { 2, 0, 3 }, { 0, 0, 0 } });
    a.set(a.env(), "reg0", Val::makeInt(2));
    auto o = ExprNode::var("o");
    OpProgram conflict { OpNode::forEach("o", { "Object", nullptr },
                                         OpNode::set(ExprNode::env(), "reg0", ExprNode::get(o, "color"))) };
    EXPECT_FALSE(executeProgram(a, conflict));
    EXPECT_EQ(a.get(a.env(), "reg0").asInt(), 2);
    auto paint = OpNode::set(o, "color", ExprNode::litInt(7));
    ASSERT_TRUE(executeProgram(a, { OpNode::forEach("o", { "Object", nullptr }, paint) }));
    auto old = a.queryScoped(QueryScope::OriginalInput, "Object");
    ASSERT_EQ(old.size(), 2u);
    EXPECT_EQ(a.get(old.front(), "color").asInt(), 2);
    EXPECT_EQ(a.get(old.back(), "color").asInt(), 3);
    EXPECT_FALSE(executeProgram(a, { OpNode::forEach("o", { "Object", nullptr, QueryScope::OriginalInput }, paint) }));
}

TEST(CellArenaTest, GuardedEdgePoliciesAndDistinctValue)
{
    for (auto edge : { EdgePolicy::Stop, EdgePolicy::Wrap, EdgePolicy::Bounce }) {
        auto o  = ExprNode::var("o");
        auto dx = ExprNode::litInt(1), dy = ExprNode::litInt(0);
        auto op = OpNode::repeat(OpNode::stepObject(o, dx, dy, edge), PredNode::canStep(o, dx, dy, edge), 1);
        OpProgram p { OpNode::forEach("o", { "Object", nullptr }, op, { OrderKind::Sequential, "" }) };
        CellArena a;
        auto rec = reconstructProgramFromArena(a, materializeProgramInArena(a, p));
        EXPECT_EQ(programToJson(rec), programToJson(p));
        GridData expected { { 0, 0, 0, 0 } };
        expected[0][edge == EdgePolicy::Wrap ? 0 : edge == EdgePolicy::Bounce ? 2
                                                                              : 3] = 2;
        EXPECT_EQ(replayGridProgramJson(programToJson(rec), { { 0, 0, 0, 2 } }), expected);
    }
    auto expr = ExprNode::uniqueValue({ "Pair", nullptr, QueryScope::OriginalInput }, "to");
    OpProgram p { OpNode::set(ExprNode::env(), "reg0", expr) };
    for (int c : { 3, 4 }) {
        CellArena a;
        a.loadGrid({ { 2, 3, 0, 2, c }, { 0, 0, 0, 0, 0 } });
        EXPECT_EQ(executeProgram(a, p), c == 3);
    }
}

TEST(CellArenaTest, BackgroundConsensusSurvivesReplay)
{
    GridPairs train;
    for (int n : { 3, 8, 10 }) {
        GridData x(n, std::vector<int>(n));
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i)
                x[j][i] = 1;
        x[1][1] = 0;
        auto y  = x;
        y[1][1] = 4;
        train.push_back({ x, y });
    }
    SynthConfig cfg;
    cfg.verifyLopo = false;
    auto programs  = synthesizePrograms(train, cfg);
    ASSERT_FALSE(programs.empty());
    EXPECT_EQ(programs.front().program.forcedBg, 0);
    for (auto& [x, y] : train)
        EXPECT_EQ(replayGridProgramJson(programToJson(programs.front().program), x), y);
}

TEST(CellArenaTest, BridgeColorIsAnObservablePixelSlot)
{
    GridPairs train;
    for (int c : { 2, 3, 4 }) {
        GridData x { { 0, 0, 0, 0, 0 }, { c, 0, 0, 0, c }, { 0, 0, 0, 0, 0 } };
        auto y = x;
        y[1]   = { c, c, c, c, c };
        train.push_back({ x, y });
    }
    auto programs = synthesizePrograms(train);
    ASSERT_FALSE(programs.empty());
    GridData x { { 0, 0, 0, 0, 0 }, { 7, 0, 0, 0, 7 }, { 0, 0, 0, 0, 0 } };
    auto y = x;
    y[1]   = { 7, 7, 7, 7, 7 };
    EXPECT_EQ(replayGridProgramJson(programToJson(programs.front().program), x), y);
}

TEST(CellArenaTest, RepeatedShapesMoveByVotedCorrespondence)
{
    GridPairs train;
    for (int c : { 2, 3, 4 })
        train.push_back({ { { 0, c, 0, 0, 0 }, { 0, 0, c, 0, 0 }, { 0, 0, 0, 0, 0 } },
                          { { 0, 0, 0, c, 0 }, { 0, 0, 0, 0, c }, { 0, 0, 0, 0, 0 } } });
    auto results = synthesizePrograms(train);
    ASSERT_FALSE(results.empty());
    EXPECT_EQ(results.front().program.parseMode, ParseMode::Parts4) << results.front().dsl;
    GridData x { { 7, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0 }, { 0, 0, 7, 0, 0 } };
    GridData y { { 0, 0, 7, 0, 0 }, { 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 7 } };
    EXPECT_EQ(replayGridProgramJson(programToJson(results.front().program), x), y);
}

TEST(CellArenaTest, OverlayPanelReductionAndBackgroundReplay)
{
    GridData x { { 1, 0, 5, 0, 2 }, { 0, 1, 5, 0, 2 } };
    GridData ys[] = { { { 1, 2 }, { 0, 1 } }, { { 0, 0 }, { 0, 1 } }, { { 1, 2 }, { 0, 0 } }, { { 1, 0 }, { 0, 0 } } };
    for (int k = 0; k < 4; ++k) {
        OpProgram p { OpNode::overlayPanels(static_cast<Reduction>(k)), ParseMode::Parts4, 0 };
        CellArena a;
        auto rec = reconstructProgramFromArena(a, materializeProgramInArena(a, p));
        EXPECT_EQ(programToJson(rec), programToJson(p));
        EXPECT_EQ(replayGridProgramJson(programToJson(rec), x), ys[k]);
        EXPECT_EQ(checkNativeOpSupport(p), NativeSupport::UnsupportedConstruct);
    }
    CellArena a;
    a.loadGrid({ { 1, 1, 1 }, { 1, 0, 1 }, { 1, 1, 2 } }, ParseMode::Parts4, true, 0);
    EXPECT_EQ(a.get(a.activeScene(), "bg").asInt(), 0);
}

TEST(CellArenaTest, SeedFillRejectsAmbiguousAndOpenCompartments)
{
    GridData x { { 5, 5, 5, 5, 5, 0, 3 }, { 5, 2, 0, 0, 5, 0, 0 }, { 5, 0, 0, 0, 5, 0, 0 }, { 5, 5, 5, 5, 5, 0, 0 } };
    auto wall = PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("_"), "color"), ExprNode::litInt(5));
    OpProgram p { OpNode::fillRegionFromSeed(wall, true), ParseMode::Parts4, 0 };
    CellArena a;
    auto rec = reconstructProgramFromArena(a, materializeProgramInArena(a, p));
    EXPECT_EQ(programToJson(rec), programToJson(p));
    auto y = x;
    for (int j : { 1, 2 })
        for (int i : { 1, 2, 3 })
            y[j][i] = 2;
    EXPECT_EQ(replayGridProgramJson(programToJson(rec), x), y);
    x[2][3] = 4;
    EXPECT_EQ(replayGridProgramJson(programToJson(rec), x), x);
}

TEST(CellArenaTest, HideMarkersThenSlide)
{
    GridPairs train;
    for (int w : { 7, 8, 9 }) {
        GridData x(3, std::vector<int>(w));
        x[1][1]     = 2;
        x[1][3]     = 4;
        x[1][w - 1] = 5;
        auto y      = x;
        y[1][1] = y[1][3] = 0;
        y[1][w - 2]       = 2;
        train.emplace_back(x, y);
    }
    SynthConfig cfg;
    cfg.rounds = 1;
    EXPECT_TRUE(synthesizePrograms(train, cfg).empty());
    cfg.rounds = 3;
    SynthTelemetry tel;
    auto result = synthesizePrograms(train, cfg, &tel);
    ASSERT_FALSE(result.empty());
    GridData x(5, std::vector<int>(13)), y;
    x[3][2] = 2;
    x[3][5] = 4;
    x[3][12] = 5;
    y        = x;
    y[3][2] = y[3][5] = 0;
    y[3][11]          = 2;
    EXPECT_EQ(replayGridProgramJson(programToJson(result.front().program), x), y) << result.front().dsl;
    EXPECT_TRUE(std::any_of(result.begin(), result.end(), [](auto& r) { return r.dsl.find("REPEAT") != std::string::npos; }));
    EXPECT_LE(tel.statesExpanded, cfg.maxStates);
    EXPECT_EQ(tel.lopoPass2, 3);
}

TEST(CellArenaTest, StampBoundOutsideTemplate)
{
    auto pair = [](int c) {
        GridData x { { 0, c, 0, 0, 0, 0, 0 }, { c, 3, c, 0, 0, 0, 0 }, { 0, c, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0 }, { 5, 5, 5, 5, 5, 5, 5 }, { 0, 0, 0, 0, 0, 0, 0 }, { 0, 3, 0, 0, 0, 3, 0 }, { 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0 } };
        GridData y { { 0, c, 0, 0, 0, c, 0 }, { c, 3, c, 0, c, 3, c }, { 0, c, 0, 0, 0, c, 0 }, { 0, 0, 0, 0, 0, 0, 0 } };
        return std::make_pair(x, y);
    };
    GridPairs train { pair(2), pair(4), pair(6) };
    for (auto arm : { SynthArm::ArmA_GridOnly, SynthArm::ArmB_ImmutableInput })
        EXPECT_TRUE(synthesizePrograms(train, { arm }).empty());
    auto [x, y] = pair(7);
    for (auto arm : { SynthArm::ArmC_ForwardBindings, SynthArm::ArmD_DemandObligations }) {
        auto results = synthesizePrograms(train, { arm });
        ASSERT_FALSE(results.empty());
        EXPECT_EQ(results.front().bindingsConsumed, 1);
        EXPECT_EQ(replayGridProgramJson(programToJson(results.front().program), x), y);
    }
}

TEST(CellArenaTest, Milestone31_OverlayPoliciesAndForcedBgReplay)
{
    GridData x { { 1, 0, 5, 2, 0 }, { 0, 3, 5, 0, 4 } };
    OpProgram pFirst { OpNode::overlayPanels(Reduction::Or, 0, 9, OverlapPolicy::First), ParseMode::Parts4, 0 };
    OpProgram pLast { OpNode::overlayPanels(Reduction::Or, 0, 9, OverlapPolicy::Last), ParseMode::Parts4, 0 };
    OpProgram pConf { OpNode::overlayPanels(Reduction::Or, 0, 9, OverlapPolicy::ConflictFail), ParseMode::Parts4, 0 };

    for (const auto& p : { pFirst, pLast, pConf }) {
        CellArena storage;
        auto rec = reconstructProgramFromArena(storage, materializeProgramInArena(storage, p));
        EXPECT_EQ(programToJson(rec), programToJson(p));
    }
    EXPECT_EQ(replayGridProgramJson(programToJson(pFirst), x), (GridData { { 1, 9 }, { 9, 3 } }));
    EXPECT_EQ(replayGridProgramJson(programToJson(pLast), x), (GridData { { 2, 9 }, { 9, 4 } }));
    EXPECT_FALSE(replayGridProgramJson(programToJson(pConf), x).has_value());

    GridData cropIn { { 1, 1, 1, 5, 1, 0, 1 }, { 1, 0, 1, 5, 1, 0, 1 }, { 1, 1, 1, 5, 1, 1, 1 } };
    auto pickPanel = rankIs(AggOp::RankDesc, "Panel", "fgArea", 0);
    auto paintHole = OpNode::forEach("h", { "Hole", nullptr }, OpNode::set(ExprNode::var("h"), "color", ExprNode::litInt(4)));
    OpProgram seqForced { OpNode::seq({ OpNode::crop(ExprNode::unique("Panel", pickPanel)), paintHole }), ParseMode::Parts4, 0 };
    auto predA = predictWithArm(seqForced, cropIn, SynthArm::ArmA_GridOnly);
    auto predD = predictWithArm(seqForced, cropIn, SynthArm::ArmD_DemandObligations);
    ASSERT_TRUE(predA.has_value());
    ASSERT_TRUE(predD.has_value());
    EXPECT_EQ(*predA, *predD);
}

TEST(CellArenaTest, Milestone31_NestedForWriteLogIsolation)
{
    CellArena a;
    a.loadGrid({ { 2, 0, 3 }, { 0, 0, 0 } });
    auto o = ExprNode::var("o");
    auto p = ExprNode::var("p");
    auto innerOk = OpNode::forEach(
        "p",
        { "Object", PredNode::compare(CmpOp::Eq, ExprNode::get(p, "color"), ExprNode::litInt(2)) },
        OpNode::set(ExprNode::env(), "reg1", ExprNode::get(p, "color")));
    auto outerOk = OpNode::forEach(
        "o",
        { "Object", nullptr },
        OpNode::seq({ OpNode::set(o, "tag", ExprNode::litInt(1)), innerOk }));
    ASSERT_TRUE(executeProgram(a, { outerOk }));
    EXPECT_EQ(a.get(a.env(), "reg1").asInt(), 2);

    CellArena b;
    b.loadGrid({ { 2, 0, 3 }, { 0, 0, 0 } });
    auto innerConflict = OpNode::forEach("p", { "Object", nullptr }, OpNode::set(ExprNode::env(), "reg1", ExprNode::get(p, "color")));
    auto outerConflict = OpNode::forEach("o", { "Object", nullptr }, innerConflict);
    EXPECT_FALSE(executeProgram(b, { outerConflict }));
}

TEST(CellArenaTest, Milestone31_LazyBridgeCacheAndSceneVersionInvalidation)
{
    CellArena a;
    a.loadGrid({ { 0, 0, 0, 0, 0 }, { 2, 0, 0, 0, 2 }, { 0, 0, 0, 0, 0 } }, ParseMode::Parts4, true, 0);
    EXPECT_EQ(a.sceneVersion(), 1u);
    EXPECT_TRUE(a.perceptsValid());

    auto pxs = a.get(a.activeScene(), "pixels").items;
    CellId mid = pxs[7];
    EXPECT_TRUE(a.has(mid, "bridgeColor"));
    EXPECT_EQ(a.get(mid, "bridgeColor").asInt(), 2);
    EXPECT_EQ(a.get(mid, "rowBridge").asInt(), 2);
    for (const auto& se : a.slotsOf(mid)) {
        EXPECT_NE(a.slotName(se.slot), "bridgeColor");
    }

    CellArena b = a;
    EXPECT_TRUE(a.structurallyEqual(b));

    a.set(pxs[9], "color", Val::makeInt(3));
    EXPECT_FALSE(a.perceptsValid());
    EXPECT_FALSE(a.has(mid, "bridgeColor"));

    a.loadGrid({ { 0, 0, 0, 0, 0 }, { 4, 0, 0, 0, 4 }, { 0, 0, 0, 0, 0 } }, ParseMode::Parts4, true, 0);
    EXPECT_EQ(a.sceneVersion(), 2u);
    EXPECT_TRUE(a.perceptsValid());
    CellId mid2 = a.get(a.activeScene(), "pixels").items[7];
    EXPECT_EQ(a.get(mid2, "bridgeColor").asInt(), 4);
}

TEST(CellArenaTest, Milestone31_InputDerivedRepeatBoundScalesToLargeGrid)
{
    GridData g(1, std::vector<int>(20, 0));
    g[0][0] = 2;
    auto o  = ExprNode::var("o");
    auto step = OpNode::stepObject(o, ExprNode::litInt(1), ExprNode::litInt(0), EdgePolicy::Stop);
    OpProgram prog { OpNode::forEach("o", { "Object", nullptr }, OpNode::repeat(step, PredNode::canStep(o, ExprNode::litInt(1), ExprNode::litInt(0)), 0), { OrderKind::Sequential, "" }) };
    EXPECT_EQ(checkNativeOpSupport(prog), NativeSupport::UnsupportedConstruct);
    auto out = replayGridProgramJson(programToJson(prog), g);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ((*out)[0][0], 0);
    EXPECT_EQ((*out)[0][19], 2);
}

TEST(CellArenaTest, Milestone31_DemoOrderInvarianceAndGeneratedProgramRecovery)
{
    auto makeSelectorDemo = [](int bigC, int smallC) {
        GridData x(5, std::vector<int>(5, 0));
        x[0][0] = x[0][1] = x[1][0] = x[1][1] = bigC;
        x[4][4]                               = smallC;
        GridData y                            = x;
        y[4][4]                               = 7;
        return std::make_pair(x, y);
    };
    GridPairs selTrain { makeSelectorDemo(2, 3), makeSelectorDemo(4, 5), makeSelectorDemo(6, 8) };
    SynthTelemetry tel;
    auto selCands = synthesizePrograms(selTrain, { SynthArm::ArmD_DemandObligations, 64, 8, true }, &tel);
    ASSERT_FALSE(selCands.empty());
    auto [stIn, stOut] = makeSelectorDemo(1, 9);
    EXPECT_EQ(*predictWithArm(selCands.front().program, stIn, SynthArm::ArmD_DemandObligations), stOut);
    EXPECT_GT(tel.parseUs, 0);

    GridPairs conflictTrain {
        { { { 2, 3, 0, 2, 4 }, { 0, 0, 0, 0, 0 } }, { { 7, 3, 0, 7, 4 }, { 0, 0, 0, 0, 0 } } },
        { { { 2, 3, 0, 2, 4 }, { 0, 0, 0, 0, 0 } }, { { 8, 3, 0, 8, 4 }, { 0, 0, 0, 0, 0 } } }
    };
    auto confCands = synthesizePrograms(conflictTrain, { SynthArm::ArmD_DemandObligations, 64, 8, true });
    EXPECT_TRUE(confCands.empty());

    auto makeBox = [](int innerFill, int seed) {
        GridData g(6, std::vector<int>(7, 0));
        for (int y = 1; y <= 4; ++y)
            for (int x = 1; x <= 5; ++x)
                g[y][x] = (y == 1 || y == 4 || x == 1 || x == 5) ? 5 : innerFill;
        g[2][2] = seed;
        return g;
    };
    GridPairs fillTrain {
        { makeBox(2, 2), makeBox(2, 2) },
        { makeBox(0, 3), makeBox(3, 3) },
        { makeBox(0, 4), makeBox(4, 4) }
    };
    auto fillCands = synthesizePrograms(fillTrain, { SynthArm::ArmD_DemandObligations, 64, 8, false });
    ASSERT_FALSE(fillCands.empty());
    EXPECT_EQ(*predictWithArm(fillCands.front().program, makeBox(0, 8), SynthArm::ArmD_DemandObligations), makeBox(8, 8));
}

TEST(CellArenaTest, Milestone32_KernelAndDomainAdapterRegistryPartition)
{
    int kernelCount  = 0;
    int adapterCount = 0;
    for (int k = 0; k <= static_cast<int>(OpKind::Canvas); ++k) {
        auto kind    = static_cast<OpKind>(k);
        bool isKern  = isKernelOp(kind);
        auto* ad     = findDomainAdapter(kind);
        EXPECT_NE(isKern, ad != nullptr);
        if (isKern) ++kernelCount;
        if (ad) {
            ++adapterCount;
            EXPECT_FALSE(ad->name.empty());
            EXPECT_FALSE(ad->domain.empty());
            EXPECT_FALSE(ad->inputTypes.empty());
            EXPECT_FALSE(ad->outputTypes.empty());
            EXPECT_GT(ad->baseCost, 0.0);
        }
    }
    EXPECT_EQ(kernelCount, 7);
    EXPECT_EQ(adapterCount, static_cast<int>(domainAdapters().size()));
    EXPECT_EQ(adapterCount, 8);
}

TEST(CellArenaTest, Milestone32_CapabilityParityAndFilterOverlayRegression)
{
    auto capA = capabilitiesFor({ SynthArm::ArmA_GridOnly });
    auto capB = capabilitiesFor({ SynthArm::ArmB_ImmutableInput });
    auto capC = capabilitiesFor({ SynthArm::ArmC_ForwardBindings });
    auto capD = capabilitiesFor({ SynthArm::ArmD_DemandObligations });

    EXPECT_TRUE(capA.eraseInputOnCrop);
    EXPECT_TRUE(capB.allowOriginalInputScope);
    EXPECT_TRUE(capC.allowForwardBindings);
    EXPECT_TRUE(capD.allowDemandBindings);
    EXPECT_EQ(capC.allowTemplateBindings, capD.allowTemplateBindings);
    EXPECT_TRUE(capC.allowTemplateBindings);

    GridData x { { 1, 1, 0, 5, 0, 0, 2 }, { 0, 0, 1, 5, 0, 2, 2 } };
    auto hideSmaller = OpNode::forEach(
        "x",
        { "Object",
          PredNode::compare(CmpOp::Ne,
              ExprNode::aggregate(AggOp::RankDesc,
                  { "Object", PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("$"), "color"), ExprNode::get(ExprNode::var("x"), "color")) },
                  "area", ExprNode::var("x")),
              ExprNode::litInt(0)) },
        OpNode::set(ExprNode::var("x"), "color", ExprNode::get(ExprNode::unique("Grid", nullptr), "bg")));
    OpProgram prog { OpNode::seq({ hideSmaller, OpNode::overlayPanels(Reduction::Or) }), ParseMode::Parts4, 0 };
    CellArena storage;
    auto rec = reconstructProgramFromArena(storage, materializeProgramInArena(storage, prog));
    EXPECT_EQ(programToJson(rec), programToJson(prog));
    auto out = replayGridProgramJson(programToJson(rec), x);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(*out, (GridData { { 1, 1, 2 }, { 0, 2, 2 } }));
}

TEST(CellArenaTest, Milestone4_UndeclaredPerceptIsInducedWithoutLearnerChanges)
{
    std::vector<CellArena> scenes(3);
    std::vector<CellRef> pos, neg;
    int marked[] = { 1, 3, 0 };
    for (size_t d = 0; d < scenes.size(); ++d) {
        scenes[d].loadGrid({ { 1, 0, 1, 0, 1, 0, 1 } }, ParseMode::Parts4, true, 0);
        auto objects = scenes[d].inScene(scenes[d].activeScene(), "Object");
        std::sort(objects.begin(), objects.end(), [&](CellId a, CellId b) { return scenes[d].get(a, "left").asInt() < scenes[d].get(b, "left").asInt(); });
        ASSERT_EQ(objects.size(), 4u);
        for (int k = 0; k < 4; ++k) {
            scenes[d].set(objects[k], scenes[d].internSlot("mark"), Val::makeInt(k == marked[d] ? 7 : 2));
            (k == marked[d] ? pos : neg).push_back({ &scenes[d], objects[k], d });
        }
    }
    auto sels = induceSelectors("Object", "x", pos, neg, 2);
    ASSERT_FALSE(sels.empty());
    EXPECT_NE(formatPred(sels.front()).find("mark"), std::string::npos) << formatPred(sels.front());
    for (auto& c : pos)
        EXPECT_TRUE(matchesCell(*c.arena, sels.front(), "x", c.id));
    for (auto& c : neg)
        EXPECT_FALSE(matchesCell(*c.arena, sels.front(), "x", c.id));
}

TEST(CellArenaTest, Milestone4_AggregateRoundTripTiesAndSceneLocalPopulation)
{
    CellArena a;
    a.loadGrid({ { 1, 1, 0, 2, 2, 0, 1 }, { 0, 0, 0, 0, 0, 0, 0 }, { 3, 0, 0, 0, 0, 0, 0 } }, ParseMode::Parts4, true, 0);
    auto sameColor = PredNode::compare(CmpOp::Eq, ExprNode::get(ExprNode::var("$"), "color"), ExprNode::get(ExprNode::var("x"), "color"));
    auto rank      = ExprNode::aggregate(AggOp::RankDesc, { "Object", sameColor }, "area", ExprNode::var("x"));
    auto tied      = ExprNode::aggregate(AggOp::RankDesc, { "Object", nullptr }, "area", ExprNode::var("x"));
    int top = 0, smaller = 0;
    for (auto o : a.inScene(a.activeScene(), "Object")) {
        top += evaluateExpr(a, tied, "x", o).asInt() == 0;
        smaller += evaluateExpr(a, rank, "x", o).asInt() > 0;
    }
    EXPECT_EQ(top, 2);
    EXPECT_EQ(smaller, 1);
    EXPECT_EQ(evaluateExpr(a, ExprNode::aggregate(AggOp::Count, { "Object", nullptr }, ""), "", kNullCell).asInt(), 4);
    EXPECT_EQ(evaluateExpr(a, ExprNode::binary(ArithOp::Div, ExprNode::litInt(7), ExprNode::litInt(2)), "", kNullCell).kind, ValKind::Empty);

    OpProgram prog { OpNode::forEach("x", { "Object", PredNode::compare(CmpOp::Ne, rank, ExprNode::litInt(0)) }, OpNode::set(ExprNode::var("x"), "color", ExprNode::litInt(0))) };
    CellArena storage;
    auto rec = reconstructProgramFromArena(storage, materializeProgramInArena(storage, prog));
    EXPECT_EQ(programToJson(rec), programToJson(prog));
    EXPECT_EQ(programToJson(programFromJson(programToJson(prog))), programToJson(prog));
    EXPECT_NE(formatProgram(rec).find("RANK_DESC"), std::string::npos);
    CellId schema = a.materializeSchema();
    EXPECT_TRUE(a.alive(schema));
    EXPECT_EQ(a.declaredType("Object", "left"), SlotType::Coord);
}

TEST(CellArenaTest, Milestone4_RelationalSelectorEmerges)
{
    std::vector<CellArena> scenes(3);
    std::vector<CellRef> pos, neg;
    std::vector<GridData> grids {
        { { 1, 1, 0, 2, 2, 2, 0, 3 }, { 1, 1, 0, 2, 2, 2, 0, 3 }, { 0, 0, 0, 0, 0, 0, 0, 0 }, { 4, 4, 4, 0, 5, 0, 0, 0 }, { 4, 4, 4, 0, 0, 0, 0, 0 }, { 4, 4, 4, 0, 0, 0, 0, 0 } },
        { { 3, 3, 3, 0, 1, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0 }, { 2, 2, 0, 5, 5, 5, 0, 0 }, { 2, 2, 0, 5, 5, 5, 0, 0 }, { 0, 0, 0, 5, 5, 5, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0 } },
        { { 6, 6, 6, 6, 0, 7, 0, 0 }, { 6, 6, 6, 6, 0, 7, 0, 0 }, { 6, 6, 6, 6, 0, 0, 0, 0 }, { 6, 6, 6, 6, 0, 8, 8, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0, 0, 0 } },
    };
    for (size_t d = 0; d < scenes.size(); ++d) {
        scenes[d].loadGrid(grids[d], ParseMode::Parts4, true, 0);
        for (auto o : scenes[d].inScene(scenes[d].activeScene(), "Object"))
            (scenes[d].get(o, "width") == scenes[d].get(o, "height") ? pos : neg).push_back({ &scenes[d], o, d });
    }
    auto sels = induceSelectors("Object", "x", pos, neg, 3);
    ASSERT_FALSE(sels.empty());
    std::string text = formatPred(sels.front());
    EXPECT_TRUE(text.find("width") != std::string::npos && text.find("height") != std::string::npos) << text;
}

TEST(CellArenaTest, Milestone4_ToolFinderSuppliesNumericRelation)
{
    std::vector<CellArena> scenes(3);
    std::vector<CellRef> cells;
    std::vector<int64_t> goal;
    std::vector<GridData> grids { { { 1, 1, 0, 2, 0, 0 } }, { { 3, 3, 3, 0, 4, 4 } }, { { 5, 5, 5, 5, 0, 6 } } };
    for (size_t d = 0; d < scenes.size(); ++d) {
        scenes[d].loadGrid(grids[d], ParseMode::Parts4, true, 0);
        for (auto o : scenes[d].inScene(scenes[d].activeScene(), "Object")) {
            cells.push_back({ &scenes[d], o, d });
            goal.push_back(3 * scenes[d].get(o, "area").asInt());
        }
    }
    InductionStats stats;
    auto values = solveCellValues("Object", "x", cells, goal, 3, &stats);
    ASSERT_FALSE(values.empty());
    EXPECT_GE(stats.toolFinderHits, 1);
    for (size_t i = 0; i < cells.size(); ++i)
        EXPECT_EQ(evaluateExpr(*cells[i].arena, values.front(), "x", cells[i].id).asInt(), goal[i]) << formatExpr(values.front());
    EXPECT_FALSE(toolFinderRelations({ { 2, 4 }, { 3, 9 } }).empty() && toolFinderRelations({ { 2, 6 }, { 4, 12 } }).empty());
}

TEST(CellArenaTest, Milestone4_HideSmallerSameColorThenOverlayEmerges)
{
    GridPairs train {
        { { { 1, 1, 0, 5, 0, 0, 2 }, { 0, 0, 1, 5, 0, 2, 2 } }, { { 1, 1, 2 }, { 0, 2, 2 } } },
        { { { 3, 0, 0, 5, 0, 0, 4 }, { 0, 4, 0, 5, 0, 0, 4 }, { 0, 4, 0, 5, 0, 0, 4 } }, { { 3, 0, 4 }, { 0, 0, 4 }, { 0, 0, 4 } } },
        { { { 8, 0, 0, 5, 6, 0, 0 }, { 0, 0, 0, 5, 0, 0, 0 }, { 6, 6, 6, 5, 0, 0, 0 } }, { { 8, 0, 0 }, { 0, 0, 0 }, { 6, 6, 6 } } },
    };
    SynthTelemetry tel;
    auto programs = synthesizePrograms(train, {}, &tel);
    ASSERT_FALSE(programs.empty());
    EXPECT_GT(tel.projectedIslands, 0);
    auto& root = programs.front().program.root;
    ASSERT_EQ(root->kind, OpKind::Seq) << programs.front().dsl;
    EXPECT_EQ(root->steps.back()->kind, OpKind::OverlayPanels) << programs.front().dsl;
    GridData x { { 7, 7, 0, 5, 0, 0, 9 }, { 0, 0, 0, 5, 7, 0, 9 } };
    EXPECT_EQ(replayGridProgramJson(programToJson(programs.front().program), x), (GridData { { 7, 7, 9 }, { 0, 0, 9 } })) << programs.front().dsl;
}

TEST(CellArenaTest, Milestone5_PixelRelations)
{
    CellArena a;
    a.loadGrid({ { 0, 0, 0, 0, 0 }, { 3, 3, 3, 0, 4 }, { 3, 0, 3, 0, 0 }, { 3, 3, 3, 0, 0 }, { 0, 0, 0, 0, 0 } }, ParseMode::Parts4, true, 0);
    auto pixels = a.get(a.activeScene(), "pixels").items;
    auto at     = [&](int x, int y) { return pixels[static_cast<size_t>(y * 5 + x)]; };
    auto color  = [&](CellId c) { return a.get(c, "color").asInt(-1); };
    EXPECT_EQ(color(a.get(at(3, 1), "seenLeft").asRef()), 3);
    EXPECT_EQ(color(a.get(at(3, 1), "seenRight").asRef()), 4);
    EXPECT_FALSE(a.has(at(3, 1), "seenUp"));
    EXPECT_FALSE(a.has(at(3, 1), "touching"));
    EXPECT_EQ(color(a.get(at(4, 0), "touching").asRef()), 4);
    EXPECT_EQ(a.get(at(1, 2), "seenLeft"), a.get(at(1, 2), "boxOf"));
    EXPECT_EQ(a.get(a.get(at(1, 2), "hole").asRef(), "area").asInt(), 1);
    EXPECT_FALSE(a.has(at(0, 1), "boxOf"));
    EXPECT_EQ(a.get(at(0, 1), "mirrorXColor").asInt(), 4);
    EXPECT_EQ(a.get(at(0, 1), "mirrorYColor").asInt(), 3);
    a.loadGrid({ { 7, 0 } }, ParseMode::Parts4, true, 0);
    auto second = a.get(a.activeScene(), "pixels").items[1];
    EXPECT_EQ(color(a.get(second, "seenLeft").asRef()), 7);
    EXPECT_FALSE(a.has(second, "transposeColor"));
}

TEST(CellArenaTest, Milestone5_DrawnShapeIsInducedFromPixelRelations)
{
    auto pair = [](int w, int h, int mx, int my, int c) {
        GridData x(static_cast<size_t>(h), std::vector<int>(static_cast<size_t>(w)));
        x[static_cast<size_t>(my)][static_cast<size_t>(mx)] = c;
        auto y = x;
        for (int r = my; r < h; ++r)
            y[static_cast<size_t>(r)][static_cast<size_t>(mx)] = c;
        return std::make_pair(x, y);
    };
    GridPairs train { pair(6, 5, 1, 1, 2), pair(5, 7, 3, 2, 4), pair(8, 6, 5, 0, 6) };
    auto programs = synthesizePrograms(train);
    ASSERT_FALSE(programs.empty());
    auto [x, y] = pair(9, 9, 4, 3, 8);
    EXPECT_EQ(replayGridProgramJson(programToJson(programs.front().program), x), y) << programs.front().dsl;
}

TEST(CellArenaTest, Milestone5_SelectorsRelateTheCellToSomething)
{
    CellArena a, b;
    a.loadGrid({ { 1, 1, 0, 2 }, { 0, 0, 0, 0 } }, ParseMode::Parts4, true, 0);
    b.loadGrid({ { 1, 0, 2, 0 }, { 0, 0, 0, 0 } }, ParseMode::Parts4, true, 0);
    std::vector<CellRef> pos, neg;
    for (auto id : a.get(a.activeScene(), "pixels").items)
        pos.push_back({ &a, id, 0 });
    for (auto id : b.get(b.activeScene(), "pixels").items)
        neg.push_back({ &b, id, 1 });
    for (auto& selector : induceSelectors("Pixel", "x", pos, neg, 50))
        EXPECT_NE(formatPred(selector).find("x."), std::string::npos) << formatPred(selector);
}

TEST(CellArenaTest, Milestone6_DiagonalSightAndNeighborColors)
{
    CellArena a;
    a.loadGrid({ { 0, 0, 0 }, { 0, 0, 0 }, { 5, 0, 0 } }, ParseMode::Parts4, true, 0);
    auto pixels = a.get(a.activeScene(), "pixels").items;
    EXPECT_EQ(a.get(a.get(pixels[2], "seenDownLeft").asRef(), "color").asInt(), 5);
    EXPECT_FALSE(a.has(pixels[1], "seenDownLeft"));
    EXPECT_FALSE(a.has(pixels[4], "touching"));
    EXPECT_EQ(a.get(pixels[4], "downLeftColor").asInt(-1), 5);
    EXPECT_EQ(a.get(pixels[3], "downColor").asInt(-1), 5);
    EXPECT_FALSE(a.has(pixels[0], "upColor"));
}

TEST(CellArenaTest, Milestone6_GrowthFollowsAMaze)
{
    auto pair = [](size_t w, size_t h, uint32_t seed) {
        std::mt19937 rng(seed);
        GridData x(h, std::vector<int>(w));
        for (auto& row : x)
            for (int& c : row)
                c = rng() % 10 < 3 ? 5 : 0;
        x[0][0] = 2;
        x[0][1] = x[1][0] = x[1][1] = 0;
        auto y = x;
        for (size_t r = 0; r < h; ++r)
            for (size_t c = 0; c < w; ++c)
                if (y[r][c] == 0 && ((r && y[r - 1][c] == 2) || (c && y[r][c - 1] == 2)))
                    y[r][c] = 2;
        return std::make_pair(x, y);
    };
    auto programs = synthesizePrograms({ pair(9, 9, 1), pair(10, 8, 2), pair(8, 11, 3) });
    ASSERT_FALSE(programs.empty());
    auto [x, y] = pair(13, 12, 4);
    EXPECT_EQ(replayGridProgramJson(programToJson(programs.front().program), x), y) << programs.front().dsl;
    EXPECT_NE(programs.front().dsl.find("REPEAT"), std::string::npos) << programs.front().dsl;
}

TEST(CellArenaTest, Milestone7_CanvasLinksReachTheSource)
{
    CellArena a;
    a.loadGrid({ { 1, 2 }, { 3, 4 } });
    ASSERT_TRUE(executeProgram(a, { OpNode::canvas(ExprNode::litInt(6), ExprNode::litInt(4), ExprNode::litInt(0)) }));
    auto color = [&](int x, int y, const char* link) {
        auto pixel = a.get(a.activeScene(), "pixels").items[static_cast<size_t>(y * 6 + x)];
        return a.get(a.get(pixel, link).asRef(), "color").asInt(-1);
    };
    EXPECT_EQ(color(2, 0, "tile"), 1);
    EXPECT_EQ(color(2, 0, "bounce"), 2);
    EXPECT_EQ(color(2, 0, "block"), 1);
    EXPECT_EQ(color(3, 3, "block"), 4);
    EXPECT_EQ(color(1, 0, "turned"), 3);
    EXPECT_EQ(color(2, 1, "inset"), 1);
    EXPECT_EQ(color(0, 0, "inset"), -1);
    auto source = a.sourceOf(a.activeScene());
    a.erase(a.activeScene(), "source");
    EXPECT_EQ(color(2, 0, "tile"), -1);
    a.linkSource(source);
    EXPECT_EQ(color(2, 0, "tile"), 1);
}

TEST(CellArenaTest, Milestone9_PixelChoiceReadsOneScene)
{
    auto x     = ExprNode::var("x");
    auto is    = [&](int c) { return PredNode::compare(CmpOp::Eq, ExprNode::get(x, "color"), ExprNode::litInt(c)); };
    auto paint = [&](int c) { return OpNode::set(x, "color", ExprNode::litInt(c)); };
    auto op    = OpNode::forEach("x", { "Pixel", nullptr }, OpNode::if_(is(1), paint(2), OpNode::if_(is(2), paint(1))));
    op->refreshScene = true;
    OpProgram p { op, ParseMode::Parts4, 0 };
    CellArena a;
    auto rec = reconstructProgramFromArena(a, materializeProgramInArena(a, p));
    EXPECT_EQ(programToJson(rec), programToJson(p));
    EXPECT_EQ(replayGridProgramJson(programToJson(rec), { { 1, 2, 0 }, { 3, 1, 2 } }), (GridData { { 2, 1, 0 }, { 3, 2, 1 } }));
}

TEST(CellArenaTest, Milestone9_CoverOrdersOverlappingRules)
{
    auto pair = [](int w, std::vector<std::array<int, 4>> bars) {
        GridData x(9, std::vector<int>(static_cast<size_t>(w))), y = x;
        for (auto [row, col, length, color] : bars)
            for (int i = col; i < col + length; ++i) {
                x[static_cast<size_t>(row)][static_cast<size_t>(i)] = color;
                y[static_cast<size_t>(row)][static_cast<size_t>(i)] = color == 2 ? 7 : length == 3 ? 4 : 6;
            }
        return std::make_pair(x, y);
    };
    GridPairs train {
        pair(8, { { 0, 1, 3, 2 }, { 2, 0, 2, 2 }, { 4, 2, 3, 3 }, { 6, 4, 2, 5 }, { 8, 1, 4, 3 } }),
        pair(9, { { 1, 0, 2, 2 }, { 3, 3, 3, 5 }, { 5, 5, 3, 2 }, { 7, 1, 4, 5 } }),
        pair(10, { { 0, 5, 4, 3 }, { 2, 2, 3, 2 }, { 4, 1, 3, 3 }, { 6, 6, 4, 2 }, { 8, 3, 2, 5 } }),
        pair(8, { { 1, 2, 4, 5 }, { 3, 0, 3, 2 }, { 5, 4, 3, 5 }, { 7, 1, 2, 3 } }),
    };
    auto [input, expected] = pair(11, { { 0, 0, 3, 3 }, { 2, 6, 3, 2 }, { 4, 2, 4, 5 }, { 6, 7, 2, 2 }, { 8, 1, 2, 3 } });
    auto result            = synthesizePrograms(train, {});
    ASSERT_FALSE(result.empty());
    EXPECT_EQ(replayGridProgramJson(programToJson(result.front().program), input), expected) << result.front().dsl;
    EXPECT_NE(result.front().dsl.find("ELSE"), std::string::npos) << result.front().dsl;
}

TEST(CellArenaTest, BackgroundWorkPreservesSelectedFit)
{
    SynthTelemetry chosen, other;
    chosen.background = 0;
    chosen.vmTicks = 5;
    chosen.lopoPass2 = 2;
    chosen.bestError = 0;
    other.background = 3;
    other.vmTicks = 12;
    other.foldStates = 4;
    other.pageDetaches = 7;
    other.peakArenaCells = 80;
    other.induction.obligations = 6;
    other.lopoPass2 = 1;
    chosen.addBackgroundWork(other);
    EXPECT_EQ(chosen.vmTicks, 17);
    EXPECT_EQ(chosen.foldStates, 4);
    EXPECT_EQ(chosen.pageDetaches, 7u);
    EXPECT_EQ(chosen.peakArenaCells, 80u);
    EXPECT_EQ(chosen.induction.obligations, 6);
    EXPECT_EQ(chosen.lopoPass2, 2);
    EXPECT_EQ(chosen.background, 0);
    EXPECT_EQ(chosen.bestError, 0);
}

TEST(CellArenaTest, Milestone9_BlackIsTheSecondBackground)
{
    GridPairs train {
        { { { 2, 2, 2, 0, 2 }, { 2, 2, 0, 0, 0 }, { 2, 2, 0, 2, 0 }, { 0, 0, 0, 0, 0 }, { 0, 2, 0, 2, 2 } },
          { { 2, 2, 2, 0, 1 }, { 2, 2, 0, 0, 0 }, { 2, 2, 0, 1, 0 }, { 0, 0, 0, 0, 0 }, { 0, 1, 0, 2, 2 } } },
        { { { 2, 0, 2, 2, 2 }, { 0, 0, 2, 2, 2 }, { 2, 0, 2, 2, 2 }, { 0, 0, 0, 0, 0 }, { 2, 0, 2, 2, 0 } },
          { { 1, 0, 2, 2, 2 }, { 0, 0, 2, 2, 2 }, { 1, 0, 2, 2, 2 }, { 0, 0, 0, 0, 0 }, { 1, 0, 2, 2, 0 } } },
        { { { 2, 2, 2, 2, 0 }, { 2, 2, 2, 0, 0 }, { 0, 0, 0, 0, 2 }, { 2, 2, 0, 0, 0 }, { 2, 2, 0, 2, 0 } },
          { { 2, 2, 2, 2, 0 }, { 2, 2, 2, 0, 0 }, { 0, 0, 0, 0, 1 }, { 2, 2, 0, 0, 0 }, { 2, 2, 0, 1, 0 } } },
    };
    GridData input = { { 0, 2, 0, 2, 2 }, { 0, 0, 0, 2, 2 }, { 2, 2, 0, 0, 0 }, { 2, 2, 0, 2, 0 }, { 2, 2, 0, 0, 0 } }, expected = { { 0, 1, 0, 2, 2 }, { 0, 0, 0, 2, 2 }, { 2, 2, 0, 0, 0 }, { 2, 2, 0, 1, 0 }, { 2, 2, 0, 0, 0 } };
    SynthTelemetry tel;
    auto result = synthesizePrograms(train, {}, &tel);
    ASSERT_FALSE(result.empty()) << tel.bestProgram;
    EXPECT_EQ(tel.background, 0) << result.front().dsl;
    EXPECT_EQ(tel.backgroundAttempts, 2);
    EXPECT_EQ(result.front().program.forcedBg, 0);
    EXPECT_EQ(replayGridProgramJson(programToJson(result.front().program), input), expected) << result.front().dsl;
}

TEST(CellArenaTest, Milestone10_PanelsOverlayByPriority)
{
    std::mt19937 random(10);
    auto pair = [&]() {
        GridData x(3, std::vector<int>(11, 0)), y(3, std::vector<int>(3, 0));
        for (int r = 0; r < 3; ++r) {
            x[static_cast<size_t>(r)][3] = x[static_cast<size_t>(r)][7] = 5;
            for (int c = 0; c < 3; ++c) {
                std::array<int, 3> on { static_cast<int>(random() % 2), static_cast<int>(random() % 2), static_cast<int>(random() % 2) };
                for (int k = 0; k < 3; ++k)
                    x[static_cast<size_t>(r)][static_cast<size_t>(4 * k + c)] = on[static_cast<size_t>(k)] ? k + 1 : 0;
                y[static_cast<size_t>(r)][static_cast<size_t>(c)] = on[2] ? 3 : on[0] ? 1 : on[1] ? 2 : 0;
            }
        }
        return std::make_pair(x, y);
    };
    GridPairs train { pair(), pair(), pair(), pair() };
    auto [input, expected] = pair();
    auto result            = synthesizePrograms(train, {});
    ASSERT_FALSE(result.empty());
    EXPECT_EQ(replayGridProgramJson(programToJson(result.front().program), input), expected) << result.front().dsl;
    EXPECT_NE(result.front().dsl.find("layer"), std::string::npos) << result.front().dsl;
}

TEST(CellArenaTest, Milestone10_ObjectsSlideUntilTheyTouch)
{
    auto pair = [](std::array<int, 2> anchor, std::array<int, 2> from, std::array<int, 2> to) {
        GridData x(10, std::vector<int>(10, 0));
        auto y     = x;
        auto block = [](GridData& g, int r, int c) {
            for (int i = 0; i < 2; ++i)
                for (int j = 0; j < 2; ++j)
                    g[static_cast<size_t>(r + i)][static_cast<size_t>(c + j)] = 8;
        };
        auto bend = [](GridData& g, int r, int c) {
            g[static_cast<size_t>(r)][static_cast<size_t>(c)] = g[static_cast<size_t>(r + 1)][static_cast<size_t>(c)] = g[static_cast<size_t>(r + 1)][static_cast<size_t>(c + 1)] = 2;
        };
        block(x, anchor[0], anchor[1]);
        block(y, anchor[0], anchor[1]);
        bend(x, from[0], from[1]);
        bend(y, to[0], to[1]);
        return std::make_pair(x, y);
    };
    GridPairs train {
        pair({ 4, 7 }, { 4, 1 }, { 4, 5 }),
        pair({ 6, 3 }, { 1, 3 }, { 4, 3 }),
        pair({ 2, 2 }, { 2, 6 }, { 2, 4 }),
        pair({ 0, 2 }, { 5, 2 }, { 2, 2 }),
    };
    auto [input, expected] = pair({ 0, 5 }, { 7, 5 }, { 2, 5 });
    auto result            = synthesizePrograms(train, {});
    ASSERT_FALSE(result.empty());
    EXPECT_EQ(replayGridProgramJson(programToJson(result.front().program), input), expected) << result.front().dsl;
    EXPECT_NE(result.front().dsl.find("dock"), std::string::npos) << result.front().dsl;
}

TEST(CellArenaTest, Milestone10_PeriodicPatternUnderAMask)
{
    std::mt19937 random(7);
    auto pair = [&](int ph, int pw, int top, int left) {
        GridData tile(static_cast<size_t>(ph), std::vector<int>(static_cast<size_t>(pw)));
        for (auto& row : tile)
            for (auto& v : row)
                v = 1 + static_cast<int>(random() % 4);
        GridData y(10, std::vector<int>(10));
        for (int r = 0; r < 10; ++r)
            for (int c = 0; c < 10; ++c)
                y[static_cast<size_t>(r)][static_cast<size_t>(c)] = tile[static_cast<size_t>(r % ph)][static_cast<size_t>(c % pw)];
        auto x = y;
        for (int r = top; r < top + 3; ++r)
            for (int c = left; c < left + 4; ++c)
                x[static_cast<size_t>(r)][static_cast<size_t>(c)] = 0;
        return std::make_pair(x, y);
    };
    GridPairs train { pair(2, 3, 1, 2), pair(3, 2, 5, 5), pair(3, 3, 0, 6) };
    auto [input, expected] = pair(2, 4, 6, 1);
    auto result            = synthesizePrograms(train, {});
    ASSERT_FALSE(result.empty());
    EXPECT_EQ(replayGridProgramJson(programToJson(result.front().program), input), expected) << result.front().dsl;
    EXPECT_NE(result.front().dsl.find("periodColor"), std::string::npos) << result.front().dsl;
}

TEST(CellArenaTest, Milestone10_ObjectsMoveByTheirOwnWidth)
{
    auto pair = [](std::vector<std::array<int, 4>> boxes) {
        GridData x(9, std::vector<int>(14, 0));
        auto y = x;
        for (auto [r, c, w, h] : boxes)
            for (int i = r; i < r + h; ++i)
                for (int j = c; j < c + w; ++j) {
                    x[static_cast<size_t>(i)][static_cast<size_t>(j)]     = 6;
                    y[static_cast<size_t>(i)][static_cast<size_t>(j + w)] = 6;
                }
        return std::make_pair(x, y);
    };
    GridPairs train {
        pair({ { 0, 0, 2, 2 }, { 4, 3, 3, 2 } }),
        pair({ { 1, 1, 1, 3 }, { 5, 2, 4, 3 } }),
        pair({ { 0, 5, 3, 1 }, { 3, 0, 2, 4 } }),
    };
    auto [input, expected] = pair({ { 0, 1, 4, 2 }, { 4, 2, 1, 1 }, { 6, 6, 2, 2 } });
    auto result            = synthesizePrograms(train, {});
    ASSERT_FALSE(result.empty());
    EXPECT_EQ(replayGridProgramJson(programToJson(result.front().program), input), expected) << result.front().dsl;
    EXPECT_NE(result.front().dsl.find("x.width"), std::string::npos) << result.front().dsl;
}

TEST(CellArenaTest, Milestone7_CanvasLearnsASelfSimilarPattern)
{
    auto pair = [](GridData x) {
        GridData y(9, std::vector<int>(9, 0));
        for (size_t r = 0; r < 9; ++r)
            for (size_t c = 0; c < 9; ++c)
                if (x[r / 3][c / 3])
                    y[r][c] = x[r % 3][c % 3];
        return std::make_pair(x, y);
    };
    auto programs = synthesizePrograms({ pair({ { 0, 7, 7 }, { 7, 7, 7 }, { 0, 7, 7 } }), pair({ { 4, 0, 4 }, { 0, 0, 0 }, { 0, 4, 0 } }), pair({ { 0, 0, 0 }, { 0, 0, 2 }, { 2, 0, 2 } }) });
    ASSERT_FALSE(programs.empty());
    auto [x, y] = pair({ { 6, 6, 0 }, { 6, 0, 0 }, { 0, 6, 6 } });
    EXPECT_EQ(replayGridProgramJson(programToJson(programs.front().program), x), y) << programs.front().dsl;
}

TEST(CellArenaTest, OwnerEditsInvalidateOnlyTheEditedSnapshot)
{
    CellArena a;
    a.loadGrid({ { 2, 0, 3 } }, ParseMode::Parts4, true, 0);
    auto pixels = a.get(a.activeScene(), "pixels").items;
    auto owner = a.get(pixels.back(), "owner");
    ASSERT_FALSE(owner.isEmpty());
    ASSERT_EQ(a.get(pixels.front(), "seenRight"), owner);
    auto copy = a;
    copy.erase(pixels.back(), "owner");
    EXPECT_FALSE(copy.has(pixels.front(), "seenRight"));
    EXPECT_EQ(a.get(pixels.front(), "seenRight"), owner);
    copy.set(pixels.back(), "owner", owner);
    EXPECT_EQ(copy.get(pixels.front(), "seenRight"), owner);
    copy.set(pixels.front(), "index", Val::makeInt(2));
    EXPECT_FALSE(copy.has(pixels.front(), "seenRight"));
    EXPECT_EQ(copy.get(pixels.front(), "seenLeft"), a.get(pixels.front(), "owner"));
}

TEST(CellArenaTest, RollbackDiscardsSpeculativeRelationColumns)
{
    CellArena a;
    a.loadGrid({ { 2, 0, 2 } }, ParseMode::Parts4, true, 0);
    auto pixels = a.get(a.activeScene(), "pixels").items;
    ASSERT_EQ(pixels.size(), 3u);
    auto cp = a.checkpoint();
    a.set(pixels.back(), "color", Val::makeInt(3));
    EXPECT_FALSE(a.has(pixels[1], "rowBridge"));
    a.rollback(cp);
    EXPECT_TRUE(a.perceptsValid());
    EXPECT_EQ(a.get(pixels[1], "rowBridge").asInt(), 2);

    auto version = a.sceneVersion();
    cp = a.checkpoint();
    auto nested = a.checkpoint();
    a.rollback(nested);
    a.loadGrid({ { 4, 0, 4 } });
    a.rollback(cp);
    EXPECT_EQ(a.get(a.activeScene(), "pixels").items, pixels);
    EXPECT_EQ(a.sceneVersion(), version);
}

TEST(CellArenaTest, RelationsAsData_CatalogueTermsEvaluateOnAFrame)
{
    using namespace infocell::cells::relations;
    auto term = [](const std::string& slot) {
        for (const auto& r : catalogue())
            if (r.slot == slot)
                return r.term;
        return RelPtr {};
    };
    Frame f;
    f.w = 5, f.h = 1, f.bg = 0;
    f.pixels = { 11, 12, 13, 14, 15 };
    f.owners.assign(5, 0);
    std::vector<int> colors { 3, 0, 0, 3, 0 };
    Rel stationary;
    stationary.kind = Rel::Ray;
    EXPECT_EQ(evaluate(stationary, f, colors), Column(5, kNone));
    stationary.stop = Stop::Foreground;
    EXPECT_EQ(evaluate(stationary, f, colors), Column(5, kNone));
    ASSERT_TRUE(term("rowBridge"));
    ASSERT_TRUE(term("mirrorXColor"));
    ASSERT_TRUE(term("bounce"));
    EXPECT_EQ(evaluate(Rel {}, f, colors), Column(5, kNone));
    EXPECT_EQ(evaluate(*term("rowBridge"), f, {}), Column(5, kNone));
    EXPECT_EQ(evaluate(*term("rowBridge"), f, { 3 }), Column(5, kNone));
    EXPECT_EQ(evaluate(*term("rowBridge"), f, colors), (Column { kNone, 3, 3, kNone, kNone }));
    EXPECT_EQ(evaluate(*term("mirrorXColor"), f, colors), (Column { 15, 14, 13, 12, 11 }));
    f.sw = 2, f.sh = 1;
    f.sourcePixels = { 21, 22 };
    EXPECT_EQ(evaluate(*term("bounce"), f, colors), (Column { 21, 22, 22, 21, 21 }));
}

} // namespace

int main(int argc, char** argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
