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
#ifndef BURRTOOLS_IO_XMPUZZLE_V3_BRIDGE_H
#define BURRTOOLS_IO_XMPUZZLE_V3_BRIDGE_H

/* Converting between puzzle_c and the v3 file model
 * (design/2026-11-22-xml-format-v3.md, section 6).
 *
 * toV3 handles every puzzle the five grids of this BurrTools can hold.
 * fromV3 throws v3::FormatError, naming the feature, for what puzzle_c cannot
 * hold yet: more than 63 colours, two parts of one shape, turns other than
 * quarter turns of bricks, clearance without `<play>`, a physical model off
 * the cube grid or outside the range the solver takes, half rhombic
 * dodecahedron cells and rhombic placements between the cube lattice's. */

#include "xmpuzzle_v3.h"
#include "xmpuzzle_v3_model.h"

#include <istream>
#include <memory>
#include <ostream>
#include <string_view>

class puzzle_c;

namespace v3 {

/** Convert a puzzle to a v3 Document. */
Document toV3(const puzzle_c & puzzle);

/** Write a puzzle directly to a v3 XML stream, converting and validating one
 *  solution at a time instead of materializing all solutions in memory. */
void writeV3(const puzzle_c & puzzle, std::ostream & out, Envelope envelope = Envelope::V2);

std::unique_ptr<puzzle_c> fromV3(const Document & doc);

/** Load a v3 puzzle from a stream, streaming `<solutions>` in chunks of roughly
 *  `targetChunk` bytes directly into `puzzle_c` without buffering the whole
 *  file or DOM in memory. `initial` holds any prefix bytes already read from `in`. */
std::unique_ptr<puzzle_c> loadStreaming(std::string_view initial, std::istream & in, size_t targetChunk);

/** Whether the puzzle has something only a v3 file keeps (the trigger of
 *  puzzleSaveFormat_e::Auto): a paused search, whose settings v2 has no
 *  place for; on the cube grid a problem whose pieces may rotate, that has its own play and bevel, or that was searched with turns;
 *  turns in a disassembly or its summary; a measured clearance; a
 *  difficulty. */
bool needsV3(const puzzle_c & puzzle);

/** Grants the bridge access to the solver classes' internals: their state
 *  that has no public setter (the solve record of a problem, the values
 *  of a disassembly summary). Defined in xmpuzzle_v3_bridge.cpp. */
struct BridgeAccess;

} // namespace v3

#endif
