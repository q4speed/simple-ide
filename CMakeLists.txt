cmake_minimum_required(VERSION 3.20)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
project(SimpleIDE VERSION 0.1.99 LANGUAGES C CXX)

include(CTest)
find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Network)
include(cmake/JavaScriptDebugger.cmake)
find_package(SQLite3 REQUIRED)
if(NOT TARGET SQLite3::SQLite3)
  add_library(SQLite3::SQLite3 ALIAS SQLite::SQLite3)
endif()
find_path(QSCI_INCLUDE Qsci/qsciscintilla.h HINTS ${Qt6Widgets_INCLUDE_DIRS} PATH_SUFFIXES qt6 REQUIRED)
find_library(QSCI_LIBRARY NAMES qscintilla2_qt6 qscintilla2-qt6 REQUIRED)

add_library(ide_vterm STATIC
  third_party/libvterm/src/encoding.c third_party/libvterm/src/keyboard.c third_party/libvterm/src/mouse.c
  third_party/libvterm/src/parser.c third_party/libvterm/src/pen.c third_party/libvterm/src/screen.c
  third_party/libvterm/src/state.c third_party/libvterm/src/unicode.c third_party/libvterm/src/vterm.c)
set_target_properties(ide_vterm PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
target_include_directories(ide_vterm PUBLIC third_party/libvterm/include)

include(cmake/Core.cmake)
include(cmake/Desktop.cmake)

qt_add_executable(simple_ide MACOSX_BUNDLE WIN32 src/desktop/main.cpp)
target_compile_definitions(simple_ide PRIVATE IDE_VERSION="${PROJECT_VERSION}")
target_compile_features(simple_ide PRIVATE cxx_std_20)
target_include_directories(simple_ide PRIVATE ${QSCI_INCLUDE})
target_link_libraries(simple_ide PRIVATE ide_project_ui)
if(APPLE)
  set_source_files_properties(resources/icons/simple-ide.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(simple_ide PRIVATE resources/icons/simple-ide.icns)
  set_target_properties(simple_ide PROPERTIES MACOSX_BUNDLE_ICON_FILE simple-ide.icns)
elseif(WIN32)
  enable_language(RC)
  configure_file(packaging/windows/app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)
  target_sources(simple_ide PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/app.rc")
else()
  include(GNUInstallDirs)
  install(TARGETS simple_ide RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
  install(FILES packaging/linux/org.simpleide.desktop DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
  foreach(icon_size 16 24 32 48 64 96 128 256 512 1024)
    install(FILES "resources/icons/png/${icon_size}.png"
      DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/${icon_size}x${icon_size}/apps"
      RENAME org.simpleide.desktop.png)
  endforeach()
endif()
qt_add_resources(simple_ide app_icon PREFIX "/app/icons" BASE resources/icons
  FILES resources/icons/simple-ide.png)

if(APPLE)
  add_custom_command(TARGET simple_ide POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${JS_DEBUG_ROOT}"
      "$<TARGET_FILE_DIR:simple_ide>/../Resources/debug/js-debug")
endif()
set_target_properties(simple_ide PROPERTIES OUTPUT_NAME "Simple IDE" MACOSX_BUNDLE_BUNDLE_NAME "Simple IDE" MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}" MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}" MACOSX_BUNDLE_GUI_IDENTIFIER "org.simpleide.desktop")
qt_add_resources(simple_ide ui_resources PREFIX "/ui" BASE resources/ui
  FILES resources/ui/chevron-down.svg resources/ui/chevron-up.svg resources/ui/chevron-down.png resources/ui/chevron-up.png)
configure_file(packaging/windows/installer.iss.in "${CMAKE_CURRENT_BINARY_DIR}/installer.iss" @ONLY)

if(BUILD_TESTING)
  include(cmake/Tests.cmake)
endif()
