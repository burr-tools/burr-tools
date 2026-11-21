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

#include "tooltabs.h"

#include "../lib/puzzle.h"
#include "../lib/voxel.h"
#include "../lib/gridtype.h"
#include "../lib/latticegridinfo.h"
#include "../lib/symmetries.h"
#include "../lib/voxel_lattice.h"
#include "WindowWidgets.h"
#include "guigridtype.h"
#include <stdlib.h>
#include <math.h>

#include <functional>
#include <memory>
#include <string>

#include "FL/fl_ask.H"
#include "FL/Fl.H"

// the transform group
class TransformButtons : public layouter_c {

  pixmapList_c pm;

public:

  /* type 0 = bricks
   * type 1 = triangles
   * type 2 = spheres
   */
  TransformButtons(int x, int y, int w, int h, int type);

  void cb_Press(long button) { do_callback(this, button); }
  void cb_Preview(long button, bool on);
};

class ToolsButtons : public layouter_c {

  pixmapList_c pm;

public:

  ToolsButtons(int x, int y, int w, int h);

  void cb_Press(long button) { do_callback(this, button); }
};

class SizeButtons : public layouter_c {

  pixmapList_c pm;

public:

  SizeButtons(int x, int y, int w, int h, bool addScale);

  void cb_Press(long button) { do_callback(this, button); }
};

// the change size group
class ChangeSize : public layouter_c {

  LFl_Roller* SizeX;
  LFl_Roller* SizeY;
  LFl_Roller* SizeZ;

  Fl_Int_Input* SizeOutX;
  Fl_Int_Input* SizeOutY;
  Fl_Int_Input* SizeOutZ;

  Fl_Check_Button * ConnectX;
  Fl_Check_Button * ConnectY;
  Fl_Check_Button * ConnectZ;

  void calcNewSizes(int ox, int oy, int oz, int *nx, int *ny, int *nz);

public:

  ChangeSize(int x, int y, int w, int h);

  void cb_roll(void);
  void cb_input(void);

  int getX(void) const { return (int)SizeX->value(); }
  int getY(void) const { return (int)SizeY->value(); }
  int getZ(void) const { return (int)SizeZ->value(); }

  void setXYZ(long x, long y, long z);
};


#define SZ_BUTTON_Y 20
#define SZ_BUTTON2_Y 25
#define LABEL_FONT_SIZE 12

static void cb_TransformButtons_stub(Fl_Widget* o, long v) { static_cast<TransformButtons*>(o->parent()->parent())->cb_Press(v); }

void TransformButtons::cb_Preview(long button, bool on) {
  Fl_Widget *p = parent();
  while (p) {
    ToolTab *tab = dynamic_cast<ToolTab*>(p);
    if (tab) {
      tab->previewTransform(button, on);
      return;
    }
    p = p->parent();
  }
}

class TransformPreviewButton : public LFlatButton_c {

  TransformButtons *owner;
  long task;

public:

  TransformPreviewButton(int x, int y, int w, int h, Fl_Image *img, Fl_Image *inact, const char *tt, TransformButtons *o, long t)
    : LFlatButton_c(x, y, w, h, img, inact, tt, cb_TransformButtons_stub, t), owner(o), task(t) {}

  TransformPreviewButton(int x, int y, int w, int h, const char *txt, const char *tt, TransformButtons *o, long t)
    : LFlatButton_c(x, y, w, h, txt, tt, cb_TransformButtons_stub, t), owner(o), task(t) {}

  int handle(int event) {
    if (active()) {
      if (event == FL_ENTER)
        owner->cb_Preview(task, true);
      else if (event == FL_LEAVE)
        owner->cb_Preview(task, false);
    }
    return LFlatButton_c::handle(event);
  }
};

TransformButtons::TransformButtons(int x, int y, int w, int h, int type) : layouter_c(x, y, w, h) {

  label("Transform");

  (new LFl_Box(0, 0, 1, 1))->weight(1, 1);
  (new LFl_Box(0, 8, 1, 1))->weight(1, 1);
  (new LFl_Box(8, 0, 1, 1))->weight(1, 1);
  (new LFl_Box(8, 8, 1, 1))->weight(1, 1);

  (new LFl_Box("Flip",   1, 1, 1, 1))->labelsize(LABEL_FONT_SIZE);
  (new LFl_Box("Nudge",  3, 1, 2, 1))->labelsize(LABEL_FONT_SIZE);
  (new LFl_Box("Rotate", 6, 1, 2, 1))->labelsize(LABEL_FONT_SIZE);

  layouter_c * o = new layouter_c(1, 3, 1, 1);

  new TransformPreviewButton(0, 0, 1, 1, pm.get(Transform_Color_Flip_X_xpm)        , pm.get(Transform_Disabled_Flip_X_xpm)        ,
      " Flip along Y-Z Plane ",              this, 12);
  new TransformPreviewButton(0, 1, 1, 1, pm.get(Transform_Color_Flip_Y_xpm)        , pm.get(Transform_Disabled_Flip_Y_xpm)        ,
      " Flip along X-Z Plane ",              this, 13);
  new TransformPreviewButton(0, 2, 1, 1, pm.get(Transform_Color_Flip_Z_xpm)        , pm.get(Transform_Disabled_Flip_Z_xpm)        ,
      " Flip along X-Y Plane ",              this, 14);

  o->end();

  o = new layouter_c(3, 3, 1, 1);

  if (type == 0) {
    new TransformPreviewButton(0, 0, 1, 1, pm.get(Transform_Color_Nudge_X_Left_xpm)  , pm.get(Transform_Disabled_Nudge_X_Left_xpm)  ,
        " Shift down along X ",                this,  1);
    new TransformPreviewButton(1, 0, 1, 1, pm.get(Transform_Color_Nudge_X_Right_xpm) , pm.get(Transform_Disabled_Nudge_X_Right_xpm) ,
        " Shift up along X ",                  this,  0);
    new TransformPreviewButton(0, 1, 1, 1, pm.get(Transform_Color_Nudge_Y_Left_xpm)  , pm.get(Transform_Disabled_Nudge_Y_Left_xpm)  ,
        " Shift down along Y ",                this,  3);
    new TransformPreviewButton(1, 1, 1, 1, pm.get(Transform_Color_Nudge_Y_Right_xpm) , pm.get(Transform_Disabled_Nudge_Y_Right_xpm) ,
        " Shift up along Y ",                  this,  2);
    new TransformPreviewButton(0, 2, 1, 1, pm.get(Transform_Color_Nudge_Z_Left_xpm)  , pm.get(Transform_Disabled_Nudge_Z_Left_xpm)  ,
        " Shift down along Z ",                this,  5);
    new TransformPreviewButton(1, 2, 1, 1, pm.get(Transform_Color_Nudge_Z_Right_xpm) , pm.get(Transform_Disabled_Nudge_Z_Right_xpm) ,
        " Shift up along Z ",                  this,  4);

  } else if (type == 1) {

    new TransformPreviewButton(0, 0, 1, 1, "@7->",
        " Shift up left along XY plane ",  this,  1);
    new TransformPreviewButton(1, 0, 1, 1, "@9->",
        " Shift up right along XY plane ", this,  0);
    new TransformPreviewButton(0, 1, 1, 1, "@4->",
        " Shift left along X ",            this,  3);
    new TransformPreviewButton(1, 1, 1, 1, "@6->",
        " Shift right along X ",           this,  2);
    new TransformPreviewButton(0, 2, 1, 1, "@1->",
        " Shift down left XY plane ",      this,  28);
    new TransformPreviewButton(1, 2, 1, 1, "@3->",
        " Shift down right XY plane ",     this,  27);

    new TransformPreviewButton(0, 3, 1, 1, pm.get(Transform_Color_Nudge_Z_Left_xpm)  , pm.get(Transform_Disabled_Nudge_Z_Left_xpm)  ,
        " Shift down along Z ",            this,  5);
    new TransformPreviewButton(1, 3, 1, 1, pm.get(Transform_Color_Nudge_Z_Right_xpm) , pm.get(Transform_Disabled_Nudge_Z_Right_xpm) ,
        " Shift up along Z ",              this,  4);

  } else if (type == 2) {

    new TransformPreviewButton(0, 0, 1, 1, "u @6->",
        " Shift up along Z and right along X ",this,  0);
    new TransformPreviewButton(1, 0, 1, 1, "u @8->",
        " Shift up along Z and up along Y ",   this,  1);
    new TransformPreviewButton(2, 0, 1, 1, "u @4->",
        " Shift up along Z and left along X ", this,  2);
    new TransformPreviewButton(3, 0, 1, 1, "u @2->",
        " Shift up along Z and down along Y ", this,  3);

    new TransformPreviewButton(0, 1, 1, 1, "@9->",
        " Shift up right along XY plane ",     this,  4);
    new TransformPreviewButton(1, 1, 1, 1, "@7->",
        " Shift up left along XY plane ",      this,  5);
    new TransformPreviewButton(2, 1, 1, 1, "@1->",
        " Shift down left along XY plane ",    this,  27);
    new TransformPreviewButton(3, 1, 1, 1, "@3->",
        " Shift down right along XY plane ",   this,  28);


    new TransformPreviewButton(0, 2, 1, 1, "d @6->",
        " Shift down along Z and right along X ", this, 29);
    new TransformPreviewButton(1, 2, 1, 1, "d @8->",
        " Shift down along Z and up along Y ",    this, 30);
    new TransformPreviewButton(2, 2, 1, 1, "d @4->",
        " Shift down along Z and left along X ",  this, 31);
    new TransformPreviewButton(3, 2, 1, 1, "d @2->",
        " Shift down along Z and down along Y ",  this, 32);

  }

  o->end();

  o = new layouter_c(6, 3, 1, 1);

  if (type == 1) {

    new TransformPreviewButton(6, 0, 2, 1, pm.get(Transform_Color_Rotate_X_Left_xpm) , pm.get(Transform_Disabled_Rotate_X_Left_xpm) ,
        " Rotate 180° along X-Axis ",     this,  6);
    new TransformPreviewButton(6, 1, 2, 1, pm.get(Transform_Color_Rotate_Y_Left_xpm) , pm.get(Transform_Disabled_Rotate_Y_Left_xpm) ,
        " Rotate 180° along Y-Axis ",     this,  9);
    new TransformPreviewButton(6, 2, 1, 1, pm.get(Transform_Color_Rotate_Z_Left_xpm) , pm.get(Transform_Disabled_Rotate_Z_Left_xpm) ,
        " Rotate 60° clockwise along Z-Axis ",     this, 10);
    new TransformPreviewButton(7, 2, 1, 1, pm.get(Transform_Color_Rotate_Z_Right_xpm), pm.get(Transform_Disabled_Rotate_Z_Right_xpm),
        " Rotate 60° anticlockwise along Z-Axis ", this, 11);

  } else {

    new TransformPreviewButton(6, 0, 1, 1, pm.get(Transform_Color_Rotate_X_Left_xpm) , pm.get(Transform_Disabled_Rotate_X_Left_xpm) ,
        " Rotate 90° clockwise along X-Axis ",     this,  6);
    new TransformPreviewButton(7, 0, 1, 1, pm.get(Transform_Color_Rotate_X_Right_xpm), pm.get(Transform_Disabled_Rotate_X_Right_xpm),
        " Rotate 90° anticlockwise along X-Axis ", this,  7);
    new TransformPreviewButton(6, 1, 1, 1, pm.get(Transform_Color_Rotate_Y_Left_xpm) , pm.get(Transform_Disabled_Rotate_Y_Left_xpm) ,
        " Rotate 90° clockwise along Y-Axis ",     this,  9);
    new TransformPreviewButton(7, 1, 1, 1, pm.get(Transform_Color_Rotate_Y_Right_xpm), pm.get(Transform_Disabled_Rotate_Y_Right_xpm),
        " Rotate 90° anticlockwise along Y-Axis ", this,  8);
    new TransformPreviewButton(6, 2, 1, 1, pm.get(Transform_Color_Rotate_Z_Left_xpm) , pm.get(Transform_Disabled_Rotate_Z_Left_xpm) ,
        " Rotate 90° clockwise along Z-Axis ",     this, 10);
    new TransformPreviewButton(7, 2, 1, 1, pm.get(Transform_Color_Rotate_Z_Right_xpm), pm.get(Transform_Disabled_Rotate_Z_Right_xpm),
        " Rotate 90° anticlockwise along Z-Axis ", this, 11);
  }

  o->end();

  (new LFl_Box(0, 2, 1, 1))->setMinimumSize(0, 5);

  (new LFl_Box(2, 0, 1, 1))->setMinimumSize(5, 0);
  (new LFl_Box(5, 0, 1, 1))->setMinimumSize(5, 0);

  end();
}


