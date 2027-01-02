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
#include "controlplace.h"

#include "drawcolours.h"
#include "problemlist.h"
#include "shapelist.h"

#include <algorithm>
#include <charconv>
#include <optional>

namespace btui {

  namespace {

    struct Words { std::string_view name, words; };

    // the parts of the window, by the start of a name; the longest that fits counts
    constexpr Words places[] = {
      { "app-rail", "Workspace bar" },
      { "rail-entities", "Workspace bar › Entities" },
      { "rail-puzzle", "Workspace bar › Puzzle" },
      { "rail-solver", "Workspace bar › Solver" },
      { "rail-menu", "Workspace bar › Menu" },
      { "workspace", "Workspace" },
      { "workspace.left", "Left sidebar" },
      { "workspace.left.rail", "Left sidebar" },
      { "workspace.right", "Right sidebar" },
      { "workspace.right.rail", "Right sidebar" },
      { "shell", "Window" },
      { "shell.menubar", "Menu bar" },
      { "shell.log", "Log" },
      { "shell.log.resize", "Log › Top edge" },
      { "shell.log.resize.line", "Log › Top edge" },
      { "shell.newfile", "New puzzle" },
      { "shell.comment", "Edit comment" },
      { "shell.discard", "Unsaved changes" },
      { "shell.drop", "Open a dropped puzzle" },
      { "shell.message", "Message" },
      { "shell.notice", "Notice" },
      { "shell.internalError", "Internal error" },
      { "shell.solutionsDialog", "Solutions would be lost" },
      { "shell.turnsDropDialog", "Turns would be lost" },
      { "puzzle.rotationDropDialog", "Turns would be lost" },
      { "shell.about", "About BurrTools" },
      { "shell.shortcuts", "Keyboard shortcuts" },
      { "help.shortcuts", "Keyboard shortcuts" },
      { "help.update", "Check for updates" },
      { "log", "Log" },
      { "log.toend", "Log › To the newest entry" },
      { "log.showall", "Log › Show everything" },
      { "log.problems", "Log › Warnings and errors" },
      { "status", "Status bar" },
      { "status.log", "Status bar › Log counters" },
      { "status.log.toggle", "Status bar › Log" },
      { "settings", "Settings" },
      { "settings.nav", "Settings › Pages" },

      { "entities.shapes", "Shapes" },
      { "entities.shapes.rail", "Shapes" },
      { "entities.editor", "Voxel editor" },
      { "entities.editor.grid", "Voxel editor › 2D grid" },
      { "entities.editor.layers", "Voxel editor › Layers" },
      { "entities.editor.colour", "Voxel editor › Colours" },
      { "entities.editor.planeAndSize", "Voxel editor › Editing plane" },
      { "entities.viewport", "3D view" },
      { "entities.viewport.cube", "3D view › View cube" },
      { "entities.viewport.display", "3D view › Display" },
      { "entities.inspector", "Edit shape" },
      { "entities.inspector.fit", "Edit shape › Fit & scale" },
      { "entities.inspector.repair", "Edit shape › Repair & surface" },
      { "entities.transform", "Edit shape › Transform" },
      { "entities.fit", "Edit shape › Fit & scale" },
      { "entities.repair", "Edit shape › Repair & surface" },

      { "puzzle.problems", "Problems" },
      { "puzzle.problems.rail", "Problems" },
      { "puzzle.goal", "Result" },
      { "puzzle.resultMenu", "Result" },
      { "puzzle.used", "In this puzzle" },
      { "puzzle.pieceMenu", "In this puzzle › Piece menu" },
      { "puzzle.moreMenu", "In this puzzle › More" },
      { "puzzle.library", "All pieces" },
      { "puzzle.summary", "Problem summary" },
      { "puzzle.piece", "Selected piece" },
      { "puzzle.piece.view", "Selected piece › 3D view" },
      { "puzzle.groups", "Groups" },
      { "puzzle.rules", "Colour rules" },
      { "puzzle.movement", "Movement" },
      { "puzzle.section", "Piece & rules" },
      { "puzzle.sections", "Piece & rules" },
      { "puzzle.sections.rail", "Piece & rules" },
      { "puzzle.left", "Problems" },
      { "puzzle.right", "Piece & rules" },
      { "puzzle.scene", "3D view" },
      { "puzzle.viewport", "3D view" },
      { "puzzle.setRange", "Set range for all pieces" },

      { "solver.left", "Solver" },
      { "solver.right", "Solutions" },
      { "solver.problem", "Solver › Problem" },
      { "solver.mode", "Solver › What to check" },
      { "solver.mode.asm", "Solver › What to check › Assemblies" },
      { "solver.mode.dis", "Solver › What to check › Assemblies and disassembly" },
      { "solver.options", "Search options" },
      { "solver.run", "Solver › Run" },
      { "solver.run.prep", "Solver › Run › Prepare" },
      { "solver.run.cont", "Solver › Run › Continue" },
      { "solver.stat", "Solver › Progress" },
      { "solver.pct", "Solver › Progress" },
      { "solver.bar", "Solver › Progress" },
      { "solver.pieces", "Piece display" },
      { "solver.showAll", "Piece display › Show all" },
      { "solver.list", "Solutions" },
      { "solver.sort", "Solutions › Sort" },
      { "solver.slider", "Solutions › Slider" },
      { "solver.view", "Solutions › View" },
      { "solver.act", "Solutions" },
      { "solver.act.stl", "Solutions › Export STL" },
      { "solver.manage", "Manage solutions" },
      { "solver.removeDialog", "Remove solutions" },
      { "solver.optimize", "Optimize turns" },
      { "solver.movements", "Movements" },
      { "solver.player", "Player" },
      { "solver.player.fwd", "Player › One move forward" },
      { "solver.player.back", "Player › One move back" },
      { "solver.viewport", "3D view" },
      { "solver.viewport.display", "3D view › Display" },

      { "tools.status", "Shape information" },
      { "tools.import", "Import assemblies" },
      { "tools.convert", "Convert puzzle" },
      { "export.stl", "Export STL" },
      { "export.puzzlecad", "Export puzzlecad" },
      { "export.image", "Export images" },
      { "export.vector", "Export vector image" },
      // the workspaces themselves, for a part of them not named here
      { "entities", "Entities" },
      { "puzzle", "Puzzle" },
      { "solver", "Solver" },
      { "tools", "Tools" },
      { "export", "Export" },
      { "help", "Help" },
    };

