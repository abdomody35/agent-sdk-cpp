/*
 * agent-sdk-cpp - single-file distribution
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 *
 * GENERATED FILE - do not edit.
 * Regenerate with: python3 tools/amalgamate.py
 */
#pragma once

#ifndef AGENT_SDK_INCLUDED
#define AGENT_SDK_INCLUDED 1

#ifndef AGENT_SDK_SINGLE_HEADER_HPP
#define AGENT_SDK_SINGLE_HEADER_HPP
#endif

#ifndef AGENT_SDK_AMALGAMATED
#define AGENT_SDK_AMALGAMATED 1
#endif

// ---------------------------------------------------------------------------
// agent_sdk/version.hpp
// ---------------------------------------------------------------------------
#define AGENT_SDK_VERSION_MAJOR 1
#define AGENT_SDK_VERSION_MINOR 0
#define AGENT_SDK_VERSION_PATCH 0
#define AGENT_SDK_VERSION_STRING "1.0.0"

namespace agent_sdk
{

/// Compile-time version string, e.g. "1.0.0".
inline constexpr const char *kVersion = AGENT_SDK_VERSION_STRING;

/// Runtime accessor for the version string.
inline constexpr const char *version_string() noexcept
{
    return AGENT_SDK_VERSION_STRING;
}

} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/detail/json_include.hpp
// ---------------------------------------------------------------------------
#if defined(__has_include)
#if __has_include(<nlohmann/json.hpp>)
#include <nlohmann/json.hpp>
#elif __has_include("agent_sdk/third_party/nlohmann/json.hpp")
#include "agent_sdk/third_party/nlohmann/json.hpp"
#else
#include <nlohmann/json.hpp>
#endif
#else
#include <nlohmann/json.hpp>
#endif

// ---------------------------------------------------------------------------
// agent_sdk/detail/json_utils.hpp
// ---------------------------------------------------------------------------
#include <cctype>
#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <type_traits>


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

// ---------------------------------------------------------------------------
// agent_sdk/detail/redaction.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cctype>
#include <map>
#include <mutex>
#include <regex>
#include <set>
#include <string>
#include <vector>

namespace agent_sdk
{
namespace detail
{

inline void replace_all(std::string &text, const std::string &from, const std::string &to)
{
    if (from.empty())
        return;

    std::size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos)
    {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

/**
 * Process-wide registry of literal secrets (API keys, tokens).
 *
 * Exact values registered here are removed from every log line, independent of
 * their shape. This is the last line of defence; pattern-based redaction below
 * catches common header and key formats even when a secret was never registered.
 */
class SecretRegistry
{
public:
    static SecretRegistry &instance()
    {
        static SecretRegistry registry;
        return registry;
    }

    void add(const std::string &secret)
    {
        if (secret.size() < 4)
            return;
        std::lock_guard<std::mutex> lock(mutex_);
        secrets_.insert(secret);
    }

    std::size_t size() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return secrets_.size();
    }

    std::string redact(std::string text) const
    {
        std::vector<std::string> secrets;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            secrets.assign(secrets_.begin(), secrets_.end());
        }
        std::sort(secrets.begin(), secrets.end(),
                  [](const std::string &a, const std::string &b)
                  { return a.size() > b.size(); });

        for (const auto &secret : secrets)
        {
            replace_all(text, secret, "[REDACTED]");
        }

        static const std::regex aws_sigv4(
            R"re((AWS4-HMAC-SHA256\s+)(?!\[REDACTED\])([^\r\n"'}\\]+))re",
            std::regex_constants::icase);
        text = std::regex_replace(text, aws_sigv4, "$1[REDACTED]");

        static const std::regex header_value(
            R"re(((?:x-api-key|x-goog-api-key|x-amz-security-token|authorization|api[_-]?key|aws[_-]?secret[_-]?access[_-]?key|aws[_-]?session[_-]?token|secret[_-]?access[_-]?key)(?:\\"|['"])?\s*[:=]\s*(?:\\"|['"])?(?:(?:bearer|basic|token|apikey)\s+)?)(?!\[REDACTED\](?:$|[\s"',}\]\\]))([^\s"',}\]\\]+))re",
            std::regex_constants::icase);
        text = std::regex_replace(text, header_value, "$1[REDACTED]");

        static const std::regex query_secret(
            R"re(([?&](?:key|api[_-]?key)=)(?!\[REDACTED\](?:$|[&\s"',}\]\\]))([^&\s"',}\]\\]+))re",
            std::regex_constants::icase);
        text = std::regex_replace(text, query_secret, "$1[REDACTED]");

        static const std::regex bearer(
            R"re(([Bb]earer\s+)([A-Za-z0-9._~+/=-]{8,}))re",
            std::regex_constants::icase);
        text = std::regex_replace(text, bearer, "$1[REDACTED]");

        static const std::regex openai_style_key(R"re((sk-[A-Za-z0-9_-]{8,}))re");
        text = std::regex_replace(text, openai_style_key, "[REDACTED]");

        static const std::regex google_api_key(R"re((AIza[0-9A-Za-z_-]{16,}))re");
        text = std::regex_replace(text, google_api_key, "[REDACTED]");

        return text;
    }

private:
    SecretRegistry() = default;
    mutable std::mutex mutex_;
    std::set<std::string> secrets_;
};

inline void register_secret(const std::string &secret)
{
    SecretRegistry::instance().add(secret);
}

inline void register_header_secrets(const std::map<std::string, std::string> &headers)
{
    auto to_lower = [](std::string text)
    {
        for (char &c : text)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text;
    };

    auto trim = [](const std::string &text) -> std::string
    {
        std::size_t begin = 0;
        std::size_t end = text.size();
        while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
            ++begin;
        while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
            --end;
        return text.substr(begin, end - begin);
    };

    for (const auto &entry : headers)
    {
        const std::string key = to_lower(entry.first);
        if (key != "authorization" && key != "x-api-key" &&
            key != "x-goog-api-key" && key != "x-amz-security-token" &&
            key != "api-key" && key != "api_key")
        {
            continue;
        }

        const std::string value = trim(entry.second);
        if (value.empty())
            continue;

        std::size_t pos = 0;
        while (pos < value.size() && !std::isspace(static_cast<unsigned char>(value[pos])))
            ++pos;
        const std::string scheme =
            pos < value.size() ? to_lower(value.substr(0, pos)) : std::string{};
        if (key == "authorization" && scheme == "aws4-hmac-sha256")
            continue;

        register_secret(value);

        if (!scheme.empty() &&
            (scheme == "bearer" || scheme == "basic" ||
             scheme == "token" || scheme == "apikey"))
        {
            const std::string token = trim(value.substr(pos));
            if (!token.empty())
                register_secret(token);
        }
    }
}

inline std::size_t registered_secret_count()
{
    return SecretRegistry::instance().size();
}

inline std::string redact_secrets(const std::string &text)
{
    return SecretRegistry::instance().redact(text);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/error.hpp
// ---------------------------------------------------------------------------
#include <string>

namespace agent_sdk
{

enum class ErrorCode
{
    None = 0,
    AuthError,
    RateLimited,
    HttpError,
    ServerError,
    Timeout,
    NetworkError,
    InvalidResponse,
    InvalidToolArguments,
    UnknownTool,
    ToolExecutionError,
    MaxIterationsReached,
    LoopDetected,
    UsageLimitReached,
    Cancelled,
    InvalidConfig,
    InternalError
};

inline const char *to_string(ErrorCode code)
{
    switch (code)
    {
    case ErrorCode::None:
        return "none";
    case ErrorCode::AuthError:
        return "auth_error";
    case ErrorCode::RateLimited:
        return "rate_limited";
    case ErrorCode::HttpError:
        return "http_error";
    case ErrorCode::ServerError:
        return "server_error";
    case ErrorCode::Timeout:
        return "timeout";
    case ErrorCode::NetworkError:
        return "network_error";
    case ErrorCode::InvalidResponse:
        return "invalid_response";
    case ErrorCode::InvalidToolArguments:
        return "invalid_tool_arguments";
    case ErrorCode::UnknownTool:
        return "unknown_tool";
    case ErrorCode::ToolExecutionError:
        return "tool_execution_error";
    case ErrorCode::MaxIterationsReached:
        return "max_iterations_reached";
    case ErrorCode::LoopDetected:
        return "loop_detected";
    case ErrorCode::UsageLimitReached:
        return "usage_limit_reached";
    case ErrorCode::Cancelled:
        return "cancelled";
    case ErrorCode::InvalidConfig:
        return "invalid_config";
    case ErrorCode::InternalError:
        return "internal_error";
    }
    return "unknown";
}

/// Structured, transport-independent failure information.
struct Error
{
    ErrorCode code = ErrorCode::InternalError;
    std::string message;
    std::string detail;
    int http_status = 0;
    std::string tool_signature;
    bool retryable = false;

    bool ok() const { return code == ErrorCode::None; }
};

} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/history.hpp
// ---------------------------------------------------------------------------
#include <cstddef>
#include <set>
#include <string>
#include <vector>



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

// ---------------------------------------------------------------------------
// agent_sdk/types.hpp
// ---------------------------------------------------------------------------
#include <optional>
#include <string>
#include <vector>



namespace agent_sdk
{

/// Supported wire dialects and provider presets.
enum class LlmProvider
{
    OLLAMA = 0,            ///< Ollama native `/api/chat`
    OPENROUTER = 1,        ///< OpenRouter (OpenAI-compatible wire format)
    OPENAI_COMPATIBLE = 2, ///< Any OpenAI-compatible endpoint (Unsloth, vLLM, llama.cpp, ...)
    ANTHROPIC = 3,         ///< Anthropic Messages API
    OPENAI = 4,            ///< Official OpenAI Chat Completions (`/v1/chat/completions`)
    OPENAI_RESPONSES = 5,  ///< OpenAI Responses API (`/v1/responses`)
    GEMINI = 6,            ///< Google Gemini native `generateContent` / `streamGenerateContent`
    AZURE_OPENAI = 7,      ///< Azure OpenAI / Azure AI Foundry Chat Completions
    BEDROCK = 8,           ///< AWS Bedrock Runtime ConverseStream API
    VERTEX_AI = 9,         ///< Google Cloud Vertex AI (Gemini & Claude)
    COHERE = 10,           ///< Cohere v2 Chat API (`/v2/chat`)
    DEEPSEEK = 11,         ///< DeepSeek (OpenAI-compatible)
    GROQ = 12,             ///< Groq (OpenAI-compatible)
    XAI = 13,              ///< xAI Grok (OpenAI-compatible)
    MISTRAL = 14,          ///< Mistral AI (OpenAI-compatible with tool-ID normalization)
    TOGETHER = 15,         ///< Together AI (OpenAI-compatible)
    FIREWORKS = 16,        ///< Fireworks AI (OpenAI-compatible)
    CEREBRAS = 17,         ///< Cerebras (OpenAI-compatible)
    PERPLEXITY = 18,       ///< Perplexity Sonar (OpenAI-compatible)
    NVIDIA = 19,           ///< NVIDIA NIM (OpenAI-compatible)
    SAMBANOVA = 20,        ///< SambaNova Cloud (OpenAI-compatible)
    GITHUB_MODELS = 21,    ///< GitHub Models (OpenAI-compatible)
    MOONSHOT = 22,         ///< Moonshot AI / Kimi (OpenAI-compatible)
    DASHSCOPE = 23,        ///< Alibaba Cloud DashScope / Qwen (OpenAI-compatible)
    LM_STUDIO = 24,        ///< LM Studio local server (OpenAI-compatible)
    LLAMA_CPP = 25,        ///< llama.cpp server (OpenAI-compatible)
    VLLM = 26,             ///< vLLM OpenAI-compatible server
    UNSLOTH = 27,          ///< Unsloth Studio local server (OpenAI-compatible)
    CUSTOM = 28            ///< User-supplied `ProviderAdapter`
};

inline const char *to_string(LlmProvider provider)
{
    switch (provider)
    {
    case LlmProvider::OLLAMA:
        return "ollama";
    case LlmProvider::OPENROUTER:
        return "openrouter";
    case LlmProvider::OPENAI_COMPATIBLE:
        return "openai_compatible";
    case LlmProvider::ANTHROPIC:
        return "anthropic";
    case LlmProvider::OPENAI:
        return "openai";
    case LlmProvider::OPENAI_RESPONSES:
        return "openai_responses";
    case LlmProvider::GEMINI:
        return "gemini";
    case LlmProvider::AZURE_OPENAI:
        return "azure_openai";
    case LlmProvider::BEDROCK:
        return "bedrock";
    case LlmProvider::VERTEX_AI:
        return "vertex_ai";
    case LlmProvider::COHERE:
        return "cohere";
    case LlmProvider::DEEPSEEK:
        return "deepseek";
    case LlmProvider::GROQ:
        return "groq";
    case LlmProvider::XAI:
        return "xai";
    case LlmProvider::MISTRAL:
        return "mistral";
    case LlmProvider::TOGETHER:
        return "together";
    case LlmProvider::FIREWORKS:
        return "fireworks";
    case LlmProvider::CEREBRAS:
        return "cerebras";
    case LlmProvider::PERPLEXITY:
        return "perplexity";
    case LlmProvider::NVIDIA:
        return "nvidia";
    case LlmProvider::SAMBANOVA:
        return "sambanova";
    case LlmProvider::GITHUB_MODELS:
        return "github_models";
    case LlmProvider::MOONSHOT:
        return "moonshot";
    case LlmProvider::DASHSCOPE:
        return "dashscope";
    case LlmProvider::LM_STUDIO:
        return "lm_studio";
    case LlmProvider::LLAMA_CPP:
        return "llama_cpp";
    case LlmProvider::VLLM:
        return "vllm";
    case LlmProvider::UNSLOTH:
        return "unsloth";
    case LlmProvider::CUSTOM:
        return "custom";
    }
    return "unknown";
}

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

// ---------------------------------------------------------------------------
// agent_sdk/hooks.hpp
// ---------------------------------------------------------------------------
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>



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

// ---------------------------------------------------------------------------
// agent_sdk/logging.hpp
// ---------------------------------------------------------------------------
#include <atomic>
#include <functional>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>


namespace agent_sdk
{

enum class LogLevel
{
    Trace = 0,
    Debug,
    Info,
    Warning,
    Error,
    Critical,
    Off
};

using LogCallback = std::function<void(LogLevel, const std::string &)>;

inline const char *to_string(LogLevel level)
{
    switch (level)
    {
    case LogLevel::Trace:
        return "TRACE";
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warning:
        return "WARNING";
    case LogLevel::Error:
        return "ERROR";
    case LogLevel::Critical:
        return "CRITICAL";
    case LogLevel::Off:
        return "OFF";
    }
    return "UNKNOWN";
}

namespace detail
{

inline const char *log_level_name(LogLevel level)
{
    return agent_sdk::to_string(level);
}

inline void stderr_logger(LogLevel level, const std::string &message)
{
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    std::cerr << "[" << log_level_name(level) << "] " << message << '\n';
}

inline LogCallback make_default_logger()
{
#ifdef AGENT_SDK_ENABLE_LOGGING
    return &stderr_logger;
#else
    return LogCallback{};
#endif
}

inline std::atomic<int> &log_level_slot()
{
    static std::atomic<int> level{static_cast<int>(LogLevel::Info)};
    return level;
}

inline std::mutex &logger_mutex()
{
    static std::mutex mutex;
    return mutex;
}

inline LogCallback &logger_slot()
{
    static LogCallback callback = make_default_logger();
    return callback;
}

inline void format_arguments(std::ostringstream &out, const char *format)
{
    if (format != nullptr)
        out << format;
}

template <typename T, typename... Rest>
void format_arguments(std::ostringstream &out, const char *format, T &&value, Rest &&...rest)
{
    while (*format != '\0')
    {
        if (format[0] == '{' && format[1] == '}')
        {
            out << std::forward<T>(value);
            format_arguments(out, format + 2, std::forward<Rest>(rest)...);
            return;
        }
        out << *format++;
    }
}

} // namespace detail

inline void set_log_level(LogLevel level)
{
    detail::log_level_slot().store(static_cast<int>(level));
}

inline LogLevel get_log_level()
{
    return static_cast<LogLevel>(detail::log_level_slot().load());
}

/// Install a log sink. Pass an empty callback to silence logging.
inline void set_logger(LogCallback callback)
{
    std::lock_guard<std::mutex> lock(detail::logger_mutex());
    detail::logger_slot() = std::move(callback);
}

inline void log_message(LogLevel level, const std::string &message)
{
    if (level == LogLevel::Off)
        return;
    if (static_cast<int>(level) < detail::log_level_slot().load())
        return;

    LogCallback callback;
    {
        std::lock_guard<std::mutex> lock(detail::logger_mutex());
        callback = detail::logger_slot();
    }
    if (!callback)
        return;

    callback(level, detail::redact_secrets(message));
}

template <typename... Args>
inline void logf(LogLevel level, const char *format, Args &&...args)
{
    if (level == LogLevel::Off)
        return;
    if (static_cast<int>(level) < detail::log_level_slot().load())
        return;

    std::ostringstream out;
    detail::format_arguments(out, format, std::forward<Args>(args)...);
    log_message(level, out.str());
}

} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/options.hpp
// ---------------------------------------------------------------------------
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>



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
};

} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/detail/httplib_include.hpp
// ---------------------------------------------------------------------------
#if defined(__has_include)
#if __has_include(<httplib.h>)
#include <httplib.h>
#elif __has_include("agent_sdk/third_party/httplib.h")
#include "agent_sdk/third_party/httplib.h"
#else
#include <httplib.h>
#endif
#else
#include <httplib.h>
#endif

// ---------------------------------------------------------------------------
// agent_sdk/detail/line_buffer.hpp
// ---------------------------------------------------------------------------
#include <string>

namespace agent_sdk
{
namespace detail
{

/**
 * Re-entrant line splitter for streamed byte data.
 *
 * The buffer is a member, never thread-local, so independent streams on the
 * same thread cannot corrupt one another. Every instance owns its state.
 */
class LineBuffer
{
public:
    template <typename OnLine>
    void feed(const char *data, std::size_t size, OnLine &&on_line)
    {
        if (data != nullptr && size > 0)
        {
            buffer_.append(data, size);
        }

        std::size_t start = 0;
        for (;;)
        {
            const auto pos = buffer_.find('\n', start);
            if (pos == std::string::npos)
                break;

            std::string line = buffer_.substr(start, pos - start);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();

            on_line(line);
            start = pos + 1;
        }

        if (start > 0)
        {
            buffer_.erase(0, start);
        }
    }

    template <typename OnLine>
    void flush(OnLine &&on_line)
    {
        if (buffer_.empty())
            return;

        std::string line = std::move(buffer_);
        buffer_.clear();
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!line.empty())
            on_line(line);
    }

    void clear() { buffer_.clear(); }
    bool empty() const { return buffer_.empty(); }
    const std::string &remainder() const { return buffer_; }

private:
    std::string buffer_;
};

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/detail/url.hpp
// ---------------------------------------------------------------------------
#include <cctype>
#include <cstdlib>
#include <iomanip>
#include <sstream>
#include <string>

namespace agent_sdk
{
namespace detail
{

struct ParsedUrl
{
    std::string scheme;
    std::string host;   ///< Host without IPv6 brackets.
    std::string port;   ///< Numeric port as text.
    std::string path;   ///< Path including the query string, never empty.
    bool secure = false;
    int port_number = 0;
};

inline std::string to_lower_ascii(std::string value)
{
    for (char &c : value)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return value;
}

inline bool parse_url(const std::string &url, ParsedUrl &out, std::string *error = nullptr)
{
    out = ParsedUrl{};

    const auto scheme_end = url.find("://");
    if (scheme_end == std::string::npos)
    {
        if (error)
            *error = "URL is missing a scheme (expected http:// or https://)";
        return false;
    }

    out.scheme = to_lower_ascii(url.substr(0, scheme_end));
    if (out.scheme != "http" && out.scheme != "https")
    {
        if (error)
            *error = "unsupported URL scheme '" + out.scheme + "' (expected http or https)";
        return false;
    }
    out.secure = (out.scheme == "https");

    const std::size_t authority_start = scheme_end + 3;
    const std::size_t authority_end = url.find_first_of("/?#", authority_start);
    std::string authority = url.substr(
        authority_start,
        authority_end == std::string::npos ? std::string::npos : authority_end - authority_start);

    // Strip optional userinfo. Credentials in URLs are not supported for requests.
    const auto at = authority.rfind('@');
    if (at != std::string::npos)
    {
        authority = authority.substr(at + 1);
    }

    if (authority.empty())
    {
        if (error)
            *error = "URL is missing a host";
        return false;
    }

    if (authority.front() == '[')
    {
        const auto close = authority.find(']');
        if (close == std::string::npos)
        {
            if (error)
                *error = "malformed IPv6 host (missing ']')";
            return false;
        }
        out.host = authority.substr(1, close - 1);
        if (close + 1 < authority.size())
        {
            if (authority[close + 1] != ':')
            {
                if (error)
                    *error = "malformed IPv6 host (expected ':' after ']')";
                return false;
            }
            out.port = authority.substr(close + 2);
        }
    }
    else
    {
        const auto colon = authority.rfind(':');
        const auto first_colon = authority.find(':');
        if (colon != first_colon)
        {
            if (error)
                *error = "invalid host (multiple ':' without IPv6 brackets)";
            return false;
        }
        if (colon != std::string::npos)
        {
            out.host = authority.substr(0, colon);
            out.port = authority.substr(colon + 1);
        }
        else
        {
            out.host = authority;
        }
    }

    if (out.host.empty())
    {
        if (error)
            *error = "URL is missing a host";
        return false;
    }

    if (out.port.empty())
    {
        out.port = out.secure ? "443" : "80";
    }

    for (const char c : out.port)
    {
        if (!std::isdigit(static_cast<unsigned char>(c)))
        {
            if (error)
                *error = "invalid port '" + out.port + "'";
            return false;
        }
    }

    char *end_ptr = nullptr;
    const long parsed_port = std::strtol(out.port.c_str(), &end_ptr, 10);
    if (end_ptr == nullptr || *end_ptr != '\0' || parsed_port <= 0 || parsed_port > 65535)
    {
        if (error)
            *error = "invalid port '" + out.port + "'";
        return false;
    }
    out.port_number = static_cast<int>(parsed_port);

    if (authority_end == std::string::npos)
    {
        out.path = "/";
    }
    else
    {
        out.path = url.substr(authority_end);
        if (out.path.empty() || out.path.front() == '?' || out.path.front() == '#')
        {
            out.path = "/" + out.path;
        }
        const auto fragment = out.path.find('#');
        if (fragment != std::string::npos)
        {
            out.path.erase(fragment);
        }
    }

    return true;
}

inline std::string url_encode(const std::string &value)
{
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex << std::uppercase;

    for (const char c : value)
    {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) || c == '-' || c == '_' || c == '.' || c == '~')
        {
            escaped << c;
            continue;
        }
        escaped << '%' << std::setw(2) << static_cast<int>(byte);
    }

    return escaped.str();
}

/// Percent-encode a single URI path segment while preserving RFC 3986 `@` (used by Vertex publisher IDs).
inline std::string url_encode_path_segment(const std::string &value)
{
    std::ostringstream escaped;
    escaped.fill('0');
    escaped << std::hex << std::uppercase;

    for (const char c : value)
    {
        const unsigned char byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) || c == '-' || c == '_' || c == '.' || c == '~' || c == '@')
        {
            escaped << c;
            continue;
        }
        escaped << '%' << std::setw(2) << static_cast<int>(byte);
    }

    return escaped.str();
}

/// Join a base URL and a suffix without producing a doubled or missing slash.
inline std::string join_url(const std::string &base, const std::string &suffix)
{
    if (base.empty())
        return suffix;
    if (suffix.empty())
        return base;

    const bool base_slash = base.back() == '/';
    const bool suffix_slash = suffix.front() == '/';

    if (base_slash && suffix_slash)
        return base + suffix.substr(1);
    if (!base_slash && !suffix_slash)
        return base + "/" + suffix;
    return base + suffix;
}

/// Remove a single trailing slash, unless the value is only a scheme root.
inline std::string trim_trailing_slash(std::string value)
{
    while (value.size() > 1 && value.back() == '/')
        value.pop_back();
    return value;
}

/// Strip `#fragment` and split `url` into its path prefix and `?query` suffix.
inline void split_url_query(const std::string &url,
                            std::string &base,
                            std::string &query)
{
    const auto hash = url.find('#');
    const std::string clean = hash == std::string::npos ? url : url.substr(0, hash);
    const auto question = clean.find('?');
    if (question == std::string::npos)
    {
        base = clean;
        query.clear();
        return;
    }
    base = clean.substr(0, question);
    query = clean.substr(question);
}

inline bool has_query_param(const std::string &query, const std::string &name)
{
    if (query.empty() || name.empty())
        return false;

    std::size_t pos = query.front() == '?' ? 1 : 0;
    while (pos <= query.size())
    {
        const auto amp = query.find('&', pos);
        const std::string token =
            amp == std::string::npos ? query.substr(pos) : query.substr(pos, amp - pos);
        const auto eq = token.find('=');
        const std::string key = eq == std::string::npos ? token : token.substr(0, eq);
        if (key == name)
            return true;
        if (amp == std::string::npos)
            break;
        pos = amp + 1;
    }
    return false;
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/transport.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <chrono>
#include <ctime>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <string>
#include <utility>


namespace agent_sdk
{

struct HttpRequest
{
    std::string method = "POST";
    std::string url;
    std::map<std::string, std::string> headers;
    std::string body;
    std::string content_type = "application/json";
};

struct HttpResponse
{
    int status = 0;
    std::map<std::string, std::string> headers;
    std::string body;
    std::string error;
    bool transport_ok = false;
    bool timed_out = false;

    bool ok() const { return transport_ok && status >= 200 && status < 300; }
};

class HttpTransport
{
public:
    virtual ~HttpTransport() = default;

    virtual HttpResponse send(const HttpRequest &request, const HttpOptions &options) = 0;

    /// Stream the response body. Returns true only for a 2xx response.
    virtual bool stream(const HttpRequest &request,
                        const HttpOptions &options,
                        const std::function<bool(const char *, std::size_t)> &on_data,
                        HttpResponse &out) = 0;
};

namespace detail
{

inline httplib::Headers to_httplib_headers(const std::map<std::string, std::string> &headers)
{
    httplib::Headers result;
    for (const auto &entry : headers)
    {
        result.emplace(entry.first, entry.second);
    }
    return result;
}

constexpr long long kMaxTimeoutMs = std::numeric_limits<int>::max();

inline std::pair<time_t, time_t> split_timeout_ms(std::chrono::milliseconds timeout)
{
    const long long clamped = std::clamp<long long>(timeout.count(), 0, kMaxTimeoutMs);
    return {static_cast<time_t>(clamped / 1000),
            static_cast<time_t>((clamped % 1000) * 1000)};
}

// `httplib::Client` and `httplib::SSLClient` expose the same timeout API, so the
// shared part is configured once and TLS-specific settings stay in their overload.
template <typename ClientT>
inline void configure_timeouts(ClientT &client, const HttpOptions &options)
{
    const auto connect = split_timeout_ms(options.connect_timeout);
    const auto read = split_timeout_ms(options.read_timeout);
    const auto write = split_timeout_ms(options.write_timeout);
    client.set_connection_timeout(connect.first, connect.second);
    client.set_read_timeout(read.first, read.second);
    client.set_write_timeout(write.first, write.second);
    client.set_follow_location(options.follow_redirects);
}

inline void configure_client(httplib::Client &client, const HttpOptions &options)
{
    configure_timeouts(client, options);
}

#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
inline void configure_client(httplib::SSLClient &client, const HttpOptions &options)
{
    configure_timeouts(client, options);
    client.enable_server_certificate_verification(options.verify_ssl);
    if (!options.ca_cert_path.empty())
        client.set_ca_cert_path(options.ca_cert_path);
}
#endif

inline HttpResponse make_transport_error(const std::string &message, bool timed_out = false)
{
    HttpResponse response;
    response.error = message;
    response.transport_ok = false;
    response.timed_out = timed_out;
    return response;
}

/// A read that ran past the read timeout is reported as an HTTP read error by
/// cpp-httplib; classify it as a timeout so callers can react to it.
inline bool looks_like_timeout(httplib::Error error,
                               std::chrono::milliseconds elapsed,
                               const HttpOptions &options)
{
    return error == httplib::Error::Timeout ||
           error == httplib::Error::ConnectionTimeout ||
           (error == httplib::Error::Read && elapsed >= options.read_timeout) ||
           (error == httplib::Error::Write && elapsed >= options.write_timeout);
}

inline HttpResponse transport_failure(httplib::Error error,
                                      std::chrono::milliseconds elapsed,
                                      const HttpOptions &options)
{
    return make_transport_error(httplib::to_string(error),
                                looks_like_timeout(error, elapsed, options));
}

template <typename ClientT>
HttpResponse perform_send(ClientT &client,
                          const HttpRequest &request,
                          const ParsedUrl &parsed,
                          const HttpOptions &options)
{
    const auto started = std::chrono::steady_clock::now();

    httplib::Request req;
    req.method = request.method.empty() ? "POST" : request.method;
    req.path = parsed.path;
    req.headers = to_httplib_headers(request.headers);
    if (!request.body.empty())
    {
        req.body = request.body;
        if (!request.content_type.empty() && !req.has_header("Content-Type"))
            req.set_header("Content-Type", request.content_type);
    }

    auto result = client.send(req);

    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started);

    HttpResponse response;
    if (!result)
    {
        response = transport_failure(result.error(), elapsed, options);
        return response;
    }

    response.transport_ok = true;
    response.status = result->status;
    response.body = result->body;
    for (const auto &header : result->headers)
        response.headers[header.first] = header.second;
    return response;
}

template <typename ClientT>
bool perform_stream(ClientT &client,
                    const HttpRequest &request,
                    const ParsedUrl &parsed,
                    const HttpOptions &options,
                    const std::function<bool(const char *, std::size_t)> &on_data,
                    HttpResponse &out)
{
    int response_status = 0;
    auto last_activity = std::chrono::steady_clock::now();
    std::string captured;

    httplib::Request req;
    req.method = request.method.empty() ? "POST" : request.method;
    req.path = parsed.path;
    req.headers = to_httplib_headers(request.headers);
    if (!request.content_type.empty() && !req.has_header("Content-Type"))
        req.set_header("Content-Type", request.content_type);
    req.body = request.body;

    req.response_handler = [&](const httplib::Response &res) -> bool
    {
        response_status = res.status;
        captured.clear();
        last_activity = std::chrono::steady_clock::now();
        return true;
    };

    req.content_receiver = [&](const char *data,
                               std::size_t size,
                               std::size_t /*offset*/,
                               std::size_t /*total_length*/) -> bool
    {
        last_activity = std::chrono::steady_clock::now();
        constexpr std::size_t kCaptureLimit = 64 * 1024;
        if (captured.size() < kCaptureLimit)
        {
            const std::size_t remaining = kCaptureLimit - captured.size();
            captured.append(data, std::min(size, remaining));
        }
        if (response_status >= 200 && response_status < 300)
            return on_data(data, size);
        return true;
    };

    auto result = client.send(req);

    const auto idle_elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - last_activity);

    out.body = std::move(captured);
    if (!result)
    {
        out.transport_ok = false;
        const HttpResponse failure = transport_failure(result.error(), idle_elapsed, options);
        out.error = failure.error;
        out.timed_out = failure.timed_out;
        return false;
    }

    out.transport_ok = true;
    out.status = result->status;
    for (const auto &header : result->headers)
        out.headers[header.first] = header.second;
    return out.ok();
}

} // namespace detail

