# SPDX-FileCopyrightText: 2026 David Christensen
# SPDX-License-Identifier: GPL-3.0-or-later

# JKQTMathText (LGPL-2.1-or-later) renders LaTeX math with QPainter. It lives in the
# JKQtPlotter repository. We download that source at a pinned commit and compile only
# the two parts we need into a private static library, without running JKQtPlotter's
# own CMake (which would also install its libraries and headers next to Kalamus).
# jkqtmathtext-kalamus.patch fixes a few rendering bugs; it is LGPL like the code it changes.
# The bundled XITS fonts are under the SIL Open Font License 1.1.

include(FetchContent)
set(KALAMUS_JKQTPLOTTER_COMMIT 9e9f0af8b140192e3de7ff866a0013e7da5e1e93) # master, 2026-10-23
# Offline builds (distribution packages, Flatpak) pass a source archive of that commit,
# e.g. https://github.com/jkriege2/JKQtPlotter/archive/<commit>.tar.gz
set(KALAMUS_JKQTPLOTTER_ARCHIVE "" CACHE FILEPATH
    "JKQtPlotter source archive at commit ${KALAMUS_JKQTPLOTTER_COMMIT}, for building without network access; empty downloads it")
if(KALAMUS_JKQTPLOTTER_ARCHIVE)
    set(_jk_source URL ${KALAMUS_JKQTPLOTTER_ARCHIVE})
else()
    set(_jk_source GIT_REPOSITORY https://github.com/jkriege2/JKQtPlotter.git GIT_TAG ${KALAMUS_JKQTPLOTTER_COMMIT})
endif()
set(_jk_patch ${CMAKE_CURRENT_SOURCE_DIR}/jkqtmathtext-kalamus.patch)
FetchContent_Declare(jkqtplotter
    ${_jk_source}
    # Download only: JKQtPlotter's own CMake would build and install its libraries and
    # headers next to Kalamus. We compile the parts we need below.
    SOURCE_SUBDIR do-not-add
    # Our fixes (see the patch file): display-style sizes, big operators, unary signs, \infty.
    # Applied once; skipped when already applied, so re-configuring is safe. `patch`, not
    # `git apply`, which does nothing in an unpacked archive inside another git checkout.
    PATCH_COMMAND sh -c "patch -p1 -R -s -f --dry-run < '${_jk_patch}' >/dev/null 2>&1 || patch -p1 -s -N < '${_jk_patch}'"
    UPDATE_DISCONNECTED TRUE
)
FetchContent_MakeAvailable(jkqtplotter)

find_package(Qt6 REQUIRED COMPONENTS Xml)

set(_jk ${jkqtplotter_SOURCE_DIR}/lib)
file(GLOB_RECURSE _jk_sources CONFIGURE_DEPENDS
    ${_jk}/jkqtcommon/*.cpp
    ${_jk}/jkqtmathtext/*.cpp
)
add_library(jkqtmathtext STATIC ${_jk_sources} ${_jk}/jkqtmathtext/resources/xits.qrc)
set_target_properties(jkqtmathtext PROPERTIES
    AUTOMOC ON
    AUTORCC ON
    CXX_STANDARD 20
    POSITION_INDEPENDENT_CODE ON
)
target_include_directories(jkqtmathtext SYSTEM PUBLIC ${_jk})
target_compile_definitions(jkqtmathtext PUBLIC JKQTMATHTEXT_COMPILED_WITH_XITS)
target_compile_options(jkqtmathtext PRIVATE -w) # third-party code: keep our build output clean
target_link_libraries(jkqtmathtext PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Xml)

install(FILES ${_jk}/jkqtmathtext/resources/xits/OFL.txt
        DESTINATION share/doc/kalamus RENAME XITS-OFL.txt)
install(FILES ${jkqtplotter_SOURCE_DIR}/LICENSE
        DESTINATION share/doc/kalamus RENAME JKQtPlotter-LICENSE.txt)
