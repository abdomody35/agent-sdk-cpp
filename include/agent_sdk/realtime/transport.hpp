/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_REALTIME

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "agent_sdk/detail/httplib_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/realtime/types.hpp"

namespace agent_sdk
{
namespace realtime
{
namespace detail_realtime
{

inline std::string bound_and_redact(std::string text)
{
    if (text.empty())
        return {};
    if (text.size() > 65536U)
        text.resize(65536U);
    std::string clean = detail::redact_secrets(text);
    return clean.size() <= 4096U
               ? clean
               : (detail::utf8_truncate_prefix(clean, 4096U) + "...");
}

inline std::string sanitize_tool_error(const std::string &text)
{
    return bound_and_redact(text);
}

inline std::string bounded_redacted_json(const nlohmann::json &value)
{
    return bound_and_redact(detail::safe_json_dump(value));
}

inline Error make_error(ErrorCode code,
                        std::string message,
                        std::string detail_msg = {},
                        bool retryable = false,
                        int http_status = 0)
{
    Error err;
    err.code = code;
    err.message = bound_and_redact(std::move(message));
    err.detail = bound_and_redact(std::move(detail_msg));
    err.retryable = retryable;
    err.http_status = http_status;
    return err;
}

inline std::string normalize_ws_url(const std::string &raw,
                                    std::string &out_scheme,
                                    std::string &out_error)
{
    out_scheme.clear();
    out_error.clear();

    std::string trimmed = detail::trim_copy(raw);
    const auto frag_pos = trimmed.find('#');
    if (frag_pos != std::string::npos)
        trimmed.erase(frag_pos);

    const auto scheme_sep = trimmed.find("://");
    if (scheme_sep == std::string::npos || scheme_sep == 0)
    {
        out_error = "realtime WebSocket URL must include ws:// or wss:// scheme";
        return {};
    }

    out_scheme = detail::to_lower_ascii(trimmed.substr(0, scheme_sep));
    if (out_scheme != "ws" && out_scheme != "wss")
    {
        out_error = "unsupported realtime URL scheme '" + out_scheme + "' (expected ws or wss)";
        return {};
    }

    const std::string rest = trimmed.substr(scheme_sep + 3);
    const auto path_pos = rest.find('/');
    const auto query_pos = rest.find('?');
    const auto authority_end = std::min(path_pos, query_pos);
    if (rest.empty() || authority_end == 0)
    {
        out_error = "realtime WebSocket URL missing host";
        return {};
    }

    // Ignore slashes inside query strings when checking whether a path is present.
    const bool has_path =
        (path_pos != std::string::npos) &&
        (query_pos == std::string::npos || path_pos < query_pos);
    if (!has_path)
    {
        if (query_pos == std::string::npos)
            return out_scheme + "://" + rest + "/";
        return out_scheme + "://" + rest.substr(0, query_pos) + "/" + rest.substr(query_pos);
    }

    return out_scheme + "://" + rest;
}

} // namespace detail_realtime

enum class WsReadStatus
{
    Text,
    Binary,
    Timeout,
    Closed,
    Error
};

struct WsReadResult
{
    WsReadStatus status = WsReadStatus::Closed;
    std::string payload;
    std::string error_message;
    int close_code = 1000;
};

class WebSocketTransport
{
public:
    virtual ~WebSocketTransport() = default;

    virtual RealtimeResult connect(const std::string &url,
                                   const std::map<std::string, std::string> &headers,
                                   const RealtimeOptions &options) = 0;

    virtual WsReadResult read() = 0;
    virtual RealtimeResult send_text(const std::string &text) = 0;
    virtual RealtimeResult send_binary(const std::string &data) = 0;
    virtual void close() = 0;
    virtual bool is_open() const = 0;
};

class HttplibWebSocketTransport : public WebSocketTransport
{
public:
    ~HttplibWebSocketTransport() override { close(); }

    RealtimeResult connect(const std::string &url,
                           const std::map<std::string, std::string> &headers,
                           const RealtimeOptions &options) override
    {
        std::lock_guard<std::mutex> connect_lock(connect_mutex_);
        close();

        std::string scheme;
        std::string url_err;
        const std::string normalized_url = detail_realtime::normalize_ws_url(url, scheme, url_err);
        if (normalized_url.empty())
            return RealtimeResult::failure(detail_realtime::make_error(ErrorCode::InvalidConfig, url_err));

        if (scheme == "wss")
        {
#ifndef CPPHTTPLIB_SSL_ENABLED
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::InvalidConfig,
                "wss:// realtime transport requires HTTPS/OpenSSL support (CPPHTTPLIB_OPENSSL_SUPPORT)"));
#endif
        }

        detail::register_header_secrets(headers);
        httplib::Headers ws_headers;
        for (const auto &kv : headers)
            ws_headers.emplace(kv.first, kv.second);

        std::shared_ptr<httplib::ws::WebSocketClient> client;
        try
        {
            client = std::make_shared<httplib::ws::WebSocketClient>(normalized_url, ws_headers);
        }
        catch (const std::exception &e)
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::InvalidConfig, "invalid WebSocket URL", e.what()));
        }

        if (!client->is_valid())
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::InvalidConfig, "invalid WebSocket client URL or TLS configuration"));
        }

        client->set_connection_timeout(options.http.connect_timeout);
        client->set_write_timeout(options.http.write_timeout);
        client->set_tcp_nodelay(true);

