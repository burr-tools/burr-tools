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
#include "assembly.h"

#include "solver/solverspec.h"
#include "bt_assert.h"
#include "voxel.h"

#include "../tools/xml.h"

#include <pugixml.hpp>

#include <climits>

void mirrorInfo_c::addPieces(unsigned int p1, unsigned int p2, trans_t trans) {
  entry e;
  e.pc1 = p1;
  e.pc2 = p2;
  e.trans = trans;
  entries.push_back(e);
  if (p1 >= byPiece.size())
    byPiece.resize(static_cast<size_t>(p1) + 1);
  if (!byPiece[p1].valid) {
    byPiece[p1].pc2 = p2;
    byPiece[p1].trans = trans;
    byPiece[p1].valid = true;
  }
}


assembly_c::assembly_c(const pugi::xml_node & node, unsigned int pieces, const gridType_c * g) : sym(g->getSymmetries()), gt(g)
{
  xmlRequireNode(node, "assembly");

  const char * str = xmlRequireText(node, "assembly requires text content");

  int x, y, z, trans, state, sign;

  x = y = z = trans = state = 0;
  sign = 1;

  placements.reserve(pieces);

  for (const char * p = str; *p; ++p)
  {
    char c = *p;

    if (c == ' ') {
      if (state == 3) {

        if ((trans != UNPLACED_TRANS) && ((trans < 0) || ((unsigned int)trans >= sym->getNumTransformations())))
          xmlError(node, "transformations need to be between 0 and NUM_TRANSFORMATIONS");

        placements.push_back(placement_c(trans, x, y, z));
        x = y = z = trans = state = 0;
      } else {
        sign = 1;
        state++;
      }

    } else if (c == 'x' && state == 0) {

      x = y = z = 0;
      trans = UNPLACED_TRANS;
      state = 3;

    } else {

      if ((c != '-') && ((c < '0') || (c > '9')))
        xmlError(node, "non number character found where number is expected");

      switch(state) {
      case 0:
        if (c == '-') {
          if (x) xmlError(node, "assembly placements minus in number");
          sign = -1;
        } else {
          x *= 10;
          x += sign*(c - '0');
        }
        break;
      case 1:
        if (c == '-') {
          if (y) xmlError(node, "assembly placements minus in number");
          sign = -1;
        } else {
          y *= 10;
          y += sign*(c - '0');
        }
        break;
      case 2:
        if (c == '-') {
          if (z) xmlError(node, "assembly placements minus in number");
          sign = -1;
        } else {
          z *= 10;
          z += sign*(c - '0');
        }
        break;
      case 3:
        if (c == '-') {
          if (trans) xmlError(node, "assembly placements minus in number");
          sign = -1;
        } else {
          trans *= 10;
          trans += sign*(c - '0');
        }
        break;
      }
    }
  }

  if (state != 3)
    xmlError(node, "not the right number of numbers in assembly");

  if ((trans != UNPLACED_TRANS) && ((trans < 0) || ((unsigned int)trans >= sym->getNumTransformations())))
    xmlError(node, "transformations need to be between 0 and NUM_TRANSFORMATIONS");

  placements.push_back(placement_c(trans, x, y, z));

  if (placements.size() != pieces)
    xmlError(node, "not the right number of placements in assembly");
}

assembly_c::assembly_c(const assembly_c * orig) : placements(orig->placements), sym(orig->sym), gt(orig->gt) {
}


void assembly_c::save(xmlWriter_c & xml) const
{
  xml.newTag("assembly");

  std::ostream & str = xml.addContent();

  for (unsigned int i = 0; i < placements.size(); i++)
  {
    if (placements[i].getTransformation() != UNPLACED_TRANS)
    {
      str << placements[i].getX() << " "
          << placements[i].getY() << " "
          << placements[i].getZ() << " "
          << (int)placements[i].getTransformation();
    }
    else
    {
      str << "x";
    }

    if (i < placements.size() - 1)
      str << " ";
  }

  xml.endTag("assembly");
}

