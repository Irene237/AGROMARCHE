cmake_minimum_required(VERSION 3.16)

project(AgroMarcheWeb LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Recherche de MariaDB avec pkg-config
find_package(PkgConfig REQUIRED)
pkg_check_modules(MARIADB REQUIRED IMPORTED_TARGET libmariadb)

# Sources du backend
add_executable(AgroMarcheWeb
    main.cpp
    backend/src/database.cpp
)

# Dossier des fichiers d'en-tête
target_include_directories(AgroMarcheWeb PRIVATE
    backend/include
)

# Liaison avec MariaDB
target_link_libraries(AgroMarcheWeb PRIVATE
    PkgConfig::MARIADB
)