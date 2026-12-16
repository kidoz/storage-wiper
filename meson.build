project(
  'storage_wiper',
  'cpp',
  version: '1.7.1',
  license: 'MIT',
  default_options: [
    'cpp_std=c++23',
    'warning_level=3',      # Enables -Wall -Wextra
    'werror=true',          # Treat warnings as errors
    'buildtype=release',
    'b_ndebug=if-release',
    'b_pie=true',
    'optimization=3',       # -O3 for release builds
  ],
  meson_version: '>=0.59.0'
)

# Project information
project_description = 'Secure disk wiping tool with GTK4/libadwaita interface'

# Compiler
cpp = meson.get_compiler('cpp')

# Additional compiler flags (not covered by warning_level)
add_project_arguments(
  cpp.get_supported_arguments([
    '-Wpedantic',
    '-Wno-c2y-extensions',
  ]),
  language: 'cpp'
)
add_project_link_arguments(
  cpp.get_supported_link_arguments([
    '-Wl,-z,relro,-z,now',
  ]),
  language: 'cpp'
)

# Dependencies
gtk4_dep = dependency('gtk4', version: '>=4.0', required: true)
gtkmm_dep = dependency('gtkmm-4.0', version: '>=4.6', required: true)
adwaita_dep = dependency('libadwaita-1', version: '>=1.5', required: true)
polkit_dep = dependency('polkit-gobject-1', required: true)
gio_dep = dependency('gio-2.0', required: true)
blkid_dep = dependency('blkid', required: true)

# Generate config header with version info
config_data = configuration_data()
config_data.set_quoted('PROJECT_VERSION', meson.project_version())
config_data.set_quoted('PROJECT_NAME', meson.project_name())
configure_file(
  output: 'config.h',
  configuration: config_data
)

# GNOME module for GResource compilation
gnome = import('gnome')

# Compile GResource bundle
resources = gnome.compile_resources(
  'storage-wiper-resources',
  'data/resources/storage-wiper.gresource.xml',
  source_dir: 'data/resources',
  c_name: 'storage_wiper'
)

viewmodel_sources = files(
  'src/viewmodels/MainViewModel.cpp',
  'src/viewmodels/ViewModelTasks.cpp',
  'src/viewmodels/WipeJobTracker.cpp',
  'src/viewmodels/WipeCertificateWriter.cpp',
)

# Source files for main GUI application
sources = files(
  'src/main.cpp',
  'src/Application.cpp',
  'src/views/MainWindow.cpp',
  'src/views/MainWindowContent.cpp',
  'src/views/DiskRow.cpp',
  'src/views/AlgorithmRow.cpp',
  'src/services/DBusClient.cpp',
) + viewmodel_sources

# Source files shared between GUI and helper (algorithms)
shared_sources = files(
  'src/algorithms/ZeroFillAlgorithm.cpp',
  'src/algorithms/RandomFillAlgorithm.cpp',
  'src/algorithms/DoD522022MAlgorithm.cpp',
  'src/algorithms/SchneierAlgorithm.cpp',
  'src/algorithms/VSITRAlgorithm.cpp',
  'src/algorithms/GutmannAlgorithm.cpp',
  'src/algorithms/GOSTAlgorithm.cpp',
  'src/algorithms/ATASecureEraseAlgorithm.cpp',
  'src/algorithms/NvmeSanitize.cpp',
  'src/algorithms/VerificationHelper.cpp',
)

# Utility sources (shared)
util_sources = files(
  'src/util/Logger.cpp',
  'src/util/SecureRandom.cpp',
  'src/util/AppSettings.cpp',
  'src/util/WipeCertificate.cpp',
)

wipe_service_sources = files(
  'src/helper/services/WipeService.cpp',
  'src/helper/services/WipePlanner.cpp',
  'src/helper/services/WipeExecutor.cpp',
  'src/helper/services/WipeOperationManager.cpp',
)

