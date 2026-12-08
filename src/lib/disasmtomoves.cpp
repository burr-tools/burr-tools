/* BurrTools
 *
 * BurrTools is the legal property of its developers, whose
 * names are listed in the COPYRIGHT file, which is included
 * within the source distribution.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.

 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.

 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "disasmtomoves.h"

#include "disassembly.h"
#include "disassemblernode.h"
#include "gridtype.h"
#include "problem.h"
#include "puzzle.h"
#include "rotationgeometry.h"
#include "voxel.h"

#include <algorithm>
#include <cmath>
#include <numbers>

disasmToMoves_c::disasmToMoves_c(const separation_c * tr, unsigned int sz, unsigned int max)
  : tree(tr ? std::make_unique<separation_c>(tr) : nullptr),
    size(sz),
    moves(max * 4, 0.0f),
    mv(max, false),
    fading(max, false),
    maxPieceName(max),
    trans(max, -1),
    turning(max, false),
    turns(max) {
}

disasmToMoves_c::disasmToMoves_c(const separation_c * tr, unsigned int sz, const problem_c & problem)
  : disasmToMoves_c(tr, sz, problem.getNumberOfPieces()) {
  const gridType_c & gt = *problem.getPuzzle().getGridType();
  if (gt.getType() == gridType_c::GT_CYLINDER)
    cylinder = gt.cylinder();
}

disasmToMoves_c::~disasmToMoves_c() = default;

piecePositions_c::turn_t rotationTurnAt(const stateRotation_t & r, float t, const float offset[3]) {

  const rotationGeometry::pose_t pose = r.poseAt(t);

  /* in-plane frames as rotationGeometry: X -> (y, z), Y -> (z, x),
   * Z -> (x, y); cube (x, y, z) is drawn from x to x+1, so a pivot of
   * doubled coordinate h lies at h/2 + 1/2 */
  static const int uAxis[3] = { 1, 2, 0 };
  static const int vAxis[3] = { 2, 0, 1 };
  piecePositions_c::turn_t turn;
  turn.angle = (float)(pose.theta * 180 / std::numbers::pi);
  turn.axis = r.axis;
  for (int k = 0; k < 3; k++) {
    turn.pivot[k] = offset[k];
    turn.shift[k] = 0;
  }
  turn.pivot[uAxis[r.axis]] += 0.5f * r.pivotU + 0.5f;
  turn.pivot[vAxis[r.axis]] += 0.5f * r.pivotV + 0.5f;
  turn.shift[uAxis[r.axis]] = (float)pose.du;
  turn.shift[vAxis[r.axis]] = (float)pose.dv;
  return turn;
}

unsigned int disasmToMoves_c::reach(const problem_c & problem) {
  const voxel_c & result = *getResultShape(problem);
  const gridType_c & gt = *problem.getPuzzle().getGridType();
  if (gt.getType() != gridType_c::GT_CYLINDER)
    return 2 * result.getBiggestDimension();
  return 2 * std::max(result.getZ(), (unsigned int)std::ceil(2 * gt.cylinder().radii.back()));
}

