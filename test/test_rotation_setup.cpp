#include <catch2/catch_test_macros.hpp>

#include "lib/assembly.h"
#include "lib/disassembler_0.h"
#include "lib/disassemblerpool.h"
#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/rotationtables.h"
#include "lib/solver/solversession.h"
#include "lib/stl.h"
#include "test_helpers.h"

#include <atomic>
#include <chrono>
#include <future>
#include <memory>

namespace {

/* pure turns only keep the table builds in these tests short; fast, so
 * that a context has one set of tables */
const rotationSettings_t SMALL = { { 0.081, 0 }, {}, {}, ROTATION_FAST };

std::unique_ptr<puzzle_c> loadPuzzle(const char * path) {
  auto p = puzzle_c::load(path);
  REQUIRE(p != nullptr);
  REQUIRE(p->getNumberOfProblems() > 0);
  return p;
}

/* One cube puzzle and its tables for the whole file: while the tables are
 * alive, every later request for them is served from the cache. */
problem_c & pelikan(void) {
  static auto puzzle = loadPuzzle("examples/PelikanBurr.xmpuzzle");
  return *puzzle->getProblem(0);
}

std::shared_ptr<const rotationGeometry::rotationTables_c> pelikanTables(void) {
  static auto tables = rotationTablesFor(*makeSolverSpec(pelikan()), SMALL);
  return tables;
}

std::shared_ptr<rotationContext_c> pelikanContext(void) {
  static auto context = rotationContextFor(makeSolverSpec(pelikan()), SMALL);
  return context;
}

}

TEST_CASE("rotation tables are shared per settings and freed with their last user", "[rotations]") {

  /* settings of its own, so tables other tests keep alive do not interfere */
  const rotationSettings_t settings = { { 0.07, 0 }, {}, {} };
  releaseRotationTables();

  auto a = sharedRotationTables(settings, 3);
  REQUIRE(a != nullptr);
  CHECK(a->getRadius() == 3);
  CHECK(a->size() == 1);

  /* same settings, smaller radius: the cached table serves it */
  auto b = sharedRotationTables(settings, 2);
  CHECK(b == a);

  /* larger radius or other settings: separate tables */
  auto c = sharedRotationTables(settings, 4);
  CHECK(c != a);
  CHECK(c->getRadius() == 4);
  auto d = sharedRotationTables({ { 0.05, 0 }, {}, {} }, 3);
  CHECK(d != a);

  /* c serves everything a did, so a is not kept */
  std::weak_ptr<const rotationGeometry::rotationTables_c> watch = a;
  a.reset();
  b.reset();
  CHECK(watch.expired());

  /* the two most recent sets (d, c) outlive their users until released */
  std::weak_ptr<const rotationGeometry::rotationTables_c> watchC = c, watchD = d;
  c.reset();
  d.reset();
  CHECK_FALSE(watchC.expired());
  CHECK_FALSE(watchD.expired());
  releaseRotationTables();
  CHECK(watchC.expired());
  CHECK(watchD.expired());
}

TEST_CASE("the most recently used rotation tables are kept for the next solve", "[rotations]") {

  const rotationSettings_t first = { { 0.071, 0 }, {}, {} }, second = { { 0.072, 0 }, {}, {} }, third = { { 0.073, 0 }, {}, {} };
  releaseRotationTables();

  /* one design after another: the second request is served by the kept set */
  std::weak_ptr<const rotationGeometry::rotationTables_c> watch = sharedRotationTables(first, 2);
  REQUIRE_FALSE(watch.expired());
  CHECK(sharedRotationTables(first, 2) == watch.lock());

  /* a third set of settings pushes out the least recently used one */
  std::weak_ptr<const rotationGeometry::rotationTables_c> watchSecond = sharedRotationTables(second, 2);
  CHECK(sharedRotationTables(first, 2) == watch.lock());   // first is now the most recent
  sharedRotationTables(third, 2);
  CHECK_FALSE(watch.expired());
  CHECK(watchSecond.expired());

  releaseRotationTables();
  CHECK(watch.expired());
}

namespace {

/* holds a table build at its start until the test lets it go */
std::promise<void> buildStarted, buildMayGo;
std::shared_future<void> buildMayGoFuture;

void holdBuild(void) {
  buildStarted.set_value();
  buildMayGoFuture.wait();
}

}