# Source files for privileged helper
helper_sources = files(
  'src/helper/main.cpp',
  'src/helper/services/DiskService.cpp',
  'src/helper/services/SmartService.cpp',
) + wipe_service_sources

# CLI sources
cli_sources = files(
  'src/cli/main.cpp',
  'src/cli/CliApplication.cpp',
  'src/cli/ProgressDisplay.cpp',
  'src/services/DBusClient.cpp',
)

# Header files (for IDE support)
headers = files(
  'src/Application.hpp',
  # Core infrastructure
  'src/core/Command.hpp',
  'src/core/Observable.hpp',
  # Dependency injection
  'src/di/Container.hpp',
  # Models
  'src/models/DiskInfo.hpp',
  'src/models/ViewTypes.hpp',
  'src/models/WipeTypes.hpp',
  # Services
  'src/services/IDiskService.hpp',
  'src/services/IWipeService.hpp',
  'src/helper/services/DiskService.hpp',
  'src/helper/services/WipeService.hpp',
  'src/helper/services/WipePlanner.hpp',
  'src/helper/services/WipeExecutor.hpp',
  'src/helper/services/WipeOperationManager.hpp',
  'src/services/DBusClient.hpp',
  'src/services/DBusSignatures.hpp',
  # ViewModels
  'src/viewmodels/MainViewModel.hpp',
  'src/viewmodels/ViewModelTasks.hpp',
  'src/viewmodels/WipeJobTracker.hpp',
  'src/viewmodels/WipeCertificateWriter.hpp',
  # Views
  'src/views/AlgorithmRow.hpp',
  'src/views/DiskRow.hpp',
  'src/views/MainWindow.hpp',
  'src/views/MainWindowContent.hpp',
  # Algorithms
  'src/algorithms/IWipeAlgorithm.hpp',
  'src/algorithms/NvmeSanitize.hpp',
  'src/algorithms/ZeroFillAlgorithm.hpp',
  'src/algorithms/RandomFillAlgorithm.hpp',
  'src/algorithms/DoD522022MAlgorithm.hpp',
  'src/algorithms/SchneierAlgorithm.hpp',
  'src/algorithms/VSITRAlgorithm.hpp',
  'src/algorithms/GutmannAlgorithm.hpp',
  'src/algorithms/GOSTAlgorithm.hpp',
  'src/algorithms/ATASecureEraseAlgorithm.hpp',
  # Utilities
  'src/util/AppSettings.hpp',
  'src/util/FileDescriptor.hpp',
  'src/util/Result.hpp',
  'src/util/Logger.hpp',
  'src/util/WipeCertificate.hpp',
  # Helper services
  'src/helper/services/SmartService.hpp',
  # Algorithms
  'src/algorithms/VerificationHelper.hpp',
  # CLI
  'src/cli/CliApplication.hpp',
  'src/cli/ProgressDisplay.hpp',
)

# Include directories
inc = include_directories('src')

# Main GUI application
dbus_bindings = custom_target(
  'helper-bindings',
  input: 'data/dbus/su.kidoz.storage_wiper.Helper.xml',
  output: 'DBusBindings.hpp',
  command: [find_program('python3'), files('scripts/generate_dbus.py'), '@INPUT@', '@OUTPUT@']
)

executable(
  'storage_wiper',
  dbus_bindings,
  sources,
  shared_sources,
  util_sources,
  resources,
  include_directories: inc,
  dependencies: [gtk4_dep, gtkmm_dep, adwaita_dep, gio_dep],
  install: true,
  cpp_args: []
)

# Privileged helper daemon
executable(
  'storage-wiper-helper',
  dbus_bindings,
  helper_sources,
  shared_sources,
  util_sources,
  include_directories: inc,
  dependencies: [gio_dep, polkit_dep, blkid_dep],
  install: true,
  install_dir: get_option('libdir') / 'storage-wiper',
  cpp_args: []
)

