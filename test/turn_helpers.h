#ifndef BURRTOOLS_TEST_TURN_HELPERS_H
#define BURRTOOLS_TEST_TURN_HELPERS_H

/* A disassembly made by hand that turns a piece once, for every kind of
 * turn the library records: each axis, either sense, every kind of path,
 * and the inverse record (the rest turning the other way). A solve finds
 * only the turns its puzzle allows -- AAA_most_rotations turns about x
 * only -- so the players' tests build these to trace the others. */

#include "lib/disassembly.h"
#include "lib/gridtype.h"
#include "lib/problem.h"
#include "lib/puzzle.h"
#include "lib/rotationgeometry.h"
#include "lib/symmetries.h"

#include <memory>
#include <string>
#include <vector>

namespace bttest {

struct turnCase_t {
  unsigned int axis;
  rotationGeometry::pathSpec_t path;
  bool inverse;

  std::string name(void) const {
    static const char * const kinds[] = { "pure", "wiggle", "slide", "planned", "ramp" };
    return std::string("axis ") + "xyz"[axis] + (path.sense ? " -90 " : " +90 ") + kinds[path.kind] +
           (inverse ? " inverse" : "");
  }
};

/* Every axis, sense, kind of path and record */
inline std::vector<turnCase_t> everyTurn(void) {
  using namespace rotationGeometry;
  std::vector<turnCase_t> out;
  for (unsigned int axis = 0; axis < 3; axis++)
    for (unsigned int sense = 0; sense < 2; sense++)
      for (bool inverse : { false, true }) {
        const pathSpec_t slide = { PATH_SLIDE, sense, 14, 0.5 };
        for (const pathSpec_t & p : { pathSpec_t{ PATH_PURE, sense, 0, 0 }, pathSpec_t{ PATH_WIGGLE, sense, 3, 0.25 }, slide,
                                      pathSpec_t{ PATH_RAMP, sense, 9, 0.55, {}, 45, 75 },
                                      // a planned path is any polyline: the slide's, as waypoints
                                      pathSpec_t{ PATH_PLANNED, sense, 0, 0, makePath(slide) } })
          out.push_back({ axis, p, inverse });
      }
  return out;
}

/* Pieces 0 and 1 of `problem` (a cube grid): piece 1 stands 6 cells along x
 * from piece 0, both in orientation 0; it turns a quarter as `turn` says
 * about the axis through the pivot (du, dv) from its hotspot cube's centre
 * (doubled, in the axis' plane: odd ones are a corner), then leaves along
 * +x. Only the states matter: nothing checks the pieces could move so. */
inline std::unique_ptr<separation_c> handTurn(const problem_c & problem, const turnCase_t & turn, int du = 1, int dv = 1) {
  using namespace rotationGeometry;
  const symmetries_c * sym = problem.getPuzzle().getGridType()->getSymmetries();
  const unsigned int sense = turn.path.sense ^ (turn.inverse ? 1 : 0);
  int x = 6, y = 0, z = 0;
  int pu, pv;
  inPlaneDoubled(x, y, z, turn.axis, &pu, &pv);
  pu += du;
  pv += dv;
  int hx, hy, hz;
  pivotOf(turn.axis, pu, pv, &hx, &hy, &hz);
  turnAbout(&x, &y, &z, hx, hy, hz, turn.axis, sense);
  const unsigned int t = sym->transAdd(0, quarterTurnTrans(turn.axis, sense));

  auto state = [](int x1, int y1, int z1, unsigned int t1) {
    auto s = std::make_unique<state_c>(2);
    s->set(0, 0, 0, 0);
    s->set(1, x1, y1, z1);
    s->setTrans(0, 0);
    s->setTrans(1, t1);
    return s;
  };
  auto start = state(6, 0, 0, 0);
  auto turned = state(x, y, z, t);
  turned->setRotation({ turn.axis, pu, pv, turn.path, { 1 }, turn.inverse });
  auto out = state(x + 20000, y, z, t);

  // a part of one piece needs no separation of its own
  auto sep = std::make_unique<separation_c>(nullptr, nullptr, std::vector<unsigned int>{ 0, 1 });
  // the states go in last first
  sep->addstate(std::move(out));
  sep->addstate(std::move(turned));
  sep->addstate(std::move(start));
  return sep;
}

}

#endif
