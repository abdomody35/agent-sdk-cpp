cmake_minimum_required(VERSION 3.16)

project(agent-sdk-cpp
    VERSION 1.0.0
    DESCRIPTION "A modern header-only C++17 SDK for building tool-using LLM agents"
    HOMEPAGE_URL "https://github.com/abdomody35/agent-sdk-cpp"
    LANGUAGES CXX
)

include(GNUInstallDirs)

string(COMPARE EQUAL "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_SOURCE_DIR}" AGENT_SDK_IS_TOP_LEVEL)

option(AGENT_SDK_BUILD_EXAMPLES "Build the example programs" OFF)
option(AGENT_SDK_BUILD_TESTS "Build the agent-sdk-cpp test suite" ${AGENT_SDK_IS_TOP_LEVEL})
option(AGENT_SDK_INSTALL "Generate install rules for agent-sdk-cpp" ${AGENT_SDK_IS_TOP_LEVEL})
option(AGENT_SDK_ENABLE_HTTPS "Enable HTTPS support (requires OpenSSL)" ON)
option(AGENT_SDK_ENABLE_LOGGING "Log to stderr by default" OFF)
option(AGENT_SDK_SANITIZE "Build tests with AddressSanitizer and UBSan" OFF)

if(AGENT_SDK_BUILD_TESTS)
    include(CTest)
endif()

find_package(Threads REQUIRED)

# ---------------------------------------------------------------------------
# Header-only library target
# ---------------------------------------------------------------------------
add_library(agent_sdk INTERFACE)
add_library(agent_sdk::agent_sdk ALIAS agent_sdk)