# CLI application
executable(
  'storage-wiper-cli',
  dbus_bindings,
  cli_sources,
  util_sources,
  include_directories: inc,
  dependencies: [gio_dep],
  install: true,
  cpp_args: []
)

# Desktop file installation
install_data(
  'data/su.kidoz.storage_wiper.desktop',
  install_dir: get_option('datadir') / 'applications'
)

# Icon installation
install_data(
  'data/resources/icons/hicolor/scalable/apps/storage-wiper.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/scalable/apps'
)

install_data(
  'data/resources/icons/hicolor/symbolic/apps/storage-wiper-symbolic.svg',
  install_dir: get_option('datadir') / 'icons/hicolor/symbolic/apps'
)

# PolicyKit policy installation (for D-Bus helper authorization)
install_data(
  'data/su.kidoz.storage_wiper.policy',
  install_dir: get_option('datadir') / 'polkit-1/actions'
)

# D-Bus system service file (for on-demand helper activation)
# Use configure_file to substitute the correct libdir path
configure_file(
  input: 'data/dbus/su.kidoz.storage_wiper.Helper.service.in',
  output: 'su.kidoz.storage_wiper.Helper.service',
  configuration: {
    'LIBDIR': get_option('prefix') / get_option('libdir')
  },
  install: true,
  install_dir: get_option('datadir') / 'dbus-1/system-services'
)

# D-Bus system bus configuration (allows service to use system bus)
install_data(
  'data/dbus/su.kidoz.storage_wiper.Helper.conf',
  install_dir: get_option('datadir') / 'dbus-1/system.d'
)

# Systemd service file for D-Bus helper
systemd_system_unit_dir = get_option('systemd_system_unit_dir')
if systemd_system_unit_dir == ''
  systemd_system_unit_dir = get_option('libdir') / 'systemd/system'
endif
configure_file(
  input: 'data/dbus/storage-wiper-helper.service.in',
  output: 'storage-wiper-helper.service',
  configuration: {
    'LIBDIR': get_option('prefix') / get_option('libdir')
  },
  install: true,
  install_dir: systemd_system_unit_dir
)

# AppStream metainfo for software centers (GNOME Software, KDE Discover)
install_data(
  'data/su.kidoz.storage_wiper.metainfo.xml',
  install_dir: get_option('datadir') / 'metainfo'
)

# All source files for static analysis
all_sources = sources + shared_sources + util_sources + helper_sources + cli_sources

# Optional: clang-tidy support
clang_tidy = find_program('clang-tidy', required: false)
if clang_tidy.found() and get_option('enable_clang_tidy')
  message('clang-tidy found: @0@'.format(clang_tidy.full_path()))
  run_target(
    'clang-tidy',
    command: [
      clang_tidy,
      '-p', meson.project_build_root(),
      '--header-filter=(^|.*/)src/',
      all_sources
    ]
  )
endif

# Optional: cppcheck support
cppcheck = find_program('cppcheck', required: false)
if cppcheck.found() and get_option('enable_cppcheck')
  message('cppcheck found: @0@'.format(cppcheck.full_path()))
  run_target(
    'cppcheck',
    command: [
      cppcheck,
      '--enable=warning,style,performance,portability',
      '--inline-suppr',
      '--suppressions-list=@0@/.cppcheck-suppressions'.format(meson.project_source_root()),
      '--std=c++23',
      '--project=@0@/compile_commands.json'.format(meson.project_build_root()),
    ]
  )
endif

# Optional: Clang Static Analyzer (scan-build) support
scan_build = find_program('scan-build', required: false)
if scan_build.found()
  message('scan-build found: @0@'.format(scan_build.full_path()))
endif

