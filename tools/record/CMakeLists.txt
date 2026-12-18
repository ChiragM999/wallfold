find_package(Qt6 REQUIRED COMPONENTS OpenGL)
qt_add_executable(wallfold-record main.cpp)
target_link_libraries(wallfold-record PRIVATE Qt6::Quick Qt6::OpenGL)
add_dependencies(wallfold-record wallfold)
