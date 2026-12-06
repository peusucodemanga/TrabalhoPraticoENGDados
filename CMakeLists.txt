cmake_minimum_required(VERSION 3.24)
project(universidade LANGUAGES CXX)

find_package(PostgreSQL REQUIRED)
find_package(nlohmann_json 3.11 CONFIG REQUIRED)

add_executable(universidade
    src/principal.cpp
    src/comum.cpp
    src/postgres.cpp
    src/demonstracao.cpp
)
target_compile_features(universidade PRIVATE cxx_std_20)
set_target_properties(universidade PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(universidade PRIVATE
    PostgreSQL::PostgreSQL nlohmann_json::nlohmann_json
)
if(MSVC)
    target_compile_options(universidade PRIVATE /utf-8 /W4)
else()
    target_compile_options(universidade PRIVATE -Wall -Wextra)
endif()
if(MINGW)
    target_link_options(universidade PRIVATE -municode)
endif()
if(WIN32)
    target_compile_definitions(universidade PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()