void assembly_c::sort(const solverSpec_t & puz) {

  int p = 0;

  for (unsigned int i = 0; i < puz.getNumberOfParts(); i++) {

    unsigned int cnt = puz.getPartMaximum(i);

    /* find out how many pieces are actually placed:
     */
    unsigned int cnt2 = 0;
    while (cnt2 < cnt && isPlaced(p+cnt2)) cnt2++;

    /* now we need to sort pieces to that they are sorted by placement */
    if (cnt2 > 1) {

      /* as we normally only have a few identical pieces that need sorting we use bubble sort
       * with one addition, because many times only a few pieces will actually be placed
       * we check, if something was done and bail out, if not
       */
      for (unsigned int a = 0; a < cnt2 - 1; a++) {
        bool swapped = false;

        for (unsigned int b = cnt2-1; b > a; b--)
          if (placements[p+b] < placements[p+b-1]) {

            placement_c tmp(placements[p+b]);
            placements[p+b] = placements[p+b-1];
            placements[p+b-1] = tmp;

            swapped = true;
          }

        if (!swapped)
          break;
      }
    }

    p += cnt;
  }
}

bool assembly_c::transform(trans_t trans, const solverSpec_t & puz, const mirrorInfo_c * mir) {

  if (trans == 0) return true;

  const unsigned int nTrans = sym->getNumTransformations();
  const voxel_c * res = getResultShape(puz);
  const unsigned int numParts = puz.getNumberOfParts();

  // if we want to mirror, we need mirroring information for the involved shapes
  bt_assert((trans < nTrans) || mir);

  int rx, ry, rz;
  if (!res->getHotspot(trans, &rx, &ry, &rz)) return false;

  /* the hole idea behind this is:
   *
   * the position of a piece is given as a vector from the origin, now when
   * transforming we can rotate that vector easily but we don't know from where
   * to start it. To find that out we have the hotspot. This hotspot of the
   * result shape is the new point zero from where we start with our rotated
   * vector leading to the final position of the piece
   *
   * this is not all, of course, what we really want to have here is a transformation
   * that is placed in the very same position so that when the result matches itself
   * in this new orientation the rotated assembly is exactly at the same place.
   * This doesn't work when the result changes place when is corresponding voxel
   * space is rotated, so we need to find out how much it changed place via this
   * rotation. That is done with the bounding box.
   *
   * the 2nd problem is that the 0 vector for piece positions may not be zero
   * after being transformed. This is fixed below
   */

  {
    /* in some grid spaces the 0 coordinate doesn't stay in place when transformed
     * because a state needs to change which can only be achieved by changing place
     * (e.g Triangles, when rotating by 60° the orientation of the triangle changes)
     * to accommodate this shift we check, where the hotspot moves to, when transformed
     * and accommodate for this change
     */

    int hx = res->getHx();
    int hy = res->getHy();
    int hz = res->getHz();

    res->transformPoint(&hx, &hy, &hz, trans);

    rx -= hx;
    ry -= hy;
    rz -= hz;
  }

  {
    /* when the result shape is not minimised, or in space grids that are not
     * cubes is happens that the rotation of the result shape makes it jump
     * around which makes comparisons of rotated assemblies impossible,
     * this code makes the rotation stay in place. This is possible because
     * this normally only gets called when when the result shape looks
     * identical with the new orientation
     */

    int cx, cy, cz, dx, dy, dz;

    if (!res->getBoundingBox(trans, &cx, &cy, &cz)) return false;
    if (!res->getBoundingBox(0, &dx, &dy, &dz)) return false;

    /* for a symmetry of the result this shift is one the grid allows. The
     * complete check in smallerRotationExists() also asks for other
     * transformations, and there it need not be: then take the next larger
     * one that is, or the pieces end up between the cells. Every grid repeats
     * after at most 6 steps along each axis.
     */
    int sx = dx - cx, sy = dy - cy, sz = dz - cz;

    // on a cylinder sectors are turned, not shifted, and placements stay on the axis
    const bool onAxis = gt->getType() == gridType_c::GT_CYLINDER;
    if (onAxis) sx = sy = 0;

    if (!res->onGrid(sx, sy, sz)) {
      int best = INT_MAX, bx = 0, by = 0, bz = 0;
      for (int x = 0; x < 6; x++)
        for (int y = 0; y < 6; y++)
          for (int z = 0; z < 6; z++)
            if (x + y + z < best && res->onGrid(sx + x, sy + y, sz + z)) {
              best = x + y + z;
              bx = x; by = y; bz = z;
            }
      bt_assert(best != INT_MAX);
      sx += bx; sy += by; sz += bz;
    }

    rx += sx;
    ry += sy;
    rz += sz;
    if (onAxis) rx = ry = 0;
  }

  unsigned int p = 0;
  bool anyMirrored = false;
  bool hasMulti = false;

  for (unsigned int i = 0; i < numParts; i++) {
    const unsigned int pmax = puz.getPartMaximum(i);
    if (pmax > 1)
      hasMulti = true;
    const voxel_c * partShape = nullptr;
    for (unsigned int j = 0; j < pmax; j++) {

      // if a piece has the transformation UNPLACED_TRANS it is NOT placed so we don't need to do anything
      // we even do leave the shape loop as no more pieces of that shape will be placed..
      if (!isPlaced(p)) {
        p += pmax - j;
        break;
      }

      res->transformPoint(&placements[p].xpos, &placements[p].ypos, &placements[p].zpos, trans);

      placements[p].xpos += rx;
      placements[p].ypos += ry;
      placements[p].zpos += rz;

      /* add the piece transformations and also find the smallest possible
       * transformation that results in the same piece
       */
      placements[p].transformation = sym->transAdd(placements[p].transformation, trans);
      if (placements[p].transformation == TND) return false;

      if (!partShape)
        partShape = puz.getPartShape(i);
      trans_t tr = partShape->normalizeTransformation(placements[p].transformation);

      if (tr != placements[p].transformation) {

        /* Right, the normalised orientation of the piece is different from the calculated one
         * we now need to change the placement of the piece so, that it is at the right position with
         * the normalised position
         * this is the easiest solution but by far the slowest
         */
        int ax, ay, az, bx, by, bz, cx, cy, cz, dx, dy, dz;
        partShape->getHotspot(placements[p].transformation, &ax, &ay, &az);
        partShape->getHotspot(tr, &bx, &by, &bz);

        partShape->getBoundingBox(placements[p].transformation, &cx, &cy, &cz);
        partShape->getBoundingBox(tr, &dx, &dy, &dz);

        placements[p].xpos += bx-ax + cx-dx;
        placements[p].ypos += by-ay + cy-dy;
        placements[p].zpos += bz-az + cz-dz;

        placements[p].transformation = tr;
      }

      if (placements[p].transformation >= nTrans)
        anyMirrored = true;

      p++;
    }
  }

  // finally we need to check, if we can exchange mirrored pieces, so that
  // they no longer require mirrored orientation

  if (mir && anyMirrored) {

    unsigned int stackSlotToPart[256];
    std::vector<unsigned int> heapSlotToPart;
    unsigned int * slotToPart = stackSlotToPart;
    if (placements.size() > 256) {
      heapSlotToPart.resize(placements.size());
      slotToPart = heapSlotToPart.data();
    }
    {
      unsigned int sp = 0;
      for (unsigned int i = 0; i < numParts; i++) {
        const unsigned int pmax = puz.getPartMaximum(i);
        for (unsigned int j = 0; j < pmax; j++)
          slotToPart[sp++] = i;
      }
    }

    p = 0;

    for (unsigned int i = 0; i < numParts; i++) {
      const unsigned int pmax = puz.getPartMaximum(i);
      for (unsigned int j = 0; j < pmax; j++) {

        // if a piece has the transformation UNPLACED_TRANS it is NOT placed so we don't need to do anything
        // we even do leave the shape loop as no more pieces of that shape will be placed..
        if (!isPlaced(p)) {
          p += pmax - j;
          break;
        }

        // only check, if the current piece is mirrored
        if (placements[p].transformation >= nTrans) {

          unsigned int p2 = 0;
          trans_t t;

          /* when no mirror piece exists we can stop, this might happen for
           * when piece ranges are used because then we don't know what pieces
           * are used in the final solution and have to add all known information
           * and then check, if things work out
           */
          if (!mir->getPieceInfo(p, &p2, &t))
            break;

          unsigned int p3;
          trans_t t_inv;

          if (! mir->getPieceInfo(p2, &p3, &t_inv)) {
	      throw assert_exception("piece info could not be found", __FILE__, __LINE__, __PRETTY_FUNCTION__);
	    };

          bt_assert(p3 == p);

          const unsigned int i2 = slotToPart[p2];

          /* when applying the 2 found transformations to the 2 pieces we must return to the
           * original piece. I used to assume the t and t_inv are really inverse transformations
           * but that is not necessarily so because the piece might have symmetries and we might
           * arrive at an orientation that is not 0 but a one of the orientations within the
           * symmetry of the piece. Thats why the normalise operation
           */
          if (sym->transAdd(t, t_inv) == TND || sym->transAdd(t_inv, t) == TND) return false;

          bt_assert(puz.getPartShape(i)->normalizeTransformation(sym->transAdd(t, t_inv)) == 0);
          bt_assert(puz.getPartShape(i2)->normalizeTransformation(sym->transAdd(t_inv, t)) == 0);

          /* OK, we found replacement information for piece p,
           * we are supposed to replace it with piece p2
           *
           * so we put the current piece at position p2 and the piece
           * at position p, we need to find out the target orientations
           * of the 2 pieces and we need to transform the new positions
           * with the hotspots
           */

          // when the 2nd piece is not available inside the assembly, we can
          // not swap
          if (isPlaced(p2)) {

            int p1x = placements[p].xpos;
            int p1y = placements[p].ypos;
            int p1z = placements[p].zpos;
            trans_t p1t = placements[p].transformation;

            int p2x = placements[p2].xpos;
            int p2y = placements[p2].ypos;
            int p2z = placements[p2].zpos;
            trans_t p2t = placements[p2].transformation;

            /* the 2nd piece must also be mirrored */
            bt_assert(p2t >= sym->getNumTransformations());

            int hx, hy, hz;

            /* this step calculates the position of the origin of the bounding
             * boxes of the 2 involved pieced. This coordinate is identical
             * for the mirrored piece and for the replaced pieces, as both pieces
             * have the same shape at the orientation
             */

            puz.getPartShape(i)->getHotspot(p1t, &hx, &hy, &hz);
            p1x -= hx;
            p1y -= hy;
            p1z -= hz;
            puz.getPartShape(i)->getBoundingBox(p1t, &hx, &hy, &hz);
            p1x += hx;
            p1y += hy;
            p1z += hz;

            puz.getPartShape(i2)->getHotspot(p2t, &hx, &hy, &hz);
            p2x -= hx;
            p2y -= hy;
            p2z -= hz;
            puz.getPartShape(i2)->getBoundingBox(p2t, &hx, &hy, &hz);
            p2x += hx;
            p2y += hy;
            p2z += hz;

            /* calculate the new orientation of both pieces */

            /* the idea is:
             * A is the first shape B the second. A_0 means A in the orientation entered by the user, same for B_0
             * transformation t transforms A_0 -> B_0 (denoted by A_0 -t-> B_0), also B_0 -t_inv->A_0
             * what we search is is an x so that B_x is identical to A_pt1, this is calculated by
             * taking first t_inv and then p1t B_0 -t_inv-> A_0 -p1t-> A_p1t
             * same for the other way around
             */
            if (sym->transAdd(t_inv, p1t) == TND || sym->transAdd(t, p2t) == TND) return false;
            p1t = puz.getPartShape(i2)->normalizeTransformation(sym->transAdd(t_inv, p1t));
            p2t = puz.getPartShape(i)->normalizeTransformation(sym->transAdd(t, p2t));

            /* now go back from the origin of the bounding box to the hotspot anchor point */

            puz.getPartShape(i2)->getHotspot(p1t, &hx, &hy, &hz);
            p1x += hx;
            p1y += hy;
            p1z += hz;
            puz.getPartShape(i2)->getBoundingBox(p1t, &hx, &hy, &hz);
            p1x -= hx;
            p1y -= hy;
            p1z -= hz;

            puz.getPartShape(i)->getHotspot(p2t, &hx, &hy, &hz);
            p2x += hx;
            p2y += hy;
            p2z += hz;
            puz.getPartShape(i)->getBoundingBox(p2t, &hx, &hy, &hz);
            p2x -= hx;
            p2y -= hy;
            p2z -= hz;

            placements[p].xpos = p2x;
            placements[p].ypos = p2y;
            placements[p].zpos = p2z;
            placements[p].transformation = p2t;

            placements[p2].xpos = p1x;
            placements[p2].ypos = p1y;
            placements[p2].zpos = p1z;
            placements[p2].transformation = p1t;

          } else {

            // the 2nd piece is not placed, so after the swapping piece 1 will not be placed
            // this makes things a bit easier


            int p1x = placements[p].xpos;
            int p1y = placements[p].ypos;
            int p1z = placements[p].zpos;
            trans_t p1t = placements[p].transformation;

            int hx, hy, hz;

            /* this step calculates the position of the origin of the bounding
             * boxes of the 2 involved pieced. This coordinate is identical
             * for the mirrored piece and for the replaced pieces, as both pieces
             * have the same shape at the orientation
             */

            puz.getPartShape(i)->getHotspot(p1t, &hx, &hy, &hz);
            p1x -= hx;
            p1y -= hy;
            p1z -= hz;
            puz.getPartShape(i)->getBoundingBox(p1t, &hx, &hy, &hz);
            p1x += hx;
            p1y += hy;
            p1z += hz;

            /* calculate the new orientation of both pieces */

            /* the idea is:
             * A is the first shape B the second. A_0 means A in the orientation entered by the user, same for B_0
             * transformation t transforms A_0 -> B_0 (denoted by A_0 -t-> B_0), also B_0 -t_inv->A_0
             * what we search is is an x so that B_x is identical to A_pt1, this is calculated by
             * taking first t_inv and then p1t B_0 -t_inv-> A_0 -p1t-> A_p1t
             * same for the other way around
             */
            if (sym->transAdd(t_inv, p1t) == TND) return false;
            p1t = puz.getPartShape(i2)->normalizeTransformation(sym->transAdd(t_inv, p1t));

            /* now go back from the origin of the bounding box to the hotspot anchor point */

            puz.getPartShape(i2)->getHotspot(p1t, &hx, &hy, &hz);
            p1x += hx;
            p1y += hy;
            p1z += hz;
            puz.getPartShape(i2)->getBoundingBox(p1t, &hx, &hy, &hz);
            p1x -= hx;
            p1y -= hy;
            p1z -= hz;

            placements[p].xpos = 0;
            placements[p].ypos = 0;
            placements[p].zpos = 0;
            placements[p].transformation = UNPLACED_TRANS;

            placements[p2].xpos = p1x;
            placements[p2].ypos = p1y;
            placements[p2].zpos = p1z;
            placements[p2].transformation = p1t;
          }
        }

        p++;
      }
    }
  }

  if (hasMulti)
    sort(puz);

  return true;
}

