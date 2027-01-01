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
#ifndef __UICORE_DRAGBALL_H__
#define __UICORE_DRAGBALL_H__

#include "vecmath.h"

#include <algorithm>

/* How a drag turns the 3D view, with the "Drag" / "new" rotation method of
 * both GUIs: what is shown lies on a ball as large as it is on screen, and the
 * pointer rolls that ball. So the surface moves as fast as the pointer, at any
 * zoom and in any size of window, and where in the view the drag is does not
 * matter. Lengths are in any one screen unit.
 */
namespace btui {

  /* the smallest ball, in dp: a tiny piece would spin at a touch */
  inline constexpr float kMinBallDp = 40.0f;

  /* The ball's radius for something whose bounding sphere has this radius on
   * screen: half the side of the cube in that sphere, which is where the
   * surface under the pointer is. At most half the view's smaller side, so that
   * a turn zoomed far in does not take several drags. `unit`: one dp. */
  inline float ballRadius(float boundingRadius, float viewWidth, float viewHeight, float unit = 1) {
    const float least = kMinBallDp * unit;
    return std::clamp(boundingRadius / std::sqrt(3.0f), least, std::max(least, std::min(viewWidth, viewHeight) / 2));
  }

  /* the turn, in view space, of a drag by (dx, dy), y down */
  inline Quat dragTurn(float dx, float dy, float ball) {
    return Quat::axisAngle({ dy, dx, 0 }, std::hypot(dx, dy) / ball);
  }
}

#endif
