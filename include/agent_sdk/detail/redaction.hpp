/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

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
