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
#ifndef __MOVEMENT_BROWSER_H__
#define __MOVEMENT_BROWSER_H__

#include "Layouter.h"
#include "../lib/disassemblernode.h"
#include "../lib/solver_config.h"

#include <FL/Fl_Tree.H>

class LView3dGroup;
class LFlatButton_c;

class assembly_c;
class problem_c;

struct nodeData_s;

/* layoutable tree browser */
class LTreeBrowser : public Fl_Tree, public layoutable_c {

  public:

    LTreeBrowser(int x, int y, int w, int h) : Fl_Tree(0, 0, 20, 100), layoutable_c(x, y, w, h) {}

    virtual void getMinSize(int *width, int *height) const {
      *width = 20;
      *height = 100;
    }
};


class movementBrowser_c : public LFl_Double_Window {

  private:

    LView3dGroup * view3d;
    LTreeBrowser * tree;

    /* a few Buttons */
    LFlatButton_c * analyzeNode;
    LFlatButton_c * analyzeNextLevels;
    LFlatButton_c * addMovement;
    LFlatButton_c * pruneTree;
    LFlatButton_c * stepBack;

    problem_c * puz;
    const solverSettings_t settings;

    /* this vector contains all the nodes that have been created
     * as we can not delete them we save them in here and remove
     * them updon window closing
     */
    std::vector<nodeData_s*> nodes;

    Fl_Tree_Item * addNode(Fl_Tree_Item *nd, disassemblerNodePtr mv);

  public:

    movementBrowser_c(problem_c * puz, unsigned int solNum, const solverSettings_t & settings);
    ~movementBrowser_c();


    /* callback functions */
    void cb_NodeChange(void);
    void cb_NodeAnalyze(unsigned int level);
    void cb_AddMovement(void);
    void addSpecificMovement(unsigned int piece, int x, int y, int z);
    void selectSpecificMovement(unsigned int piece, int x, int y, int z);
    void cb_StepBack(void);
    void cb_Prune(void);
    void cb_3dClick(void);
};

#endif
