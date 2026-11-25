/*
 * agent-sdk-cpp - single-file distribution
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 *
 * GENERATED FILE - do not edit.
 * Regenerate with: python3 tools/amalgamate.py
 */
#pragma once

#ifndef AGENT_SDK_SINGLE_HEADER_HPP
#define AGENT_SDK_SINGLE_HEADER_HPP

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

        static const std::regex header_value(
            R"re(((?:x-api-key|authorization|api[_-]?key)(?:\\"|['"])?\s*[:=]\s*(?:\\"|['"])?(?:(?:bearer|basic|token|apikey)\s+)?)(?!\[REDACTED\](?:$|[\s"',}\]\\]))([^\s"',}\]\\]+))re",
            std::regex_constants::icase);
        text = std::regex_replace(text, header_value, "$1[REDACTED]");

        static const std::regex bearer(
            R"re(([Bb]earer\s+)([A-Za-z0-9._~+/=-]{8,}))re",
            std::regex_constants::icase);
        text = std::regex_replace(text, bearer, "$1[REDACTED]");

        static const std::regex openai_style_key(R"re((sk-[A-Za-z0-9_-]{8,}))re");
        text = std::regex_replace(text, openai_style_key, "[REDACTED]");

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
            key != "api-key" && key != "api_key")
        {
            continue;
        }

        const std::string value = trim(entry.second);
        if (value.empty())
            continue;

        register_secret(value);

        std::size_t pos = 0;
        while (pos < value.size() && !std::isspace(static_cast<unsigned char>(value[pos])))
            ++pos;
        if (pos < value.size())
        {
            const std::string scheme = to_lower(value.substr(0, pos));
            if (scheme == "bearer" || scheme == "basic" ||
                scheme == "token" || scheme == "apikey")
            {
                const std::string token = trim(value.substr(pos));
                if (!token.empty())
                    register_secret(token);
            }
        }
    }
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