target_compile_features(agent_sdk INTERFACE cxx_std_17)
target_include_directories(agent_sdk INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/third_party>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}/agent_sdk/third_party>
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
if(AGENT_SDK_BUILD_TESTS AND BUILD_TESTING)
    set(AGENT_SDK_TEST_SOURCES
        tests/main.cpp
        tests/unit/api_test.cpp
        tests/unit/detail_test.cpp
        tests/unit/legacy_names_test.cpp
        tests/contract/anthropic_test.cpp
        tests/contract/azure_openai_test.cpp
        tests/contract/bedrock_test.cpp
        tests/contract/cohere_test.cpp
        tests/contract/gemini_test.cpp
        tests/contract/ollama_test.cpp
        tests/contract/openai_responses_test.cpp
        tests/contract/openai_test.cpp
        tests/contract/providers_presets_and_custom_test.cpp
        tests/contract/vertex_ai_test.cpp
        tests/contract/multimodal_test.cpp
        tests/contract/mcp_test.cpp
        tests/contract/memory_and_compaction_test.cpp
        tests/contract/realtime_test.cpp
        tests/contract/telemetry_and_eval_test.cpp
        tests/contract/durable_test.cpp
        tests/contract/structured_output_test.cpp
        tests/unit/multimodal_and_base64_test.cpp
        tests/unit/memory_test.cpp
        tests/unit/realtime_test.cpp
        tests/unit/telemetry_and_eval_test.cpp
        tests/unit/durable_test.cpp
        tests/unit/structured_output_test.cpp
        tests/adversarial/robustness_test.cpp
    )
    if(AGENT_SDK_ENABLE_HTTPS)
        list(APPEND AGENT_SDK_TEST_SOURCES tests/adversarial/https_test.cpp)
    endif()
    add_executable(agent_sdk_mcp_echo_server tests/support/mcp_stdio_echo_server.cpp)
    target_link_libraries(agent_sdk_mcp_echo_server PRIVATE agent_sdk::agent_sdk)
    agent_sdk_apply_warnings(agent_sdk_mcp_echo_server)

    add_executable(agent_sdk_tests ${AGENT_SDK_TEST_SOURCES})
    add_dependencies(agent_sdk_tests agent_sdk_mcp_echo_server)
    target_link_libraries(agent_sdk_tests PRIVATE agent_sdk::agent_sdk)
    target_compile_definitions(agent_sdk_tests PRIVATE
        AGENT_SDK_TEST_CERT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/support/certs"
        AGENT_SDK_MCP_ECHO_SERVER_PATH="$<TARGET_FILE:agent_sdk_mcp_echo_server>"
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

    # The standalone and single-header distributions must compile when copied on
    # their own, with no access to include/ or the repository root.
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk_standalone.hpp")
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone")
        add_custom_command(
            OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone/agent_sdk_standalone.hpp"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk_standalone.hpp"
                "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone/agent_sdk_standalone.hpp"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk_standalone.hpp"
            COMMENT "Copying isolated root agent_sdk_standalone.hpp"
        )
        add_custom_target(agent_sdk_copy_standalone_header
            DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone/agent_sdk_standalone.hpp"
        )

        add_executable(agent_sdk_standalone_tests
            tests/main.cpp
            tests/standalone/standalone_test.cpp
        )
        add_dependencies(agent_sdk_standalone_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_standalone_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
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

        # Standalone header in HTTP-only mode (no CPPHTTPLIB_OPENSSL_SUPPORT).
        add_executable(agent_sdk_standalone_http_only_tests
            tests/main.cpp
            tests/standalone/standalone_test.cpp
        )
        add_dependencies(agent_sdk_standalone_http_only_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_standalone_http_only_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/support
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_standalone_http_only_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_standalone_http_only_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_LOGGING)
            target_compile_definitions(agent_sdk_standalone_http_only_tests PRIVATE AGENT_SDK_ENABLE_LOGGING)
        endif()
        agent_sdk_apply_warnings(agent_sdk_standalone_http_only_tests)
        add_test(NAME agent_sdk_standalone_http_only_tests COMMAND agent_sdk_standalone_http_only_tests)

        # Standalone header with AGENT_SDK_CORE_ONLY (no optional modules).
        add_executable(agent_sdk_core_only_tests
            tests/main.cpp
            tests/standalone/core_only_test.cpp
        )
        add_dependencies(agent_sdk_core_only_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_only_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/support
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_only_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_only_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_only_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_only_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_only_tests)
        add_test(NAME agent_sdk_core_only_tests COMMAND agent_sdk_core_only_tests)

        # Selective CORE_ONLY + ENABLE_MCP on standalone header.
        add_executable(agent_sdk_core_enable_mcp_tests
            tests/main.cpp
            tests/standalone/core_enable_mcp_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_mcp_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_mcp_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_mcp_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_mcp_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_mcp_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_mcp_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_mcp_tests)
        add_test(NAME agent_sdk_core_enable_mcp_tests COMMAND agent_sdk_core_enable_mcp_tests)

        # Selective CORE_ONLY + ENABLE_MULTIMODAL on standalone header.
        add_executable(agent_sdk_core_enable_multimodal_tests
            tests/main.cpp
            tests/standalone/core_enable_multimodal_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_multimodal_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_multimodal_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_multimodal_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_multimodal_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_multimodal_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_multimodal_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_multimodal_tests)
        add_test(NAME agent_sdk_core_enable_multimodal_tests COMMAND agent_sdk_core_enable_multimodal_tests)

        # Selective CORE_ONLY + ENABLE_MEMORY on standalone header.
        add_executable(agent_sdk_core_enable_memory_tests
            tests/main.cpp
            tests/standalone/core_enable_memory_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_memory_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_memory_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_memory_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_memory_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_memory_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_memory_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_memory_tests)
        add_test(NAME agent_sdk_core_enable_memory_tests COMMAND agent_sdk_core_enable_memory_tests)

        # Selective CORE_ONLY + ENABLE_REALTIME on standalone header.
        add_executable(agent_sdk_core_enable_realtime_tests
            tests/main.cpp
            tests/standalone/core_enable_realtime_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_realtime_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_realtime_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_realtime_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_realtime_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_realtime_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_realtime_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_realtime_tests)
        add_test(NAME agent_sdk_core_enable_realtime_tests COMMAND agent_sdk_core_enable_realtime_tests)

        # Selective CORE_ONLY + ENABLE_TELEMETRY on standalone header.
        add_executable(agent_sdk_core_enable_telemetry_tests
            tests/main.cpp
            tests/standalone/core_enable_telemetry_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_telemetry_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_telemetry_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_telemetry_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_telemetry_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_telemetry_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_telemetry_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_telemetry_tests)
        add_test(NAME agent_sdk_core_enable_telemetry_tests COMMAND agent_sdk_core_enable_telemetry_tests)

        # Selective CORE_ONLY + ENABLE_EVALS on standalone header.
        add_executable(agent_sdk_core_enable_evals_tests
            tests/main.cpp
            tests/standalone/core_enable_evals_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_evals_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_evals_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_evals_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_evals_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_evals_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_evals_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_evals_tests)
        add_test(NAME agent_sdk_core_enable_evals_tests COMMAND agent_sdk_core_enable_evals_tests)

        # Selective CORE_ONLY + ENABLE_DURABLE on standalone header.
        add_executable(agent_sdk_core_enable_durable_tests
            tests/main.cpp
            tests/standalone/core_enable_durable_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_durable_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_durable_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_durable_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_durable_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_durable_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_durable_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_durable_tests)
        add_test(NAME agent_sdk_core_enable_durable_tests COMMAND agent_sdk_core_enable_durable_tests)

        # Selective CORE_ONLY + ENABLE_STRUCTURED_OUTPUT on standalone header.
        add_executable(agent_sdk_core_enable_structured_output_tests
            tests/main.cpp
            tests/standalone/core_enable_structured_output_test.cpp
        )
        add_dependencies(agent_sdk_core_enable_structured_output_tests agent_sdk_copy_standalone_header)
        target_include_directories(agent_sdk_core_enable_structured_output_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/standalone
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_core_enable_structured_output_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_core_enable_structured_output_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_core_enable_structured_output_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_core_enable_structured_output_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        agent_sdk_apply_warnings(agent_sdk_core_enable_structured_output_tests)
        add_test(NAME agent_sdk_core_enable_structured_output_tests COMMAND agent_sdk_core_enable_structured_output_tests)
    endif()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk.h")
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/legacy")
        add_custom_command(
            OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/legacy/agent_sdk.h"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk.h"
                "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/legacy/agent_sdk.h"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk.h"
            COMMENT "Copying isolated root agent_sdk.h"
        )
        add_custom_target(agent_sdk_copy_legacy_header
            DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/legacy/agent_sdk.h"
        )

        # Root agent_sdk.h copied on its own with vendored deps and no modular include/.
        add_executable(agent_sdk_legacy_header_tests
            tests/main.cpp
            tests/standalone/legacy_header_test.cpp
        )
        add_dependencies(agent_sdk_legacy_header_tests agent_sdk_copy_legacy_header)
        target_include_directories(agent_sdk_legacy_header_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/legacy
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/support
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_legacy_header_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_legacy_header_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_legacy_header_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_legacy_header_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        if(AGENT_SDK_ENABLE_LOGGING)
            target_compile_definitions(agent_sdk_legacy_header_tests PRIVATE AGENT_SDK_ENABLE_LOGGING)
        endif()
        agent_sdk_apply_warnings(agent_sdk_legacy_header_tests)
        add_test(NAME agent_sdk_legacy_header_tests COMMAND agent_sdk_legacy_header_tests)
    endif()

    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk.hpp")
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/single")
        add_custom_command(
            OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/single/agent_sdk.hpp"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk.hpp"
                "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/single/agent_sdk.hpp"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/agent_sdk.hpp"
            COMMENT "Copying isolated root agent_sdk.hpp"
        )
        add_custom_target(agent_sdk_copy_single_header
            DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/single/agent_sdk.hpp"
        )

        add_executable(agent_sdk_single_header_tests
            tests/main.cpp
            tests/standalone/single_header_test.cpp
        )
        add_dependencies(agent_sdk_single_header_tests agent_sdk_copy_single_header)
        target_include_directories(agent_sdk_single_header_tests PRIVATE
            ${CMAKE_CURRENT_BINARY_DIR}/isolated_headers/single
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/support
            ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
        )
        target_compile_features(agent_sdk_single_header_tests PRIVATE cxx_std_17)
        target_link_libraries(agent_sdk_single_header_tests PRIVATE Threads::Threads)
        if(AGENT_SDK_ENABLE_HTTPS)
            target_compile_definitions(agent_sdk_single_header_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
            target_link_libraries(agent_sdk_single_header_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
        endif()
        if(AGENT_SDK_ENABLE_LOGGING)
            target_compile_definitions(agent_sdk_single_header_tests PRIVATE AGENT_SDK_ENABLE_LOGGING)
        endif()
        agent_sdk_apply_warnings(agent_sdk_single_header_tests)
        add_test(NAME agent_sdk_single_header_tests COMMAND agent_sdk_single_header_tests)
    endif()

    # Modular headers compiled in HTTP-only mode without OpenSSL.
    add_executable(agent_sdk_http_only_tests
        tests/main.cpp
        tests/standalone/http_only_test.cpp
    )
    target_include_directories(agent_sdk_http_only_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/support
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_http_only_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_http_only_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_LOGGING)
        target_compile_definitions(agent_sdk_http_only_tests PRIVATE AGENT_SDK_ENABLE_LOGGING)
    endif()
    agent_sdk_apply_warnings(agent_sdk_http_only_tests)
    add_test(NAME agent_sdk_http_only_tests COMMAND agent_sdk_http_only_tests)

    # Modular headers compiled with AGENT_SDK_NO_MCP while keeping multimodal enabled.
    add_executable(agent_sdk_no_mcp_tests
        tests/main.cpp
        tests/standalone/no_mcp_test.cpp
    )
    target_include_directories(agent_sdk_no_mcp_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_mcp_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_mcp_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_mcp_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_mcp_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_mcp_tests)
    add_test(NAME agent_sdk_no_mcp_tests COMMAND agent_sdk_no_mcp_tests)

    # Modular headers compiled with AGENT_SDK_NO_MULTIMODAL while keeping MCP enabled.
    add_executable(agent_sdk_no_multimodal_tests
        tests/main.cpp
        tests/standalone/no_multimodal_test.cpp
    )
    target_include_directories(agent_sdk_no_multimodal_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_multimodal_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_multimodal_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_multimodal_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_multimodal_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_multimodal_tests)
    add_test(NAME agent_sdk_no_multimodal_tests COMMAND agent_sdk_no_multimodal_tests)

    # Modular headers compiled with AGENT_SDK_NO_MEMORY while keeping multimodal and MCP enabled.
    add_executable(agent_sdk_no_memory_tests
        tests/main.cpp
        tests/standalone/no_memory_test.cpp
    )
    target_include_directories(agent_sdk_no_memory_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_memory_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_memory_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_memory_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_memory_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_memory_tests)
    add_test(NAME agent_sdk_no_memory_tests COMMAND agent_sdk_no_memory_tests)

    # Modular headers compiled with AGENT_SDK_NO_REALTIME while keeping other modules enabled.
    add_executable(agent_sdk_no_realtime_tests
        tests/main.cpp
        tests/standalone/no_realtime_test.cpp
    )
    target_include_directories(agent_sdk_no_realtime_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_realtime_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_realtime_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_realtime_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_realtime_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_realtime_tests)
    add_test(NAME agent_sdk_no_realtime_tests COMMAND agent_sdk_no_realtime_tests)

    # Modular headers compiled with AGENT_SDK_NO_TELEMETRY while keeping other modules enabled.
    add_executable(agent_sdk_no_telemetry_tests
        tests/main.cpp
        tests/standalone/no_telemetry_test.cpp
    )
    target_include_directories(agent_sdk_no_telemetry_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_telemetry_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_telemetry_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_telemetry_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_telemetry_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_telemetry_tests)
    add_test(NAME agent_sdk_no_telemetry_tests COMMAND agent_sdk_no_telemetry_tests)

    # Modular headers compiled with AGENT_SDK_NO_EVALS while keeping other modules enabled.
    add_executable(agent_sdk_no_evals_tests
        tests/main.cpp
        tests/standalone/no_evals_test.cpp
    )
    target_include_directories(agent_sdk_no_evals_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_evals_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_evals_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_evals_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_evals_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_evals_tests)
    add_test(NAME agent_sdk_no_evals_tests COMMAND agent_sdk_no_evals_tests)

    # Modular headers compiled with AGENT_SDK_NO_DURABLE while keeping other modules enabled.
    add_executable(agent_sdk_no_durable_tests
        tests/main.cpp
        tests/standalone/no_durable_test.cpp
    )
    target_include_directories(agent_sdk_no_durable_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_durable_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_durable_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_durable_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_durable_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_durable_tests)
    add_test(NAME agent_sdk_no_durable_tests COMMAND agent_sdk_no_durable_tests)

    # Modular headers compiled with AGENT_SDK_NO_STRUCTURED_OUTPUT while keeping other modules enabled.
    add_executable(agent_sdk_no_structured_output_tests
        tests/main.cpp
        tests/standalone/no_structured_output_test.cpp
    )
    target_include_directories(agent_sdk_no_structured_output_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/third_party
    )
    target_compile_features(agent_sdk_no_structured_output_tests PRIVATE cxx_std_17)
    target_link_libraries(agent_sdk_no_structured_output_tests PRIVATE Threads::Threads)
    if(AGENT_SDK_ENABLE_HTTPS)
        target_compile_definitions(agent_sdk_no_structured_output_tests PRIVATE CPPHTTPLIB_OPENSSL_SUPPORT)
        target_link_libraries(agent_sdk_no_structured_output_tests PRIVATE OpenSSL::SSL OpenSSL::Crypto)
    endif()
    agent_sdk_apply_warnings(agent_sdk_no_structured_output_tests)
    add_test(NAME agent_sdk_no_structured_output_tests COMMAND agent_sdk_no_structured_output_tests)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(
            NAME agent_sdk_amalgamation_check
            COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/amalgamate.py --check
        )
    endif()

    if(AGENT_SDK_SANITIZE)
        foreach(target
            agent_sdk_tests
            agent_sdk_odr_tests
            agent_sdk_standalone_tests
            agent_sdk_standalone_http_only_tests
            agent_sdk_core_only_tests
            agent_sdk_core_enable_mcp_tests
            agent_sdk_core_enable_multimodal_tests
            agent_sdk_core_enable_memory_tests
            agent_sdk_core_enable_realtime_tests
            agent_sdk_core_enable_telemetry_tests
            agent_sdk_core_enable_evals_tests
            agent_sdk_core_enable_durable_tests
            agent_sdk_core_enable_structured_output_tests
            agent_sdk_legacy_header_tests
            agent_sdk_single_header_tests
            agent_sdk_http_only_tests
            agent_sdk_no_mcp_tests
            agent_sdk_no_multimodal_tests
            agent_sdk_no_memory_tests
            agent_sdk_no_realtime_tests
            agent_sdk_no_telemetry_tests
            agent_sdk_no_evals_tests
            agent_sdk_no_durable_tests
            agent_sdk_no_structured_output_tests)
            if(TARGET ${target})
                target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
                target_link_options(${target} PRIVATE -fsanitize=address,undefined)
            endif()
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
        json_config
        terminal_tool
        custom_provider
        mcp_and_multimodal
        memory_and_compaction
        realtime_session
        telemetry_and_evals
        durable_agent
        structured_outputs
    )
    if(AGENT_SDK_ENABLE_HTTPS)
        list(APPEND AGENT_SDK_EXAMPLES openrouter_example)
    endif()

    set(AGENT_SDK_BUILT_EXAMPLES)
    foreach(example ${AGENT_SDK_EXAMPLES})
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/${example}.cpp")
            add_executable(${example} "examples/${example}.cpp")
            target_link_libraries(${example} PRIVATE agent_sdk::agent_sdk)
            agent_sdk_apply_warnings(${example})
            list(APPEND AGENT_SDK_BUILT_EXAMPLES ${example})
        endif()
    endforeach()
    add_custom_target(agent_sdk_examples DEPENDS ${AGENT_SDK_BUILT_EXAMPLES})
endif()

# ---------------------------------------------------------------------------
# Install
# ---------------------------------------------------------------------------
if(AGENT_SDK_INSTALL)
    install(TARGETS agent_sdk EXPORT agent-sdk-cpp-targets)
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(FILES
        agent_sdk.h
        agent_sdk.hpp
        agent_sdk_standalone.hpp
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    install(DIRECTORY third_party/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/agent_sdk/third_party
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp"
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
        ARCH_INDEPENDENT
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/agent-sdk-cpp-config.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/agent-sdk-cpp-config-version.cmake"
        DESTINATION ${AGENT_SDK_CMAKE_DIR}
    )
endif()
