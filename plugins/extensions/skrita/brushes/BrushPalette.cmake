# SPDX-License-Identifier: GPL-2.0-or-later
# Include before kis_add_library(kritaskrita ...).
set(_skrita_brush_dir "${CMAKE_CURRENT_LIST_DIR}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${_skrita_brush_dir}/../../../../devtools/skrita-brushes/presets.json")
configure_file("${_skrita_brush_dir}/inventory.qrc.in"
    "${CMAKE_CURRENT_BINARY_DIR}/skrita-brush-inventory.qrc" @ONLY)
if(QT_MAJOR_VERSION STREQUAL "6")
    qt6_add_resources(_skrita_brush_resources "${CMAKE_CURRENT_BINARY_DIR}/skrita-brush-inventory.qrc")
else()
    qt5_add_resources(_skrita_brush_resources "${CMAKE_CURRENT_BINARY_DIR}/skrita-brush-inventory.qrc")
endif()
list(APPEND kritaskrita_SOURCES
    "${_skrita_brush_dir}/SkritaBrushPalette.cpp" ${_skrita_brush_resources})
