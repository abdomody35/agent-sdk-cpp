/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 *
 * Backward-compatible forwarding header. The implementation now lives in
 * include/agent_sdk/. Existing `#include "agent_sdk.h"` users need no changes.
 */
#pragma once

#if defined(__has_include)
#if __has_include("agent_sdk/agent_sdk.hpp")
#include "agent_sdk/agent_sdk.hpp"
#elif __has_include("single_include/agent_sdk_standalone.hpp")
#include "single_include/agent_sdk_standalone.hpp"
#elif __has_include("single_include/agent_sdk.hpp")
#include "single_include/agent_sdk.hpp"
#else
#include "agent_sdk/agent_sdk.hpp"
#endif
#else
#include "agent_sdk/agent_sdk.hpp"
#endif
