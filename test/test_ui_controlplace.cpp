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
#include <catch2/catch_test_macros.hpp>

#include "uicore/controlplace.h"

#include <string>

using btui::controlPlace;

TEST_CASE("a control's name is said as the window calls it", "[ui][controlplace]") {
  CHECK(controlPlace("shell.log.resize.line") == "Log › Top edge");
  CHECK(controlPlace("entities.shapes.new") == "Shapes › New");
  CHECK(controlPlace("entities.editor.grid") == "Voxel editor › 2D grid");
  CHECK(controlPlace("entities.viewport.surface") == "3D view");
  CHECK(controlPlace("entities.editor.mirror.x") == "Voxel editor › Mirror › X");
  CHECK(controlPlace("solver.options.keepEvery.inc") == "Search options › Keep every › Increase");
  CHECK(controlPlace("puzzle.piece.count.dec") == "Selected piece › Count › Decrease");
  CHECK(controlPlace("shell.newfile.dialog") == "New puzzle");
  CHECK(controlPlace("shell.drop.dialog") == "Open a dropped puzzle");
  CHECK(controlPlace("export.puzzlecad.autoScale") == "Export puzzlecad › Auto scale");
  CHECK(controlPlace("rail-puzzle") == "Workspace bar › Puzzle");
}

TEST_CASE("a numbered control is said by what it stands for", "[ui][controlplace]") {
  CHECK(controlPlace("entities.shapes.row.2.rename") == "Shapes › S3 › Rename");
  CHECK(controlPlace("entities.shapes.row.2") == "Shapes › S3");
  CHECK(controlPlace("puzzle.problems.row.0.tap") == "Problems › P1");
  CHECK(controlPlace("puzzle.used.tile.4.plus") == "In this puzzle › S5 › Increase");
  CHECK(controlPlace("entities.editor.colour.swatch.0") == "Voxel editor › Colours › Default");
  CHECK(controlPlace("entities.editor.colour.swatch.3") == "Voxel editor › Colours › C3");
  CHECK(controlPlace("entities.editor.layer.2") == "Voxel editor › Layer 2");   // counts from 1 itself
  CHECK(controlPlace("solver.list.row.0") == "Solutions › Row 1");
  CHECK(controlPlace("puzzle.groups.card.2.delete") == "Groups › Group 2 › Delete");
  CHECK(controlPlace("puzzle.library.chip.0") == "All pieces › S1");
}

TEST_CASE("a name the tables do not know is its own words", "[ui][controlplace]") {
  CHECK(controlPlace("solver.somethingNew.pickOne") == "Solver › Something new › Pick one");
  CHECK(controlPlace("colorPicker") == "Color picker");
  CHECK(controlPlace("entitiesOther") == "Entities other");       // no part of "entities"
  CHECK(controlPlace("export.image.mmY") == "Export images › Height in mm");
  CHECK(controlPlace("").empty());
  CHECK(controlPlace(".").empty());
  CHECK(controlPlace("entities.shapes..5.") == "Shapes › S6");
}