TEST_CASE("a table build in progress blocks neither other requests nor releasing the kept tables", "[rotations]") {

  const rotationSettings_t slow = { { 0.074, 0 }, {}, {} }, other = { { 0.075, 0 }, {}, {} };
  releaseRotationTables();

  buildStarted = {};
  buildMayGo = {};
  buildMayGoFuture = buildMayGo.get_future().share();
  std::future<void> started = buildStarted.get_future();
  auto before = setRotationTableBuildHook(holdBuild);

  /* an abandoned solve's build, say */
  auto building = std::async(std::launch::async, [&] { return sharedRotationTables(slow, 2); });
  REQUIRE(started.wait_for(std::chrono::seconds(30)) == std::future_status::ready);
  setRotationTableBuildHook(before);

  /* opening a puzzle releases the kept tables, and other tables can be
   * built, while that build waits */
  auto release = std::async(std::launch::async, [] { releaseRotationTables(); });
  CHECK(release.wait_for(std::chrono::seconds(30)) == std::future_status::ready);
  auto others = std::async(std::launch::async, [&] { return sharedRotationTables(other, 2); });
  CHECK(others.wait_for(std::chrono::seconds(60)) == std::future_status::ready);
  CHECK(building.wait_for(std::chrono::seconds(0)) != std::future_status::ready);

  buildMayGo.set_value();
  std::weak_ptr<const rotationGeometry::rotationTables_c> watch = building.get();

  /* the build began before the release, so its tables are not kept */
  CHECK(watch.expired());
  /* the other request began after it, so its are */
  std::weak_ptr<const rotationGeometry::rotationTables_c> watchOther = others.get();
  CHECK_FALSE(watchOther.expired());
  releaseRotationTables();
  CHECK(watchOther.expired());
}

TEST_CASE("rotation tables exist only for cube grids", "[rotations]") {

  auto tables = pelikanTables();
  REQUIRE(tables != nullptr);
  CHECK(tables->getRadius() >= rotationRadiusFor(*makeSolverSpec(pelikan())));
  CHECK(rotationTablesFor(*makeSolverSpec(pelikan()), SMALL) == tables);

  auto hex = loadPuzzle("examples/HexSticks.xmpuzzle");
  REQUIRE(hex->getGridType()->getType() != gridType_c::GT_BRICKS);
  CHECK(rotationTablesFor(*makeSolverSpec(*hex->getProblem(0)), SMALL) == nullptr);
}

TEST_CASE("a rotation context exists only for cube grids and shares the tables", "[rotations]") {

  auto context = pelikanContext();
  REQUIRE(context != nullptr);
  CHECK(&context->tables() == pelikanTables().get());

  /* built in the background: the same tables once they are there */
  auto background = rotationContextFor(makeSolverSpec(pelikan()), SMALL, true);
  REQUIRE(background != nullptr);
  CHECK(&background->tables() == pelikanTables().get());

  auto hex = loadPuzzle("examples/HexSticks.xmpuzzle");
  CHECK(rotationContextFor(makeSolverSpec(*hex->getProblem(0)), SMALL) == nullptr);
}

TEST_CASE("the puzzle's stored model wins over the settings' default", "[rotations]") {

  auto puzzle = loadPuzzle("examples/PelikanBurr.xmpuzzle");
  problem_c & problem = *puzzle->getProblem(0);

  auto plain = rotationContextFor(makeSolverSpec(problem), SMALL);
  REQUIRE(plain != nullptr);
  CHECK(plain->getSettings().model.play == SMALL.model.play);
  CHECK(plain->getSettings().model.chamfer == SMALL.model.chamfer);

  problem.setRotationModel({ 0.06, 0.04 });
  auto stored = rotationContextFor(makeSolverSpec(problem), SMALL);
  REQUIRE(stored != nullptr);
  CHECK(stored->getSettings().model.play == 0.06);
  CHECK(stored->getSettings().model.chamfer == 0.04);
  /* the rest of the settings are the solver's */
  CHECK(stored->getSettings().amounts == SMALL.amounts);
  CHECK(rotationSettingsFor(*makeSolverSpec(problem), SMALL).model.chamfer == 0.04);
}

