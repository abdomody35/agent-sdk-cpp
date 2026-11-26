/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/options.hpp"
#include "agent_sdk/transport.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{

struct ProviderRequest
{
    std::string url;
    std::map<std::string, std::string> headers;
    nlohmann::json body = nlohmann::json::object();
};

struct ProviderTurn
{
    std::string text;
    std::string thinking;
    std::vector<nlohmann::json> thinking_blocks;
    std::vector<ToolCall> tool_calls;
    std::optional<Usage> usage;
    std::string finish_reason;
    std::optional<Error> error;
};

struct StreamCallbacks
{
    std::function<void(const std::string &)> on_text;
    std::function<void(const std::string &)> on_thinking;
};

/// Incremental, provider-specific stream parser.
class StreamDecoder
{
public:
    virtual ~StreamDecoder() = default;

    virtual void feed(const char *data, std::size_t size) = 0;
    virtual ProviderTurn finish() = 0;
};

class ProviderAdapter
{
public:
    virtual ~ProviderAdapter() = default;

    virtual LlmProvider kind() const = 0;

    virtual ProviderRequest build_request(
        const std::vector<nlohmann::json> &messages,
        const nlohmann::json &tool_schemas,
        const AgentOptions &options,
        const RunOptions &run_options) const = 0;

    /// Optional post-serialization hook invoked after `before_model` hooks
    /// (for example to compute AWS SigV4 signatures over the final body).
    virtual void finalize_http_request(HttpRequest & /*request*/,
                                       const AgentOptions & /*options*/,
                                       const RunOptions & /*run_options*/) const
    {
    }

    virtual std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const = 0;
};

} // namespace agent_sdk