class HttplibTransport : public HttpTransport
{
public:
    HttpResponse send(const HttpRequest &request, const HttpOptions &options) override
    {
        detail::ParsedUrl parsed;
        std::string parse_error;
        if (!detail::parse_url(request.url, parsed, &parse_error))
        {
            return detail::make_transport_error("invalid URL: " + parse_error);
        }

        if (parsed.secure)
        {
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
            httplib::SSLClient client(parsed.host, parsed.port_number);
            detail::configure_client(client, options);
            return detail::perform_send(client, request, parsed, options);
#else
            return detail::make_transport_error(
                "HTTPS support is not compiled in; define CPPHTTPLIB_OPENSSL_SUPPORT");
#endif
        }

        httplib::Client client(parsed.host, parsed.port_number);
        detail::configure_client(client, options);
        return detail::perform_send(client, request, parsed, options);
    }

    bool stream(const HttpRequest &request,
                const HttpOptions &options,
                const std::function<bool(const char *, std::size_t)> &on_data,
                HttpResponse &out) override
    {
        out = HttpResponse{};

        detail::ParsedUrl parsed;
        std::string parse_error;
        if (!detail::parse_url(request.url, parsed, &parse_error))
        {
            out.error = "invalid URL: " + parse_error;
            return false;
        }

        if (parsed.secure)
        {
#ifdef CPPHTTPLIB_OPENSSL_SUPPORT
            httplib::SSLClient client(parsed.host, parsed.port_number);
            detail::configure_client(client, options);
            return detail::perform_stream(client, request, parsed, options, on_data, out);
#else
            out.error = "HTTPS support is not compiled in; define CPPHTTPLIB_OPENSSL_SUPPORT";
            return false;
#endif
        }

        httplib::Client client(parsed.host, parsed.port_number);
        detail::configure_client(client, options);
        return detail::perform_stream(client, request, parsed, options, on_data, out);
    }
};

/**
 * Backward-compatible convenience HTTP client.
 *
 * Prefer `HttpTransport` for new code: it exposes status codes, response
 * headers and transport errors without losing detail.
 */
class HttpClient
{
public:
    explicit HttpClient(HttpOptions options = HttpOptions{})
        : options_(std::move(options)), transport_(std::make_unique<HttplibTransport>())
    {
    }

    std::optional<nlohmann::json> get(const std::string &url,
                                      const std::map<std::string, std::string> &headers = {})
    {
        HttpRequest request;
        request.method = "GET";
        request.url = url;
        request.headers = headers;
        return parse_json_response(transport_->send(request, options_));
    }

    std::optional<nlohmann::json> post(const std::string &url,
                                       const nlohmann::json &body,
                                       const std::map<std::string, std::string> &headers = {})
    {
        HttpRequest request;
        request.method = "POST";
        request.url = url;
        request.headers = headers;
        request.body = detail::safe_json_dump(body);
        return parse_json_response(transport_->send(request, options_));
    }

    bool postStream(const std::string &url,
                    const nlohmann::json &body,
                    const std::map<std::string, std::string> &headers,
                    std::function<void(const std::string &)> on_chunk)
    {
        HttpRequest request;
        request.method = "POST";
        request.url = url;
        request.headers = headers;
        request.body = detail::safe_json_dump(body);

        detail::LineBuffer lines;
        HttpResponse response;
        const bool ok = transport_->stream(
            request, options_,
            [&](const char *data, std::size_t size)
            {
                lines.feed(data, size, [&](const std::string &line)
                           {
                               if (on_chunk && !line.empty())
                                   on_chunk(line);
                           });
                return true;
            },
            response);

        if (ok)
        {
            lines.flush([&](const std::string &line)
                        {
                            if (on_chunk && !line.empty())
                                on_chunk(line);
                        });
        }
        else
        {
            logf(LogLevel::Error, "streaming request to {} failed: {}", url, response.error);
        }
        return ok;
    }

    std::string urlEncode(const std::string &value) const
    {
        return detail::url_encode(value);
    }

private:
    std::optional<nlohmann::json> parse_json_response(const HttpResponse &response)
    {
        if (!response.ok())
        {
            logf(LogLevel::Error, "HTTP request failed (status {}): {}", response.status, response.error);
            return std::nullopt;
        }

        try
        {
            return nlohmann::json::parse(response.body);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Error, "failed to parse JSON response: {}", e.what());
            return std::nullopt;
        }
    }

    HttpOptions options_;
    std::unique_ptr<HttpTransport> transport_;
};

} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/provider.hpp
// ---------------------------------------------------------------------------
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>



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

// ---------------------------------------------------------------------------
// agent_sdk/detail/provider_utils.hpp
// ---------------------------------------------------------------------------
#include <map>
#include <string>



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

// ---------------------------------------------------------------------------
// agent_sdk/detail/sse.hpp
// ---------------------------------------------------------------------------
#include <functional>
#include <string>


namespace agent_sdk
{
namespace detail
{

/**
 * Minimal Server-Sent Events decoder.
 *
 * Provider streams used by this SDK emit one JSON payload per `data:` line.
 * Comment/keep-alive lines (`: ping`) are ignored. Bare JSON lines are
 * accepted as a pragmatic fallback for compatible servers.
 */
class SseParser
{
public:
    using Handler = std::function<void(const std::string &)>;

    explicit SseParser(Handler handler) : handler_(std::move(handler)) {}

    void feed(const char *data, std::size_t size)
    {
        lines_.feed(data, size, [this](const std::string &line) { on_line(line); });
    }

    void flush()
    {
        lines_.flush([this](const std::string &line) { on_line(line); });
    }

    void reset() { lines_.clear(); }

private:
    void on_line(const std::string &line)
    {
        if (line.empty() || line.front() == ':')
            return;

        if (line.rfind("data:", 0) == 0)
        {
            std::string payload = line.substr(5);
            if (!payload.empty() && payload.front() == ' ')
                payload.erase(payload.begin());
            if (!payload.empty())
                handler_(payload);
            return;
        }

        if (!line.empty() && (line.front() == '{' || line.front() == '['))
        {
            handler_(line);
        }
    }

    LineBuffer lines_;
    Handler handler_;
};

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/anthropic.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline std::string anthropic_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 12 && base.compare(base.size() - 12, 12, "/v1/messages") == 0)
        return base + query;
    if (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0)
        return join_url(base, "messages") + query;
    return join_url(base, "v1/messages") + query;
}

inline nlohmann::json anthropic_text_block(const std::string &text)
{
    return {{"type", "text"}, {"text", text}};
}

inline nlohmann::json anthropic_tool_use_block(const nlohmann::json &tool_call)
{
    const auto &function = tool_call.contains("function") && tool_call["function"].is_object()
                               ? tool_call["function"]
                               : nlohmann::json::object();

    nlohmann::json input = nlohmann::json::object();
    if (function.contains("arguments"))
    {
        const auto &arguments = function["arguments"];
        if (arguments.is_string())
        {
            std::string ignored;
            nlohmann::json parsed;
            if (parse_json_object(arguments.get<std::string>(), parsed, ignored))
                input = std::move(parsed);
        }
        else if (arguments.is_object())
        {
            input = arguments;
        }
    }

    std::string id = json_string_or(tool_call, "id");
    if (id.empty())
        id = "tool_call";

    return {
        {"type", "tool_use"},
        {"id", std::move(id)},
        {"name", json_string_or(function, "name")},
        {"input", std::move(input)}};
}

inline nlohmann::json anthropic_tool_result_block(const nlohmann::json &message)
{
    std::string id = json_string_or(message, "tool_call_id");
    if (id.empty())
        id = "tool_call";

    return {
        {"type", "tool_result"},
        {"tool_use_id", std::move(id)},
        {"content", message_content_text(message)}};
}

inline void append_anthropic_message(nlohmann::json &messages,
                                     const std::string &role,
                                     nlohmann::json blocks)
{
    if (messages.is_array() && !messages.empty() &&
        json_string_or(messages.back(), "role") == role)
    {
        auto &content = messages.back()["content"];
        if (content.is_string())
        {
            nlohmann::json converted = nlohmann::json::array();
            if (!content.get<std::string>().empty())
                converted.push_back(anthropic_text_block(content.get<std::string>()));
            content = std::move(converted);
        }
        for (auto &block : blocks)
            content.push_back(std::move(block));
        return;
    }

    messages.push_back({{"role", role}, {"content", std::move(blocks)}});
}

inline nlohmann::json anthropic_messages(const std::vector<nlohmann::json> &messages,
                                         std::string &system)
{
    nlohmann::json converted = nlohmann::json::array();
    std::vector<std::string> system_parts;

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        const std::string role = json_string_or(message, "role");
        if (role == "system")
        {
            const std::string text = message_content_text(message);
            if (!text.empty())
                system_parts.push_back(text);
            continue;
        }

        if (role == "user")
        {
            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back(anthropic_text_block(message_content_text(message)));
            append_anthropic_message(converted, "user", std::move(blocks));
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json blocks = nlohmann::json::array();
            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (!block.is_object())
                        continue;
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "thinking" || block_type == "redacted_thinking")
                        blocks.push_back(block);
                }
            }

            const std::string text = message_content_text(message);
            if (!text.empty())
                blocks.push_back(anthropic_text_block(text));

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                    blocks.push_back(anthropic_tool_use_block(tool_call));
            }

            if (!blocks.empty())
                append_anthropic_message(converted, "assistant", std::move(blocks));
            continue;
        }

        if (role == "tool")
        {
            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back(anthropic_tool_result_block(message));
            append_anthropic_message(converted, "user", std::move(blocks));
            continue;
        }
    }

    for (std::size_t index = 0; index < system_parts.size(); ++index)
    {
        if (index > 0)
            system += "\n\n";
        system += system_parts[index];
    }

    return converted;
}

inline nlohmann::json anthropic_tools(const nlohmann::json &tool_schemas)
{
    nlohmann::json tools = nlohmann::json::array();
    if (!tool_schemas.is_array())
        return tools;

    for (const auto &schema : tool_schemas)
    {
        if (!schema.is_object())
            continue;

        if (schema.contains("function") && schema["function"].is_object())
        {
            const auto &function = schema["function"];
            nlohmann::json tool = {
                {"name", json_string_or(function, "name")},
                {"description", json_string_or(function, "description")},
                {"input_schema",
                 function.contains("parameters") && !function["parameters"].is_null()
                     ? function["parameters"]
                     : nlohmann::json{{"type", "object"}}}};
            tools.push_back(std::move(tool));
        }
        else
        {
            tools.push_back(schema);
        }
    }

    return tools;
}

inline nlohmann::json anthropic_tool_choice(const std::string &choice)
{
    if (choice == "auto")
        return {{"type", "auto"}};
    if (choice == "required" || choice == "any")
        return {{"type", "any"}};
    if (choice == "none")
        return {{"type", "none"}};
    return {{"type", "tool"}, {"name", choice}};
}

inline nlohmann::json anthropic_build_request_body(const std::string &model,
                                                    const std::vector<nlohmann::json> &messages,
                                                    const nlohmann::json &tool_schemas,
                                                    const AgentOptions &options,
                                                    const RunOptions &run_options,
                                                    bool include_model = true)
{
    std::string system;
    nlohmann::json converted = anthropic_messages(messages, system);

    nlohmann::json body = nlohmann::json::object();
    if (include_model)
        body["model"] = model;
    body["max_tokens"] = options.model.max_tokens.value_or(4096);
    body["stream"] = true;
    body["messages"] = std::move(converted);

    if (!system.empty())
        body["system"] = system;

    if (!tool_schemas.empty() || options.include_tools_when_empty)
        body["tools"] = anthropic_tools(tool_schemas);

    if (options.model.temperature)
        body["temperature"] = *options.model.temperature;
    if (options.model.top_p)
        body["top_p"] = *options.model.top_p;
    if (!options.model.stop.empty())
        body["stop_sequences"] = options.model.stop;
    if (options.model.tool_choice)
        body["tool_choice"] = anthropic_tool_choice(*options.model.tool_choice);

    auto has_thinking_field = [](const std::map<std::string, nlohmann::json> &extra,
                                 const char *field) -> bool
    {
        const auto it = extra.find("thinking");
        return it != extra.end() && it->second.is_object() &&
               it->second.contains(field);
    };
    const bool options_explicit_budget = has_thinking_field(options.extra_body, "budget_tokens");
    const bool run_explicit_budget = has_thinking_field(run_options.extra_body, "budget_tokens");
    const bool run_overrides_type = has_thinking_field(run_options.extra_body, "type");
    const bool explicit_budget =
        run_explicit_budget || (options_explicit_budget && !run_overrides_type);

    if (options.model.enable_thinking && *options.model.enable_thinking)
    {
        const int max_tokens = options.model.max_tokens.value_or(4096);
        body["thinking"] = {
            {"type", "enabled"},
            {"budget_tokens", std::max(1024, max_tokens / 2)}};
    }

    apply_extra_body(body, options.extra_body);
    apply_extra_body(body, run_options.extra_body);

    if (body.contains("thinking") && body["thinking"].is_object())
    {
        const std::string thinking_type = json_string_or(body["thinking"], "type");
        if (thinking_type == "enabled")
        {
            if (options.model.enable_thinking && *options.model.enable_thinking &&
                !explicit_budget)
            {
                const int effective_max_tokens = json_int_or(body, "max_tokens", 4096);
                if (effective_max_tokens > 1024)
                {
                    body["thinking"]["budget_tokens"] = std::min(
                        std::max(1024, effective_max_tokens / 2),
                        effective_max_tokens - 1);
                }
            }
        }
        else if (!explicit_budget)
        {
            body["thinking"].erase("budget_tokens");
        }
    }

    return body;
}

class AnthropicAdapter : public ProviderAdapter
{
public:
    AnthropicAdapter(std::string model,
                     std::string api_key,
                     std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::ANTHROPIC; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = anthropic_endpoint(base_url_);
        request.body = anthropic_build_request_body(
            model_, messages, tool_schemas, options, run_options, true);
        request.headers["Content-Type"] = "application/json";
        request.headers["anthropic-version"] = "2023-06-01";
        if (!api_key_.empty())
            request.headers["x-api-key"] = api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
};

class AnthropicStreamDecoder : public StreamDecoder
{
public:
    explicit AnthropicStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_([this](const std::string &payload) { handle_payload(payload); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        while (!thinking_blocks_.empty())
            finalize_thinking(thinking_blocks_.begin()->first);
        while (!tools_.empty())
            finalize_tool(tools_.begin()->first);
        if (input_tokens_ > 0 || output_tokens_ > 0)
        {
            Usage usage;
            usage.prompt_tokens = input_tokens_;
            usage.completion_tokens = output_tokens_;
            usage.total_tokens = saturating_add_int(input_tokens_, output_tokens_);
            turn_.usage = usage;
        }
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string id;
        std::string name;
        nlohmann::json base_input = nlohmann::json::object();
        std::string partial_json;
    };

    void handle_payload(const std::string &payload)
    {
        if (payload == "[DONE]")
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Anthropic stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        const std::string type = json_string_or(chunk, "type");

        if (type == "error")
        {
            Error error;
            error.code = ErrorCode::InvalidResponse;
            if (chunk.contains("error") && chunk["error"].is_object())
            {
                error.message = json_string_or(chunk["error"], "message", "Anthropic stream error");
                error.detail = json_string_or(chunk["error"], "type");
            }
            else
            {
                error.message = "Anthropic stream error";
            }
            turn_.error = std::move(error);
            return;
        }

        if (type == "message_start")
        {
            if (chunk.contains("message") && chunk["message"].is_object())
            {
                const auto &message = chunk["message"];
                if (message.contains("usage") && message["usage"].is_object())
                {
                    const auto &u = message["usage"];
                    const int base_input = json_token_count_or(u, "input_tokens", 0);
                    const int cache_create = json_token_count_or(u, "cache_creation_input_tokens", 0);
                    const int cache_read = json_token_count_or(u, "cache_read_input_tokens", 0);
                    input_tokens_ = saturating_add_int(
                        base_input, saturating_add_int(cache_create, cache_read));
                }
                if (message.contains("model") && message["model"].is_string())
                    turn_.finish_reason.clear();
            }
            return;
        }

        if (type == "content_block_start")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            if (!chunk.contains("content_block") || !chunk["content_block"].is_object())
                return;

            const auto &block = chunk["content_block"];
            const std::string block_type = json_string_or(block, "type");

            if (block_type == "tool_use")
            {
                AccumulatedTool tool;
                tool.id = json_string_or(block, "id");
                if (tool.id.empty())
                    tool.id = "tool_call_" + std::to_string(index);
                tool.name = json_string_or(block, "name");
                if (block.contains("input") && !block["input"].is_null())
                {
                    if (!block["input"].is_object() || !block["input"].empty())
                        tool.base_input = block["input"];
                }
                tools_[index] = std::move(tool);
            }
            else if (block_type == "text")
            {
                const std::string text = json_string_or(block, "text");
                if (!text.empty())
                {
                    turn_.text += text;
                    if (callbacks_.on_text)
                        callbacks_.on_text(text);
                }
            }
            else if (block_type == "thinking")
            {
                const std::string thinking = json_string_or(block, "thinking");
                thinking_blocks_[index] = {
                    {"type", "thinking"},
                    {"thinking", thinking},
                    {"signature", json_string_or(block, "signature")}};
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }
            else if (block_type == "redacted_thinking")
            {
                thinking_blocks_[index] = {
                    {"type", "redacted_thinking"},
                    {"data", json_string_or(block, "data")}};
            }
            return;
        }

        if (type == "content_block_delta")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            if (!chunk.contains("delta") || !chunk["delta"].is_object())
                return;

            const auto &delta = chunk["delta"];
            const std::string delta_type = json_string_or(delta, "type");

            if (delta_type == "text_delta")
            {
                const std::string text = json_string_or(delta, "text");
                if (!text.empty())
                {
                    turn_.text += text;
                    if (callbacks_.on_text)
                        callbacks_.on_text(text);
                }
            }
            else if (delta_type == "thinking_delta")
            {
                const std::string thinking = json_string_or(delta, "thinking");
                if (!thinking.empty())
                {
                    auto &block = thinking_blocks_[index];
                    if (!block.is_object())
                        block = {{"type", "thinking"}, {"thinking", ""}, {"signature", ""}};
                    block["thinking"] = json_string_or(block, "thinking") + thinking;
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }
            else if (delta_type == "signature_delta")
            {
                const std::string signature = json_string_or(delta, "signature");
                if (!signature.empty())
                {
                    auto &block = thinking_blocks_[index];
                    if (!block.is_object())
                        block = {{"type", "thinking"}, {"thinking", ""}, {"signature", ""}};
                    block["signature"] = json_string_or(block, "signature") + signature;
                }
            }
            else if (delta_type == "input_json_delta" && delta.contains("partial_json") &&
                     delta["partial_json"].is_string())
            {
                tools_[index].partial_json += delta["partial_json"].get<std::string>();
            }
            return;
        }

        if (type == "content_block_stop")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            finalize_thinking(index);
            finalize_tool(index);
            return;
        }

        if (type == "message_delta")
        {
            if (chunk.contains("delta") && chunk["delta"].is_object())
            {
                const std::string stop_reason = json_string_or(chunk["delta"], "stop_reason");
                if (!stop_reason.empty())
                    turn_.finish_reason = stop_reason;
            }
            if (chunk.contains("usage") && chunk["usage"].is_object())
                output_tokens_ = json_token_count_or(chunk["usage"], "output_tokens", output_tokens_);
            return;
        }

        if (type == "message_stop")
        {
            return;
        }
    }

    void finalize_thinking(std::size_t index)
    {
        const auto it = thinking_blocks_.find(index);
        if (it == thinking_blocks_.end())
            return;

        nlohmann::json block = std::move(it->second);
        thinking_blocks_.erase(it);
        if (!block.is_object())
            return;

        const std::string type = json_string_or(block, "type");
        if (type == "thinking" && !json_string_or(block, "signature").empty())
        {
            turn_.thinking_blocks.push_back(std::move(block));
        }
        else if (type == "redacted_thinking" && !json_string_or(block, "data").empty())
        {
            turn_.thinking_blocks.push_back(std::move(block));
        }
    }

    void finalize_tool(std::size_t index)
    {
        const auto it = tools_.find(index);
        if (it == tools_.end())
            return;

        AccumulatedTool tool = std::move(it->second);
        tools_.erase(it);
        if (tool.name.empty())
            return;

        ToolCall call;
        call.id = std::move(tool.id);
        call.name = std::move(tool.name);
        if (!trim_copy(tool.partial_json).empty())
            call.arguments = std::move(tool.partial_json);
        else
            call.arguments = safe_json_dump(tool.base_input);
        turn_.tool_calls.push_back(std::move(call));
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::map<std::size_t, nlohmann::json> thinking_blocks_;
    int input_tokens_ = 0;
    int output_tokens_ = 0;
};

inline std::unique_ptr<StreamDecoder> AnthropicAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<AnthropicStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/openai_compatible.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline std::string openai_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 17 && base.compare(base.size() - 17, 17, "/chat/completions") == 0)
        return base + query;
    return join_url(base, "chat/completions") + query;
}

struct OpenAiAdapterOptions
{
    bool include_stream_usage = false;
    bool normalize_mistral_tool_ids = false;
};

inline bool is_valid_mistral_tool_id(const std::string &id)
{
    if (id.size() != 9)
        return false;
    for (const char ch : id)
    {
        if (!std::isalnum(static_cast<unsigned char>(ch)))
            return false;
    }
    return true;
}

inline std::string encode_mistral_tool_id(std::uint64_t hash)
{
    static constexpr char kAlphabet[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    constexpr std::uint64_t kBase = 62ULL;
    std::string out(9, '0');
    for (std::size_t i = 9; i > 0; --i)
    {
        out[i - 1] = kAlphabet[hash % kBase];
        hash /= kBase;
    }
    return out;
}

inline std::map<std::string, std::string> build_mistral_tool_id_map(
    const std::vector<nlohmann::json> &messages)
{
    std::map<std::string, std::string> mapping;
    std::set<std::string> used;

    auto record_valid = [&](const std::string &id)
    {
        if (is_valid_mistral_tool_id(id))
        {
            mapping[id] = id;
            used.insert(id);
        }
    };

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;
        if (message.contains("tool_calls") && message["tool_calls"].is_array())
        {
            for (const auto &call : message["tool_calls"])
            {
                if (call.is_object())
                    record_valid(json_string_or(call, "id"));
            }
        }
        const std::string tool_call_id = json_string_or(message, "tool_call_id");
        if (!tool_call_id.empty())
            record_valid(tool_call_id);
    }

    auto map_id = [&](const std::string &id)
    {
        if (id.empty() || mapping.find(id) != mapping.end())
            return;

        std::uint64_t hash = 14695981039346656037ULL;
        for (const char ch : id)
        {
            hash ^= static_cast<unsigned char>(ch);
            hash *= 1099511628211ULL;
        }

        std::string candidate = encode_mistral_tool_id(hash);
        while (used.count(candidate) > 0)
        {
            ++hash;
            candidate = encode_mistral_tool_id(hash);
        }
        used.insert(candidate);
        mapping[id] = std::move(candidate);
    };

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;
        if (message.contains("tool_calls") && message["tool_calls"].is_array())
        {
            for (const auto &call : message["tool_calls"])
            {
                if (call.is_object())
                    map_id(json_string_or(call, "id"));
            }
        }
        const std::string tool_call_id = json_string_or(message, "tool_call_id");
        if (!tool_call_id.empty())
            map_id(tool_call_id);
    }

    return mapping;
}

class OpenAiCompatibleAdapter : public ProviderAdapter
{
public:
    OpenAiCompatibleAdapter(LlmProvider kind,
                            std::string model,
                            std::string api_key,
                            std::string base_url,
                            OpenAiAdapterOptions adapter_options = {})
        : kind_(kind),
          model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          adapter_options_(adapter_options)
    {
    }

