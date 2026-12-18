cmake_minimum_required(VERSION 3.16)

project(AgroMarcheWeb LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Recherche de pkg-config
find_package(PkgConfig REQUIRED)

# Recherche de MariaDB
pkg_check_modules(MARIADB REQUIRED IMPORTED_TARGET libmariadb)

# Recherche de cpp-httplib
pkg_check_modules(HTTPLIB REQUIRED IMPORTED_TARGET cpp-httplib)

# Recherche d'OpenSSL
find_package(OpenSSL REQUIRED)

# Recherche de nlohmann/json
find_package(nlohmann_json 3.11 REQUIRED)

# Sources du backend
add_executable(AgroMarcheWeb
    main.cpp
    backend/src/database.cpp
    backend/src/api.cpp
)

# Dossier des fichiers d'en-tête
target_include_directories(AgroMarcheWeb PRIVATE
    backend/include
)

# Bibliothèques nécessaires
target_link_libraries(AgroMarcheWeb PRIVATE
    PkgConfig::MARIADB
    PkgConfig::HTTPLIB
    OpenSSL::Crypto
    nlohmann_json::nlohmann_json
)