static void cb_ToolsButtons_stub(Fl_Widget* o, long v) { static_cast<ToolsButtons*>(o->parent())->cb_Press(v); }

ToolsButtons::ToolsButtons(int x, int y, int w, int h) : layouter_c(x, y, w, h) {

  label("Tools");

  (new LFl_Box(0, 0, 1, 1))->weight(1, 1);
  (new LFl_Box(0, 8, 1, 1))->weight(1, 1);
  (new LFl_Box(9, 0, 1, 1))->weight(1, 1);
  (new LFl_Box(9, 8, 1, 1))->weight(1, 1);

  (new LFl_Box("Constrain", 3, 1, 2, 1))->labelsize(LABEL_FONT_SIZE);

  new LFlatButton_c(3, 3, 1, 1, pm.get(InOut_Color_Fixed_In_xpm), pm.get(InOut_Disabled_Fixed_In_xpm),
      " Make inside fixed ", cb_ToolsButtons_stub, 16);
  new LFlatButton_c(3, 5, 1, 1, pm.get(InOut_Color_Variable_In_xpm), pm.get(InOut_Disabled_Variable_In_xpm),
      " Make inside variable ", cb_ToolsButtons_stub, 18);
  new LFlatButton_c(3, 7, 1, 1, pm.get(InOut_Color_RemoveColor_In_xpm), pm.get(InOut_Disabled_RemoveColor_In_xpm),
      " Remove Colours from inside voxels ", cb_ToolsButtons_stub, 20);

  new LFlatButton_c(4, 3, 1, 1, pm.get(InOut_Color_Fixed_Out_xpm), pm.get(InOut_Disabled_Fixed_Out_xpm),
      " Make outside fixed ", cb_ToolsButtons_stub, 17);
  new LFlatButton_c(4, 5, 1, 1, pm.get(InOut_Color_Variable_Out_xpm), pm.get(InOut_Disabled_Variable_Out_xpm),
      " Make outside variable ", cb_ToolsButtons_stub, 19);
  new LFlatButton_c(4, 7, 1, 1, pm.get(InOut_Color_RemoveColor_Out_xpm), pm.get(InOut_Disabled_RemoveColor_Out_xpm),
      " Remove Colours from outside voxels ", cb_ToolsButtons_stub, 21);

  (new LFl_Box(0, 2, 1, 1))->setMinimumSize(0, 5);
  (new LFl_Box(0, 4, 1, 1))->setMinimumSize(0, 5);
  (new LFl_Box(0, 6, 1, 1))->setMinimumSize(0, 5);

  (new LFl_Box(7, 3, 1, 1))->setMinimumSize(5, 0);
  new LFlatButton_c(8, 3, 1, 1, "Fill Holes", "", cb_ToolsButtons_stub, 40);
  new LFlatButton_c(8, 5, 1, 1, "Grid Scale", "", cb_ToolsButtons_stub, 41);

  end();
}


static void cb_SizeButtons_stub(Fl_Widget* o, long v) { static_cast<SizeButtons*>(o->parent())->cb_Press(v); }

SizeButtons::SizeButtons(int x, int y, int w, int h, bool addScale) : layouter_c(x, y, w, h) {

  (new LFl_Box(0, 0, 1, 1))->weight(1, 1);
  (new LFl_Box(0, 8, 1, 1))->weight(1, 1);

  (new LFl_Box("Grid", 0, 1, 1, 1))->labelsize(LABEL_FONT_SIZE);

  new LFlatButton_c(0, 3, 1, 1, pm.get(Grid_Color_Minimize_xpm), pm.get(Grid_Disabled_Minimize_xpm),
      " Minimize size of grid ", cb_SizeButtons_stub, 15);
  new LFlatButton_c(0, 5, 1, 1, pm.get(Grid_Color_Center_xpm), pm.get(Grid_Disabled_Center_xpm),
      " Centre shape inside the grid ", cb_SizeButtons_stub, 25);
  new LFlatButton_c(0, 7, 1, 1, pm.get(Grid_Color_Origin_xpm), pm.get(Grid_Disabled_Origin_xpm),
      " Move shape to origin of grid ", cb_SizeButtons_stub, 24);


  if (addScale) {
    (new LFl_Box("Shape", 2, 1, 1, 1))->labelsize(LABEL_FONT_SIZE);

    new LFlatButton_c(2, 3, 1, 1, pm.get(Rescale_Color_X1_xpm), pm.get(Rescale_Disabled_X1_xpm),
        " Try to minimize size of shape ", cb_SizeButtons_stub, 26);
    new LFlatButton_c(2, 5, 1, 1, pm.get(Rescale_Color_X2_xpm), pm.get(Rescale_Disabled_X2_xpm),
        " Double size of shape ", cb_SizeButtons_stub, 22);
    new LFlatButton_c(2, 7, 1, 1, pm.get(Rescale_Color_X3_xpm), pm.get(Rescale_Disabled_X3_xpm),
        " Triple size of shape ", cb_SizeButtons_stub, 23);
  }

  (new LFl_Box(0, 4, 1, 1))->setMinimumSize(0, 5);
  (new LFl_Box(0, 6, 1, 1))->setMinimumSize(0, 5);

  end();
}

static void cb_ChangeSize_stub(Fl_Widget* o, long /*v*/) { static_cast<ChangeSize*>(o->parent())->cb_roll(); }
static void cb_InputSize_stub(Fl_Widget* o, long /*v*/) { static_cast<ChangeSize*>(o->parent())->cb_input(); }

void ChangeSize::cb_roll(void) {

  int ox, oy, oz, nx, ny, nz;

  ox = atoi(SizeOutX->value());
  nx = (int)SizeX->value();
  oy = atoi(SizeOutY->value());
  ny = (int)SizeY->value();
  oz = atoi(SizeOutZ->value());
  nz = (int)SizeZ->value();

  calcNewSizes(ox, oy, oz, &nx, &ny, &nz);

  char num[20];

  snprintf(num, 20, "%i", nx); SizeOutX->value(num);
  snprintf(num, 20, "%i", ny); SizeOutY->value(num);
  snprintf(num, 20, "%i", nz); SizeOutZ->value(num);
  SizeX->value(nx);
  SizeY->value(ny);
  SizeZ->value(nz);

  do_callback();
}

void ChangeSize::cb_input(void) {
  int ox, oy, oz, nx, ny, nz;

  ox = (int)SizeX->value();
  nx = atoi(SizeOutX->value());
  oy = (int)SizeY->value();
  ny = atoi(SizeOutY->value());
  oz = (int)SizeZ->value();
  nz = atoi(SizeOutZ->value());

  calcNewSizes(ox, oy, oz, &nx, &ny, &nz);

  char num[20];

  snprintf(num, 20, "%i", nx); SizeOutX->value(num);
  snprintf(num, 20, "%i", ny); SizeOutY->value(num);
  snprintf(num, 20, "%i", nz); SizeOutZ->value(num);
  SizeX->value(nx);
  SizeY->value(ny);
  SizeZ->value(nz);

  // seems like the Rollers don't callback, when value is set
  do_callback();
}

