/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#define AGENT_SDK_VERSION_MAJOR 1
#define AGENT_SDK_VERSION_MINOR 0
#define AGENT_SDK_VERSION_PATCH 0
#define AGENT_SDK_VERSION_STRING "1.0.0"

namespace agent_sdk
{

/// Compile-time version string, e.g. "1.0.0".
inline constexpr const char *kVersion = AGENT_SDK_VERSION_STRING;

/// Runtime accessor for the version string.
inline constexpr const char *version_string() noexcept
{
    return AGENT_SDK_VERSION_STRING;
}

} // namespace agent_sdk
