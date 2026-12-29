cmake_minimum_required(VERSION 3.15)

project(plutosvg LANGUAGES C)

add_subdirectory(plutovg)

add_library(plutosvg STATIC
    source/plutosvg.c
)
add_library(plutosvg::plutosvg ALIAS plutosvg)

set_target_properties(plutosvg PROPERTIES
    C_STANDARD 99
    C_STANDARD_REQUIRED ON
)

target_include_directories(plutosvg PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/source
)

target_link_libraries(plutosvg PUBLIC plutovg::plutovg)

target_compile_definitions(plutosvg
    PRIVATE PLUTOSVG_BUILD
    PUBLIC PLUTOSVG_BUILD_STATIC
)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(plutosvg PRIVATE -w -ffunction-sections -fdata-sections)
endif()

find_library(MATH_LIBRARY m)
if(MATH_LIBRARY)
    target_link_libraries(plutosvg PRIVATE m)
endif()