    LlmProvider kind() const override { return kind_; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = openai_endpoint(base_url_);

        std::map<std::string, std::string> mistral_ids;
        if (adapter_options_.normalize_mistral_tool_ids)
            mistral_ids = build_mistral_tool_id_map(messages);

        nlohmann::json sanitized_messages = nlohmann::json::array();
        for (const auto &message : messages)
        {
            if (message.is_object() &&
                (message.contains("thinking_blocks") ||
                 adapter_options_.normalize_mistral_tool_ids))
            {
                nlohmann::json copy = message;
                copy.erase("thinking_blocks");
                if (adapter_options_.normalize_mistral_tool_ids)
                {
                    if (copy.contains("tool_calls") && copy["tool_calls"].is_array())
                    {
                        for (auto &call : copy["tool_calls"])
                        {
                            if (!call.is_object())
                                continue;
                            const std::string id = json_string_or(call, "id");
                            const auto it = mistral_ids.find(id);
                            if (it != mistral_ids.end())
                                call["id"] = it->second;
                        }
                    }
                    const std::string tool_call_id = json_string_or(copy, "tool_call_id");
                    const auto it = mistral_ids.find(tool_call_id);
                    if (it != mistral_ids.end())
                        copy["tool_call_id"] = it->second;
                }
                sanitized_messages.push_back(std::move(copy));
            }
            else
            {
                sanitized_messages.push_back(message);
            }
        }

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = std::move(sanitized_messages);
        body["stream"] = true;
        if (adapter_options_.include_stream_usage)
            body["stream_options"] = {{"include_usage", true}};

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        apply_model_settings(body, options.model);
        if (kind_ == LlmProvider::MISTRAL &&
            body.contains("tool_choice") && body["tool_choice"] == "required")
        {
            body["tool_choice"] = "any";
        }
        apply_extra_body(body, options.extra_body);
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    LlmProvider kind_;
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    OpenAiAdapterOptions adapter_options_;
};

class OpenAiStreamDecoder : public StreamDecoder
{
public:
    explicit OpenAiStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_([this](const std::string &payload) { handle_payload(payload); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        finalize_tools();
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string id;
        std::string name;
        std::string arguments;
    };

    void handle_payload(const std::string &payload)
    {
        if (payload == "[DONE]")
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        if (chunk.contains("error") && !chunk["error"].is_null())
        {
            set_error(chunk["error"]);
            return;
        }

        if (chunk.contains("usage") && chunk["usage"].is_object())
            parse_usage(chunk["usage"]);

        if (!chunk.contains("choices") || !chunk["choices"].is_array() ||
            chunk["choices"].empty())
        {
            return;
        }

        const auto &choice = chunk["choices"][0];
        if (!choice.is_object())
            return;

        if (choice.contains("delta") && choice["delta"].is_object())
            handle_delta(choice["delta"]);

        const std::string finish_reason = json_string_or(choice, "finish_reason");
        if (!finish_reason.empty())
        {
            turn_.finish_reason = finish_reason;
            if (turn_.finish_reason == "error" && !turn_.error.has_value())
            {
                Error error;
                error.code = ErrorCode::InvalidResponse;
                error.message = "provider returned finish_reason=error";
                turn_.error = std::move(error);
            }
        }
    }

    void handle_delta(const nlohmann::json &delta)
    {
        if (delta.contains("content") && delta["content"].is_string())
        {
            const std::string text = delta["content"].get<std::string>();
            if (!text.empty())
            {
                turn_.text += text;
                if (callbacks_.on_text)
                    callbacks_.on_text(text);
            }
        }

        bool emitted_reasoning = false;
        if (delta.contains("reasoning") && delta["reasoning"].is_string())
        {
            const std::string thinking = delta["reasoning"].get<std::string>();
            if (!thinking.empty())
            {
                emitted_reasoning = true;
                turn_.thinking += thinking;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(thinking);
            }
        }

        if (delta.contains("reasoning_content") && delta["reasoning_content"].is_string())
        {
            const std::string thinking = delta["reasoning_content"].get<std::string>();
            if (!thinking.empty())
            {
                emitted_reasoning = true;
                turn_.thinking += thinking;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(thinking);
            }
        }

        if (!emitted_reasoning && delta.contains("reasoning_details") &&
            delta["reasoning_details"].is_array())
        {
            for (const auto &item : delta["reasoning_details"])
            {
                if (!item.is_object())
                    continue;
                std::string thinking = json_string_or(item, "text");
                if (thinking.empty())
                    thinking = json_string_or(item, "summary");
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }
        }

        if (delta.contains("tool_calls") && delta["tool_calls"].is_array())
        {
            for (const auto &tool_delta : delta["tool_calls"])
            {
                if (!tool_delta.is_object())
                    continue;

                const std::size_t index = json_size_or(tool_delta, "index", 0);
                auto &accumulated = tools_[index];

                const std::string id = json_string_or(tool_delta, "id");
                if (!id.empty())
                    accumulated.id = id;

                if (tool_delta.contains("function") && tool_delta["function"].is_object())
                {
                    const auto &function = tool_delta["function"];
                    accumulated.name += json_string_or(function, "name");
                    if (function.contains("arguments"))
                    {
                        const auto &arguments = function["arguments"];
                        if (arguments.is_string())
                            accumulated.arguments += arguments.get<std::string>();
                        else if (!arguments.is_null())
                            accumulated.arguments += safe_json_dump(arguments);
                    }
                }
            }
        }
    }

    void parse_usage(const nlohmann::json &usage)
    {
        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(
            usage, "prompt_tokens", json_token_count_or(usage, "input_tokens", 0));
        parsed.completion_tokens = json_token_count_or(
            usage, "completion_tokens", json_token_count_or(usage, "output_tokens", 0));
        parsed.total_tokens = json_token_count_or(usage, "total_tokens", 0);
        if (parsed.total_tokens == 0)
            parsed.total_tokens = saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
        turn_.usage = parsed;
    }

    void set_error(const nlohmann::json &error_value)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        if (error_value.is_string())
        {
            error.message = error_value.get<std::string>();
        }
        else if (error_value.is_object())
        {
            error.message = json_string_or(error_value, "message", "provider stream error");
            if (error_value.contains("code"))
            {
                if (error_value["code"].is_number_integer())
                {
                    error.http_status = json_int_or(error_value, "code", 0);
                    if (error.http_status == 429)
                    {
                        error.code = ErrorCode::RateLimited;
                        error.retryable = true;
                    }
                }
                else if (error_value["code"].is_string())
                {
                    error.detail = error_value["code"].get<std::string>();
                }
            }
        }
        else
        {
            error.message = "provider stream error";
        }
        turn_.error = std::move(error);
    }

    void finalize_tools()
    {
        for (auto &entry : tools_)
        {
            AccumulatedTool &tool = entry.second;
            if (tool.name.empty())
                continue;

            ToolCall call;
            call.id = tool.id.empty() ? "call_" + std::to_string(entry.first) : tool.id;
            call.name = std::move(tool.name);
            call.arguments = tool.arguments.empty() ? "{}" : std::move(tool.arguments);
            turn_.tool_calls.push_back(std::move(call));
        }
        tools_.clear();
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
};

inline std::unique_ptr<StreamDecoder> OpenAiCompatibleAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<OpenAiStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/azure_openai.hpp
// ---------------------------------------------------------------------------
#include <memory>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline void append_query_param(std::string &query,
                               const std::string &key,
                               const std::string &value)
{
    query += (query.empty() ? "?" : "&") + key + "=" + url_encode(value);
}

inline std::string azure_openai_endpoint(const std::string &base_url,
                                         const std::string &model,
                                         const std::string &api_version)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    const std::string effective_version = api_version.empty() ? std::string("2024-10-21") : api_version;

    auto ensure_api_version = [&]()
    {
        if (!has_query_param(query, "api-version"))
            append_query_param(query, "api-version", effective_version);
    };

    if (base.size() >= 17 && base.compare(base.size() - 17, 17, "/chat/completions") == 0)
    {
        if (!api_version.empty() || base.find("/openai/deployments/") != std::string::npos)
            ensure_api_version();
        return base + query;
    }

    if (base.find("/openai/deployments/") != std::string::npos)
    {
        ensure_api_version();
        return join_url(base, "chat/completions") + query;
    }

    if (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0)
    {
        if (!api_version.empty())
            ensure_api_version();
        return join_url(base, "chat/completions") + query;
    }

    ensure_api_version();
    return join_url(base, "openai/deployments/" + url_encode(model) + "/chat/completions") + query;
}

class AzureOpenAiAdapter : public ProviderAdapter
{
public:
    AzureOpenAiAdapter(std::string model,
                       std::string api_key,
                       std::string base_url,
                       std::string api_version = {})
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          api_version_(std::move(api_version))
    {
    }

    LlmProvider kind() const override { return LlmProvider::AZURE_OPENAI; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = azure_openai_endpoint(base_url_, model_, api_version_);

        nlohmann::json sanitized_messages = nlohmann::json::array();
        for (const auto &message : messages)
        {
            if (message.is_object() && message.contains("thinking_blocks"))
            {
                nlohmann::json copy = message;
                copy.erase("thinking_blocks");
                sanitized_messages.push_back(std::move(copy));
            }
            else
            {
                sanitized_messages.push_back(message);
            }
        }

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = std::move(sanitized_messages);
        body["stream"] = true;
        body["stream_options"] = {{"include_usage", true}};

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        apply_model_settings(body, options.model);
        apply_extra_body(body, options.extra_body);
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["api-key"] = api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        return std::make_unique<OpenAiStreamDecoder>(callbacks);
    }

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    std::string api_version_;
};

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/detail/crypto.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>


namespace agent_sdk
{
namespace detail
{

/// IEEE 802.3 CRC-32 (`0xEDB88320` reflected polynomial).
inline std::uint32_t crc32(const void *data, std::size_t length, std::uint32_t seed = 0)
{
    std::uint32_t crc = seed ^ 0xFFFFFFFFu;
    const auto *bytes = static_cast<const std::uint8_t *>(data);
    for (std::size_t i = 0; i < length; ++i)
    {
        crc ^= bytes[i];
        for (int bit = 0; bit < 8; ++bit)
        {
            crc = (crc & 1u) != 0u ? (crc >> 1) ^ 0xEDB88320u : (crc >> 1);
        }
    }
    return crc ^ 0xFFFFFFFFu;
}

inline std::uint32_t sha256_rotr(std::uint32_t value, int bits)
{
    return (value >> bits) | (value << (32 - bits));
}

/// RFC 6234 SHA-256 digest in pure C++17 (no OpenSSL dependency).
inline std::array<std::uint8_t, 32> sha256(const void *data, std::size_t length)
{
    static constexpr std::uint32_t kRoundConstants[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

    std::array<std::uint32_t, 8> state = {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    const auto *bytes = static_cast<const std::uint8_t *>(data);
    const std::uint64_t bit_len = static_cast<std::uint64_t>(length) * 8ULL;
    const std::size_t rem = length % 64;
    const std::size_t pad_len = (rem < 56) ? (56 - rem) : (120 - rem);
    const std::size_t total_len = length + pad_len + 8;

    std::vector<std::uint8_t> padded(total_len, 0);
    if (length > 0 && bytes != nullptr)
        std::memcpy(padded.data(), bytes, length);
    padded[length] = 0x80u;
    for (int i = 0; i < 8; ++i)
    {
        padded[total_len - 1 - static_cast<std::size_t>(i)] =
            static_cast<std::uint8_t>((bit_len >> (i * 8)) & 0xFFu);
    }

    std::array<std::uint32_t, 64> w{};
    for (std::size_t offset = 0; offset < total_len; offset += 64)
    {
        for (int i = 0; i < 16; ++i)
        {
            const std::size_t idx = offset + static_cast<std::size_t>(i) * 4;
            w[static_cast<std::size_t>(i)] =
                (static_cast<std::uint32_t>(padded[idx]) << 24) |
                (static_cast<std::uint32_t>(padded[idx + 1]) << 16) |
                (static_cast<std::uint32_t>(padded[idx + 2]) << 8) |
                static_cast<std::uint32_t>(padded[idx + 3]);
        }
        for (int i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 =
                sha256_rotr(w[static_cast<std::size_t>(i - 15)], 7) ^
                sha256_rotr(w[static_cast<std::size_t>(i - 15)], 18) ^
                (w[static_cast<std::size_t>(i - 15)] >> 3);
            const std::uint32_t s1 =
                sha256_rotr(w[static_cast<std::size_t>(i - 2)], 17) ^
                sha256_rotr(w[static_cast<std::size_t>(i - 2)], 19) ^
                (w[static_cast<std::size_t>(i - 2)] >> 10);
            w[static_cast<std::size_t>(i)] =
                w[static_cast<std::size_t>(i - 16)] + s0 +
                w[static_cast<std::size_t>(i - 7)] + s1;
        }

        std::uint32_t a = state[0];
        std::uint32_t b = state[1];
        std::uint32_t c = state[2];
        std::uint32_t d = state[3];
        std::uint32_t e = state[4];
        std::uint32_t f = state[5];
        std::uint32_t g = state[6];
        std::uint32_t h = state[7];

        for (int i = 0; i < 64; ++i)
        {
            const std::uint32_t s1 = sha256_rotr(e, 6) ^ sha256_rotr(e, 11) ^ sha256_rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ ((~e) & g);
            const std::uint32_t temp1 = h + s1 + ch + kRoundConstants[i] + w[static_cast<std::size_t>(i)];
            const std::uint32_t s0 = sha256_rotr(a, 2) ^ sha256_rotr(a, 13) ^ sha256_rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t temp2 = s0 + maj;

            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }

        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }

    std::array<std::uint8_t, 32> digest{};
    for (int i = 0; i < 8; ++i)
    {
        digest[static_cast<std::size_t>(i) * 4] =
            static_cast<std::uint8_t>((state[static_cast<std::size_t>(i)] >> 24) & 0xFFu);
        digest[static_cast<std::size_t>(i) * 4 + 1] =
            static_cast<std::uint8_t>((state[static_cast<std::size_t>(i)] >> 16) & 0xFFu);
        digest[static_cast<std::size_t>(i) * 4 + 2] =
            static_cast<std::uint8_t>((state[static_cast<std::size_t>(i)] >> 8) & 0xFFu);
        digest[static_cast<std::size_t>(i) * 4 + 3] =
            static_cast<std::uint8_t>(state[static_cast<std::size_t>(i)] & 0xFFu);
    }
    return digest;
}

inline std::array<std::uint8_t, 32> sha256(const std::string &data)
{
    return sha256(data.data(), data.size());
}

inline std::string hex_lower(const std::uint8_t *data, std::size_t length)
{
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(length * 2);
    for (std::size_t i = 0; i < length; ++i)
    {
        const std::uint8_t byte = data[i];
        out.push_back(kHex[(byte >> 4) & 0x0Fu]);
        out.push_back(kHex[byte & 0x0Fu]);
    }
    return out;
}

inline std::string sha256_hex(const std::string &data)
{
    const auto digest = sha256(data);
    return hex_lower(digest.data(), digest.size());
}

inline std::array<std::uint8_t, 32> hmac_sha256(const void *key,
                                                std::size_t key_len,
                                                const void *msg,
                                                std::size_t msg_len)
{
    std::array<std::uint8_t, 64> key_block{};
    if (key_len > 64)
    {
        const auto hashed = sha256(key, key_len);
        std::memcpy(key_block.data(), hashed.data(), hashed.size());
    }
    else if (key_len > 0 && key != nullptr)
    {
        std::memcpy(key_block.data(), key, key_len);
    }

    std::vector<std::uint8_t> inner(64 + msg_len);
    for (std::size_t i = 0; i < 64; ++i)
        inner[i] = static_cast<std::uint8_t>(key_block[i] ^ 0x36u);
    if (msg_len > 0 && msg != nullptr)
        std::memcpy(inner.data() + 64, msg, msg_len);
    const auto inner_hash = sha256(inner.data(), inner.size());

    std::array<std::uint8_t, 64 + 32> outer{};
    for (std::size_t i = 0; i < 64; ++i)
        outer[i] = static_cast<std::uint8_t>(key_block[i] ^ 0x5cu);
    std::memcpy(outer.data() + 64, inner_hash.data(), inner_hash.size());
    return sha256(outer.data(), outer.size());
}

inline std::array<std::uint8_t, 32> hmac_sha256(const std::string &key, const std::string &msg)
{
    return hmac_sha256(key.data(), key.size(), msg.data(), msg.size());
}

inline std::array<std::uint8_t, 32> hmac_sha256(const std::array<std::uint8_t, 32> &key,
                                                const std::string &msg)
{
    return hmac_sha256(key.data(), key.size(), msg.data(), msg.size());
}

/// Percent-encode a string per AWS SigV4 rules (uppercase hex; optionally keeps `/`).
inline std::string aws_uri_encode(const std::string &value, bool encode_slash = true)
{
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size());
    for (const char ch : value)
    {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (std::isalnum(byte) || ch == '-' || ch == '_' || ch == '.' || ch == '~' ||
            (!encode_slash && ch == '/'))
        {
            out.push_back(ch);
        }
        else
        {
            out.push_back('%');
            out.push_back(kHex[(byte >> 4) & 0x0Fu]);
            out.push_back(kHex[byte & 0x0Fu]);
        }
    }
    return out;
}

inline std::string aws_percent_decode(const std::string &value)
{
    auto hex_val = [](char ch) -> int
    {
        if (ch >= '0' && ch <= '9')
            return ch - '0';
        if (ch >= 'a' && ch <= 'f')
            return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F')
            return 10 + (ch - 'A');
        return -1;
    };

    std::string out;
    out.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i)
    {
        if (value[i] == '%' && i + 2 < value.size())
        {
            const int hi = hex_val(value[i + 1]);
            const int lo = hex_val(value[i + 2]);
            if (hi >= 0 && lo >= 0)
            {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(value[i]);
    }
    return out;
}

inline std::string utc_amz_date_now()
{
    const std::time_t now = std::time(nullptr);
    std::tm utc_tm{};
#ifdef _WIN32
    gmtime_s(&utc_tm, &now);
#else
    gmtime_r(&now, &utc_tm);
#endif
    char buffer[32];
    if (std::strftime(buffer, sizeof(buffer), "%Y%m%dT%H%M%SZ", &utc_tm) == 0)
        return "19700101T000000Z";
    return std::string(buffer);
}

inline std::string normalize_header_value(const std::string &value)
{
    std::string out;
    out.reserve(value.size());
    bool pending_space = false;
    for (const char ch : value)
    {
        const unsigned char byte = static_cast<unsigned char>(ch);
        if (std::isspace(byte))
        {
            if (!out.empty())
                pending_space = true;
            continue;
        }
        if (pending_space)
        {
            out.push_back(' ');
            pending_space = false;
        }
        out.push_back(ch);
    }
    return out;
}

inline std::string canonical_query_string(const std::string &raw_query)
{
    if (raw_query.empty())
        return {};

    const std::string query = raw_query.front() == '?' ? raw_query.substr(1) : raw_query;
    if (query.empty())
        return {};

    std::vector<std::pair<std::string, std::string>> params;
    std::size_t start = 0;
    while (start <= query.size())
    {
        const auto amp = query.find('&', start);
        const std::string token =
            amp == std::string::npos ? query.substr(start) : query.substr(start, amp - start);
        if (!token.empty())
        {
            const auto eq = token.find('=');
            const std::string raw_k = eq == std::string::npos ? token : token.substr(0, eq);
            const std::string raw_v = eq == std::string::npos ? std::string{} : token.substr(eq + 1);
            params.emplace_back(aws_uri_encode(aws_percent_decode(raw_k), true),
                                aws_uri_encode(aws_percent_decode(raw_v), true));
        }
        if (amp == std::string::npos)
            break;
        start = amp + 1;
    }

    std::sort(params.begin(), params.end());
    std::string canonical;
    for (std::size_t i = 0; i < params.size(); ++i)
    {
        if (i > 0)
            canonical.push_back('&');
        canonical += params[i].first;
        canonical.push_back('=');
        canonical += params[i].second;
    }
    return canonical;
}

inline std::string normalize_rfc3986_path(const std::string &path)
{
    if (path.empty())
        return "/";

    const bool trailing_slash = (path.back() == '/');
    std::vector<std::string> segments;
    std::size_t pos = 0;
    while (pos <= path.size())
    {
        const auto slash = path.find('/', pos);
        const std::string seg =
            slash == std::string::npos ? path.substr(pos) : path.substr(pos, slash - pos);
        if (!seg.empty() && seg != ".")
        {
            if (seg == "..")
            {
                if (!segments.empty())
                    segments.pop_back();
            }
            else
            {
                segments.push_back(seg);
            }
        }
        if (slash == std::string::npos)
            break;
        pos = slash + 1;
    }

    if (segments.empty())
        return "/";

    std::string out;
    for (const auto &seg : segments)
    {
        out.push_back('/');
        out += seg;
    }
    if (trailing_slash)
        out.push_back('/');
    return out;
}

/**
 * Sign an HTTP request in place using AWS Signature Version 4 (HMAC-SHA256).
 *
 * Sets `x-amz-date`, `x-amz-content-sha256`, optional `x-amz-security-token`,
 * and `Authorization`. Overwrites any previous `Authorization` header.
 */
inline void sign_aws_sigv4(const std::string &method,
                           const std::string &url,
                           std::map<std::string, std::string> &headers,
                           const std::string &body,
                           const std::string &access_key,
                           const std::string &secret_key,
                           const std::string &session_token,
                           const std::string &region,
                           const std::string &service,
                           const std::string &amz_date_override = {})
{
    ParsedUrl parsed;
    if (!parse_url(url, parsed))
        return;

    const std::string amz_date = amz_date_override.empty() ? utc_amz_date_now() : amz_date_override;
    const std::string date_stamp = amz_date.size() >= 8 ? amz_date.substr(0, 8) : amz_date;
    const std::string payload_hash = sha256_hex(body);

    const bool default_port =
        (!parsed.secure && parsed.port_number == 80) ||
        (parsed.secure && parsed.port_number == 443);
    std::string host_header =
        parsed.host.find(':') != std::string::npos ? "[" + parsed.host + "]" : parsed.host;
    if (!default_port)
        host_header += ":" + parsed.port;

    std::map<std::string, std::string> deduped_signed;
    for (auto it = headers.begin(); it != headers.end();)
    {
        const std::string lower = to_lower_ascii(it->first);
        if (lower == "authorization" || lower == "x-amz-date" ||
            lower == "x-amz-content-sha256" || lower == "x-amz-security-token")
        {
            it = headers.erase(it);
            continue;
        }
        if (lower == "host")
        {
            const std::string normalized_host = normalize_header_value(it->second);
            if (!normalized_host.empty())
                host_header = normalized_host;
            it = headers.erase(it);
            deduped_signed["host"] = host_header;
            continue;
        }
        if (lower == "content-type" || lower.rfind("x-amz-", 0) == 0)
        {
            deduped_signed[lower] = normalize_header_value(it->second);
            it = headers.erase(it);
            continue;
        }
        ++it;
    }

    for (const auto &entry : deduped_signed)
        headers[entry.first] = entry.second;

    headers["x-amz-date"] = amz_date;
    headers["x-amz-content-sha256"] = payload_hash;
    if (!session_token.empty())
        headers["x-amz-security-token"] = session_token;

    std::map<std::string, std::string> signed_map = deduped_signed;
    signed_map["host"] = host_header;
    signed_map["x-amz-date"] = amz_date;
    signed_map["x-amz-content-sha256"] = payload_hash;
    if (!session_token.empty())
        signed_map["x-amz-security-token"] = session_token;

    std::string canonical_headers;
    std::string signed_headers;
    for (const auto &entry : signed_map)
    {
        canonical_headers += entry.first + ":" + entry.second + "\n";
        if (!signed_headers.empty())
            signed_headers.push_back(';');
        signed_headers += entry.first;
    }

    std::string path_part;
    std::string query_part;
    split_url_query(parsed.path, path_part, query_part);
    path_part = normalize_rfc3986_path(path_part);

    // AWS SigV4 for non-S3 services double-encodes path segments.
    const std::string canonical_uri = aws_uri_encode(path_part, false);
    const std::string canonical_query = canonical_query_string(query_part);

    const std::string http_method = method.empty() ? "POST" : method;
    const std::string canonical_request =
        http_method + "\n" +
        canonical_uri + "\n" +
        canonical_query + "\n" +
        canonical_headers + "\n" +
        signed_headers + "\n" +
        payload_hash;

    const std::string scope = date_stamp + "/" + region + "/" + service + "/aws4_request";
    const std::string string_to_sign =
        "AWS4-HMAC-SHA256\n" +
        amz_date + "\n" +
        scope + "\n" +
        sha256_hex(canonical_request);

    const auto k_date = hmac_sha256("AWS4" + secret_key, date_stamp);
    const auto k_region = hmac_sha256(k_date, region);
    const auto k_service = hmac_sha256(k_region, service);
    const auto k_signing = hmac_sha256(k_service, "aws4_request");
    const auto sig = hmac_sha256(k_signing, string_to_sign);

    headers["Authorization"] =
        "AWS4-HMAC-SHA256 Credential=" + access_key + "/" + scope +
        ", SignedHeaders=" + signed_headers +
        ", Signature=" + hex_lower(sig.data(), sig.size());
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/detail/event_stream.hpp
// ---------------------------------------------------------------------------
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>


namespace agent_sdk
{
namespace detail
{

struct EventStreamFrame
{
    std::map<std::string, std::string> headers;
    std::string payload;
};

/**
 * Incremental decoder for AWS `application/vnd.amazon.eventstream` binary framing.
 *
 * Verifies prelude and trailing CRC-32 checksums on every frame, enforces a
 * bounded frame size, and reports framing/CRC errors via `on_error`.
 */
class AwsEventStreamParser
{
public:
    using FrameHandler = std::function<void(const EventStreamFrame &)>;
    using ErrorHandler = std::function<void(const std::string &)>;

    AwsEventStreamParser(FrameHandler on_frame, ErrorHandler on_error)
        : on_frame_(std::move(on_frame)),
          on_error_(std::move(on_error))
    {
    }

    void feed(const char *data, std::size_t size)
    {
        if (failed_ || size == 0 || data == nullptr)
            return;

        buffer_.append(data, size);
        parse_available();
    }

    void flush()
    {
        if (failed_)
            return;

        parse_available();
        if (!failed_ && !buffer_.empty())
            fail("truncated AWS EventStream frame");
    }

    bool failed() const { return failed_; }

private:
    static constexpr std::uint32_t kMaxFrameBytes = 16u * 1024u * 1024u;

    static std::uint32_t read_u32_be(const std::uint8_t *p)
    {
        return (static_cast<std::uint32_t>(p[0]) << 24) |
               (static_cast<std::uint32_t>(p[1]) << 16) |
               (static_cast<std::uint32_t>(p[2]) << 8) |
               static_cast<std::uint32_t>(p[3]);
    }

    static std::uint16_t read_u16_be(const std::uint8_t *p)
    {
        return static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(p[0]) << 8) |
            static_cast<std::uint16_t>(p[1]));
    }

    void fail(const std::string &message)
    {
        if (failed_)
            return;
        failed_ = true;
        buffer_.clear();
        if (on_error_)
            on_error_(message);
    }

    bool parse_headers(const std::uint8_t *bytes,
                       std::size_t length,
                       std::map<std::string, std::string> &out)
    {
        std::size_t pos = 0;
        while (pos < length)
        {
            const std::size_t name_len = bytes[pos++];
            if (name_len == 0 || pos + name_len + 1 > length)
                return false;

            const std::string name(reinterpret_cast<const char *>(bytes + pos), name_len);
            pos += name_len;

            const std::uint8_t value_type = bytes[pos++];
            switch (value_type)
            {
            case 0: // bool_true
                out[name] = "true";
                break;
            case 1: // bool_false
                out[name] = "false";
                break;
            case 2: // byte
                if (pos + 1 > length)
                    return false;
                pos += 1;
                break;
            case 3: // short
                if (pos + 2 > length)
                    return false;
                pos += 2;
                break;
            case 4: // int
                if (pos + 4 > length)
                    return false;
                pos += 4;
                break;
            case 5: // long
            case 8: // timestamp
                if (pos + 8 > length)
                    return false;
                pos += 8;
                break;
            case 6: // bytes
            case 7: // string
            {
                if (pos + 2 > length)
                    return false;
                const std::size_t value_len = read_u16_be(bytes + pos);
                pos += 2;
                if (pos + value_len > length)
                    return false;
                out[name] = std::string(reinterpret_cast<const char *>(bytes + pos), value_len);
                pos += value_len;
                break;
            }
            case 9: // uuid
                if (pos + 16 > length)
                    return false;
                pos += 16;
                break;
            default:
                return false;
            }
        }
        return true;
    }

    void parse_available()
    {
        std::size_t consumed = 0;
        while (!failed_ && buffer_.size() - consumed >= 12)
        {
            const auto *frame =
                reinterpret_cast<const std::uint8_t *>(buffer_.data() + consumed);
            const std::uint32_t total_length = read_u32_be(frame);
            const std::uint32_t headers_length = read_u32_be(frame + 4);
            const std::uint32_t expected_prelude_crc = read_u32_be(frame + 8);

            if (total_length < 16 || total_length > kMaxFrameBytes)
            {
                fail("invalid AWS EventStream frame length");
                return;
            }
            if (headers_length > total_length - 16)
            {
                fail("invalid AWS EventStream headers length");
                return;
            }

            const std::uint32_t actual_prelude_crc = crc32(frame, 8);
            if (actual_prelude_crc != expected_prelude_crc)
            {
                fail("AWS EventStream prelude CRC mismatch");
                return;
            }

            if (buffer_.size() - consumed < total_length)
                break;

            const std::uint32_t expected_message_crc = read_u32_be(frame + total_length - 4);
            const std::uint32_t actual_message_crc = crc32(frame, total_length - 4);
            if (actual_message_crc != expected_message_crc)
            {
                fail("AWS EventStream message CRC mismatch");
                return;
            }

            EventStreamFrame parsed;
            if (!parse_headers(frame + 12, headers_length, parsed.headers))
            {
                fail("malformed AWS EventStream headers");
                return;
            }

            const std::size_t payload_offset = 12 + headers_length;
            const std::size_t payload_length = total_length - 16 - headers_length;
            if (payload_length > 0)
            {
                parsed.payload.assign(
                    reinterpret_cast<const char *>(frame + payload_offset),
                    payload_length);
            }

            consumed += total_length;
            if (on_frame_)
                on_frame_(parsed);
        }

        if (!failed_ && consumed > 0)
            buffer_.erase(0, consumed);
    }

    FrameHandler on_frame_;
    ErrorHandler on_error_;
    std::string buffer_;
    bool failed_ = false;
};

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/bedrock.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline bool bedrock_is_claude_model(const std::string &model)
{
    return to_lower_ascii(model).find("claude") != std::string::npos;
}

inline std::string infer_aws_region_from_url(const std::string &url)
{
    if (url.empty())
        return {};
    ParsedUrl parsed;
    if (!parse_url(url, parsed))
        return {};

    const std::string host = to_lower_ascii(parsed.host);
    constexpr const char *kPrefix = "bedrock-runtime.";
    if (host.rfind(kPrefix, 0) != 0)
        return {};
    const std::size_t region_start = 16;
    const auto dot = host.find('.', region_start);
    if (dot == std::string::npos || dot == region_start)
        return {};
    const std::string rest = host.substr(dot);
    if (rest != ".amazonaws.com" && rest != ".amazonaws.com.cn")
        return {};
    return host.substr(region_start, dot - region_start);
}

inline std::string resolve_bedrock_region(const std::string &adapter_region,
                                          const std::string &base_url,
                                          const AgentOptions &options)
{
    if (!adapter_region.empty())
        return adapter_region;
    if (!options.cloud.aws_region.empty())
        return options.cloud.aws_region;
    const std::string inferred = infer_aws_region_from_url(base_url);
    return inferred.empty() ? std::string("us-east-1") : inferred;
}

inline std::string bedrock_endpoint(const std::string &base_url,
                                    const std::string &model,
                                    const std::string &aws_region)
{
    const std::string region = aws_region.empty() ? std::string("us-east-1") : aws_region;
    const std::string effective_base =
        base_url.empty()
            ? ("https://bedrock-runtime." + region + ".amazonaws.com")
            : base_url;

    std::string path_part;
    std::string query;
    split_url_query(effective_base, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 16 && base.compare(base.size() - 16, 16, "/converse-stream") == 0)
    {
        const auto model_pos = base.find("/model/");
        if (model_pos != std::string::npos)
        {
            const std::size_t seg_start = model_pos + 7;
            const std::size_t seg_end = base.size() - 16;
            if (seg_start < seg_end)
            {
                const std::string model_seg = base.substr(seg_start, seg_end - seg_start);
                if (model_seg.find('%') == std::string::npos)
                {
                    return base.substr(0, seg_start) + aws_uri_encode(model_seg, true) +
                           base.substr(seg_end) + query;
                }
            }
        }
        return base + query;
    }
    return join_url(base, "model/" + aws_uri_encode(model, true) + "/converse-stream") + query;
}

inline void append_bedrock_message(nlohmann::json &converted,
                                   const std::string &role,
                                   nlohmann::json content_blocks)
{
    if (content_blocks.empty())
        return;
    if (converted.is_array() && !converted.empty() &&
        json_string_or(converted.back(), "role") == role)
    {
        auto &existing = converted.back()["content"];
        if (existing.is_array())
        {
            for (auto &block : content_blocks)
                existing.push_back(std::move(block));
            return;
        }
    }
    converted.push_back({{"role", role}, {"content", std::move(content_blocks)}});
}

inline nlohmann::json bedrock_messages(const std::vector<nlohmann::json> &messages,
                                       nlohmann::json &system_blocks)
{
    system_blocks = nlohmann::json::array();
    nlohmann::json converted = nlohmann::json::array();

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        const std::string role = json_string_or(message, "role");
        if (role == "system")
        {
            const std::string text = message_content_text(message);
            if (!text.empty())
                system_blocks.push_back({{"text", text}});
            continue;
        }

        if (role == "user")
        {
            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back({{"text", message_content_text(message)}});
            append_bedrock_message(converted, "user", std::move(blocks));
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json blocks = nlohmann::json::array();

            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (block.is_object() &&
                        json_string_or(block, "type") == "bedrock_reasoning" &&
                        block.contains("reasoningContent") &&
                        block["reasoningContent"].is_object())
                    {
                        blocks.push_back({{"reasoningContent", block["reasoningContent"]}});
                    }
                }
            }

            const std::string text = message_content_text(message);
            if (!text.empty())
                blocks.push_back({{"text", text}});

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                {
                    if (!tool_call.is_object())
                        continue;
                    const auto &function =
                        tool_call.contains("function") && tool_call["function"].is_object()
                            ? tool_call["function"]
                            : nlohmann::json::object();

                    nlohmann::json input = nlohmann::json::object();
                    if (function.contains("arguments"))
                    {
                        const auto &args = function["arguments"];
                        if (args.is_string())
                        {
                            nlohmann::json parsed;
                            std::string ignored;
                            if (parse_json_object(args.get<std::string>(), parsed, ignored))
                                input = std::move(parsed);
                        }
                        else if (args.is_object())
                        {
                            input = args;
                        }
                    }

                    std::string id = json_string_or(tool_call, "id");
                    if (id.empty())
                        id = "tooluse_1";

                    blocks.push_back({
                        {"toolUse",
                         {{"toolUseId", std::move(id)},
                          {"name", json_string_or(function, "name")},
                          {"input", std::move(input)}}}});
                }
            }

            append_bedrock_message(converted, "assistant", std::move(blocks));
            continue;
        }

        if (role == "tool")
        {
            std::string id = json_string_or(message, "tool_call_id");
            if (id.empty())
                id = "tooluse_1";

            const std::string raw = message_content_text(message);
            nlohmann::json result_content = nlohmann::json::array();
            nlohmann::json parsed;
            std::string ignored;
            if (!raw.empty() && parse_json_object(raw, parsed, ignored))
                result_content.push_back({{"json", std::move(parsed)}});
            else
                result_content.push_back({{"text", raw}});

            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back({
                {"toolResult",
                 {{"toolUseId", std::move(id)},
                  {"content", std::move(result_content)}}}});
            append_bedrock_message(converted, "user", std::move(blocks));
            continue;
        }
    }

