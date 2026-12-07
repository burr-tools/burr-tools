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
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.
 */
#include "puzzlecadexport.h"

#include "filechooser.h"

#include "../lib/gridtype.h"
#include "../lib/problem.h"
#include "../lib/puzzle.h"
#include "../lib/voxel.h"
#include "../tools/fileexists.h"
#include "../tools/homedir.h"
#include "../tools/xml.h"

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include <FL/fl_ask.H>
#pragma GCC diagnostic pop

#include <filesystem>
#include <iomanip>
#include <locale>
#include <sstream>

namespace {

std::string formatDouble(double v) {
  std::ostringstream ss;
  ss.imbue(std::locale::classic());
  ss << std::setprecision(4) << v;
  return ss.str();
}

bool parseOptionalDouble(const char * text, std::optional<double> & out) {
  out.reset();
  if (!text) return true;
  std::string s(text);
  const auto first = s.find_first_not_of(" \t\r\n");
  if (first == std::string::npos) return true;
  const auto last = s.find_last_not_of(" \t\r\n");
  s = s.substr(first, last - first + 1);

  double val = 0.0;
  if (!xmlParseDouble(s, &val))
    return false;
  out = val;
  return true;
}

std::string defaultExportDir(const std::string & puzzleFile) {
  if (!puzzleFile.empty()) {
    const std::filesystem::path p(puzzleFile);
    if (p.has_parent_path() && !p.parent_path().empty())
      return p.parent_path().string();
  }
  const std::string home = homedir();
  return home.empty() ? "." : home;
}

std::string defaultFileName(const std::string & puzzleFile) {
  if (!puzzleFile.empty()) {
    const std::filesystem::path p(puzzleFile);
    const std::string stem = p.stem().string();
    if (!stem.empty())
      return stem + ".scad";
  }
  return "puzzle.scad";
}

} // namespace

static void cb_ModeChanged_stub(Fl_Widget *, void * v) { static_cast<puzzleCadExport_c *>(v)->cb_ModeChanged(); }
static void cb_AutoScaleChanged_stub(Fl_Widget *, void * v) { static_cast<puzzleCadExport_c *>(v)->cb_AutoScaleChanged(); }
static void cb_ParamChanged_stub(Fl_Widget *, void * v) { static_cast<puzzleCadExport_c *>(v)->cb_ParamChanged(); }
static void cb_ChooseDir_stub(Fl_Widget *, void * v) { static_cast<puzzleCadExport_c *>(v)->cb_ChooseDir(); }
static void cb_Export_stub(Fl_Widget *, void * v) { static_cast<puzzleCadExport_c *>(v)->cb_Export(); }
static void cb_Close_stub(Fl_Widget *, void * v) { static_cast<puzzleCadExport_c *>(v)->cb_Close(); }

