cmake_minimum_required(VERSION 3.16)
project(merry_crash_mass LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# build/compile_commands.json pour clangd (diagnostics dans l'editeur et pour Claude)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Build Release par defaut (generateurs mono-config : Make, Ninja)
if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# MSVC : runtime statique, l'exe tourne sans redistribuable Visual C++
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ---------------------------------------------------------------------------
# raylib, telecharge et compile par CMake (aucune installation manuelle)
# ---------------------------------------------------------------------------
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_GAMES OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CUSTOMIZE_BUILD OFF CACHE BOOL "" FORCE)
# CMake 4 refuse les vieux cmake_minimum_required des dependances
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)

FetchContent_Declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG        5.5
    GIT_SHALLOW    TRUE
    GIT_PROGRESS   TRUE
)
FetchContent_MakeAvailable(raylib)

# ---------------------------------------------------------------------------
# Jeu : tous les .cpp de src/ (relancer `cmake -B build` apres ajout d'un fichier)
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/*.cpp)
add_executable(merry_crash_mass ${SRC})
target_include_directories(merry_crash_mass PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(merry_crash_mass PRIVATE raylib)

if(MSVC)
    target_compile_options(merry_crash_mass PRIVATE /W4 /utf-8 /permissive-)
    # fopen / fscanf (settings.cpp) sont standards : pas d'avertissement C4996 propre a MSVC
    target_compile_definitions(merry_crash_mass PRIVATE _CRT_SECURE_NO_WARNINGS)
    # Pas de console en Release, en gardant main() comme point d'entree
    target_link_options(merry_crash_mass PRIVATE
        $<$<NOT:$<CONFIG:Debug>>:/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup>)
    # F5 dans Visual Studio lance depuis la racine du repo (chemins assets/...)
    set_target_properties(merry_crash_mass PROPERTIES
        VS_DEBUGGER_WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
    set_property(DIRECTORY ${CMAKE_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT merry_crash_mass)
else()
    target_compile_options(merry_crash_mass PRIVATE -Wall -Wextra)
endif()
# Linux : GLFW (raylib) compile avec Wayland ? Sinon DISPLAY (X11) est obligatoire (main.cpp)
if(GLFW_BUILD_WAYLAND)
    target_compile_definitions(merry_crash_mass PRIVATE MCM_GLFW_WAYLAND)
endif()

if(MINGW)
    # Exe autonome : pas de libgcc/libstdc++/winpthread a cote
    target_link_options(merry_crash_mass PRIVATE -static -static-libgcc -static-libstdc++)
    target_link_options(merry_crash_mass PRIVATE $<$<NOT:$<CONFIG:Debug>>:-mwindows>)
endif()

# Assets copies a cote de l'exe a chaque build : le dossier de l'exe se zippe
# tel quel pour la distribution. main.cpp bascule sur ce dossier si assets/
# n'est pas trouve dans le repertoire courant.
add_custom_command(TARGET merry_crash_mass POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:merry_crash_mass>/assets)

# Banc de test des niveaux, sans fenetre (hors build par defaut) :
#   cmake --build build --target level_test   puis   build/level_test  (Windows : build/Release/level_test.exe)
file(GLOB GLITCH_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/glitches/*.cpp)
file(GLOB SANTA_SRC CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/src/boss/santa.cpp)   # PNJ Pere Noel (npc.cpp), si present
add_executable(level_test EXCLUDE_FROM_ALL ${CMAKE_SOURCE_DIR}/tests/level_test.cpp
    ${CMAKE_SOURCE_DIR}/src/level/level.cpp ${CMAKE_SOURCE_DIR}/src/level/npc.cpp ${CMAKE_SOURCE_DIR}/src/level/bonus.cpp
    ${CMAKE_SOURCE_DIR}/src/player/player.cpp
    ${CMAKE_SOURCE_DIR}/src/utils/spritesheet.cpp ${GLITCH_SRC} ${SANTA_SRC} ${CMAKE_SOURCE_DIR}/src/boss/boss.cpp
    ${CMAKE_SOURCE_DIR}/src/core/ghost.cpp ${CMAKE_SOURCE_DIR}/src/core/settings.cpp)
target_include_directories(level_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(level_test PRIVATE raylib)
if(MSVC)
    target_compile_options(level_test PRIVATE /W4 /utf-8 /permissive-)
    target_compile_definitions(level_test PRIVATE _CRT_SECURE_NO_WARNINGS)   # fopen (fantomes, settings.cfg)
else()
    target_compile_options(level_test PRIVATE -Wall -Wextra)
endif()
