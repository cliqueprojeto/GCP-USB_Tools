add_executable(hardware_tests ${CMAKE_SOURCE_DIR}/tests/hardware_tests.cpp
    ${CMAKE_SOURCE_DIR}/src/hardwarereport.cpp ${CMAKE_SOURCE_DIR}/src/filepicker.h)
target_include_directories(hardware_tests PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(hardware_tests PRIVATE Qt6::Core Qt6::Gui Qt6::Concurrent Qt6::Test)
add_test(NAME hardware_tests COMMAND hardware_tests)
set_tests_properties(hardware_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