# ========== Testing Configuration ==========
if get_option('enable_tests')
  test_python = find_program('python3')
  test('test_runner_environment', test_python, args: files('tests/test_run_tests.py'), timeout: 30)
  test('service_integration', test_python, args: files('tests/test_service_integration.py'), timeout: 30)

  # Google Test dependencies
  gtest_dep = dependency('gtest', required: true)
  gmock_dep = dependency('gmock', required: true)

  auth_test_exe = executable(
    'storage_wiper_auth_tests',
    files('tests/test_main.cpp', 'tests/unit/services/HelperAuthorizationTest.cpp'),
    include_directories: include_directories('src', 'tests'),
    dependencies: [gtest_dep, gmock_dep, gio_dep, polkit_dep],
    install: false
  )
  test('helper_authorization_tests', auth_test_exe, timeout: 30)

  # Test sources
  test_sources = files(
    'tests/test_main.cpp',
    'tests/unit/di/ContainerTest.cpp',
    'tests/unit/algorithms/ZeroFillAlgorithmTest.cpp',
    'tests/unit/algorithms/RandomFillAlgorithmTest.cpp',
    'tests/unit/algorithms/DoD522022MAlgorithmTest.cpp',
    'tests/unit/algorithms/SchneierAlgorithmTest.cpp',
    'tests/unit/algorithms/VSITRAlgorithmTest.cpp',
    'tests/unit/algorithms/GOSTAlgorithmTest.cpp',
    'tests/unit/algorithms/GutmannAlgorithmTest.cpp',
    'tests/unit/algorithms/ATASecureEraseAlgorithmTest.cpp',
    'tests/unit/algorithms/NvmeSanitizeTest.cpp',
    'tests/unit/algorithms/VerificationHelperTest.cpp',
    'tests/unit/services/WipeServiceTest.cpp',
    'tests/unit/services/WipeOperationManagerTest.cpp',
    'tests/unit/services/WipePlanTest.cpp',
    'tests/unit/services/WipeJobTest.cpp',
    'tests/unit/services/DiskServiceTest.cpp',
    'tests/unit/services/DevicePathMatcherTest.cpp',
    'tests/unit/services/SmartServiceTest.cpp',
    'tests/unit/util/JsonEscapeTest.cpp',
    'tests/unit/util/SecureRandomTest.cpp',
    'tests/unit/util/AppSettingsTest.cpp',
    'tests/unit/util/WipeCertificateTest.cpp',
    'tests/unit/util/WriteHelpersTest.cpp',
    'tests/unit/util/LoggerTest.cpp',
    'tests/unit/viewmodels/MainViewModelTest.cpp',
    'tests/unit/viewmodels/WipeJobTrackerTest.cpp',
    'tests/unit/viewmodels/ViewModelTasksTest.cpp',
  )

  # Test include directories
  test_inc = include_directories('src', 'tests')

  # Run real window teardown and dialog callbacks against mock services.
  xvfb_run = find_program('xvfb-run', required: false)
  dbus_run_session = find_program('dbus-run-session', required: false)
  if xvfb_run.found() and dbus_run_session.found()
    gtk_test_exe = executable(
      'storage_wiper_gtk_tests',
      files('tests/test_main.cpp', 'tests/gtk/MainWindowLifecycleTest.cpp',
            'src/views/MainWindow.cpp', 'src/views/MainWindowContent.cpp',
            'src/views/DiskRow.cpp', 'src/views/AlgorithmRow.cpp',
            'src/util/AppSettings.cpp',
            'src/util/WipeCertificate.cpp', 'src/util/Logger.cpp'),
      viewmodel_sources, resources,
      include_directories: test_inc,
      dependencies: [gtest_dep, gmock_dep, gtkmm_dep, adwaita_dep, gio_dep],
      install: false
    )
    test('gtk_lifecycle_tests', xvfb_run,
      args: ['-a', dbus_run_session.full_path(), '--', gtk_test_exe], timeout: 90,
      env: ['LSAN_OPTIONS=suppressions=' + meson.project_source_root() / 'tests/gtk/lsan.supp'])
  else
    warning('GTK lifecycle tests require xvfb-run and dbus-run-session')
  endif

  # Additional sources needed for tests (not in shared_sources)
  test_extra_sources = files(
    'src/helper/services/DiskService.cpp',
    'src/helper/services/SmartService.cpp',
    'src/util/Logger.cpp',
    'src/util/SecureRandom.cpp',
    'src/util/AppSettings.cpp',
    'src/util/WipeCertificate.cpp',
  ) + wipe_service_sources + viewmodel_sources

  # Build test executable
  test_exe = executable(
    'storage_wiper_tests',
    dbus_bindings,
    test_sources,
    shared_sources,
    test_extra_sources,
    include_directories: test_inc,
    dependencies: [gtest_dep, gmock_dep, gio_dep, gtkmm_dep, blkid_dep],
    cpp_args: ['-DUNIT_TESTING'],
    install: false
  )

  # Register tests with Meson's test runner
  test('unit_tests', test_exe,
    timeout: 300,
    is_parallel: true,
    env: ['GTEST_COLOR=1']
  )

  # Run real service/algorithm code against deterministic simulated device I/O.
  # This binary alone wraps syscalls; it cannot open real block devices.
  io_test_exe = executable(
    'storage_wiper_io_tests',
    files('tests/test_main.cpp', 'tests/fixtures/FakeDeviceIO.cpp',
          'tests/unit/services/WipeServiceIoTest.cpp'),
    wipe_service_sources,
    shared_sources, util_sources,
    include_directories: test_inc,
    dependencies: [gtest_dep, gmock_dep, gio_dep, gtkmm_dep],
    link_args: ['-Wl,--wrap=open64,--wrap=close,--wrap=read,--wrap=write',
                '-Wl,--wrap=pwrite64,--wrap=lseek64,--wrap=fsync,--wrap=ioctl,--wrap=fstat64'],
    install: false
  )
  test('device_io_tests', io_test_exe, timeout: 60)

  dbus_test_exe = executable(
    'storage_wiper_dbus_tests',
    dbus_bindings,
    files('tests/test_main.cpp', 'tests/unit/services/DBusClientTest.cpp',
          'src/services/DBusClient.cpp'),
    util_sources,
    include_directories: test_inc,
    dependencies: [gtest_dep, gmock_dep, gio_dep],
    # Lets the test compare the shipped interface description with the code
    cpp_args: ['-DSOURCE_ROOT="' + meson.project_source_root() + '"'],
    install: false
  )
  test('dbus_client_tests', dbus_test_exe, timeout: 60)

  message('  Tests: enabled')
