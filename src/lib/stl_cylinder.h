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
#ifndef __STL_CYLINDER_H__
#define __STL_CYLINDER_H__

#include "stl.h"

/** STL exporter for cylindrical grids */
class stlExporter_cylinder_c : public stlExporter_c {

  public:

    Polyhedron * getMesh(const voxel_c & v) const override;

    /* more only make the file larger: at 1000 an arc of radius 50 mm is off by 0.0003 mm */
    static constexpr int MAX_SEGMENTS = 1000;

    unsigned int numParameters(void) const override { return 3; }
    const char * getParameterName(unsigned int idx) const override;
    double getParameter(unsigned int idx) const override;
    void setParameter(unsigned int idx, double value) override;
    const char * getParameterTooltip(unsigned int idx) const override;
    parameterTypes getParameterType(unsigned int idx) const override;

  private:

    double unit = 10;
    double offset = 0.1;
    double segments = 180;
};

#endif
