# SPDX-FileCopyrightText: 2026 Automattic Inc. and obs-videopress contributors
# SPDX-License-Identifier: GPL-3.0-or-later

find_package(Qt6 REQUIRED COMPONENTS Test)

add_library(videopress-test-support STATIC mock-http-server.cpp mock-http-server.hpp)
target_include_directories(videopress-test-support PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(videopress-test-support PUBLIC Qt6::Core Qt6::Network)
set_target_properties(videopress-test-support PROPERTIES AUTOMOC ON)

foreach(
  _test
  IN
  ITEMS
    test-api-error
    test-auto-remux
    test-jetpack-site-client
    test-locale
    test-oauth
    test-settings-store
    test-threaded-upload
    test-throttled-buffer
    test-tus-upload
    test-upload-queue-store
)
  add_executable(${_test} ${_test}.cpp)
  target_link_libraries(${_test} PRIVATE videopress-core videopress-test-support Qt6::Test)
  set_target_properties(${_test} PROPERTIES AUTOMOC ON)
  add_test(NAME ${_test} COMMAND ${_test})
  set_tests_properties(${_test} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()

# The plugin's upload queue only needs libobs for logging, so it runs here too, with stand-ins
# for the OBS headers and the keychain.
set(_plugin_src "${CMAKE_CURRENT_SOURCE_DIR}/../../src")
add_executable(
  test-upload-controller
  test-upload-controller.cpp
  "${_plugin_src}/upload-controller.cpp"
  "${_plugin_src}/upload-controller.hpp"
)
target_include_directories(test-upload-controller PRIVATE stubs "${_plugin_src}")
target_compile_definitions(
  test-upload-controller
  PRIVATE LOCALE_FILE="${CMAKE_CURRENT_SOURCE_DIR}/../../data/locale/en-US.ini"
)
target_link_libraries(test-upload-controller PRIVATE videopress-core videopress-test-support Qt6::Test)
set_target_properties(test-upload-controller PROPERTIES AUTOMOC ON)
add_test(NAME test-upload-controller COMMAND test-upload-controller)
set_tests_properties(test-upload-controller PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
target_compile_definitions(test-locale PRIVATE REPO_DIR="${CMAKE_CURRENT_SOURCE_DIR}/../..")