void ChangeSize::calcNewSizes(int ox, int oy, int oz, int *nx, int *ny, int *nz) {
  int dx = *nx - ox;
  int dy = *ny - oy;
  int dz = *nz - oz;

  if (dx != 0 && ConnectX->value()) {
    if (ConnectY->value()) dy = dx;
    if (ConnectZ->value()) dz = dx;
  }

  if (dy != 0 && ConnectY->value()) {
    if (ConnectX->value()) dx = dy;
    if (ConnectZ->value()) dz = dy;
  }

  if (dz != 0 && ConnectZ->value()) {
    if (ConnectX->value()) dx = dz;
    if (ConnectY->value()) dy = dz;
  }

  *nx = ox + dx;
  *ny = oy + dy;
  *nz = oz + dz;

  if (*nx < 1) *nx = 1;
  if (*ny < 1) *ny = 1;
  if (*nz < 1) *nz = 1;

  if (*nx > 1000) *nx = 1000;
  if (*ny > 1000) *ny = 1000;
  if (*nz > 1000) *nz = 1000;
}

ChangeSize::ChangeSize(int x, int y, int w, int h) : layouter_c(x, y, w, h) {

  tooltip(" Change size of space ");

  (new LFl_Box(0, 2, 1, 1))->setMinimumSize(0, 5);
  (new LFl_Box(0, 4, 1, 1))->setMinimumSize(0, 5);
  (new LFl_Box(4, 1, 1, 1))->setMinimumSize(5, 0);
  (new LFl_Box(2, 1, 1, 1))->setMinimumSize(5, 0);

  (new LFl_Box(2, 0, 1, 1))->weight(0, 1);
  (new LFl_Box(2, 6, 1, 1))->weight(0, 1);

  SizeX = new LFl_Roller(5, 1, 1, 1);
  SizeX->type(1);
  SizeX->minimum(1);
  SizeX->maximum(1000);
  SizeX->step(0.25);
  SizeX->callback(cb_ChangeSize_stub, 0l);
  SizeX->clear_visible_focus();
  SizeX->weight(1, 0);

  SizeY = new LFl_Roller(5, 3, 1, 1);
  SizeY->type(1);
  SizeY->minimum(1);
  SizeY->maximum(1000);
  SizeY->step(0.25);
  SizeY->callback(cb_ChangeSize_stub, 1l);
  SizeY->clear_visible_focus();

  SizeZ = new LFl_Roller(5, 5, 1, 1);
  SizeZ->type(1);
  SizeZ->minimum(1);
  SizeZ->maximum(1000);
  SizeZ->step(0.25);
  SizeZ->callback(cb_ChangeSize_stub, 2l);
  SizeZ->clear_visible_focus();

  SizeOutX = new LFl_Int_Input(3, 1, 1, 1);
  SizeOutX->callback(cb_InputSize_stub, 0l);
  SizeOutX->when(FL_WHEN_RELEASE | FL_WHEN_ENTER_KEY);

  SizeOutY = new LFl_Int_Input(3, 3, 1, 1);
  SizeOutY->callback(cb_InputSize_stub, 1l);
  SizeOutY->when(FL_WHEN_RELEASE | FL_WHEN_ENTER_KEY);

  SizeOutZ = new LFl_Int_Input(3, 5, 1, 1);
  SizeOutZ->callback(cb_InputSize_stub, 2l);
  SizeOutZ->when(FL_WHEN_RELEASE | FL_WHEN_ENTER_KEY);

  (new LFl_Box("X", 1, 1, 1, 1))->labelcolor(fl_rgb_color(255, 0, 0));
  (new LFl_Box("Y", 1, 3, 1, 1))->labelcolor(fl_rgb_color(0, 128, 0));
  (new LFl_Box("Z", 1, 5, 1, 1))->labelcolor(fl_rgb_color(0, 0, 255));

  ConnectX = new LFl_Check_Button(" ", 6, 1, 1, 1);
  ConnectY = new LFl_Check_Button(" ", 6, 3, 1, 1);
  ConnectZ = new LFl_Check_Button(" ", 6, 5, 1, 1);

  ConnectX->tooltip(" Link the sizes together so that a change will be done to the other sizes as well ");
  ConnectY->tooltip(" Link the sizes together so that a change will be done to the other sizes as well ");
  ConnectZ->tooltip(" Link the sizes together so that a change will be done to the other sizes as well ");

  ConnectX->clear_visible_focus();
  ConnectY->clear_visible_focus();
  ConnectZ->clear_visible_focus();

  end();
}

void ChangeSize::setXYZ(long x, long y, long z) {
  SizeX->value(x);
  SizeY->value(y);
  SizeZ->value(z);

  char num[20];

  snprintf(num, 20, "%li", x); SizeOutX->value(num);
  snprintf(num, 20, "%li", y); SizeOutY->value(num);
  snprintf(num, 20, "%li", z); SizeOutZ->value(num);
}


static void resizeSpace(bool toAll, const ChangeSize *changeSize, puzzle_c * puzzle, unsigned int shape, unsigned int factor = 1) {

  if (toAll) {

    int dx, dy, dz;

    dx = factor*changeSize->getX() - puzzle->getShape(shape)->getX();
    dy = factor*changeSize->getY() - puzzle->getShape(shape)->getY();
    dz = factor*changeSize->getZ() - puzzle->getShape(shape)->getZ();

    if (dx < 0) dx = 0;
    if (dy < 0) dy = 0;
    if (dz < 0) dz = 0;

    for (unsigned int s = 0; s < puzzle->getNumberOfShapes(); s++) {
      int nx = puzzle->getShape(s)->getX()+dx;
      int ny = puzzle->getShape(s)->getY()+dy;
      int nz = puzzle->getShape(s)->getZ()+dz;

      if (nx < 1) nx = 1;
      if (ny < 1) ny = 1;
      if (nz < 1) nz = 1;

      /* make sure the new size is a multiple of factor */
      nx = factor * ((nx+factor-1)/factor);
      ny = factor * ((ny+factor-1)/factor);
      nz = factor * ((nz+factor-1)/factor);

      puzzle->getShape(s)->resize(nx, ny, nz, 0);
    }

  } else

    // we always do this, is may be that the shape is not changed in the loop above because
    // that loop and only increase the size, so smaller sizes for the selected shape must be done
    // here
    puzzle->getShape(shape)->resize(
        factor*changeSize->getX(), factor*changeSize->getY(), factor*changeSize->getZ(), 0);
}






void ToolTab_0::setVoxelSpace(puzzle_c * puz, unsigned int sh) {
  puzzle = puz;
  shape = sh;

  bt_assert(!puzzle || (puzzle->getGridType()->getType() == gridType_c::GT_BRICKS));

  if (puzzle && shape < puzzle->getNumberOfShapes())
    changeSize->setXYZ(puzzle->getShape(shape)->getX(),
        puzzle->getShape(shape)->getY(),
        puzzle->getShape(shape)->getZ());
  else
    changeSize->setXYZ(0, 0, 0);
}

static void cb_ToolTab0Size_stub(Fl_Widget* o, long /*v*/) { static_cast<ToolTab_0*>(o->parent()->parent()->parent())->cb_size(); }
static void cb_ToolTab0Transform_stub(Fl_Widget* o, long v) { static_cast<ToolTab_0*>(o->parent())->cb_transform(v); }
static void cb_ToolTab0Transform2_stub(Fl_Widget* o, long v) { static_cast<ToolTab_0*>(o->parent()->parent())->cb_transform(v); }

ToolTab_0::ToolTab_0(int x, int y, int w, int h) : ToolTab(x, y, w, h) {

  {
    layouter_c * o = new layouter_c(0, 1, 1, 1);
    o->label("Size");
    o->pitch(5);

    layouter_c *o2 = new layouter_c(0, 0, 1, 1);

    changeSize = new ChangeSize(0, 1, 1, 1);
    changeSize->callback(cb_ToolTab0Size_stub);

    toAll = new LFl_Check_Button("Apply to All Shapes", 0, 0, 1, 1);
    toAll->tooltip(" If this is active, all operations (including transformations and constrains are done to all shapes ");
    toAll->clear_visible_focus();
    toAll->stretchHCenter();

    o2->end();
    o2->weight(1, 0);

    (new LFl_Box(1, 0, 1, 1))->setMinimumSize(5, 0);

    o2 = new SizeButtons(2, 0, 1, 1, true);
    o2->callback(cb_ToolTab0Transform2_stub);

    o->end();
  }
  {
    Fl_Group* o = new TransformButtons(0, 1, 1, 1, 0);
    o->callback(cb_ToolTab0Transform_stub);
    o->hide();
  }
  {
    Fl_Group* o = new ToolsButtons(0, 1, 1, 1);
    o->callback(cb_ToolTab0Transform_stub);
    o->hide();
  }

  end();
}

void ToolTab_0::cb_size(void) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    resizeSpace(toAll->value(), changeSize, puzzle, shape);
    do_callback();
  }
}

