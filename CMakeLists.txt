cmake_minimum_required(VERSION 3.24)
project(universidade LANGUAGES CXX)

find_package(PostgreSQL REQUIRED)
find_package(nlohmann_json 3.11 CONFIG REQUIRED)
find_package(CURL REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
find_package(ICU REQUIRED COMPONENTS uc)
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(MONGOC QUIET IMPORTED_TARGET mongoc2>=2.0)
endif()
if(TARGET PkgConfig::MONGOC)
    set(driver_mongo PkgConfig::MONGOC)
else()
    find_package(mongoc 2.0 CONFIG REQUIRED)
    set(driver_mongo mongoc::shared)
endif()

add_executable(universidade
    src/principal.cpp
    src/comum.cpp
    src/postgres.cpp
    src/demonstracao.cpp
    src/mongo.cpp
    src/integracao.cpp
    src/ufs.cpp
    src/hop.cpp
)
target_compile_features(universidade PRIVATE cxx_std_20)
set_target_properties(universidade PROPERTIES CXX_EXTENSIONS OFF)
target_link_libraries(universidade PRIVATE
    PostgreSQL::PostgreSQL nlohmann_json::nlohmann_json ${driver_mongo}
    CURL::libcurl OpenSSL::Crypto ICU::uc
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
