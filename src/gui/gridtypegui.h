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

#ifndef __GRID_TYPE_GUI_H__
#define __GRID_TYPE_GUI_H__

#include "Layouter.h"

#include <memory>
#include <string>
#include <vector>

class gridType_c;
class guiGridType_c;

/* this is a fltk group that contains all elements to change the
 * parameters that a certain gridtype can have
 *
 * in fact this is only the base class, for each gridtype there will be
 * an inherited class that contains the elements
 */
class gridTypeGui_c : public layouter_c {

  public:

    /* why no puzzle can be made with the entered parameters, empty if one can */
    virtual std::string problem(void) const { return {}; }

    /* the grid with the entered parameters, nullptr if the grid has none */
    virtual std::unique_ptr<gridType_c> entered(void) const { return nullptr; }
};

/* the required elements for the brick grid type */
class gridTypeGui_0_c : public gridTypeGui_c {

  public:

    gridTypeGui_0_c(int x, int y, int w, int h, gridType_c * gt);
};

class gridTypeGui_2_c : public gridTypeGui_c {

  public:

    gridTypeGui_2_c(int x, int y, int w, int h, gridType_c * gt);
};

/* the described grids (NG's): no parameters */
class gridTypeGui_lattice_c : public gridTypeGui_c {

  public:

    gridTypeGui_lattice_c(int x, int y, int w, int h, gridType_c * gt);
};

/* the cylinders: sectors, rings and radii */
class gridTypeGui_cylinder_c : public gridTypeGui_c {

  LFl_Int_Input * sectors;
  LFl_Int_Input * rings;
  LFl_Input * radii;
  LFl_Box * message;

  public:

    gridTypeGui_cylinder_c(int x, int y, int w, int h, gridType_c * gt);

    std::string problem(void) const override;
    std::unique_ptr<gridType_c> entered(void) const override;

    void cb_changed(bool ringsChanged);
};

/* this window allows you to edit the parameters of one
 * grid type
 */
class gridTypeParameterWindow_c : public LFl_Double_Window {

  public:

    /* creates the parameter window for the given gui grid type */
    gridTypeParameterWindow_c(guiGridType_c * ggt);
};

/* this class is used in the window below to hold all data necessary
 * for one grid type
 */
class gridTypeInfos_c;

/* this window allows you to select the grid type and
 * the parameters for the selected type
 */

class gridTypeSelectorWindow_c : public LFl_Double_Window {

  private:

    std::vector<std::unique_ptr<gridTypeInfos_c>> gti;

    /* currently selected grid type from the vector above */
    unsigned int current;

  public:

    gridTypeSelectorWindow_c(void);
    ~gridTypeSelectorWindow_c(void);

    /* after the window has been close you can get the created grid type with this function
     */
    std::unique_ptr<gridType_c> getGridType(void);


    void select_cb(void);
    void ok_cb(void);
};

#endif