bool assembly_c::compare(const assembly_c & b, unsigned int pivot) const {

  bt_assert(placements.size() == b.placements.size());

  /* we first compare the pivot piece and leave that one out later on
   * we do that because the pivot piece is the one that has reduced
   * placements and may not occur in all possible positions and thus
   * the rotation reduction algorithm may try to select on assembly
   * that doesn't exist
   */
  if (pivot < placements.size()) {
    if (placements[pivot] < b.placements[pivot]) return true;
    if (!(placements[pivot] == b.placements[pivot])) return false;
  }

  for (unsigned int i = 0; i < placements.size(); i++) {
    if (i != pivot) {
      if (placements[i] < b.placements[i]) return true;
      /* here it can only be larger or equal, so if it is not
       * equal it must be larger so return false
       */
      if (!(placements[i] == b.placements[i])) return false;
    }
  }

  return false;
}

bool assembly_c::containsMirroredPieces(void) const {

  for (unsigned int i = 0; i < placements.size(); i++) {

    if (isPlaced(i) && placements[i].transformation >= sym->getNumTransformations())
      return true;
  }

  return false;
}

bool assembly_c::validSolution(const solverSpec_t & puz) const {

  unsigned int pos = 0;

  for (unsigned int i = 0; i < puz.getNumberOfParts(); i++)
  {
    unsigned int placed = 0;

    while (placed < puz.getPartMaximum(i) && isPlaced(pos+placed))
      placed++;

    if (placed < puz.getPartMinimum(i))
      return false;

    pos += puz.getPartMaximum(i);
  }

  return true;
}

