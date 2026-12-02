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
#ifndef BTUI_PALETTE_H
#define BTUI_PALETTE_H

/* The piece colours: S1 blue, S2 green, S3 red, S4 cyan, ... -- a fixed
 * table for the first 18 shapes, then a sine-based sequence -- and the
 * jittered variants that tell several copies of one shape apart.
 *
 * The one table for both GUIs: the legacy src/gui/piececolor.cpp is a thin
 * wrapper over these functions (legacy compiles palette.cpp, as it does
 * puzzlehistory), and the maths is legacy's to the bit. test_ui_palette
 * pins the values.
 */
namespace btui {

  struct Rgb {
    float r, g, b;
    bool operator==(const Rgb &) const = default;
  };

  /* The piece colours come in a set for a light background (the default,
   * and all the FLTK GUI has) and one for a dark background: the same hues,
   * lighter. This switches every colour below for the whole program; a GUI
   * that switches it has to redraw what shows piece colours. */
  void setPieceColorsForDarkBackground(bool dark);
  bool pieceColorsForDarkBackground(void);

  /* the base colour of shape number `shape` (0-based) */
  Rgb pieceColor(int shape);

  /* the colour of copy `copy` (0-based) of that shape; copy 0 is close to,
   * but not exactly, the base colour, as in legacy
   */
  Rgb pieceColor(int shape, int copy);

  /* the same, from the set for a dark or a light background whatever the
   * switch above says (Settings › Shape colours, which follows the theme) */
  Rgb pieceColorFor(bool darkBackground, int shape, int copy = 0);

  /* the same colours as 0 to 255 per channel, cut off rather than rounded
   * (legacy pieceColorRi and friends, the FLTK GUI's colours); the
   * drawing colours' RGB is one too (drawcolours)
   */
  struct Rgb8 {
    unsigned int r = 0, g = 0, b = 0;
    bool operator==(const Rgb8 &) const = default;
  };
  Rgb8 pieceColor8(int shape);
  Rgb8 pieceColor8(int shape, int copy);

  /* the darker and lighter shade of a channel the voxel style alternates
   * between (legacy darkPieceColor / lightPieceColor)
   */
  inline float darkShade(float f) { return float(f * 0.9); }
  inline float lightShade(float f) { return float(1 - 0.9 * (1 - f)); }

  /* The look of a variable voxel, in both GUIs: the same hue as the fixed
   * voxels next to it, lighter (variableTint, `toWhite` of the way to
   * white), and in the 3D views see-through at kVariableAlpha, drawn as one
   * layer with the nearest-surface rule: variable voxels hide each other,
   * show the fixed voxels and the background through themselves, and are
   * hidden by the fixed voxels in front of them. "Less there" than a fixed
   * voxel, while still a region of the piece's colour. The 3D views whiten
   * less: blended over the light canvas at half alpha, the 2D editor's
   * tint would hardly show its hue. */
  Rgb variableTint(const Rgb & c, float toWhite);
  inline constexpr float kVariableTintEditor = 0.55f;
  inline constexpr float kVariableTint3D = 0.25f;
  inline constexpr float kVariableAlpha = 0.5f;

  /* the 2D editor's chequerboard: a milder pair than the voxel style's,
   * so that the variable cells' lighter tint stands out from it */
  inline float editorDarkShade(float f) { return float(f * 0.95); }
  inline float editorLightShade(float f) { return float(1 - 0.95 * (1 - f)); }

  /* WCAG 2 relative luminance of an sRGB colour, and the contrast ratio of
   * two (1 to 21) */
  float relativeLuminance(const Rgb & c);
  float contrastRatio(const Rgb & a, const Rgb & b);

  /* Whether text on a shape's colour is white rather than black: white on
   * the colours for a light background, black on the lighter ones for a
   * dark background. The colours of a set are built at about one
   * lightness, so one text colour reads on all of them, and a list of
   * chips looks even; choosing per colour whichever contrasts more put
   * black on some chips and white on their neighbours. White is at least
   * 3:1 on the light-background colours (lowest on cyan and mustard), black
   * at least 4.5:1 on the dark-background ones. One rule for every chip,
   * list and the 3D view's tag. */
  bool prefersWhiteText(int shape);

  /* The line drawn around something in `fill` (the edit ghosts' outline,
   * C06): `accent` where it stands apart from fill, an Oklab distance of
   * at least 0.12, and `fallback` (the theme's text colour) where it does
   * not -- the blue piece colours lie close to either theme's accent. */
  Rgb outlineColourOn(const Rgb & fill, const Rgb & accent, const Rgb & fallback);
}

#endif
