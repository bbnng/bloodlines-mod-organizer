cmake_minimum_required(VERSION 3.22)
# A plugin that operates the finished program: installs mods, reorders, checks the files,
# takes pictures and closes it. run.ps1 puts it into a copy of the program, never a release.
project(bmo_uitest)
find_package(mo2-cmake CONFIG REQUIRED)
find_package(mo2-uibase CONFIG REQUIRED)
add_library(bmo_uitest SHARED)
mo2_configure_plugin(bmo_uitest WARNINGS 4 TRANSLATIONS OFF)
target_link_libraries(bmo_uitest PRIVATE mo2::uibase)
install(TARGETS bmo_uitest RUNTIME DESTINATION .)
