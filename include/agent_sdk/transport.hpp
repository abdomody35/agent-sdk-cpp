/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

#include "agent_sdk/detail/httplib_include.hpp"
#include "agent_sdk/detail/json_include.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/line_buffer.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/options.hpp"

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

class HttpStreamCancel
{
public:
    void cancel()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_.store(true);
        if (stop_fn_)
            stop_fn_();
    }

    bool is_cancelled() const { return cancelled_.load(); }

    void set_stopper(std::function<void()> fn)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_fn_ = std::move(fn);
        if (cancelled_.load() && stop_fn_)
            stop_fn_();
    }

    void clear_stopper()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_fn_ = nullptr;
    }

private:
    std::atomic<bool> cancelled_{false};
    std::mutex mutex_;
    std::function<void()> stop_fn_;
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

    /// Stream with an optional external cancellation handle that interrupts in-flight socket reads.
    virtual bool stream(const HttpRequest &request,
                        const HttpOptions &options,
                        const std::function<bool(const char *, std::size_t)> &on_data,
                        HttpResponse &out,
                        const std::shared_ptr<HttpStreamCancel> &cancel)
    {
        if (cancel && cancel->is_cancelled())
        {
            out = HttpResponse{};
            out.error = "stream cancelled";
            return false;
        }
        return stream(request, options, on_data, out);
    }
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
                    HttpResponse &out,
                    const std::shared_ptr<HttpStreamCancel> &cancel = nullptr)
{
    if (cancel && cancel->is_cancelled())
    {
        out = make_transport_error("stream cancelled");
        return false;
    }

    int response_status = 0;
    auto last_activity = std::chrono::steady_clock::now();
    std::string captured;

    struct CancelGuard
    {
        std::shared_ptr<HttpStreamCancel> handle;
        explicit CancelGuard(const std::shared_ptr<HttpStreamCancel> &h, ClientT &c)
            : handle(h)
        {
            if (handle)
                handle->set_stopper([&c]() { c.stop(); });
        }
        ~CancelGuard()
        {
            if (handle)
                handle->clear_stopper();
        }
    } cancel_guard(cancel, client);

    if (cancel && cancel->is_cancelled())
    {
        out = make_transport_error("stream cancelled");
        return false;
    }

    httplib::Request req;
    req.method = request.method.empty() ? "POST" : request.method;
    req.path = parsed.path;
    req.headers = to_httplib_headers(request.headers);
    if (!request.content_type.empty() && !req.has_header("Content-Type"))
        req.set_header("Content-Type", request.content_type);
    req.body = request.body;

    req.response_handler = [&](const httplib::Response &res) -> bool
    {
        if (cancel && cancel->is_cancelled())
            return false;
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
        if (cancel && cancel->is_cancelled())
            return false;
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
        return stream(request, options, on_data, out, nullptr);
    }

    bool stream(const HttpRequest &request,
                const HttpOptions &options,
                const std::function<bool(const char *, std::size_t)> &on_data,
                HttpResponse &out,
                const std::shared_ptr<HttpStreamCancel> &cancel) override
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
            return detail::perform_stream(client, request, parsed, options, on_data, out, cancel);
#else
            out.error = "HTTPS support is not compiled in; define CPPHTTPLIB_OPENSSL_SUPPORT";
            return false;
#endif
        }

        httplib::Client client(parsed.host, parsed.port_number);
        detail::configure_client(client, options);
        return detail::perform_stream(client, request, parsed, options, on_data, out, cancel);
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