void ToolTab_0::applyTask(voxel_c * space, long task, TaskPreviewInfo * info) {
  switch(task) {
        case  0: space->translate( 1, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = 1; info->dy = 0; info->dz = 0; } break;
        case  1: space->translate(-1, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = -1; info->dy = 0; info->dz = 0; } break;
        case  2: space->translate( 0, 1, 0, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 1; info->dz = 0; } break;
        case  3: space->translate( 0,-1, 0, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = -1; info->dz = 0; } break;
        case  4: space->translate( 0, 0, 1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = 1; } break;
        case  5: space->translate( 0, 0,-1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = -1; } break;
        case  7: space->transform(3);  if (info) info->transformIdx = 3;  break;
        case  6: space->transform(1);  if (info) info->transformIdx = 1;  break;
        case  9: space->transform(12); if (info) info->transformIdx = 12; break;
        case  8: space->transform(4);  if (info) info->transformIdx = 4;  break;
        case 11: space->transform(20); if (info) info->transformIdx = 20; break;
        case 10: space->transform(16); if (info) info->transformIdx = 16; break;
        case 12: space->transform(24); if (info) info->transformIdx = 24; break;
        case 13: space->transform(34); if (info) info->transformIdx = 34; break;
        case 14: space->transform(32); if (info) info->transformIdx = 32; break;
        case 15: space->minimizePiece(); break;
        case 16: space->actionOnSpace(voxel_c::ACT_FIXED, true); break;
        case 17: space->actionOnSpace(voxel_c::ACT_FIXED, false); break;
        case 18: space->actionOnSpace(voxel_c::ACT_VARIABLE, true); break;
        case 19: space->actionOnSpace(voxel_c::ACT_VARIABLE, false); break;
        case 20: space->actionOnSpace(voxel_c::ACT_DECOLOR, true); break;
        case 21: space->actionOnSpace(voxel_c::ACT_DECOLOR, false); break;
        case 22: space->scale(2); break;
        case 23: space->scale(3); break;
        case 24: space->translate(- space->boundX1(), - space->boundY1(), - space->boundZ1(), 0); break;
        case 25:
                 {
                   // if the space is empty, don't do anything
                   if (space->boundX2() < space->boundX1())
                     break;

                   int fx = space->getX() - (space->boundX2()-space->boundX1()+1);
                   int fy = space->getY() - (space->boundY2()-space->boundY1()+1);
                   int fz = space->getZ() - (space->boundZ2()-space->boundZ1()+1);

                   if ((fx & 1) || (fy & 1) || (fz & 1)) {
                     space->resize(space->getX()+(fx&1), space->getY()+(fy&1), space->getZ()+(fz&1), 0);
                     fx += fx&1;
                     fy += fy&1;
                     fz += fz&1;
                   }
                   space->translate(fx/2 - space->boundX1(), fy/2 - space->boundY1(), fz/2 - space->boundZ1(), 0);
                 }
                 break;
        case 40: space->fillHoles(0); break;
        case 41: space->scale(5, true); break;
      }
}

void ToolTab_0::cb_transform(long task) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    int ss, se;

    if (toAll->value() && ((task == 15) || ((task >= 22) && (task <= 26)))) {
      ss = 0;
      se = puzzle->getNumberOfShapes();
    } else {
      ss = shape;
      se = shape+1;
    }

    if (task == 26) {

      unsigned char primes[] = {2, 3, 5, 7, 11, 13, 17, 19, 0};

      // special case for minimisation

      int prime = 0;

      while (primes[prime]) {

        bool canScale = true;

        for (int s = ss; s < se; s++)
          if (!puzzle->getShape(s)->scaleDown(primes[prime], false)) {
            canScale = false;
            break;
          }

        if (canScale) {
          for (int s = ss; s < se; s++)
            puzzle->getShape(s)->scaleDown(primes[prime], true);
        } else
          prime++;
      }

      for (int s = ss; s < se; s++)
        puzzle->getShape(s)->initHotspot();

      do_callback(this, user_data());

      return;
    }

    for (int s = ss; s < se; s++) {
      applyTask(puzzle->getShape(s), task);
      puzzle->getShape(s)->initHotspot();
    }

    do_callback(this, user_data());
  }
}





void ToolTab_1::setVoxelSpace(puzzle_c * puz, unsigned int sh) {
  puzzle = puz;
  shape = sh;

  bt_assert(!puzzle || (puzzle->getGridType()->getType() == gridType_c::GT_TRIANGULAR_PRISM));

  if (puzzle && shape < puzzle->getNumberOfShapes())
    changeSize->setXYZ(puzzle->getShape(shape)->getX(),
        puzzle->getShape(shape)->getY(),
        puzzle->getShape(shape)->getZ());
  else
    changeSize->setXYZ(0, 0, 0);
}

static void cb_ToolTab1Size_stub(Fl_Widget* o, long /*v*/) { static_cast<ToolTab_1*>(o->parent()->parent()->parent())->cb_size(); }
static void cb_ToolTab1Transform_stub(Fl_Widget* o, long v) { static_cast<ToolTab_1*>(o->parent())->cb_transform(v); }
static void cb_ToolTab1Transform2_stub(Fl_Widget* o, long v) { static_cast<ToolTab_1*>(o->parent()->parent())->cb_transform(v); }

ToolTab_1::ToolTab_1(int x, int y, int w, int h) : ToolTab(x, y, w, h) {

  {
    layouter_c * o = new layouter_c(0, 1, 1, 1);
    o->label("Size");
    o->pitch(5);

    layouter_c *o2 = new layouter_c(0, 0, 1, 1);

    changeSize = new ChangeSize(0, 1, 1, 1);
    changeSize->callback(cb_ToolTab1Size_stub);

    toAll = new LFl_Check_Button("Apply to All Shapes", 0, 0, 1, 1);
    toAll->tooltip(" If this is active, all operations (including transformations and constrains are done to all shapes ");
    toAll->clear_visible_focus();
    toAll->stretchHCenter();

    o2->end();
    o2->weight(1, 0);

    (new LFl_Box(1, 0, 1, 1))->setMinimumSize(5, 0);

    o2 = new SizeButtons(2, 0, 1, 1, true);
    o2->callback(cb_ToolTab1Transform2_stub);

    o->end();
  }
  {
    Fl_Group* o = new TransformButtons(0, 1, 1, 1, 1);
    o->callback(cb_ToolTab1Transform_stub);
    o->hide();
  }
  {
    Fl_Group* o = new ToolsButtons(0, 1, 1, 1);
    o->callback(cb_ToolTab1Transform_stub);
    o->hide();
  }

  end();
}

void ToolTab_1::cb_size(void) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    resizeSpace(toAll->value(), changeSize, puzzle, shape);
    do_callback();
  }
}

void ToolTab_1::applyTask(voxel_c * space, long task, TaskPreviewInfo * info) {
  switch(task) {
        case  0: space->translate( 1, 1, 0, 0); if (info) { info->hasTranslate = true; info->dx = 1; info->dy = 1; info->dz = 0; } break;
        case  1: space->translate(-1, 1, 0, 0); if (info) { info->hasTranslate = true; info->dx = -1; info->dy = 1; info->dz = 0; } break;
        case  2: space->translate( 2, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = 2; info->dy = 0; info->dz = 0; } break;
        case  3: space->translate(-2, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = -2; info->dy = 0; info->dz = 0; } break;
        case  4: space->translate( 0, 0, 1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = 1; } break;
        case  5: space->translate( 0, 0,-1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = -1; } break;
        case 28: space->translate(-1,-1, 0, 0); if (info) { info->hasTranslate = true; info->dx = -1; info->dy = -1; info->dz = 0; } break;
        case 27: space->translate( 1,-1, 0, 0); if (info) { info->hasTranslate = true; info->dx = 1; info->dy = -1; info->dz = 0; } break;
        case  6: space->transform(9);  if (info) info->transformIdx = 9;  break;
        case  9: space->transform(6);  if (info) info->transformIdx = 6;  break;
        case 11: space->transform(1);  if (info) info->transformIdx = 1;  break;
        case 10: space->transform(5);  if (info) info->transformIdx = 5;  break;
        case 12: space->transform(12); if (info) info->transformIdx = 12; break;
        case 13: space->transform(15); if (info) info->transformIdx = 15; break;
        case 14: space->transform(18); if (info) info->transformIdx = 18; break;
        case 15: space->minimizePiece(); break;
        case 16: space->actionOnSpace(voxel_c::ACT_FIXED, true); break;
        case 17: space->actionOnSpace(voxel_c::ACT_FIXED, false); break;
        case 18: space->actionOnSpace(voxel_c::ACT_VARIABLE, true); break;
        case 19: space->actionOnSpace(voxel_c::ACT_VARIABLE, false); break;
        case 20: space->actionOnSpace(voxel_c::ACT_DECOLOR, true); break;
        case 21: space->actionOnSpace(voxel_c::ACT_DECOLOR, false); break;
        case 22: space->scale(2); break;
        case 23: space->scale(3); break;
        case 24: {
                   int dx = -space->boundX1();
                   int dy = -space->boundY1();

                   // we need to make sure that we move by an even amount, otherwise
                   // the state toggles
                   if ((dx+dy) & 1) {
                     if (dx < 0)
                       dx++;
                     else
                       dy++;
                   }

                   space->translate(dx, dy, - space->boundZ1(), 0);
                 }
                 break;
        case 25:
                 {
                   // if the space is empty, don't do anything
                   if (space->boundX2() < space->boundX1())
                     break;

                   int fx = space->getX() - (space->boundX2()-space->boundX1()+1);
                   int fy = space->getY() - (space->boundY2()-space->boundY1()+1);
                   int fz = space->getZ() - (space->boundZ2()-space->boundZ1()+1);

                   if ((fx & 1) || (fy & 1) || (fz & 1)) {
                     space->resize(space->getX()+(fx&1), space->getY()+(fy&1), space->getZ()+(fz&1), 0);
                     fx += fx&1;
                     fy += fy&1;
                     fz += fz&1;
                   }
                   if (((fx/2 - space->boundX1()) + (fy/2 - space->boundY1())) & 1) {
                     space->resize(space->getX()+2, space->getY(), space->getZ(), 0);
                     fx+=2;
                   }
                   space->translate(fx/2 - space->boundX1(), fy/2 - space->boundY1(), fz/2 - space->boundZ1(), 0);
                 }
                 break;
        case 40: space->fillHoles(0); break;
        case 41: space->scale(5, true); break;
      }
}