else
  message('  Tests: disabled (enable with -Denable_tests=true)')
endif

# Configuration summary
message('')
message('Configuration Summary:')
message('  Project: @0@ v@1@'.format(meson.project_name(), meson.project_version()))
message('  Build type: @0@'.format(get_option('buildtype')))
message('  C++ Standard: @0@'.format(get_option('cpp_std')))
message('  GTK4 Version: @0@'.format(gtk4_dep.version()))
message('  gtkmm4 Version: @0@'.format(gtkmm_dep.version()))
message('  Adwaita Version: @0@'.format(adwaita_dep.version()))
message('  Install prefix: @0@'.format(get_option('prefix')))
message('')
message('Static Analysis Tools:')
if clang_tidy.found()
  message('  clang-tidy: found (run: just lint or just lint-parallel)')
else
  message('  clang-tidy: not found (install clang-tools-extra)')
endif
if cppcheck.found()
  message('  cppcheck: found (run: just cppcheck)')
else
  message('  cppcheck: not found (install cppcheck)')
endif
if scan_build.found()
  message('  scan-build: found (run: just scan-build)')
else
  message('  scan-build: not found (install clang-analyzer)')
endif
message('')
message('Memory Analysis:')
valgrind = find_program('valgrind', required: false)
if valgrind.found()
  message('  valgrind: found (run: just valgrind)')
else
  message('  valgrind: not found (install valgrind)')
endif
message('  sanitizers: use just build-asan, build-ubsan, build-tsan')
message('')
