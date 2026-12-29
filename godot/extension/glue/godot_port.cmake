# Added to the end of the port's CMakeLists.txt by build_extension.py, which also makes the port a DLL there.

# ---------------------------------------------------------------------------
# Godot port: the DLL's entry, the JspGame node and the host differences
# ---------------------------------------------------------------------------
set(GODOTCPP_API_VERSION "4.7" CACHE STRING "" FORCE)
set(GODOTCPP_TARGET "template_debug" CACHE STRING "" FORCE)
add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../godot-cpp" "${CMAKE_BINARY_DIR}/godot-cpp" EXCLUDE_FROM_ALL)
add_library(jsp_glue OBJECT "${CMAKE_CURRENT_LIST_DIR}/jsp_godot.cpp")   # own target: godot-cpp's flags stay off the port
target_link_libraries(jsp_glue PRIVATE godot-cpp)
target_sources(${PROJECT_NAME} PRIVATE $<TARGET_OBJECTS:jsp_glue> "${CMAKE_CURRENT_LIST_DIR}/godot_host.c")
target_link_libraries(${PROJECT_NAME} PRIVATE godot-cpp)
# the port source may collect its feat_*.cpp files by itself
get_target_property(port_files ${PROJECT_NAME} SOURCES)
if(NOT port_files MATCHES "feat_load_hold")
    target_sources(${PROJECT_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/feat_load_hold.cpp")
endif()
set_source_files_properties(main.cpp PROPERTIES COMPILE_DEFINITIONS "main=jsp_main")
target_compile_definitions(${PROJECT_NAME} PRIVATE exit=jsp_host_exit)
target_compile_definitions(ps3recomp_runtime PRIVATE exit=jsp_host_exit)
set_target_properties(${PROJECT_NAME} PROPERTIES PREFIX "" OUTPUT_NAME "jsp")

# ---------------------------------------------------------------------------
# The drawing backend: the toolkit's draw engine on Godot's RenderingDevice (GODOT_RD=1)
# ---------------------------------------------------------------------------
add_library(jsp_rd OBJECT "${CMAKE_CURRENT_LIST_DIR}/../rd/rd_backend.cpp")
target_compile_definitions(jsp_rd PRIVATE RSX_RD_LIVE)
target_compile_options(jsp_rd PRIVATE -w -fno-strict-aliasing)
target_include_directories(jsp_rd PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../rd" "${PS3RECOMP_DIR}/libs/video" "${PS3RECOMP_DIR}/include" "${PS3RECOMP_DIR}/runtime/platform")
target_link_libraries(jsp_rd PRIVATE godot-cpp)
target_include_directories(jsp_glue PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../rd")
target_sources(${PROJECT_NAME} PRIVATE $<TARGET_OBJECTS:jsp_rd>)
