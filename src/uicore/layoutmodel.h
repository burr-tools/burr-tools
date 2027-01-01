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
#ifndef BTUI_LAYOUTMODEL_H
#define BTUI_LAYOUTMODEL_H

#include <algorithm>
#include <array>

/* The workspace layout: which workspace is shown, which side cards are
 * collapsed, and the focus modes (spec C11, C15; foundations/density.md).
 *
 * Rules kept here rather than in the view:
 *  - collapse state is remembered per workspace and persisted; focus is
 *    session-only and resets whenever the workspace changes;
 *  - a focus mode overrides the collapse flags without changing them, so
 *    leaving it restores the layout the user had;
 *  - Focus 2D exists only in Entities (it enlarges the voxel editor);
 *  - the layer slab and dim-other-layers in the 3D view are drawn only while
 *    the voxel editor is on screen (editorVisible()).
 *  - while the Solver's Movements explorer is open (C19 §5) its left card
 *    shows as a rail and its right card is as wide as dragged; this too is
 *    session-only and leaves the collapse flags as they were (user decision
 *    2026-12-13).
 * All widths are in dp and come from the density tables, which win over the
 * older numbers in the component specs.
 */
namespace btui {

  enum class Workspace { Entities = 0, Puzzle = 1, Solver = 2 };
  enum class Focus { None, Focus2d, Focus3d };
  enum class Density { Standard, Minimal };

  /* The geometry tokens of one density that the layout needs. */
  struct DensityMetrics {
    double topBar, statusBar, workspaceRail;
    double leftCard, rightCard, collapsedRail;
    double bodyPadding, cardGap;
    double focus2dCentre;
  };

  /* Focus 2D's voxel editor takes this share of what the 3D view's minimum
   * (focus2dCentre) leaves; the rest widens the 3D view (user decision
   * 2026-10-28: the editor 20 % narrower than all of it) */
  inline constexpr double kFocus2dEditorShare = 0.8;

  /* The least the 3D view keeps while the Movements explorer's right card is
   * dragged wider: the player's width and its margins (density.md) */
  inline constexpr double kMinExploreCentre = 480;

  /* the design's smallest window (C11), and the narrowest with both cards rails */
  inline constexpr double kDesignWidth = 960;
  inline constexpr double kDesignHeight = 640;
  inline constexpr double kLeastWidth = 720;

  const DensityMetrics & densityMetrics(Density d);

  /* The horizontal split of the window body, in dp. */
  struct ColumnWidths {
    double left = 0;     ///< left card, or its collapsed rail
    double centre = 0;   ///< the 3D view card
    double right = 0;    ///< right card, or its collapsed rail
    bool leftIsRail = false;
    bool rightIsRail = false;
  };

  class LayoutModel {

    public:

      Workspace workspace(void) const { return ws; }
      Focus focus(void) const { return foc; }

      bool leftCollapsed(Workspace w) const { return left[idx(w)]; }
      bool rightCollapsed(Workspace w) const { return right[idx(w)]; }
      bool leftCollapsed(void) const { return leftCollapsed(ws); }
      bool rightCollapsed(void) const { return rightCollapsed(ws); }

      /* The rail the card shows right now: collapsed, or hidden by a focus mode. */
      bool leftShownAsRail(void) const;
      bool rightShownAsRail(void) const;

      /* True while the voxel editor is visible (spec: editor_visible). */
      bool editorVisible(void) const;

      /* Switching workspace keeps each workspace's collapse state and leaves
       * any focus mode.
       */
      void setWorkspace(Workspace w);

      /* The header collapse buttons. Expanding a card from its rail also
       * leaves a focus mode, as the rails' expand buttons do in the spec.
       */
      void setLeftCollapsed(bool c);
      void setRightCollapsed(bool c);

      /* Ctrl+[ / Ctrl+]. Outside a focus mode they toggle; inside one -- where
       * both side cards are rails -- they leave focus and show that card.
       */
      void toggleLeft(void);
      void toggleRight(void);

      /* Focus buttons and keys. Entering one replaces the other; Focus 2D is
       * ignored outside Entities.
       */
      void toggleFocus2d(void);
      void toggleFocus3d(void);

      /* The layout's rung of the Esc ladder: leave a focus mode. Returns
       * whether Esc was used, so the caller can try the next rung.
       */
      bool escape(void);

      /* The Solver's Movements explorer opened or closed. Open, the Solver's
       * left card shows as its rail until expanded from there (which leaves
       * it expanded until the explorer opens again), and its right card takes
       * exploreWidth, between the card's own width and what leaves the 3D
       * view kMinExploreCentre. */
      void setExploring(bool e);
      bool exploring(void) const { return exploring_; }
      /* The right card is the drag's to widen: the explorer open in the
       * Solver, the card not a rail. */
      bool rightResizable(void) const;
      /* What the drag asked for, kept as asked; columns() clamps it to the
       * window. 0: the card's own width. */
      void setExploreWidth(double w) { exploreWidth_ = std::max(0.0, w); }
      double exploreWidth(void) const { return exploreWidth_; }

      /* Restore persisted state (focus is never restored). */
      void restoreCollapsed(Workspace w, bool leftC, bool rightC);

      ColumnWidths columns(double windowWidth, Density d) const;

      /* The narrowest the window's content is laid out, for a window
       * narrower than the design's minimum (a small screen): below it the
       * content scrolls. kDesignWidth with both cards; a card shown as its
       * rail gives its room away, down to what the 3D view's toolbar needs. */
      double leastWidth(Density d) const;

    private:

      static int idx(Workspace w) { return static_cast<int>(w); }

      bool exploreFolds(void) const { return exploring_ && ws == Workspace::Solver && !leftUnfolded; }

      Workspace ws = Workspace::Entities;
      Focus foc = Focus::None;
      std::array<bool, 3> left = { false, false, false };
      std::array<bool, 3> right = { false, false, false };
      bool exploring_ = false;
      bool leftUnfolded = false;     // the Solver's left card expanded from its rail while exploring
      double exploreWidth_ = 0;
  };
}

#endif
