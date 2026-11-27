/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <map>
#include <string>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/options.hpp"

namespace agent_sdk
{
namespace detail
{

inline nlohmann::json openai_tool_choice(const std::string &choice)
{
    if (choice == "auto" || choice == "none")
        return nlohmann::json(choice);
    if (choice == "required" || choice == "any")
        return nlohmann::json("required");
    return {{"type", "function"}, {"function", {{"name", choice}}}};
}

inline void apply_model_settings(nlohmann::json &body, const ModelSettings &settings)
{
    if (settings.temperature)
        body["temperature"] = *settings.temperature;
    if (settings.top_p)
        body["top_p"] = *settings.top_p;
    if (settings.max_tokens)
        body["max_tokens"] = *settings.max_tokens;
    if (!settings.stop.empty())
        body["stop"] = settings.stop;
    if (settings.tool_choice && !settings.tool_choice->empty())
        body["tool_choice"] = openai_tool_choice(*settings.tool_choice);
    if (settings.enable_thinking)
        body["enable_thinking"] = *settings.enable_thinking;
}

inline void apply_extra_body(nlohmann::json &body,
                             const std::map<std::string, nlohmann::json> &extra)
{
    for (const auto &entry : extra)
    {
        if (body.is_object() && body.contains(entry.first) &&
            body[entry.first].is_object() && entry.second.is_object())
        {
            merge_into(body[entry.first], entry.second);
        }
        else
        {
            body[entry.first] = entry.second;
        }
    }
}

inline void apply_extra_headers(std::map<std::string, std::string> &headers,
                                const std::map<std::string, std::string> &extra)
{
    for (const auto &entry : extra)
        headers[entry.first] = entry.second;
}

inline std::string message_content_text(const nlohmann::json &message)
{
    if (!message.is_object() || !message.contains("content"))
        return {};
    const auto &content = message["content"];
    if (content.is_string())
        return content.get<std::string>();
    if (content.is_null())
        return {};
    return safe_json_dump(content);
}

} // namespace detail
} // namespace agent_sdk
