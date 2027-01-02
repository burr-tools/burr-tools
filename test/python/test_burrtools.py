import unittest
import os
import tempfile
import burrtools

class TestBurrTools(unittest.TestCase):

    def setUp(self):
        self.puzzle_path = os.path.join(
            os.path.dirname(__file__), "..", "..", "examples", "PelikanBurr.xmpuzzle"
        )
        self.assertTrue(os.path.exists(self.puzzle_path), f"File not found: {self.puzzle_path}")

    def test_load_puzzle(self):
        puzzle = burrtools.load(self.puzzle_path)
        self.assertGreater(puzzle.num_shapes, 0)
        self.assertEqual(puzzle.num_problems, 1)
        self.assertEqual(len(puzzle.problems), 1)

        prob = puzzle.problems[0]
        self.assertEqual(prob.index, 0)
        self.assertGreater(prob.num_pieces, 0)

    def test_solve_with_disassembly_iterator(self):
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]

        solutions = []
        for sol in prob.solve(disassemble=True):
            solutions.append(sol)

        self.assertEqual(len(solutions), 1)
        sol = solutions[0]
        self.assertTrue(sol.has_disassembly)
        self.assertEqual(sol.moves_text, "98.2.4.2")
        self.assertEqual(sol.level, 98)
        self.assertGreater(sol.total_moves, 0)
        self.assertEqual(len(sol.placements), 7)

    # The solver and its turns are tested in C++ (test_rotation_*.cpp);
    # these only check that the bindings hand the mode and the model over.
    # A large play keeps the solves cheap.
    rotations_path = os.path.join(os.path.dirname(__file__), "..", "..", "examples", "AAA_most_rotations.xmpuzzle")

    def test_rotation_moves(self):
        puzzle = burrtools.load(self.rotations_path)
        prob = puzzle.problems[0]
        prob.rotation_model = (0.3, 0.0)

        # without turns (off, the default) the single assembly does not
        # come apart; with them it does
        self.assertEqual(list(prob.solve(disassemble=True)), [])
        self.assertEqual(list(prob.solve(disassemble=True, rotations="off")), [])
        solutions = list(prob.solve(disassemble=True, rotations="fast"))
        self.assertEqual([s.moves_text for s in solutions], ["2.3"])

        with self.assertRaises(ValueError):
            prob.solve(disassemble=True, rotations="quick")
        with self.assertRaises(TypeError):
            prob.solve(disassemble=True, rotations=True)

        burrtools.release_rotation_tables()

    def test_rotation_model(self):
        puzzle = burrtools.load(self.rotations_path)
        prob = puzzle.problems[0]

        # the default until one is set: the STL export's play and bevel while
        # the pieces never turn, room for turns while they may
        self.assertEqual(prob.rotation_model, (0.002, 0.03))
        self.assertFalse(prob.rotations)
        prob.rotations = True
        self.assertEqual(prob.rotation_model, (0.02, 0.05))
        prob.rotations = False

        # the stored model reaches the solver: at a tighter play the pieces
        # come apart differently than at 0.3 (2.3, test_rotation_moves)
        prob.rotation_model = (0.05, 0.0)
        self.assertEqual(prob.rotation_model, (0.05, 0.0))
        solutions = list(prob.solve(disassemble=True, rotations="fast"))
        self.assertEqual(len(solutions), 1)
        self.assertNotEqual(solutions[0].moves_text, "2.3")

        # saved with the problem, as is whether its pieces may turn
        prob.rotations = True
        with tempfile.TemporaryDirectory() as tmp:
            saved = os.path.join(tmp, "model.xmpuzzle")
            puzzle.save(saved)
            loaded = burrtools.load(saved).problems[0]
            self.assertEqual(loaded.rotation_model, (0.05, 0.0))
            self.assertTrue(loaded.rotations)

        with self.assertRaises(ValueError):
            prob.rotation_model = (0.1, 0.5)
        prob.rotation_model = None
        self.assertEqual(prob.rotation_model, (0.02, 0.05))   # its pieces may turn

        # still the default in the file, though solved with turns: not taken
        # for one from before a model was stored
        turned = burrtools.load(os.path.join(os.path.dirname(__file__), "..", "data", "turning-disassembly.xmpuzzle"))
        turned.problems[0].rotation_model = None
        with tempfile.TemporaryDirectory() as tmp:
            saved = os.path.join(tmp, "none.xmpuzzle")
            turned.save(saved)
            loaded = burrtools.load(saved).problems[0]
            self.assertTrue(loaded.rotations)
            self.assertEqual(loaded.rotation_model, (0.02, 0.05))

    def test_solving_with_turns_stores_the_model_it_checks_for(self):
        puzzle = burrtools.load(self.rotations_path)
        prob = puzzle.problems[0]
        self.assertEqual(prob.rotation_model, (0.002, 0.03))

        # no turns looked for: nothing to store
        list(prob.solve(disassemble=True))
        list(prob.solve(disassemble=False, rotations="fast"))
        self.assertFalse(prob.rotations)
        self.assertEqual(prob.rotation_model, (0.002, 0.03))

        # a mistake in the call starts no solve
        with self.assertRaises(ValueError):
            prob.solve(disassemble=True, threads=100000, rotations="fast")
        self.assertFalse(prob.rotations)

        # there as soon as solve() returns, and the problem's own: it stays
        # when the pieces slide again, and goes into the file
        solutions = prob.solve(disassemble=True, rotations="fast")
        self.assertTrue(prob.rotations)
        self.assertEqual(prob.rotation_model, (0.02, 0.05))
        solutions.stop()
        prob.rotations = False
        self.assertEqual(prob.rotation_model, (0.02, 0.05))
        with tempfile.TemporaryDirectory() as tmp:
            saved = os.path.join(tmp, "solved.xmpuzzle")
            puzzle.save(saved)
            self.assertEqual(burrtools.load(saved).problems[0].rotation_model, (0.02, 0.05))

        # a model of the problem's own is kept
        prob.rotation_model = (0.3, 0.0)
        prob.solve(disassemble=True, rotations="fast").stop()
        self.assertEqual(prob.rotation_model, (0.3, 0.0))

    def test_turns_are_not_stored_on_another_grid(self):
        prisgon = os.path.join(os.path.dirname(__file__), "..", "..", "examples", "Prisgon.xmpuzzle")
        prob = burrtools.load(prisgon).problems[0]
        prob.solve(disassemble=True, rotations="fast").stop()
        self.assertFalse(prob.rotations)

    def test_rotations_need_the_cube_grid(self):
        # a file with turns on another grid does not load: the setters refuse
        prisgon = os.path.join(os.path.dirname(__file__), "..", "..", "examples", "Prisgon.xmpuzzle")
        prob = burrtools.load(prisgon).problems[0]
        with self.assertRaises(ValueError):
            prob.rotations = True
        with self.assertRaises(ValueError):
            prob.rotation_model = (0.05, 0.03)
        prob.rotations = False
        prob.rotation_model = None
        self.assertFalse(prob.rotations)

    def test_solve_assemblies_only(self):
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]

        assemblies = list(prob.solve(disassemble=False))
        self.assertEqual(len(assemblies), 12)
        for asm in assemblies:
            self.assertFalse(asm.has_disassembly)
            self.assertEqual(len(asm.placements), 7)

    def test_early_termination(self):
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]

        collected = []
        for sol in prob.solve(disassemble=False):
            collected.append(sol)
            if len(collected) == 3:
                break

        self.assertEqual(len(collected), 3)

    @staticmethod
    def _v3_file(directory, version, writer):
        path = os.path.join(directory, "v3.xmpuzzle")
        with open(path, "w") as f:
            f.write('<?xml version="1.0"?><puzzle version="2"><gridType type="0"/>'
                    '<comment popup="">upgrade</comment><puzzle version="%s">'
                    '<meta><generator name="BurrTools" version="%s"/></meta>'
                    '<grid type="bricks"/><shapes><shape id="s1"><cell position="0 0 0"/></shape></shapes>'
                    '</puzzle></puzzle>' % (version, writer))
        return path

    def test_other_format_version_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self._v3_file(tmp, "4", "1.2.0")
            with self.assertRaises(RuntimeError) as ctx:
                burrtools.load(path)
            self.assertTrue(str(ctx.exception).startswith(
                "This puzzle file was created by BurrTools 1.2.0 in file format version 4"))

    def test_nonexistent_file(self):
        with self.assertRaises(RuntimeError):
            burrtools.load("does_not_exist_xyz.xmpuzzle")

    def test_more_copies_stay_in_their_group(self):
        # two linked rings that can not come apart, and a cube that comes off.
        # The file has one ring, in group 1
        def voxel(x, y, z, state):
            return f'<voxel x="{x}" y="{y}" z="{z}" type="0">{state}</voxel>'
        rings = "_____" "_###_" "_____" "###__" "#####" "###__" "_____" "_###_" "_____"
        xml = ('<?xml version="1.0"?><puzzle version="2"><gridType type="0"/><colors/><shapes>'
               + voxel(3, 3, 1, "####_####") + voxel(1, 1, 1, "#") + voxel(5, 3, 3, rings)
               + '</shapes><problems><problem state="0"><shapes>'
               '<shape id="0" count="1" group="1"/><shape id="1" count="1"/>'
               '</shapes><result id="2"/><bitmap/></problem></problems><comment/></puzzle>')
        with tempfile.TemporaryDirectory() as directory:
            path = os.path.join(directory, "rings.xmpuzzle")
            with open(path, "w") as f:
                f.write(xml)
            puzzle = burrtools.load(path)

        problem = puzzle.problems[0]
        problem.set_piece_count(puzzle.shapes[0], 2)
        self.assertEqual(len(list(problem.solve(disassemble=True))), 1)

    def test_create_puzzle_programmatically(self):
        import tempfile
        puzzle = burrtools.Puzzle()
        puzzle.comment = "Programmatic 2x2x2 puzzle"
        self.assertEqual(puzzle.comment, "Programmatic 2x2x2 puzzle")

        # Add target shape (2x2x2 filled cube)
        target = puzzle.add_shape(2, 2, 2, name="cube")
        target.fill([(x, y, z) for x in range(2) for y in range(2) for z in range(2)])
        self.assertEqual(target.count_filled(), 8)
        self.assertEqual(target.name, "cube")
        self.assertEqual(target.dimensions, (2, 2, 2))

        # Add piece shape (1x2x2 slab)
        piece = puzzle.add_shape(1, 2, 2, name="slab")
        piece.fill([(0, y, z) for y in range(2) for z in range(2)])
        self.assertEqual(piece.count_filled(), 4)
        self.assertEqual(piece.name, "slab")

        # Add problem
        problem = puzzle.add_problem(name="assemble 2x2x2")
        self.assertEqual(problem.name, "assemble 2x2x2")
        problem.set_result(target)
        self.assertEqual(problem.result_shape_index, target.index)
        problem.set_piece_count(piece, 2)
        self.assertEqual(problem.get_piece_min(piece.index), 2)
        self.assertEqual(problem.get_piece_max(piece.index), 2)

        # Solve in-memory
        solutions = list(problem.solve(disassemble=False))
        self.assertGreater(len(solutions), 0)
        for sol in solutions:
            self.assertEqual(len(sol.placements), 2)
            for p in sol.placements:
                self.assertTrue(p.is_placed)

        # Save and reload
        with tempfile.NamedTemporaryFile(suffix=".xmpuzzle", delete=False) as f:
            tmp_path = f.name
        try:
            puzzle.save(tmp_path)
            loaded = burrtools.load(tmp_path)
            self.assertEqual(loaded.comment, "Programmatic 2x2x2 puzzle")
            self.assertEqual(loaded.num_shapes, 2)
            self.assertEqual(loaded.num_problems, 1)
            loaded_prob = loaded.problems[0]
            self.assertEqual(loaded_prob.name, "assemble 2x2x2")
            loaded_solutions = list(loaded_prob.solve(disassemble=False))
            self.assertEqual(len(loaded_solutions), len(solutions))
        finally:
            if os.path.exists(tmp_path):
                os.remove(tmp_path)

    def test_immediate_stop(self):
        """Stopping ends the search promptly and the iterator terminates.

        This used to assert that next() raises StopIteration immediately,
        which is racy and failed intermittently on CI. The worker thread
        starts solving when the iterator is CONSTRUCTED, not when it is
        first consumed, and stop() does not discard what the worker has
        already queued. So whether anything comes back depends purely on
        which thread wins -- measured locally, inserting a 1ms delay before
        stop() flipped it from 0/100 results to 99/100.

        Returning already-found results is the defensible behaviour: the
        search was stopped, but what it had produced is not thrown away.
        So the guarantee worth asserting is not "nothing comes back", it is
        that the search really stopped -- the iterator terminates, and it
        does not run to completion.

        That assertion is safe whatever the timing, because the worker's
        queue is bounded (MAX_QUEUE_SIZE = 4) and it blocks once full. With
        no consumer running it therefore cannot get past four results, and
        this fixture has twelve. Measured across delays from 0 to 500ms
        before stop(), the count after stopping is 0 or 4 and never 12.
        """
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]

        # how many assemblies a complete run of this problem yields
        total = len(list(prob.solve(disassemble=False)))
        self.assertGreater(total, 1, "fixture must have room to stop early")

        it = prob.solve(disassemble=False)
        it.stop()

        # terminates rather than hanging, and yields at most what was
        # already queued -- never the whole search
        produced = list(it)
        self.assertLess(len(produced), total)

        # and it stays exhausted
        with self.assertRaises(StopIteration):
            next(it)

    def test_iterator_iterations_live_and_finished(self):
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]
        it = prob.solve(disassemble=False)
        sol = next(it)
        self.assertIsNotNone(sol)
        live_iters = it.iterations
        self.assertGreater(live_iters, 0)
        for _ in it:
            pass
        self.assertGreaterEqual(it.iterations, live_iters)

    def test_solve_threads(self):
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]

        # Default (auto / all threads)
        asms_default = list(prob.solve(disassemble=False))
        self.assertEqual(len(asms_default), 12)

        # 1 thread
        asms_single = list(prob.solve(disassemble=False, threads=1))
        self.assertEqual(len(asms_single), 12)

        # 4 threads
        asms_multi = list(prob.solve(disassemble=False, threads=4))
        self.assertEqual(len(asms_multi), 12)

    def test_solve_invalid_config_raises_value_error(self):
        from unittest import mock
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]

        with self.assertRaises(ValueError):
            prob.solve(disassemble=False, threads=5000)

        with mock.patch.dict(os.environ, {"BURRTOOLS_THREADS": "not_a_number"}):
            with self.assertRaises(ValueError):
                prob.solve(disassemble=False)

        with mock.patch.dict(os.environ, {"BURRTOOLS_NO_SIMD": "1"}):
            with self.assertRaises(ValueError):
                prob.solve(disassemble=False)

    def test_keep_options_are_gone(self):
        # keep_mirror= and keep_rotations= (v0.8.0) were removed: duplicates are always removed
        puzzle = burrtools.load(self.puzzle_path)
        prob = puzzle.problems[0]
        for kw in ("keep_mirror", "keep_rotations"):
            with self.assertRaises(TypeError):
                prob.solve(disassemble=False, **{kw: False})
        # nor does a positional call written for them set threads= instead
        with self.assertRaises(TypeError):
            prob.solve(False, False, True)

if __name__ == "__main__":
    unittest.main()


