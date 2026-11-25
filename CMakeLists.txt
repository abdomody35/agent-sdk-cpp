cmake_minimum_required(VERSION 3.16)

project(agent-sdk-cpp
    VERSION 1.0.0
    DESCRIPTION "A modern header-only C++17 SDK for building tool-using LLM agents"
    HOMEPAGE_URL "https://github.com/abdomody35/agent-sdk-cpp"
    LANGUAGES CXX
)

include(GNUInstallDirs)
include(CTest)

option(AGENT_SDK_BUILD_EXAMPLES "Build the example programs" OFF)
option(AGENT_SDK_ENABLE_HTTPS "Enable HTTPS support (requires OpenSSL)" ON)
option(AGENT_SDK_ENABLE_LOGGING "Log to stderr by default" OFF)
option(AGENT_SDK_SANITIZE "Build tests with AddressSanitizer and UBSan" OFF)

find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# Header-only library target
# ---------------------------------------------------------------------------
add_library(agent_sdk INTERFACE)
add_library(agent_sdk::agent_sdk ALIAS agent_sdk)

target_compile_features(agent_sdk INTERFACE cxx_std_17)
target_include_directories(agent_sdk INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_link_libraries(agent_sdk INTERFACE Threads::Threads)

if(AGENT_SDK_ENABLE_LOGGING)
    target_compile_definitions(agent_sdk INTERFACE AGENT_SDK_ENABLE_LOGGING)
endif()

if(AGENT_SDK_ENABLE_HTTPS)
    find_package(OpenSSL 3.0 REQUIRED)
    target_compile_definitions(agent_sdk INTERFACE CPPHTTPLIB_OPENSSL_SUPPORT)
    target_link_libraries(agent_sdk INTERFACE OpenSSL::SSL OpenSSL::Crypto)
endif()

# ---------------------------------------------------------------------------
# Warnings for first-party code
# ---------------------------------------------------------------------------
function(agent_sdk_apply_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(BUILD_TESTING)
    add_executable(agent_sdk_tests
        tests/main.cpp
        tests/unit/api_test.cpp
        tests/unit/detail_test.cpp
        tests/unit/legacy_names_test.cpp
        tests/contract/anthropic_test.cpp
        tests/contract/ollama_test.cpp
        tests/contract/openai_test.cpp
        tests/adversarial/robustness_test.cpp
        tests/adversarial/https_test.cpp
    )
    target_link_libraries(agent_sdk_tests PRIVATE agent_sdk::agent_sdk)
    target_compile_definitions(agent_sdk_tests PRIVATE
        AGENT_SDK_TEST_CERT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/support/certs"
    )
    target_include_directories(agent_sdk_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/tests
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/support
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    agent_sdk_apply_warnings(agent_sdk_tests)

    add_test(NAME agent_sdk_tests COMMAND agent_sdk_tests)
    set_tests_properties(agent_sdk_tests PROPERTIES TIMEOUT 300)

    add_executable(agent_sdk_odr_tests
        tests/odr/main.cpp
        tests/odr/tu_a.cpp
        tests/odr/tu_b.cpp
    )
    target_link_libraries(agent_sdk_odr_tests PRIVATE agent_sdk::agent_sdk)
    agent_sdk_apply_warnings(agent_sdk_odr_tests)

    add_test(NAME agent_sdk_odr_tests COMMAND agent_sdk_odr_tests)

    # The standalone distribution must compile with no access to include/ or
    # third_party/. It is built only when the generated header is present.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/single_include/agent_sdk_standalone.hpp")
        add_executable(agent_sdk_standalone_tests
            tests/main.cpp
            tests/standalone/standalone_test.cpp
        )
        target_include_directories(agent_sdk_standalone_tests PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/single_include
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/support
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_standalone_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_standalone_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_standalone_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_standalone_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        if(AGENT_SDK_ENABLE_LOGGING)
            target_compile_definitions(agent_sdk_standalone_tests PRIVATE AGENT_SDK_ENABLE_LOGGING)
        endif()
        agent_sdk_apply_warnings(agent_sdk_standalone_tests)
        add_test(NAME agent_sdk_standalone_tests COMMAND agent_sdk_standalone_tests)
    endif()

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(
            NAME agent_sdk_amalgamation_check
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/amalgamate.py --check
        )
    endif()

    if(AGENT_SDK_SANITIZE)
        foreach(target agent_sdk_tests agent_sdk_odr_tests)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endforeach()
    endif()
endif()

# ---------------------------------------------------------------------------
# Examples
# ---------------------------------------------------------------------------
if(AGENT_SDK_BUILD_EXAMPLES)
    set(AGENT_SDK_EXAMPLES
        simple_chat
        tool_use
        streaming_chat
        openrouter_example
        json_config
        terminal_tool
    )

    foreach(example ${AGENT_SDK_EXAMPLES})
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/${example}.cpp")
            add_executable(${example} "examples/${example}.cpp")
            target_link_libraries(${example} PRIVATE agent_sdk::agent_sdk)
            target_include_directories(${example} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
            agent_sdk_apply_warnings(${example})
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
install(TARGETS agent_sdk EXPORT agent-sdk-cpp-targets)
install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(FILES agent_sdk.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(DIRECTORY third_party/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp"
)
install(DIRECTORY single_include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hpp"
)
set(AGENT_SDK_CMAKE_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/agent-sdk-cpp")

install(EXPORT agent-sdk-cpp-targets
    FILE agent-sdk-cpp-targets.cmake
    NAMESPACE agent_sdk::
    DESTINATION ${AGENT_SDK_CMAKE_DIR}
)

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/agent-sdk-cpp-config.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/agent-sdk-cpp-config.cmake"
    INSTALL_DESTINATION ${AGENT_SDK_CMAKE_DIR}
)
write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/agent-sdk-cpp-config-version.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/agent-sdk-cpp-config.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/agent-sdk-cpp-config-version.cmake"
    DESTINATION ${AGENT_SDK_CMAKE_DIR}
)
