/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cctype>
#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <type_traits>

#include "agent_sdk/detail/json_include.hpp"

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

inline std::string sanitize_utf8(const std::string &s)
{
    std::string out;
    out.reserve(s.size());
    const std::size_t n = s.size();
    std::size_t i = 0;
    while (i < n)
    {
        const unsigned char b0 = static_cast<unsigned char>(s[i]);
        if (b0 < 0x80U)
        {
            out.push_back(static_cast<char>(b0));
            ++i;
        }
        else if (b0 >= 0xC2U && b0 <= 0xDFU)
        {
            if (i + 1 < n && (static_cast<unsigned char>(s[i + 1]) & 0xC0U) == 0x80U)
            {
                out.push_back(s[i]);
                out.push_back(s[i + 1]);
                i += 2;
            }
            else
            {
                out += "\xEF\xBF\xBD";
                ++i;
            }
        }
        else if (b0 >= 0xE0U && b0 <= 0xEFU)
        {
            if (i + 2 < n)
            {
                const unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
                const unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
                const bool valid_b1 = (b1 & 0xC0U) == 0x80U &&
                                      !(b0 == 0xE0U && b1 < 0xA0U) &&
                                      !(b0 == 0xEDU && b1 >= 0xA0U);
                if (valid_b1 && (b2 & 0xC0U) == 0x80U)
                {
                    out.push_back(s[i]);
                    out.push_back(s[i + 1]);
                    out.push_back(s[i + 2]);
                    i += 3;
                    continue;
                }
            }
            out += "\xEF\xBF\xBD";
            ++i;
        }
        else if (b0 >= 0xF0U && b0 <= 0xF4U)
        {
            if (i + 3 < n)
            {
                const unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
                const unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
                const unsigned char b3 = static_cast<unsigned char>(s[i + 3]);
                const bool valid_b1 = (b1 & 0xC0U) == 0x80U &&
                                      !(b0 == 0xF0U && b1 < 0x90U) &&
                                      !(b0 == 0xF4U && b1 > 0x8FU);
                if (valid_b1 && (b2 & 0xC0U) == 0x80U && (b3 & 0xC0U) == 0x80U)
                {
                    out.push_back(s[i]);
                    out.push_back(s[i + 1]);
                    out.push_back(s[i + 2]);
                    out.push_back(s[i + 3]);
                    i += 4;
                    continue;
                }
            }
            out += "\xEF\xBF\xBD";
            ++i;
        }
        else
        {
            out += "\xEF\xBF\xBD";
            ++i;
        }
    }
    return out;
}

inline std::string utf8_truncate_prefix(const std::string &s, std::size_t max_bytes)
{
    if (s.size() <= max_bytes)
        return s;
    if (max_bytes == 0)
        return {};

    std::size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(s[cut]) & 0xC0U) == 0x80U)
        --cut;

    if (cut > 0)
    {
        // Step back to the lead byte of the codepoint ending at `cut` and verify its full length fits.
        std::size_t last_start = cut - 1;
        int continuations = 0;
        while (last_start > 0 && continuations < 3 &&
               (static_cast<unsigned char>(s[last_start]) & 0xC0U) == 0x80U)
        {
            --last_start;
            ++continuations;
        }
        const unsigned char lead = static_cast<unsigned char>(s[last_start]);
        std::size_t expected_len = 0;
        if (lead < 0x80U)
            expected_len = 1;
        else if (lead >= 0xC2U && lead <= 0xDFU)
            expected_len = 2;
        else if (lead >= 0xE0U && lead <= 0xEFU)
            expected_len = 3;
        else if (lead >= 0xF0U && lead <= 0xF4U)
            expected_len = 4;
        if (expected_len == 0 || last_start + expected_len > cut)
            cut = last_start;
    }
    return s.substr(0, cut);
}

