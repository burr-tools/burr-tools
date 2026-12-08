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

#include "gridtypegui.h"

#include "guigridtype.h"
#include "Layouter.h"

#include "../lib/gridtype.h"
#include "../uicore/cylinderform.h"

#include <algorithm>
#include <FL/Fl_Browser_.H>
#include <FL/Fl_Image.H>
#include <FL/fl_ask.H>

#include <stdlib.h>

gridTypeGui_0_c::gridTypeGui_0_c(int x, int y, int w, int h, gridType_c * /*gt*/) {

  new LFl_Box("In a distant future there might be parameters\n"
      "to stretch and shear the cube into a parallelepiped\n"
      "but not right now!!", x, y, w, h);

  end();
}

gridTypeGui_2_c::gridTypeGui_2_c(int x, int y, int w, int h, gridType_c * /*gt*/) {

  new LFl_Box("There are no parameters for this space grid!\n"
      "This space grid has no disassembler", x, y, w, h);

  end();
}

gridTypeGui_lattice_c::gridTypeGui_lattice_c(int x, int y, int w, int h, gridType_c * /*gt*/) {

  new LFl_Box("There are no parameters for this space grid!", x, y, w, h);

  end();
}

static void cb_cylinderChanged_stub(Fl_Widget * /*o*/, void * v) { ((gridTypeGui_cylinder_c*)v)->cb_changed(false); }
static void cb_cylinderRings_stub(Fl_Widget * /*o*/, void * v) { ((gridTypeGui_cylinder_c*)v)->cb_changed(true); }

static const char * const cylinderHelp = "From the inside of the first ring to the\noutside of the last, in layer heights,\nwith a decimal point (1.5, not 1,5).\n0 fills the middle. The solver does use them:\nthey decide what can be pushed out sideways.";

gridTypeGui_cylinder_c::gridTypeGui_cylinder_c(int /*x*/, int /*y*/, int /*w*/, int /*h*/, gridType_c * gt) {

  const cylinderGrid_t & g = gt->cylinder();

  new LFl_Box("Sectors", 0, 0);
  sectors = new LFl_Int_Input(1, 0);
  sectors->value(std::to_string(g.sectors).c_str());
  new LFl_Box("Rings", 0, 1);
  rings = new LFl_Int_Input(1, 1);
  rings->value(std::to_string(g.rings()).c_str());
  new LFl_Box("Radii", 0, 2);
  radii = new LFl_Input(1, 2);
  radii->value(btui::radiiText(g.radii).c_str());
  radii->weight(1, 0);
  message = new LFl_Box(cylinderHelp, 0, 3, 2, 1);

  /* the rings rewrite the radii, so only once their count is entered:
   * typing 13 would pass through 1 */
  for (Fl_Input * i : { (Fl_Input *)sectors, (Fl_Input *)rings, (Fl_Input *)radii }) {
    i->when(i == rings ? FL_WHEN_RELEASE | FL_WHEN_ENTER_KEY : FL_WHEN_CHANGED);
    i->callback(i == rings ? cb_cylinderRings_stub : cb_cylinderChanged_stub, this);
  }

  end();
}

void gridTypeGui_cylinder_c::cb_changed(bool ringsChanged) {
  if (ringsChanged) {
    // nothing while the field is empty; a count out of range is clamped, in the field too
    if (const int n = atoi(rings->value()); n > 0) {
      const unsigned int k = std::min((unsigned int)n, cylinderGrid_t::maxRings);
      rings->value(std::to_string(k).c_str());
      radii->value(btui::radiiText(btui::withRings(btui::parseRadii(radii->value()), k)).c_str());
    }
  } else if (const size_t n = btui::parseRadii(radii->value()).size(); n > 1) {
    rings->value(std::to_string(n - 1).c_str());
  }
  const std::string p = problem();
  message->copy_label(p.empty() ? cylinderHelp : p.c_str());
  redraw();
}

std::string gridTypeGui_cylinder_c::problem(void) const {
  cylinderGrid_t g;
  return btui::readCylinder(atoi(sectors->value()), radii->value(), g);
}

std::unique_ptr<gridType_c> gridTypeGui_cylinder_c::entered(void) const {
  // the default one when the window was closed with entries that are none
  cylinderGrid_t g;
  btui::readCylinder(atoi(sectors->value()), radii->value(), g);
  return std::make_unique<gridType_c>(g);
}

