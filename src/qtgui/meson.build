# burrtools: the redesigned GUI. See the root meson.build for how it is
# enabled; this file is only read when Qt was found.

qt6 = import('qt6')
fs = import('fs')

# The C++ types QML sees. They are moc'ed and registered as part of the QML
# module built in qml/meson.build.
qtgui_moc_headers = files(
  'app.h',
  'buildqueue.h',
  'coloursmodel.h',
  'commandcontroller.h',
  'documentcontroller.h',
  'dragcursor.h',
  'editorcontroller.h',
  'inspectorcontroller.h',
  'imageexportcontroller.h',
  'keyboardcues.h',
  'layoutcontroller.h',
  'nativedialogs.h',
  'pieceviewcontroller.h',
  'popupwindowstyle.h',
  'scenecontroller.h',
  'settingscontroller.h',
  'puzzlecontroller.h',
  'rowsmodel.h',
  'shapepicture.h',
  'movelinesitem.h',
  'movementscontroller.h',
  'optimizecontroller.h',
  'solvercontroller.h',
  'shapesmodel.h',
  'statuscontroller.h',
  'stlexportcontroller.h',
  'puzzlecadexportcontroller.h',
  'theme.h',
  'toolscontroller.h',
  'updatecontroller.h',
  'viewcubeitem.h',
  'viewportcontroller.h',
  'voxelgriditem.h',
  'voxelviewport.h',
)

# a static Qt built without zstd cannot read resources rcc compressed with it
qt_rcc_args = qt_static ? ['--no-zstd'] : []

# Qt's build tools (qsb, qmlcachegen) are in its host bin or libexec folder
qt_bins = []
qmake = find_program('qmake6', 'qmake', required: false)
if qmake.found()
  foreach q : ['QT_HOST_BINS', 'QT_HOST_LIBEXECS']
    r = run_command(qmake, '-query', q, check: false)
    if r.returncode() == 0
      qt_bins += r.stdout().strip()
    endif
  endforeach
endif
qsb = find_program('qsb', 'qsb6', dirs: qt_bins)
python3 = find_program('python3', 'python')

subdir('qml')

# The 3D view's shaders: compiled by Qt's qsb for every graphics API QRhi
# may use (SPIR-V for Vulkan, GLSL, HLSL for Direct3D, MSL for Metal), then
# embedded as byte arrays -- meson will not hand rcc a .qrc that lists files
# made at build time.
#
# For Direct3D, qsb stores HLSL source, which Direct3D compiles when the
# pipelines are made: ~50 ms of CPU on a start without a pipeline cache
# (the first, or after an update), whatever the GPU. With the Windows SDK's
# fxc (-Ddxbc, auto: when it is found) qsb stores compiled DXBC instead.
# qsb runs fxc by name, so its folder goes on the PATH of that step.
qsb_args = ['--glsl', '100es,120,150', '--hlsl', '50', '--msl', '12']
qsb_env = environment()
qtgui_dxbc = false
if host_machine.system() == 'windows' and not get_option('dxbc').disabled()
  fxc = find_program('fxc', required: false)
  fxc_dir = ''
  if fxc.found()
    fxc_dir = fs.parent(fxc.full_path())
  else
    # the newest Windows 10/11 SDK's x64 fxc, where the SDK installs it
    r = run_command(python3, '-c', '''import glob, os
kits = os.path.join(os.environ.get("ProgramFiles(x86)", "C:/Program Files (x86)"), "Windows Kits", "10", "bin")
found = sorted(glob.glob(os.path.join(kits, "10.*", "x64", "fxc.exe")))
print(os.path.dirname(found[-1]) if found else "")''', check: false)
    fxc_dir = r.returncode() == 0 ? r.stdout().strip() : ''
  endif
  if fxc_dir != ''
    qtgui_dxbc = true
    qsb_args += ['-c']
    qsb_env.prepend('PATH', fxc_dir)
  elif get_option('dxbc').enabled()
    error('-Ddxbc=enabled: fxc not found (install the Windows SDK, or put fxc on the PATH)')
  endif
endif
summary({'Direct3D shaders': qtgui_dxbc ? 'compiled (DXBC)' : 'HLSL source'}, section: 'burrtools')

qtgui_shaders = []
foreach s : ['mesh.vert', 'mesh.frag', 'line.vert', 'line.frag', 'composite.vert', 'composite.frag']
  qtgui_shaders += custom_target(s + '.qsb',
    input: 'shaders' / s,
    output: s + '.qsb',
    env: qsb_env,
    command: [qsb, qsb_args, '-o', '@OUTPUT@', '@INPUT@'])
endforeach
qtgui_shader_src = custom_target('shaders_embed',
  input: qtgui_shaders,
  output: 'shaders_embed.cpp',
  command: [python3, files('shaders/embed_shaders.py'), '@OUTPUT@', '@INPUT@'])

qtgui_resources = qt6.compile_resources(name: 'burrtools_resources',
  extra_args: qt_rcc_args,
  sources: 'resources/resources.qrc')
# the icons and files a desktop on Linux or a BSD wants (main.cpp, filetype.cpp)
if host_machine.system() not in ['windows', 'darwin']
  qtgui_resources += qt6.compile_resources(name: 'burrtools_linux_resources',
    extra_args: qt_rcc_args,
    sources: 'resources/linux.qrc')
endif

