/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 *
 * Public modular umbrella header. Include this file (or copy one of the
 * generated root single-file headers `agent_sdk_standalone.hpp`, `agent_sdk.hpp`,
 * or `agent_sdk.h`) to use the SDK.
 */
#pragma once

#ifndef AGENT_SDK_INCLUDED
#define AGENT_SDK_INCLUDED 1

#include "agent_sdk/config.hpp"
#include "agent_sdk/version.hpp"
#include "agent_sdk/agent.hpp"
#include "agent_sdk/durable/durable.hpp"
#include "agent_sdk/eval/eval.hpp"
#include "agent_sdk/mcp/server.hpp"
#include "agent_sdk/memory/memory.hpp"
#include "agent_sdk/realtime/realtime.hpp"
#include "agent_sdk/structured/structured.hpp"
#include "agent_sdk/telemetry/otel.hpp"

#endif // AGENT_SDK_INCLUDED

#ifdef AGENT_SDK_LEGACY_GLOBAL_NAMES
using agent_sdk::HttpClient;
using agent_sdk::LogCallback;
using agent_sdk::LogLevel;
using agent_sdk::get_log_level;
using agent_sdk::set_log_level;
using agent_sdk::set_logger;
#endif