class gridTypeInfos_c {
  public:

    std::unique_ptr<gridType_c> gt;
    std::unique_ptr<guiGridType_c> ggt;
    LFl_Radio_Button * btn{nullptr};
    gridTypeGui_c * gui{nullptr};

    gridTypeInfos_c(std::unique_ptr<gridType_c> g) : gt(std::move(g)), ggt(std::make_unique<guiGridType_c>(gt.get())) {}
};

static void cb_WindowButton_stub(Fl_Widget * /*o*/, void *v) { ((Fl_Double_Window*)(v))->hide(); }

gridTypeParameterWindow_c::gridTypeParameterWindow_c(guiGridType_c * ggt) : LFl_Double_Window(false) {
  label("Set parameters for grid type");

  ggt->getConfigurationDialog(0, 0, 1, 1);

  LFl_Button * b = new LFl_Button("Close", 0, 1);
  b->pitch(7);
  b->callback(cb_WindowButton_stub, this);
}

static void cb_gridTypeSelectorSelect_stub(Fl_Widget * /*o*/, void *v) { ((gridTypeSelectorWindow_c*)(v))->select_cb(); }
void gridTypeSelectorWindow_c::select_cb(void) {
  for (unsigned int i = 0; i < gti.size(); i++) {
    if (gti[i]->btn->value()) {

      gti[current]->gui->hide();
      current = i;
      gti[current]->gui->show();

    }
  }
}

static void cb_gridTypeSelectorOk_stub(Fl_Widget * /*o*/, void *v) { ((gridTypeSelectorWindow_c*)(v))->ok_cb(); }
void gridTypeSelectorWindow_c::ok_cb(void) {
  const std::string p = gti[current]->gui->problem();
  if (p.empty())
    hide();
  else
    fl_message("%s", p.c_str());
}

gridTypeSelectorWindow_c::gridTypeSelectorWindow_c(void) : LFl_Double_Window(false) {

  /* for each grid type available we need to create an instance
   * here and put it into a gridtypeinfo class and into the
   * vector. This vector will be later on the one
   * with all required information
   */
  for (int i = 0; i < gridType_c::GT_NUM_GRIDS; i++)
    if (gridType_c::offeredForNewPuzzles(gridType_c::gridType(i)))
      gti.push_back(std::make_unique<gridTypeInfos_c>(std::make_unique<gridType_c>(gridType_c::gridType(i))));

  /* from here on the code should not need changes when new grid types are added */

  label("Select space grid");

  LFl_Frame *fr;

  /* first the selector for all grid types */
  {
    fr = new LFl_Frame(0, 0, 1, 2);

    for (unsigned int i = 0; i < gti.size(); i++) {
      gti[i]->btn = new LFl_Radio_Button(gti[i]->ggt->getName(), 0, i);
      gti[i]->btn->callback(cb_gridTypeSelectorSelect_stub, this);
      if (i == 0)
        gti[i]->btn->set();
    }

    (new LFl_Box(0, gti.size()))->weight(0, 100);

    fr->end();
  }

  (new LFl_Box("Attention: Concrete values within the\n"
      "parameters are never evaluated, the solver only\n"
      "cares for equal and not equal. So if you want something\n"
      "that is twice as high as wide, assemble is out of\n"
      "several unit pieces.", 1, 0))->pitch(7);

  /* now all the parameter boxes, only the first one is visible, the others are hidden for now */
  {
    fr = new LFl_Frame(1, 1);

    for (unsigned int i = 0; i < gti.size(); i++) {
      gti[i]->gui = gti[i]->ggt->getConfigurationDialog(0, 0, 1, 1);

      if (i != 0)
        gti[i]->gui->hide();
    }

    fr->end();
  }

  /* finally the 3D view that contains exactly one voxel */


  /* now the buttons */
  {
    layouter_c * l = new layouter_c(0, 2, 3, 1);

    LFl_Button * b = new LFl_Button("OK", 0, 0);
    b->pitch(7);
    b->callback(cb_gridTypeSelectorOk_stub, this);

    l->end();
  }

  current = 0;
}

gridTypeSelectorWindow_c::~gridTypeSelectorWindow_c(void) = default;

std::unique_ptr<gridType_c> gridTypeSelectorWindow_c::getGridType(void) {
  if (auto g = gti[current]->gui->entered()) return g;
  return std::move(gti[current]->gt);
}

