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
#ifndef BTUI_PUZZLESCENE_H
#define BTUI_PUZZLESCENE_H

#include "problemlist.h"
#include "scenemesh.h"

#include <cstddef>
#include <vector>

class puzzle_c;

/* The Puzzle workspace's 3D scene (C18): two zones, the problem's goal
 * shapes on top and below them one object per copy of every piece. A shape's
 * copies stand side by side, a run, which the view brackets and names once;
 * a row breaks a run only when it cannot hold it. The selected piece has no
 * slot of its own (the Selected piece card shows it, product decision
 * 2026-11-17): its copies are drawn a little larger and the other pieces
 * step back.
 *
 * The arrangement stays on screen while every object turns about its own
 * centre, which no single view matrix can do. So each object's vertices are
 * kept around its own centre, and its place in the arrangement -- the anchor,
 * in view space -- is carried in each vertex's `cell`, which only the layer
 * dimming reads and this scene has none of. The renderer adds the anchor
 * after the rotation (SceneFrame::anchored). One mesh, built once per change,
 * however the camera turns.
 */
namespace btui {

  /* more copies than anyone can look at are left out of the picture, and
   * counted; a count can be as high as 65535. Stacks draw every copy, so
   * this holds a puzzle of 25 shapes of 6 copies and more */
  constexpr int maxSceneObjects = 300;
  /* so are copies of shapes so detailed that the picture would cost more than
   * a click can wait for: the goal always shows */
  constexpr size_t maxSceneVertices = 3'000'000;

  /* while a piece of the problem is selected: the other pieces' faces at
   * this much of their opacity. The selected piece keeps its size, so that a
   * selection moves no frame, bracket or label. */
  constexpr float othersAlpha = 0.55f;

  enum class SceneRole { Goal, Piece };

  struct SceneObject {
    SceneRole role = SceneRole::Piece;
    GoalRole goal = GoalRole::Result;    ///< which slot, for SceneRole::Goal
    int shape = -1;
    int copy = 0;              ///< 0-based, among `copies`
    int copies = 1;
    bool optional = false;     ///< a range's copy beyond the minimum (C18)
    int run = -1;              ///< its run in PuzzleScene::runs, -1 for a goal
    Vec3 anchor;               ///< its centre on the view plane
    float shift[2]{};          ///< dp on the view, x right, y down: the room for text above it (PuzzleLayout)
    float radius = 0.5f;       ///< what it can reach, however it turns
    float shade = 1.0f;        ///< its colour's brightness: a stacked copy further back is darker
  };

  /* copies of one shape side by side in one row, objects [first, first + count) */
  struct SceneRun {
    int shape = -1;
    int first = 0;
    int count = 0;
    int row = 0;
    bool continued = false;    ///< the shape's copies began on the row before
    int group = 0;             ///< the lowest group the piece is in, 0 for none
    bool stacked = false;      ///< the copies stand one behind the other (PuzzleLayout)
    float slotLeft = 0, slotRight = 0;  ///< a stack's column on the view plane: every stack's as wide
    float shift[2]{};          ///< its copies' SceneObject::shift
    float columnDp = 0;        ///< a stack's column is this much wider on the view, half on each side: its text
  };

  /* How a shape's copies stand in the pieces' zone. Up to `threshold`
   * copies in the problem, side by side, a run per shape, in rows. Past it,
   * one stack per shape: each next copy a step to the right, a rise up and
   * a diameter further back in the view, a shade darker -- whatever way the
   * copies turn, the first stays in front. Every copy is drawn; a stack
   * spreads at most `steps` steps of `step` and `rise` (of the shape's
   * diameter) and darkens by at most `steps` times `shade`, its copies
   * closer together the more there are. (Product decision 2026-11-28.)
   *
   * The view's text -- the zones' headings, the goal's name, the runs' and
   * stacks' names, the groups' outlines -- is drawn at a fixed size in dp,
   * so the room it takes is kept in dp too, not in the scene's units: each
   * object's `shift` moves it on the view after the projection. However far
   * the view is zoomed out, a caption never reaches the next zone's heading
   * nor a name the row under it (PR 213 review). The sizes are the view's
   * (ViewportController's labels read them from here). */
  struct PuzzleLayout {
    int threshold = 16;
    float step = 0.28f;
    float rise = 0.14f;
    float shade = 0.12f;
    int steps = 3;

    float headingDp = 28;      ///< a zone's heading, inside its outline above the objects
    float captionDp = 20;      ///< a goal's name, under its frame
    float padDp = 10;          ///< a zone's outline beside the objects, half of it below the names
    float nameDp = 30;         ///< a run's bracket and its one-line name, under the row
    float stackNameDp = 44;    ///< a stack's bracket and its two lines: the shape, the count
    float zoneGapDp = 12;      ///< between the two zones' outlines
    float rowGapDp = 10;       ///< between a row's names and the next row's group outlines
    float groupGapDp = 16;     ///< between the outlines of two groups side by side
    /* the widest line of a stack's name or count, as the view draws it
     * (measured there): every stack's column is that much wider on the view,
     * so that both lines fit at every zoom */
    float stackTextDp = 0;
  };

  struct PuzzleScene {
    ShapeMesh mesh;
    std::vector<SceneObject> objects;    ///< the goal first, then the pieces run by run
    std::vector<SceneRun> runs;
    PuzzleLayout layout;       ///< what it was laid out with: the view's labels take their sizes from it
    float radius = 0.5f;       ///< how much the camera must show around the origin, across the view
    float reach = 0.5f;        ///< how far it reaches from the origin, in depth too: a stack's copies stand back
    /* dp the text adds across and down the view, around what `radius`
     * frames: the camera frames the scene in what is left (Camera::setScene) */
    float reserveWidth = 0, reserveHeight = 0;
    int hidden = 0;            ///< copies left out (maxSceneObjects, maxSceneVertices)
    int shapes = 0;            ///< pieces of the problem, shown or not
    int copies = 0;            ///< their copies, shown or not
    int optional = 0;          ///< of those, beyond a range's minimum
    bool emphasis = false;     ///< a piece of the problem is selected: the others step back
  };

  /* `options` gives the voxel style, the colour view and the palette; each
   * shape takes its own colour. `selected` is the selected shape, -1 for
   * none: when it has copies here, the others step back.
   *
   * Pieces are ordered by their lowest group, then by shape (ungrouped ones
   * last), so that a group's members stand together. */
  PuzzleScene buildPuzzleScene(const puzzle_c & p, int problem, int selected, const MeshOptions & options,
                               const PuzzleLayout & layout = {});
}

#endif
