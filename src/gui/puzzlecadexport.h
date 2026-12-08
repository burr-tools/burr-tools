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
#ifndef __PUZZLECAD_EXPORT_H__
#define __PUZZLECAD_EXPORT_H__

#include "Layouter.h"

#include "../lib/puzzlecad.h"

#include <string>

class puzzle_c;

class puzzleCadExport_c : public LFl_Double_Window {

  private:

    const puzzle_c * puzzle;
    std::string sourceName;
    std::string exportDir;
    bool isRhombic;

    LFl_Choice * ModeChoice = nullptr;
    LFl_Choice * ProblemChoice = nullptr;
    LFl_Choice * ShapeChoice = nullptr;
    LFl_Check_Button * IncludeDuplicates = nullptr;

    LFl_Check_Button * AutoScale = nullptr;
    LFl_Input * ScaleInput = nullptr;
    LFl_Input * InsetInput = nullptr;
    LFl_Input * BevelInput = nullptr;
    LFl_Box * ModelNote = nullptr;
    LFl_Check_Button * AutoLayout = nullptr;
    LFl_Check_Button * UnitBeveled = nullptr;
    LFl_Check_Button * DetachedJoints = nullptr;

    LFl_Input * Fname = nullptr;
    LFl_Input * Pname = nullptr;

    puzzlecadOptions_t buildOptions(bool & ok, std::string & error) const;
    void updateControls(void);
    void updateModelNote(void);

  public:

    puzzleCadExport_c(const puzzle_c * p, const std::string & puzzleFile,
                      unsigned int currentProblem, unsigned int currentShape);

    void cb_ModeChanged(void);
    void cb_AutoScaleChanged(void);
    void cb_ParamChanged(void);
    void cb_ChooseDir(void);
    void cb_Export(void);
    void cb_Close(void);
};

#endif
