/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "agent_sdk/config.hpp"
#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/hooks.hpp"
#include "agent_sdk/structured/schema.hpp"

namespace agent_sdk
{

struct HttpOptions
{
    std::chrono::milliseconds connect_timeout{10000};
    std::chrono::milliseconds read_timeout{300000};
    std::chrono::milliseconds write_timeout{30000};
    bool verify_ssl = true;
    std::string ca_cert_path;
    /// Note: cpp-httplib strips Authorization on cross-host redirects, not custom headers like x-api-key.
    bool follow_redirects = false;
};

struct RetryOptions
{
    int max_retries = 0;
    std::chrono::milliseconds initial_backoff{200};
    double backoff_multiplier = 2.0;
    std::chrono::milliseconds max_backoff{5000};
};

struct HistoryOptions
{
    /// Maximum messages retained per user. 0 means unlimited (documented risk).
    std::size_t max_messages = 0;
};

struct LoopDetectionOptions
{
    bool enabled = true;
    /// Number of consecutive identical tool batches that trigger detection.
    int max_repeats = 2;
};

struct UsageLimits
{
    std::optional<int> max_total_tokens;
    std::optional<int> max_tool_calls;
};

struct ModelSettings
{
    std::optional<double> temperature;
    std::optional<double> top_p;
    std::optional<int> max_tokens;
    std::vector<std::string> stop;
    std::optional<std::string> tool_choice;
    /// Provider extension (Unsloth/vLLM style). Only emitted when set.
    std::optional<bool> enable_thinking;
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    /// Optional structured output format applied to provider requests.
    std::optional<structured::ResponseFormat> response_format;
#endif
};

struct CloudOptions
{
    /// Azure OpenAI API version query parameter (default `"2024-10-21"`).
    std::string azure_api_version;
    /// AWS region for Bedrock endpoints and SigV4 signing (default `"us-east-1"`).
    std::string aws_region;
    /// Optional AWS SigV4 credentials for Bedrock (`BEDROCK`).
    std::string aws_access_key_id;
    std::string aws_secret_access_key;
    std::string aws_session_token;
    /// Google Cloud project and location for Vertex AI (`VERTEX_AI`).
    std::string gcp_project;
    std::string gcp_location;
};

struct AgentOptions
{
    int max_iterations = 10;
    LoopDetectionOptions loop_detection;
    HttpOptions http;
    RetryOptions retry;
    HistoryOptions history;
    ModelSettings model;
    UsageLimits usage_limits;
    CloudOptions cloud;

    /// Provider-specific request fields merged into every request body.
    std::map<std::string, nlohmann::json> extra_body;
    /// Provider-specific headers merged into every request.
    std::map<std::string, std::string> extra_headers;

    /// Overrides the provider default endpoint. For OpenAI-compatible providers
    /// this is required (for example `http://127.0.0.1:8888/v1`).
    std::string base_url;

    /// Emit `"tools": []` even when no tools are registered. Defaults to false
    /// because several servers reject empty tool arrays.
    bool include_tools_when_empty = false;

    std::vector<StopCondition> stop_conditions;
};

struct RunOptions
{
    /// -1 inherits `AgentOptions::max_iterations`.
    int max_iterations = -1;
    std::map<std::string, nlohmann::json> extra_body;
    std::map<std::string, std::string> extra_headers;
    std::optional<std::chrono::milliseconds> read_timeout;
    std::shared_ptr<std::atomic<bool>> cancel_flag;
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    /// Per-run override for `AgentOptions::model.response_format`.
    std::optional<structured::ResponseFormat> response_format;
#endif
};

} // namespace agent_sdk
