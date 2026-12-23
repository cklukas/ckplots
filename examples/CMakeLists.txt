# ckplots examples — small programs that use the library as a caller does
# SPDX-FileCopyrightText: 2026 Dr. Christian Klukas
# SPDX-License-Identifier: MIT
find_package(Threads REQUIRED)

add_executable(ckplots_gallery gallery.cpp)
target_link_libraries(ckplots_gallery PRIVATE ckplots::ckplots)
ckplots_target(ckplots_gallery)

add_executable(ckplots_pages pages.cpp)
target_link_libraries(ckplots_pages PRIVATE ckplots::ckplots Threads::Threads)
ckplots_target(ckplots_pages)

if(CKPLOTS_BUILD_TESTS)
    # The committed pictures of docs/ are what the library draws, byte for byte.
    add_test(NAME ckplots_gallery
             COMMAND ckplots_gallery --check ${PROJECT_SOURCE_DIR}/docs/images)
    # The code printed in docs/ runs.
    add_test(NAME ckplots_pages COMMAND ckplots_pages
             WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
endif()
