/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 *
 * Public umbrella header. Include this file (or the root `agent_sdk.h`
 * forwarding header) to use the SDK.
 */
#pragma once

#include "agent_sdk/version.hpp"
#include "agent_sdk/agent.hpp"

#ifdef AGENT_SDK_LEGACY_GLOBAL_NAMES
using agent_sdk::HttpClient;
using agent_sdk::LogCallback;
using agent_sdk::LogLevel;
using agent_sdk::get_log_level;
using agent_sdk::set_log_level;
using agent_sdk::set_logger;
#endif
