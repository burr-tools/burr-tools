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
#include "print.h"

#include "voxel.h"
#include "gridtype.h"
#include "puzzle.h"
#include "problem.h"
#include "disassembly.h"
#include "assembly.h"
#include "assert.h"

#include <vector>
#include <memory>

void print(const voxel_c * v, char base) {
  for (unsigned int z = 0; z < v->getZ(); z++) {
    printf(" +");
    for (unsigned int x = 0; x < v->getX(); x++)
      printf("-");
    printf("+");
  }
  printf(" bx %u-%u by %u-%u bz %u-%u h: %i %i %i \n", v->boundX1(), v->boundX2(), v->boundY1(), v->boundY2(), v->boundZ1(), v->boundZ2(), v->getHx(), v->getHy(), v->getHz());

  for (unsigned int y = 0; y < v->getY(); y++) {
    for (unsigned int z = 0; z < v->getZ(); z++) {
      printf(" !");
      for (unsigned int x = 0; x < v->getX(); x++)
        if (v->get(x, y, z) != 0)
          printf("%c", base + v->get(x, y, z)-1);
        else
          printf(" ");
      printf("!");
    }
    printf("\n");
  }

  { for (unsigned int z = 0; z < v->getZ(); z++) {
      printf(" +");
      for (unsigned int x = 0; x < v->getX(); x++)
        printf("-");
      printf("+");
    }
  }
  printf("\n");
}

void print(const puzzle_c * p) {

  for (unsigned int s = 0; s < p->getNumberOfShapes(); s++) {
    printf("shape %u:\n", s);
    print(p->getShape(s));
  }

  printf("=======================================================\n");

  for (unsigned int pr = 0; pr < p->getNumberOfProblems(); pr++) {

    const problem_c * prob = p->getProblem(pr);

    printf("problem %u (%s):\n", pr, prob->getName().c_str());
    if (!prob->resultValid())
      printf(" result shape: not defined\n");
    else
      printf(" result shape: %u\n", prob->getResultId());

    for (unsigned int sh = 0; sh < prob->getNumberOfParts(); sh++)
      if (prob->getPartMinimum(sh) != prob->getPartMaximum(sh))
        printf(" piece shape: %u-%u times shape number %u\n", prob->getPartMinimum(sh), prob->getPartMaximum(sh), prob->getShapeIdOfPart(sh));
      else if (prob->getPartMinimum(sh) != 1)
        printf(" piece shape: %u times shape number %u\n", prob->getPartMinimum(sh), prob->getShapeIdOfPart(sh));
      else
        printf(" piece shape: %u\n", prob->getShapeIdOfPart(sh));

    printf("-------------------------------------------------------\n");
  }
}

/* one line describing the rotation move that leads into state i */
static void printRotation(const separation_c * s, unsigned int i, const std::vector<unsigned int> & pieceNum) {

  const stateRotation_t * r = s->getState(i)->getRotation();
  static const char axes[] = "XYZ";
  /* a loaded turn is always a polyline (state_c::save writes every path
   * as one), a solve names the family path it took */
  static const char * kinds[] = { "pure turn", "wiggle", "slide", "path", "ramp" };

  printf(" turn");
  for (unsigned int pc : r->pieces)
    printf(" %c", 'a' + pieceNum[pc]);
  printf(" by %c90 degrees about %c through in-plane pivot (%g, %g), %s",
         r->turnSense() == 0 ? '+' : '-', axes[r->axis], 0.5 * r->pivotU, 0.5 * r->pivotV, kinds[r->path.kind]);
  if (r->path.kind == rotationGeometry::PATH_PLANNED)
    printf(" of %zu poses", r->path.waypoints.size());
  if (r->path.kind == rotationGeometry::PATH_RAMP)
    printf(" held %d-%d degrees", r->path.holdFrom, r->path.holdTo);
  if (r->path.kind != rotationGeometry::PATH_PURE && r->path.kind != rotationGeometry::PATH_PLANNED)
    printf(" towards %g degrees by %g", 360.0 * r->path.dir / rotationGeometry::DIRECTIONS, r->path.amount);
  if (r->inverse)
    printf(", made by the other pieces");
  printf("\n");
}