    return converted;
}

inline nlohmann::json bedrock_tool_config(const nlohmann::json &tool_schemas,
                                          const std::optional<std::string> &tool_choice)
{
    nlohmann::json tools = nlohmann::json::array();
    if (tool_schemas.is_array())
    {
        for (const auto &schema : tool_schemas)
        {
            if (!schema.is_object())
                continue;
            if (schema.contains("function") && schema["function"].is_object())
            {
                const auto &function = schema["function"];
                nlohmann::json spec = {
                    {"name", json_string_or(function, "name")},
                    {"inputSchema",
                     {{"json",
                       function.contains("parameters") && !function["parameters"].is_null()
                           ? function["parameters"]
                           : nlohmann::json{{"type", "object"}}}}}};
                const std::string desc = json_string_or(function, "description");
                if (!desc.empty())
                    spec["description"] = desc;
                tools.push_back({{"toolSpec", std::move(spec)}});
            }
            else
            {
                tools.push_back(schema);
            }
        }
    }

    nlohmann::json config = {{"tools", std::move(tools)}};
    if (tool_choice)
    {
        if (*tool_choice == "auto")
            config["toolChoice"] = {{"auto", nlohmann::json::object()}};
        else if (*tool_choice == "required" || *tool_choice == "any")
            config["toolChoice"] = {{"any", nlohmann::json::object()}};
        else if (*tool_choice != "none")
            config["toolChoice"] = {{"tool", {{"name", *tool_choice}}}};
    }
    return config;
}

class BedrockAdapter : public ProviderAdapter
{
public:
    BedrockAdapter(std::string model,
                   std::string api_key,
                   std::string base_url,
                   std::string aws_region = {})
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          aws_region_(std::move(aws_region))
    {
    }

    LlmProvider kind() const override { return LlmProvider::BEDROCK; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        const std::string region = resolve_bedrock_region(aws_region_, base_url_, options);
        request.url = bedrock_endpoint(base_url_, model_, region);

        nlohmann::json system_blocks;
        nlohmann::json converted = bedrock_messages(messages, system_blocks);

        nlohmann::json body = nlohmann::json::object();
        body["messages"] = std::move(converted);
        if (!system_blocks.empty())
            body["system"] = std::move(system_blocks);

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["toolConfig"] = bedrock_tool_config(tool_schemas, options.model.tool_choice);

        nlohmann::json inference_config = nlohmann::json::object();
        if (options.model.temperature)
            inference_config["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            inference_config["topP"] = *options.model.top_p;
        if (options.model.max_tokens)
            inference_config["maxTokens"] = *options.model.max_tokens;
        else if (options.model.enable_thinking && *options.model.enable_thinking)
            inference_config["maxTokens"] = 4096;
        if (!options.model.stop.empty())
            inference_config["stopSequences"] = options.model.stop;
        if (!inference_config.empty())
            body["inferenceConfig"] = std::move(inference_config);

        auto has_thinking_field = [](const std::map<std::string, nlohmann::json> &extra,
                                     const char *field) -> bool
        {
            const auto it = extra.find("additionalModelRequestFields");
            if (it == extra.end() || !it->second.is_object() ||
                !it->second.contains("thinking") || !it->second["thinking"].is_object())
            {
                return false;
            }
            return it->second["thinking"].contains(field);
        };
        const bool options_explicit_budget = has_thinking_field(options.extra_body, "budget_tokens");
        const bool run_explicit_budget = has_thinking_field(run_options.extra_body, "budget_tokens");
        const bool run_overrides_type = has_thinking_field(run_options.extra_body, "type");
        const bool explicit_budget =
            run_explicit_budget || (options_explicit_budget && !run_overrides_type);

        if (options.model.enable_thinking && *options.model.enable_thinking)
        {
            const int max_tokens = options.model.max_tokens.value_or(4096);
            body["additionalModelRequestFields"]["thinking"] = {
                {"type", "enabled"},
                {"budget_tokens", std::max(1024, max_tokens / 2)}};
        }

        apply_extra_body(body, options.extra_body);
        apply_extra_body(body, run_options.extra_body);

        if (body.contains("additionalModelRequestFields") &&
            body["additionalModelRequestFields"].is_object() &&
            body["additionalModelRequestFields"].contains("thinking") &&
            body["additionalModelRequestFields"]["thinking"].is_object())
        {
            auto &thinking = body["additionalModelRequestFields"]["thinking"];
            const std::string thinking_type = json_string_or(thinking, "type");
            if (thinking_type == "enabled")
            {
                if (options.model.enable_thinking && *options.model.enable_thinking &&
                    !explicit_budget)
                {
                    int effective_max_tokens = 4096;
                    if (body.contains("inferenceConfig") && body["inferenceConfig"].is_object())
                        effective_max_tokens = json_int_or(body["inferenceConfig"], "maxTokens", 4096);
                    if (effective_max_tokens > 1024)
                    {
                        thinking["budget_tokens"] = std::min(
                            std::max(1024, effective_max_tokens / 2),
                            effective_max_tokens - 1);
                    }
                }
            }
            else if (!explicit_budget)
            {
                thinking.erase("budget_tokens");
            }
        }

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        request.headers["Accept"] = "application/vnd.amazon.eventstream";

        const bool use_sigv4 =
            !options.cloud.aws_access_key_id.empty() &&
            !options.cloud.aws_secret_access_key.empty();
        if (!use_sigv4 && !api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    void finalize_http_request(HttpRequest &request,
                               const AgentOptions &options,
                               const RunOptions & /*run_options*/) const override
    {
        if (options.cloud.aws_access_key_id.empty() ||
            options.cloud.aws_secret_access_key.empty())
        {
            return;
        }

        const std::string region = resolve_bedrock_region(aws_region_, base_url_, options);
        sign_aws_sigv4(request.method,
                       request.url,
                       request.headers,
                       request.body,
                       options.cloud.aws_access_key_id,
                       options.cloud.aws_secret_access_key,
                       options.cloud.aws_session_token,
                       region,
                       "bedrock");
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    std::string aws_region_;
};

class BedrockStreamDecoder : public StreamDecoder
{
public:
    explicit BedrockStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_(
              [this](const EventStreamFrame &frame) { handle_frame(frame); },
              [this](const std::string &err) { set_framing_error(err); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        while (!reasoning_.empty())
            finalize_reasoning(reasoning_.begin()->first);
        while (!tools_.empty())
            finalize_tool(tools_.begin()->first);
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string id;
        std::string name;
        std::string partial_json;
    };

    struct AccumulatedReasoning
    {
        std::string text;
        std::string signature;
        std::string redacted;
    };

    static std::string header_or(const EventStreamFrame &frame, const char *name)
    {
        const auto it = frame.headers.find(name);
        return it == frame.headers.end() ? std::string{} : it->second;
    }

    void set_framing_error(const std::string &message)
    {
        if (!turn_.error.has_value())
        {
            Error error;
            error.code = ErrorCode::InvalidResponse;
            error.message = message;
            turn_.error = std::move(error);
        }
    }

    void handle_exception_frame(const std::string &exception_type,
                                const std::string &header_message,
                                const std::string &payload)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        error.detail = exception_type;
        if (!header_message.empty())
            error.message = header_message;
        else if (!exception_type.empty())
            error.message = exception_type;
        else
            error.message = "Bedrock stream error";

        if (!payload.empty())
        {
            try
            {
                const nlohmann::json parsed = nlohmann::json::parse(payload);
                if (parsed.is_object())
                {
                    const std::string msg = json_string_or(parsed, "message");
                    if (!msg.empty())
                        error.message = msg;
                }
            }
            catch (const std::exception &)
            {
            }
        }

        const std::string lower_type = to_lower_ascii(exception_type);
        if (lower_type.find("throttling") != std::string::npos)
        {
            error.code = ErrorCode::RateLimited;
            error.http_status = 429;
            error.retryable = true;
        }
        else if (lower_type.find("accessdenied") != std::string::npos ||
                 lower_type.find("unrecognizedclient") != std::string::npos ||
                 lower_type.find("invalidsignature") != std::string::npos)
        {
            error.code = ErrorCode::AuthError;
            error.http_status = 403;
            error.retryable = false;
        }
        else if (lower_type.find("internalserver") != std::string::npos ||
                 lower_type.find("serviceunavailable") != std::string::npos)
        {
            error.code = ErrorCode::ServerError;
            error.http_status = 500;
            error.retryable = true;
        }

        turn_.error = std::move(error);
    }

    void handle_frame(const EventStreamFrame &frame)
    {
        const std::string msg_type = header_or(frame, ":message-type");
        if (msg_type == "exception" || msg_type == "error")
        {
            std::string err_type = header_or(frame, ":exception-type");
            if (err_type.empty())
                err_type = header_or(frame, ":error-code");
            handle_exception_frame(err_type, header_or(frame, ":error-message"), frame.payload);
            return;
        }

        if (frame.payload.empty())
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(frame.payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Bedrock EventStream payload: {}", e.what());
            return;
        }
        if (!chunk.is_object())
            return;

        const std::string event_type = header_or(frame, ":event-type");

        if (event_type == "contentBlockStart")
        {
            const std::size_t index = json_size_or(chunk, "contentBlockIndex", 0);
            if (chunk.contains("start") && chunk["start"].is_object() &&
                chunk["start"].contains("toolUse") && chunk["start"]["toolUse"].is_object())
            {
                const auto &tu = chunk["start"]["toolUse"];
                AccumulatedTool tool;
                tool.id = json_string_or(tu, "toolUseId");
                if (tool.id.empty())
                    tool.id = "tooluse_" + std::to_string(index);
                tool.name = json_string_or(tu, "name");
                tools_[index] = std::move(tool);
            }
            return;
        }

        if (event_type == "contentBlockDelta")
        {
            const std::size_t index = json_size_or(chunk, "contentBlockIndex", 0);
            if (!chunk.contains("delta") || !chunk["delta"].is_object())
                return;
            const auto &delta = chunk["delta"];

            if (delta.contains("text") && delta["text"].is_string())
            {
                const std::string text = delta["text"].get<std::string>();
                if (!text.empty())
                {
                    turn_.text += text;
                    if (callbacks_.on_text)
                        callbacks_.on_text(text);
                }
            }

            if (delta.contains("toolUse") && delta["toolUse"].is_object() &&
                delta["toolUse"].contains("input"))
            {
                const auto &input = delta["toolUse"]["input"];
                if (input.is_string())
                    tools_[index].partial_json += input.get<std::string>();
                else if (!input.is_null())
                    tools_[index].partial_json += safe_json_dump(input);
            }

            if (delta.contains("reasoningContent") && delta["reasoningContent"].is_object())
            {
                const auto &rc = delta["reasoningContent"];
                auto &acc = reasoning_[index];
                const std::string rtext = json_string_or(rc, "text");
                if (!rtext.empty())
                {
                    acc.text += rtext;
                    turn_.thinking += rtext;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(rtext);
                }
                const std::string sig = json_string_or(rc, "signature");
                if (!sig.empty())
                    acc.signature += sig;
                const std::string redacted = json_string_or(rc, "redactedContent");
                if (!redacted.empty())
                    acc.redacted = redacted;
            }
            return;
        }

        if (event_type == "contentBlockStop")
        {
            const std::size_t index = json_size_or(chunk, "contentBlockIndex", 0);
            finalize_reasoning(index);
            finalize_tool(index);
            return;
        }

        if (event_type == "messageStop")
        {
            const std::string stop = json_string_or(chunk, "stopReason");
            turn_.finish_reason = stop.empty() ? std::string("end_turn") : stop;
            return;
        }

        if (event_type == "metadata")
        {
            if (chunk.contains("usage") && chunk["usage"].is_object())
            {
                const auto &u = chunk["usage"];
                Usage parsed;
                parsed.prompt_tokens = json_token_count_or(u, "inputTokens", 0);
                parsed.completion_tokens = json_token_count_or(u, "outputTokens", 0);
                parsed.total_tokens = json_token_count_or(u, "totalTokens", 0);
                if (parsed.total_tokens == 0)
                    parsed.total_tokens =
                        saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
                turn_.usage = parsed;
            }
            return;
        }
    }

    void finalize_reasoning(std::size_t index)
    {
        const auto it = reasoning_.find(index);
        if (it == reasoning_.end())
            return;

        AccumulatedReasoning acc = std::move(it->second);
        reasoning_.erase(it);

        if (!acc.signature.empty() && !acc.text.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "bedrock_reasoning"},
                {"reasoningContent",
                 {{"reasoningText", {{"text", acc.text}, {"signature", acc.signature}}}}}});
        }
        else if (!acc.redacted.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "bedrock_reasoning"},
                {"reasoningContent", {{"redactedContent", acc.redacted}}}});
        }
    }

    void finalize_tool(std::size_t index)
    {
        const auto it = tools_.find(index);
        if (it == tools_.end())
            return;

        AccumulatedTool tool = std::move(it->second);
        tools_.erase(it);
        if (tool.name.empty())
            return;

        ToolCall call;
        call.id = std::move(tool.id);
        call.name = std::move(tool.name);
        call.arguments = trim_copy(tool.partial_json).empty() ? "{}" : std::move(tool.partial_json);
        turn_.tool_calls.push_back(std::move(call));
    }

    StreamCallbacks callbacks_;
    AwsEventStreamParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::map<std::size_t, AccumulatedReasoning> reasoning_;
};

inline std::unique_ptr<StreamDecoder> BedrockAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<BedrockStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/cohere.hpp
// ---------------------------------------------------------------------------
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline std::string cohere_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 5 && base.compare(base.size() - 5, 5, "/chat") == 0)
        return base + query;
    if (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v2") == 0)
        return join_url(base, "chat") + query;
    return join_url(base, "v2/chat") + query;
}

inline nlohmann::json cohere_messages(const std::vector<nlohmann::json> &messages)
{
    nlohmann::json converted = nlohmann::json::array();
    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        nlohmann::json copy = message;
        if (json_string_or(copy, "role") == "assistant")
        {
            std::string cohere_thinking;
            if (copy.contains("thinking_blocks") && copy["thinking_blocks"].is_array())
            {
                for (const auto &block : copy["thinking_blocks"])
                {
                    if (!block.is_object())
                        continue;
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "cohere_tool_plan")
                    {
                        const std::string plan = json_string_or(block, "tool_plan");
                        if (!plan.empty())
                            copy["tool_plan"] = plan;
                    }
                    else if (block_type == "cohere_thinking")
                    {
                        cohere_thinking += json_string_or(block, "thinking");
                    }
                }
            }

            const bool has_tool_calls =
                copy.contains("tool_calls") && copy["tool_calls"].is_array() &&
                !copy["tool_calls"].empty();

            if (copy.contains("content") && copy["content"].is_null())
                copy.erase("content");

            if (has_tool_calls)
            {
                const std::string text = message_content_text(copy);
                if (!text.empty() && json_string_or(copy, "tool_plan").empty())
                    copy["tool_plan"] = text;
                copy.erase("content");
                if (!cohere_thinking.empty())
                {
                    copy["content"] = nlohmann::json::array(
                        {{{"type", "thinking"}, {"thinking", cohere_thinking}}});
                }
            }
            else if (!cohere_thinking.empty())
            {
                const std::string text = message_content_text(copy);
                nlohmann::json blocks = nlohmann::json::array();
                blocks.push_back({{"type", "thinking"}, {"thinking", cohere_thinking}});
                if (!text.empty())
                    blocks.push_back({{"type", "text"}, {"text", text}});
                copy["content"] = std::move(blocks);
            }
        }
        copy.erase("thinking_blocks");
        converted.push_back(std::move(copy));
    }
    return converted;
}

inline std::optional<std::string> cohere_tool_choice(const std::string &choice)
{
    if (choice == "none")
        return std::string("NONE");
    if (choice == "auto" || choice.empty())
        return std::nullopt;
    return std::string("REQUIRED");
}

class CohereAdapter : public ProviderAdapter
{
public:
    CohereAdapter(std::string model,
                  std::string api_key,
                  std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::COHERE; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = cohere_endpoint(base_url_);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = cohere_messages(messages);
        body["stream"] = true;

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        if (options.model.temperature)
            body["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            body["p"] = *options.model.top_p;
        if (options.model.max_tokens)
            body["max_tokens"] = *options.model.max_tokens;
        if (!options.model.stop.empty())
            body["stop_sequences"] = options.model.stop;
        if (options.model.tool_choice)
        {
            if (const auto mapped = cohere_tool_choice(*options.model.tool_choice))
            {
                if (*mapped != "REQUIRED" || body.contains("tools"))
                    body["tool_choice"] = *mapped;
            }
        }
        if (options.model.enable_thinking)
        {
            body["thinking"] = {
                {"type", *options.model.enable_thinking ? "enabled" : "disabled"}};
        }

        apply_extra_body(body, options.extra_body);
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
};

class CohereStreamDecoder : public StreamDecoder
{
public:
    explicit CohereStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_([this](const std::string &payload) { handle_payload(payload); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        while (!tools_.empty())
            finalize_tool(tools_.begin()->first);
        if (!thinking_content_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "cohere_thinking"},
                {"thinking", thinking_content_}});
        }
        if (!tool_plan_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "cohere_tool_plan"},
                {"tool_plan", tool_plan_}});
        }
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string id;
        std::string name;
        std::string arguments;
    };

    void handle_payload(const std::string &payload)
    {
        if (payload == "[DONE]")
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Cohere stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        const std::string type = json_string_or(chunk, "type");
        if (type == "error" || (chunk.contains("error") && !chunk["error"].is_null()))
        {
            set_error(chunk);
            return;
        }

        if (type == "content-delta")
        {
            const auto *content = find_delta_content(chunk);
            if (!content)
                return;

            const std::string text = json_string_or(*content, "text");
            if (!text.empty())
            {
                turn_.text += text;
                if (callbacks_.on_text)
                    callbacks_.on_text(text);
            }

            const std::string thinking = json_string_or(*content, "thinking");
            if (!thinking.empty())
            {
                thinking_content_ += thinking;
                turn_.thinking += thinking;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(thinking);
            }
            return;
        }

        if (type == "tool-plan-delta")
        {
            if (chunk.contains("delta") && chunk["delta"].is_object() &&
                chunk["delta"].contains("message") && chunk["delta"]["message"].is_object())
            {
                const std::string plan = json_string_or(chunk["delta"]["message"], "tool_plan");
                if (!plan.empty())
                {
                    tool_plan_ += plan;
                    turn_.thinking += plan;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(plan);
                }
            }
            return;
        }

        if (type == "tool-call-start")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            const auto *tc = find_delta_tool_calls(chunk);
            if (!tc)
                return;

            auto &tool = tools_[index];
            const std::string id = json_string_or(*tc, "id");
            if (!id.empty())
                tool.id = id;
            if (tc->contains("function") && (*tc)["function"].is_object())
            {
                const auto &fn = (*tc)["function"];
                const std::string name = json_string_or(fn, "name");
                if (!name.empty())
                    tool.name = name;
                append_arguments(tool, fn);
            }
            return;
        }

        if (type == "tool-call-delta")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            const auto *tc = find_delta_tool_calls(chunk);
            if (!tc)
                return;

            if (tc->contains("function") && (*tc)["function"].is_object())
                append_arguments(tools_[index], (*tc)["function"]);
            return;
        }

        if (type == "tool-call-end")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            finalize_tool(index);
            return;
        }

        if (type == "message-end")
        {
            if (chunk.contains("delta") && chunk["delta"].is_object())
            {
                const auto &delta = chunk["delta"];
                const std::string finish = json_string_or(delta, "finish_reason");
                turn_.finish_reason = finish.empty() ? std::string("COMPLETE") : finish;

                if (delta.contains("usage") && delta["usage"].is_object())
                    parse_usage(delta["usage"]);
            }
            else
            {
                turn_.finish_reason = "COMPLETE";
            }
            return;
        }
    }

    static const nlohmann::json *find_delta_content(const nlohmann::json &chunk)
    {
        if (!chunk.contains("delta") || !chunk["delta"].is_object())
            return nullptr;
        const auto &delta = chunk["delta"];
        if (!delta.contains("message") || !delta["message"].is_object())
            return nullptr;
        const auto &msg = delta["message"];
        if (!msg.contains("content") || !msg["content"].is_object())
            return nullptr;
        return &msg["content"];
    }

    static const nlohmann::json *find_delta_tool_calls(const nlohmann::json &chunk)
    {
        if (!chunk.contains("delta") || !chunk["delta"].is_object())
            return nullptr;
        const auto &delta = chunk["delta"];
        if (!delta.contains("message") || !delta["message"].is_object())
            return nullptr;
        const auto &msg = delta["message"];
        if (!msg.contains("tool_calls") || !msg["tool_calls"].is_object())
            return nullptr;
        return &msg["tool_calls"];
    }

    static void append_arguments(AccumulatedTool &tool, const nlohmann::json &fn)
    {
        if (!fn.contains("arguments"))
            return;
        const auto &args = fn["arguments"];
        if (args.is_string())
            tool.arguments += args.get<std::string>();
        else if (!args.is_null())
            tool.arguments += safe_json_dump(args);
    }

    void finalize_tool(std::size_t index)
    {
        const auto it = tools_.find(index);
        if (it == tools_.end())
            return;

        AccumulatedTool tool = std::move(it->second);
        tools_.erase(it);
        if (tool.name.empty())
            return;

        ToolCall call;
        call.id = tool.id.empty() ? "cohere_call_" + std::to_string(index) : std::move(tool.id);
        call.name = std::move(tool.name);
        call.arguments = tool.arguments.empty() ? "{}" : std::move(tool.arguments);
        turn_.tool_calls.push_back(std::move(call));
    }

    void parse_usage(const nlohmann::json &usage)
    {
        const nlohmann::json *source = nullptr;
        if (usage.contains("tokens") && usage["tokens"].is_object())
            source = &usage["tokens"];
        else if (usage.contains("billed_units") && usage["billed_units"].is_object())
            source = &usage["billed_units"];

        if (!source)
            return;

        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(*source, "input_tokens", 0);
        parsed.completion_tokens = json_token_count_or(*source, "output_tokens", 0);
        parsed.total_tokens = saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
        turn_.usage = parsed;
    }

    void set_error(const nlohmann::json &chunk)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        if (chunk.contains("error") && chunk["error"].is_string())
        {
            error.message = chunk["error"].get<std::string>();
        }
        else if (chunk.contains("error") && chunk["error"].is_object())
        {
            error.message = json_string_or(chunk["error"], "message", "Cohere stream error");
            error.http_status = json_int_or(chunk["error"], "code", 0);
        }
        else
        {
            error.message = json_string_or(chunk, "message", "Cohere stream error");
            error.http_status = json_int_or(chunk, "code", 0);
        }

        if (error.http_status == 429)
        {
            error.code = ErrorCode::RateLimited;
            error.retryable = true;
        }
        turn_.error = std::move(error);
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::string thinking_content_;
    std::string tool_plan_;
};

