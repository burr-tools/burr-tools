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
#include "gridtype.h"

#include "assembler_1.h"
#include "movementcache_0.h"
#include "movementcache_1.h"
#include "voxel_0.h"
#include "voxel_1.h"
#include "voxel_2.h"
#include "voxel_3.h"
#include "voxel_4.h"
#include "voxel_lattice.h"
#include "latticegridinfo.h"
#include "symmetries_lattice.h"
#include "movementcache_lattice.h"
#include "symmetries_0.h"
#include "symmetries_1.h"
#include "symmetries_2.h"
#include "stl_0.h"
#include "stl_2.h"
#include "solver/solverspec.h"

#include "../tools/xml.h"

#include <pugixml.hpp>
#include <stdlib.h>

gridType_c::gridType_c(const pugi::xml_node & node)
{
  xmlRequireNode(node, "gridType");

  const char * typeStr = node.attribute("type").value();

  if (!typeStr[0])
    xmlError(node, "grid type needs a valid 'type' attribute");

  /* checked as a number before it becomes a gridType: a value outside the
   * enumeration is undefined behaviour already when stored (UBSan:
   * "load of value 42, which is not a valid value for type 'gridType'") */
  const int number = atoi(typeStr);
  if (number < GT_BRICKS || number >= GT_NUM_GRIDS
      /* cubes as a described grid exist to cross-check the described grids
       * against the native ones (burrTxt -D); no file holds them */
      || number == GT_DESCRIBED_BRICKS)
    xmlError(node, "puzzle with unknown grid type");
  type = gridType(number);
}

gridType_c::gridType_c(const gridType_c & orig) : type(orig.type), sym(nullptr)
{
}

void gridType_c::save(xmlWriter_c & xml) const
{
  // the cross-check grid: the reader refuses type 9
  if (type == GT_DESCRIBED_BRICKS)
    bt_te("gridType_c::save: the described cubes are for cross-checks only, no file holds them");

  xml.newTag("gridType");

  xml.newAttrib("type", (unsigned long)type);

  xml.endTag("gridType");
}

gridType_c::gridType_c(void) {
  type = GT_BRICKS;
}

gridType_c::gridType_c(gridType gt) {

  type = gt;

  switch (type) {
    case GT_BRICKS:
      break;

    case GT_TRIANGULAR_PRISM:
      break;

    case GT_SPHERES:
      break;

    case GT_RHOMBIC:
      break;

    case GT_TETRA_OCTA:
      break;

    default:
      bt_assert(isDescribed(type));
      break;
  }
}

gridType_c::~gridType_c(void) = default;

std::unique_ptr<movementCache_c> gridType_c::getMovementCache(std::shared_ptr<const solverSpec_t> puz) const
{
  switch (type) {
    case GT_BRICKS:           return std::make_unique<movementCache_0_c>(puz);
    case GT_TRIANGULAR_PRISM: return std::make_unique<movementCache_1_c>(puz);
    default:
      if (isDescribed(type) && latticeGridInfo_c::get(type).canDisassemble())
        return std::make_unique<movementCache_lattice_c>(puz, latticeGridInfo_c::get(type));
      return nullptr;
  }
}

voxel_c * gridType_c::getVoxel(unsigned int x, unsigned int y, unsigned int z, voxel_type init) const
{
  switch (type) {
    case GT_BRICKS:           return new voxel_0_c(x, y, z, this, init);
    case GT_TRIANGULAR_PRISM: return new voxel_1_c(x, y, z, this, init);
    case GT_SPHERES:          return new voxel_2_c(x, y, z, this, init);
    case GT_RHOMBIC:          return new voxel_3_c(x, y, z, this, init);
    case GT_TETRA_OCTA:       return new voxel_4_c(x, y, z, this, init);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(x, y, z, this, init);
      return 0;
  }
}

voxel_c * gridType_c::getVoxel(const pugi::xml_node & node) const
{
  switch (type) {
    case GT_BRICKS:           return new voxel_0_c(node, this);
    case GT_TRIANGULAR_PRISM: return new voxel_1_c(node, this);
    case GT_SPHERES:          return new voxel_2_c(node, this);
    case GT_RHOMBIC:          return new voxel_3_c(node, this);
    case GT_TETRA_OCTA:       return new voxel_4_c(node, this);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(node, this);
      return 0;
  }
}

