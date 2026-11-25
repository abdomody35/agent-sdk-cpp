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

#include <nlohmann/json.hpp>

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
        messages[index].is_object() &&
        messages[index].value("role", std::string{}) == "system")
    {
        groups.push_back({index, index + 1, true});
        ++index;
    }

    while (index < messages.size())
    {
        const std::size_t begin = index;
        std::size_t end = index + 1;

        const bool assistant_with_tools =
            messages[index].is_object() &&
            messages[index].value("role", std::string{}) == "assistant" &&
            messages[index].contains("tool_calls") &&
            messages[index]["tool_calls"].is_array() &&
            !messages[index]["tool_calls"].empty();

        if (assistant_with_tools)
        {
            while (end < messages.size() &&
                   messages[end].is_object() &&
                   messages[end].value("role", std::string{}) == "tool")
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
        if (index >= messages.size() || !messages[index].is_object())
            return {};
        return messages[index].value("role", std::string{});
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
           trimmed[first].is_object() &&
           trimmed[first].value("role", std::string{}) == "tool")
    {
        trimmed.erase(trimmed.begin() + static_cast<std::ptrdiff_t>(first));
    }

    messages.swap(trimmed);
}

inline bool has_orphan_tool_message(const std::vector<nlohmann::json> &messages)
{
    for (std::size_t index = 0; index < messages.size(); ++index)
    {
        if (!messages[index].is_object() ||
            messages[index].value("role", std::string{}) != "tool")
        {
            continue;
        }

        if (index == 0)
            return true;

        const auto &previous = messages[index - 1];
        const bool previous_is_tool =
            previous.is_object() && previous.value("role", std::string{}) == "tool";
        const bool previous_is_assistant_with_tools =
            previous.is_object() &&
            previous.value("role", std::string{}) == "assistant" &&
            previous.contains("tool_calls");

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
    std::size_t assistant_index = messages.size();
    for (std::size_t index = messages.size(); index > 0; --index)
    {
        const auto &message = messages[index - 1];
        if (message.is_object() &&
            message.value("role", std::string{}) == "assistant" &&
            message.contains("tool_calls") &&
            message["tool_calls"].is_array() &&
            !message["tool_calls"].empty())
        {
            assistant_index = index - 1;
            break;
        }
    }

    if (assistant_index == messages.size())
        return;

    std::set<std::string> pending;
    for (const auto &call : messages[assistant_index]["tool_calls"])
    {
        if (call.is_object())
            pending.insert(call.value("id", std::string{}));
    }

    for (std::size_t index = assistant_index + 1; index < messages.size(); ++index)
    {
        if (!messages[index].is_object() ||
            messages[index].value("role", std::string{}) != "tool")
        {
            break;
        }
        pending.erase(messages[index].value("tool_call_id", std::string{}));
    }

    if (!pending.empty())
    {
        messages.erase(messages.begin() + static_cast<std::ptrdiff_t>(assistant_index),
                       messages.end());
    }
}

} // namespace detail
} // namespace agent_sdk
