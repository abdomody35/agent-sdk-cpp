/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

/**
 * Compile-time feature toggles.
 *
 * All capabilities are enabled by default. Define `AGENT_SDK_CORE_ONLY` to
 * exclude optional modules, or opt out individually via `AGENT_SDK_NO_*`.
 * With `AGENT_SDK_CORE_ONLY`, re-enable specific modules with
 * `AGENT_SDK_ENABLE_*`.
 */

#ifndef AGENT_SDK_HAS_MULTIMODAL
#if defined(AGENT_SDK_NO_MULTIMODAL)
#define AGENT_SDK_HAS_MULTIMODAL 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_MULTIMODAL)
#define AGENT_SDK_HAS_MULTIMODAL 0
#else
#define AGENT_SDK_HAS_MULTIMODAL 1
#endif
#endif

#ifndef AGENT_SDK_HAS_MCP
#if defined(AGENT_SDK_NO_MCP)
#define AGENT_SDK_HAS_MCP 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_MCP)
#define AGENT_SDK_HAS_MCP 0
#else
#define AGENT_SDK_HAS_MCP 1
#endif
#endif

#ifndef AGENT_SDK_HAS_MEMORY
#if defined(AGENT_SDK_NO_MEMORY)
#define AGENT_SDK_HAS_MEMORY 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_MEMORY)
#define AGENT_SDK_HAS_MEMORY 0
#else
#define AGENT_SDK_HAS_MEMORY 1
#endif
#endif

#ifndef AGENT_SDK_HAS_REALTIME
#if defined(AGENT_SDK_NO_REALTIME)
#define AGENT_SDK_HAS_REALTIME 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_REALTIME)
#define AGENT_SDK_HAS_REALTIME 0
#else
#define AGENT_SDK_HAS_REALTIME 1
#endif
#endif

#ifndef AGENT_SDK_HAS_TELEMETRY
#if defined(AGENT_SDK_NO_TELEMETRY)
#define AGENT_SDK_HAS_TELEMETRY 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_TELEMETRY)
#define AGENT_SDK_HAS_TELEMETRY 0
#else
#define AGENT_SDK_HAS_TELEMETRY 1
#endif
#endif

#ifndef AGENT_SDK_HAS_EVALS
#if defined(AGENT_SDK_NO_EVALS)
#define AGENT_SDK_HAS_EVALS 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_EVALS)
#define AGENT_SDK_HAS_EVALS 0
#else
#define AGENT_SDK_HAS_EVALS 1
#endif
#endif

#ifndef AGENT_SDK_HAS_DURABLE
#if defined(AGENT_SDK_NO_DURABLE)
#define AGENT_SDK_HAS_DURABLE 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_DURABLE)
#define AGENT_SDK_HAS_DURABLE 0
#else
#define AGENT_SDK_HAS_DURABLE 1
#endif
#endif

#ifndef AGENT_SDK_HAS_STRUCTURED_OUTPUT
#if defined(AGENT_SDK_NO_STRUCTURED_OUTPUT)
#define AGENT_SDK_HAS_STRUCTURED_OUTPUT 0
#elif defined(AGENT_SDK_CORE_ONLY) && !defined(AGENT_SDK_ENABLE_STRUCTURED_OUTPUT)
#define AGENT_SDK_HAS_STRUCTURED_OUTPUT 0
#else
#define AGENT_SDK_HAS_STRUCTURED_OUTPUT 1
#endif
#endif