void disasmToMoves_c::placeOnCylinder(const separation_c * tree, int step, std::vector<cylinderPos_t> & pos, std::vector<int> offset,
                                      bool center_active, double cx, double cy, double cz) const {
  bt_assert(tree);

  const int moves = (int)tree->getMoves();
  auto place = [&](const state_c & s, unsigned int i, double x, double y, double z, float alpha) {
    const unsigned int p = tree->getPieceName(i);
    pos[p] = { (double)(s.getX(i) + offset[p]), { x, y, z + s.getZ(i) }, alpha };
  };

  if (step < moves) {
    for (unsigned int i = 0; i < tree->getPieceNumber(); i++)
      place(*tree->getState(std::max(step, 0)), i, cx, cy, cz, 1);
    return;
  }

  // apart: the removed pieces are away from the others, parts without a subtree vanish
  const state_c & last = *tree->getState(moves), & prev = *tree->getState(moves - 1);
  double d[3] = { 0, 0, 0 };
  for (unsigned int i = 0; i < tree->getPieceNumber(); i++)
    if (last.pieceRemoved(i)) {
      const int exit = cylinderGrid_t::exitOfState(last.getY(i));
      if (exit >= 0) {
        d[0] = size * std::cos(exit * std::numbers::pi / cylinder->sectors);
        d[1] = size * std::sin(exit * std::numbers::pi / cylinder->sectors);
      } else
        d[2] = last.getZ(i) > 0 ? (double)size : -(double)size;
      break;
    }

  // a subtree's angles differ from the ones here by full turns
  auto below = [&](const separation_c * sub) {
    std::vector<int> o = offset;
    for (unsigned int i = 0; i < tree->getPieceNumber(); i++)
      for (unsigned int k = 0; k < sub->getPieceNumber(); k++)
        if (sub->getPieceName(k) == tree->getPieceName(i))
          o[tree->getPieceName(i)] += prev.getX(i) - sub->getState(0)->getX(k);
    return o;
  };

  const separation_c * removed = tree->getRemoved(), * left = tree->getLeft();
  const int steps = removed ? (int)removed->sumMoves() : 0;
  const bool hideLeft = center_active && removed && step - moves < steps;

  if (removed && center_active)
    placeOnCylinder(removed, step - moves, pos, below(removed), center_active, cx, cy, cz);
  else if (removed)
    placeOnCylinder(removed, step - moves, pos, below(removed), center_active, cx + d[0], cy + d[1], cz + d[2]);

  if (left && hideLeft)
    placeOnCylinder(left, step - moves - steps, pos, below(left), center_active, cx - d[0], cy - d[1], cz - d[2]);
  else if (left)
    placeOnCylinder(left, step - moves - steps, pos, below(left), center_active, cx, cy, cz);

  for (unsigned int i = 0; i < tree->getPieceNumber(); i++)
    if (last.pieceRemoved(i)) {
      if (!removed) place(prev, i, cx + d[0], cy + d[1], cz + d[2], 0);
    } else if (!left)
      place(prev, i, cx, cy, cz, 0);
    else if (hideLeft)
      pos[tree->getPieceName(i)].alpha = 0;
}

void disasmToMoves_c::setStepOnCylinder(int s, float frac, bool center_active) {

  // the angles the pieces have in the assembly, which is how they are drawn
  std::vector<int> start(maxPieceName, 0);
  for (unsigned int i = 0; i < tree->getPieceNumber(); i++)
    start[tree->getPieceName(i)] = -tree->getState(0)->getX(i);

  std::vector<cylinderPos_t> a(maxPieceName), b(maxPieceName);
  placeOnCylinder(tree.get(), s, a, start, center_active, 0, 0, 0);
  placeOnCylinder(tree.get(), s + 1, b, start, center_active, 0, 0, 0);

  const float axis = (float)cylinder->radii.back();    // cylindermesh.h
  for (unsigned int i = 0; i < maxPieceName; i++) {
    auto mix = [frac](double u, double v) { return (float)((1 - frac) * u + frac * v); };
    mv[i] = a[i].turned != b[i].turned || !std::equal(a[i].at, a[i].at + 3, b[i].at);
    fading[i] = a[i].alpha > b[i].alpha;
    moves[4*i+2] = mix(a[i].at[2], b[i].at[2]);
    moves[4*i+3] = mix(a[i].alpha, b[i].alpha);
    trans[i] = -1;
    turning[i] = true;
    turns[i] = { mix(a[i].turned, b[i].turned) * 360 / cylinder->sectors, 2, { axis, axis, 0 },
                 { mix(a[i].at[0], b[i].at[0]), mix(a[i].at[1], b[i].at[1]), 0 } };
  }
}