TEST_CASE("each rotation mode gets the context it needs", "[rotations]") {

  auto puzzle = loadPuzzle("examples/PelikanBurr.xmpuzzle");
  problem_c & problem = *puzzle->getProblem(0);
  auto in = [](rotationMode_e mode) {
    rotationSettings_t s = SMALL;
    s.mode = mode;
    return s;
  };

  /* off: none at all, as without rotation moves */
  CHECK(rotationContextFor(makeSolverSpec(problem), in(ROTATION_OFF)) == nullptr);

  /* fast: the family only, its groups from the family's tables */
  auto fast = rotationContextFor(makeSolverSpec(problem), in(ROTATION_FAST));
  REQUIRE(fast != nullptr);
  CHECK_FALSE(fast->planner());
  CHECK_FALSE(fast->endPoseClosure());
  CHECK(&fast->closureTables() == &fast->tables());

  /* balanced: a second set of tables, the gate, at play + max(play, 0.04) */
  auto balanced = rotationContextFor(makeSolverSpec(problem), in(ROTATION_BALANCED));
  REQUIRE(balanced != nullptr);
  CHECK(balanced->planner());
  CHECK_FALSE(balanced->endPoseClosure());
  CHECK(&balanced->closureTables() != &balanced->tables());
  CHECK(balanced->closureTables().getRadius() == balanced->tables().getRadius());

  /* slow: no second set; its groups come from the end pose */
  auto slow = rotationContextFor(makeSolverSpec(problem), in(ROTATION_SLOW));
  REQUIRE(slow != nullptr);
  CHECK(slow->planner());
  CHECK(slow->endPoseClosure());
  CHECK(&slow->closureTables() == &slow->tables());
}

TEST_CASE("a tables job run ahead on another thread leaves rotationContextFor nothing to build", "[rotations]") {

  /* settings of its own, pure turns to keep the builds short; balanced, so
   * that the job builds the gate's tables too */
  const rotationSettings_t own = { { 0.067, 0 }, {}, {}, ROTATION_BALANCED };
  releaseRotationTables();

  /* where there is no context there is nothing to build */
  rotationSettings_t off = own;
  off.mode = ROTATION_OFF;
  CHECK_FALSE(rotationTablesJob(*makeSolverSpec(pelikan()), off).needed());
  CHECK(rotationTablesJob(*makeSolverSpec(pelikan()), off).run().empty());

  const rotationTablesJob_c job = rotationTablesJob(*makeSolverSpec(pelikan()), own);
  REQUIRE(job.needed());
  CHECK(job == rotationTablesJob(*makeSolverSpec(pelikan()), own));
  rotationSettings_t fast = own;
  fast.mode = ROTATION_FAST;
  CHECK_FALSE(job == rotationTablesJob(*makeSolverSpec(pelikan()), fast));

  /* as a front end runs it, holding what it gives */
  const auto held = std::async(std::launch::async, [job] { return job.run(); }).get();
  REQUIRE(held.size() == 2);

  static std::atomic<int> builds;
  builds = 0;
  auto before = setRotationTableBuildHook([] { builds++; });
  auto context = rotationContextFor(makeSolverSpec(pelikan()), own);
  setRotationTableBuildHook(before);
  REQUIRE(context != nullptr);
  CHECK(builds == 0);
  CHECK(&context->tables() == held[0].get());
  CHECK(&context->closureTables() == held[1].get());

  context.reset();
  releaseRotationTables();
}

TEST_CASE("the shared pair cache keeps the first set stored for a key", "[rotations]") {

  rotationContext_c context(makeSolverSpec(pelikan()), rotationSettings_t{}, std::async(std::launch::deferred, [] { return pelikanTables(); }).share());
  const rotationPairKey_t key = { 1, 2 }, other = { 1, 3 };

  const rotationPivotSet_t * found = nullptr;
  CHECK_FALSE(context.lookup(key, &found));

  auto first = std::make_unique<rotationPivotSet_t>();
  const rotationPivotSet_t * firstRaw = first.get();
  CHECK(context.store(key, first) == firstRaw);
  CHECK(first == nullptr);   // taken over by the cache

  /* a second worker that computed the same pair gets the first set back */
  auto second = std::make_unique<rotationPivotSet_t>();
  CHECK(context.store(key, second) == firstRaw);
  CHECK(context.lookup(key, &found));
  CHECK(found == firstRaw);

  /* "never blocks" is cached too */
  std::unique_ptr<rotationPivotSet_t> none;
  CHECK(context.store(other, none) == nullptr);
  found = firstRaw;
  CHECK(context.lookup(other, &found));
  CHECK(found == nullptr);

  CHECK(context.getSkipped() == 0);
  context.noteSkipped(rotationContext_c::SKIP_RADIUS);
  CHECK(context.getSkipped() == rotationContext_c::SKIP_RADIUS);
  CHECK(context.cacheBytes() > 0);
}