puzzleCadExport_c::puzzleCadExport_c(const puzzle_c * p, const std::string & puzzleFile,
                                     unsigned int currentProblem, unsigned int currentShape)
  : LFl_Double_Window(true),
    puzzle(p),
    sourceName(puzzleFile.empty() ? std::string() : std::filesystem::path(puzzleFile).filename().string()),
    exportDir(defaultExportDir(puzzleFile)),
    isRhombic(p->getGridType()->getType() == gridType_c::GT_RHOMBIC)
{
  label("Export puzzlecad");

  /* Pieces frame */
  {
    LFl_Frame * fr = new LFl_Frame(0, 0, 1, 1);
    fr->pitch(5);

    (new LFl_Box("Pieces:", 0, 0, 1, 1))->stretchLeft();
    ModeChoice = new LFl_Choice(1, 0, 1, 1);
    ModeChoice->weight(1, 0);
    ModeChoice->add("Problem pieces");
    ModeChoice->add("All non-result shapes");
    ModeChoice->add("All shapes");
    ModeChoice->add("Single shape");
    ModeChoice->value(puzzle->getNumberOfProblems() > 0 ? 0 : 1);
    ModeChoice->callback(cb_ModeChanged_stub, this);

    (new LFl_Box("Problem:", 0, 1, 1, 1))->stretchLeft();
    ProblemChoice = new LFl_Choice(1, 1, 1, 1);
    ProblemChoice->weight(1, 0);
    for (unsigned int i = 0; i < puzzle->getNumberOfProblems(); i++) {
      std::string lbl = "P" + std::to_string(i + 1);
      if (!puzzle->getProblem(i)->getName().empty())
        lbl += ": " + puzzle->getProblem(i)->getName();
      ProblemChoice->addText(lbl);
    }
    if (puzzle->getNumberOfProblems() > 0) {
      ProblemChoice->value(currentProblem < puzzle->getNumberOfProblems() ? static_cast<int>(currentProblem) : 0);
    }
    ProblemChoice->callback(cb_ModeChanged_stub, this);

    (new LFl_Box("Shape:", 0, 2, 1, 1))->stretchLeft();
    ShapeChoice = new LFl_Choice(1, 2, 1, 1);
    ShapeChoice->weight(1, 0);
    for (unsigned int i = 0; i < puzzle->getNumberOfShapes(); i++) {
      std::string lbl = "S" + std::to_string(i + 1);
      if (!puzzle->getShape(i)->getName().empty())
        lbl += ": " + puzzle->getShape(i)->getName();
      ShapeChoice->addText(lbl);
    }
    if (puzzle->getNumberOfShapes() > 0) {
      ShapeChoice->value(currentShape < puzzle->getNumberOfShapes() ? static_cast<int>(currentShape) : 0);
    }
    ShapeChoice->callback(cb_ModeChanged_stub, this);

    IncludeDuplicates = new LFl_Check_Button("Include duplicate pieces", 0, 3, 2, 1);
    IncludeDuplicates->value(1);
    IncludeDuplicates->callback(cb_ModeChanged_stub, this);

    fr->end();
  }

  /* Parameters frame */
  {
    LFl_Frame * fr = new LFl_Frame(0, 1, 1, 1);
    fr->pitch(5);

    (new LFl_Box("Scale (mm):", 0, 0, 1, 1))->stretchLeft();
    ScaleInput = new LFl_Input(1, 0, 1, 1);
    ScaleInput->weight(1, 0);
    ScaleInput->setMinimumSize(100, 22);
    ScaleInput->callback(cb_ParamChanged_stub, this);
    ScaleInput->when(FL_WHEN_CHANGED);

    AutoScale = new LFl_Check_Button("Auto", 2, 0, 1, 1);
    AutoScale->value(1);
    AutoScale->callback(cb_AutoScaleChanged_stub, this);

    (new LFl_Box("Inset (mm):", 0, 1, 1, 1))->stretchLeft();
    InsetInput = new LFl_Input(1, 1, 2, 1);
    InsetInput->weight(1, 0);
    InsetInput->tooltip("Leave blank for puzzlecad default (or puzzle rotation model if set)");
    InsetInput->callback(cb_ParamChanged_stub, this);
    InsetInput->when(FL_WHEN_CHANGED);

    (new LFl_Box("Bevel (mm):", 0, 2, 1, 1))->stretchLeft();
    BevelInput = new LFl_Input(1, 2, 2, 1);
    BevelInput->weight(1, 0);
    BevelInput->tooltip("Leave blank for puzzlecad default (or puzzle rotation model if set)");
    BevelInput->callback(cb_ParamChanged_stub, this);
    BevelInput->when(FL_WHEN_CHANGED);

    ModelNote = new LFl_Box("", 0, 3, 3, 1);
    ModelNote->stretchLeft();
    ModelNote->labelsize(11);

    AutoLayout = new LFl_Check_Button("Auto layout ($auto_layout)", 0, 4, 3, 1);
    AutoLayout->value(isRhombic ? 0 : 1);
    if (isRhombic) {
      AutoLayout->deactivate();
      AutoLayout->tooltip("puzzlecad does not support $auto_layout with rhombic geometry");
    }

    UnitBeveled = new LFl_Check_Button("Unit beveled ($unit_beveled)", 0, 5, 3, 1);
    UnitBeveled->value(0);

    DetachedJoints = new LFl_Check_Button("Detached joints ($detached_joints)", 0, 6, 3, 1);
    DetachedJoints->value(0);

    fr->end();
  }

  /* Output frame */
  {
    LFl_Frame * fr = new LFl_Frame(0, 2, 1, 1);
    fr->pitch(5);

    (new LFl_Box("File name:", 0, 0, 1, 1))->stretchLeft();
    Fname = new LFl_Input(1, 0, 2, 1);
    Fname->weight(1, 0);
    Fname->setMinimumSize(180, 22);
    Fname->value(defaultFileName(puzzleFile).c_str());

    (new LFl_Box("Folder:", 0, 1, 1, 1))->stretchLeft();
    Pname = new LFl_Input(1, 1, 1, 1);
    Pname->weight(1, 0);
    Pname->value(exportDir.c_str());

    LFl_Button * browse = new LFl_Button("...", 2, 1, 1, 1);
    browse->callback(cb_ChooseDir_stub, this);

    fr->end();
  }

  /* Action buttons */
  {
    layouter_c * row = new layouter_c(0, 3, 1, 1);
    row->pitch(5);

    LFl_Button * exp = new LFl_Button("Export", 0, 0, 1, 1);
    exp->weight(1, 0);
    exp->callback(cb_Export_stub, this);

    LFl_Button * close = new LFl_Button("Close", 1, 0, 1, 1);
    close->weight(1, 0);
    close->callback(cb_Close_stub, this);

    row->end();
  }

  updateControls();
  set_modal();
}

