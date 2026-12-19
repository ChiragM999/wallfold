cmake_minimum_required(VERSION 3.21)
project(wallfold VERSION 0.2.0 LANGUAGES CXX)

option(WALLFOLD_TESTS "Build the test suite" ON)
option(WALLFOLD_RECORDER "Build the offscreen demo recorder" OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

find_package(Qt6 6.9 REQUIRED COMPONENTS Gui Quick Qml ShaderTools Concurrent)
qt_standard_project_setup(REQUIRES 6.5)

add_library(wallfold-core STATIC
    src/core/config.cpp src/core/scanner.cpp src/core/state.cpp src/core/setter.cpp
    src/core/copies.cpp src/core/covers.cpp src/core/backdrop.cpp src/core/picker.cpp
    src/core/slideshow.cpp
)
target_include_directories(wallfold-core PUBLIC src)
target_link_libraries(wallfold-core PUBLIC Qt6::Gui PRIVATE Qt6::Concurrent)
if(APPLE)
    enable_language(OBJCXX)
    set_property(TARGET wallfold-core PROPERTY OBJCXX_STANDARD 17)
    target_sources(wallfold-core PRIVATE src/core/setter_macos.mm)
    target_link_libraries(wallfold-core PRIVATE "-framework AppKit" "-framework Foundation")
else()
    find_package(Qt6 REQUIRED COMPONENTS DBus)
    target_sources(wallfold-core PRIVATE src/core/setter_dbus.cpp)
    target_link_libraries(wallfold-core PRIVATE Qt6::DBus)
endif()

qt_add_executable(wallfold src/main.cpp src/cli.cpp)
target_link_libraries(wallfold PRIVATE wallfold-core Qt6::Quick Qt6::Qml Qt6::Concurrent)

target_compile_definitions(wallfold PRIVATE WALLFOLD_VERSION="${PROJECT_VERSION}")

# The startup benchmark uses argv[0] to bypass wallpaper application.
add_custom_command(TARGET wallfold POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E create_symlink "$<TARGET_FILE:wallfold>"
            "${CMAKE_CURRENT_BINARY_DIR}/wallfold-picker"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/wallfold-picker"
    VERBATIM)

set_source_files_properties(qml/Picker.qml PROPERTIES QT_RESOURCE_ALIAS Picker.qml)
set_target_properties(wallfold PROPERTIES QT_QMLCACHEGEN_ARGUMENTS "--verbose")
qt_add_qml_module(wallfold
    URI Wallfold
    RESOURCE_PREFIX /qt/qml
    QML_FILES qml/Picker.qml
)
qt_add_shaders(wallfold picker_shaders
    PREFIX /qt/qml/Wallfold
    BASE qml
    FILES qml/shaders/rounded.frag qml/shaders/fade.frag
)

if(APPLE)
    set_target_properties(wallfold PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/packaging/macos/Info.plist.in"
    )
    install(TARGETS wallfold BUNDLE DESTINATION .)
    install(PROGRAMS "$<TARGET_FILE:wallfold>" DESTINATION bin)
else()
    install(TARGETS wallfold RUNTIME DESTINATION bin)
    install(FILES packaging/linux/wallfold.desktop DESTINATION share/applications)
    install(FILES packaging/linux/wallfold.svg DESTINATION share/icons/hicolor/scalable/apps)
    foreach(size 16 32 48 64 128 256 512)
        install(FILES packaging/linux/icons/${size}x${size}/wallfold.png
                DESTINATION share/icons/hicolor/${size}x${size}/apps)
    endforeach()
endif()

if(WALLFOLD_TESTS)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(wallfold-tests tests/core.cpp)
    target_link_libraries(wallfold-tests PRIVATE wallfold-core Qt6::Test)
    target_compile_definitions(wallfold-tests PRIVATE
        WALLFOLD_BINARY="$<TARGET_FILE:wallfold>" WALLFOLD_VERSION="${PROJECT_VERSION}")
    add_dependencies(wallfold-tests wallfold)
    add_test(NAME wallfold-core COMMAND wallfold-tests)
endif()

if(WALLFOLD_RECORDER)
    # The recorder loads QML from disk, with the same relative shader URLs as the app.
    configure_file(qml/Picker.qml .qsb/Picker.qml COPYONLY)
    add_subdirectory(tools/record)
endif()