void disasmToMoves_c::setStep(float step, bool fadeOut, bool center_active) {

  int s = int(step);
  float frac = step - s;

  // a temporary array, used to save the 2nd placement for the interpolation
  std::vector<float> moves2(maxPieceName * 4, 0.0f);
  std::fill(moves.begin(), moves.end(), 0.0f);
  std::fill(fading.begin(), fading.end(), false);

  /* what we do is go twice through the tree and linearly interpolate between
   * the 2 states that we have in in the two nodes that we are currently in between
   *
   * this is done with the weight value (1-frac and frac)
   */
  if (tree && cylinder) {
    setStepOnCylinder(s, frac, center_active);
    if (!fadeOut)
      for (unsigned int i = 0; i < maxPieceName; i++)
        if (moves[4*i+3] > 0) moves[4*i+3] = 1;

  } else if (tree) {

    /* get the 2 possible positions between we have to interpolate */
    std::vector<pieceInfo_t> info(maxPieceName), info2(maxPieceName);
    doRecursive(tree.get(), s  , moves.data(), info.data(), center_active, 0, 0, 0);
    doRecursive(tree.get(), s+1, moves2.data(), info2.data(), center_active, 0, 0, 0);

    // interpolate and check, which piece moves right now
    for (unsigned int i = 0; i < maxPieceName; i++) {

      trans[i] = info[i].trans;

      /* a piece in a rotation move stays at its start state and follows the
       * recorded path on top of it; the next integer step loads its end
       * state, which is exactly where the path ends */
      turning[i] = info2[i].rotation && info[i].trans >= 0;
      if (turning[i]) {
        const float offset[3] = { (float)info2[i].cx, (float)info2[i].cy, (float)info2[i].cz };
        turns[i] = rotationTurnAt(*info2[i].rotation, frac, offset);

        mv[i] = true;
        fading[i] = false;
        continue;
      }

      mv[i] = ((moves[4*i+0] != moves2[4*i+0]) || (moves[4*i+1] != moves2[4*i+1]) || (moves[4*i+2] != moves2[4*i+2]));
      fading[i] = moves[4*i+3] > moves2[4*i+3];
      moves[4*i+0] = (1-frac)*moves[4*i+0] + frac*moves2[4*i+0];
      moves[4*i+1] = (1-frac)*moves[4*i+1] + frac*moves2[4*i+1];
      moves[4*i+2] = (1-frac)*moves[4*i+2] + frac*moves2[4*i+2];
      moves[4*i+3] = (1-frac)*moves[4*i+3] + frac*moves2[4*i+3];
    }

    if (!fadeOut)
      for (unsigned int i = 0; i < maxPieceName; i++)
        if (moves[4*i+3] > 0) moves[4*i+3] = 1;

  }
}

float disasmToMoves_c::getX(unsigned int piece) {
  bt_assert(piece < maxPieceName);
  return moves[4*piece+0];
}
float disasmToMoves_c::getY(unsigned int piece) {
  bt_assert(piece < maxPieceName);
  return moves[4*piece+1];
}
float disasmToMoves_c::getZ(unsigned int piece) {
  bt_assert(piece < maxPieceName);
  return moves[4*piece+2];
}
float disasmToMoves_c::getA(unsigned int piece) {
  bt_assert(piece < maxPieceName);
  return moves[4*piece+3];
}
bool disasmToMoves_c::moving(unsigned int piece) {
  bt_assert(piece < maxPieceName);
  return mv[piece];
}
bool disasmToMoves_c::fadingOut(unsigned int piece) {
  bt_assert(piece < maxPieceName);
  return fading[piece];
}
int disasmToMoves_c::getTrans(unsigned int piece) {
  bt_assert(piece < maxPieceName);
  return trans[piece];
}
bool disasmToMoves_c::getTurn(unsigned int piece, turn_t * turn) {
  bt_assert(piece < maxPieceName);
  if (!turning[piece])
    return false;
  *turn = turns[piece];
  return true;
}

static int mabs(int a) {
  if (a > 0)
    return a;
  else
    return -a;
}

static int mmax(int a, int b) {
  if (a>b)
    return a;
  else
    return b;
}

/* this is the core function that walks through the tree, let's see if I can
 * describe what's going on in here
 *
 * let's start with the parameters:
 *    tree is the current subtree to walk through
 *    step is the step to show inside this tree, if step is negative or bigger than
 *                the steps required for this tree we are somewhere outside the tree
 *    weight is used for the linear interpolation it is a value between 0 and 1 including
 *                values are multiplied by this value and then the 2 end points are added
 *    cx, cy, cz are the centre to display the current tree
 */