# The menus' Windows 11 frame (popupwindowstyle.cpp) asks the desktop window
# manager for it.
qtgui_platform_deps = []
if host_machine.system() == 'windows'
  qtgui_platform_deps += cxx.find_library('dwmapi')
  # the window's Direct3D 11 device, made early (earlydevice.cpp)
  qtgui_platform_deps += [cxx.find_library('d3d11'), cxx.find_library('dxgi')]
  # the system's arrow and pointer size (systempointer.cpp), its reduce motion (systemmotion.cpp)
  qtgui_platform_deps += [cxx.find_library('user32'), cxx.find_library('advapi32')]
  # Explorer told of the puzzle files' new icon (filetype.cpp)
  qtgui_platform_deps += cxx.find_library('shell32')
endif
# Windows: the manifest naming common controls 6, for the system's task dialog
# (nativedialogs.cpp), the icons and the version, in burrtools and test_qtgui
qtgui_win_res = []
if host_machine.system() == 'windows'
  # v1.0.0-12-g1234567 -> 1,0,0,0
  version_numbers = meson.project_version().strip('v').split('-')[0].split('.')
  version_rc = configuration_data()
  version_rc.set('BT_VERSION_NUMBERS', ','.join(version_numbers + ['0']))
  version_rc.set_quoted('BT_VERSION_TEXT', meson.project_version().strip('v'))
  configure_file(output: 'burrtools_version.h', configuration: version_rc)
  qtgui_win_res = wm.compile_resources('burrtools.rc',
    depend_files: files('burrtools.manifest', 'burrtools.ico', 'burrtools-document.ico'),
    include_directories: include_directories('.'))
endif
# the system's arrow and reduce motion on macOS (*_mac.mm); elsewhere the .cpp
qtgui_platform_src = ['systemmotion.cpp', 'systempointer.cpp']
if host_machine.system() == 'darwin'
  qtgui_platform_src += ['systemmotion_mac.mm', 'systempointer_mac.mm']
  qtgui_platform_deps += [cocoa_dep]
endif
# Linux and the BSDs: the frame dark with the theme on X11 (windowframe.cpp,
# _GTK_THEME_VARIANT), with libxcb's headers; KDE's scheme needs none
if host_machine.system() not in ['windows', 'darwin']
  xcb_dep = dependency('xcb', required: false)
  if xcb_dep.found()
    qtgui_platform_deps += declare_dependency(compile_args: '-DBURRTOOLS_HAVE_XCB=1', dependencies: xcb_dep)
  endif
endif

# Everything except main(), so test_qtgui can link the same code. It is
# linked with link_whole: the QML module's type registration and compiled
# QML live in static initialisers that nothing references by name, and a
# plain static link would drop them.
libburr_qtgui = static_library('burr_qtgui', [
    'app.cpp',
    'buildqueue.cpp',
    'coloursmodel.cpp',
    'commandcontroller.cpp',
    'documentcontroller.cpp',
    'dragcursor.cpp',
    'editcursor.cpp',
    'editorcontroller.cpp',
    'inspectorcontroller.cpp',
    'earlydevice.cpp',
    'filetype.cpp',
    'iconprovider.cpp',
    'imageexportcontroller.cpp',
    'keyboardcues.cpp',
    'layoutcontroller.cpp',
    'nativedialogs.cpp',
    'offscreenrenderer.cpp',
    'pipelinecache.cpp',
    'pieceviewcontroller.cpp',
    'popupwindowstyle.cpp',
    'qmloutlines.cpp',
    'scenecontroller.cpp',
    'scenerenderer.cpp',
    'selfcheck.cpp',
    'settingscontroller.cpp',
    'puzzlecontroller.cpp',
    'rowsmodel.cpp',
    'shapepicture.cpp',
    'movelinesitem.cpp',
    'movementscontroller.cpp',
    'optimizecontroller.cpp',
    'solvercontroller.cpp',
    'shapesmodel.cpp',
    'statuscontroller.cpp',
    'stlexportcontroller.cpp',
    'puzzlecadexportcontroller.cpp',
    qtgui_platform_src,
    'theme.cpp',
    'toolscontroller.cpp',
    'updatecontroller.cpp',
    'viewcubeitem.cpp',
    'viewportcontroller.cpp',
    'voxelgriditem.cpp',
    'voxelviewport.cpp',
    'windowframe.cpp',
    httpget_files,
    updatecheck_files,
    qtgui_shader_src,
    qtgui_qmlmod,
    qtgui_qmlcache,
    qtgui_resources,
  ],
  include_directories: [inc, include_directories('.')],
  cpp_args: ['-DBURRTOOLS_VERSION="' + meson.project_version() + '"'] + qt_cpp_args,
  link_with: [libburr_uicore, libburr_core],
  dependencies: [qt6_dep, thread_dep, manifold_dep, qtgui_platform_deps, json_dep, httpget_dep],
)

# A static Qt (-Dqt_static=true): the plugins have to be linked and named
# in the program itself; scripts/qt_static_link.py works out which, from
# the static Qt's .prl files and qmlimportscanner. Everything is linked
# statically (-static), so the program needs nothing beside it. Windows only,
# as its releases are the only ones that link Qt in.
qtgui_static_sources = []
qtgui_static_link_args = []
if qt_static
  qmake = find_program('qmake6', 'qmake')
  qt_static_script = files('../../scripts/qt_static_link.py')
  qt_static_args = ['--qmake', qmake.full_path(), '--qml-root', meson.current_source_dir() / 'qml']
  qtgui_static_link_args = run_command(python3, qt_static_script, qt_static_args, '--link-args',
                                       check: true).stdout().strip().split('\n') + ['-static']
  qtgui_static_sources += configure_file(output: 'qt_static_imports.cpp',
    command: [python3, qt_static_script, qt_static_args, '--cpp', '@OUTPUT@'])
endif
