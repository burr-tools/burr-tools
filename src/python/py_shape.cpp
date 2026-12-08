#include "py_shape.h"
#include "py_edit.h"
#include "lib/puzzle.h"
#include "lib/stl.h"
#include "lib/voxel.h"

#include <stdexcept>

PyShape::PyShape(std::shared_ptr<puzzle_c> puz, unsigned int idx)
  : puzzle(std::move(puz)), shape_idx(idx) {
  if (!puzzle) {
    throw std::invalid_argument("Puzzle pointer is null");
  }
  if (shape_idx >= puzzle->getNumberOfShapes()) {
    throw std::out_of_range("Shape index out of range");
  }
}

voxel_c * PyShape::get_voxel() const {
  if (shape_idx >= puzzle->getNumberOfShapes()) {
    throw std::out_of_range("Shape index out of range");
  }
  return puzzle->getShape(shape_idx);
}

voxel_c * PyShape::at(unsigned int x, unsigned int y, unsigned int z) const {
  voxel_c * v = get_voxel();
  if (x >= v->getX() || y >= v->getY() || z >= v->getZ())
    throw std::out_of_range("Cell coordinates out of range");
  return v;
}

bool PyShape::is_cell(unsigned int x, unsigned int y, unsigned int z) const {
  return at(x, y, z)->validCoordinate(x, y, z);
}

std::string PyShape::get_name() const {
  return get_voxel()->getName();
}

void PyShape::set_name(const std::string & name) {
  get_voxel()->setName(name);
}

unsigned int PyShape::get_size_x() const {
  return get_voxel()->getX();
}

unsigned int PyShape::get_size_y() const {
  return get_voxel()->getY();
}

unsigned int PyShape::get_size_z() const {
  return get_voxel()->getZ();
}

std::tuple<unsigned int, unsigned int, unsigned int> PyShape::get_dimensions() const {
  voxel_c * v = get_voxel();
  return {v->getX(), v->getY(), v->getZ()};
}

int PyShape::get(unsigned int x, unsigned int y, unsigned int z) const {
  return at(x, y, z)->get(x, y, z);
}

void PyShape::set(unsigned int x, unsigned int y, unsigned int z, int val) {
  voxel_c * v = at(x, y, z);
  if (val < 0 || val > 255 || (val & 3) > voxel_c::VX_VARIABLE)
    throw std::invalid_argument("Not a voxel value");
  if (val != voxel_c::VX_EMPTY && !v->validCoordinate(x, y, z))
    throw std::invalid_argument("The grid has no cell at these coordinates (see is_cell)");
  if (v->get(x, y, z) == val)
    return;
  aboutToEditShape(*puzzle, shape_idx);
  v->set(x, y, z, static_cast<voxel_type>(val));
}

int PyShape::get_state(unsigned int x, unsigned int y, unsigned int z) const {
  return at(x, y, z)->getState(x, y, z);
}

void PyShape::set_state(unsigned int x, unsigned int y, unsigned int z, int state) {
  if (state < voxel_c::VX_EMPTY || state > voxel_c::VX_VARIABLE)
    throw std::invalid_argument("Not a voxel state");
  set(x, y, z, (at(x, y, z)->get(x, y, z) & ~3) | state);
}

unsigned int PyShape::get_color(unsigned int x, unsigned int y, unsigned int z) const {
  return at(x, y, z)->getColor(x, y, z);
}

void PyShape::set_color(unsigned int x, unsigned int y, unsigned int z, unsigned int color) {
  if (color >= 64)
    throw std::invalid_argument("Color index out of range");
  set(x, y, z, (at(x, y, z)->get(x, y, z) & 3) | int(color << 2));
}

bool PyShape::is_filled(unsigned int x, unsigned int y, unsigned int z) const {
  return at(x, y, z)->isFilled(x, y, z);
}

bool PyShape::is_empty(unsigned int x, unsigned int y, unsigned int z) const {
  return at(x, y, z)->isEmpty(x, y, z);
}

bool PyShape::is_variable(unsigned int x, unsigned int y, unsigned int z) const {
  return at(x, y, z)->isVariable(x, y, z);
}

void PyShape::fill(const std::vector<std::tuple<unsigned int, unsigned int, unsigned int>> & coords) {
  // all checked before any is set
  bool changes = false;
  for (const auto & [x, y, z] : coords) {
    const voxel_c * v = at(x, y, z);
    if (!v->validCoordinate(x, y, z))
      throw std::invalid_argument("The grid has no cell at these coordinates (see is_cell)");
    changes = changes || v->get(x, y, z) != voxel_c::VX_FILLED;
  }
  if (!changes)
    return;
  aboutToEditShape(*puzzle, shape_idx);
  voxel_c * v = get_voxel();
  v->skipRecalcBoundingBox(true);
  for (const auto & [x, y, z] : coords)
    v->set(x, y, z, voxel_c::VX_FILLED);
  v->skipRecalcBoundingBox(false);
}

unsigned int PyShape::count_filled() const {
  return get_voxel()->countState(voxel_c::VX_FILLED);
}

unsigned int PyShape::count_empty() const {
  return get_voxel()->countState(voxel_c::VX_EMPTY);
}

void PyShape::export_stl(const std::string & filename, const StlParameters & parameters, bool binary) const {
  writeStl(*makeStlExporter(*puzzle, nullptr, parameters, binary), filename, { get_voxel() });
}
