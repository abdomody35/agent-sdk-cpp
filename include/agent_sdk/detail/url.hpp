/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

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

template <typename HeaderMap>
inline std::string find_header_ci(const HeaderMap &headers, const std::string &lower_name)
{
    for (const auto &entry : headers)
    {
        if (to_lower_ascii(entry.first) == lower_name)
            return entry.second;
    }
    return {};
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