struct AgentOptions
{
    int max_iterations = 10;
    LoopDetectionOptions loop_detection;
    HttpOptions http;
    RetryOptions retry;
    HistoryOptions history;
    ModelSettings model;
    UsageLimits usage_limits;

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
    if (settings.tool_choice)
        body["tool_choice"] = *settings.tool_choice;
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

} // namespace detail
} // namespace agent_sdk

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
                    if (block.is_object())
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

        std::string system;
        nlohmann::json converted = anthropic_messages(messages, system);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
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

        request.body = std::move(body);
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
                    input_tokens_ = json_token_count_or(message["usage"], "input_tokens", input_tokens_);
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
    for (const auto &message : messages)
    {
        if (!message.is_object())
        {
            converted.push_back(message);
            continue;
        }

        nlohmann::json copy = message;
        copy.erase("thinking_blocks");
        if (json_string_or(copy, "role") == "assistant" &&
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
// agent_sdk/providers/openai_compatible.hpp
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

class OpenAiCompatibleAdapter : public ProviderAdapter
{
public:
    OpenAiCompatibleAdapter(LlmProvider kind,
                            std::string model,
                            std::string api_key,
                            std::string base_url)
        : kind_(kind),
          model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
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

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        apply_model_settings(body, options.model);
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

        if (delta.contains("reasoning") && delta["reasoning"].is_string())
        {
            const std::string thinking = delta["reasoning"].get<std::string>();
            if (!thinking.empty())
            {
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
                turn_.thinking += thinking;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(thinking);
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
// agent_sdk/providers/factory.hpp
// ---------------------------------------------------------------------------
#include <memory>
#include <stdexcept>
#include <string>


namespace agent_sdk
{
namespace detail
{

inline std::string default_base_url(LlmProvider provider)
{
    switch (provider)
    {
    case LlmProvider::OLLAMA:
        return "http://localhost:11434";
    case LlmProvider::OPENROUTER:
        return "https://openrouter.ai/api/v1";
    case LlmProvider::OPENAI_COMPATIBLE:
        return {};
    case LlmProvider::ANTHROPIC:
        return "https://api.anthropic.com";
    }
    return {};
}

inline std::unique_ptr<ProviderAdapter> make_provider(LlmProvider provider,
                                                      std::string model,
                                                      std::string api_key,
                                                      std::string base_url)
{
    if (base_url.empty())
        base_url = default_base_url(provider);

    switch (provider)
    {
    case LlmProvider::OLLAMA:
        return std::make_unique<OllamaAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case LlmProvider::OPENROUTER:
    case LlmProvider::OPENAI_COMPATIBLE:
        if (base_url.empty())
        {
            throw std::invalid_argument(
                "OPENAI_COMPATIBLE requires a base_url (for example "
                "'http://127.0.0.1:8888/v1')");
        }
        return std::make_unique<OpenAiCompatibleAdapter>(
            provider, std::move(model), std::move(api_key), std::move(base_url));

    case LlmProvider::ANTHROPIC:
        return std::make_unique<AnthropicAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));
    }

    throw std::invalid_argument("unsupported LLM provider");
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

inline LlmProvider parse_provider(const std::string &value)
{
    std::string normalized;
    normalized.reserve(value.size());
    for (const char c : value)
    {
        if (c == '-' || c == ' ')
            normalized.push_back('_');
        else
            normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }

    if (normalized == "ollama")
        return LlmProvider::OLLAMA;
    if (normalized == "openrouter")
        return LlmProvider::OPENROUTER;
    if (normalized == "openai_compatible" || normalized == "openai" ||
        normalized == "unsloth" || normalized == "vllm" || normalized == "llamacpp")
    {
        return LlmProvider::OPENAI_COMPATIBLE;
    }
    if (normalized == "anthropic" || normalized == "claude")
        return LlmProvider::ANTHROPIC;

    throw std::invalid_argument("unknown provider '" + value + "'");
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

inline std::string env_api_key(LlmProvider provider)
{
    const char *name = nullptr;
    switch (provider)
    {
    case LlmProvider::OPENROUTER:
        name = "OPENROUTER_API_KEY";
        break;
    case LlmProvider::ANTHROPIC:
        name = "ANTHROPIC_API_KEY";
        break;
    case LlmProvider::OPENAI_COMPATIBLE:
        name = "OPENAI_API_KEY";
        break;
    case LlmProvider::OLLAMA:
        return {};
    }

    const char *value = name ? std::getenv(name) : nullptr;
    return value ? std::string(value) : std::string{};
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
          std::string api_key = "");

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

    Agent build()
    {
        return Agent(provider_,
                     std::move(model_),
                     std::move(system_prompt_),
                     std::move(tools_),
                     std::move(options_),
                     std::move(api_key_));
    }

private:
    LlmProvider provider_ = LlmProvider::OLLAMA;
    std::string model_;
    std::string system_prompt_;
    std::vector<std::shared_ptr<Tool>> tools_;
    std::string api_key_;
    AgentOptions options_;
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
              std::string api_key)
        : provider_(provider),
          model_(std::move(model)),
          system_prompt_(std::move(system_prompt)),
          api_key_(std::move(api_key)),
          options_(std::move(options))
    {
        if (model_.empty())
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

        if (provider == LlmProvider::ANTHROPIC && options_.model.enable_thinking &&
            *options_.model.enable_thinking &&
            options_.model.max_tokens.value_or(4096) <= 1024)
        {
            throw std::invalid_argument(
                "max_tokens must be greater than 1024 when enable_thinking is enabled "
                "for Anthropic");
        }

        tools_.add_all(tools);
        tool_schemas_ = tools_.schemas();

        if (!api_key_.empty())
            detail::register_secret(api_key_);
        detail::register_header_secrets(options_.extra_headers);

        adapter_ = detail::make_provider(provider_, model_, api_key_, options_.base_url);
        transport_ = std::make_unique<HttplibTransport>();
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
                    std::string api_key)
    : pImpl(std::make_unique<AgentImpl>(provider,
                                        std::move(model),
                                        std::move(system_prompt),
                                        std::move(tools),
                                        std::move(options),
                                        std::move(api_key)))
{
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

#endif // AGENT_SDK_SINGLE_HEADER_HPP
