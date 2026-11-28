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
#ifndef BTUI_SHAPECOLOURS_H
#define BTUI_SHAPECOLOURS_H

#include "palette.h"

/* The colours a shape is shown in (Settings › General › Shape colours).
 *
 * Okhsl, the default, is palette.h's own: every hue at about one apparent
 * lightness, a set for a light and one for a dark background, one text
 * colour per set (prefersWhiteText). Muted keeps the legacy table's hues and
 * halves their chroma in OKLCH, the lightness spread over a band that suits
 * the theme: the table's light and dark tiers stay apart, every shape reaches
 * 3:1 against its panel in both themes and text on a shape 4.5:1. Legacy is
 * the table BurrTools always had, pure primaries and their 0.6 mixes (dark
 * blue is 1.2:1 on the dark panel, yellow 1.1:1 on the light one).
 *
 * This is a mapping for the screen only: the FLTK GUI, the puzzle file and
 * exported images keep palette.h's colours for a light background.
 */
namespace btui {

  enum class ShapePalette { Okhsl, Muted, Legacy };

  /* the legacy table's colour of a shape and of a copy of it: the pure
   * primaries, then a sine-based sequence, and their jittered copies */
  Rgb legacyPieceColor(int shape);
  Rgb legacyPieceColor(int shape, int copy);

  /* text on a background: white where it contrasts more than black */
  bool whiteTextOn(const Rgb & background);

  /* a colour of the legacy table as Muted shows it on a dark or a light theme */
  Rgb mutedColour(const Rgb & legacy, bool dark);

  /* which colours are on show. The default is palette.h's for a light
   * background, for whatever is not the screen: an export, a test. */
  struct ShapeColours {
    ShapePalette palette = ShapePalette::Okhsl;
    bool dark = false;

    Rgb of(int shape) const;
    Rgb of(int shape, int copy) const;
    /* text on the shape: Okhsl's one colour per set; on Muted and Legacy,
     * whose colours vary in lightness, the better of white and black */
    bool whiteText(int shape) const;

    bool operator==(const ShapeColours &) const = default;
  };
}

#endif
