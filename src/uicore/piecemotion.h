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
#ifndef BTUI_PIECEMOTION_H
#define BTUI_PIECEMOTION_H

#include "scenemesh.h"

#include "../lib/disasmtomoves.h"

namespace btui {

  /* Where a disassembly's step puts a piece's mesh: shifted, then turned about
   * an axis where the step has a turn (piecePositions_c::getTurn: on a
   * cylinder every piece). Legacy: voxelFrame_c's CenterTranslateRoateScale. */
  class PieceMotion {
    Vec3 shift, pivot, after;
    Quat turn;
    bool turning = false;

  public:
    /* only a shift */
    explicit PieceMotion(Vec3 s = {}) : shift(s) {}

    /* the shift, and the turn the piece has in this step */
    PieceMotion(Vec3 s, piecePositions_c & positions, unsigned int piece) : shift(s) {
      piecePositions_c::turn_t t;
      if (!positions.getTurn(piece, &t))
        return;
      turning = true;
      pivot = { t.pivot[0], t.pivot[1], t.pivot[2] };
      after = { t.shift[0], t.shift[1], t.shift[2] };
      turn = Quat::axisAngle({ t.axis == 0 ? 1.0f : 0.0f, t.axis == 1 ? 1.0f : 0.0f, t.axis == 2 ? 1.0f : 0.0f },
                             radians(t.angle));
    }

    Vec3 point(Vec3 p) const {
      p = p + shift;
      return turning ? rotate(turn, p - pivot) + pivot + after : p;
    }

    void apply(MeshVertex & v) const {
      const Vec3 p = point({ v.pos[0], v.pos[1], v.pos[2] });
      v.pos[0] = p.x;
      v.pos[1] = p.y;
      v.pos[2] = p.z;
      if (turning) {
        const Vec3 n = rotate(turn, { v.normal[0], v.normal[1], v.normal[2] });
        v.normal[0] = n.x;
        v.normal[1] = n.y;
        v.normal[2] = n.z;
      }
    }

    void apply(LineSeg & e) const {
      e.a = point(e.a);
      e.b = point(e.b);
    }
  };
}

#endif
