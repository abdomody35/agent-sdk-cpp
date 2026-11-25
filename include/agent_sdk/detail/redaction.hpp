/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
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
            R"re(((?:x-api-key|authorization|api[_-]?key)"?\s*[:=]\s*"?(?:(?:bearer|basic|token|apikey)\s+)?)(?!\[REDACTED\](?:$|[\s",}\]\\]))([^\s",}\]\\]+))re",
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

inline std::string redact_secrets(const std::string &text)
{
    return SecretRegistry::instance().redact(text);
}

} // namespace detail
} // namespace agent_sdk
