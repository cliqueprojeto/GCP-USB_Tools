cmake_minimum_required(VERSION 3.21)
project(gcp-usb-tools LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(WIN32 OR GCP_WINDOWS_PREVIEW)
  enable_testing()
  add_subdirectory(windows)
  return()
endif()

if(APPLE OR GCP_MACOS_PREVIEW)
  enable_testing()
  add_subdirectory(macos)
  return()
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Concurrent Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB gcp-usb-tools_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM gcp-usb-tools_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(gcp-usb-tools_core STATIC ${gcp-usb-tools_sources})
target_include_directories(gcp-usb-tools_core PUBLIC src)
target_link_libraries(gcp-usb-tools_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Concurrent Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(gcp-usb-tools_core PUBLIC -Wall -Wextra)

add_executable(gcp-usb-tools src/main.cpp src/resources.qrc)
target_link_libraries(gcp-usb-tools PRIVATE gcp-usb-tools_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(gcp-usb-tools_tests tests/gcp-usb-tools_tests.cpp src/resources.qrc)
target_link_libraries(gcp-usb-tools_tests PRIVATE gcp-usb-tools_core Qt6::Test)
add_test(NAME gcp-usb-tools_tests COMMAND gcp-usb-tools_tests)
set_tests_properties(gcp-usb-tools_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS gcp-usb-tools RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/gcp-usb-tools.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# The right-click quick actions in KDE-based file managers (Dolphin and the
# Folio build this machine uses read the same servicemenu format).
install(FILES share/gcp-usb-tools-servicemenu.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/kio/servicemenus)
install(FILES share/gcp-usb-tools.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/gcp-usb-tools)

include(tests/hardware.cmake)