puzzlecadOptions_t puzzleCadExport_c::buildOptions(bool & ok, std::string & error) const {
  ok = true;
  puzzlecadOptions_t opts;

  switch (ModeChoice->value()) {
    case 0: opts.selection = puzzlecadOptions_t::SelectionMode::Problem; break;
    case 1: opts.selection = puzzlecadOptions_t::SelectionMode::NonResultShapes; break;
    case 2: opts.selection = puzzlecadOptions_t::SelectionMode::AllShapes; break;
    default: opts.selection = puzzlecadOptions_t::SelectionMode::SingleShape; break;
  }

  opts.problemIndex = ProblemChoice->value() >= 0 ? static_cast<unsigned int>(ProblemChoice->value()) : 0;
  opts.shapeIndex = ShapeChoice->value() >= 0 ? static_cast<unsigned int>(ShapeChoice->value()) : 0;
  opts.includeDuplicates = IncludeDuplicates->value() != 0;

  if (!AutoScale->value()) {
    if (!parseOptionalDouble(ScaleInput->value(), opts.burrScale) || !opts.burrScale || *opts.burrScale <= 0.0) {
      ok = false;
      error = "Scale must be a positive number.";
      return opts;
    }
  }

  if (!parseOptionalDouble(InsetInput->value(), opts.burrInset)) {
    ok = false;
    error = "Inset must be a valid number (or blank for default).";
    return opts;
  }

  if (!parseOptionalDouble(BevelInput->value(), opts.burrBevel) || (opts.burrBevel && *opts.burrBevel < 0.0)) {
    ok = false;
    error = "Bevel must be a non-negative number (or blank for default).";
    return opts;
  }

  opts.autoLayout = !isRhombic && (AutoLayout->value() != 0);
  opts.unitBeveled = UnitBeveled->value() != 0;
  opts.detachedJoints = DetachedJoints->value() != 0;

  return opts;
}

