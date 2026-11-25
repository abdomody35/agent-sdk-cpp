/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#if defined(__has_include)
#if __has_include(<nlohmann/json.hpp>)
#include <nlohmann/json.hpp>
#elif __has_include("agent_sdk/third_party/nlohmann/json.hpp")
#include "agent_sdk/third_party/nlohmann/json.hpp"
#else
#include <nlohmann/json.hpp>
#endif
#else
#include <nlohmann/json.hpp>
#endif
