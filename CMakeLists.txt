cmake_minimum_required(VERSION 3.16)
project(agent-sdk-cpp
    VERSION 1.0.0
    DESCRIPTION "A modern C++ library for building ReAct LLM agents"
    LANGUAGES CXX
)

# Set C++ standard
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Header-only library - no actual library target needed
# Users can include agent_sdk.h directly

# Options for examples and testing
option(BUILD_EXAMPLES "Build example programs" ON)
option(BUILD_TESTS "Build test programs" OFF)

# Include bundled dependencies
include_directories(${CMAKE_CURRENT_SOURCE_DIR})

# OpenSSL is required for HTTPS support
find_package(OpenSSL REQUIRED)

# Build examples
if(BUILD_EXAMPLES)
    # List of example programs
    set(EXAMPLES
        simple_chat
        tool_use
        streaming_chat
        openrouter_example
        json_config
    )

    foreach(example ${EXAMPLES})
        # Check if source file exists
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/${example}.cpp")
            add_executable(${example} "examples/${example}.cpp")
            target_link_libraries(${example} PRIVATE OpenSSL::SSL OpenSSL::Crypto)

            # Enable SSL support for all examples
            target_compile_definitions(${example} PRIVATE
                CPPHTTPLIB_OPENSSL_SUPPORT
                AGENT_SDK_ENABLE_LOGGING
            )
        endif()
    endforeach()
endif()