bool assembly_c::smallerRotationExists(const solverSpec_t & puz, unsigned int pivot, const mirrorInfo_c * mir, bool complete) const {

  /* we only need to check for mirrored transformations, if mirrorInfo is given
   * if not we assume that the piece set contains at least one piece that has no
   * mirror symmetries and no mirror pair
   */
  const unsigned int nTrans = sym->getNumTransformations();
  const unsigned int endTrans = mir ? sym->getNumTransformationsMirror() : nTrans;
  assembly_c tmp(this);

  if (complete)
  {
    for (unsigned int t = 0; t < endTrans; t++)
    {
      if (t > 0)
        tmp.placements = placements;

      // if we can not create the transformation we can continue to
      // the next orientation
      if (!tmp.transform(t, puz, mir))
      {
        continue;
      }

      // check, if the found transformation is valid, if not
      // we can continue to the next
      if ((t >= nTrans) &&
          (tmp.containsMirroredPieces() || !tmp.validSolution(puz)))
      {
        continue;
      }

      // ok, we have found the rotated assembly and it exists, we now need to
      // find out if the whole arrangement can be shifted to the lower positions
      // if that is the case we don't keep the stuff

      // now we create a voxel space of the given assembly shape/ and shift that one around
      std::unique_ptr<voxel_c> assm = tmp.createSpace(puz);
      const voxel_c * res = getResultShape(puz);

      for (int x = (int)res->boundX1()-(int)assm->boundX1(); (int)assm->boundX2()+x <= (int)res->boundX2(); x++)
        for (int y = (int)res->boundY1()-(int)assm->boundY1(); (int)assm->boundY2()+y <= (int)res->boundY2(); y++)
          for (int z = (int)res->boundZ1()-(int)assm->boundZ1(); (int)assm->boundZ2()+z <= (int)res->boundZ2(); z++)
          {
            if (assm->onGrid(x, y, z))
            {
              bool fits = true;

              for (int pz = (int)assm->boundZ1(); pz <= (int)assm->boundZ2(); pz++)
                for (int py = (int)assm->boundY1(); py <= (int)assm->boundY2(); py++)
                  for (int px = (int)assm->boundX1(); px <= (int)assm->boundX2(); px++)
                  {
                    if (
                        // the piece can not be place if the result is empty and the piece is filled at a given voxel
                        ((assm->getState(px, py, pz) == voxel_c::VX_FILLED) &&
                         (res->getState2(x+px, y+py, z+pz) == voxel_c::VX_EMPTY)) ||

                        // the placement is also invalid, when not all "must be filled" voxels are filled
                        ((assm->getState(px, py, pz) == voxel_c::VX_EMPTY) &&
                         (res->getState2(x+px, y+py, z+pz) == voxel_c::VX_FILLED)) ||


                        // the piece can also not be placed when the colour constraints don't fit
                        !puz.placementAllowed(assm->getColor(px, py, pz), res->getColor2(x+px, y+py, z+pz))

                       )
                      fits = false;
                  }

              if (fits)
              {
                // well the assembly fits at the current position, so let us see...
                for (unsigned int i = 0; i < tmp.placements.size(); i++)
                {
                  tmp.placements[i].xpos += x;
                  tmp.placements[i].ypos += y;
                  tmp.placements[i].zpos += z;
                }

                if (tmp.compare(*this, pivot)) {
                  return true;
                }

                for (unsigned int i = 0; i < tmp.placements.size(); i++)
                {
                  tmp.placements[i].xpos -= x;
                  tmp.placements[i].ypos -= y;
                  tmp.placements[i].zpos -= z;
                }
              }
            }
          }
    }
  }
  else
  {
    const symmetries_t s = getResultShape(puz)->selfSymmetries();
    bool first = true;
    for (unsigned int t = 1; t < endTrans; t++)
    {
      if (sym->symmetrieContainsTransformation(s, t))
      {
        if (!first)
          tmp.placements = placements;
        first = false;
        bt_assert2(tmp.transform(t, puz, mir));

        // if the assembly orientation requires mirrored pieces
        // it is invalid, that should be the case for most assemblies
        // when checking for mirrored
        //
        // FIXME: we should check, if we can exchange 2 shapes that are
        // mirrors of one another to see, if we can remove the mirror
        // problem
        //
        // we also need to make sure that the new found assembly uses the right amount
        // of pieces from each shape. Because it is possible that the mirror
        // shape is allowed with a different interval it is possible that
        // after mirroring the number of instances for some shapes is wrong
        if ((t >= nTrans) &&
            (tmp.containsMirroredPieces() || !tmp.validSolution(puz)))
        {
          continue;
        }

        if (tmp.compare(*this, pivot)) {
          return true;
        }
      }
    }
  }

  return false;
}