#ifdef CPPHTTPLIB_SSL_ENABLED
        client->enable_server_certificate_verification(options.http.verify_ssl);
        client->enable_server_hostname_verification(options.http.verify_ssl);
        if (!options.http.ca_cert_path.empty())
            client->set_ca_cert_path(options.http.ca_cert_path);
#endif

        const httplib::ws::Result res = client->connect();
        if (!res)
        {
            const int status = res.status();
            const std::string err_str = httplib::to_string(res.error());
            if (status == 401 || status == 403)
            {
                return RealtimeResult::failure(detail_realtime::make_error(
                    ErrorCode::AuthError,
                    "Realtime WebSocket authentication failed",
                    "HTTP " + std::to_string(status),
                    false,
                    status));
            }
            if (status == 429)
            {
                return RealtimeResult::failure(detail_realtime::make_error(
                    ErrorCode::RateLimited,
                    "Realtime WebSocket rate limited",
                    "HTTP 429",
                    true,
                    status));
            }
            if (status >= 500)
            {
                return RealtimeResult::failure(detail_realtime::make_error(
                    ErrorCode::ServerError,
                    "Realtime WebSocket server error",
                    "HTTP " + std::to_string(status),
                    true,
                    status));
            }
            if (status > 0)
            {
                return RealtimeResult::failure(detail_realtime::make_error(
                    ErrorCode::HttpError,
                    "Realtime WebSocket upgrade rejected",
                    "HTTP " + std::to_string(status),
                    false,
                    status));
            }

            const auto herr = res.error();
            const bool is_timeout = (herr == httplib::Error::ConnectionTimeout ||
                                     herr == httplib::Error::Timeout ||
                                     herr == httplib::Error::Read ||
                                     herr == httplib::Error::Write);
#ifdef CPPHTTPLIB_SSL_ENABLED
            const bool is_ssl = (herr == httplib::Error::SSLConnection ||
                                 herr == httplib::Error::SSLServerVerification ||
                                 herr == httplib::Error::SSLServerHostnameVerification ||
                                 herr == httplib::Error::SSLLoadingCerts);
#else
            constexpr bool is_ssl = false;
#endif
            return RealtimeResult::failure(detail_realtime::make_error(
                is_timeout ? ErrorCode::Timeout : ErrorCode::NetworkError,
                "Realtime WebSocket connection failed: " + err_str,
                {},
                !is_ssl));
        }

        // Apply poll timeout only after TLS + Upgrade handshakes finish so WAN connect() isn't capped.
        client->set_read_timeout(options.read_poll_interval);

        std::lock_guard<std::mutex> lock(client_mutex_);
        client_ = std::move(client);
        closed_ = false;
        return RealtimeResult::success();
    }

    WsReadResult read() override
    {
        std::shared_ptr<httplib::ws::WebSocketClient> client;
        {
            std::lock_guard<std::mutex> lock(client_mutex_);
            client = client_;
        }
        WsReadResult out;
        if (!client || !client->is_open())
        {
            out.status = WsReadStatus::Closed;
            return out;
        }

        std::string msg;
        const httplib::ws::ReadResult rr = client->read(msg);
        switch (rr)
        {
        case httplib::ws::ReadResult::Text:
            out.status = WsReadStatus::Text;
            out.payload = std::move(msg);
            return out;
        case httplib::ws::ReadResult::Binary:
            out.status = WsReadStatus::Binary;
            out.payload = std::move(msg);
            return out;
        case httplib::ws::ReadResult::Timeout:
            out.status = WsReadStatus::Timeout;
            return out;
        case httplib::ws::ReadResult::Fail:
            // Note: cpp-httplib returns Fail both for remote Close frames and mid-stream drops.
            out.status = WsReadStatus::Closed;
            return out;
        }
        out.status = WsReadStatus::Closed;
        return out;
    }

    RealtimeResult send_text(const std::string &text) override
    {
        std::shared_ptr<httplib::ws::WebSocketClient> client;
        {
            std::lock_guard<std::mutex> lock(client_mutex_);
            client = client_;
        }
        if (!client || !client->is_open())
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::NetworkError, "Realtime WebSocket is not open"));
        }
        if (!client->send(text))
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::NetworkError, "Failed sending WebSocket text frame", {}, true));
        }
        return RealtimeResult::success();
    }

    RealtimeResult send_binary(const std::string &data) override
    {
        std::shared_ptr<httplib::ws::WebSocketClient> client;
        {
            std::lock_guard<std::mutex> lock(client_mutex_);
            client = client_;
        }
        if (!client || !client->is_open())
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::NetworkError, "Realtime WebSocket is not open"));
        }
        if (!client->send(data.data(), data.size()))
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::NetworkError, "Failed sending WebSocket binary frame", {}, true));
        }
        return RealtimeResult::success();
    }

    void close() override
    {
        std::shared_ptr<httplib::ws::WebSocketClient> client;
        {
            std::lock_guard<std::mutex> lock(client_mutex_);
            if (closed_ && !client_)
                return;
            closed_ = true;
            client = std::move(client_);
        }
        if (client)
            client->close(httplib::ws::CloseStatus::Normal, "closing");
    }

    bool is_open() const override
    {
        std::lock_guard<std::mutex> lock(client_mutex_);
        return !closed_ && client_ && client_->is_open();
    }

private:
    mutable std::mutex connect_mutex_;
    mutable std::mutex client_mutex_;
    std::shared_ptr<httplib::ws::WebSocketClient> client_;
    bool closed_ = false;
};

} // namespace realtime
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_REALTIME