static void print_rec(const separation_c * s, const std::vector<std::unique_ptr<voxel_c>> & pieces,
                      const std::vector<std::unique_ptr<voxel_c>> & basePieces, const gridType_c * gt,
                      int sx, int sy, int sz, const std::vector<unsigned int> & pieceNum) {

  for (unsigned int i = 0; i <= s->getMoves(); i++) {

    const state_c * st = s->getState(i);

    if (st->getRotation())
      printRotation(s, i, pieceNum);

    /* with rotation moves every state carries the piece orientations */
    std::vector<std::unique_ptr<voxel_c>> turned;
    if (st->hasTrans())
      for (unsigned int pc = 0; pc < s->getPieceNumber(); pc++) {
        turned.push_back(std::unique_ptr<voxel_c>(gt->getVoxel(basePieces[pieceNum[pc]].get())));
        bt_assert2(turned.back()->transform(st->getTrans(pc)));
      }
    /* shapes by the separation's own piece index; `pieces` is indexed by
     * the puzzle's piece number, which differs inside sub-separations */
    std::vector<const voxel_c *> shapes(s->getPieceNumber());
    for (unsigned int pc = 0; pc < s->getPieceNumber(); pc++)
      shapes[pc] = st->hasTrans() ? turned[pc].get() : pieces[pieceNum[pc]].get();

    for (int z = -sz/2; z < sz+sz/2; z++) {
      printf(" +");
      for (int x = -sx/2; x < sx+sx/2; x++)
        printf("-");
      printf("+");
    }
    printf("\n");

    for (int y = -sy/2; y < sy+sy/2; y++) {
      for (int z = -sz/2; z < sz+sz/2; z++) {
        printf(" !");
        for (int x = -sx/2; x < sx+sx/2; x++) {
          char c = ' ';

          for (unsigned int pc = 0; pc < s->getPieceNumber(); pc++)
            if (shapes[pc]->isFilled2(x - (st->getX(pc) - shapes[pc]->getHx()),
                                      y - (st->getY(pc) - shapes[pc]->getHy()),
                                      z - (st->getZ(pc) - shapes[pc]->getHz()))) {
              c = 'a' + pieceNum[pc];
              break;
            }

          printf("%c", c);
        }
        printf("!");
      }
      printf("\n");
    }

    { for (int z = -sz/2; z < sz+sz/2; z++) {
        printf(" +");
        for (int x = -sx/2; x < sx+sx/2; x++)
          printf("-");
        printf("+");
      }
    }
    printf("\n");
  }

  printf(" puzzle separates into  2 parts\n");

  if (s->getRemoved()) {

    std::vector<unsigned int> pieceNum2;

    for (unsigned int i = 0; i < s->getPieceNumber(); i++)
      if (s->getState(s->getMoves())->pieceRemoved(i))
        pieceNum2.push_back(pieceNum[i]);

    print_rec(s->getRemoved(), pieces, basePieces, gt, sx, sy, sz, pieceNum2);
  }
  if (s->getLeft()) {

    std::vector<unsigned int> pieceNum2;

    for (unsigned int i = 0; i < s->getPieceNumber(); i++)
      if (!(s->getState(s->getMoves())->pieceRemoved(i)))
        pieceNum2.push_back(pieceNum[i]);

    print_rec(s->getLeft(), pieces, basePieces, gt, sx, sy, sz, pieceNum2);
  }
}

void print(const separation_c * s, const assembly_c * a, const problem_c * p) {

  bt_assert(p->resultValid());

  const voxel_c * res = getResultShape(*p);

  /* the placed pieces only: the separation has no others, and print() of the
   * assembly gives them the same letters */
  std::vector<std::unique_ptr<voxel_c>> pieces;
  std::vector<std::unique_ptr<voxel_c>> basePieces;
  std::vector<unsigned int> pieceNum;
  const gridType_c * gt = p->getPuzzle().getGridType();

  unsigned int pc = 0;

  for (unsigned int i = 0; i < p->getNumberOfParts(); i++)
    for (unsigned int j = 0; j < p->getPartMaximum(i); j++, pc++) {

      if (!a->isPlaced(pc)) continue;

      pieceNum.push_back(pieces.size());
      pieces.push_back(std::unique_ptr<voxel_c>(gt->getVoxel(p->getPartShape(i))));
      bt_assert2(pieces.back()->transform(a->getTransformation(pc)));
      basePieces.push_back(std::unique_ptr<voxel_c>(gt->getVoxel(p->getPartShape(i))));
    }

  bt_assert(pieces.size() == s->getPieceNumber());

  print_rec(s, pieces, basePieces, gt, res->getX(), res->getY(), res->getZ(), pieceNum);
}

void print(const assembly_c * a, const problem_c * p) {

  bt_assert(p->resultValid());

  const voxel_c * res = getResultShape(*p);

  std::vector<std::unique_ptr<voxel_c>> pieces(a->placementCount());

  unsigned int pc = 0;

  for (unsigned int i = 0; i < p->getNumberOfParts(); i++)
    for (unsigned int j = 0; j < p->getPartMaximum(i); j++) {

      if (a->isPlaced(pc)) {
        pieces[pc] = std::unique_ptr<voxel_c>(p->getPuzzle().getGridType()->getVoxel(p->getPartShape(i)));
        bt_assert2(pieces[pc]->transform(a->getTransformation(pc)));
      }

      pc++;
    }

  for (unsigned int z = 0; z < res->getZ(); z++) {
    printf(" +");
    for (unsigned int x = 0; x < res->getX(); x++)
      printf("-");
    printf("+");
  }
  printf("\n");

  for (unsigned int y = 0; y < res->getY(); y++) {
    for (unsigned int z = 0; z < res->getZ(); z++) {
      printf(" !");
      for (unsigned int x = 0; x < res->getX(); x++) {
        char c = ' ';

        unsigned int pc = 0;

        for (unsigned int p = 0; p < a->placementCount(); p++)

          if (a->isPlaced(p)) {

            if (pieces[p]->isFilled2(x - (a->getX(p) - pieces[p]->getHx()),
                                     y - (a->getY(p) - pieces[p]->getHy()),
                                     z - (a->getZ(p) - pieces[p]->getHz()))) {
              c = 'a' + pc;
              break;
            }

            pc++;
          }

        printf("%c", c);
      }
      printf("!");
    }
    printf("\n");
  }

  { for (unsigned int z = 0; z < res->getZ(); z++) {
      printf(" +");
      for (unsigned int x = 0; x < res->getX(); x++)
        printf("-");
      printf("+");
    }
  }
  printf("\n");
}