inline std::unique_ptr<StreamDecoder> CohereAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<CohereStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/gemini.hpp
// ---------------------------------------------------------------------------
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline std::string strip_models_prefix(const std::string &model)
{
    if (model.rfind("models/", 0) == 0)
        return model.substr(7);
    return model;
}

inline std::string gemini_endpoint(const std::string &base_url, const std::string &model)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);

    std::string url = base;
    if (base.find(":streamGenerateContent") == std::string::npos &&
        base.find(":generateContent") == std::string::npos)
    {
        const std::string clean_model = strip_models_prefix(model);
        url = join_url(base, "models/" + url_encode(clean_model) + ":streamGenerateContent");
    }

    if (!has_query_param(query, "alt"))
        query += (query.empty() ? "?alt=sse" : "&alt=sse");

    return url + query;
}

inline void append_gemini_content(nlohmann::json &contents,
                                  const std::string &role,
                                  nlohmann::json parts)
{
    if (parts.empty())
        return;
    if (contents.is_array() && !contents.empty() &&
        json_string_or(contents.back(), "role") == role)
    {
        auto &existing = contents.back()["parts"];
        if (existing.is_array())
        {
            for (auto &part : parts)
                existing.push_back(std::move(part));
            return;
        }
    }
    contents.push_back({{"role", role}, {"parts", std::move(parts)}});
}

inline nlohmann::json gemini_tools(const nlohmann::json &tool_schemas)
{
    nlohmann::json declarations = nlohmann::json::array();
    if (tool_schemas.is_array())
    {
        for (const auto &schema : tool_schemas)
        {
            if (!schema.is_object())
                continue;
            if (schema.contains("function") && schema["function"].is_object())
            {
                const auto &function = schema["function"];
                nlohmann::json decl = {
                    {"name", json_string_or(function, "name")},
                    {"description", json_string_or(function, "description")}};
                if (function.contains("parameters") && function["parameters"].is_object())
                {
                    nlohmann::json params = function["parameters"];
                    if (!params.contains("type"))
                        params["type"] = "object";
                    const bool is_object_schema =
                        to_lower_ascii(json_string_or(params, "type")) == "object";
                    const bool empty_properties =
                        !params.contains("properties") ||
                        (params["properties"].is_object() && params["properties"].empty());
                    if (!is_object_schema || !empty_properties)
                        decl["parameters"] = std::move(params);
                }
                declarations.push_back(std::move(decl));
            }
            else
            {
                declarations.push_back(schema);
            }
        }
    }
    return nlohmann::json::array({{{"functionDeclarations", std::move(declarations)}}});
}

inline nlohmann::json gemini_tool_config(const std::string &choice)
{
    if (choice == "auto")
        return {{"functionCallingConfig", {{"mode", "AUTO"}}}};
    if (choice == "required" || choice == "any")
        return {{"functionCallingConfig", {{"mode", "ANY"}}}};
    if (choice == "none")
        return {{"functionCallingConfig", {{"mode", "NONE"}}}};
    return {{"functionCallingConfig",
             {{"mode", "ANY"}, {"allowedFunctionNames", nlohmann::json::array({choice})}}}};
}

inline nlohmann::json gemini_build_body(const std::vector<nlohmann::json> &messages,
                                        const nlohmann::json &tool_schemas,
                                        const AgentOptions &options,
                                        const RunOptions &run_options,
                                        bool include_call_ids = true)
{
    std::vector<std::string> system_parts;
    nlohmann::json contents = nlohmann::json::array();
    std::map<std::string, std::string> tool_call_names;
    std::set<std::string> synthetic_ids;

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        const std::string role = json_string_or(message, "role");
        if (role == "system")
        {
            const std::string text = message_content_text(message);
            if (!text.empty())
                system_parts.push_back(text);
            continue;
        }

        if (role == "user")
        {
            nlohmann::json parts = nlohmann::json::array();
            parts.push_back({{"text", message_content_text(message)}});
            append_gemini_content(contents, "user", std::move(parts));
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json parts = nlohmann::json::array();
            std::map<std::string, std::string> call_signatures;
            std::string text_sig;

            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (!block.is_object() ||
                        json_string_or(block, "provider") != "gemini")
                    {
                        continue;
                    }
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "thought_part")
                    {
                        nlohmann::json thought_part = {
                            {"thought", true},
                            {"text", json_string_or(block, "text")}};
                        const std::string sig = json_string_or(block, "thoughtSignature");
                        if (!sig.empty())
                            thought_part["thoughtSignature"] = sig;
                        parts.push_back(std::move(thought_part));
                    }
                    else if (block_type == "text_signature")
                    {
                        const std::string sig = json_string_or(block, "thoughtSignature");
                        if (!sig.empty())
                            text_sig = sig;
                    }
                    else if (block_type == "tool_call_signature")
                    {
                        const std::string id = json_string_or(block, "id");
                        const std::string sig = json_string_or(block, "thoughtSignature");
                        if (!id.empty() && !sig.empty())
                            call_signatures[id] = sig;
                    }
                    else if (block_type == "synthetic_call_id")
                    {
                        const std::string id = json_string_or(block, "id");
                        if (!id.empty())
                            synthetic_ids.insert(id);
                    }
                }
            }

            const std::string text = message_content_text(message);
            if (!text.empty() || !text_sig.empty())
            {
                nlohmann::json text_part = {{"text", text}};
                if (!text_sig.empty())
                    text_part["thoughtSignature"] = text_sig;
                parts.push_back(std::move(text_part));
            }

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                {
                    if (!tool_call.is_object())
                        continue;
                    const auto &function =
                        tool_call.contains("function") && tool_call["function"].is_object()
                            ? tool_call["function"]
                            : nlohmann::json::object();

                    const std::string id = json_string_or(tool_call, "id");
                    const std::string name = json_string_or(function, "name");
                    if (!id.empty() && !name.empty())
                        tool_call_names[id] = name;

                    nlohmann::json args_obj = nlohmann::json::object();
                    if (function.contains("arguments"))
                    {
                        const auto &args = function["arguments"];
                        if (args.is_string())
                        {
                            nlohmann::json parsed;
                            std::string ignored;
                            if (parse_json_object(args.get<std::string>(), parsed, ignored))
                                args_obj = std::move(parsed);
                        }
                        else if (args.is_object())
                        {
                            args_obj = args;
                        }
                    }

                    nlohmann::json fc = {{"name", name}, {"args", std::move(args_obj)}};
                    if (include_call_ids && !id.empty() && synthetic_ids.count(id) == 0)
                        fc["id"] = id;

                    nlohmann::json part = {{"functionCall", std::move(fc)}};
                    const auto sig_it = call_signatures.find(id);
                    if (sig_it != call_signatures.end())
                        part["thoughtSignature"] = sig_it->second;

                    parts.push_back(std::move(part));
                }
            }

            append_gemini_content(contents, "model", std::move(parts));
            continue;
        }

        if (role == "tool")
        {
            const std::string call_id = json_string_or(message, "tool_call_id");
            std::string name;
            const auto name_it = tool_call_names.find(call_id);
            if (name_it != tool_call_names.end())
                name = name_it->second;
            if (name.empty())
                name = json_string_or(message, "name", "tool");

            const std::string raw = message_content_text(message);
            nlohmann::json response_obj;
            std::string ignored;
            if (!raw.empty() && parse_json_object(raw, response_obj, ignored))
            {
                // parsed JSON object used directly
            }
            else
            {
                response_obj = {{"result", raw}};
            }

            nlohmann::json fr = {{"name", name}, {"response", std::move(response_obj)}};
            if (include_call_ids && !call_id.empty() && synthetic_ids.count(call_id) == 0)
                fr["id"] = call_id;

            nlohmann::json parts = nlohmann::json::array();
            parts.push_back({{"functionResponse", std::move(fr)}});
            append_gemini_content(contents, "user", std::move(parts));
            continue;
        }
    }

    nlohmann::json body = nlohmann::json::object();
    if (!system_parts.empty())
    {
        std::string combined_system;
        for (std::size_t i = 0; i < system_parts.size(); ++i)
        {
            if (i > 0)
                combined_system += "\n\n";
            combined_system += system_parts[i];
        }
        body["systemInstruction"] = {{"parts", nlohmann::json::array({{{"text", combined_system}}})}};
    }

    body["contents"] = std::move(contents);

    if (!tool_schemas.empty() || options.include_tools_when_empty)
        body["tools"] = gemini_tools(tool_schemas);

    if (options.model.tool_choice)
        body["toolConfig"] = gemini_tool_config(*options.model.tool_choice);

    nlohmann::json generation_config = nlohmann::json::object();
    if (options.model.temperature)
        generation_config["temperature"] = *options.model.temperature;
    if (options.model.top_p)
        generation_config["topP"] = *options.model.top_p;
    if (options.model.max_tokens)
        generation_config["maxOutputTokens"] = *options.model.max_tokens;
    if (!options.model.stop.empty())
        generation_config["stopSequences"] = options.model.stop;
    if (options.model.enable_thinking)
    {
        if (*options.model.enable_thinking)
            generation_config["thinkingConfig"] = {{"includeThoughts", true}};
        else
            generation_config["thinkingConfig"] = {{"thinkingBudget", 0}};
    }
    if (!generation_config.empty())
        body["generationConfig"] = std::move(generation_config);

    apply_extra_body(body, options.extra_body);
    apply_extra_body(body, run_options.extra_body);

    return body;
}

class GeminiStreamDecoder : public StreamDecoder
{
public:
    explicit GeminiStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_([this](const std::string &payload) { handle_payload(payload); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        flush_pending_thought();
        return std::move(turn_);
    }

private:
    void flush_pending_thought()
    {
        if (!in_thought_)
            return;
        if (!pending_thought_sig_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"provider", "gemini"},
                {"type", "thought_part"},
                {"text", pending_thought_text_},
                {"thoughtSignature", pending_thought_sig_}});
        }
        in_thought_ = false;
        pending_thought_text_.clear();
        pending_thought_sig_.clear();
    }

    void handle_payload(const std::string &payload)
    {
        if (payload == "[DONE]")
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Gemini stream chunk: {}", e.what());
            return;
        }

        if (chunk.is_array() && !chunk.empty())
            chunk = chunk[0];
        if (!chunk.is_object())
            return;

        if (chunk.contains("error") && !chunk["error"].is_null())
        {
            set_error(chunk["error"]);
            return;
        }

        if (chunk.contains("usageMetadata") && chunk["usageMetadata"].is_object())
            parse_usage(chunk["usageMetadata"]);

        if (chunk.contains("candidates") && chunk["candidates"].is_array() &&
            !chunk["candidates"].empty() && chunk["candidates"][0].is_object())
        {
            const auto &candidate = chunk["candidates"][0];
            if (candidate.contains("content") && candidate["content"].is_object() &&
                candidate["content"].contains("parts") &&
                candidate["content"]["parts"].is_array())
            {
                for (const auto &part : candidate["content"]["parts"])
                {
                    if (!part.is_object())
                        continue;

                    if (json_bool_or(part, "thought", false))
                    {
                        const std::string thinking = json_string_or(part, "text");
                        const std::string sig = json_string_or(part, "thoughtSignature");
                        if (!thinking.empty())
                        {
                            turn_.thinking += thinking;
                            if (callbacks_.on_thinking)
                                callbacks_.on_thinking(thinking);
                        }
                        in_thought_ = true;
                        pending_thought_text_ += thinking;
                        if (!sig.empty())
                        {
                            pending_thought_sig_ = sig;
                            flush_pending_thought();
                        }
                        continue;
                    }

                    flush_pending_thought();

                    if (part.contains("text") && part["text"].is_string())
                    {
                        const std::string text = part["text"].get<std::string>();
                        if (!text.empty())
                        {
                            turn_.text += text;
                            if (callbacks_.on_text)
                                callbacks_.on_text(text);
                        }
                    }

                    const std::string part_sig = json_string_or(part, "thoughtSignature");
                    if (!part_sig.empty() && !part.contains("functionCall"))
                    {
                        turn_.thinking_blocks.push_back({
                            {"provider", "gemini"},
                            {"type", "text_signature"},
                            {"thoughtSignature", part_sig}});
                    }

                    if (part.contains("functionCall") && part["functionCall"].is_object())
                    {
                        const auto &fc = part["functionCall"];
                        const std::string name = json_string_or(fc, "name");
                        if (name.empty())
                            continue;

                        ToolCall call;
                        call.name = name;
                        call.id = json_string_or(fc, "id");
                        const bool synthetic_id = call.id.empty();
                        if (synthetic_id)
                        {
                            call.id = "gemini_" + call.name + "_" +
                                      std::to_string(tool_call_counter_);
                            turn_.thinking_blocks.push_back({
                                {"provider", "gemini"},
                                {"type", "synthetic_call_id"},
                                {"id", call.id}});
                        }
                        ++tool_call_counter_;

                        if (!fc.contains("args") || fc["args"].is_null())
                        {
                            call.arguments = "{}";
                        }
                        else if (fc["args"].is_string())
                        {
                            call.arguments = fc["args"].get<std::string>();
                            if (call.arguments.empty())
                                call.arguments = "{}";
                        }
                        else
                        {
                            call.arguments = safe_json_dump(fc["args"]);
                        }

                        if (!part_sig.empty())
                        {
                            turn_.thinking_blocks.push_back({
                                {"provider", "gemini"},
                                {"type", "tool_call_signature"},
                                {"id", call.id},
                                {"thoughtSignature", part_sig}});
                        }

                        turn_.tool_calls.push_back(std::move(call));
                    }
                }
            }

            const std::string finish_reason = json_string_or(candidate, "finishReason");
            if (!finish_reason.empty())
                turn_.finish_reason = finish_reason;
        }
        else if (chunk.contains("promptFeedback") && chunk["promptFeedback"].is_object())
        {
            const std::string block_reason =
                json_string_or(chunk["promptFeedback"], "blockReason");
            if (!block_reason.empty() && !turn_.error.has_value())
            {
                Error error;
                error.code = ErrorCode::InvalidResponse;
                error.message = "Gemini prompt blocked";
                error.detail = block_reason;
                turn_.error = std::move(error);
            }
        }
    }

    void parse_usage(const nlohmann::json &usage)
    {
        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(usage, "promptTokenCount", 0);
        const int candidates_tokens = json_token_count_or(usage, "candidatesTokenCount", 0);
        const int thoughts_tokens = json_token_count_or(usage, "thoughtsTokenCount", 0);
        parsed.completion_tokens = saturating_add_int(candidates_tokens, thoughts_tokens);
        parsed.total_tokens = json_token_count_or(usage, "totalTokenCount", 0);
        if (parsed.total_tokens == 0)
            parsed.total_tokens = saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
        turn_.usage = parsed;
    }

    void set_error(const nlohmann::json &error_value)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        if (error_value.is_string())
        {
            error.message = error_value.get<std::string>();
        }
        else if (error_value.is_object())
        {
            error.message = json_string_or(error_value, "message", "Gemini stream error");
            error.http_status = json_int_or(error_value, "code", 0);
            error.detail = json_string_or(error_value, "status");
            if (error.http_status == 429 || error.detail == "RESOURCE_EXHAUSTED")
            {
                error.code = ErrorCode::RateLimited;
                error.retryable = true;
            }
        }
        else
        {
            error.message = "Gemini stream error";
        }
        turn_.error = std::move(error);
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::size_t tool_call_counter_ = 0;
    bool in_thought_ = false;
    std::string pending_thought_text_;
    std::string pending_thought_sig_;
};

class GeminiAdapter : public ProviderAdapter
{
public:
    GeminiAdapter(std::string model,
                  std::string api_key,
                  std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::GEMINI; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = gemini_endpoint(base_url_, model_);
        request.body = gemini_build_body(messages, tool_schemas, options, run_options);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["x-goog-api-key"] = api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        return std::make_unique<GeminiStreamDecoder>(callbacks);
    }

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
};

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/detail/think_tag.hpp
// ---------------------------------------------------------------------------
#include <cstddef>
#include <functional>
#include <string>

namespace agent_sdk
{
namespace detail
{

/**
 * Splits a text stream into visible text and ` thinking ... </think>` blocks.
 *
 * Tags may be split across arbitrary chunk boundaries. The splitter keeps only
 * the shortest suffix that could be a tag prefix, so memory stays bounded.
 */
class ThinkTagSplitter
{
public:
    using Emit = std::function<void(const std::string &, bool thinking)>;

    void feed(const std::string &text, const Emit &emit)
    {
        buffer_ += text;
        process(emit, false);
    }

    void flush(const Emit &emit)
    {
        process(emit, true);
    }

    bool thinking() const { return thinking_; }

private:
    static constexpr const char *kOpen = "<think>";
    static constexpr const char *kClose = "</think>";

    static std::size_t longest_suffix_prefix(const std::string &text, const char *tag)
    {
        const std::size_t tag_len = std::char_traits<char>::length(tag);
        const std::size_t limit = text.size() < tag_len ? text.size() : tag_len;
        for (std::size_t len = limit; len > 0; --len)
        {
            if (text.compare(text.size() - len, len, tag, len) == 0)
                return len;
        }
        return 0;
    }

    void process(const Emit &emit, bool flush)
    {
        std::size_t pos = 0;

        while (pos < buffer_.size())
        {
            if (!thinking_)
            {
                const auto open = buffer_.find(kOpen, pos);
                if (open != std::string::npos)
                {
                    if (open > pos)
                        emit(buffer_.substr(pos, open - pos), false);
                    thinking_ = true;
                    pos = open + std::char_traits<char>::length(kOpen);
                    continue;
                }

                std::size_t emit_end = buffer_.size();
                if (!flush)
                    emit_end -= longest_suffix_prefix(buffer_, kOpen);

                if (emit_end > pos)
                    emit(buffer_.substr(pos, emit_end - pos), false);

                buffer_.erase(0, emit_end);
                return;
            }

            const auto close = buffer_.find(kClose, pos);
            if (close != std::string::npos)
            {
                if (close > pos)
                    emit(buffer_.substr(pos, close - pos), true);
                thinking_ = false;
                pos = close + std::char_traits<char>::length(kClose);
                continue;
            }

            std::size_t emit_end = buffer_.size();
            if (!flush)
                emit_end -= longest_suffix_prefix(buffer_, kClose);

            if (emit_end > pos)
                emit(buffer_.substr(pos, emit_end - pos), true);

            buffer_.erase(0, emit_end);
            return;
        }

        buffer_.clear();
    }

    std::string buffer_;
    bool thinking_ = false;
};

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/ollama.hpp
// ---------------------------------------------------------------------------
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline std::string ollama_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 9 && base.compare(base.size() - 9, 9, "/api/chat") == 0)
        return base + query;
    return join_url(base, "api/chat") + query;
}

inline nlohmann::json ollama_messages(const std::vector<nlohmann::json> &messages)
{
    nlohmann::json converted = nlohmann::json::array();
    std::map<std::string, std::string> tool_call_names;
    for (const auto &message : messages)
    {
        if (!message.is_object())
        {
            converted.push_back(message);
            continue;
        }

        nlohmann::json copy = message;
        copy.erase("thinking_blocks");
        const std::string role = json_string_or(copy, "role");
        if (role == "assistant" &&
            copy.contains("tool_calls") && copy["tool_calls"].is_array())
        {
            for (auto &tool_call : copy["tool_calls"])
            {
                if (!tool_call.is_object() ||
                    !tool_call.contains("function") ||
                    !tool_call["function"].is_object())
                {
                    continue;
                }

                auto &function = tool_call["function"];
                const std::string call_id = json_string_or(tool_call, "id");
                const std::string call_name = json_string_or(function, "name");
                if (!call_id.empty() && !call_name.empty())
                    tool_call_names[call_id] = call_name;

                if (function.contains("arguments") && function["arguments"].is_string())
                {
                    nlohmann::json parsed;
                    std::string ignored;
                    if (parse_json_object(function["arguments"].get<std::string>(),
                                          parsed, ignored))
                    {
                        function["arguments"] = std::move(parsed);
                    }
                    else
                    {
                        function["arguments"] = nlohmann::json::object();
                    }
                }
            }
        }
        else if (role == "tool" && json_string_or(copy, "tool_name").empty())
        {
            std::string tool_name;
            const std::string call_id = json_string_or(copy, "tool_call_id");
            if (!call_id.empty())
            {
                const auto it = tool_call_names.find(call_id);
                if (it != tool_call_names.end())
                    tool_name = it->second;
            }
            if (tool_name.empty())
                tool_name = json_string_or(copy, "name");
            if (!tool_name.empty())
                copy["tool_name"] = std::move(tool_name);
        }
        converted.push_back(std::move(copy));
    }
    return converted;
}

class OllamaAdapter : public ProviderAdapter
{
public:
    OllamaAdapter(std::string model,
                  std::string api_key,
                  std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::OLLAMA; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = ollama_endpoint(base_url_);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = ollama_messages(messages);
        body["stream"] = true;

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        if (options.model.temperature)
            body["options"]["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            body["options"]["top_p"] = *options.model.top_p;
        if (options.model.max_tokens)
            body["options"]["num_predict"] = *options.model.max_tokens;
        if (options.model.stop.size() > 0)
            body["options"]["stop"] = options.model.stop;
        if (options.model.enable_thinking)
            body["think"] = *options.model.enable_thinking;

        apply_extra_body(body, options.extra_body);
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
};

class OllamaStreamDecoder : public StreamDecoder
{
public:
    explicit OllamaStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks))
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        lines_.feed(data, size, [this](const std::string &line) { handle_line(line); });
    }

    ProviderTurn finish() override
    {
        lines_.flush([this](const std::string &line) { handle_line(line); });
        if (!turn_.error.has_value())
        {
            splitter_.flush([this](const std::string &text, bool thinking)
                            {
                                emit_text(text, thinking);
                            });
        }
        return std::move(turn_);
    }

private:
    void emit_text(const std::string &text, bool thinking)
    {
        if (text.empty())
            return;

        if (thinking)
        {
            turn_.thinking += text;
            if (callbacks_.on_thinking)
                callbacks_.on_thinking(text);
        }
        else
        {
            turn_.text += text;
            if (callbacks_.on_text)
                callbacks_.on_text(text);
        }
    }

    void handle_line(const std::string &line)
    {
        if (trim_copy(line).empty())
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(line);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Ollama stream line: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        if (chunk.contains("error") && !chunk["error"].is_null())
        {
            Error error;
            error.code = ErrorCode::InvalidResponse;
            if (chunk["error"].is_string())
                error.message = chunk["error"].get<std::string>();
            else
                error.message = "Ollama stream error";
            turn_.error = std::move(error);
            return;
        }

        if (chunk.contains("message") && chunk["message"].is_object())
        {
            const auto &message = chunk["message"];

            if (message.contains("content") && message["content"].is_string())
            {
                splitter_.feed(message["content"].get<std::string>(),
                               [this](const std::string &text, bool thinking)
                               {
                                   emit_text(text, thinking);
                               });
            }

            if (message.contains("thinking") && message["thinking"].is_string())
            {
                const std::string thinking = message["thinking"].get<std::string>();
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                {
                    if (!tool_call.is_object() || !tool_call.contains("function"))
                        continue;

                    const auto &function = tool_call["function"];
                    if (!function.is_object() || !function.contains("name") ||
                        !function["name"].is_string())
                    {
                        continue;
                    }

                    ToolCall call;
                    call.name = function["name"].get<std::string>();
                    if (call.name.empty())
                        continue;

                    call.id = json_string_or(tool_call, "id");
                    if (call.id.empty())
                    {
                        call.id = "ollama_" + call.name + "_" +
                                  std::to_string(turn_.tool_calls.size());
                    }

                    if (function.contains("arguments"))
                    {
                        const auto &arguments = function["arguments"];
                        if (arguments.is_string())
                            call.arguments = arguments.get<std::string>();
                        else if (!arguments.is_null())
                            call.arguments = safe_json_dump(arguments);
                    }
                    if (call.arguments.empty())
                        call.arguments = "{}";

                    turn_.tool_calls.push_back(std::move(call));
                }
            }
        }

        if (json_bool_or(chunk, "done", false))
        {
            const std::string done_reason = json_string_or(chunk, "done_reason");
            if (!done_reason.empty())
                turn_.finish_reason = done_reason;
            if (turn_.finish_reason.empty())
                turn_.finish_reason = "stop";

            Usage usage;
            usage.prompt_tokens = json_token_count_or(chunk, "prompt_eval_count", 0);
            usage.completion_tokens = json_token_count_or(chunk, "eval_count", 0);
            usage.total_tokens = saturating_add_int(usage.prompt_tokens, usage.completion_tokens);
            if (usage.total_tokens > 0)
                turn_.usage = usage;
        }
    }

    StreamCallbacks callbacks_;
    LineBuffer lines_;
    ThinkTagSplitter splitter_;
    ProviderTurn turn_;
};

inline std::unique_ptr<StreamDecoder> OllamaAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<OllamaStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/openai_responses.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline std::string openai_responses_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 10 && base.compare(base.size() - 10, 10, "/responses") == 0)
        return base + query;
    return join_url(base, "responses") + query;
}

inline nlohmann::json responses_tools(const nlohmann::json &tool_schemas)
{
    nlohmann::json tools = nlohmann::json::array();
    if (!tool_schemas.is_array())
        return tools;

    for (const auto &schema : tool_schemas)
    {
        if (!schema.is_object())
            continue;
        if (schema.contains("function") && schema["function"].is_object())
        {
            const auto &function = schema["function"];
            nlohmann::json tool = {
                {"type", "function"},
                {"name", json_string_or(function, "name")},
                {"description", json_string_or(function, "description")},
                {"parameters",
                 function.contains("parameters") && !function["parameters"].is_null()
                     ? function["parameters"]
                     : nlohmann::json{{"type", "object"}, {"properties", nlohmann::json::object()}}}};
            tools.push_back(std::move(tool));
        }
        else
        {
            tools.push_back(schema);
        }
    }
    return tools;
}

inline nlohmann::json responses_tool_choice(const std::string &choice)
{
    if (choice == "auto" || choice == "none")
        return nlohmann::json(choice);
    if (choice == "required" || choice == "any")
        return nlohmann::json("required");
    return {{"type", "function"}, {"name", choice}};
}