    // single parts of a name; empty: only how it is built
    constexpr Words parts[] = {
      { "dialog", "" }, { "surface", "" }, { "tap", "" }, { "loader", "" }, { "body", "" }, { "card", "" },
      { "rail", "" }, { "line", "" }, { "chip", "" }, { "label", "" }, { "outline", "" }, { "focusRing", "" },
      { "inc", "Increase" }, { "dec", "Decrease" }, { "plus", "Increase" }, { "minus", "Decrease" },
      { "labelField", "Name" }, { "input", "Field" }, { "grip", "Drag handle" },
      { "ok", "OK" }, { "xray", "X-ray" }, { "stl", "STL" }, { "dpi", "DPI" },
      { "focus2d", "Focus on the 2D grid" }, { "persp", "Perspective" }, { "ortho", "Orthographic" },
      { "min", "Minimum" }, { "max", "Maximum" }, { "seek", "Position" }, { "seekbar", "Position" },
      { "prev", "Previous" }, { "dest", "Destination" }, { "param", "Setting" },
      { "mmX", "Width in mm" }, { "mmY", "Height in mm" }, { "pxX", "Width in pixels" }, { "pxY", "Height in pixels" },
      { "resize", "Edge" }, { "colourPiece", "Piece colours" }, { "colourVoxel", "Voxel colours" },
      { "xy", "XY" }, { "xz", "XZ" }, { "yz", "YZ" }, { "x", "X" }, { "y", "Y" }, { "z", "Z" },
    };

    std::optional<int> number(std::string_view s) {
      int n = 0;
      const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), n);
      return !s.empty() && error == std::errc() && end == s.data() + s.size() ? std::optional<int>(n) : std::nullopt;
    }

    bool upper(char c) { return c >= 'A' && c <= 'Z'; }
    bool lower(char c) { return c >= 'a' && c <= 'z'; }
    bool digit(char c) { return c >= '0' && c <= '9'; }

    /* "keepEvery" -> "Keep every" */
    std::string spelled(std::string_view part) {
      std::string out;
      // "x2" of the scales
      if (part.size() > 1 && part[0] == 'x' && number(part.substr(1)))
        return "×" + std::string(part.substr(1));
      for (size_t i = 0; i < part.size(); i++) {
        char c = part[i];
        if (c == '-' || c == '_')
          c = ' ';
        else if (upper(c) && i > 0 && (lower(part[i - 1]) || digit(part[i - 1]))) {
          out += ' ';
          // a word of its own; capitals in a row stay ("mmY", "STL")
          if (i + 1 < part.size() && lower(part[i + 1]))
            c = char(c - 'A' + 'a');
        }
        out += c;
      }
      if (!out.empty() && lower(out[0]))
        out[0] = char(out[0] - 'a' + 'A');
      return out;
    }

    /* what a number after `before` ("entities.shapes.row") counts */
    std::string counted(std::string_view before, int n) {
      const auto in = [before](std::string_view start) { return before.substr(0, start.size()) == start; };
      if (in("entities.shapes.") || in("puzzle.used.") || in("puzzle.resultMenu.shape") || in("puzzle.library.") ||
          in("export.image.shape") || in("export.stl.shape") || in("tools.status."))
        return shapeId(n);
      if (in("puzzle.problems.") || in("solver.problem.list"))
        return problemId(n);
      if (in("entities.editor.colour.swatch"))
        return colourName(n);
      const std::string_view what = before.substr(before.rfind('.') + 1);
      const std::string word = what == "row" || what == "list" ? "Row" : what == "chip" ? "Piece" : what == "card" ? "Group" : spelled(what);
      // a layer and a group are named by their number, the others by their place in a list
      const bool named = what == "layer" || what == "group" || what == "card";
      return word + ' ' + std::to_string(named ? n : n + 1);
    }
  }

  std::string controlPlace(std::string_view name) {
    std::string_view start, out;
    for (const Words & p : places)
      if (p.name.size() > start.size() && name.substr(0, p.name.size()) == p.name &&
          (name.size() == p.name.size() || name[p.name.size()] == '.')) {
        start = p.name;
        out = p.words;
      }
    std::string text(out);
    const auto say = [&text](const std::string & words) {
      if (!words.empty())
        text += (text.empty() ? "" : " › ") + words;
    };
    for (size_t at = start.empty() ? 0 : start.size() + 1; at < name.size();) {
      const size_t end = std::min(name.find('.', at), name.size());
      const std::string_view part = name.substr(at, end - at);
      const std::string_view next = end < name.size() ? name.substr(end + 1, name.find('.', end + 1) - end - 1) : std::string_view();
      if (const auto n = number(part); n && at > 0)
        say(counted(name.substr(0, at - 1), *n));
      else if (!number(next)) {
        const auto word = std::find_if(std::begin(parts), std::end(parts), [part](const Words & w) { return w.name == part; });
        say(word != std::end(parts) ? std::string(word->words) : spelled(part));
      }
      at = end + 1;
    }
    return text;
  }
}