void ToolTab_1::cb_transform(long task) {

  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    int ss, se;

    if (toAll->value() && ((task == 15) || ((task >= 22) && (task <= 26)))) {
      ss = 0;
      se = puzzle->getNumberOfShapes();
    } else {
      ss = shape;
      se = shape+1;
    }

    if (task == 26) {

      fl_message("Sorry this is not yet implemented!");
      return;

    }

    for (int s = ss; s < se; s++) {
      applyTask(puzzle->getShape(s), task);
      puzzle->getShape(s)->initHotspot();
    }

    do_callback(this, user_data());
  }
}


void ToolTab_2::setVoxelSpace(puzzle_c * puz, unsigned int sh) {
  puzzle = puz;
  shape = sh;

  bt_assert(!puzzle || (puzzle->getGridType()->getType() == gridType_c::GT_SPHERES));

  if (puzzle && shape < puzzle->getNumberOfShapes())
    changeSize->setXYZ(puzzle->getShape(shape)->getX(),
        puzzle->getShape(shape)->getY(),
        puzzle->getShape(shape)->getZ());
  else
    changeSize->setXYZ(0, 0, 0);
}

static void cb_ToolTab2Size_stub(Fl_Widget* o, long /*v*/) { static_cast<ToolTab_2*>(o->parent()->parent()->parent())->cb_size(); }
static void cb_ToolTab2Transform_stub(Fl_Widget* o, long v) { static_cast<ToolTab_2*>(o->parent())->cb_transform(v); }
static void cb_ToolTab2Transform2_stub(Fl_Widget* o, long v) { static_cast<ToolTab_2*>(o->parent()->parent())->cb_transform(v); }

ToolTab_2::ToolTab_2(int x, int y, int w, int h) : ToolTab(x, y, w, h) {

  {
    layouter_c * o = new layouter_c(0, 1, 1, 1);
    o->label("Size");
    o->pitch(5);

    layouter_c *o2 = new layouter_c(0, 0, 1, 1);

    changeSize = new ChangeSize(0, 1, 1, 1);
    changeSize->callback(cb_ToolTab2Size_stub);

    toAll = new LFl_Check_Button("Apply to All Shapes", 0, 0, 1, 1);
    toAll->tooltip(" If this is active, all operations (including transformations and constrains are done to all shapes ");
    toAll->clear_visible_focus();
    toAll->stretchHCenter();

    o2->end();
    o2->weight(1, 0);

    (new LFl_Box(1, 0, 1, 1))->setMinimumSize(5, 0);

    o2 = new SizeButtons(2, 0, 1, 1, false);
    o2->callback(cb_ToolTab2Transform2_stub);

    o->end();
  }
  {
    Fl_Group* o = new TransformButtons(0, 1, 1, 1, 2);
    o->callback(cb_ToolTab2Transform_stub);
    o->hide();
  }
  {
    Fl_Group* o = new ToolsButtons(0, 1, 1, 1);
    o->callback(cb_ToolTab2Transform_stub);
    o->hide();
  }

  end();
}

void ToolTab_2::cb_size(void) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    resizeSpace(toAll->value(), changeSize, puzzle, shape);
    do_callback();
  }
}

void ToolTab_2::applyTask(voxel_c * space, long task, TaskPreviewInfo * info) {
  switch(task) {
        case  0: space->translate( 1, 0, 1, 0); if (info) { info->hasTranslate = true; info->dx = 1; info->dy = 0; info->dz = 1; } break;
        case  1: space->translate( 0, 1, 1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 1; info->dz = 1; } break;
        case  2: space->translate(-1, 0, 1, 0); if (info) { info->hasTranslate = true; info->dx = -1; info->dy = 0; info->dz = 1; } break;
        case  3: space->translate( 0,-1, 1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = -1; info->dz = 1; } break;

        case  4: space->translate( 1, 1, 0, 0); if (info) { info->hasTranslate = true; info->dx = 1; info->dy = 1; info->dz = 0; } break;
        case  5: space->translate(-1, 1, 0, 0); if (info) { info->hasTranslate = true; info->dx = -1; info->dy = 1; info->dz = 0; } break;
        case 27: space->translate(-1,-1, 0, 0); if (info) { info->hasTranslate = true; info->dx = -1; info->dy = -1; info->dz = 0; } break;
        case 28: space->translate( 1,-1, 0, 0); if (info) { info->hasTranslate = true; info->dx = 1; info->dy = -1; info->dz = 0; } break;

        case 29: space->translate( 1, 0,-1, 0); if (info) { info->hasTranslate = true; info->dx = 1; info->dy = 0; info->dz = -1; } break;
        case 30: space->translate( 0, 1,-1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 1; info->dz = -1; } break;
        case 31: space->translate(-1, 0,-1, 0); if (info) { info->hasTranslate = true; info->dx = -1; info->dy = 0; info->dz = -1; } break;
        case 32: space->translate( 0,-1,-1, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = -1; info->dz = -1; } break;

        case  7: space->transform(9);   if (info) info->transformIdx = 9;   break;
        case  6: space->transform(14);  if (info) info->transformIdx = 14;  break;
        case  9: space->transform(5);   if (info) info->transformIdx = 5;   break;
        case  8: space->transform(16);  if (info) info->transformIdx = 16;  break;
        case 11: space->transform(2);   if (info) info->transformIdx = 2;   break;
        case 10: space->transform(6);   if (info) info->transformIdx = 6;   break;
        case 12: space->transform(120); if (info) info->transformIdx = 120; break;
        case 13: space->transform(124); if (info) info->transformIdx = 124; break;
        case 14: space->transform(141); if (info) info->transformIdx = 141; break;
        case 15: space->minimizePiece(); break;
        case 16: space->actionOnSpace(voxel_c::ACT_FIXED, true); break;
        case 17: space->actionOnSpace(voxel_c::ACT_FIXED, false); break;
        case 18: space->actionOnSpace(voxel_c::ACT_VARIABLE, true); break;
        case 19: space->actionOnSpace(voxel_c::ACT_VARIABLE, false); break;
        case 20: space->actionOnSpace(voxel_c::ACT_DECOLOR, true); break;
        case 21: space->actionOnSpace(voxel_c::ACT_DECOLOR, false); break;
        case 24: {
                   int dx = -space->boundX1();
                   int dy = -space->boundY1();
                   int dz = -space->boundZ1();

                   // we need to make sure that we move by an even amount, otherwise
                   // the state toggles
                   if ((dx+dy+dz) & 1) {
                     if (dx < 0)
                       dx++;
                     else if (dy < 0)
                       dy++;
                     else
                       dz++;
                   }

                   space->translate(dx, dy, dz, 0);
                 }
                 break;
        case 25:
                 {
                   // if the space is empty, don't do anything
                   if (space->boundX2() < space->boundX1())
                     break;

                   int fx = space->getX() - (space->boundX2()-space->boundX1()+1);
                   int fy = space->getY() - (space->boundY2()-space->boundY1()+1);
                   int fz = space->getZ() - (space->boundZ2()-space->boundZ1()+1);

                   if ((fx & 1) || (fy & 1) || (fz & 1)) {
                     space->resize(space->getX()+(fx&1), space->getY()+(fy&1), space->getZ()+(fz&1), 0);
                     fx += fx&1;
                     fy += fy&1;
                     fz += fz&1;
                   }
                   if (((fx/2 - space->boundX1()) + (fy/2 - space->boundY1()) + (fz/2 - space->boundZ1())) & 1) {
                     space->resize(space->getX()+2, space->getY(), space->getZ(), 0);
                     fx+=2;
                   }
                   space->translate(fx/2 - space->boundX1(), fy/2 - space->boundY1(), fz/2 - space->boundZ1(), 0);
                 }
                 break;
        case 40: space->fillHoles(0); break;
      }
}

void ToolTab_2::cb_transform(long task) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    int ss, se;

    if (toAll->value() && ((task == 15) || (task == 24) || (task == 25))) {
      ss = 0;
      se = puzzle->getNumberOfShapes();
    } else {
      ss = shape;
      se = shape+1;
    }

    for (int s = ss; s < se; s++) {
      applyTask(puzzle->getShape(s), task);
      puzzle->getShape(s)->initHotspot();
    }

    do_callback(this, user_data());
  }
}




void ToolTab_3::setVoxelSpace(puzzle_c * puz, unsigned int sh) {
  puzzle = puz;
  shape = sh;

  bt_assert(!puzzle || (puzzle->getGridType()->getType() == gridType_c::GT_RHOMBIC));

  if (puzzle && shape < puzzle->getNumberOfShapes())
    changeSize->setXYZ(
        (puzzle->getShape(shape)->getX()+4)/5,
        (puzzle->getShape(shape)->getY()+4)/5,
        (puzzle->getShape(shape)->getZ()+4)/5);
  else
    changeSize->setXYZ(0, 0, 0);
}

static void cb_ToolTab3Size_stub(Fl_Widget* o, long /*v*/) { static_cast<ToolTab_3*>(o->parent()->parent()->parent())->cb_size(); }
static void cb_ToolTab3Transform_stub(Fl_Widget* o, long v) { static_cast<ToolTab_3*>(o->parent())->cb_transform(v); }
static void cb_ToolTab3Transform2_stub(Fl_Widget* o, long v) { static_cast<ToolTab_3*>(o->parent()->parent())->cb_transform(v); }

