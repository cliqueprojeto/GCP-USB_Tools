find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Test)

add_library(mac_storage STATIC storage.cpp ../desktop/storage.cpp ../src/imageinfo.cpp
    ../desktop/operations.cpp ../src/plist.cpp ../src/opencore.cpp
    ../src/efibuild.cpp ../src/hackmatch.cpp ../src/updater.cpp ../src/efimanager.cpp ../src/filepicker.h)
target_include_directories(mac_storage PUBLIC ../desktop ../src)
target_link_libraries(mac_storage PUBLIC Qt6::Core)

add_executable(gcp-usb-tools MACOSX_BUNDLE ../desktop/main.cpp ../desktop/efi.cpp ../desktop/database.qrc)
target_link_libraries(gcp-usb-tools PRIVATE mac_storage Qt6::Widgets Qt6::Concurrent)
set_target_properties(gcp-usb-tools PROPERTIES
    MACOSX_BUNDLE_BUNDLE_NAME "GCP-USB-TOOLS"
    MACOSX_BUNDLE_GUI_IDENTIFIER "br.com.gestaoculturalpro.gcp-usb-tools"
    MACOSX_BUNDLE_COPYRIGHT "Bruno Albertini | Gestão Cultural Pro"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "1.1.0"
    MACOSX_BUNDLE_BUNDLE_VERSION "1.1.0")

add_executable(mac_storage_tests storage_tests.cpp)
target_link_libraries(mac_storage_tests PRIVATE mac_storage Qt6::Test)
add_test(NAME mac_storage_tests COMMAND mac_storage_tests)
if(APPLE)
  target_link_libraries(mac_storage PUBLIC "-framework IOKit")
endif()
add_executable(operations_tests ../desktop/operations_tests.cpp)
target_link_libraries(operations_tests PRIVATE mac_storage Qt6::Test)
add_test(NAME operations_tests COMMAND operations_tests)
add_executable(virtual_disk_test ../desktop/virtual_disk_test.cpp)
target_link_libraries(virtual_disk_test PRIVATE mac_storage)
