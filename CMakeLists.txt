cmake_minimum_required(VERSION 3.24)
project(universidade LANGUAGES CXX)

add_executable(universidade
    src/principal.cpp
)
target_compile_features(universidade PRIVATE cxx_std_20)
set_target_properties(universidade PROPERTIES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(universidade PRIVATE /utf-8 /W4)
else()
    target_compile_options(universidade PRIVATE -Wall -Wextra)
endif()