void assembly_c::exchangeShape(unsigned int s1, unsigned int s2) {
  bt_assert(s1 < placements.size());
  bt_assert(s2 < placements.size());

  placement_c p = placements[s1];
  placements[s1] = placements[s2];
  placements[s2] = p;
}

int assembly_c::comparePieces(const assembly_c * b) const {

  // returns 0 if both assemblies use the same pieces
  // 1 if the piece string (AAABBCDE) of this is smaller
  // -1 if the piece string of this is larger

  bt_assert(placements.size() == b->placements.size());

  for (unsigned int piece = 0; piece < placements.size(); piece++) {

    if (placements[piece].transformation == UNPLACED_TRANS &&
        b->placements[piece].transformation != UNPLACED_TRANS)
      return -1;

    if (placements[piece].transformation != UNPLACED_TRANS &&
        b->placements[piece].transformation == UNPLACED_TRANS)
      return 1;
  }

  return 0;
}

assembly_c::placedPieces_c assembly_c::placedPieces(const solverSpec_t & puz) const {

  placedPieces_c res;

  // iterate over all shapes in the assembly and find out their placement
  // to find the size of the voxel space holding the whole assembly
  for (unsigned int i = 0; i < placements.size(); i++)
    if (placements[i].transformation != UNPLACED_TRANS) {

      unsigned int j = puz.getPartIdToPieceId(i);

      std::unique_ptr<voxel_c> pc(puz.getGridType()->getVoxel(puz.getPartShape(j)));

      // transform() mutates pc: never hide the call inside bt_assert, or
      // NDEBUG builds silently assemble untransformed pieces (wrong space).
      [[maybe_unused]] bool transformOk = pc->transform(placements[i].transformation);
      bt_assert(transformOk);

      int dx = (int)placements[i].xpos - (int)pc->getHx();
      int dy = (int)placements[i].ypos - (int)pc->getHy();
      int dz = (int)placements[i].zpos - (int)pc->getHz();

      if ((int)pc->getX()+dx > res.sizeX) res.sizeX = (int)pc->getX()+dx;
      if ((int)pc->getY()+dy > res.sizeY) res.sizeY = (int)pc->getY()+dy;
      if ((int)pc->getZ()+dz > res.sizeZ) res.sizeZ = (int)pc->getZ()+dz;

      res.pieces.push_back(placedPiece_c{std::move(pc), dx, dy, dz});
    }

  return res;
}

