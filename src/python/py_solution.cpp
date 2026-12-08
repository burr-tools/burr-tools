#include "py_solution.h"

#include "lib/assembly.h"
#include "lib/disassembly.h"

PySolution makePySolution(const assembly_c & assembly, const disassembly_c * disassembly,
                          unsigned int assembly_number, unsigned int solution_number) {
  PySolution sol;
  sol.assembly_number = assembly_number;
  sol.solution_number = solution_number;

  sol.placements.reserve(assembly.placementCount());
  for (unsigned int i = 0; i < assembly.placementCount(); i++) {
    PyPlacement p;
    p.piece_id = i;
    p.is_placed = assembly.isPlaced(i);
    p.transformation = UNPLACED_TRANS;
    if (p.is_placed) {
      p.x = assembly.getX(i);
      p.y = assembly.getY(i);
      p.z = assembly.getZ(i);
      p.transformation = assembly.getTransformation(i);
    }
    sol.placements.push_back(p);
  }

  if (disassembly) {
    sol.has_disassembly = true;
    sol.total_moves = disassembly->sumMoves();
    sol.level = disassembly->level();
    sol.moves_text = disassembly->movesText();
  }
  return sol;
}