ToolTab_3::ToolTab_3(int x, int y, int w, int h) : ToolTab(x, y, w, h) {

  {
    layouter_c * o = new layouter_c(0, 1, 1, 1);
    o->label("Size");
    o->pitch(5);

    layouter_c *o2 = new layouter_c(0, 0, 1, 1);

    changeSize = new ChangeSize(0, 1, 1, 1);
    changeSize->callback(cb_ToolTab3Size_stub);

    toAll = new LFl_Check_Button("Apply to All Shapes", 0, 0, 1, 1);
    toAll->tooltip(" If this is active, all operations (including transformations and constrains are done to all shapes ");
    toAll->clear_visible_focus();
    toAll->stretchHCenter();

    o2->end();
    o2->weight(1, 0);

    (new LFl_Box(1, 0, 1, 1))->setMinimumSize(5, 0);

    o2 = new SizeButtons(2, 0, 1, 1, true);
    o2->callback(cb_ToolTab3Transform2_stub);

    o->end();
  }
  {
    Fl_Group* o = new TransformButtons(0, 1, 1, 1, 0);
    o->callback(cb_ToolTab3Transform_stub);
    o->hide();
  }
  {
    Fl_Group* o = new ToolsButtons(0, 1, 1, 1);
    o->callback(cb_ToolTab3Transform_stub);
    o->hide();
  }

  end();
}

void ToolTab_3::cb_size(void) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    resizeSpace(toAll->value(), changeSize, puzzle, shape, 5);
    do_callback();
  }
}

void ToolTab_3::applyTask(voxel_c * space, long task, TaskPreviewInfo * info) {
  switch(task) {
        case  0: space->translate( 5, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = 5; info->dy = 0; info->dz = 0; } break;
        case  1: space->translate(-5, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = -5; info->dy = 0; info->dz = 0; } break;
        case  2: space->translate( 0, 5, 0, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 5; info->dz = 0; } break;
        case  3: space->translate( 0,-5, 0, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = -5; info->dz = 0; } break;
        case  4: space->translate( 0, 0, 5, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = 5; } break;
        case  5: space->translate( 0, 0,-5, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = -5; } break;
        case  7: space->transform(3);  if (info) info->transformIdx = 3;  break;
        case  6: space->transform(1);  if (info) info->transformIdx = 1;  break;
        case  9: space->transform(12); if (info) info->transformIdx = 12; break;
        case  8: space->transform(4);  if (info) info->transformIdx = 4;  break;
        case 11: space->transform(20); if (info) info->transformIdx = 20; break;
        case 10: space->transform(16); if (info) info->transformIdx = 16; break;
        case 12: space->transform(24); if (info) info->transformIdx = 24; break;
        case 13: space->transform(34); if (info) info->transformIdx = 34; break;
        case 14: space->transform(32); if (info) info->transformIdx = 32; break;
        case 15: space->minimizePiece(); break;
        case 16: space->actionOnSpace(voxel_c::ACT_FIXED, true); break;
        case 17: space->actionOnSpace(voxel_c::ACT_FIXED, false); break;
        case 18: space->actionOnSpace(voxel_c::ACT_VARIABLE, true); break;
        case 19: space->actionOnSpace(voxel_c::ACT_VARIABLE, false); break;
        case 20: space->actionOnSpace(voxel_c::ACT_DECOLOR, true); break;
        case 21: space->actionOnSpace(voxel_c::ACT_DECOLOR, false); break;
        case 22: space->scale(2); break;
        case 23: space->scale(3); break;
        case 24: space->translate(- (space->boundX1()/5)*5, - (space->boundY1()/5)*5, - (space->boundZ1()/5)*5, 0); break;
        case 25:
                 {
                   // if the space is empty, don't do anything
                   if (space->boundX2() < space->boundX1())
                     break;

                   int fx = (space->getX() - (space->boundX2()-space->boundX1()+1))/2 - space->boundX1();
                   int fy = (space->getY() - (space->boundY2()-space->boundY1()+1))/2 - space->boundY1();
                   int fz = (space->getZ() - (space->boundZ2()-space->boundZ1()+1))/2 - space->boundZ1();

                   if (fx%5 <= 2) fx -= fx%5; else if (space->boundX2()+(5-fx%5) < space->getX()) fx += (5-fx%5);
                   if (fy%5 <= 2) fy -= fy%5; else if (space->boundY2()+(5-fy%5) < space->getY()) fy += (5-fy%5);
                   if (fz%5 <= 2) fz -= fz%5; else if (space->boundZ2()+(5-fz%5) < space->getZ()) fz += (5-fz%5);

                   space->translate(fx, fy, fz, 0);
                 }
                 break;
        case 40: space->fillHoles(0); break;
        case 41: space->scale(7, true); break;
      }
}

void ToolTab_3::cb_transform(long task) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    if (task == 26) {
      fl_message("Sorry minimizing is not (yet) implemented for the rhombic grid!");
      return;
    }

    int ss, se;

    if (toAll->value() && ((task == 15) || ((task >= 22) && (task <= 26)))) {
      ss = 0;
      se = puzzle->getNumberOfShapes();
    } else {
      ss = shape;
      se = shape+1;
    }

    for (int s = ss; s < se; s++) {
      applyTask(puzzle->getShape(s), task);
      puzzle->getShape(s)->initHotspot();
    }

    do_callback(this, user_data());
  }
}





void ToolTab_4::setVoxelSpace(puzzle_c * puz, unsigned int sh) {
  puzzle = puz;
  shape = sh;

  bt_assert(!puzzle || (puzzle->getGridType()->getType() == gridType_c::GT_TETRA_OCTA));

  if (puzzle && shape < puzzle->getNumberOfShapes())
    changeSize->setXYZ(
        (puzzle->getShape(shape)->getX()+2)/3,
        (puzzle->getShape(shape)->getY()+2)/3,
        (puzzle->getShape(shape)->getZ()+2)/3);
  else
    changeSize->setXYZ(0, 0, 0);
}

static void cb_ToolTab4Size_stub(Fl_Widget* o, long /*v*/) { static_cast<ToolTab_4*>(o->parent()->parent()->parent())->cb_size(); }
static void cb_ToolTab4Transform_stub(Fl_Widget* o, long v) { static_cast<ToolTab_4*>(o->parent())->cb_transform(v); }
static void cb_ToolTab4Transform2_stub(Fl_Widget* o, long v) { static_cast<ToolTab_4*>(o->parent()->parent())->cb_transform(v); }

ToolTab_4::ToolTab_4(int x, int y, int w, int h) : ToolTab(x, y, w, h) {

  {
    layouter_c * o = new layouter_c(0, 1, 1, 1);
    o->label("Size");
    o->pitch(3);

    layouter_c *o2 = new layouter_c(0, 0, 1, 1);

    changeSize = new ChangeSize(0, 1, 1, 1);
    changeSize->callback(cb_ToolTab4Size_stub);

    toAll = new LFl_Check_Button("Apply to All Shapes", 0, 0, 1, 1);
    toAll->tooltip(" If this is active, all operations (including transformations and constrains are done to all shapes ");
    toAll->clear_visible_focus();
    toAll->stretchHCenter();

    o2->end();
    o2->weight(1, 0);

    (new LFl_Box(1, 0, 1, 1))->setMinimumSize(5, 0);

    o2 = new SizeButtons(2, 0, 1, 1, true);
    o2->callback(cb_ToolTab4Transform2_stub);

    o->end();
  }
  {
    Fl_Group* o = new TransformButtons(0, 1, 1, 1, 0);
    o->callback(cb_ToolTab4Transform_stub);
    o->hide();
  }
  {
    Fl_Group* o = new ToolsButtons(0, 1, 1, 1);
    o->callback(cb_ToolTab4Transform_stub);
    o->hide();
  }

  end();
}

void ToolTab_4::cb_size(void) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    resizeSpace(toAll->value(), changeSize, puzzle, shape, 3);
    do_callback();
  }
}

void ToolTab_4::applyTask(voxel_c * space, long task, TaskPreviewInfo * info) {
  switch(task) {
        case  0: space->translate( 6, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = 6; info->dy = 0; info->dz = 0; } break;
        case  1: space->translate(-6, 0, 0, 0); if (info) { info->hasTranslate = true; info->dx = -6; info->dy = 0; info->dz = 0; } break;
        case  2: space->translate( 0, 6, 0, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 6; info->dz = 0; } break;
        case  3: space->translate( 0,-6, 0, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = -6; info->dz = 0; } break;
        case  4: space->translate( 0, 0, 6, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = 6; } break;
        case  5: space->translate( 0, 0,-6, 0); if (info) { info->hasTranslate = true; info->dx = 0; info->dy = 0; info->dz = -6; } break;
        case  7: space->transform(3);  if (info) info->transformIdx = 3;  break;
        case  6: space->transform(1);  if (info) info->transformIdx = 1;  break;
        case  9: space->transform(12); if (info) info->transformIdx = 12; break;
        case  8: space->transform(4);  if (info) info->transformIdx = 4;  break;
        case 11: space->transform(20); if (info) info->transformIdx = 20; break;
        case 10: space->transform(16); if (info) info->transformIdx = 16; break;
        case 12: space->transform(24); if (info) info->transformIdx = 24; break;
        case 13: space->transform(34); if (info) info->transformIdx = 34; break;
        case 14: space->transform(32); if (info) info->transformIdx = 32; break;
        case 15: space->minimizePiece(); break;
        case 16: space->actionOnSpace(voxel_c::ACT_FIXED, true); break;
        case 17: space->actionOnSpace(voxel_c::ACT_FIXED, false); break;
        case 18: space->actionOnSpace(voxel_c::ACT_VARIABLE, true); break;
        case 19: space->actionOnSpace(voxel_c::ACT_VARIABLE, false); break;
        case 20: space->actionOnSpace(voxel_c::ACT_DECOLOR, true); break;
        case 21: space->actionOnSpace(voxel_c::ACT_DECOLOR, false); break;
        case 22: space->scale(2); break;
        case 23: space->scale(3); break;
        case 24: space->translate(- (space->boundX1()/6)*6, - (space->boundY1()/6)*6, - (space->boundZ1()/6)*6, 0); break;
        case 25:
                 {
                   // if the space is empty, don't do anything
                   if (space->boundX2() < space->boundX1())
                     break;

                   int fx = (space->getX() - (space->boundX2()-space->boundX1()+1))/2 - space->boundX1();
                   int fy = (space->getY() - (space->boundY2()-space->boundY1()+1))/2 - space->boundY1();
                   int fz = (space->getZ() - (space->boundZ2()-space->boundZ1()+1))/2 - space->boundZ1();

                   if (fx%6 <= 3) fx -= fx%6; else if (space->boundX2()+(6-fx%6) < space->getX()) fx += (6-fx%6);
                   if (fy%6 <= 3) fy -= fy%6; else if (space->boundY2()+(6-fy%6) < space->getY()) fy += (6-fy%6);
                   if (fz%6 <= 3) fz -= fz%6; else if (space->boundZ2()+(6-fz%6) < space->getZ()) fz += (6-fz%6);

                   space->translate(fx, fy, fz, 0);
                 }
                 break;
        case 40: space->fillHoles(0); break;
      }
}

