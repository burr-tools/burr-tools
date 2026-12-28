# Qt GUI: map of `src/qtgui/`

| Where | What |
| :--- | :--- |
| `main.cpp` | the program: options (`--help`), start-up order and trace, the early Direct3D device, the launch update check |
| `app.{h,cpp}` | `App`, the QML singleton: owns every controller, the status sentence, internal-error rescue |
| `*controller.{h,cpp}`, `shapesmodel`, `keyboardcues`, `popupwindowstyle` | one QObject per concern (table in README); QML reaches them as `App.document`, `App.layout`, … |
| `documentcontroller` | the open document (`App.document`): open, save, undo and redo, the busy gate every edit asks, the solutions warning |
| `scenecontroller`, `viewportcontroller`, `pieceviewcontroller`, `stl/imageexportcontroller` | camera, gestures and the `SceneFrame` each view draws; `SceneController::applyStyle` is the one rule for how a voxel style is drawn; `pieceviewcontroller` is the Selected piece card's view, sharing the main view's orientation |
| `shapepicture` | a shape as a small picture from the Home angle (QPainter over `btui::shapePicture`): the Result's Change… menu |
| `editorcontroller`, `voxelgriditem`, `editcursor` | the voxel editor: tool, Mirror and Span, plane and layer, strokes, Area mode and grid size (`App.editor`); the 2D grid (QPainter); the composed edit cursors and the Edit button's glyph |
| `systempointer`, `systempointer_mac.mm` | the system's own arrow and pointer size for the edit cursors: Windows (registry scheme, `DrawIconEx`), macOS (`NSCursor`), Linux (Xcursor themes through `uicore/xcursor`) |
| `dragcursor` | `DragCursor` in QML: the closed hand while a list's item is dragged |
| `systemmotion`, `systemmotion_mac.mm` | the system's reduce-motion switch before Qt 6.12 reads it (`QAccessibilityHints`): macOS (`NSWorkspace`, watched), Windows (`SPI_GETCLIENTAREAANIMATION`); `Theme::reducedMotion` asks it |
| `windowframe` | Linux and the BSDs: the window manager's title bar dark with a dark theme -- X11's `_GTK_THEME_VARIANT`, KDE's `KDE_COLOR_SCHEME_PATH`; a light theme leaves it to the desktop. GNOME on Wayland cannot be reached (Qt's Adwaita decoration reads the portal alone) |
| `buildqueue` | work left for later (`App.builds`): `BuildQueue`, steps a gap apart after start-up; `BuildJob`, a card built in turn or when needed; `BatchedRows`, a list's rows a batch at a time; tests in `test_builds.cpp` |
| `puzzlecontroller`, `rowsmodel` | the Puzzle workspace (C16, C17): selection, the lists, each change through `btui::problemlist` as one undo step (`App.puzzle`); the 3D scene's frames are `ViewportController`'s. `RowsModel` takes rows whole, by key, or as removals and insertions at known places (the Solver's list) |
| `solvercontroller` | the Solver workspace (C19–C21): the solver thread and the background analysis, polled; the solutions, the player, the piece chips, Manage; the busy gate it sets on the document (`App.solver`) |
| `movementscontroller` | the Movements explorer (C21, `App.solver.movements`): `btui::MovementTree` as tree rows with their lines and loop lanes, the selection and the scene it leads, the hover highlight, following the player, Analyze and Analyze all on a worker thread (Stop cuts a planner run short); drawn by `MovementsPanel.qml`, the lower part of `SolverRightCard.qml` while open |
| `movelinesitem` | a Movements row's tree lines or loop lanes, one scene graph item (`MoveLines` in QML) |
| `logcontroller`, `logevent.h` | the log console (`App.log`): the entries (`btui::EventLog`) as a filtered list model, the status bar's counters, the selected entry's details; edits logged at the document's signals by comparing digests (`btui::diffOf`), undo and redo by step number; `logEvent()` is how any other controller adds an entry; Qt's messages; drawn by `LogPanel.qml` |
| `inputlog` | the log's inputs: an application event filter that opens an entry at a key or button press and closes it a moment after its release with what it did (entries made meanwhile, the watched controller properties that differ), or why nothing (`App.inputLog()`) |
| `optimizecontroller` | Optimize turns (`App.solver.optimize`): `btui::TurnOptimizer` polled, its progress and report worded; Keep goes through `SolverController::keepOptimizedTurns`; drawn by `OptimizeTurnsDialog.qml` |
| `inspectorcontroller` | the inspector (C03–C05): sections' open state, each voxel type's Transform buttons, whether an operation may run and why not, running it through `btui::shapeops`, its 3D preview |
| `voxelviewport`, `viewcubeitem`, `scenerenderer`, `offscreenrenderer`, `pipelinecache`, `earlydevice`, `shaders/` | the 3D view on QRhi: render thread, offscreen renders, pipeline cache, shaders compiled by `qsb` |
| `theme.{h,cpp}`, `resources/design-tokens.json` | every colour, size and duration of the spec, light and dark, Standard and Minimal |
| `qml/` | the QML module `BurrTools.Ui`: `Main.qml` (the window), panels, `*Dialog.qml`, primitives (`Bt*`, `IconButton`, `Segmented`, …), `Gallery.qml` |
| `qmloutlines`, `selfcheck`, `guarded.h`, `localpath.h` | developer overlay, `--self-check`, exception fence for QML entry points, file-dialog URLs to paths |
| `meson.build`, `qml/meson.build` | sources, the moc list (`qtgui_moc_headers`: every `Q_OBJECT` header), QML files, shaders, the AOT import tree |

Tests live in `test/qtgui/` (`test_qtgui.cpp`; `test_viewport.cpp`,
`test_editor.cpp`, `test_inspector.cpp`, `test_puzzle.cpp`,
`test_solver.cpp`, `test_log.cpp`,
`test_voxeltypes.cpp` -- every voxel type edited end to end --, `test_saving.cpp` -- every kind of edit
saved and read back --; `qml/tst_*.qml`; snapshots) and
`test/test_ui_*.cpp` for uicore.