inline nlohmann::json responses_input(const std::vector<nlohmann::json> &messages,
                                       std::string &instructions)
{
    nlohmann::json input = nlohmann::json::array();
    std::vector<std::string> system_parts;

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        const std::string role = json_string_or(message, "role");
        if (role == "system")
        {
            const std::string text = message_content_text(message);
            if (!text.empty())
                system_parts.push_back(text);
            continue;
        }

        if (role == "user")
        {
            input.push_back({{"role", "user"}, {"content", message_content_text(message)}});
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json reasoning_items = nlohmann::json::array();
            std::string message_item_id;
            std::map<std::string, std::string> call_item_ids;

            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (!block.is_object())
                        continue;
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "reasoning")
                    {
                        reasoning_items.push_back(block);
                    }
                    else if (json_string_or(block, "provider") == "openai_responses")
                    {
                        if (block_type == "message_item_id")
                        {
                            const std::string id = json_string_or(block, "id");
                            if (!id.empty())
                                message_item_id = id;
                        }
                        else if (block_type == "call_item_id")
                        {
                            const std::string cid = json_string_or(block, "call_id");
                            const std::string iid = json_string_or(block, "id");
                            if (!cid.empty() && !iid.empty())
                                call_item_ids[cid] = iid;
                        }
                    }
                }
            }

            nlohmann::json following_items = nlohmann::json::array();
            const std::string text = message_content_text(message);
            if (!text.empty())
            {
                if (!message_item_id.empty())
                {
                    following_items.push_back({
                        {"type", "message"},
                        {"id", message_item_id},
                        {"role", "assistant"},
                        {"status", "completed"},
                        {"content",
                         nlohmann::json::array({{{"type", "output_text"}, {"text", text}}})}});
                }
                else
                {
                    following_items.push_back({{"role", "assistant"}, {"content", text}});
                }
            }

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                {
                    if (!tool_call.is_object())
                        continue;
                    const auto &function =
                        tool_call.contains("function") && tool_call["function"].is_object()
                            ? tool_call["function"]
                            : nlohmann::json::object();

                    std::string args_str = "{}";
                    if (function.contains("arguments"))
                    {
                        const auto &args = function["arguments"];
                        if (args.is_string())
                            args_str = args.get<std::string>();
                        else if (!args.is_null())
                            args_str = safe_json_dump(args);
                    }
                    if (args_str.empty())
                        args_str = "{}";

                    std::string call_id = json_string_or(tool_call, "id");
                    if (call_id.empty())
                        call_id = "fc_call";

                    nlohmann::json fc = {
                        {"type", "function_call"},
                        {"call_id", call_id},
                        {"name", json_string_or(function, "name")},
                        {"arguments", std::move(args_str)}};
                    const auto iid_it = call_item_ids.find(call_id);
                    if (iid_it != call_item_ids.end())
                        fc["id"] = iid_it->second;

                    following_items.push_back(std::move(fc));
                }
            }

            if (!following_items.empty())
            {
                for (auto &reasoning_item : reasoning_items)
                    input.push_back(std::move(reasoning_item));
                for (auto &item : following_items)
                    input.push_back(std::move(item));
            }
            continue;
        }

        if (role == "tool")
        {
            std::string call_id = json_string_or(message, "tool_call_id");
            if (call_id.empty())
                call_id = "fc_call";
            input.push_back({
                {"type", "function_call_output"},
                {"call_id", std::move(call_id)},
                {"output", message_content_text(message)}});
            continue;
        }
    }

    for (std::size_t i = 0; i < system_parts.size(); ++i)
    {
        if (i > 0)
            instructions += "\n\n";
        instructions += system_parts[i];
    }

    return input;
}

class OpenAiResponsesAdapter : public ProviderAdapter
{
public:
    OpenAiResponsesAdapter(std::string model,
                           std::string api_key,
                           std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::OPENAI_RESPONSES; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = openai_responses_endpoint(base_url_);

        std::string instructions;
        nlohmann::json input = responses_input(messages, instructions);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["stream"] = true;
        body["input"] = std::move(input);

        if (!instructions.empty())
            body["instructions"] = instructions;

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = responses_tools(tool_schemas);

        if (options.model.temperature)
            body["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            body["top_p"] = *options.model.top_p;
        if (options.model.max_tokens)
            body["max_output_tokens"] = *options.model.max_tokens;
        if (options.model.tool_choice)
            body["tool_choice"] = responses_tool_choice(*options.model.tool_choice);
        if (options.model.enable_thinking && *options.model.enable_thinking)
        {
            body["reasoning"] = {{"summary", "auto"}};
            body["include"] = nlohmann::json::array({"reasoning.encrypted_content"});
        }

        apply_extra_body(body, options.extra_body);
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
};

class OpenAiResponsesStreamDecoder : public StreamDecoder
{
public:
    explicit OpenAiResponsesStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_([this](const std::string &payload) { handle_payload(payload); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        finalize_tools();
        if (!message_item_id_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"provider", "openai_responses"},
                {"type", "message_item_id"},
                {"id", message_item_id_}});
        }
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string item_id;
        std::string call_id;
        std::string name;
        std::string arguments;
    };

    std::size_t resolve_index(const nlohmann::json &chunk) const
    {
        if (chunk.contains("output_index") && chunk["output_index"].is_number_integer())
            return json_size_or(chunk, "output_index", 0);
        const std::string item_id = json_string_or(chunk, "item_id");
        if (!item_id.empty())
        {
            const auto it = item_id_to_index_.find(item_id);
            if (it != item_id_to_index_.end())
                return it->second;
        }
        return 0;
    }

    std::size_t resolve_added_index(const nlohmann::json &chunk, const std::string &item_id)
    {
        if (chunk.contains("output_index") && chunk["output_index"].is_number_integer())
        {
            const std::size_t idx = json_size_or(chunk, "output_index", 0);
            next_fallback_index_ = std::max(next_fallback_index_, idx + 1);
            return idx;
        }
        if (!item_id.empty())
        {
            const auto it = item_id_to_index_.find(item_id);
            if (it != item_id_to_index_.end())
                return it->second;
        }
        return next_fallback_index_++;
    }

    void handle_payload(const std::string &payload)
    {
        if (payload == "[DONE]")
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Responses stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        const std::string type = json_string_or(chunk, "type");

        if (type == "error")
        {
            set_error(chunk.contains("error") ? chunk["error"] : chunk);
            return;
        }

        if (type == "response.failed")
        {
            if (chunk.contains("response") && chunk["response"].is_object() &&
                chunk["response"].contains("error") && !chunk["response"]["error"].is_null())
            {
                set_error(chunk["response"]["error"]);
            }
            else
            {
                set_error(nlohmann::json{{"message", "response failed"}});
            }
            return;
        }

        if (type == "response.output_text.delta")
        {
            const std::string delta = json_string_or(chunk, "delta");
            if (!delta.empty())
            {
                streamed_text_ = true;
                turn_.text += delta;
                if (callbacks_.on_text)
                    callbacks_.on_text(delta);
            }
            return;
        }

        if (type == "response.reasoning_summary_text.delta" ||
            type == "response.reasoning_text.delta")
        {
            const std::string delta = json_string_or(chunk, "delta");
            if (!delta.empty())
            {
                streamed_thinking_ = true;
                turn_.thinking += delta;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(delta);
            }
            return;
        }

        if (type == "response.output_item.added")
        {
            if (!chunk.contains("item") || !chunk["item"].is_object())
                return;
            const auto &item = chunk["item"];
            const std::string item_id = json_string_or(item, "id");
            const std::size_t index = resolve_added_index(chunk, item_id);
            if (!item_id.empty())
                item_id_to_index_[item_id] = index;

            const std::string item_type = json_string_or(item, "type");
            if (item_type == "function_call")
            {
                auto &tool = tools_[index];
                if (!item_id.empty())
                    tool.item_id = item_id;
                const std::string call_id = json_string_or(item, "call_id");
                if (!call_id.empty())
                    tool.call_id = call_id;
                else if (tool.call_id.empty() && !item_id.empty())
                    tool.call_id = item_id;

                const std::string name = json_string_or(item, "name");
                if (!name.empty())
                    tool.name = name;

                if (item.contains("arguments"))
                {
                    const auto &args = item["arguments"];
                    if (args.is_string() && !args.get<std::string>().empty())
                        tool.arguments = args.get<std::string>();
                    else if (!args.is_null() && !args.is_string())
                        tool.arguments = safe_json_dump(args);
                }
            }
            else if (item_type == "message" && !item_id.empty())
            {
                message_item_id_ = item_id;
            }
            return;
        }

        if (type == "response.function_call_arguments.delta")
        {
            const std::size_t index = resolve_index(chunk);
            if (chunk.contains("delta") && chunk["delta"].is_string())
                tools_[index].arguments += chunk["delta"].get<std::string>();
            return;
        }

        if (type == "response.function_call_arguments.done")
        {
            const std::size_t index = resolve_index(chunk);
            if (chunk.contains("arguments") && chunk["arguments"].is_string())
            {
                const std::string done_args = chunk["arguments"].get<std::string>();
                if (!done_args.empty())
                    tools_[index].arguments = done_args;
            }
            const std::string name = json_string_or(chunk, "name");
            if (!name.empty() && tools_[index].name.empty())
                tools_[index].name = name;
            return;
        }

        if (type == "response.output_item.done")
        {
            if (!chunk.contains("item") || !chunk["item"].is_object())
                return;
            const auto &item = chunk["item"];
            const std::string item_type = json_string_or(item, "type");
            const std::string item_id = json_string_or(item, "id");
            const std::size_t index =
                chunk.contains("output_index") && chunk["output_index"].is_number_integer()
                    ? resolve_added_index(chunk, item_id)
                    : (!item_id.empty() && item_id_to_index_.count(item_id) > 0
                           ? item_id_to_index_.at(item_id)
                           : resolve_added_index(chunk, item_id));

            if (item_type == "function_call")
            {
                auto &tool = tools_[index];
                if (!item_id.empty())
                {
                    tool.item_id = item_id;
                    item_id_to_index_[item_id] = index;
                }
                const std::string call_id = json_string_or(item, "call_id");
                if (!call_id.empty())
                    tool.call_id = call_id;
                else if (tool.call_id.empty())
                    tool.call_id = item_id;

                const std::string name = json_string_or(item, "name");
                if (!name.empty())
                    tool.name = name;

                if (item.contains("arguments"))
                {
                    const auto &args = item["arguments"];
                    if (args.is_string())
                    {
                        const std::string str = args.get<std::string>();
                        if (!str.empty())
                            tool.arguments = str;
                    }
                    else if (!args.is_null())
                    {
                        tool.arguments = safe_json_dump(args);
                    }
                }
            }
            else if (item_type == "reasoning")
            {
                turn_.thinking_blocks.push_back(item);
                if (!streamed_thinking_ && item.contains("summary") && item["summary"].is_array())
                {
                    for (const auto &entry : item["summary"])
                    {
                        if (!entry.is_object())
                            continue;
                        const std::string text = json_string_or(entry, "text");
                        if (!text.empty())
                        {
                            turn_.thinking += text;
                            if (callbacks_.on_thinking)
                                callbacks_.on_thinking(text);
                        }
                    }
                }
            }
            else if (item_type == "message")
            {
                if (!item_id.empty())
                    message_item_id_ = item_id;
                if (!streamed_text_ &&
                    item.contains("content") && item["content"].is_array())
                {
                    for (const auto &part : item["content"])
                    {
                        if (!part.is_object())
                            continue;
                        if (json_string_or(part, "type") == "output_text")
                        {
                            const std::string text = json_string_or(part, "text");
                            if (!text.empty())
                            {
                                turn_.text += text;
                                if (callbacks_.on_text)
                                    callbacks_.on_text(text);
                            }
                        }
                    }
                }
            }
            return;
        }

        if (type == "response.completed" || type == "response.incomplete")
        {
            if (chunk.contains("response") && chunk["response"].is_object())
            {
                const auto &response = chunk["response"];
                if (response.contains("usage") && response["usage"].is_object())
                    parse_usage(response["usage"]);

                if (type == "response.completed")
                {
                    const std::string status = json_string_or(response, "status");
                    turn_.finish_reason = status.empty() ? std::string("completed") : status;
                }
                else
                {
                    std::string reason;
                    if (response.contains("incomplete_details") &&
                        response["incomplete_details"].is_object())
                    {
                        reason = json_string_or(response["incomplete_details"], "reason");
                    }
                    turn_.finish_reason = reason.empty() ? std::string("incomplete") : reason;
                }
            }
            else
            {
                turn_.finish_reason =
                    (type == "response.completed") ? "completed" : "incomplete";
            }
            return;
        }
    }

    void parse_usage(const nlohmann::json &usage)
    {
        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(
            usage, "input_tokens", json_token_count_or(usage, "prompt_tokens", 0));
        parsed.completion_tokens = json_token_count_or(
            usage, "output_tokens", json_token_count_or(usage, "completion_tokens", 0));
        parsed.total_tokens = json_token_count_or(usage, "total_tokens", 0);
        if (parsed.total_tokens == 0)
            parsed.total_tokens = saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
        turn_.usage = parsed;
    }

    void set_error(const nlohmann::json &error_value)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        if (error_value.is_string())
        {
            error.message = error_value.get<std::string>();
        }
        else if (error_value.is_object())
        {
            error.message = json_string_or(error_value, "message", "Responses stream error");
            if (error_value.contains("code"))
            {
                if (error_value["code"].is_number_integer())
                {
                    error.http_status = json_int_or(error_value, "code", 0);
                    if (error.http_status == 429)
                    {
                        error.code = ErrorCode::RateLimited;
                        error.retryable = true;
                    }
                }
                else if (error_value["code"].is_string())
                {
                    error.detail = error_value["code"].get<std::string>();
                    if (error.detail == "rate_limit_exceeded")
                    {
                        error.code = ErrorCode::RateLimited;
                        error.retryable = true;
                    }
                }
            }
        }
        else
        {
            error.message = "Responses stream error";
        }
        turn_.error = std::move(error);
    }

    void finalize_tools()
    {
        for (auto &entry : tools_)
        {
            AccumulatedTool &tool = entry.second;
            if (tool.name.empty())
                continue;

            ToolCall call;
            call.id = tool.call_id.empty() ? "call_" + std::to_string(entry.first) : tool.call_id;
            call.name = std::move(tool.name);
            call.arguments = tool.arguments.empty() ? "{}" : std::move(tool.arguments);
            if (!tool.item_id.empty())
            {
                turn_.thinking_blocks.push_back({
                    {"provider", "openai_responses"},
                    {"type", "call_item_id"},
                    {"call_id", call.id},
                    {"id", tool.item_id}});
            }
            turn_.tool_calls.push_back(std::move(call));
        }
        tools_.clear();
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::map<std::string, std::size_t> item_id_to_index_;
    std::string message_item_id_;
    std::size_t next_fallback_index_ = 0;
    bool streamed_text_ = false;
    bool streamed_thinking_ = false;
};

inline std::unique_ptr<StreamDecoder> OpenAiResponsesAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<OpenAiResponsesStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/registry.hpp
// ---------------------------------------------------------------------------
#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <string>