void ToolTab_4::cb_transform(long task) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    if (task == 26) {
      fl_message("Sorry minimizing is not (yet) implemented for the rhombic grid!");
      return;
    }

    int ss, se;

    if (toAll->value() && ((task == 15) || ((task >= 22) && (task <= 26)))) {
      ss = 0;
      se = puzzle->getNumberOfShapes();
    } else {
      ss = shape;
      se = shape+1;
    }

    for (int s = ss; s < se; s++) {
      applyTask(puzzle->getShape(s), task);
      puzzle->getShape(s)->initHotspot();
    }

    do_callback(this, user_data());
  }
}






/* The null space of (M - lambda*I) for a 3x3 matrix, found as the cross product
 * of two of its rows - valid whenever that null space is 1-dimensional (rank of
 * (M - lambda*I) is 2), which holds for an eigenvalue of multiplicity 1. Tries
 * all 3 row-pairs and keeps the longest cross product, since for some matrices
 * one pair of rows is nearly parallel and gives a numerically weak result even
 * though another pair would not. Returns false (leaving axis untouched) if no
 * pair gives a large enough cross product, i.e. the null space is not 1D. */
static bool nullSpaceOf3x3(const double m[9], double lambda, float axis[3]) {
  float a[9];
  for (int i = 0; i < 9; i++)
    a[i] = (float)m[i] + ((i % 3 == i / 3) ? (float)lambda : 0.0f);

  float cand[3][3] = {
    { a[1]*a[5]-a[2]*a[4], a[2]*a[3]-a[0]*a[5], a[0]*a[4]-a[1]*a[3] },
    { a[1]*a[8]-a[2]*a[7], a[2]*a[6]-a[0]*a[8], a[0]*a[7]-a[1]*a[6] },
    { a[4]*a[8]-a[5]*a[7], a[5]*a[6]-a[3]*a[8], a[3]*a[7]-a[4]*a[6] },
  };

  int best = -1;
  float bestLen = 1e-4f;
  for (int i = 0; i < 3; i++) {
    float len = sqrtf(cand[i][0]*cand[i][0] + cand[i][1]*cand[i][1] + cand[i][2]*cand[i][2]);
    if (len > bestLen) { bestLen = len; best = i; }
  }
  if (best < 0)
    return false;

  axis[0] = cand[best][0]/bestLen;
  axis[1] = cand[best][1]/bestLen;
  axis[2] = cand[best][2]/bestLen;
  return true;
}

/* Derives what a grid-symmetry transform represents geometrically, straight from
 * the grid's own getTransformMatrix() - the exact linear part of the transform,
 * decoupled from whatever affine quirks a grid's integer coordinate representation
 * has (see the note on voxel_c::transformPoint; an earlier version of this
 * function tried to reconstruct the same thing by probing transformPoint() with
 * basis vectors, which crashed on the sphere grid and gave a wrong answer on the
 * triangular-prism grid). Returns 0 (kind: none), 1 (rotation, axis/angleDeg set)
 * or 2 (mirror, axis set to the mirror plane's normal). Near-identity rotations
 * are reported as "none" - there is no meaningful axis to show. */
static int computeTransformGeometry(const voxel_c * origShape, int transformIdx,
                                     float axis[3], float * angleDeg) {
  if (!origShape || transformIdx < 0)
    return 0;

  double m[9];
  origShape->getTransformMatrix((unsigned int)transformIdx, m);

  double det = m[0]*(m[4]*m[8] - m[5]*m[7])
             - m[1]*(m[3]*m[8] - m[5]*m[6])
             + m[2]*(m[3]*m[7] - m[4]*m[6]);

  if (det > 0) {
    float trace = (float)(m[0] + m[4] + m[8]);
    float cosA = (trace - 1.0f)*0.5f;
    if (cosA > 1.0f) cosA = 1.0f;
    if (cosA < -1.0f) cosA = -1.0f;
    float angle = acosf(cosA);
    if (angle < 0.02f)
      return 0;

    // the antisymmetric part of M, (m[7]-m[5], m[2]-m[6], m[3]-m[1]), gives both
    // the rotation axis AND its correct sign - its magnitude is 2*sin(angle), so
    // it points the way a positive (right-hand-rule) sweep around it actually
    // goes, which the null-space fallback below cannot (a null space vector's
    // sign is arbitrary). That magnitude is exactly zero only at 180 degrees,
    // where M is symmetric and CW/CCW are visually identical anyway - the
    // fallback's arbitrary sign is harmless there.
    float w[3] = { (float)(m[7]-m[5]), (float)(m[2]-m[6]), (float)(m[3]-m[1]) };
    float wlen = sqrtf(w[0]*w[0] + w[1]*w[1] + w[2]*w[2]);
    if (wlen > 1e-4f) {
      axis[0] = w[0]/wlen;
      axis[1] = w[1]/wlen;
      axis[2] = w[2]/wlen;
    } else if (!nullSpaceOf3x3(m, -1.0, axis)) {
      return 0;
    }

    *angleDeg = angle*180.0f/3.1415927f;
    return 1;
  }

  if (det < 0) {
    // the mirror plane's normal is the -1-eigenvector of M, i.e. the null space
    // of (M+I); assumes eigenvalue -1 has multiplicity 1, true for the simple
    // axis mirrors these buttons produce - a roto-reflection just degrades to
    // "no hint" here rather than a wrong one
    if (!nullSpaceOf3x3(m, 1.0, axis))
      return 0;

    return 2;
  }

  return 0;
}

/* ToolTab_lattice: the described grids */

static void cb_ToolTabLatticeSize_stub(Fl_Widget* o, long /*v*/) { static_cast<ToolTab_lattice*>(o->parent()->parent()->parent())->cb_size(); }
static void cb_ToolTabLatticeTransform_stub(Fl_Widget* o, long v) { static_cast<ToolTab_lattice*>(o->parent())->cb_transform(v); }
static void cb_ToolTabLatticeTransform2_stub(Fl_Widget* o, long v) { static_cast<ToolTab_lattice*>(o->parent()->parent())->cb_transform(v); }

/* every button of the tab that does task (the buttons pass their task as
 * the callback's argument) */
static void forTaskButtons(Fl_Group * g, long task, const std::function<void(Fl_Widget *)> & f) {
  for (int i = 0; i < g->children(); i++) {
    Fl_Widget * w = g->child(i);
    if (dynamic_cast<LFlatButton_c *>(w)) {
      if (w->argument() == task) f(w);
    } else if (Fl_Group * sub = w->as_group()) {
      forTaskButtons(sub, task, f);
    }
  }
}

ToolTab_lattice::ToolTab_lattice(int x, int y, int w, int h) : ToolTab(x, y, w, h) {

  {
    layouter_c * o = new layouter_c(0, 1, 1, 1);
    o->label("Size");
    o->pitch(3);

    layouter_c *o2 = new layouter_c(0, 0, 1, 1);

    changeSize = new ChangeSize(0, 1, 1, 1);
    changeSize->callback(cb_ToolTabLatticeSize_stub);

    toAll = new LFl_Check_Button("Apply to All Shapes", 0, 0, 1, 1);
    toAll->tooltip(" If this is active, all operations (including transformations and constrains are done to all shapes ");
    toAll->clear_visible_focus();
    toAll->stretchHCenter();

    o2->end();
    o2->weight(1, 0);

    (new LFl_Box(1, 0, 1, 1))->setMinimumSize(5, 0);

    o2 = new SizeButtons(2, 0, 1, 1, true);
    o2->callback(cb_ToolTabLatticeTransform2_stub);

    o->end();
  }
  {
    Fl_Group* o = new TransformButtons(0, 1, 1, 1, 0);
    o->callback(cb_ToolTabLatticeTransform_stub);
    o->hide();
  }
  {
    Fl_Group* o = new ToolsButtons(0, 1, 1, 1);
    o->callback(cb_ToolTabLatticeTransform_stub);
    o->hide();
  }

  end();
}

void ToolTab_lattice::setVoxelSpace(puzzle_c * puz, unsigned int sh) {
  puzzle = puz;
  shape = sh;

  bt_assert(!puzzle || puzzle->getGridType()->isDescribed());

  if (puzzle && shape < puzzle->getNumberOfShapes())
    changeSize->setXYZ(puzzle->getShape(shape)->getX(),
        puzzle->getShape(shape)->getY(),
        puzzle->getShape(shape)->getZ());
  else
    changeSize->setXYZ(0, 0, 0);

  updateButtons();
}

