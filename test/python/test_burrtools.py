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
                    '<comment popup="">upgrade</comment><burrtools version="%s">'
                    '<meta><generator name="BurrTools" version="%s" url="https://example.org/bt"/></meta>'
                    '<grid id="bricks"/><shapes><shape id="s1"><cell n="0 0 0"/></shape></shapes>'
                    '</burrtools></puzzle>' % (version, writer))
        return path

    def test_newer_release_warns(self):
        import warnings
        with tempfile.TemporaryDirectory() as tmp:
            path = self._v3_file(tmp, "3", "999.0.0")
            with warnings.catch_warnings(record=True) as caught:
                warnings.simplefilter("always")
                puzzle = burrtools.load(path)
            self.assertEqual(puzzle.num_shapes, 1)
            self.assertEqual(len(caught), 1)
            self.assertTrue(issubclass(caught[0].category, UserWarning))
            self.assertIn("999.0.0, which is newer", str(caught[0].message))

    def test_other_format_version_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = self._v3_file(tmp, "4", "1.2.0")
            with self.assertRaises(RuntimeError) as ctx:
                burrtools.load(path)
            self.assertTrue(str(ctx.exception).startswith(
                "This puzzle file was created by BurrTools 1.2.0 in file format version 4"))

    def test_results_in_a_newer_format(self):
        import warnings
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "newer_results.xmpuzzle")
            with open(path, "w") as f:
                f.write('<burrtools version="3">'
                        '<meta><generator name="BurrTools" version="1.2.0" url="https://example.org/bt"/></meta>'
                        '<grid id="bricks"/><shapes><shape id="s1"><cell n="0 0 0"/></shape></shapes>'
                        '<problems><problem id="prob1" name="the one"><result shape="s1"/>'
                        '<parts><part id="p1" shape="s1" count="1"/></parts>'
                        '<results version="4"><solutions><solution><future/></solution></solutions></results>'
                        '</problem></problems></burrtools>')
            with self.assertRaises(RuntimeError) as ctx:
                burrtools.load(path)
            self.assertIn("allowing skipped results", str(ctx.exception))
            with warnings.catch_warnings(record=True) as caught:
                warnings.simplefilter("always")
                puzzle = burrtools.load(path, allow_skipped_results=True)
            self.assertEqual(len(caught), 1)
            self.assertIn("'the one'", str(caught[0].message))
            self.assertIsNone(puzzle.problems[0].num_solutions)

    def test_nonexistent_file(self):
        with self.assertRaises(RuntimeError):
            burrtools.load("does_not_exist_xyz.xmpuzzle")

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

    def test_an_unplaced_piece_reports_65535(self):
        # as the library does (0.8 reported 255, now a valid sphere turn)
        puzzle = burrtools.Puzzle()
        target = puzzle.add_shape(2, 1, 1)
        target.fill([(0, 0, 0), (1, 0, 0)])
        piece = puzzle.add_shape(1, 1, 1)
        piece.fill([(0, 0, 0)])
        extra = puzzle.add_shape(2, 1, 1)
        extra.fill([(0, 0, 0), (1, 0, 0)])
        problem = puzzle.add_problem()
        problem.set_result(target)
        problem.set_piece_range(piece, 0, 2)
        problem.set_piece_range(extra, 0, 1)
        unplaced = [p for sol in problem.solve(disassemble=False) for p in sol.placements if not p.is_placed]
        self.assertGreater(len(unplaced), 0)
        for p in unplaced:
            self.assertEqual(p.transformation, 65535)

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

    @staticmethod
    def _row_puzzle(grid="bricks"):
        """A shape of two cells, assembled from two single cells."""
        puzzle = (burrtools.Puzzle(grid, sectors=6, radii=[1, 2, 3]) if grid == "cylinder" else burrtools.Puzzle(grid))
        result = puzzle.add_shape(6, 6, 6, name="result")
        nx, ny, nz = result.dimensions
        cells = [(x, y, z) for x in range(nx) for y in range(ny) for z in range(nz) if result.is_cell(x, y, z)]
        result.fill(cells[:2])
        problem = puzzle.add_problem("two cells")
        problem.set_result(result)
        # one piece per cell, which fits whatever kind of cell it is
        for i, cell in enumerate(cells[:2]):
            piece = puzzle.add_shape(6, 6, 6, name="piece %d" % i)
            piece.fill([cell])
            problem.set_piece_count(piece, 1)
        return puzzle

    @staticmethod
    def _placements(solution):
        return [(p.piece_id, p.is_placed, p.x, p.y, p.z, p.transformation) for p in solution.placements]

    def _solution_key(self, s):
        return (s.assembly_number, s.solution_number, s.has_disassembly, s.level, s.total_moves, s.moves_text,
                self._placements(s))

    def test_puzzle_on_every_grid(self):
        grids = burrtools.Puzzle.grids()
        self.assertEqual(sorted(grids), ["bricks", "cairo-prism", "cylinder", "hexagonal-prism", "octahedral-tetrahedra",
                                         "rhombic-tetrahedra", "spheres", "triangular-prism"])
        for grid in grids:
            with self.subTest(grid=grid), tempfile.TemporaryDirectory() as tmp:
                puzzle = self._row_puzzle(grid)
                self.assertEqual(puzzle.grid, grid)
                problem = puzzle.problems[0]
                found = list(problem.solve(disassemble=False, store=True))
                self.assertGreater(len(found), 0)

                path = os.path.join(tmp, "p.xmpuzzle")
                puzzle.save(path)
                loaded = burrtools.load(path)
                self.assertEqual(loaded.grid, grid)
                self.assertEqual([s.count_filled() for s in loaded.shapes], [2, 1, 1])
                self.assertEqual(loaded.problems[0].solve_state, "solved")
                self.assertEqual(len(loaded.problems[0].solutions), len(found))
                again = list(loaded.problems[0].solve(disassemble=False))
                self.assertEqual(len(again), len(found))

                stl = os.path.join(tmp, "p.stl")
                loaded.shapes[0].export_stl(stl)
                self.assertGreater(os.path.getsize(stl), 84)
                loaded.problems[0].export_solution_stl(0, stl)
                self.assertGreater(os.path.getsize(stl), 84)

    def test_cylinder(self):
        puzzle = burrtools.Puzzle("cylinder", sectors=7, radii=[0, 1.5, 2])
        self.assertEqual((puzzle.sectors, puzzle.radii), (7, [0, 1.5, 2]))
        # every shape is the full circle
        self.assertEqual(puzzle.add_shape(1, 1, 4).dimensions, (7, 2, 4))
        for args in ({"sectors": 1, "radii": [1, 2]}, {"sectors": 6, "radii": [2, 1]}, {"sectors": 6, "radii": [1]}, {}):
            with self.subTest(args=args), self.assertRaises(ValueError):
                burrtools.Puzzle("cylinder", **args)
        with self.assertRaises(ValueError):
            burrtools.Puzzle("bricks", sectors=6, radii=[1, 2])
        with self.assertRaises(ValueError):
            burrtools.Puzzle("bricks").sectors

    def test_grid_argument(self):
        self.assertEqual(burrtools.Puzzle().grid, "bricks")
        self.assertEqual(burrtools.Puzzle(grid="spheres").grid, "spheres")
        with self.assertRaisesRegex(ValueError, "hexagonal-prism"):
            burrtools.Puzzle("hexagons")
        # grids are named; the numbers are the library's, not the files'
        with self.assertRaises(TypeError):
            burrtools.Puzzle(2)

    def test_cells_are_checked(self):
        shape = burrtools.Puzzle("spheres").add_shape(2, 2, 2)
        self.assertTrue(shape.is_cell(0, 0, 0))
        self.assertFalse(shape.is_cell(1, 0, 0))
        for change in (lambda: shape.set(1, 0, 0, 1), lambda: shape.set_state(1, 0, 0, 1),
                       lambda: shape.fill([(0, 0, 0), (1, 0, 0)]), lambda: shape.set_color(0, 0, 0, 64)):
            with self.assertRaises(ValueError):
                change()
        self.assertEqual(shape.count_filled(), 0)
        for access in (lambda: shape.get(2, 0, 0), lambda: shape.set(0, 2, 0, 1), lambda: shape.fill([(0, 0, 2)])):
            with self.assertRaises(IndexError):
                access()

    def test_store_save_load(self):
        for disassemble in (True, False):
            with self.subTest(disassemble=disassemble), tempfile.TemporaryDirectory() as tmp:
                puzzle = burrtools.load(self.puzzle_path)
                problem = puzzle.problems[0]
                problem.clear_solutions()
                self.assertEqual(problem.solve_state, "unsolved")
                self.assertIsNone(problem.num_assemblies)

                # not stored unless asked for
                list(problem.solve(disassemble=disassemble))
                self.assertEqual(problem.solve_state, "unsolved")
                self.assertEqual(problem.solutions, [])

                found = list(problem.solve(disassemble=disassemble, store=True))
                self.assertEqual(len(found), 1 if disassemble else 12)
                self.assertEqual(problem.solve_state, "solved")
                self.assertEqual(problem.num_assemblies, 12)
                self.assertEqual(problem.num_solutions, 1 if disassemble else 0)
                keys = [self._solution_key(s) for s in found]
                self.assertEqual([self._solution_key(s) for s in problem.solutions], keys)

                path = os.path.join(tmp, "stored.xmpuzzle")
                puzzle.save(path)
                loaded = burrtools.load(path).problems[0]
                self.assertEqual(loaded.solve_state, "solved")
                self.assertEqual(loaded.num_assemblies, 12)
                self.assertEqual([self._solution_key(s) for s in loaded.solutions], keys)

                with self.assertRaisesRegex(RuntimeError, "clear_solutions"):
                    loaded.solve(store=True)
                loaded.clear_solutions()
                self.assertEqual(len(list(loaded.solve(disassemble=disassemble, store=True))), len(found))

    def test_store_limit(self):
        problem = burrtools.load(self.puzzle_path).problems[0]
        problem.clear_solutions()
        self.assertEqual(len(list(problem.solve(disassemble=False, store=True, store_limit=5))), 12)
        self.assertEqual(problem.num_assemblies, 12)
        self.assertLessEqual(len(problem.solutions), 5)
        self.assertGreater(len(problem.solutions), 0)

    def test_stored_search_is_continued(self):
        def stop(it):
            it.stop()
            with self.assertRaises(StopIteration):
                next(it)

        for how in ("stop", "drop"):
            with self.subTest(how=how), tempfile.TemporaryDirectory() as tmp:
                puzzle = burrtools.load(self.puzzle_path)
                problem = puzzle.problems[0]
                problem.clear_solutions()
                it = problem.solve(disassemble=False, threads=1, store=True)
                next(it)
                if how == "stop":
                    stop(it)
                else:
                    del it
                # 12 in all; at most the queue's and the one in flight are stored beyond the one taken
                stored = problem.num_assemblies
                self.assertEqual(problem.solve_state, "solving")
                self.assertGreaterEqual(stored, 1)
                self.assertLess(stored, 12)
                self.assertEqual(len(problem.solutions), stored)

                path = os.path.join(tmp, "paused.xmpuzzle")
                puzzle.save(path)
                for p in (burrtools.load(path).problems[0], problem):
                    rest = list(p.solve(disassemble=False, store=True))
                    self.assertEqual(len(rest), 12 - stored)
                    self.assertEqual([s.assembly_number for s in rest], list(range(stored + 1, 13)))
                    self.assertEqual(p.solve_state, "solved")
                    self.assertEqual(p.num_assemblies, 12)
                    self.assertEqual(len({tuple(self._placements(s)) for s in p.solutions}), 12)

    def test_stop_from_another_thread(self):
        import threading
        for _ in range(20):
            problem = burrtools.load(self.puzzle_path).problems[0]
            problem.clear_solutions()
            it = problem.solve(disassemble=False, store=True)
            stopper = threading.Thread(target=it.stop)
            next(it)
            stopper.start()
            for _ in it:
                pass
            stopper.join()
            self.assertIn(problem.solve_state, ("solving", "solved"))
            self.assertEqual(len(problem.solutions), problem.num_assemblies)
            if problem.solve_state == "solving":
                list(problem.solve(disassemble=False, store=True))
            self.assertEqual(problem.num_assemblies, 12)

    def test_stop_in_a_signal_handler(self):
        import signal
        problem = burrtools.load(self.puzzle_path).problems[0]
        problem.clear_solutions()
        it = problem.solve(disassemble=True, threads=1, store=True)
        old = signal.signal(signal.SIGINT, lambda *_: it.stop())
        try:
            signal.raise_signal(signal.SIGINT)
            self.assertEqual(list(it), [])
        finally:
            signal.signal(signal.SIGINT, old)
        # and one that arrives while next() waits
        timer_puzzle = burrtools.load(self.puzzle_path)
        problem = timer_puzzle.problems[0]
        problem.clear_solutions()
        it = problem.solve(disassemble=True, threads=1, store=True)
        if hasattr(signal, "setitimer"):
            old = signal.signal(signal.SIGALRM, lambda *_: it.stop())
            try:
                signal.setitimer(signal.ITIMER_REAL, 0.02)
                list(it)
            finally:
                signal.setitimer(signal.ITIMER_REAL, 0)
                signal.signal(signal.SIGALRM, old)
            # paused (or done, on a fast machine); continuing gives what one run gives
            self.assertIn(problem.solve_state, ("solving", "solved"))
            if problem.solve_state == "solving":
                list(problem.solve(disassemble=True, threads=1, store=True))
            self.assertEqual(problem.solve_state, "solved")
            whole = burrtools.load(self.puzzle_path).problems[0]
            whole.clear_solutions()
            list(whole.solve(disassemble=True, threads=1, store=True))
            self.assertEqual(problem.num_solutions, whole.num_solutions)

    def test_single_piece(self):
        # comes apart without a move: a solution, as in the GUIs
        puzzle = burrtools.Puzzle()
        shape = puzzle.add_shape(1, 1, 1)
        shape.fill([(0, 0, 0)])
        problem = puzzle.add_problem()
        problem.set_result(shape)
        problem.set_piece_count(shape, 1)
        for store in (False, True):
            found = list(problem.solve(disassemble=True, store=store))
            self.assertEqual([(s.solution_number, s.has_disassembly) for s in found], [(1, False)])
        self.assertEqual(problem.num_solutions, 1)
        self.assertEqual(len(problem.solutions), 1)

    def test_edits_and_stored_results(self):
        puzzle = self._row_puzzle()
        problem = puzzle.problems[0]
        result, piece = puzzle.shapes[0], puzzle.shapes[1]
        unused = puzzle.add_shape(1, 1, 1)

        it = problem.solve(disassemble=False, store=True)
        for edit in (lambda: piece.set(5, 5, 5, 1), lambda: result.fill([(5, 5, 5)]),
                     lambda: problem.set_piece_count(piece, 2), lambda: problem.set_result(piece),
                     lambda: setattr(problem, "rotation_model", (0.1, 0.0)), problem.clear_solutions,
                     lambda: problem.solve(disassemble=False, store=True),
                     lambda: puzzle.save(os.path.join(tempfile.gettempdir(), "never_written.xmpuzzle"))):
            with self.assertRaisesRegex(RuntimeError, "store=True"):
                edit()
        unused.set(0, 0, 0, 1)
        list(it)
        self.assertEqual(problem.solve_state, "solved")

        # what changes nothing, or a shape the problem does not use, keeps the results
        piece.set(0, 0, 0, piece.get(0, 0, 0))
        unused.set(0, 0, 0, 0)
        self.assertEqual(problem.solve_state, "solved")
        self.assertGreater(len(problem.solutions), 0)
        # as in the GUIs, another shape has no results
        piece.set(5, 5, 5, 1)
        self.assertEqual(problem.solve_state, "unsolved")
        self.assertEqual(problem.solutions, [])

    @staticmethod
    def _triangles(path):
        with open(path, "rb") as f:
            data = f.read()
        count = int.from_bytes(data[80:84], "little")
        assert len(data) == 84 + 50 * count
        return count

    def test_stl_export(self):
        puzzle = burrtools.load(self.puzzle_path)
        problem = puzzle.problems[0]
        problem.clear_solutions()
        list(problem.solve(store=True))
        placed = [s for s in puzzle.shapes if problem.get_piece_max(s.index) > 0]
        placed[0].name = "a b"
        placed[1].name = "a_b"

        with tempfile.TemporaryDirectory() as tmp:
            files = problem.export_pieces_stl(0, tmp)
            self.assertEqual(len(files), len(placed))
            self.assertEqual(sorted(os.listdir(tmp)), sorted(os.path.basename(f) for f in files))
            self.assertEqual([os.path.basename(f) for f in files[:2]],
                             ["S%d_a_b.stl" % (s.index + 1) for s in placed[:2]])

            one = os.path.join(tmp, "one", os.path.basename(files[0]))
            os.mkdir(os.path.dirname(one))
            placed[0].export_stl(one)
            with open(one, "rb") as a, open(files[0], "rb") as b:
                self.assertEqual(a.read(), b.read())

            # every piece is in the assembled file as a solid of its own
            together = os.path.join(tmp, "all.stl")
            problem.export_solution_stl(0, together)
            self.assertEqual(self._triangles(together), sum(self._triangles(f) for f in files))

            text = os.path.join(tmp, "text.stl")
            placed[0].export_stl(text, binary=False)
            with open(text) as f:
                self.assertTrue(f.read().startswith("solid text.stl"))

            with self.assertRaises(IndexError):
                problem.export_solution_stl(1, together)
            with self.assertRaisesRegex(RuntimeError, "Could not open"):
                placed[0].export_stl(os.path.join(tmp, "missing", "x.stl"))

    def test_stl_parameters(self):
        puzzle = self._row_puzzle()
        defaults = puzzle.stl_parameters()
        self.assertIn("Unit Size", defaults)
        shape = puzzle.shapes[0]
        with tempfile.TemporaryDirectory() as tmp:
            path = os.path.join(tmp, "s.stl")

            def written(**kw):
                shape.export_stl(path, **kw)
                with open(path, "rb") as f:
                    return f.read()

            self.assertEqual(written(), written(parameters=defaults))
            self.assertNotEqual(written(), written(parameters={"Unit Size": 2 * defaults["Unit Size"]}))
            with self.assertRaisesRegex(ValueError, "Unit Size"):
                written(parameters={"unit": 1})
            for bad in (-1, float("nan")):
                with self.assertRaises(ValueError):
                    written(parameters={"Bevel": bad})
            # beyond a kilometre the mesh gets no normals; a switch is 0 or 1
            with self.assertRaisesRegex(ValueError, "Unit Size"):
                written(parameters={"Unit Size": 1e20})
            with self.assertRaisesRegex(ValueError, "Interior chamfers"):
                written(parameters={"Interior chamfers": 2})
            written(parameters={"Interior chamfers": 1})

        # bevel and offset are those of the pieces the turns are checked for
        prob = puzzle.problems[0]
        self.assertEqual(prob.stl_parameters(), defaults)
        prob.rotation_model = (0.1, 0.05)
        p = prob.stl_parameters()
        self.assertAlmostEqual(p["Bevel"], 0.05 * p["Unit Size"])
        self.assertAlmostEqual(p["Offset"], 0.1 * p["Unit Size"] / 2)
        # shapes are shared between problems: they keep the exporter's
        self.assertEqual(puzzle.stl_parameters(), defaults)

if __name__ == "__main__":
    unittest.main()
