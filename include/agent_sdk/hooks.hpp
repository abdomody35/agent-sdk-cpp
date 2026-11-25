/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/types.hpp"

namespace agent_sdk
{

/// Result of a `before_tool` hook: allow, modify arguments, or block.
struct ToolDecision
{
    bool allow = true;
    std::optional<nlohmann::json> arguments;
    std::string block_message;

    static ToolDecision proceed()
    {
        return ToolDecision{};
    }

    static ToolDecision modify(nlohmann::json args)
    {
        ToolDecision decision;
        decision.arguments = std::move(args);
        return decision;
    }

    static ToolDecision block(std::string message)
    {
        ToolDecision decision;
        decision.allow = false;
        decision.block_message = std::move(message);
        return decision;
    }
};

/**
 * Composable lifecycle hooks.
 *
 * Hooks are invoked in registration order. A hook that throws before the
 * terminal DONE chunk fails the run with `InternalError`; an `after_agent`
 * hook runs after DONE, so its exception is logged instead.
 */
class AgentHook
{
public:
    virtual ~AgentHook() = default;

    virtual void before_agent(const std::string & /*user_id*/,
                              std::vector<nlohmann::json> & /*messages*/) {}

    virtual void before_model(const std::string & /*user_id*/,
                              nlohmann::json & /*request_body*/,
                              std::map<std::string, std::string> & /*headers*/) {}

    virtual void after_model(const std::string & /*user_id*/,
                             const std::string & /*text*/,
                             const std::string & /*thinking*/,
                             const std::vector<ToolCall> & /*tool_calls*/,
                             const std::optional<Usage> & /*usage*/) {}

    virtual ToolDecision before_tool(const std::string & /*user_id*/,
                                     const ToolCall & /*call*/,
                                     nlohmann::json & /*arguments*/)
    {
        return ToolDecision::proceed();
    }

    virtual void after_tool(const std::string & /*user_id*/,
                            const ToolInvocation & /*invocation*/) {}

    virtual void after_agent(const std::string & /*user_id*/,
                             const AgentResult & /*result*/) {}
};

struct StopContext
{
    int iteration = 0;
    std::string text;
    std::vector<ToolInvocation> tool_calls;
    std::optional<Usage> usage;
};

using StopCondition = std::function<bool(const StopContext &)>;

namespace stop_conditions
{

inline StopCondition has_terminal_tool_success()
{
    return [](const StopContext &context)
    {
        for (const auto &invocation : context.tool_calls)
        {
            if (invocation.terminal && invocation.success)
                return true;
        }
        return false;
    };
}

inline StopCondition has_tool_call(std::string name)
{
    return [name = std::move(name)](const StopContext &context)
    {
        for (const auto &invocation : context.tool_calls)
        {
            if (invocation.name == name)
                return true;
        }
        return false;
    };
}

inline StopCondition max_total_tokens(int limit)
{
    return [limit](const StopContext &context)
    {
        return context.usage.has_value() && context.usage->total_tokens >= limit;
    };
}

inline StopCondition custom(std::function<bool(const StopContext &)> predicate)
{
    return predicate;
}

} // namespace stop_conditions
} // namespace agent_sdk