inline std::string utf8_truncate_suffix(const std::string &s, std::size_t max_bytes)
{
    if (s.size() <= max_bytes)
        return s;
    if (max_bytes == 0)
        return {};

    std::size_t start = s.size() - max_bytes;
    while (start < s.size() && (static_cast<unsigned char>(s[start]) & 0xC0U) == 0x80U)
        ++start;
    return s.substr(start);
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

/// Serialize JSON without throwing on non-UTF-8 byte sequences in strings.
inline std::string safe_json_dump(const nlohmann::json &value)
{
    return value.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

inline std::string canonical_dump(const nlohmann::json &value)
{
    return safe_json_dump(canonicalize(value));
}

/// Convert a tool result into the text placed in a `role: tool` message.
inline std::string json_to_string(const nlohmann::json &value)
{
    if (value.is_null())
        return "null";
    if (value.is_string())
        return value.get<std::string>();
    return safe_json_dump(value);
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

inline std::string json_string_or(const nlohmann::json &object,
                                  const char *key,
                                  const std::string &fallback = {})
{
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string())
        return fallback;
    return it->get<std::string>();
}

inline int json_int_or(const nlohmann::json &object,
                       const char *key,
                       int fallback = 0)
{
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer())
        return fallback;

    if (it->is_number_unsigned())
    {
        const auto value = it->get<std::uint64_t>();
        if (value > static_cast<std::uint64_t>(std::numeric_limits<int>::max()))
            return fallback;
        return static_cast<int>(value);
    }

    const auto value = it->get<std::int64_t>();
    if (value < static_cast<std::int64_t>(std::numeric_limits<int>::min()) ||
        value > static_cast<std::int64_t>(std::numeric_limits<int>::max()))
    {
        return fallback;
    }
    return static_cast<int>(value);
}

inline int clamp_token_count(int value)
{
    return value > 0 ? value : 0;
}

inline int saturating_add_int(int lhs, int rhs)
{
    const int a = clamp_token_count(lhs);
    const int b = clamp_token_count(rhs);
    constexpr int kMax = std::numeric_limits<int>::max();
    if (a > kMax - b)
        return kMax;
    return a + b;
}

inline int json_token_count_or(const nlohmann::json &object,
                               const char *key,
                               int fallback = 0)
{
    const int safe_fallback = clamp_token_count(fallback);
    if (!object.is_object())
        return safe_fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer())
        return safe_fallback;

    constexpr int kMax = std::numeric_limits<int>::max();
    if (it->is_number_unsigned())
    {
        const auto value = it->get<std::uint64_t>();
        if (value > static_cast<std::uint64_t>(kMax))
            return kMax;
        return static_cast<int>(value);
    }

    const auto value = it->get<std::int64_t>();
    if (value <= 0)
        return 0;
    if (value > static_cast<std::int64_t>(kMax))
        return kMax;
    return static_cast<int>(value);
}

inline std::size_t json_size_or(const nlohmann::json &object,
                                const char *key,
                                std::size_t fallback = 0)
{
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number_integer())
        return fallback;

    if (it->is_number_unsigned())
    {
        const auto value = it->get<std::uint64_t>();
        if (value > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
            return fallback;
        return static_cast<std::size_t>(value);
    }

    const auto value = it->get<std::int64_t>();
    if (value < 0 ||
        static_cast<std::uint64_t>(value) >
            static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
    {
        return fallback;
    }
    return static_cast<std::size_t>(value);
}

inline bool json_bool_or(const nlohmann::json &object,
                         const char *key,
                         bool fallback = false)
{
    if (!object.is_object())
        return fallback;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_boolean())
        return fallback;
    return it->get<bool>();
}

template <typename IntT>
inline IntT require_json_int(const nlohmann::json &object, const char *key)
{
    const auto &value = object.at(key);
    if (!value.is_number_integer())
    {
        throw std::invalid_argument(std::string("'") + key + "' must be an integer");
    }

    if constexpr (std::is_unsigned_v<IntT>)
    {
        if (value.is_number_unsigned())
        {
            const auto parsed = value.get<std::uint64_t>();
            if (parsed > static_cast<std::uint64_t>(std::numeric_limits<IntT>::max()))
                throw std::invalid_argument(std::string("'") + key + "' is out of range");
            return static_cast<IntT>(parsed);
        }
        const auto parsed = value.get<std::int64_t>();
        if (parsed < 0 ||
            static_cast<std::uint64_t>(parsed) >
                static_cast<std::uint64_t>(std::numeric_limits<IntT>::max()))
        {
            throw std::invalid_argument(
                std::string("'") + key + "' must not be negative or out of range");
        }
        return static_cast<IntT>(parsed);
    }
    else
    {
        if (value.is_number_unsigned())
        {
            const auto parsed = value.get<std::uint64_t>();
            if (parsed > static_cast<std::uint64_t>(std::numeric_limits<IntT>::max()))
                throw std::invalid_argument(std::string("'") + key + "' is out of range");
            return static_cast<IntT>(parsed);
        }
        const auto parsed = value.get<std::int64_t>();
        if (parsed < static_cast<std::int64_t>(std::numeric_limits<IntT>::min()) ||
            parsed > static_cast<std::int64_t>(std::numeric_limits<IntT>::max()))
        {
            throw std::invalid_argument(std::string("'") + key + "' is out of range");
        }
        return static_cast<IntT>(parsed);
    }
}

} // namespace detail
} // namespace agent_sdk
