find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Concurrent Qml Quick QuickControls2 Test)

# Shared native + cross-platform core, used by the app and the tests.
add_library(mac_storage STATIC storage.cpp ../desktop/storage.cpp ../src/imageinfo.cpp
    ../src/imagetools.cpp
    ../desktop/operations.cpp ../src/plist.cpp ../src/opencore.cpp
    ../src/efibuild.cpp ../src/hackmatch.cpp ../src/updater.cpp ../src/efimanager.cpp ../src/efisnapshot.cpp
    ../src/macosdownload.cpp ../src/osdetect.cpp ../src/passwordtools.cpp
    ../src/unattend.cpp ../src/filepicker.h)
target_include_directories(mac_storage PUBLIC ../desktop ../src)
target_link_libraries(mac_storage PUBLIC Qt6::Core)
if(APPLE)
    target_link_libraries(mac_storage PUBLIC "-framework IOKit")
endif()

# The premium QML interface, the same pages as the Linux edition.
add_executable(gcp-usb-tools MACOSX_BUNDLE
    ../src/hardwarereport.cpp ../desktop/qmain.cpp ../desktop/desktopbackend.cpp ../desktop/theme.cpp ../desktop/theme_mac.mm
    ../desktop/desktopfilepicker.cpp ../desktop/hwscan_mac.mm ../src/translator.cpp
    ../src/aiassistant.cpp ../src/resources.qrc gcp-usb-tools.icns)
set_source_files_properties(gcp-usb-tools.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
target_link_libraries(gcp-usb-tools PRIVATE mac_storage
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Concurrent Qt6::Qml Qt6::Quick Qt6::QuickControls2)
if(APPLE)
    target_link_libraries(gcp-usb-tools PRIVATE "-framework AppKit" "-framework IOKit" "-framework CoreFoundation")
endif()
set_target_properties(gcp-usb-tools PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "GCP-USB-TOOLS"
    MACOSX_BUNDLE_ICON_FILE "gcp-usb-tools.icns"
    MACOSX_BUNDLE_GUI_IDENTIFIER "br.com.gestaoculturalpro.gcp-usb-tools"
    MACOSX_BUNDLE_COPYRIGHT "Bruno Albertini | Gestão Cultural Pro"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "1.3.2"
    MACOSX_BUNDLE_BUNDLE_VERSION "1.3.2")

add_executable(mac_storage_tests storage_tests.cpp)
target_link_libraries(mac_storage_tests PRIVATE mac_storage Qt6::Test)
add_test(NAME mac_storage_tests COMMAND mac_storage_tests)

add_executable(operations_tests ../desktop/operations_tests.cpp)
target_link_libraries(operations_tests PRIVATE mac_storage Qt6::Test)
add_test(NAME operations_tests COMMAND operations_tests)

add_executable(virtual_disk_test ../desktop/virtual_disk_test.cpp)
target_link_libraries(virtual_disk_test PRIVATE mac_storage)

if(APPLE)
    add_test(NAME user_session_format COMMAND virtual_disk_test --format-only)
endif()

include(../tests/hardware.cmake)
