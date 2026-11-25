/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cctype>
#include <map>
#include <string>

#include <nlohmann/json.hpp>

namespace agent_sdk
{
namespace detail
{

inline std::string trim_copy(const std::string &value)
{
    std::size_t begin = 0;
    std::size_t end = value.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(value[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1])))
        --end;
    return value.substr(begin, end - begin);
}

/**
 * Parse a tool-argument payload that must be a JSON object.
 *
 * Empty input is treated as an empty object. Malformed JSON, and valid JSON
 * that is not an object, are rejected so callers never execute a tool with
 * silently coerced arguments.
 */
inline bool parse_json_object(const std::string &text, nlohmann::json &out, std::string &error)
{
    out = nlohmann::json::object();
    error.clear();

    const std::string trimmed = trim_copy(text);
    if (trimmed.empty())
        return true;

    try
    {
        nlohmann::json parsed = nlohmann::json::parse(trimmed);
        if (!parsed.is_object())
        {
            error = "tool arguments must be a JSON object, got " + std::string(parsed.type_name());
            return false;
        }
        out = std::move(parsed);
        return true;
    }
    catch (const std::exception &e)
    {
        error = e.what();
        return false;
    }
}

/// Recursively sort object keys so equal JSON values compare byte-for-byte.
inline nlohmann::json canonicalize(const nlohmann::json &value)
{
    if (value.is_object())
    {
        std::map<std::string, nlohmann::json> sorted;
        for (auto it = value.begin(); it != value.end(); ++it)
        {
            sorted.emplace(it.key(), canonicalize(it.value()));
        }
        return nlohmann::json(sorted);
    }

    if (value.is_array())
    {
        nlohmann::json result = nlohmann::json::array();
        for (const auto &item : value)
        {
            result.push_back(canonicalize(item));
        }
        return result;
    }

    return value;
}

inline std::string canonical_dump(const nlohmann::json &value)
{
    return canonicalize(value).dump();
}

/// Convert a tool result into the text placed in a `role: tool` message.
inline std::string json_to_string(const nlohmann::json &value)
{
    if (value.is_null())
        return "null";
    if (value.is_string())
        return value.get<std::string>();
    return value.dump();
}

/// Recursively merge `overlay` into `target`; non-object values replace.
inline void merge_into(nlohmann::json &target, const nlohmann::json &overlay)
{
    if (target.is_object() && overlay.is_object())
    {
        for (auto it = overlay.begin(); it != overlay.end(); ++it)
        {
            if (target.contains(it.key()) && target[it.key()].is_object() && it.value().is_object())
            {
                merge_into(target[it.key()], it.value());
            }
            else
            {
                target[it.key()] = it.value();
            }
        }
        return;
    }
    target = overlay;
}

} // namespace detail
} // namespace agent_sdk
