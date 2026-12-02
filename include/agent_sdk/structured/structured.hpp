/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT

#include <optional>
#include <stdexcept>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/options.hpp"
#include "agent_sdk/structured/schema.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{
namespace structured
{

/// Options governing `Agent::runStructured` and `Agent::runStructuredJson`.
struct StructuredOptions
{
    int max_validation_retries = 2;
    bool use_provider_response_format = true;
    bool strict_schema = true;
    bool extract_fenced_json = true;
    RunOptions run_options;

    void validate() const
    {
        if (max_validation_retries < 0)
            throw std::invalid_argument("StructuredOptions::max_validation_retries must be >= 0");
    }
};

/// Typed outcome returned by `Agent::runStructured` and `Agent::runStructuredJson`.
template <typename T>
struct StructuredResult
{
    AgentResult agent_result;
    std::optional<T> value;
    nlohmann::json raw_json;
    int attempts = 0;
    std::vector<ValidationError> validation_errors;

    bool ok() const { return agent_result.ok() && value.has_value(); }
};

} // namespace structured
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_STRUCTURED_OUTPUT