voxel_c * gridType_c::getVoxel(const voxel_c & orig) const
{
  switch (type) {
    case GT_BRICKS:           return new voxel_0_c(orig);
    case GT_TRIANGULAR_PRISM: return new voxel_1_c(orig);
    case GT_SPHERES:          return new voxel_2_c(orig);
    case GT_RHOMBIC:          return new voxel_3_c(orig);
    case GT_TETRA_OCTA:       return new voxel_4_c(orig);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(orig);
      return 0;
  }
}

voxel_c * gridType_c::getVoxel(const voxel_c * orig) const
{
  switch (type) {
    case GT_BRICKS:           return new voxel_0_c(orig);
    case GT_TRIANGULAR_PRISM: return new voxel_1_c(orig);
    case GT_SPHERES:          return new voxel_2_c(orig);
    case GT_RHOMBIC:          return new voxel_3_c(orig);
    case GT_TETRA_OCTA:       return new voxel_4_c(orig);
    default:
      if (isDescribed(type)) return new voxel_lattice_c(orig);
      return 0;
  }
}

const symmetries_c * gridType_c::getSymmetries(void) const
{
  std::call_once(symOnce, [this] {
    switch(type) {
      case GT_BRICKS:
      case GT_RHOMBIC:
      case GT_TETRA_OCTA:
        sym = std::make_unique<symmetries_0_c>();
        break;
      case GT_TRIANGULAR_PRISM:
        sym = std::make_unique<symmetries_1_c>();
        break;
      case GT_SPHERES:
        sym = std::make_unique<symmetries_2_c>();
        break;
      default:
        if (isDescribed(type))
          sym = std::make_unique<symmetries_lattice_c>(latticeGridInfo_c::get(type));
        break;
    }
  });

  return sym.get();
}

unsigned int gridType_c::getCapabilities(void) const
{
  switch (type)
  {
    case GT_BRICKS:           return CAP_ASSEMBLE
                                   | CAP_DISASSEMBLE
                                   | CAP_STLEXPORT
                                   ;

    case GT_TRIANGULAR_PRISM: return CAP_ASSEMBLE
                                   | CAP_DISASSEMBLE
                                   | CAP_STLEXPORT
                                   ;

    case GT_SPHERES:          return CAP_ASSEMBLE
                                   | CAP_STLEXPORT
                                   ;

    case GT_RHOMBIC:          return CAP_ASSEMBLE
                                   | CAP_STLEXPORT
                                   ;

    case GT_TETRA_OCTA:       return CAP_ASSEMBLE
                                   | CAP_STLEXPORT
                                   ;
    /* described grids: assembly; disassembly where the grid has movement
     * directions that are lattice vectors; STL export through the
     * Minkowski mesher with the cells' polyhedra (minkmesh.h) */
    default:
      if (!isDescribed(type)) return 0;
      return CAP_ASSEMBLE | CAP_STLEXPORT | (latticeGridInfo_c::get(type).canDisassemble() ? CAP_DISASSEMBLE : 0);
  }
}

std::unique_ptr<assembler_c> gridType_c::findAssembler(std::shared_ptr<const solverSpec_t> p, const solverSettings_t & settings)
{
  if (assembler_1_c::canHandle(*p)) {
    fprintf(stderr, "using assembler 1\n");
    return std::make_unique<assembler_1_c>(std::move(p), settings);
  }

  return nullptr;
}

stlExporter_c * gridType_c::getStlExporter(void) const
{
  switch (type) {
    case GT_BRICKS:           return new stlExporter_0_c(true);
    case GT_TRIANGULAR_PRISM: return new stlExporter_0_c();
    case GT_SPHERES:          return new stlExporter_2_c();
    case GT_RHOMBIC:          return new stlExporter_0_c();
    case GT_TETRA_OCTA:       return new stlExporter_0_c();
    default: return isDescribed(type) ? new stlExporter_0_c() : 0;
  }
}