namespace agent_sdk
{
namespace detail
{

enum class WireDialect
{
    Ollama,
    OpenAiCompatible,
    OpenAiResponses,
    Anthropic,
    Gemini,
    AzureOpenAi,
    Bedrock,
    VertexAi,
    Cohere,
    Custom
};

struct ProviderSpec
{
    LlmProvider provider;
    const char *canonical_name;
    WireDialect dialect;
    const char *default_base_url;
    const char *env_api_key;
    const char *fallback_env_api_key;
    bool include_stream_usage;
    bool normalize_mistral_tool_ids;
};

inline const ProviderSpec &provider_spec(LlmProvider provider)
{
    static constexpr ProviderSpec kSpecs[] = {
        {LlmProvider::OLLAMA, "ollama", WireDialect::Ollama,
         "http://localhost:11434", "", "", false, false},
        {LlmProvider::OPENROUTER, "openrouter", WireDialect::OpenAiCompatible,
         "https://openrouter.ai/api/v1", "OPENROUTER_API_KEY", "", true, false},
        {LlmProvider::OPENAI_COMPATIBLE, "openai_compatible", WireDialect::OpenAiCompatible,
         "", "OPENAI_API_KEY", "", false, false},
        {LlmProvider::ANTHROPIC, "anthropic", WireDialect::Anthropic,
         "https://api.anthropic.com", "ANTHROPIC_API_KEY", "", false, false},
        {LlmProvider::OPENAI, "openai", WireDialect::OpenAiCompatible,
         "https://api.openai.com/v1", "OPENAI_API_KEY", "", true, false},
        {LlmProvider::OPENAI_RESPONSES, "openai_responses", WireDialect::OpenAiResponses,
         "https://api.openai.com/v1", "OPENAI_API_KEY", "", false, false},
        {LlmProvider::GEMINI, "gemini", WireDialect::Gemini,
         "https://generativelanguage.googleapis.com/v1beta", "GEMINI_API_KEY", "GOOGLE_API_KEY", false, false},
        {LlmProvider::AZURE_OPENAI, "azure_openai", WireDialect::AzureOpenAi,
         "", "AZURE_OPENAI_API_KEY", "", true, false},
        {LlmProvider::BEDROCK, "bedrock", WireDialect::Bedrock,
         "", "AWS_BEARER_TOKEN_BEDROCK", "", false, false},
        {LlmProvider::VERTEX_AI, "vertex_ai", WireDialect::VertexAi,
         "", "GOOGLE_CLOUD_ACCESS_TOKEN", "VERTEX_AI_ACCESS_TOKEN", false, false},
        {LlmProvider::COHERE, "cohere", WireDialect::Cohere,
         "https://api.cohere.com/v2", "COHERE_API_KEY", "", false, false},
        {LlmProvider::DEEPSEEK, "deepseek", WireDialect::OpenAiCompatible,
         "https://api.deepseek.com/v1", "DEEPSEEK_API_KEY", "", true, false},
        {LlmProvider::GROQ, "groq", WireDialect::OpenAiCompatible,
         "https://api.groq.com/openai/v1", "GROQ_API_KEY", "", true, false},
        {LlmProvider::XAI, "xai", WireDialect::OpenAiCompatible,
         "https://api.x.ai/v1", "XAI_API_KEY", "GROK_API_KEY", true, false},
        {LlmProvider::MISTRAL, "mistral", WireDialect::OpenAiCompatible,
         "https://api.mistral.ai/v1", "MISTRAL_API_KEY", "", false, true},
        {LlmProvider::TOGETHER, "together", WireDialect::OpenAiCompatible,
         "https://api.together.ai/v1", "TOGETHER_API_KEY", "TOGETHERAI_API_KEY", true, false},
        {LlmProvider::FIREWORKS, "fireworks", WireDialect::OpenAiCompatible,
         "https://api.fireworks.ai/inference/v1", "FIREWORKS_API_KEY", "", true, false},
        {LlmProvider::CEREBRAS, "cerebras", WireDialect::OpenAiCompatible,
         "https://api.cerebras.ai/v1", "CEREBRAS_API_KEY", "", true, false},
        {LlmProvider::PERPLEXITY, "perplexity", WireDialect::OpenAiCompatible,
         "https://api.perplexity.ai", "PERPLEXITY_API_KEY", "", true, false},
        {LlmProvider::NVIDIA, "nvidia", WireDialect::OpenAiCompatible,
         "https://integrate.api.nvidia.com/v1", "NVIDIA_API_KEY", "", true, false},
        {LlmProvider::SAMBANOVA, "sambanova", WireDialect::OpenAiCompatible,
         "https://api.sambanova.ai/v1", "SAMBANOVA_API_KEY", "", true, false},
        {LlmProvider::GITHUB_MODELS, "github_models", WireDialect::OpenAiCompatible,
         "https://models.github.ai/inference", "GITHUB_TOKEN", "", true, false},
        {LlmProvider::MOONSHOT, "moonshot", WireDialect::OpenAiCompatible,
         "https://api.moonshot.ai/v1", "MOONSHOT_API_KEY", "", true, false},
        {LlmProvider::DASHSCOPE, "dashscope", WireDialect::OpenAiCompatible,
         "https://dashscope-intl.aliyuncs.com/compatible-mode/v1", "DASHSCOPE_API_KEY", "", true, false},
        {LlmProvider::LM_STUDIO, "lm_studio", WireDialect::OpenAiCompatible,
         "http://localhost:1234/v1", "LM_STUDIO_API_KEY", "", false, false},
        {LlmProvider::LLAMA_CPP, "llama_cpp", WireDialect::OpenAiCompatible,
         "http://localhost:8080/v1", "LLAMA_API_KEY", "", false, false},
        {LlmProvider::VLLM, "vllm", WireDialect::OpenAiCompatible,
         "http://localhost:8000/v1", "VLLM_API_KEY", "", false, false},
        {LlmProvider::UNSLOTH, "unsloth", WireDialect::OpenAiCompatible,
         "http://localhost:8888/v1", "UNSLOTH_STUDIO_AUTH_TOKEN", "UNSLOTH_API_KEY", true, false},
        {LlmProvider::CUSTOM, "custom", WireDialect::Custom,
         "", "", "", false, false},
    };

    for (const auto &spec : kSpecs)
    {
        if (spec.provider == provider)
            return spec;
    }

    throw std::invalid_argument("unsupported LLM provider");
}

inline std::string read_env_or(const char *primary, const char *fallback = nullptr)
{
    if (primary != nullptr && primary[0] != '\0')
    {
        if (const char *value = std::getenv(primary))
        {
            if (value[0] != '\0')
                return std::string(value);
        }
    }
    if (fallback != nullptr && fallback[0] != '\0')
    {
        if (const char *value = std::getenv(fallback))
        {
            if (value[0] != '\0')
                return std::string(value);
        }
    }
    return {};
}

inline std::string default_base_url(LlmProvider provider)
{
    return provider_spec(provider).default_base_url;
}

inline std::string env_api_key(LlmProvider provider)
{
    const ProviderSpec &spec = provider_spec(provider);
    return read_env_or(spec.env_api_key, spec.fallback_env_api_key);
}

inline LlmProvider parse_provider(const std::string &value)
{
    std::string normalized;
    normalized.reserve(value.size());
    for (const char c : value)
    {
        if (c == '-' || c == '.' || c == ' ')
            normalized.push_back('_');
        else
            normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }

    struct ProviderAlias
    {
        const char *name;
        LlmProvider provider;
    };

    static constexpr ProviderAlias kAliases[] = {
        {"ollama", LlmProvider::OLLAMA},
        {"openrouter", LlmProvider::OPENROUTER},
        {"openai_compatible", LlmProvider::OPENAI_COMPATIBLE},
        {"anthropic", LlmProvider::ANTHROPIC},
        {"claude", LlmProvider::ANTHROPIC},
        {"openai", LlmProvider::OPENAI},
        {"openai_responses", LlmProvider::OPENAI_RESPONSES},
        {"responses", LlmProvider::OPENAI_RESPONSES},
        {"gemini", LlmProvider::GEMINI},
        {"google", LlmProvider::GEMINI},
        {"google_gemini", LlmProvider::GEMINI},
        {"azure_openai", LlmProvider::AZURE_OPENAI},
        {"azure", LlmProvider::AZURE_OPENAI},
        {"bedrock", LlmProvider::BEDROCK},
        {"aws_bedrock", LlmProvider::BEDROCK},
        {"vertex_ai", LlmProvider::VERTEX_AI},
        {"vertex", LlmProvider::VERTEX_AI},
        {"google_vertex", LlmProvider::VERTEX_AI},
        {"cohere", LlmProvider::COHERE},
        {"deepseek", LlmProvider::DEEPSEEK},
        {"groq", LlmProvider::GROQ},
        {"xai", LlmProvider::XAI},
        {"grok", LlmProvider::XAI},
        {"mistral", LlmProvider::MISTRAL},
        {"mistral_ai", LlmProvider::MISTRAL},
        {"together", LlmProvider::TOGETHER},
        {"together_ai", LlmProvider::TOGETHER},
        {"fireworks", LlmProvider::FIREWORKS},
        {"fireworks_ai", LlmProvider::FIREWORKS},
        {"cerebras", LlmProvider::CEREBRAS},
        {"perplexity", LlmProvider::PERPLEXITY},
        {"nvidia", LlmProvider::NVIDIA},
        {"nvidia_nim", LlmProvider::NVIDIA},
        {"nim", LlmProvider::NVIDIA},
        {"sambanova", LlmProvider::SAMBANOVA},
        {"github_models", LlmProvider::GITHUB_MODELS},
        {"github", LlmProvider::GITHUB_MODELS},
        {"moonshot", LlmProvider::MOONSHOT},
        {"kimi", LlmProvider::MOONSHOT},
        {"dashscope", LlmProvider::DASHSCOPE},
        {"qwen", LlmProvider::DASHSCOPE},
        {"lm_studio", LlmProvider::LM_STUDIO},
        {"lmstudio", LlmProvider::LM_STUDIO},
        {"llama_cpp", LlmProvider::LLAMA_CPP},
        {"llamacpp", LlmProvider::LLAMA_CPP},
        {"vllm", LlmProvider::VLLM},
        {"unsloth", LlmProvider::UNSLOTH},
        {"unsloth_studio", LlmProvider::UNSLOTH},
    };

    for (const auto &entry : kAliases)
    {
        if (normalized == entry.name)
            return entry.provider;
    }

    throw std::invalid_argument("unknown provider '" + value + "'");
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/vertex_ai.hpp
// ---------------------------------------------------------------------------
#include <memory>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{
namespace detail
{

inline bool vertex_is_claude_model(const std::string &model, const std::string &base_url)
{
    std::string lower_model = to_lower_ascii(model);
    constexpr const char *kPublishersPrefix = "publishers/anthropic/models/";
    if (lower_model.rfind(kPublishersPrefix, 0) == 0)
        lower_model = lower_model.substr(28);
    else if (lower_model.rfind("models/", 0) == 0)
        lower_model = lower_model.substr(7);

    return lower_model.rfind("claude", 0) == 0 ||
           base_url.find("/publishers/anthropic/") != std::string::npos ||
           base_url.find(":streamRawPredict") != std::string::npos;
}

inline std::string vertex_ai_endpoint(const std::string &base_url,
                                      const std::string &model,
                                      const std::string &gcp_project,
                                      const std::string &gcp_location)
{
    const std::string location = gcp_location.empty() ? std::string("us-central1") : gcp_location;
    const bool is_claude = vertex_is_claude_model(model, base_url);
    const std::string clean_model = strip_models_prefix(model);
    const std::string suffix =
        is_claude
            ? ("publishers/anthropic/models/" + url_encode_path_segment(clean_model) +
               ":streamRawPredict")
            : ("publishers/google/models/" + url_encode_path_segment(clean_model) +
               ":streamGenerateContent");

    auto ensure_alt_sse = [&](std::string &query)
    {
        if (!is_claude && !has_query_param(query, "alt"))
            query += (query.empty() ? "?alt=sse" : "&alt=sse");
    };

    if (base_url.empty())
    {
        const std::string host =
            (location == "global")
                ? std::string("https://aiplatform.googleapis.com")
                : ("https://" + location + "-aiplatform.googleapis.com");
        const std::string path =
            "/v1/projects/" + url_encode(gcp_project) +
            "/locations/" + url_encode(location) + "/" + suffix;
        std::string query;
        ensure_alt_sse(query);
        return host + path + query;
    }

    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);

    if (base.find(":streamGenerateContent") != std::string::npos ||
        base.find(":generateContent") != std::string::npos ||
        base.find(":streamRawPredict") != std::string::npos)
    {
        ensure_alt_sse(query);
        return base + query;
    }

    std::string full_url;
    if (!gcp_project.empty() && base.find("/projects/") == std::string::npos)
    {
        const bool has_version =
            (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0) ||
            (base.size() >= 8 && base.compare(base.size() - 8, 8, "/v1beta1") == 0);
        const std::string prefix = has_version ? std::string{} : std::string("v1/");
        full_url = join_url(
            base,
            prefix + "projects/" + url_encode(gcp_project) +
                "/locations/" + url_encode(location) + "/" + suffix);
    }
    else
    {
        full_url = join_url(base, suffix);
    }

    ensure_alt_sse(query);
    return full_url + query;
}

class VertexAiAdapter : public ProviderAdapter
{
public:
    VertexAiAdapter(std::string model,
                    std::string api_key,
                    std::string base_url,
                    std::string gcp_project = {},
                    std::string gcp_location = {})
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          gcp_project_(std::move(gcp_project)),
          gcp_location_(std::move(gcp_location))
    {
    }

    LlmProvider kind() const override { return LlmProvider::VERTEX_AI; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = vertex_ai_endpoint(base_url_, model_, gcp_project_, gcp_location_);

        if (vertex_is_claude_model(model_, base_url_))
        {
            nlohmann::json body = anthropic_build_request_body(
                model_, messages, tool_schemas, options, run_options, false);
            if (!body.contains("anthropic_version"))
                body["anthropic_version"] = "vertex-2023-10-16";
            request.body = std::move(body);
        }
        else
        {
            request.body = gemini_build_body(messages, tool_schemas, options, run_options, false);
        }

        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        if (vertex_is_claude_model(model_, base_url_))
            return std::make_unique<AnthropicStreamDecoder>(callbacks);
        return std::make_unique<GeminiStreamDecoder>(callbacks);
    }

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    std::string gcp_project_;
    std::string gcp_location_;
};

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/providers/factory.hpp
// ---------------------------------------------------------------------------
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>


namespace agent_sdk
{
namespace detail
{

inline std::unique_ptr<ProviderAdapter> make_provider(LlmProvider provider,
                                                      std::string model,
                                                      std::string api_key,
                                                      const AgentOptions &options)
{
    const ProviderSpec &spec = provider_spec(provider);
    std::string base_url =
        options.base_url.empty() ? std::string(spec.default_base_url) : options.base_url;

    switch (spec.dialect)
    {
    case WireDialect::Ollama:
        return std::make_unique<OllamaAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::OpenAiCompatible:
    {
        if (base_url.empty())
        {
            throw std::invalid_argument(
                "OPENAI_COMPATIBLE requires a base_url (for example "
                "'http://127.0.0.1:8888/v1')");
        }
        OpenAiAdapterOptions adapter_options;
        adapter_options.include_stream_usage = spec.include_stream_usage;
        adapter_options.normalize_mistral_tool_ids = spec.normalize_mistral_tool_ids;
        return std::make_unique<OpenAiCompatibleAdapter>(
            provider, std::move(model), std::move(api_key), std::move(base_url), adapter_options);
    }

    case WireDialect::OpenAiResponses:
        return std::make_unique<OpenAiResponsesAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::Anthropic:
        return std::make_unique<AnthropicAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::Gemini:
        return std::make_unique<GeminiAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::AzureOpenAi:
        if (base_url.empty())
        {
            throw std::invalid_argument(
                "AZURE_OPENAI requires a base_url (for example "
                "'https://<resource>.openai.azure.com')");
        }
        return std::make_unique<AzureOpenAiAdapter>(
            std::move(model), std::move(api_key), std::move(base_url),
            options.cloud.azure_api_version);

    case WireDialect::Bedrock:
        return std::make_unique<BedrockAdapter>(
            std::move(model), std::move(api_key), std::move(base_url),
            options.cloud.aws_region);

    case WireDialect::VertexAi:
        if (base_url.empty() && options.cloud.gcp_project.empty())
        {
            throw std::invalid_argument(
                "VERTEX_AI requires either base_url or cloud.gcp_project");
        }
        return std::make_unique<VertexAiAdapter>(
            std::move(model), std::move(api_key), std::move(base_url),
            options.cloud.gcp_project, options.cloud.gcp_location);

    case WireDialect::Cohere:
        return std::make_unique<CohereAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::Custom:
        throw std::invalid_argument(
            "CUSTOM provider requires a user-supplied ProviderAdapter "
            "(use Agent::Builder::adapter or the adapter constructor)");
    }

    throw std::invalid_argument("unsupported LLM provider");
}

inline std::unique_ptr<ProviderAdapter> make_provider(LlmProvider provider,
                                                      std::string model,
                                                      std::string api_key,
                                                      std::string base_url)
{
    AgentOptions options;
    options.base_url = std::move(base_url);
    return make_provider(provider, std::move(model), std::move(api_key), options);
}

} // namespace detail
} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/tool.hpp
// ---------------------------------------------------------------------------
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>



namespace agent_sdk
{

class Tool
{
public:
    virtual ~Tool() = default;

    virtual std::string getName() const = 0;
    virtual std::string getDescription() const = 0;
    virtual nlohmann::json getSchema() const = 0;
    virtual nlohmann::json execute(const nlohmann::json &parameters) = 0;

    /// A successful call to a terminal tool completes the agent turn.
    virtual bool isTerminal() const { return false; }

    /**
     * Decide whether a result from this tool ends the turn.
     *
     * By default a terminal tool is successful unless the result is an object
     * with `"ok": false`, a non-empty `"error"`, or `"success": false`.
     */
    virtual bool isTerminalResult(const nlohmann::json &result) const
    {
        if (!isTerminal())
            return false;

        if (result.is_object())
        {
            if (result.contains("ok") && result["ok"].is_boolean())
                return result["ok"].get<bool>();

            if (result.contains("success") && result["success"].is_boolean())
                return result["success"].get<bool>();

            if (result.contains("error"))
            {
                const auto &error = result["error"];
                if (error.is_boolean())
                    return !error.get<bool>();
                if (!error.is_null())
                {
                    if (error.is_string() && error.get<std::string>().empty())
                        return true;
                    return false;
                }
            }
        }

        return true;
    }
};

/// Convenience tool built from a lambda instead of a subclass.
class FunctionTool : public Tool
{
public:
    using Function = std::function<nlohmann::json(const nlohmann::json &)>;

    FunctionTool(std::string name,
                 std::string description,
                 nlohmann::json parameters_schema,
                 Function function,
                 bool terminal = false)
        : name_(std::move(name)),
          description_(std::move(description)),
          parameters_(std::move(parameters_schema)),
          function_(std::move(function)),
          terminal_(terminal)
    {
        if (!function_)
            throw std::invalid_argument("FunctionTool requires a callable");
    }

    std::string getName() const override { return name_; }
    std::string getDescription() const override { return description_; }

    nlohmann::json getSchema() const override
    {
        return {
            {"type", "function"},
            {"function",
             {{"name", name_},
              {"description", description_},
              {"parameters", parameters_}}}};
    }

    nlohmann::json execute(const nlohmann::json &parameters) override
    {
        return function_(parameters);
    }

    bool isTerminal() const override { return terminal_; }

private:
    std::string name_;
    std::string description_;
    nlohmann::json parameters_;
    Function function_;
    bool terminal_ = false;
};

inline std::shared_ptr<Tool> makeTool(std::string name,
                                      std::string description,
                                      nlohmann::json parameters_schema,
                                      FunctionTool::Function function,
                                      bool terminal = false)
{
    return std::make_shared<FunctionTool>(
        std::move(name), std::move(description), std::move(parameters_schema),
        std::move(function), terminal);
}

inline nlohmann::json make_schema(std::map<std::string, nlohmann::json> properties,
                                  std::vector<std::string> required = {})
{
    nlohmann::json property_object = nlohmann::json::object();
    for (auto &entry : properties)
        property_object[entry.first] = std::move(entry.second);

    nlohmann::json schema = {
        {"type", "object"},
        {"properties", std::move(property_object)}};

    if (!required.empty())
        schema["required"] = std::move(required);

    return schema;
}

/// Owns tools, rejects null/duplicate/empty names, and generates wire schemas.
class ToolRegistry
{
public:
    void add(std::shared_ptr<Tool> tool)
    {
        if (!tool)
            throw std::invalid_argument("tool must not be null");

        std::string name = tool->getName();
        if (name.empty())
            throw std::invalid_argument("tool name must not be empty");

        if (tools_.count(name) != 0)
            throw std::invalid_argument("duplicate tool name: " + name);

        tools_.emplace(std::move(name), std::move(tool));
    }

    void add_all(const std::vector<std::shared_ptr<Tool>> &tools)
    {
        for (const auto &tool : tools)
            add(tool);
    }

    bool contains(const std::string &name) const { return tools_.count(name) != 0; }

    std::shared_ptr<Tool> find(const std::string &name) const
    {
        const auto it = tools_.find(name);
        return it == tools_.end() ? nullptr : it->second;
    }

    const std::map<std::string, std::shared_ptr<Tool>> &all() const { return tools_; }
    std::size_t size() const { return tools_.size(); }
    bool empty() const { return tools_.empty(); }

    nlohmann::json schemas() const
    {
        nlohmann::json result = nlohmann::json::array();
        for (const auto &entry : tools_)
            result.push_back(entry.second->getSchema());
        return result;
    }

private:
    std::map<std::string, std::shared_ptr<Tool>> tools_;
};

} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/agent.hpp
// ---------------------------------------------------------------------------
#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>



namespace agent_sdk
{

namespace detail
{

inline nlohmann::json error_to_json(const Error &error)
{
    nlohmann::json data = {
        {"message", error.message},
        {"code", to_string(error.code)}};

    if (!error.detail.empty())
        data["detail"] = error.detail;
    if (error.http_status != 0)
        data["http_status"] = error.http_status;
    if (!error.tool_signature.empty())
        data["tool_signature"] = error.tool_signature;
    if (error.retryable)
        data["retryable"] = true;

    return data;
}

inline StopReason stop_reason_for(ErrorCode code)
{
    switch (code)
    {
    case ErrorCode::MaxIterationsReached:
        return StopReason::MaxIterations;
    case ErrorCode::LoopDetected:
        return StopReason::LoopDetected;
    case ErrorCode::UsageLimitReached:
        return StopReason::UsageLimitReached;
    case ErrorCode::Cancelled:
        return StopReason::Cancelled;
    default:
        return StopReason::Error;
    }
}

inline Error cancelled_error()
{
    Error error;
    error.code = ErrorCode::Cancelled;
    error.message = "Run cancelled";
    return error;
}

inline std::string truncate_error_text(const std::string &text,
                                       std::size_t limit = 4096)
{
    return text.size() <= limit ? text : text.substr(0, limit) + "...";
}

inline std::string sanitize_error_text(const std::string &text,
                                       std::size_t limit = 4096)
{
    return truncate_error_text(redact_secrets(text), limit);
}

inline Error sanitize_error(Error error)
{
    error.message = sanitize_error_text(error.message);
    error.detail = sanitize_error_text(error.detail);
    error.tool_signature = sanitize_error_text(error.tool_signature);
    return error;
}

inline std::string extract_error_detail(const std::string &body)
{
    if (body.empty())
        return {};

    try
    {
        const nlohmann::json parsed = nlohmann::json::parse(body);
        if (parsed.is_object())
        {
            if (parsed.contains("error"))
            {
                const auto &error = parsed["error"];
                if (error.is_string())
                    return error.get<std::string>();
                if (error.is_object() && error.contains("message") && error["message"].is_string())
                    return error["message"].get<std::string>();
            }
            if (parsed.contains("message") && parsed["message"].is_string())
                return parsed["message"].get<std::string>();
            if (parsed.contains("detail") && parsed["detail"].is_string())
                return parsed["detail"].get<std::string>();
        }
    }
    catch (const std::exception &)
    {
        // Fall through to a bounded raw body; sanitize_error() redacts before truncating to 4096.
    }

    constexpr std::size_t kRawCap = 65536;
    return body.size() <= kRawCap ? body : body.substr(0, kRawCap);
}

inline Error map_transport_error(const HttpResponse &response)
{
    Error error;

    if (!response.transport_ok)
    {
        error.code = response.timed_out ? ErrorCode::Timeout : ErrorCode::NetworkError;
        error.message = response.timed_out ? "Request timed out" : "Network error";
        error.detail = response.error;
        error.retryable = true;
        return sanitize_error(std::move(error));
    }

    error.http_status = response.status;
    error.detail = extract_error_detail(response.body);

    if (response.status == 401 || response.status == 403)
    {
        error.code = ErrorCode::AuthError;
        error.message = "Authentication failed";
        error.retryable = false;
    }
    else if (response.status == 429)
    {
        error.code = ErrorCode::RateLimited;
        error.message = "Rate limit exceeded";
        error.retryable = true;
    }
    else if (response.status >= 500)
    {
        error.code = ErrorCode::ServerError;
        error.message = "Server error";
        error.retryable = true;
    }
    else
    {
        error.code = ErrorCode::HttpError;
        error.message = "HTTP request failed";
        error.retryable = false;
    }

    return sanitize_error(std::move(error));
}

inline std::string tool_signature(const std::vector<ToolCall> &calls)
{
    std::string signature;
    for (const auto &call : calls)
    {
        signature += call.name;
        signature += ':';

        nlohmann::json arguments;
        std::string parse_error;
        if (parse_json_object(call.arguments, arguments, parse_error))
            signature += canonical_dump(arguments);
        else
            signature += call.arguments;

        signature += '|';
    }
    return signature;
}

inline nlohmann::json assistant_tool_message(
    const std::string &text,
    const std::vector<ToolCall> &calls,
    const std::vector<nlohmann::json> &thinking_blocks = {})
{
    nlohmann::json message = {{"role", "assistant"}};
    message["content"] = text.empty() ? nlohmann::json(nullptr) : nlohmann::json(text);

    if (!thinking_blocks.empty())
        message["thinking_blocks"] = thinking_blocks;

    nlohmann::json tool_calls = nlohmann::json::array();
    for (const auto &call : calls)
    {
        nlohmann::json entry = {
            {"type", "function"},
            {"function",
             {{"name", call.name},
              {"arguments", call.arguments.empty() ? "{}" : call.arguments}}}};

        if (!call.id.empty())
            entry["id"] = call.id;

        tool_calls.push_back(std::move(entry));
    }

    message["tool_calls"] = std::move(tool_calls);
    return message;
}

inline nlohmann::json tool_result_message(const std::string &tool_call_id,
                                          const nlohmann::json &result)
{
    nlohmann::json message = {
        {"role", "tool"},
        {"content", json_to_string(result)}};
    if (!tool_call_id.empty())
        message["tool_call_id"] = tool_call_id;
    return message;
}

inline AgentOptions options_from_json(const nlohmann::json &config)
{
    AgentOptions options;

    if (config.contains("max_iterations"))
        options.max_iterations = require_json_int<int>(config, "max_iterations");
    if (config.contains("detect_repeated_tool_calls"))
        options.loop_detection.enabled = config["detect_repeated_tool_calls"].get<bool>();
    if (config.contains("max_repeated_tool_calls"))
        options.loop_detection.max_repeats = require_json_int<int>(config, "max_repeated_tool_calls");

    if (config.contains("connect_timeout_ms"))
    {
        options.http.connect_timeout =
            std::chrono::milliseconds(require_json_int<long long>(config, "connect_timeout_ms"));
    }
    if (config.contains("read_timeout_ms"))
    {
        options.http.read_timeout =
            std::chrono::milliseconds(require_json_int<long long>(config, "read_timeout_ms"));
    }
    if (config.contains("write_timeout_ms"))
    {
        options.http.write_timeout =
            std::chrono::milliseconds(require_json_int<long long>(config, "write_timeout_ms"));
    }
    if (config.contains("verify_ssl"))
        options.http.verify_ssl = config["verify_ssl"].get<bool>();
    if (config.contains("ca_cert_path"))
        options.http.ca_cert_path = config["ca_cert_path"].get<std::string>();
    if (config.contains("follow_redirects"))
        options.http.follow_redirects = config["follow_redirects"].get<bool>();

    if (config.contains("max_history_messages"))
        options.history.max_messages = require_json_int<std::size_t>(config, "max_history_messages");

    if (config.contains("max_retries"))
        options.retry.max_retries = require_json_int<int>(config, "max_retries");
    if (config.contains("retry_initial_backoff_ms"))
    {
        options.retry.initial_backoff =
            std::chrono::milliseconds(require_json_int<long long>(config, "retry_initial_backoff_ms"));
    }
    if (config.contains("retry_backoff_multiplier"))
        options.retry.backoff_multiplier = config["retry_backoff_multiplier"].get<double>();
    if (config.contains("retry_max_backoff_ms"))
    {
        options.retry.max_backoff =
            std::chrono::milliseconds(require_json_int<long long>(config, "retry_max_backoff_ms"));
    }

    if (config.contains("max_total_tokens"))
        options.usage_limits.max_total_tokens = require_json_int<int>(config, "max_total_tokens");
    if (config.contains("max_tool_calls"))
        options.usage_limits.max_tool_calls = require_json_int<int>(config, "max_tool_calls");

    if (config.contains("temperature"))
        options.model.temperature = config["temperature"].get<double>();
    if (config.contains("top_p"))
        options.model.top_p = config["top_p"].get<double>();
    if (config.contains("max_tokens"))
        options.model.max_tokens = require_json_int<int>(config, "max_tokens");
    if (config.contains("stop"))
        options.model.stop = config["stop"].get<std::vector<std::string>>();
    if (config.contains("tool_choice"))
        options.model.tool_choice = config["tool_choice"].get<std::string>();
    if (config.contains("enable_thinking"))
        options.model.enable_thinking = config["enable_thinking"].get<bool>();

    if (config.contains("base_url"))
        options.base_url = config["base_url"].get<std::string>();
    if (config.contains("include_tools_when_empty"))
        options.include_tools_when_empty = config["include_tools_when_empty"].get<bool>();

    if (config.contains("azure_api_version"))
        options.cloud.azure_api_version = config["azure_api_version"].get<std::string>();
    if (config.contains("aws_region"))
        options.cloud.aws_region = config["aws_region"].get<std::string>();
    if (config.contains("aws_access_key_id"))
        options.cloud.aws_access_key_id = config["aws_access_key_id"].get<std::string>();
    if (config.contains("aws_secret_access_key"))
        options.cloud.aws_secret_access_key = config["aws_secret_access_key"].get<std::string>();
    if (config.contains("aws_session_token"))
        options.cloud.aws_session_token = config["aws_session_token"].get<std::string>();
    if (config.contains("gcp_project"))
        options.cloud.gcp_project = config["gcp_project"].get<std::string>();
    if (config.contains("gcp_location"))
        options.cloud.gcp_location = config["gcp_location"].get<std::string>();

    if (config.contains("extra_body"))
    {
        if (!config["extra_body"].is_object())
            throw std::invalid_argument("'extra_body' must be a JSON object");
        for (auto it = config["extra_body"].begin(); it != config["extra_body"].end(); ++it)
            options.extra_body[it.key()] = it.value();
    }

    if (config.contains("extra_headers"))
    {
        if (!config["extra_headers"].is_object())
            throw std::invalid_argument("'extra_headers' must be a JSON object");
        for (auto it = config["extra_headers"].begin(); it != config["extra_headers"].end(); ++it)
        {
            if (!it.value().is_string())
                throw std::invalid_argument("'extra_headers' values must be strings");
            options.extra_headers[it.key()] = it.value().get<std::string>();
        }
    }

    return options;
}

} // namespace detail

class Agent
{
public:
    class Builder;

    using LlmProvider = agent_sdk::LlmProvider;
    using StreamChunk = agent_sdk::StreamChunk;
    using StreamCallback = std::function<void(const StreamChunk &)>;

    Agent(LlmProvider provider,
          std::string model,
          std::string system_prompt,
          std::vector<std::shared_ptr<Tool>> tools,
          std::string api_key = "");

    Agent(LlmProvider provider,
          std::string model,
          std::string system_prompt,
          std::vector<std::shared_ptr<Tool>> tools,
          AgentOptions options,
          std::string api_key = "",
          std::unique_ptr<HttpTransport> transport = nullptr);

    Agent(std::unique_ptr<ProviderAdapter> adapter,
          std::string system_prompt,
          std::vector<std::shared_ptr<Tool>> tools,
          AgentOptions options = AgentOptions{},
          std::string api_key = "",
          std::unique_ptr<HttpTransport> transport = nullptr);

    Agent(const nlohmann::json &config, std::vector<std::shared_ptr<Tool>> tools);

    ~Agent();

    Agent(Agent &&) noexcept;
    Agent &operator=(Agent &&) noexcept;
    Agent(const Agent &) = delete;
    Agent &operator=(const Agent &) = delete;

    nlohmann::json processMessage(const std::string &user_id, const std::string &message);

    void processMessageStream(const std::string &user_id,
                              const std::string &message,
                              StreamCallback callback);

    AgentResult run(const std::string &user_id,
                    const std::string &message,
                    RunOptions run_options = RunOptions{});

    AgentResult runStream(const std::string &user_id,
                          const std::string &message,
                          StreamCallback callback,
                          RunOptions run_options = RunOptions{});

    void clearHistory(const std::string &user_id);
    void clearAllHistories();
    nlohmann::json getHistory(const std::string &user_id) const;
    void setHistory(const std::string &user_id, const nlohmann::json &messages);

    void addHook(std::shared_ptr<AgentHook> hook);

    /// Process-wide log sink. Equivalent to `agent_sdk::set_logger`.
    static void setLogger(LogCallback callback)
    {
        agent_sdk::set_logger(std::move(callback));
    }

    /// Process-wide log threshold. Equivalent to `agent_sdk::set_log_level`.
    static void setLogLevel(LogLevel level)
    {
        agent_sdk::set_log_level(level);
    }

    LlmProvider provider() const;
    const AgentOptions &options() const;

private:
    class AgentImpl;
    std::unique_ptr<AgentImpl> pImpl;
};

class Agent::Builder
{
public:
    Builder &provider(LlmProvider provider)
    {
        provider_ = provider;
        return *this;
    }

    Builder &model(std::string model)
    {
        model_ = std::move(model);
        return *this;
    }

    Builder &systemPrompt(std::string system_prompt)
    {
        system_prompt_ = std::move(system_prompt);
        return *this;
    }

    Builder &tools(std::vector<std::shared_ptr<Tool>> tools)
    {
        tools_ = std::move(tools);
        return *this;
    }

    Builder &apiKey(std::string api_key)
    {
        api_key_ = std::move(api_key);
        return *this;
    }

    Builder &options(AgentOptions options)
    {
        options_ = std::move(options);
        return *this;
    }

    Builder &baseUrl(std::string base_url)
    {
        options_.base_url = std::move(base_url);
        return *this;
    }

    Builder &maxIterations(int max_iterations)
    {
        options_.max_iterations = max_iterations;
        return *this;
    }

    Builder &adapter(std::unique_ptr<ProviderAdapter> adapter)
    {
        adapter_ = std::move(adapter);
        return *this;
    }

    Builder &transport(std::unique_ptr<HttpTransport> transport)
    {
        transport_ = std::move(transport);
        return *this;
    }

    Agent build()
    {
        if (adapter_)
        {
            return Agent(std::move(adapter_),
                         std::move(system_prompt_),
                         std::move(tools_),
                         std::move(options_),
                         std::move(api_key_),
                         std::move(transport_));
        }
        return Agent(provider_,
                     std::move(model_),
                     std::move(system_prompt_),
                     std::move(tools_),
                     std::move(options_),
                     std::move(api_key_),
                     std::move(transport_));
    }

private:
    LlmProvider provider_ = LlmProvider::OLLAMA;
    std::string model_;
    std::string system_prompt_;
    std::vector<std::shared_ptr<Tool>> tools_;
    std::string api_key_;
    AgentOptions options_;
    std::unique_ptr<ProviderAdapter> adapter_;
    std::unique_ptr<HttpTransport> transport_;
};

class Agent::AgentImpl
{
    friend class Agent;

public:
    AgentImpl(LlmProvider provider,
              std::string model,
              std::string system_prompt,
              std::vector<std::shared_ptr<Tool>> tools,
              AgentOptions options,
              std::string api_key,
              std::unique_ptr<ProviderAdapter> custom_adapter = nullptr,
              std::unique_ptr<HttpTransport> custom_transport = nullptr)
        : provider_(custom_adapter ? custom_adapter->kind() : provider),
          model_(std::move(model)),
          system_prompt_(std::move(system_prompt)),
          api_key_(std::move(api_key)),
          options_(std::move(options))
    {
        if (!api_key_.empty())
            detail::register_secret(api_key_);
        if (!options_.cloud.aws_secret_access_key.empty())
            detail::register_secret(options_.cloud.aws_secret_access_key);
        if (!options_.cloud.aws_session_token.empty())
            detail::register_secret(options_.cloud.aws_session_token);
        detail::register_header_secrets(options_.extra_headers);

        if (!custom_adapter && model_.empty())
            throw std::invalid_argument("model must not be empty");
        if (options_.max_iterations < 1)
            throw std::invalid_argument("max_iterations must be at least 1");
        if (options_.loop_detection.max_repeats < 1)
            throw std::invalid_argument("max_repeats must be at least 1");
        if (options_.http.connect_timeout.count() <= 0)
            throw std::invalid_argument("connect_timeout must be positive");
        if (options_.http.connect_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("connect_timeout exceeds maximum supported duration");
        if (options_.http.read_timeout.count() <= 0)
            throw std::invalid_argument("read_timeout must be positive");
        if (options_.http.read_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("read_timeout exceeds maximum supported duration");
        if (options_.http.write_timeout.count() <= 0)
            throw std::invalid_argument("write_timeout must be positive");
        if (options_.http.write_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("write_timeout exceeds maximum supported duration");
        if (options_.retry.max_retries < 0)
            throw std::invalid_argument("max_retries must not be negative");
        if (options_.retry.initial_backoff.count() < 0)
            throw std::invalid_argument("initial_backoff must not be negative");
        if (options_.retry.initial_backoff.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("initial_backoff exceeds maximum supported duration");
        if (options_.retry.max_backoff.count() < 0)
            throw std::invalid_argument("max_backoff must not be negative");
        if (options_.retry.max_backoff.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("max_backoff exceeds maximum supported duration");
        if (options_.retry.initial_backoff > options_.retry.max_backoff)
            throw std::invalid_argument("initial_backoff must not exceed max_backoff");
        if (!std::isfinite(options_.retry.backoff_multiplier) ||
            options_.retry.backoff_multiplier <= 0.0)
        {
            throw std::invalid_argument("backoff_multiplier must be finite and positive");
        }
        if (options_.usage_limits.max_total_tokens &&
            *options_.usage_limits.max_total_tokens < 1)
        {
            throw std::invalid_argument("max_total_tokens must be at least 1");
        }
        if (options_.usage_limits.max_tool_calls &&
            *options_.usage_limits.max_tool_calls < 0)
        {
            throw std::invalid_argument("max_tool_calls must not be negative");
        }
        if (options_.model.max_tokens && *options_.model.max_tokens < 1)
            throw std::invalid_argument("max_tokens must be at least 1");
        if (options_.model.temperature && !std::isfinite(*options_.model.temperature))
            throw std::invalid_argument("temperature must be finite");
        if (options_.model.top_p && !std::isfinite(*options_.model.top_p))
            throw std::invalid_argument("top_p must be finite");

        if (!custom_adapter)
        {
            const bool is_anthropic_thinking =
                (provider_ == LlmProvider::ANTHROPIC) ||
                (provider_ == LlmProvider::VERTEX_AI &&
                 detail::vertex_is_claude_model(model_, options_.base_url)) ||
                (provider_ == LlmProvider::BEDROCK &&
                 detail::bedrock_is_claude_model(model_));
            if (is_anthropic_thinking && options_.model.enable_thinking &&
                *options_.model.enable_thinking &&
                options_.model.max_tokens.value_or(4096) <= 1024)
            {
                throw std::invalid_argument(
                    "max_tokens must be greater than 1024 when enable_thinking is enabled "
                    "for Anthropic/Vertex/Bedrock Claude");
            }

            if (provider_ == LlmProvider::BEDROCK &&
                options_.cloud.aws_access_key_id.empty() !=
                    options_.cloud.aws_secret_access_key.empty())
            {
                throw std::invalid_argument(
                    "BEDROCK SigV4 authentication requires both aws_access_key_id and aws_secret_access_key");
            }
        }

        tools_.add_all(tools);
        tool_schemas_ = tools_.schemas();

        adapter_ = custom_adapter
                       ? std::move(custom_adapter)
                       : detail::make_provider(provider_, model_, api_key_, options_);
        transport_ = custom_transport
                         ? std::move(custom_transport)
                         : std::make_unique<HttplibTransport>();
    }

    AgentResult execute(const std::string &user_id,
                        const std::string &message,
                        const StreamCallback *callback,
                        const RunOptions &run_options)
    {
        // Serialize runs of the same agent; hooks may re-enter history access.
        std::lock_guard<std::recursive_mutex> run_lock(mutex_);

        AgentResult result;
        bool done_emitted = false;

        auto emit = [&](StreamChunk::Type type, nlohmann::json data)
        {
            if (callback && *callback)
                (*callback)(StreamChunk{type, std::move(data)});
        };

        auto emit_done = [&]()
        {
            if (!done_emitted)
            {
                done_emitted = true;
                emit(StreamChunk::DONE, nlohmann::json::object());
            }
        };

        auto emit_error = [&](const Error &error)
        {
            emit(StreamChunk::ERROR, detail::error_to_json(detail::sanitize_error(error)));
        };

        auto fail = [&](const Error &error)
        {
            Error sanitized = detail::sanitize_error(error);
            result.stop_reason = detail::stop_reason_for(sanitized.code);
            result.error = sanitized;
            emit_error(sanitized);
        };

        if (executing_)
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Re-entrant Agent run is not allowed";
            error.detail = "Agent::run/runStream cannot be called from inside an active hook or callback";
            fail(error);
            emit_done();
            return result;
        }

        struct ExecutingGuard
        {
            bool &flag;
            explicit ExecutingGuard(bool &active) : flag(active) { flag = true; }
            ~ExecutingGuard() { flag = false; }
        } executing_guard{executing_};

        detail::register_header_secrets(run_options.extra_headers);

        if (run_options.max_iterations != -1 && run_options.max_iterations < 1)
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid run configuration";
            error.detail = "max_iterations must be -1 or at least 1";
            fail(error);
            emit_done();
            return result;
        }

        if (run_options.read_timeout &&
            (run_options.read_timeout->count() <= 0 ||
             run_options.read_timeout->count() > detail::kMaxTimeoutMs))
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid run configuration";
            error.detail = run_options.read_timeout->count() <= 0
                               ? "read_timeout must be positive"
                               : "read_timeout exceeds maximum supported duration";
            fail(error);
            emit_done();
            return result;
        }

        struct HistoryCleanupGuard
        {
            std::map<std::string, std::vector<nlohmann::json>> &histories;
            const std::string &user_id;
            bool done = false;

            void run()
            {
                if (done)
                    return;
                done = true;
                const auto it = histories.find(user_id);
                if (it != histories.end())
                    detail::drop_incomplete_tool_turn(it->second);
            }

            ~HistoryCleanupGuard()
            {
                try
                {
                    run();
                }
                catch (...)
                {
                }
            }
        } history_cleanup{histories_, user_id};

        auto history = [&]() -> std::vector<nlohmann::json> &
        {
            return histories_[user_id];
        };

        try
        {
            if (history().empty() && !system_prompt_.empty())
            {
                history().push_back({{"role", "system"}, {"content", system_prompt_}});
            }
            history().push_back({{"role", "user"}, {"content", message}});

            const auto before_agent_hooks = hooks_;
            for (const auto &hook : before_agent_hooks)
                hook->before_agent(user_id, history());

            const int max_iterations =
                run_options.max_iterations >= 0 ? run_options.max_iterations
                                                : options_.max_iterations;

            const bool loop_detection = options_.loop_detection.enabled;
            const int max_repeats = options_.loop_detection.max_repeats;

            std::string last_signature;
            int repeated_signature_count = 0;
            int executed_tool_calls = 0;
            int iteration = 0;
            Usage aggregate_usage;
            bool have_usage = false;
            bool abort = false;

            for (;;)
            {
                if (is_cancelled(run_options))
                {
                    fail(detail::cancelled_error());
                    break;
                }

                if (iteration >= max_iterations)
                {
                    Error error;
                    error.code = ErrorCode::MaxIterationsReached;
                    error.message = "Agent reached maximum iterations.";
                    error.detail = "max_iterations=" + std::to_string(max_iterations);
                    fail(error);
                    break;
                }

                if (options_.usage_limits.max_total_tokens && have_usage &&
                    aggregate_usage.total_tokens >= *options_.usage_limits.max_total_tokens)
                {
                    Error error;
                    error.code = ErrorCode::UsageLimitReached;
                    error.message = "Token usage limit reached";
                    error.detail = "total_tokens=" + std::to_string(aggregate_usage.total_tokens);
                    fail(error);
                    break;
                }

                detail::trim_history(history(), options_.history.max_messages);

                ProviderRequest provider_request =
                    adapter_->build_request(history(), tool_schemas_, options_, run_options);

                const auto before_model_hooks = hooks_;
                for (const auto &hook : before_model_hooks)
                    hook->before_model(user_id, provider_request.body, provider_request.headers);
                detail::register_header_secrets(provider_request.headers);

                HttpRequest http_request;
                http_request.method = "POST";
                http_request.url = provider_request.url;
                http_request.headers = provider_request.headers;
                http_request.body = detail::safe_json_dump(provider_request.body);
                http_request.content_type = "application/json";
                adapter_->finalize_http_request(http_request, options_, run_options);
                detail::register_header_secrets(http_request.headers);

                ProviderTurn turn;
                Error stream_error;
                if (!stream_turn(http_request, run_options, callback, turn, stream_error))
                {
                    fail(stream_error);
                    break;
                }

                ++iteration;
                result.iterations = iteration;
                result.text += turn.text;
                result.thinking += turn.thinking;
                if (!turn.finish_reason.empty())
                    result.finish_reason = turn.finish_reason;

                if (turn.usage)
                {
                    aggregate_usage.add(*turn.usage);
                    have_usage = true;
                    result.usage = aggregate_usage;
                    emit(StreamChunk::USAGE, turn.usage->to_json());
                }

                const auto after_model_hooks = hooks_;
                for (const auto &hook : after_model_hooks)
                {
                    hook->after_model(user_id, turn.text, turn.thinking,
                                      turn.tool_calls, turn.usage);
                }

                if (options_.usage_limits.max_total_tokens && have_usage &&
                    aggregate_usage.total_tokens >= *options_.usage_limits.max_total_tokens)
                {
                    Error error;
                    error.code = ErrorCode::UsageLimitReached;
                    error.message = "Token usage limit reached";
                    error.detail = "total_tokens=" + std::to_string(aggregate_usage.total_tokens);
                    fail(error);
                    break;
                }

                if (turn.tool_calls.empty())
                {
                    if (!turn.text.empty() || !turn.thinking_blocks.empty())
                    {
                        nlohmann::json assistant_message = {
                            {"role", "assistant"},
                            {"content", turn.text}};
                        if (!turn.thinking_blocks.empty())
                            assistant_message["thinking_blocks"] = turn.thinking_blocks;
                        history().push_back(std::move(assistant_message));
                    }

                    if (stop_condition_met(result, iteration, aggregate_usage, have_usage))
                        result.stop_reason = StopReason::StopCondition;
                    else
                        result.stop_reason = StopReason::Completed;
                    break;
                }

                const std::string signature = detail::tool_signature(turn.tool_calls);
                if (loop_detection)
                {
                    if (signature == last_signature)
                    {
                        ++repeated_signature_count;
                    }
                    else
                    {
                        last_signature = signature;
                        repeated_signature_count = 1;
                    }

                    if (repeated_signature_count >= max_repeats)
                    {
                        Error error;
                        error.code = ErrorCode::LoopDetected;
                        error.message = "Repeated tool call detected";
                        error.detail = "The model issued the same tool call batch repeatedly.";
                        error.tool_signature = signature;
                        fail(error);
                        break;
                    }
                }

                history().push_back(detail::assistant_tool_message(
                    turn.text, turn.tool_calls, turn.thinking_blocks));

                bool terminal_success = false;

                for (const auto &call : turn.tool_calls)
                {
                    if (is_cancelled(run_options))
                    {
                        fail(detail::cancelled_error());
                        abort = true;
                        break;
                    }

                    if (options_.usage_limits.max_tool_calls &&
                        executed_tool_calls >= *options_.usage_limits.max_tool_calls)
                    {
                        Error error;
                        error.code = ErrorCode::UsageLimitReached;
                        error.message = "Tool call limit reached";
                        error.detail = "tool_calls=" + std::to_string(executed_tool_calls);
                        fail(error);
                        abort = true;
                        break;
                    }

                    ToolInvocation invocation;
                    invocation.id = call.id;
                    invocation.name = call.name;

                    nlohmann::json arguments;
                    std::string parse_error;
                    if (!detail::parse_json_object(call.arguments, arguments, parse_error))
                    {
                        const std::string safe_parse_error = detail::sanitize_error_text(parse_error);
                        Error error;
                        error.code = ErrorCode::InvalidToolArguments;
                        error.message = "Invalid tool arguments for '" + call.name + "'";
                        error.detail = safe_parse_error;
                        error.tool_signature = call.name;
                        emit_error(error);

                        const nlohmann::json result_json = {
                            {"ok", false},
                            {"error", detail::sanitize_error_text("invalid arguments: " + safe_parse_error)}};
                        history().push_back(detail::tool_result_message(call.id, result_json));

                        invocation.arguments = nlohmann::json::object();
                        invocation.result = result_json;
                        invocation.success = false;
                        result.tool_calls.push_back(std::move(invocation));
                        ++executed_tool_calls;
                        continue;
                    }

                    invocation.arguments = arguments;

                    std::string block_message;
                    const auto before_tool_hooks = hooks_;
                    for (const auto &hook : before_tool_hooks)
                    {
                        ToolDecision decision = hook->before_tool(user_id, call, arguments);
                        if (!decision.allow)
                        {
                            block_message = decision.block_message.empty()
                                                ? "Tool call blocked by hook"
                                                : decision.block_message;
                            break;
                        }
                        if (decision.arguments)
                            arguments = *decision.arguments;
                        if (!arguments.is_object())
                            break;
                    }

                    if (!block_message.empty())
                    {
                        const std::string safe_block = detail::sanitize_error_text(block_message);
                        Error error;
                        error.code = ErrorCode::ToolExecutionError;
                        error.message = "Tool call blocked: " + call.name;
                        error.detail = safe_block;
                        error.tool_signature = call.name;
                        emit_error(error);

                        const nlohmann::json result_json = {
                            {"ok", false},
                            {"error", safe_block}};
                        history().push_back(detail::tool_result_message(call.id, result_json));

                        invocation.arguments = arguments.is_object()
                                                   ? arguments
                                                   : nlohmann::json::object();
                        invocation.result = result_json;
                        invocation.success = false;
                        result.tool_calls.push_back(std::move(invocation));
                        ++executed_tool_calls;
                        continue;
                    }

                    if (!arguments.is_object())
                    {
                        Error error;
                        error.code = ErrorCode::InvalidToolArguments;
                        error.message = "Invalid tool arguments for '" + call.name + "'";
                        error.detail = "before_tool hook modified arguments to non-object " +
                                       std::string(arguments.type_name());
                        error.tool_signature = call.name;
                        emit_error(error);

                        const nlohmann::json result_json = {
                            {"ok", false},
                            {"error", error.detail}};
                        history().push_back(detail::tool_result_message(call.id, result_json));

                        invocation.arguments = nlohmann::json::object();
                        invocation.result = result_json;
                        invocation.success = false;
                        result.tool_calls.push_back(std::move(invocation));
                        ++executed_tool_calls;
                        continue;
                    }

                    invocation.arguments = arguments;

                    emit(StreamChunk::TOOL_CALL,
                         {{"tool_name", call.name},
                          {"arguments", arguments},
                          {"tool_call_id", call.id}});

                    const auto started = std::chrono::steady_clock::now();
                    nlohmann::json tool_result;
                    bool success = true;
                    std::shared_ptr<Tool> tool = tools_.find(call.name);

                    if (!tool)
                    {
                        success = false;
                        tool_result = {
                            {"ok", false},
                            {"error", detail::sanitize_error_text("unknown tool: " + call.name)}};

                        Error error;
                        error.code = ErrorCode::UnknownTool;
                        error.message = "Unknown tool: " + call.name;
                        error.tool_signature = call.name;
                        emit_error(error);
                    }
                    else
                    {
                        try
                        {
                            tool_result = tool->execute(arguments);
                        }
                        catch (const std::exception &e)
                        {
                            success = false;
                            const std::string safe_error = detail::sanitize_error_text(e.what());
                            tool_result = {{"ok", false}, {"error", safe_error}};

                            Error error;
                            error.code = ErrorCode::ToolExecutionError;
                            error.message = "Tool '" + call.name + "' failed";
                            error.detail = safe_error;
                            error.tool_signature = call.name;
                            emit_error(error);
                        }
                        catch (...)
                        {
                            success = false;
                            tool_result = {
                                {"ok", false},
                                {"error", "tool threw an unknown exception"}};

                            Error error;
                            error.code = ErrorCode::ToolExecutionError;
                            error.message = "Tool '" + call.name + "' failed";
                            error.detail = "unknown exception";
                            error.tool_signature = call.name;
                            emit_error(error);
                        }
                    }

                    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - started);

                    invocation.duration_ms = elapsed.count();
                    invocation.result = tool_result;
                    invocation.success = success;

                    bool terminal = false;
                    if (success && tool)
                        terminal = tool->isTerminalResult(tool_result);
                    invocation.terminal = terminal;

                    emit(StreamChunk::TOOL_RESULT,
                         {{"tool_name", call.name},
                          {"result", tool_result},
                          {"tool_call_id", call.id},
                          {"success", success},
                          {"terminal", terminal}});

                    history().push_back(detail::tool_result_message(call.id, tool_result));

                    const auto after_tool_hooks = hooks_;
                    for (const auto &hook : after_tool_hooks)
                        hook->after_tool(user_id, invocation);

                    result.tool_calls.push_back(std::move(invocation));
                    ++executed_tool_calls;

                    if (terminal)
                        terminal_success = true;
                }

                if (abort)
                    break;

                if (terminal_success)
                {
                    result.stop_reason = StopReason::TerminalTool;
                    break;
                }

                if (stop_condition_met(result, iteration, aggregate_usage, have_usage))
                {
                    result.stop_reason = StopReason::StopCondition;
                    break;
                }
            }
        }
        catch (const std::exception &e)
        {
            Error error;
            error.code = ErrorCode::InternalError;
            error.message = "An internal error occurred.";
            error.detail = e.what();
            fail(error);
        }
        catch (...)
        {
            Error error;
            error.code = ErrorCode::InternalError;
            error.message = "An internal error occurred.";
            error.detail = "unknown exception";
            fail(error);
        }

        history_cleanup.run();

        emit_done();

        const auto after_agent_hooks = hooks_;
        for (const auto &hook : after_agent_hooks)
        {
            try
            {
                hook->after_agent(user_id, result);
            }
            catch (const std::exception &e)
            {
                logf(LogLevel::Warning, "after_agent hook threw: {}", e.what());
            }
            catch (...)
            {
                logf(LogLevel::Warning, "after_agent hook threw an unknown exception");
            }
        }

        return result;
    }

    bool is_cancelled(const RunOptions &run_options) const
    {
        return run_options.cancel_flag && run_options.cancel_flag->load();
    }

    bool stream_turn(const HttpRequest &request,
                     const RunOptions &run_options,
                     const StreamCallback *callback,
                     ProviderTurn &turn,
                     Error &error)
    {
        HttpOptions http_options = options_.http;
        if (run_options.read_timeout)
            http_options.read_timeout = *run_options.read_timeout;

        const int max_retries = std::max(0, options_.retry.max_retries);
        auto backoff = std::min(options_.retry.initial_backoff, options_.retry.max_backoff);

        auto sleep_cancellable = [&](std::chrono::milliseconds duration) -> bool
        {
            if (duration.count() <= 0)
                return !is_cancelled(run_options);

            const auto started = std::chrono::steady_clock::now();
            for (;;)
            {
                if (is_cancelled(run_options))
                    return false;
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started);
                if (elapsed >= duration)
                    return true;
                const auto remaining = duration - elapsed;
                const auto max_slice = std::chrono::milliseconds(20);
                std::this_thread::sleep_for(remaining < max_slice ? remaining : max_slice);
            }
        };

        // A retry is only safe before anything reached the caller, otherwise the
        // stream would appear to repeat itself.
        auto retry_now = [&](const Error &retry_error, bool emitted_any, int attempt,
                             bool &cancelled)
        {
            cancelled = false;
            if (!retry_error.retryable || emitted_any || attempt >= max_retries)
                return false;

            logf(LogLevel::Warning,
                 "stream failed (attempt {}/{}), retrying: {}",
                 attempt + 1, max_retries + 1,
                 detail::sanitize_error_text(retry_error.message));

            if (!sleep_cancellable(backoff))
            {
                cancelled = true;
                return false;
            }

            const double max_ms = static_cast<double>(options_.retry.max_backoff.count());
            const double scaled_ms =
                static_cast<double>(backoff.count()) * options_.retry.backoff_multiplier;
            if (!std::isfinite(scaled_ms) || scaled_ms >= max_ms)
            {
                backoff = options_.retry.max_backoff;
            }
            else if (scaled_ms <= 0.0)
            {
                backoff = std::chrono::milliseconds(0);
            }
            else
            {
                backoff = std::chrono::milliseconds(static_cast<long long>(scaled_ms));
            }
            return true;
        };

        for (int attempt = 0;; ++attempt)
        {
            if (is_cancelled(run_options))
            {
                error = detail::cancelled_error();
                return false;
            }

            bool emitted_any = false;
            StreamCallbacks callbacks;
            callbacks.on_text = [&](const std::string &text)
            {
                emitted_any = true;
                if (callback && *callback)
                {
                    (*callback)(StreamChunk{
                        StreamChunk::ASSISTANT_MESSAGE,
                        {{"content", text}}});
                }
            };
            callbacks.on_thinking = [&](const std::string &text)
            {
                emitted_any = true;
                if (callback && *callback)
                {
                    (*callback)(StreamChunk{
                        StreamChunk::THINKING,
                        {{"content", text}}});
                }
            };

            auto decoder = adapter_->create_decoder(callbacks);
            if (!decoder)
            {
                error.code = ErrorCode::InternalError;
                error.message = "ProviderAdapter returned a null stream decoder";
                return false;
            }
            HttpResponse response;
            bool cancelled_during_stream = false;

            const bool ok = transport_->stream(
                request, http_options,
                [&](const char *data, std::size_t size)
                {
                    if (is_cancelled(run_options))
                    {
                        cancelled_during_stream = true;
                        return false;
                    }
                    decoder->feed(data, size);
                    return true;
                },
                response);

            if (cancelled_during_stream || is_cancelled(run_options))
            {
                error = detail::cancelled_error();
                return false;
            }

            if (!ok)
            {
                error = detail::map_transport_error(response);
                bool cancelled_during_backoff = false;
                if (retry_now(error, emitted_any, attempt, cancelled_during_backoff))
                    continue;
                if (cancelled_during_backoff)
                    error = detail::cancelled_error();
                return false;
            }

            turn = decoder->finish();
            if (turn.error)
            {
                bool cancelled_during_backoff = false;
                if (retry_now(*turn.error, emitted_any, attempt, cancelled_during_backoff))
                    continue;
                error = cancelled_during_backoff ? detail::cancelled_error()
                                                 : detail::sanitize_error(*turn.error);
                return false;
            }

            if (turn.text.empty() && turn.thinking.empty() && turn.thinking_blocks.empty() &&
                turn.tool_calls.empty() && !turn.usage.has_value() && turn.finish_reason.empty())
            {
                error.code = ErrorCode::InvalidResponse;
                error.message = "Provider returned an empty stream";
                error.detail =
                    "no text, thinking, tool calls, usage or finish reason were received";
                return false;
            }

            if (turn.finish_reason.empty())
            {
                error.code = ErrorCode::InvalidResponse;
                error.message = "Provider stream ended before completion";
                error.detail = "the response was truncated: no finish reason was received";
                return false;
            }

            return true;
        }
    }

    bool stop_condition_met(const AgentResult &result,
                            int iteration,
                            const Usage &aggregate_usage,
                            bool have_usage) const
    {
        if (options_.stop_conditions.empty())
            return false;

        StopContext context;
        context.iteration = iteration;
        context.text = result.text;
        context.tool_calls = result.tool_calls;
        if (have_usage)
            context.usage = aggregate_usage;

        for (const auto &condition : options_.stop_conditions)
        {
            if (condition && condition(context))
                return true;
        }
        return false;
    }

    LlmProvider provider() const { return provider_; }
    const AgentOptions &options() const { return options_; }

private:
    LlmProvider provider_;
    std::string model_;
    std::string system_prompt_;
    std::string api_key_;
    AgentOptions options_;
    std::unique_ptr<ProviderAdapter> adapter_;
    std::unique_ptr<HttpTransport> transport_;
    ToolRegistry tools_;
    nlohmann::json tool_schemas_ = nlohmann::json::array();

    std::map<std::string, std::vector<nlohmann::json>> histories_;
    std::vector<std::shared_ptr<AgentHook>> hooks_;
    bool executing_ = false;
    mutable std::recursive_mutex mutex_;
};

inline Agent::Agent(LlmProvider provider,
                    std::string model,
                    std::string system_prompt,
                    std::vector<std::shared_ptr<Tool>> tools,
                    std::string api_key)
    : pImpl(std::make_unique<AgentImpl>(provider,
                                        std::move(model),
                                        std::move(system_prompt),
                                        std::move(tools),
                                        AgentOptions{},
                                        std::move(api_key)))
{
}

inline Agent::Agent(LlmProvider provider,
                    std::string model,
                    std::string system_prompt,
                    std::vector<std::shared_ptr<Tool>> tools,
                    AgentOptions options,
                    std::string api_key,
                    std::unique_ptr<HttpTransport> transport)
    : pImpl(std::make_unique<AgentImpl>(provider,
                                        std::move(model),
                                        std::move(system_prompt),
                                        std::move(tools),
                                        std::move(options),
                                        std::move(api_key),
                                        nullptr,
                                        std::move(transport)))
{
}

inline Agent::Agent(std::unique_ptr<ProviderAdapter> adapter,
                    std::string system_prompt,
                    std::vector<std::shared_ptr<Tool>> tools,
                    AgentOptions options,
                    std::string api_key,
                    std::unique_ptr<HttpTransport> transport)
{
    if (!adapter)
        throw std::invalid_argument("adapter must not be null");
    const LlmProvider kind = adapter->kind();
    pImpl = std::make_unique<AgentImpl>(kind,
                                        std::string{},
                                        std::move(system_prompt),
                                        std::move(tools),
                                        std::move(options),
                                        std::move(api_key),
                                        std::move(adapter),
                                        std::move(transport));
}

inline Agent::Agent(const nlohmann::json &config, std::vector<std::shared_ptr<Tool>> tools)
{
    if (!config.is_object())
        throw std::invalid_argument("agent config must be a JSON object");
    if (!config.contains("model"))
        throw std::invalid_argument("agent config is missing required key 'model'");

    try
    {
        const std::string provider_name = config.value("provider", "OLLAMA");
        const LlmProvider provider = detail::parse_provider(provider_name);

        std::string api_key = config.value("api_key", std::string{});
        if (api_key.empty())
            api_key = detail::env_api_key(provider);

        AgentOptions options = detail::options_from_json(config);

        if (provider == LlmProvider::BEDROCK)
        {
            if (options.cloud.aws_region.empty())
                options.cloud.aws_region = detail::read_env_or("AWS_REGION", "AWS_DEFAULT_REGION");
            if (api_key.empty() && options.cloud.aws_access_key_id.empty() &&
                options.cloud.aws_secret_access_key.empty())
            {
                options.cloud.aws_access_key_id = detail::read_env_or("AWS_ACCESS_KEY_ID");
                options.cloud.aws_secret_access_key = detail::read_env_or("AWS_SECRET_ACCESS_KEY");
                if (options.cloud.aws_session_token.empty())
                    options.cloud.aws_session_token = detail::read_env_or("AWS_SESSION_TOKEN");
            }
        }
        else if (provider == LlmProvider::VERTEX_AI)
        {
            if (options.cloud.gcp_project.empty())
                options.cloud.gcp_project = detail::read_env_or("GOOGLE_CLOUD_PROJECT", "GCLOUD_PROJECT");
            if (options.cloud.gcp_location.empty())
                options.cloud.gcp_location = detail::read_env_or("GOOGLE_CLOUD_LOCATION", "VERTEX_AI_LOCATION");
        }

        pImpl = std::make_unique<AgentImpl>(
            provider,
            config["model"].get<std::string>(),
            config.value("system_prompt", std::string{}),
            std::move(tools),
            std::move(options),
            std::move(api_key));
    }
    catch (const nlohmann::json::exception &e)
    {
        throw std::invalid_argument(std::string("invalid agent config: ") + e.what());
    }
}

inline Agent::~Agent() = default;
inline Agent::Agent(Agent &&) noexcept = default;
inline Agent &Agent::operator=(Agent &&) noexcept = default;

inline nlohmann::json Agent::processMessage(const std::string &user_id,
                                            const std::string &message)
{
    nlohmann::json response = nlohmann::json::array();

    processMessageStream(user_id, message, [&](const StreamChunk &chunk)
                         {
        nlohmann::json item;
        switch (chunk.type) {
            case StreamChunk::THINKING:
                item = {{"type", "thinking"}, {"content", chunk.data.value("content", std::string{})}};
                break;
            case StreamChunk::TOOL_CALL:
                item = {{"type", "tool_call"},
                        {"tool_name", chunk.data.value("tool_name", std::string{})},
                        {"arguments", chunk.data.value("arguments", nlohmann::json::object())}};
                if (chunk.data.contains("tool_call_id"))
                    item["tool_call_id"] = chunk.data["tool_call_id"];
                break;
            case StreamChunk::TOOL_RESULT:
                item = {{"type", "tool_result"},
                        {"tool_name", chunk.data.value("tool_name", std::string{})},
                        {"result", chunk.data.value("result", nlohmann::json::object())}};
                if (chunk.data.contains("tool_call_id"))
                    item["tool_call_id"] = chunk.data["tool_call_id"];
                if (chunk.data.contains("success"))
                    item["success"] = chunk.data["success"];
                if (chunk.data.contains("terminal"))
                    item["terminal"] = chunk.data["terminal"];
                break;
            case StreamChunk::ASSISTANT_MESSAGE:
                item = {{"type", "assistant"}, {"content", chunk.data.value("content", std::string{})}};
                break;
            case StreamChunk::ERROR:
                item = {{"type", "error"}, {"message", chunk.data.value("message", std::string{})}};
                if (chunk.data.contains("code"))
                    item["code"] = chunk.data["code"];
                if (chunk.data.contains("detail"))
                    item["detail"] = chunk.data["detail"];
                if (chunk.data.contains("http_status"))
                    item["http_status"] = chunk.data["http_status"];
                if (chunk.data.contains("tool_signature"))
                    item["tool_signature"] = chunk.data["tool_signature"];
                if (chunk.data.contains("retryable"))
                    item["retryable"] = chunk.data["retryable"];
                break;
            case StreamChunk::USAGE:
                item = {{"type", "usage"},
                        {"prompt_tokens", chunk.data.value("prompt_tokens", 0)},
                        {"completion_tokens", chunk.data.value("completion_tokens", 0)},
                        {"total_tokens", chunk.data.value("total_tokens", 0)}};
                break;
            case StreamChunk::DONE:
                item = {{"type", "done"}};
                break;
        }
        response.push_back(std::move(item)); });

    return response;
}

inline void Agent::processMessageStream(const std::string &user_id,
                                        const std::string &message,
                                        StreamCallback callback)
{
    pImpl->execute(user_id, message, &callback, RunOptions{});
}

inline AgentResult Agent::run(const std::string &user_id,
                              const std::string &message,
                              RunOptions run_options)
{
    return pImpl->execute(user_id, message, nullptr, run_options);
}

inline AgentResult Agent::runStream(const std::string &user_id,
                                    const std::string &message,
                                    StreamCallback callback,
                                    RunOptions run_options)
{
    return pImpl->execute(user_id, message, &callback, run_options);
}

inline void Agent::clearHistory(const std::string &user_id)
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    pImpl->histories_.erase(user_id);
}

inline void Agent::clearAllHistories()
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    pImpl->histories_.clear();
}

inline nlohmann::json Agent::getHistory(const std::string &user_id) const
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    nlohmann::json history = nlohmann::json::array();
    const auto it = pImpl->histories_.find(user_id);
    if (it != pImpl->histories_.end())
    {
        for (const auto &message : it->second)
            history.push_back(message);
    }
    return history;
}

inline void Agent::setHistory(const std::string &user_id, const nlohmann::json &messages)
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    if (!messages.is_array())
        throw std::invalid_argument("history must be a JSON array");

    std::vector<nlohmann::json> converted;
    converted.reserve(messages.size());
    for (const auto &message : messages)
    {
        if (!message.is_object())
            throw std::invalid_argument("history entries must be JSON objects");
        converted.push_back(message);
    }

    pImpl->histories_[user_id] = std::move(converted);
}

inline void Agent::addHook(std::shared_ptr<AgentHook> hook)
{
    if (!hook)
        throw std::invalid_argument("hook must not be null");
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    pImpl->hooks_.push_back(std::move(hook));
}

inline LlmProvider Agent::provider() const
{
    return pImpl->provider();
}

inline const AgentOptions &Agent::options() const
{
    return pImpl->options();
}

} // namespace agent_sdk

// ---------------------------------------------------------------------------
// agent_sdk/agent_sdk.hpp
// ---------------------------------------------------------------------------
#ifdef AGENT_SDK_LEGACY_GLOBAL_NAMES
using agent_sdk::HttpClient;
using agent_sdk::LogCallback;
using agent_sdk::LogLevel;
using agent_sdk::get_log_level;
using agent_sdk::set_log_level;
using agent_sdk::set_logger;
#endif

#endif // AGENT_SDK_INCLUDED