void puzzleCadExport_c::updateControls(void) {
  const bool hasProblems = puzzle->getNumberOfProblems() > 0;
  const int mode = ModeChoice->value();

  if (mode == 0 && !hasProblems) {
    ModeChoice->value(1);
  }

  const int effMode = ModeChoice->value();
  if (effMode == 0 && hasProblems) {
    ProblemChoice->activate();
    IncludeDuplicates->activate();
  } else {
    ProblemChoice->deactivate();
    IncludeDuplicates->deactivate();
  }

  if (effMode == 3 && puzzle->getNumberOfShapes() > 0) {
    ShapeChoice->activate();
  } else {
    ShapeChoice->deactivate();
  }

  if (AutoScale->value()) {
    bool ok = true;
    std::string err;
    puzzlecadOptions_t opts = buildOptions(ok, err);
    opts.burrScale.reset();
    const double s = defaultPuzzleCadScale(*puzzle, opts);
    ScaleInput->value(formatDouble(s).c_str());
    ScaleInput->deactivate();
  } else {
    ScaleInput->activate();
  }

  updateModelNote();
}

void puzzleCadExport_c::updateModelNote(void) {
  if (!isRhombic && puzzle->getRotationModel()) {
    bool ok = true;
    std::string err;
    puzzlecadOptions_t opts = buildOptions(ok, err);
    const double scale = (ok && opts.burrScale) ? *opts.burrScale : defaultPuzzleCadScale(*puzzle, opts);
    const auto rmInset = rotationModelPuzzleCadInset(*puzzle, scale);
    const auto rmBevel = rotationModelPuzzleCadBevel(*puzzle, scale);
    if (rmInset && rmBevel) {
      std::string note = "Rotation model defaults: inset " + formatDouble(*rmInset) +
                         " mm, bevel " + formatDouble(*rmBevel) + " mm";
      ModelNote->copy_label(note.c_str());
      return;
    }
  }
  ModelNote->copy_label("");
}

void puzzleCadExport_c::cb_ModeChanged(void) { updateControls(); }
void puzzleCadExport_c::cb_AutoScaleChanged(void) { updateControls(); }
void puzzleCadExport_c::cb_ParamChanged(void) { updateModelNote(); }

void puzzleCadExport_c::cb_ChooseDir(void) {
  const std::string dir = (Pname->value() && Pname->value()[0] != '\0') ? Pname->value() : exportDir;
  const std::string fn = (Fname->value() && Fname->value()[0] != '\0') ? Fname->value() : "puzzle.scad";
  const std::string initial = (std::filesystem::path(dir) / fn).string();
  const char * chosen = fileChooser("Export puzzlecad", "OpenSCAD", "*.scad", initial.c_str(), true);
  if (chosen) {
    const std::filesystem::path p(chosen);
    if (p.has_parent_path() && !p.parent_path().empty())
      Pname->value(p.parent_path().string().c_str());
    if (p.has_filename())
      Fname->value(p.filename().string().c_str());
  }
}

void puzzleCadExport_c::cb_Export(void) {
  bool ok = true;
  std::string err;
  const puzzlecadOptions_t opts = buildOptions(ok, err);
  if (!ok) {
    fl_alert("%s", err.c_str());
    return;
  }

  std::string fname = Fname->value() ? Fname->value() : "";
  if (fname.empty()) {
    fl_alert("Please enter a file name.");
    return;
  }
  if (fname.size() < 5 || fname.substr(fname.size() - 5) != ".scad") {
    fname += ".scad";
  }

  const std::string dir = (Pname->value() && Pname->value()[0] != '\0') ? Pname->value() : exportDir;
  const std::filesystem::path fullPath = std::filesystem::path(dir) / fname;

  if (fileExists(fullPath.string()) && !fileChooserConfirmedOverwrite(fullPath.string().c_str())) {
    if (fl_choice("File already exists. Overwrite?", "Cancel", "Overwrite", nullptr) != 1) {
      return;
    }
  }

  try {
    const puzzlecadResult_t res = exportPuzzleCad(*puzzle, opts, fullPath, sourceName);
    fl_message("Exported %u piece(s) to %s", res.exportedPieces, fullPath.string().c_str());
  } catch (const std::exception & e) {
    fl_alert("puzzlecad export failed:\n%s", e.what());
  }
}

void puzzleCadExport_c::cb_Close(void) { hide(); }
