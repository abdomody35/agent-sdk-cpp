/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"
#include "agent_sdk/detail/json_utils.hpp"

#include "agent_sdk/error.hpp"

namespace agent_sdk
{

/// Supported wire dialects.
enum class LlmProvider
{
    OLLAMA = 0,          ///< Ollama native `/api/chat`
    OPENROUTER = 1,      ///< OpenRouter (OpenAI-compatible wire format)
    OPENAI_COMPATIBLE = 2, ///< Any OpenAI-compatible endpoint (Unsloth, vLLM, llama.cpp, ...)
    ANTHROPIC = 3        ///< Anthropic Messages API
};

enum class StopReason
{
    Completed,
    TerminalTool,
    StopCondition,
    MaxIterations,
    LoopDetected,
    UsageLimitReached,
    Cancelled,
    Error
};

inline const char *to_string(StopReason reason)
{
    switch (reason)
    {
    case StopReason::Completed:
        return "completed";
    case StopReason::TerminalTool:
        return "terminal_tool";
    case StopReason::StopCondition:
        return "stop_condition";
    case StopReason::MaxIterations:
        return "max_iterations";
    case StopReason::LoopDetected:
        return "loop_detected";
    case StopReason::UsageLimitReached:
        return "usage_limit_reached";
    case StopReason::Cancelled:
        return "cancelled";
    case StopReason::Error:
        return "error";
    }
    return "unknown";
}

struct Usage
{
    int prompt_tokens = 0;
    int completion_tokens = 0;
    int total_tokens = 0;

    void add(const Usage &other)
    {
        const int other_prompt = detail::clamp_token_count(other.prompt_tokens);
        const int other_completion = detail::clamp_token_count(other.completion_tokens);
        const int other_sum = detail::saturating_add_int(other_prompt, other_completion);
        const int other_total = other.total_tokens > 0 ? other.total_tokens : other_sum;

        prompt_tokens = detail::saturating_add_int(prompt_tokens, other_prompt);
        completion_tokens = detail::saturating_add_int(completion_tokens, other_completion);
        total_tokens = detail::saturating_add_int(total_tokens, other_total);
    }

    nlohmann::json to_json() const
    {
        return {
            {"prompt_tokens", prompt_tokens},
            {"completion_tokens", completion_tokens},
            {"total_tokens", total_tokens}};
    }
};

struct ToolCall
{
    std::string id;
    std::string name;
    std::string arguments; ///< Raw JSON text, exactly as received.
};

struct ToolInvocation
{
    std::string id;
    std::string name;
    nlohmann::json arguments = nlohmann::json::object();
    nlohmann::json result = nlohmann::json::object();
    bool success = true;
    bool terminal = false;
    long long duration_ms = 0;
};

struct AgentResult
{
    std::string text;
    std::string thinking;
    std::vector<ToolInvocation> tool_calls;
    std::optional<Usage> usage;
    StopReason stop_reason = StopReason::Completed;
    int iterations = 0;
    std::string finish_reason;
    std::optional<Error> error;

    bool ok() const
    {
        return !error.has_value() && stop_reason != StopReason::Error;
    }
};

/// Streaming event emitted by `runStream` / `processMessageStream`.
struct StreamChunk
{
    enum Type
    {
        THINKING = 0,
        TOOL_CALL,
        TOOL_RESULT,
        ASSISTANT_MESSAGE,
        ERROR,
        DONE,
        USAGE
    };

    Type type = DONE;
    nlohmann::json data = nlohmann::json::object();
};

} // namespace agent_sdk
