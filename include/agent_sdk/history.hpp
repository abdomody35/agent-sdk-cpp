/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstddef>
#include <set>
#include <string>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"

namespace agent_sdk
{
namespace detail
{

struct HistoryGroup
{
    std::size_t begin = 0;
    std::size_t end = 0;
    bool system = false;
};

inline std::vector<HistoryGroup> group_history(const std::vector<nlohmann::json> &messages)
{
    std::vector<HistoryGroup> groups;
    std::size_t index = 0;

    if (index < messages.size() &&
        json_string_or(messages[index], "role") == "system")
    {
        groups.push_back({index, index + 1, true});
        ++index;
    }

    while (index < messages.size())
    {
        const std::size_t begin = index;
        std::size_t end = index + 1;

        const bool assistant_with_tools =
            json_string_or(messages[index], "role") == "assistant" &&
            messages[index].contains("tool_calls") &&
            messages[index]["tool_calls"].is_array() &&
            !messages[index]["tool_calls"].empty();

        if (assistant_with_tools)
        {
            while (end < messages.size() &&
                   json_string_or(messages[end], "role") == "tool")
            {
                ++end;
            }
        }

        groups.push_back({begin, end, false});
        index = end;
    }

    return groups;
}

/**
 * Pair-safe sliding-window history trimming.
 *
 * The system message is preserved. Assistant `tool_calls` messages are never
 * separated from their `tool` results, and the most recent turn is always kept.
 * `max_messages` counts all retained messages, including the system message.
 *
 * Turns are never split: if the newest turn alone exceeds the budget it is kept
 * in full. Retained history also never begins with an assistant or tool
 * message, because some providers reject such conversations.
 */
inline void trim_history(std::vector<nlohmann::json> &messages, std::size_t max_messages)
{
    if (max_messages == 0 || messages.size() <= max_messages)
        return;

    const auto groups = group_history(messages);
    if (groups.empty())
        return;

    const std::size_t first_non_system = groups.front().system ? 1 : 0;
    if (groups.size() - first_non_system <= 1)
        return;

    const auto role_at = [&messages](std::size_t index) -> std::string
    {
        if (index >= messages.size())
            return {};
        return json_string_or(messages[index], "role");
    };

    // Anchor the window on the most recent user message so retained history
    // never begins with an assistant or tool message.
    std::size_t start = groups.size();
    for (std::size_t index = groups.size(); index > first_non_system; --index)
    {
        if (role_at(groups[index - 1].begin) == "user")
        {
            start = index - 1;
            break;
        }
    }

    if (start == groups.size())
        start = groups.size() - 1;

    std::size_t total = first_non_system == 1 ? 1 : 0;
    for (std::size_t index = start; index < groups.size(); ++index)
        total += groups[index].end - groups[index].begin;

    // Extend backwards one whole user turn at a time so retained history never
    // starts with an assistant message.
    while (start > first_non_system)
    {
        std::size_t previous_user = start;
        for (std::size_t index = start; index > first_non_system; --index)
        {
            if (role_at(groups[index - 1].begin) == "user")
            {
                previous_user = index - 1;
                break;
            }
        }

        if (previous_user == start)
            break;

        std::size_t turn_size = 0;
        for (std::size_t index = previous_user; index < start; ++index)
            turn_size += groups[index].end - groups[index].begin;

        if (total + turn_size > max_messages)
            break;

        total += turn_size;
        start = previous_user;
    }

    std::vector<nlohmann::json> trimmed;
    trimmed.reserve(messages.size());

    if (first_non_system == 1)
        trimmed.push_back(messages.front());

    for (std::size_t group_index = start; group_index < groups.size(); ++group_index)
    {
        const auto &group = groups[group_index];
        for (std::size_t index = group.begin; index < group.end; ++index)
            trimmed.push_back(messages[index]);
    }

    // Defensive: never leave a tool result without its assistant tool_calls.
    std::size_t first = first_non_system == 1 ? 1 : 0;
    while (first < trimmed.size() &&
           json_string_or(trimmed[first], "role") == "tool")
    {
        trimmed.erase(trimmed.begin() + static_cast<std::ptrdiff_t>(first));
    }

    messages.swap(trimmed);
}

inline bool has_orphan_tool_message(const std::vector<nlohmann::json> &messages)
{
    for (std::size_t index = 0; index < messages.size(); ++index)
    {
        if (json_string_or(messages[index], "role") != "tool")
            continue;

        if (index == 0)
            return true;

        const auto &previous = messages[index - 1];
        const bool previous_is_tool = json_string_or(previous, "role") == "tool";
        const bool previous_is_assistant_with_tools =
            json_string_or(previous, "role") == "assistant" &&
            previous.contains("tool_calls") &&
            previous["tool_calls"].is_array() &&
            !previous["tool_calls"].empty();

        if (!previous_is_tool && !previous_is_assistant_with_tools)
            return true;
    }
    return false;
}

/**
 * Drop a trailing assistant `tool_calls` message that never received results.
 *
 * This happens when a run is cancelled or fails partway through a tool batch.
 * Leaving it in history would make the next request invalid for providers that
 * require one result per call.
 */
inline void drop_incomplete_tool_turn(std::vector<nlohmann::json> &messages)
{
    std::size_t index = messages.size();
    while (index > 0 && json_string_or(messages[index - 1], "role") == "tool")
        --index;

    if (index == 0)
        return;

    const std::size_t assistant_index = index - 1;
    const auto &assistant = messages[assistant_index];
    if (json_string_or(assistant, "role") != "assistant" ||
        !assistant.contains("tool_calls") ||
        !assistant["tool_calls"].is_array() ||
        assistant["tool_calls"].empty())
    {
        return;
    }

    bool has_malformed_call = false;
    std::multiset<std::string> pending;
    for (const auto &call : assistant["tool_calls"])
    {
        if (call.is_object())
            pending.insert(json_string_or(call, "id"));
        else
            has_malformed_call = true;
    }

    for (std::size_t i = assistant_index + 1; i < messages.size(); ++i)
    {
        const auto it = pending.find(json_string_or(messages[i], "tool_call_id"));
        if (it != pending.end())
            pending.erase(it);
    }

    if (!pending.empty() || has_malformed_call)
    {
        messages.erase(messages.begin() + static_cast<std::ptrdiff_t>(assistant_index),
                       messages.end());
    }
}

} // namespace detail
} // namespace agent_sdk