TEST_CASE("the shared pair cache respects its byte budget", "[rotations]") {

  const size_t budget = 256;
  rotationContext_c context(makeSolverSpec(pelikan()), rotationSettings_t{},
                            std::async(std::launch::deferred, [] { return pelikanTables(); }).share(), {}, budget);

  auto big = std::make_unique<rotationPivotSet_t>();
  big->bits.assign(64, 0);   // 512 B bitmap alone exceeds budget
  const rotationPivotSet_t * raw = big.get();
  CHECK(context.store({ 10, 20 }, big) == raw);
  CHECK(big != nullptr);     // refused: caller retains ownership
  CHECK(context.cacheBytes() == 0);

  auto small = std::make_unique<rotationPivotSet_t>();
  small->bits.assign(1, 1);
  const rotationPivotSet_t * smallRaw = small.get();
  CHECK(context.store({ 10, 21 }, small) == smallRaw);
  CHECK(small == nullptr);   // accepted into cache
  CHECK(context.cacheBytes() > 0);
  CHECK(context.cacheBytes() <= budget);
}

TEST_CASE("rotation contexts reach the disassemblers only when requested", "[rotations]") {

  problem_c & problem = pelikan();
  auto context = pelikanContext();
  REQUIRE(context != nullptr);

  SECTION("single disassembler") {
    CHECK_FALSE(disassembler_0_c(makeSolverSpec(problem), bttest::settings()).rotationMoves());
    CHECK(disassembler_0_c(makeSolverSpec(problem), bttest::settings(), context).rotationMoves());
  }

  SECTION("disassembler pool") {
    auto ignore = [](uint64_t, std::unique_ptr<assembly_c>, std::unique_ptr<separation_c>) {};
    for (unsigned int threads : { 1u, 2u }) {
      disassemblerPool_c off(makeSolverSpec(problem), bttest::withThreads(threads), ignore);
      CHECK(off.getRotationContext() == nullptr);
      disassemblerPool_c on(makeSolverSpec(problem), bttest::withThreads(threads), ignore, context);
      CHECK(on.getRotationContext() == context.get());
    }
  }

  SECTION("solver") {
    /* while the tables are alive the solver reuses them instead of building */
    auto spec = makeSolverSpec(problem);
    solverOptions_t opts;
    opts.settings.threads = 2;
    opts.settings.rotation = SMALL;

    opts.disassemble = true;
    opts.rotationMoves = false;
    solverSession_c plain(spec, opts);
    CHECK_FALSE(plain.rotationMoves());

    opts.rotationMoves = true;
    solverSession_c rotating(spec, opts);
    CHECK(rotating.rotationMoves());

    /* rotation moves are part of the disassembly: nothing without it */
    opts.disassemble = false;
    opts.rotationMoves = true;
    solverSession_c noDisassembly(spec, opts);
    CHECK_FALSE(noDisassembly.rotationMoves());
  }
}

TEST_CASE("each problem's pieces are checked for its own model", "[rotations][stl]") {

  puzzle_c puzzle(std::make_unique<gridType_c>(gridType_c::GT_BRICKS));
  const unsigned int piece = puzzle.addShape(1, 1, 1);
  puzzle.addShape(2, 1, 1);   // a shape no problem uses: the pieces are the same
  problem_c & a = *puzzle.getProblem(puzzle.addProblem());
  problem_c & b = *puzzle.getProblem(puzzle.addProblem());
  a.setShapeMaximum(piece, 1);
  b.setShapeMaximum(piece, 2);

  /* without a stored model: the pieces of slides, room for turns while
   * they may turn (user decision 2026-12-21) */
  const rotationGeometry::model_t def = slideModel;
  CHECK(rotationModelOf(a).play == def.play);
  CHECK_FALSE(a.getRotationModel());
  a.setRotations(true);
  CHECK(rotationModelOf(a).play == turnModel.play);
  CHECK(rotationModelOf(a).chamfer == turnModel.chamfer);
  CHECK(rotationSettings_t{}.model.play == turnModel.play);
  a.setRotations(false);

  /* the pieces are the problem's: problems sharing a shape may make it
   * differently */
  a.setRotationModel({ 0.0126, 0.05 });
  CHECK(rotationModelOf(a).chamfer == 0.05);
  CHECK(rotationModelOf(a).play == 0.0126);
  CHECK(rotationModelOf(b).chamfer == def.chamfer);

  /* the export dialog's note */
  std::unique_ptr<stlExporter_c> stl(puzzle.getGridType()->getStlExporter());
  stl->followModel({ 0.0126, 0.05 });
  CHECK(stlModelNote(*stl, rotationModelOf(a)).find("the pieces rotation moves are checked for")
        != std::string::npos);
  stl->setParameter(4, 1.0);
  CHECK(stlModelNote(*stl, rotationModelOf(a)).find("but rotation moves are checked for play 0.0126")
        != std::string::npos);

  gridType_c rhombic(gridType_c::GT_RHOMBIC);
  std::unique_ptr<stlExporter_c> other_grid(rhombic.getStlExporter());
  CHECK(stlModelNote(*other_grid, def).empty());
}