int disasmToMoves_c::doRecursive(const separation_c * tree, int step, float * array, pieceInfo_t * info,
                                 bool center_active, int cx, int cy, int cz) {

  bt_assert(tree);

  /* first check, if we are inside this tree node, this is the case when
   * the number of steps is between 0 and the number of steps in this node
   *
   * we do need to include "=" here because the last move will be the separation and
   * we don't want to display that move as said in the state but rather a bit
   * more adequate for the screen
   *
   * in the state the removed part would be removed by 10000 units
   */
  if ((step >= 0) && ((unsigned int)step >= tree->getMoves())) {

    /* so, this is the path for after the current node, the first thing
     * is to find out in which directions the pieces that are removed
     * are removed, then define the new centre for the removed
     * part and call the subtrees
     *
     * we can be sure that we have disassembled the current subpuzzle,
     * so we need to display both subparts separated. It is possible that
     * one or both subparts are only one piece. In this case the tree
     * doesn't contain the subtrees
     *
     * take the last state, in this state the removed pieces have a
     * distance grater 1000
     */
    const state_c * s = tree->getState(tree->getMoves());

    /* find one of the removed pieces and one of the left pieces */
    unsigned int pc, pc2;

    for (pc = 0; pc < tree->getPieceNumber(); pc++)
      if (s->pieceRemoved(pc))
        break;

    for (pc2 = 0; pc2 < tree->getPieceNumber(); pc2++)
      if (!s->pieceRemoved(pc2))
        break;

    /* find out the direction the piece is removed */
    int dx, dy, dz;

    dx = dy = dz = 0;

    if (s->getX(pc) >  10000) dx = size;
    if (s->getX(pc) < -10000) dx = - size;
    if (s->getY(pc) >  10000) dy = size;
    if (s->getY(pc) < -10000) dy = - size;
    if (s->getZ(pc) >  10000) dz = size;
    if (s->getZ(pc) < -10000) dz = - size;

    int steps, steps2;

    /* place the removed pieces with the new centre */
    if (tree->getRemoved()) {

      /* if we use the center_active option we need to keep the removed part stationary
       * and place the pieces where they belong,
       *
       * otherwise we place the removed part somewhere out of the way
       */
      if (center_active)
        steps = doRecursive(tree->getRemoved(), step - (int)tree->getMoves(), array, info, center_active,
            tree->getState(tree->getMoves()-1)->getX(pc) + cx - tree->getRemoved()->getState(0)->getX(0),
            tree->getState(tree->getMoves()-1)->getY(pc) + cy - tree->getRemoved()->getState(0)->getY(0),
            tree->getState(tree->getMoves()-1)->getZ(pc) + cz - tree->getRemoved()->getState(0)->getZ(0));
      else
        steps = doRecursive(tree->getRemoved(), step - (int)tree->getMoves(), array, info, center_active, cx+dx, cy+dy, cz+dz);

    } else {

      const state_c * s2 = tree->getState(tree->getMoves()-1);

      /* if there is no removed tree, the pieces need to vanish */
      if (array)
        for (unsigned int p = 0; p < tree->getPieceNumber(); p++)
          if (s->pieceRemoved(p)) {
            array[4*tree->getPieceName(p)+0] += dx+cx+((mabs(s->getX(p))<10000)?(s->getX(p)):(s2->getX(p)));
            array[4*tree->getPieceName(p)+1] += dy+cy+((mabs(s->getY(p))<10000)?(s->getY(p)):(s2->getY(p)));
            array[4*tree->getPieceName(p)+2] += dz+cz+((mabs(s->getZ(p))<10000)?(s->getZ(p)):(s2->getZ(p)));
            array[4*tree->getPieceName(p)+3] += 0;
            if (info && s2->hasTrans())
              info[tree->getPieceName(p)] = { (int)s2->getTrans(p), nullptr, dx+cx, dy+cy, dz+cz };
          }

      steps = 0;
    }

    /* place the left over pieces in the old centre */
    if (tree->getLeft()) {

      /* if we use center_active switch, we first display the removed part and need to move the left
       * over part out of the way, this is done via the d. values in the negative direction of the
       * removal of the pieces
       *
       * if we don't use the center_active option, the left over part stays in the middle
       */
      if (center_active && (step - (int)tree->getMoves() < steps) && (tree->getRemoved()))
        steps2 = doRecursive(tree->getLeft(), step - (int)tree->getMoves() - steps, array, info, center_active, cx-dx, cy-dy, cz-dz);
      else
        steps2 = doRecursive(tree->getLeft(), step - (int)tree->getMoves() - steps, array, info, center_active, cx, cy, cz);

      /* if the steps tell us that we are currently animating the removed part
       * and there actually _is_ a removed animation, we hide all
       * pieces that are not removed
       */
      if (array && center_active && (step - (int)tree->getMoves() < steps) && (tree->getRemoved())) {
        for (unsigned int p = 0; p < tree->getPieceNumber(); p++)
          if (!s->pieceRemoved(p)) {
            array[4*tree->getPieceName(p)+3] = 0;
          }
      }

    } else {

      if (array)
        for (unsigned int p = 0; p < tree->getPieceNumber(); p++)
          if (!s->pieceRemoved(p)) {
            array[4*tree->getPieceName(p)+0] += cx+s->getX(p);
            array[4*tree->getPieceName(p)+1] += cy+s->getY(p);
            array[4*tree->getPieceName(p)+2] += cz+s->getZ(p);
            array[4*tree->getPieceName(p)+3] += 0;
            if (info && s->hasTrans())
              info[tree->getPieceName(p)] = { (int)s->getTrans(p), nullptr, cx, cy, cz };
          }

      steps2 = 0;
    }

    return tree->getMoves() + steps + steps2;
  }

  /* all right the number of steps shows us that we have the task to disassemble
   * this node, so get the state and place the pieces at the right position
   *
   * we also have to place the pieces at their initial position, when we are
   * before the current node
   */
  const state_c * s = tree->getState(mmax(step, 0));

  if (array)
    for (unsigned int i = 0; i < tree->getPieceNumber(); i++) {
      array[4*tree->getPieceName(i)+0] += cx+s->getX(i);
      array[4*tree->getPieceName(i)+1] += cy+s->getY(i);
      array[4*tree->getPieceName(i)+2] += cz+s->getZ(i);
      array[4*tree->getPieceName(i)+3] += 1;
      if (info && s->hasTrans())
        info[tree->getPieceName(i)] = { (int)s->getTrans(i),
                                        (step > 0 && s->getRotation() && s->getRotation()->turns(i)) ? s->getRotation() : nullptr,
                                        cx, cy, cz };
    }

  int steps  = tree->getRemoved() ? doRecursive(tree->getRemoved(), step - tree->getMoves()        , 0, 0, center_active, 0, 0, 0) : 0;
  int steps2 = tree->getLeft()    ? doRecursive(tree->getLeft()   , step - tree->getMoves() - steps, 0, 0, center_active, 0, 0, 0) : 0;

  return tree->getMoves() + steps + steps2;
}