void ToolTab_lattice::updateButtons(void) {

  if (!puzzle) return;
  const gridType_c * gt = puzzle->getGridType();
  if (!gt->isDescribed()) return;
  const latticeGridInfo_c & inf = latticeGridInfo_c::get(gt->getType());
  std::unique_ptr<voxel_c> probe(gt->getVoxel(1, 1, 1, voxel_c::VX_EMPTY));
  const voxel_lattice_c * lv = dynamic_cast<const voxel_lattice_c *>(probe.get());

  auto set = [this](long task, bool on, const std::string & tip) {
    forTaskButtons(this, task, [&](Fl_Widget * w) {
      if (on) w->activate(); else w->deactivate();
      if (!tip.empty()) w->copy_tooltip(tip.c_str());
    });
  };

  // nudges: along the lattice vector nearest to each axis
  static const char * const axisName[3] = {"X", "Y", "Z"};
  for (int a = 0; a < 3; a++) {
    int x = 0, y = 0, z = 0;
    const bool ok = inf.shiftVector(a, x, y, z);
    float p[3] = {(float)x, (float)y, (float)z};
    if (ok) inf.toPhysical(p[0], p[1], p[2]);
    const bool straight = ok && std::fabs(p[(a+1)%3]) < 1e-4f && std::fabs(p[(a+2)%3]) < 1e-4f;
    char tip[120];
    snprintf(tip, sizeof(tip), " Shift up along %s%s ", axisName[a], straight ? "" : " (the nearest direction the grid has)");
    set(2*a, ok, tip);
    snprintf(tip, sizeof(tip), " Shift down along %s%s ", axisName[a], straight ? "" : " (the nearest direction the grid has)");
    set(2*a+1, ok, tip);
  }

  // turns: clockwise 6, 9, 10 and anticlockwise 7, 8, 11 about x, y, z
  static const long cw[3] = {6, 9, 10}, acw[3] = {7, 8, 11};
  for (int a = 0; a < 3; a++) {
    double deg = 0;
    char tip[120];
    const bool c = inf.turn(a, true, &deg) != TND;
    snprintf(tip, sizeof(tip), " Rotate %.0f\u00b0 clockwise along %s-Axis ", deg, axisName[a]);
    set(cw[a], c, c ? tip : "");
    const bool ac = inf.turn(a, false, &deg) != TND;
    snprintf(tip, sizeof(tip), " Rotate %.0f\u00b0 anticlockwise along %s-Axis ", deg, axisName[a]);
    set(acw[a], ac, ac ? tip : "");
  }

  // flips 12, 13, 14
  for (int a = 0; a < 3; a++)
    set(12 + a, inf.flip(a) != TND, "");

  set(22, lv && lv->canScale(2), "");
  set(23, lv && lv->canScale(3), "");
  set(41, lv && lv->canScale(5), "");
  set(26, false, "");  // scaling down: not on any grid but the cubes (0.8 had it nowhere else either)
}

void ToolTab_lattice::cb_size(void) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    resizeSpace(toAll->value(), changeSize, puzzle, shape);
    do_callback();
  }
}

void ToolTab_lattice::applyTask(voxel_c * space, long task, TaskPreviewInfo * info) {

  voxel_lattice_c * lv = dynamic_cast<voxel_lattice_c *>(space);
  if (!lv) return;
  const latticeGridInfo_c & inf = lv->info();

  auto doTurn = [&](unsigned char t) {
    if (t == TND) return;
    lv->transformInBox(t);
    if (info) info->transformIdx = t;
  };

  switch (task) {
    case 0: case 1: case 2: case 3: case 4: case 5:
      {
        int x, y, z;
        if (!inf.shiftVector(task / 2, x, y, z)) break;
        if (task & 1) { x = -x; y = -y; z = -z; }
        space->translate(x, y, z, 0);
        if (info) {
          float p[3] = {(float)x, (float)y, (float)z};
          inf.toPhysical(p[0], p[1], p[2]);
          info->hasPhysical = true;
          info->px = p[0]; info->py = p[1]; info->pz = p[2];
        }
      }
      break;
    /* "clockwise" as on the cube grid's tab: the right-hand turn, seen
     * looking along the axis (test_lattice_tools.cpp checks they agree) */
    case  6: doTurn(inf.turn(0, true)); break;
    case  7: doTurn(inf.turn(0, false)); break;
    case  9: doTurn(inf.turn(1, true)); break;
    case  8: doTurn(inf.turn(1, false)); break;
    case 10: doTurn(inf.turn(2, true)); break;
    case 11: doTurn(inf.turn(2, false)); break;
    case 12: doTurn(inf.flip(0)); break;
    case 13: doTurn(inf.flip(1)); break;
    case 14: doTurn(inf.flip(2)); break;
    case 15: space->minimizePiece(); break;
    case 16: space->actionOnSpace(voxel_c::ACT_FIXED, true); break;
    case 17: space->actionOnSpace(voxel_c::ACT_FIXED, false); break;
    case 18: space->actionOnSpace(voxel_c::ACT_VARIABLE, true); break;
    case 19: space->actionOnSpace(voxel_c::ACT_VARIABLE, false); break;
    case 20: space->actionOnSpace(voxel_c::ACT_DECOLOR, true); break;
    case 21: space->actionOnSpace(voxel_c::ACT_DECOLOR, false); break;
    case 22: space->scale(2); break;
    case 23: space->scale(3); break;
    case 24: lv->moveToOrigin(); break;
    case 25: lv->centreInBox(); break;
    case 40: space->fillHoles(0); break;
    case 41: space->scale(5, true); break;
  }
}

void ToolTab_lattice::cb_transform(long task) {
  if (puzzle && shape < puzzle->getNumberOfShapes()) {

    int ss, se;

    if (toAll->value() && ((task == 15) || ((task >= 22) && (task <= 25)))) {
      ss = 0;
      se = puzzle->getNumberOfShapes();
    } else {
      ss = shape;
      se = shape+1;
    }

    for (int s = ss; s < se; s++) {
      applyTask(puzzle->getShape(s), task);
      puzzle->getShape(s)->initHotspot();
    }

    do_callback(this, user_data());
  }
}

void ToolTab::previewTransform(long task, bool on) {
  ToolTabContainer *c = dynamic_cast<ToolTabContainer*>(parent());
  if (!c)
    return;
  if (!on || !puzzle || shape >= puzzle->getNumberOfShapes()) {
    c->emitPreview(0, shape);
    return;
  }
  voxel_c *v = puzzle->getGridType()->getVoxel(puzzle->getShape(shape));
  TaskPreviewInfo info;
  applyTask(v, task, &info);
  v->initHotspot();

  int kind = 0;
  float axis[3] = { 0, 0, 1 };
  float angleDeg = 0;

  if (info.transformIdx >= 0) {
    kind = computeTransformGeometry(puzzle->getShape(shape), info.transformIdx, axis, &angleDeg);
  } else if (info.hasPhysical && (info.px || info.py || info.pz)) {
    float len = sqrtf(info.px*info.px + info.py*info.py + info.pz*info.pz);
    axis[0] = info.px/len;
    axis[1] = info.py/len;
    axis[2] = info.pz/len;
    kind = 3;
  } else if (info.hasTranslate && (info.dx || info.dy || info.dz)) {
    float len = sqrtf((float)(info.dx*info.dx + info.dy*info.dy + info.dz*info.dz));
    axis[0] = info.dx/len;
    axis[1] = info.dy/len;
    axis[2] = info.dz/len;
    kind = 3;
  }

  c->emitPreview(v, shape, kind, axis[0], axis[1], axis[2], angleDeg);
}

static void cb_ToolTabContainer_stub(Fl_Widget* /*o*/, void*v) {
  ToolTabContainer *vv = (ToolTabContainer*)v;
  vv->do_callback(vv, vv->user_data());
}

ToolTabContainer::ToolTabContainer(int x, int y, int w, int h, const guiGridType_c * ggt)
  : layouter_c(x, y, w, h), previewHandler(0), previewUser(0), delayedClearShape(0) {
  tt = ggt->getToolTab(0, 0, 1, 1);
  if (tt)
    tt->callback(cb_ToolTabContainer_stub, this);
  end();
}

ToolTabContainer::~ToolTabContainer(void) {
  Fl::remove_timeout(previewClearTimeout, this);
}

void ToolTabContainer::previewClearTimeout(void *v) {
  ToolTabContainer *c = (ToolTabContainer*)v;
  if (c->previewHandler)
    c->previewHandler(c->previewUser, 0, c->delayedClearShape, 0, 0, 0, 1, 0);
}

void ToolTabContainer::emitPreview(voxel_c *preview, unsigned int shapeNum, int kind,
                                    float axisX, float axisY, float axisZ, float angleDeg) {
  Fl::remove_timeout(previewClearTimeout, this);
  if (!preview) {
    delayedClearShape = shapeNum;
    Fl::add_timeout(0.06, previewClearTimeout, this);
    return;
  }
  if (previewHandler)
    previewHandler(previewUser, preview, shapeNum, kind, axisX, axisY, axisZ, angleDeg);
  else
    delete preview;
}

void ToolTabContainer::newGridType(const guiGridType_c * ggt) {

  if (tt) {
    remove(tt);
    delete tt;
    tt = nullptr;
  }
  tt = ggt->getToolTab(0, 0, 1, 1);
  if (tt) {
    tt->callback(cb_ToolTabContainer_stub, this);
    add(tt);
  }
  resize(x(), y(), w(), h());
  redraw();
}

