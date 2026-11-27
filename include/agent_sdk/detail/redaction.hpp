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

#include "agent_sdk/detail/json_include.hpp"
#include "agent_sdk/detail/url.hpp"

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

inline bool is_sensitive_header_name(const std::string &header_name)
{
    const std::string key = to_lower_ascii(header_name);
    if (key == "authorization" || key == "proxy-authorization" ||
        key == "cookie" || key == "set-cookie" ||
        key == "x-api-key" || key == "x-goog-api-key" ||
        key == "x-amz-security-token" || key == "api-key" ||
        key == "api_key")
    {
        return true;
    }
    return key.find("token") != std::string::npos ||
           key.find("secret") != std::string::npos ||
           key.find("key") != std::string::npos ||
           key.find("auth") != std::string::npos ||
           key.find("password") != std::string::npos;
}

inline void register_header_secrets(const std::map<std::string, std::string> &headers)
{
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
        const std::string key = to_lower_ascii(entry.first);
        if (!is_sensitive_header_name(key))
            continue;

        const std::string value = trim(entry.second);
        if (value.empty())
            continue;

        std::size_t pos = 0;
        while (pos < value.size() && !std::isspace(static_cast<unsigned char>(value[pos])))
            ++pos;
        const std::string scheme =
            pos < value.size() ? to_lower_ascii(value.substr(0, pos)) : std::string{};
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

inline bool is_sensitive_json_key(const std::string &key_name)
{
    const std::string key = to_lower_ascii(key_name);
    return key == "authorization" || key == "proxy-authorization" ||
           key == "cookie" || key == "set-cookie" ||
           key == "x-api-key" || key == "x-goog-api-key" ||
           key == "x-amz-security-token" ||
           key == "api_key" || key == "apikey" || key == "api-key" ||
           key == "password" || key == "passwd" ||
           key == "secret" || key == "client_secret" ||
           key == "access_token" || key == "refresh_token" ||
           key == "id_token" || key == "private_key" ||
           key == "aws_secret_access_key" || key == "aws_session_token" ||
           key == "secret_access_key" || key == "token" || key == "bearer";
}

inline nlohmann::json redact_json_value(const nlohmann::json &value)
{
    if (value.is_string())
        return nlohmann::json(redact_secrets(value.get<std::string>()));
    if (value.is_array())
    {
        nlohmann::json out = nlohmann::json::array();
        for (const auto &item : value)
            out.push_back(redact_json_value(item));
        return out;
    }
    if (value.is_object())
    {
        nlohmann::json out = nlohmann::json::object();
        for (auto it = value.begin(); it != value.end(); ++it)
        {
            const std::string safe_key = redact_secrets(it.key());
            if (is_sensitive_json_key(it.key()) && it.value().is_string() &&
                !it.value().get_ref<const std::string &>().empty())
            {
                out[safe_key] = "[REDACTED]";
            }
            else
            {
                out[safe_key] = redact_json_value(it.value());
            }
        }
        return out;
    }
    return value;
}

} // namespace detail
} // namespace agent_sdk