fixedPositions_c::fixedPositions_c(const disassemblerNode_c * nd, const std::vector<unsigned int> & pc, unsigned int pcs, const gridType_c & grid)
  : pieces(pcs), x(pcs, 0), y(pcs, 0), z(pcs, 0), trans(pcs, -1), visible(pcs, false) {

  for (unsigned int p = 0; p < pc.size(); p++) {

    unsigned int pi = pc[p];

    bt_assert(pi < pieces);

    x[pi] = (int)nd->getX(p);
    y[pi] = (int)nd->getY(p);
    z[pi] = (int)nd->getZ(p);
    if (grid.getType() == gridType_c::GT_CYLINDER) {
      /* the node's turn, then x sectors about the axis: for a turn with
       * a flip that is no sum (the browser's first node comes straight
       * from an assembly, whose turns may have one) */
      trans[pi] = (int)grid.cylinder().product(nd->getTrans(p), (trans_t)grid.cylinder().wrap(x[pi]));
      x[pi] = 0;
    }

    visible[pi] = true;
  }
}

fixedPositions_c::fixedPositions_c(const fixedPositions_c * nd)
  : pieces(nd->pieces), x(nd->x), y(nd->y), z(nd->z), trans(nd->trans), visible(nd->visible) {
}

fixedPositions_c::~fixedPositions_c(void) = default;

float fixedPositions_c::getX(unsigned int piece) { bt_assert(piece < pieces); return x[piece]; }
float fixedPositions_c::getY(unsigned int piece) { bt_assert(piece < pieces); return y[piece]; }
float fixedPositions_c::getZ(unsigned int piece) { bt_assert(piece < pieces); return z[piece]; }
float fixedPositions_c::getA(unsigned int piece) { return visible[piece] ? 1 : 0; }
bool fixedPositions_c::fadingOut(unsigned int /*piece*/) { return false; }
int fixedPositions_c::getTrans(unsigned int piece) { bt_assert(piece < pieces); return trans[piece]; }
bool fixedPositions_c::moving(unsigned int /*piece*/) { return false; }

