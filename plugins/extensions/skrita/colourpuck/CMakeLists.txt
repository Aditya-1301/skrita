# SPDX-License-Identifier: GPL-2.0-or-later
# Include after kritaskrita has been created. Does not register a baseline plugin.
target_sources(kritaskrita PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/SkritaColourPuck.cpp
    ${CMAKE_CURRENT_LIST_DIR}/SkritaColourPuck.h)
target_include_directories(kritaskrita PRIVATE
    ${CMAKE_CURRENT_LIST_DIR} ${CMAKE_CURRENT_LIST_DIR}/..)
