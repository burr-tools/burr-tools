# Tests of the redesigned GUI. Read only when Qt was found (root meson.build).
#
#   test_qtgui      Qt Test: the controllers, theme and icon provider, no window
#   test_qtgui_qml  Qt Quick Test: the QML shell, by the spec's object ids,
#                   and the component gallery against its reference images
#                   (snapshots/<os>/), once per device-pixel ratio
#   qtgui_smoke     the burrtools program itself, run headless
#
# Both run headless (QT_QPA_PLATFORM=offscreen) from the project root, so
# example files resolve, and are part of the fast suite: `just test` covers
# the GUI whenever it is built.

qt6_test_dep = dependency('qt6',
  modules: ['Core', 'Gui', 'Qml', 'Quick', 'QuickControls2', 'Svg', 'Test', 'QuickTest'],
  private_headers: true,
  version: '>=6.8',
  required: false,
)

if qt6_test_dep.found()

  # headless; and never Qt Quick's automatic pipeline cache, which would
  # write to the user's cache folder
  qt_test_env = ['QT_QPA_PLATFORM=offscreen', 'QSG_RHI_DISABLE_DISK_CACHE=1']

  # QtTest and QtQuickTest include Qt's QtCore umbrella header, which on its
  # own trips GCC 16's -Wsfinae-incomplete (Qt 6.11). That is Qt's header,
  # not ours -- silence exactly that warning, and only for these two
  # executables, so the --werror release build is not failed by it.
  qt_test_args = cxx.get_supported_arguments('-Wno-sfinae-incomplete')
  # the modules' defines meson leaves out for Qt's frameworks (meson.build)
  if qt_module_defines.length() > 0
    qt_test_args += ['-DQT_TESTLIB_LIB', '-DQT_QMLTEST_LIB']
  endif
  # a coverage build's counters and the sanitizers' checks slow the hot
  # loops several-fold: their time budgets are reported, not checked
  # (VERIFY_BUDGET, test_editor.cpp)
  if get_option('b_coverage') or get_option('b_sanitize') != 'none'
    qt_test_args += ['-DBURRTOOLS_INSTRUMENTED_BUILD=1']
  endif

  test_qtgui = executable('test_qtgui',
    ['test_qtgui.cpp', 'test_viewport.cpp', 'test_editor.cpp', 'test_inspector.cpp', 'test_voxeltypes.cpp',
     'test_saving.cpp', 'test_puzzle.cpp', 'test_builds.cpp', 'test_solver.cpp', 'test_loading.cpp',
     '../alloccount.cpp',
     qtgui_win_res,
     qt6.compile_moc(sources: 'test_qtgui.cpp',
                     headers: ['test_viewport.h', 'test_editor.h', 'test_inspector.h', 'test_voxeltypes.h',
                               'test_saving.h', 'test_puzzle.h', 'test_builds.h', 'test_solver.h', 'test_loading.h'],
                     dependencies: qt6_test_dep)],
    include_directories: [inc, include_directories('../../src/qtgui')],
    link_whole: libburr_qtgui,
    # the shaders' Direct3D form (src/qtgui/meson.build, -Ddxbc)
    cpp_args: qt_test_args + qt_cpp_args + (qtgui_dxbc ? ['-DBURRTOOLS_DXBC=1'] : []),
    link_args: qt_macos_args,
    build_rpath: qt_build_rpath,
    dependencies: [qt6_test_dep, thread_dep, manifold_dep, httpget_dep],
  )

  test('qtgui', test_qtgui,
    suite: 'fast',
    env: qt_test_env,
    # some 95 s on a Windows desktop; under coverage 216 s with the turning
    # solves, and over 240 s on a slow CI runner (2026-12-22)
    timeout: 480,
    workdir: meson.project_source_root())

  test_qtgui_qml = executable('test_qtgui_qml',
    ['test_qtgui_qml.cpp', 'snapshots.cpp',
     qt6.compile_moc(sources: 'test_qtgui_qml.cpp', headers: 'snapshots.h', dependencies: qt6_test_dep)],
    include_directories: [inc, include_directories('../../src/qtgui')],
    link_whole: libburr_qtgui,
    cpp_args: qt_test_args + qt_cpp_args,
    link_args: qt_macos_args,
    build_rpath: qt_build_rpath,
    dependencies: [qt6_test_dep, thread_dep, manifold_dep, httpget_dep],
  )

  # where the reference images are, and where grabs that did not match go
  qt_snapshot_env = qt_test_env + [
    'BURRTOOLS_SNAPSHOT_DIR=' + meson.current_source_dir() / 'snapshots',
    'BURRTOOLS_SNAPSHOT_OUT=' + meson.current_build_dir() / 'snapshots',
  ]

  test('qtgui_qml', test_qtgui_qml,
    args: ['-input', meson.current_source_dir() / 'qml'],
    suite: 'fast',
    env: qt_snapshot_env,
    # some 200 s on an idle Windows desktop (435 cases, 2026-12-02), 340 s on
    # one busy with other work (465 cases, 2026-12-26)
    timeout: 480,
    workdir: meson.project_source_root())

  # the gallery again at the spec's other dp ratios (P0: 1.0 / 1.5 / 2.0)
  foreach ratio : [['150', '1.5'], ['200', '2']]
    test('qtgui_gallery_' + ratio[0], test_qtgui_qml,
      args: ['-input', meson.current_source_dir() / 'qml' / 'tst_gallery.qml'],
      suite: 'fast',
      env: qt_snapshot_env + ['QT_SCALE_FACTOR=' + ratio[1]],
      timeout: 180,
      workdir: meson.project_source_root())
  endforeach

  # the application itself, started the ways CI and the documentation do
  # (scripts/qtgui_smoke.py)
  test('qtgui_smoke', python3,
    args: [meson.project_source_root() / 'scripts' / 'qtgui_smoke.py', burrtools_qt_exe],
    suite: 'fast',
    timeout: 180,
    workdir: meson.project_source_root())

  # every density token (density.md section 1) read by a component or listed
  # with the phase that builds it (scripts/check_density_tokens.py)
  test('qtgui_density_tokens', python3,
    args: [meson.project_source_root() / 'scripts' / 'check_density_tokens.py',
           '--root', meson.project_source_root()],
    suite: 'fast',
    timeout: 30)

  # how many bindings qmlcachegen leaves to the JavaScript engine, against a
  # baseline that may only go down (scripts/qml_aot_report.py; `just qml-aot`)
  test('qtgui_qml_aot', python3,
    args: [meson.project_source_root() / 'scripts' / 'qml_aot_report.py',
           '--qrc', meson.project_build_root() / 'src' / 'qtgui' / 'qml' / 'BurrTools_Ui_qml.qrc',
           '--sources', meson.project_source_root() / 'src' / 'qtgui' / 'qml',
           '--import', qtgui_qml_import_root,
           '--baseline', meson.current_source_dir() / 'qml_aot_baseline.json'],
    depends: [burrtools_qt_exe, qtgui_qml_import],
    suite: 'fast',
    timeout: 120)

else
  message('Qt Test / Qt Quick Test not found: the Qt GUI tests are skipped')
endif