/* copy the filled voxels of a placed piece into a space, at its position */
static void placeInto(voxel_c & space, const voxel_c & pc, int dx, int dy, int dz) {
  for (unsigned int x = 0; x < pc.getX(); x++)
    for (unsigned int y = 0; y < pc.getY(); y++)
      for (unsigned int z = 0; z < pc.getZ(); z++) {
        if (pc.getState(x, y, z) != voxel_c::VX_EMPTY)
          space.set(x+dx, y+dy, z+dz, pc.get(x, y, z));
      }
}

std::unique_ptr<voxel_c> assembly_c::createSpace(const solverSpec_t & puz) const {

  placedPieces_c placed = placedPieces(puz);

  // create a shape identical in size with the result shape of the problem
  std::unique_ptr<voxel_c> res(puz.getGridType()->getVoxel(placed.sizeX, placed.sizeY, placed.sizeZ, 0));
  res->skipRecalcBoundingBox(true);

  // now iterate over all shapes in the assembly and place them into the result
  for (const placedPiece_c & p : placed.pieces)
    placeInto(*res, *p.shape, p.dx, p.dy, p.dz);

  res->skipRecalcBoundingBox(false);
  res->initHotspot();
  return res;
}

std::vector<std::unique_ptr<voxel_c>> assembly_c::createPieceSpaces(const solverSpec_t & puz) const {

  placedPieces_c placed = placedPieces(puz);

  std::vector<std::unique_ptr<voxel_c>> res;

  // each piece into its own space of the size of the whole assembly
  for (const placedPiece_c & p : placed.pieces) {

    std::unique_ptr<voxel_c> space(puz.getGridType()->getVoxel(placed.sizeX, placed.sizeY, placed.sizeZ, 0));
    space->skipRecalcBoundingBox(true);

    placeInto(*space, *p.shape, p.dx, p.dy, p.dz);

    space->skipRecalcBoundingBox(false);
    space->initHotspot();
    res.push_back(std::move(space));
  }

  return res;
}

void assembly_c::removePieces(unsigned int from, unsigned int cnt)
{
  if (cnt == 0) return;

  bt_assert(from+cnt <= placements.size());

#ifndef NDEBUG
  for (unsigned int i = 0; i < cnt; i++)
  {
    bt_assert(!isPlaced(from+i));
  }
#endif

  placements.erase(placements.begin()+from, placements.begin()+from+cnt);
}

void assembly_c::addNonPlacedPieces(unsigned int from, unsigned int cnt)
{
  if (cnt == 0) return;

  bt_assert(from <= placements.size());

  placements.insert(placements.begin()+from, cnt, placement_c(UNPLACED_TRANS, 0, 0, 0));
}

