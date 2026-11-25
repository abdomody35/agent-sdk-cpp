/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#if defined(__has_include)
#if __has_include(<httplib.h>)
#include <httplib.h>
#elif __has_include("agent_sdk/third_party/httplib.h")
#include "agent_sdk/third_party/httplib.h"
#else
#include <httplib.h>
#endif
#else
#include <httplib.h>
#endif
