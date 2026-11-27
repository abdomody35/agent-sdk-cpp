/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_TELEMETRY

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/error.hpp"
#include "agent_sdk/hooks.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/options.hpp"
#include "agent_sdk/transport.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{
namespace telemetry
{

/// OpenTelemetry SpanKind numeric values defined by the OTLP Trace spec.
enum class SpanKind
{
    Internal = 1,
    Server = 2,
    Client = 3,
    Producer = 4,
    Consumer = 5
};

/// OpenTelemetry StatusCode numeric values defined by the OTLP Trace spec.
enum class SpanStatusCode
{
    Unset = 0,
    Ok = 1,
    Error = 2
};

/// Scalar attribute value encoded according to OTLP/JSON `AnyValue` rules.
struct AttributeValue
{
    enum class Type
    {
        String = 0,
        Int,
        Double,
        Bool
    };

    Type type = Type::String;
    std::string string_value;
    std::int64_t int_value = 0;
    double double_value = 0.0;
    bool bool_value = false;

    static AttributeValue from_string(std::string v)
    {
        AttributeValue out;
        out.type = Type::String;
        out.string_value = std::move(v);
        return out;
    }

    static AttributeValue from_int(std::int64_t v)
    {
        AttributeValue out;
        out.type = Type::Int;
        out.int_value = v;
        return out;
    }

    static AttributeValue from_double(double v)
    {
        AttributeValue out;
        out.type = Type::Double;
        out.double_value = std::isfinite(v) ? v : 0.0;
        return out;
    }

    static AttributeValue from_bool(bool v)
    {
        AttributeValue out;
        out.type = Type::Bool;
        out.bool_value = v;
        return out;
    }

    nlohmann::json to_otlp_json() const
    {
        switch (type)
        {
        case Type::String:
            return {{"stringValue", detail::sanitize_utf8(string_value)}};
        case Type::Int:
            // OTLP JSON encodes int64 values as decimal strings to avoid double precision loss.
            return {{"intValue", std::to_string(int_value)}};
        case Type::Double:
            return {{"doubleValue", std::isfinite(double_value) ? double_value : 0.0}};
        case Type::Bool:
            return {{"boolValue", bool_value}};
        }
        return {{"stringValue", detail::sanitize_utf8(string_value)}};
    }
};

/// Named attribute pair attached to a span, event, or resource.
struct Attribute
{
    std::string key;
    AttributeValue value;

    nlohmann::json to_otlp_json() const
    {
        return {{"key", detail::sanitize_utf8(key)}, {"value", value.to_otlp_json()}};
    }
};

/// Timestamped structured event recorded within an active span.
struct SpanEvent
{
    std::string name;
    std::uint64_t timestamp_unix_nano = 0;
    std::vector<Attribute> attributes;

    nlohmann::json to_otlp_json() const
    {
        nlohmann::json attrs = nlohmann::json::array();
        for (const auto &a : attributes)
            attrs.push_back(a.to_otlp_json());
        return {
            {"timeUnixNano", std::to_string(timestamp_unix_nano)},
            {"name", detail::sanitize_utf8(name)},
            {"attributes", std::move(attrs)}};
    }
};

/// Immutable snapshot of a completed span ready for export.
struct SpanData
{
    std::string trace_id;
    std::string span_id;
    std::string parent_span_id;
    std::string name;
    SpanKind kind = SpanKind::Internal;
    std::uint64_t start_time_unix_nano = 0;
    std::uint64_t end_time_unix_nano = 0;
    std::vector<Attribute> attributes;
    std::vector<SpanEvent> events;
    SpanStatusCode status = SpanStatusCode::Unset;
    std::string status_message;

    /// Serialize this span into OTLP/JSON format.
    nlohmann::json to_otlp_json() const
    {
        nlohmann::json attrs = nlohmann::json::array();
        for (const auto &a : attributes)
            attrs.push_back(a.to_otlp_json());

        nlohmann::json evs = nlohmann::json::array();
        for (const auto &ev : events)
            evs.push_back(ev.to_otlp_json());

        nlohmann::json status_obj = {{"code", static_cast<int>(status)}};
        if (status == SpanStatusCode::Error && !status_message.empty())
            status_obj["message"] = detail::sanitize_utf8(status_message);

        nlohmann::json obj = {
            {"traceId", trace_id},
            {"spanId", span_id},
            {"name", detail::sanitize_utf8(name)},
            {"kind", static_cast<int>(kind)},
            {"startTimeUnixNano", std::to_string(start_time_unix_nano)},
            {"endTimeUnixNano", std::to_string(end_time_unix_nano)},
            {"attributes", std::move(attrs)},
            {"events", std::move(evs)},
            {"status", std::move(status_obj)}};

        if (!parent_span_id.empty())
            obj["parentSpanId"] = parent_span_id;
        return obj;
    }
};

namespace detail_telemetry
{

inline std::uint64_t current_unix_time_nanos()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now).count();
    return ns > 0 ? static_cast<std::uint64_t>(ns) : 0ULL;
}

inline std::string random_non_zero_hex(std::size_t byte_count)
{
    static constexpr char kHex[] = "0123456789abcdef";
    static std::mutex rng_mutex;
    static std::mt19937_64 gen([]()
    {
        std::random_device rd;
        const std::uint64_t now_ns = current_unix_time_nanos();
        std::seed_seq seed{
            rd(), rd(), rd(), rd(),
            rd(), rd(), rd(), rd(),
            static_cast<unsigned int>(now_ns & 0xffffffffULL),
            static_cast<unsigned int>((now_ns >> 32) & 0xffffffffULL)};
        return std::mt19937_64(seed);
    }());

    std::vector<std::uint8_t> bytes(byte_count, 0);
    {
        std::lock_guard<std::mutex> lock(rng_mutex);
        bool all_zero = true;
        for (int attempt = 0; attempt < 4 && all_zero; ++attempt)
        {
            for (std::size_t i = 0; i < byte_count; i += 8)
            {
                const std::uint64_t v = gen();
                for (std::size_t j = 0; j < 8 && (i + j) < byte_count; ++j)
                {
                    bytes[i + j] = static_cast<std::uint8_t>((v >> (j * 8)) & 0xffU);
                    if (bytes[i + j] != 0)
                        all_zero = false;
                }
            }
        }
        if (all_zero && !bytes.empty())
            bytes.back() = 1U;
    }

    std::string out;
    out.reserve(byte_count * 2);
    for (const std::uint8_t b : bytes)
    {
        out.push_back(kHex[(b >> 4) & 0x0fU]);
        out.push_back(kHex[b & 0x0fU]);
    }
    return out;
}

inline std::string normalize_hex_id(const std::string &id, std::size_t expected_chars)
{
    if (id.size() != expected_chars)
        return {};

    std::string normalized;
    normalized.reserve(expected_chars);
    bool any_non_zero = false;
    for (const char ch : id)
    {
        const unsigned char uch = static_cast<unsigned char>(ch);
        if (!std::isxdigit(uch))
            return {};
        const char lower = static_cast<char>(std::tolower(uch));
        if (lower != '0')
            any_non_zero = true;
        normalized.push_back(lower);
    }
    return any_non_zero ? normalized : std::string{};
}

inline std::string generate_trace_id()
{
    return random_non_zero_hex(16);
}

inline std::string generate_span_id()
{
    return random_non_zero_hex(8);
}

inline std::string format_traceparent(const std::string &trace_id,
                                      const std::string &span_id,
                                      bool sampled = true)
{
    const std::string tid = normalize_hex_id(trace_id, 32);
    const std::string sid = normalize_hex_id(span_id, 16);
    if (tid.empty() || sid.empty())
        return {};
    return "00-" + tid + "-" + sid + (sampled ? "-01" : "-00");
}

inline bool is_sensitive_attr_key(const std::string &key)
{
    if (key.empty())
        return false;
    const std::string lower = detail::to_lower_ascii(key);
    if (detail::is_sensitive_json_key(lower))
        return true;

    const auto sep = lower.find_last_of("./:");
    if (sep != std::string::npos && sep + 1 < lower.size())
        return detail::is_sensitive_json_key(lower.substr(sep + 1));
    return false;
}

inline std::string redact_and_bound(std::string text, std::size_t max_chars)
{
    if (text.empty())
        return {};
    const std::size_t pre_cap = std::max<std::size_t>(max_chars, 65536U) + 512U;
    if (text.size() > pre_cap)
        text = detail::utf8_truncate_prefix(text, pre_cap);
    std::string clean = detail::redact_secrets(detail::sanitize_utf8(text));
    if (max_chars > 0 && clean.size() > max_chars)
    {
        if (max_chars > 3U)
            clean = detail::utf8_truncate_prefix(clean, max_chars - 3U) + "...";
        else
            clean = detail::utf8_truncate_prefix(clean, max_chars);
    }
    return clean;
}

inline Attribute sanitize_attribute(Attribute attr, std::size_t max_chars)
{
    const bool raw_sensitive = is_sensitive_attr_key(attr.key);
    attr.key = redact_and_bound(std::move(attr.key), max_chars);
    const bool sensitive = raw_sensitive || is_sensitive_attr_key(attr.key);
    if (attr.value.type == AttributeValue::Type::String)
    {
        if (sensitive && !attr.value.string_value.empty())
            attr.value.string_value = "[REDACTED]";
        else
            attr.value.string_value = redact_and_bound(std::move(attr.value.string_value), max_chars);
    }
    return attr;
}

inline bool has_header_ci(const std::map<std::string, std::string> &headers,
                          const std::string &target_lower)
{
    for (const auto &kv : headers)
    {
        if (detail::to_lower_ascii(kv.first) == target_lower)
            return true;
    }
    return false;
}

inline bool has_url_userinfo(const std::string &trimmed_url)
{
    const auto scheme_pos = trimmed_url.find("://");
    if (scheme_pos == std::string::npos)
        return false;
    const std::size_t auth_start = scheme_pos + 3;
    const std::size_t auth_end = trimmed_url.find_first_of("/?#", auth_start);
    const std::size_t at_pos = trimmed_url.find('@', auth_start);
    return at_pos != std::string::npos && (auth_end == std::string::npos || at_pos < auth_end);
}

inline std::string resolve_otlp_endpoint(const std::string &raw)
{
    const std::string clean_raw = detail::trim_copy(raw);
    std::string path_part;
    std::string query;
    detail::split_url_query(clean_raw, path_part, query);
    const std::string trimmed = detail::trim_trailing_slash(path_part);
    const auto scheme_pos = trimmed.find("://");
    const auto slash_pos =
        scheme_pos != std::string::npos ? trimmed.find('/', scheme_pos + 3) : std::string::npos;
    if (slash_pos == std::string::npos)
        return trimmed + "/v1/traces" + query;
    return trimmed + query;
}

inline void register_otlp_secrets(const std::string &endpoint,
                                  const std::map<std::string, std::string> &headers)
{
    detail::register_header_secrets(headers);

    for (const auto &kv : headers)
    {
        const std::string key = detail::to_lower_ascii(kv.first);
        if (key == "content-type" || key == "accept" || key == "accept-encoding" ||
            key == "user-agent" || key == "traceparent" || key == "tracestate" ||
            key == "content-encoding")
        {
            continue;
        }
        const std::string val = detail::trim_copy(kv.second);
        if (val.empty())
            continue;

        std::size_t pos = 0;
        while (pos < val.size() && !std::isspace(static_cast<unsigned char>(val[pos])))
            ++pos;
        const std::string scheme =
            pos < val.size() ? detail::to_lower_ascii(val.substr(0, pos)) : std::string{};
        if (key == "authorization" && scheme == "aws4-hmac-sha256")
            continue;

        detail::register_secret(val);
        if (!scheme.empty() && pos < val.size())
        {
            const std::string token = detail::trim_copy(val.substr(pos));
            if (!token.empty())
                detail::register_secret(token);
        }
    }

    std::string base;
    std::string query;
    detail::split_url_query(endpoint, base, query);
    if (query.empty())
        return;

    std::size_t pos = query.front() == '?' ? 1U : 0U;
    while (pos <= query.size())
    {
        const std::size_t amp = query.find('&', pos);
        const std::string pair =
            amp == std::string::npos ? query.substr(pos) : query.substr(pos, amp - pos);
        const std::size_t eq = pair.find('=');
        if (eq != std::string::npos)
        {
            const std::string param = detail::to_lower_ascii(detail::trim_copy(pair.substr(0, eq)));
            const std::string val = detail::trim_copy(pair.substr(eq + 1));
            if (!val.empty() &&
                (detail::is_sensitive_json_key(param) || param == "auth" || param == "key"))
            {
                detail::register_secret(val);
            }
        }
        if (amp == std::string::npos)
            break;
        pos = amp + 1;
    }
}

inline HttpOptions default_otlp_http_options()
{
    HttpOptions opts;
    opts.connect_timeout = std::chrono::milliseconds(5000);
    opts.read_timeout = std::chrono::milliseconds(10000);
    opts.write_timeout = std::chrono::milliseconds(10000);
    return opts;
}

inline nlohmann::json build_otlp_export_payload(
    const std::string &service_name,
    const std::string &service_version,
    const std::vector<Attribute> &resource_attrs,
    const std::vector<SpanData> &spans,
    std::size_t max_attr_chars = 4096)
{
    const std::string clean_service = redact_and_bound(service_name, max_attr_chars);
    const std::string clean_version = redact_and_bound(service_version, max_attr_chars);

    nlohmann::json res_attrs = nlohmann::json::array();
    bool has_service_name = false;
    bool has_service_version = false;
    for (const auto &raw_attr : resource_attrs)
    {
        const Attribute a = sanitize_attribute(raw_attr, max_attr_chars);
        if (a.key == "service.name")
            has_service_name = true;
        if (a.key == "service.version")
            has_service_version = true;
        res_attrs.push_back(a.to_otlp_json());
    }
    if (!has_service_name && !clean_service.empty())
    {
        res_attrs.push_back(
            Attribute{"service.name", AttributeValue::from_string(clean_service)}.to_otlp_json());
    }
    if (!has_service_version && !clean_version.empty())
    {
        res_attrs.push_back(
            Attribute{"service.version", AttributeValue::from_string(clean_version)}.to_otlp_json());
    }

    nlohmann::json span_arr = nlohmann::json::array();
    for (const auto &s : spans)
        span_arr.push_back(s.to_otlp_json());

    nlohmann::json scope = {{"name", "agent-sdk-cpp"}};
    if (!clean_version.empty())
        scope["version"] = clean_version;

    return {
        {"resourceSpans",
         nlohmann::json::array({{
             {"resource", {{"attributes", std::move(res_attrs)}}},
             {"scopeSpans",
              nlohmann::json::array({{
                  {"scope", std::move(scope)},
                  {"spans", std::move(span_arr)}}})}}})}};
}

} // namespace detail_telemetry

/// Abstract destination for finished OpenTelemetry spans.
class SpanExporter
{
public:
    virtual ~SpanExporter() = default;

    /// Export a batch of spans and its pre-encoded OTLP/JSON envelope.
    virtual void export_spans(const std::vector<SpanData> &spans,
                              const nlohmann::json &otlp_payload) = 0;

    /// Flush queued spans, waiting at most `timeout`. Returns true when all prior spans drained.
    virtual bool flush(std::chrono::milliseconds /*timeout*/ = std::chrono::milliseconds(5000))
    {
        return true;
    }

    /// Stop background workers and release exporter resources.
    virtual void shutdown() {}
};

/// Thread-safe in-memory `SpanExporter` intended for tests and diagnostics.
class InMemorySpanExporter : public SpanExporter
{
public:
    void export_spans(const std::vector<SpanData> &spans,
                      const nlohmann::json &otlp_payload) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto &s : spans)
            spans_.push_back(s);
        if (!otlp_payload.is_null())
            payloads_.push_back(otlp_payload);
    }

    std::vector<SpanData> spans() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return spans_;
    }

    std::vector<nlohmann::json> payloads() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return payloads_;
    }

    void clear()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        spans_.clear();
        payloads_.clear();
    }

private:
    mutable std::mutex mutex_;
    std::vector<SpanData> spans_;
    std::vector<nlohmann::json> payloads_;
};

/// `SpanExporter` forwarding each exported batch to a user callback.
class CallbackSpanExporter : public SpanExporter
{
public:
    using Callback = std::function<void(const std::vector<SpanData> &, const nlohmann::json &)>;

    explicit CallbackSpanExporter(Callback cb) : cb_(std::move(cb))
    {
        if (!cb_)
            throw std::invalid_argument("CallbackSpanExporter callback must not be null");
    }

    void export_spans(const std::vector<SpanData> &spans,
                      const nlohmann::json &otlp_payload) override
    {
        cb_(spans, otlp_payload);
    }

private:
    Callback cb_;
};

/// Configuration for `OtlpHttpSpanExporter`.
struct OtlpHttpExporterOptions
{
    std::string endpoint = "http://localhost:4318/v1/traces";
    std::map<std::string, std::string> headers;
    std::size_t max_queue_size = 2048;
    std::size_t max_batch_size = 64;
    std::chrono::milliseconds export_interval{500};
    std::chrono::milliseconds shutdown_timeout{5000};
    bool async_export = true;
    HttpOptions http = detail_telemetry::default_otlp_http_options();

    /// Validate endpoint syntax, batch/queue bounds, and HTTP/shutdown timeouts.
    void validate() const
    {
        const std::string trimmed = detail::trim_copy(endpoint);
        if (trimmed.empty())
            throw std::invalid_argument("OTLP endpoint must not be empty");
        const auto pos = trimmed.find("://");
        if (pos == std::string::npos || pos == 0)
            throw std::invalid_argument("OTLP endpoint must include http:// or https:// scheme");
        const std::string scheme = detail::to_lower_ascii(trimmed.substr(0, pos));
        if (scheme != "http" && scheme != "https")
            throw std::invalid_argument("OTLP endpoint scheme must be http or https");
        if (detail_telemetry::has_url_userinfo(trimmed))
            throw std::invalid_argument("OTLP endpoint must not contain userinfo credentials");
        detail::ParsedUrl parsed;
        std::string url_error;
        if (!detail::parse_url(detail_telemetry::resolve_otlp_endpoint(trimmed), parsed, &url_error))
            throw std::invalid_argument("invalid OTLP endpoint: " + url_error);
        if (max_queue_size == 0)
            throw std::invalid_argument("OTLP max_queue_size must be positive");
        if (max_batch_size == 0)
            throw std::invalid_argument("OTLP max_batch_size must be positive");
        if (export_interval.count() <= 0 || export_interval.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("OTLP export_interval is out of range");
        if (shutdown_timeout.count() <= 0 || shutdown_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("OTLP shutdown_timeout is out of range");
        if (http.connect_timeout.count() <= 0 || http.connect_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("OTLP connect_timeout is out of range");
        if (http.read_timeout.count() <= 0 || http.read_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("OTLP read_timeout is out of range");
        if (http.write_timeout.count() <= 0 || http.write_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("OTLP write_timeout is out of range");
    }
};

/// OTLP/HTTP JSON span exporter (`POST /v1/traces`) supporting sync or async batched delivery.
class OtlpHttpSpanExporter : public SpanExporter
{
public:
    explicit OtlpHttpSpanExporter(OtlpHttpExporterOptions options = {},
                                  std::unique_ptr<HttpTransport> transport = nullptr)
        : options_(std::move(options)),
          transport_(transport ? std::move(transport) : std::make_unique<HttplibTransport>())
    {
        options_.validate();
        options_.endpoint = detail_telemetry::resolve_otlp_endpoint(options_.endpoint);
        detail_telemetry::register_otlp_secrets(options_.endpoint, options_.headers);

        if (options_.async_export)
            worker_ = std::thread([this]() { worker_loop(); });
    }

    ~OtlpHttpSpanExporter() override
    {
        try
        {
            shutdown();
        }
        catch (...)
        {
        }
    }

    OtlpHttpSpanExporter(const OtlpHttpSpanExporter &) = delete;
    OtlpHttpSpanExporter &operator=(const OtlpHttpSpanExporter &) = delete;

    void export_spans(const std::vector<SpanData> &spans,
                      const nlohmann::json &otlp_payload) override
    {
        nlohmann::json payload = otlp_payload;
        if ((payload.is_null() || payload.empty()) && !spans.empty())
            payload = detail_telemetry::build_otlp_export_payload("agent-sdk-cpp", {}, {}, spans);
        if (payload.is_null() || payload.empty())
            return;

        if (!options_.async_export)
        {
            std::lock_guard<std::mutex> send_lock(sync_send_mutex_);
            post_payload(payload);
            return;
        }

        const std::size_t span_count =
            !spans.empty() ? spans.size() : count_otlp_spans(payload);
        bool should_notify = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (shutdown_)
                return;
            if (queue_.size() >= options_.max_queue_size)
            {
                const QueuedPayload &evicted = queue_.front();
                dropped_spans_.fetch_add(evicted.span_count);
                completed_seq_ = std::max(completed_seq_, evicted.seq);
                queue_.pop_front();
            }
            queue_.push_back({next_seq_++, span_count, std::move(payload)});
            should_notify = (queue_.size() == 1 || queue_.size() >= options_.max_batch_size);
        }
        if (should_notify)
            cv_.notify_one();
    }

    bool flush(std::chrono::milliseconds timeout = std::chrono::milliseconds(5000)) override
    {
        if (!options_.async_export)
            return true;

        std::unique_lock<std::mutex> lock(mutex_);
        if (next_seq_ == 1)
            return true;
        const std::uint64_t target_seq = next_seq_ - 1;
        auto done_pred = [&]()
        {
            return completed_seq_ >= target_seq ||
                   (shutdown_ && queue_.empty() && in_flight_ == 0);
        };
        if (done_pred())
            return completed_seq_ >= target_seq;
        if (shutdown_)
        {
            if (timeout.count() > 0)
                cv_flushed_.wait_for(lock, timeout, done_pred);
            return completed_seq_ >= target_seq;
        }

        flush_requested_ = true;
        cv_.notify_one();

        if (timeout.count() <= 0)
            return completed_seq_ >= target_seq;
        cv_flushed_.wait_for(lock, timeout, done_pred);
        return completed_seq_ >= target_seq;
    }

    void shutdown() override
    {
        try
        {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (shutdown_)
                    return;
                shutdown_ = true;
                flush_requested_ = true;
            }
            cv_.notify_all();
            if (worker_.joinable())
            {
                if (worker_.get_id() == std::this_thread::get_id())
                    worker_.detach();
                else
                    worker_.join();
            }
            cv_flushed_.notify_all();
        }
        catch (...)
        {
        }
    }

    std::size_t dropped_spans() const { return dropped_spans_.load(); }
    const std::string &endpoint() const { return options_.endpoint; }

private:
    struct QueuedPayload
    {
        std::uint64_t seq = 0;
        std::size_t span_count = 0;
        nlohmann::json payload;
    };

    static std::size_t count_otlp_spans(const nlohmann::json &payload)
    {
        std::size_t total = 0;
        if (!payload.is_object() || !payload.contains("resourceSpans") ||
            !payload["resourceSpans"].is_array())
        {
            return 1;
        }
        for (const auto &rs : payload["resourceSpans"])
        {
            if (!rs.is_object() || !rs.contains("scopeSpans") || !rs["scopeSpans"].is_array())
                continue;
            for (const auto &ss : rs["scopeSpans"])
            {
                if (ss.is_object() && ss.contains("spans") && ss["spans"].is_array())
                    total += ss["spans"].size();
            }
        }
        return std::max<std::size_t>(1, total);
    }

    static nlohmann::json merge_otlp_batch(std::vector<QueuedPayload> &batch)
    {
        if (batch.size() == 1)
            return batch.front().payload;

        nlohmann::json merged_res_spans = nlohmann::json::array();
        auto find_or_add_resource = [&](const nlohmann::json &resource) -> nlohmann::json &
        {
            for (auto &existing : merged_res_spans)
            {
                if (existing.is_object() && existing.value("resource", nlohmann::json{}) == resource)
                    return existing;
            }
            merged_res_spans.push_back({
                {"resource", resource},
                {"scopeSpans", nlohmann::json::array()}});
            return merged_res_spans.back();
        };

        for (auto &item : batch)
        {
            if (!item.payload.is_object() ||
                !item.payload.contains("resourceSpans") ||
                !item.payload["resourceSpans"].is_array())
            {
                continue;
            }
            for (auto &rs : item.payload["resourceSpans"])
            {
                if (!rs.is_object())
                    continue;
                const nlohmann::json res = rs.contains("resource") ? rs["resource"] : nlohmann::json::object();
                nlohmann::json &dst_rs = find_or_add_resource(res);
                if (!rs.contains("scopeSpans") || !rs["scopeSpans"].is_array())
                    continue;

                auto &dst_scopes = dst_rs["scopeSpans"];
                for (auto &ss : rs["scopeSpans"])
                {
                    if (!ss.is_object() || !ss.contains("spans") || !ss["spans"].is_array())
                        continue;
                    const nlohmann::json scope =
                        ss.contains("scope") ? ss["scope"] : nlohmann::json::object();
                    nlohmann::json *dst_ss = nullptr;
                    for (auto &existing_ss : dst_scopes)
                    {
                        if (existing_ss.is_object() &&
                            existing_ss.value("scope", nlohmann::json{}) == scope)
                        {
                            dst_ss = &existing_ss;
                            break;
                        }
                    }
                    if (!dst_ss)
                    {
                        dst_scopes.push_back({
                            {"scope", scope},
                            {"spans", nlohmann::json::array()}});
                        dst_ss = &dst_scopes.back();
                    }
                    for (auto &sp : ss["spans"])
                        (*dst_ss)["spans"].push_back(std::move(sp));
                }
            }
        }
        return {{"resourceSpans", std::move(merged_res_spans)}};
    }

    bool post_payload(const nlohmann::json &payload)
    {
        HttpRequest req;
        req.method = "POST";
        req.url = options_.endpoint;
        for (const auto &kv : options_.headers)
            req.headers[kv.first] = kv.second;
        if (!detail_telemetry::has_header_ci(req.headers, "content-type"))
            req.headers["Content-Type"] = "application/json";
        req.body = detail::safe_json_dump(payload);

        const HttpResponse resp = transport_->send(req, options_.http);
        if (!resp.ok())
        {
            logf(LogLevel::Warning,
                 "OTLP trace export failed (status={}): {}",
                 resp.status,
                 detail_telemetry::redact_and_bound(
                     resp.transport_ok ? resp.body : resp.error, 512));
            return false;
        }
        return true;
    }

    void worker_loop()
    {
        bool has_shutdown_deadline = false;
        std::chrono::steady_clock::time_point shutdown_deadline{};

        for (;;)
        {
            std::vector<QueuedPayload> batch;
            std::uint64_t batch_max = 0;

            {
                std::unique_lock<std::mutex> lock(mutex_);
                if (queue_.empty())
                {
                    cv_.wait(lock, [&]()
                    {
                        return shutdown_ || flush_requested_ || !queue_.empty();
                    });
                }

                if (!queue_.empty() && !shutdown_ && !flush_requested_ &&
                    queue_.size() < options_.max_batch_size)
                {
                    cv_.wait_for(
                        lock,
                        options_.export_interval,
                        [&]()
                        {
                            return shutdown_ || flush_requested_ ||
                                   queue_.size() >= options_.max_batch_size;
                        });
                }

                if (shutdown_)
                {
                    if (!has_shutdown_deadline)
                    {
                        has_shutdown_deadline = true;
                        shutdown_deadline =
                            std::chrono::steady_clock::now() + options_.shutdown_timeout;
                    }
                    if (!queue_.empty() && std::chrono::steady_clock::now() >= shutdown_deadline)
                    {
                        std::size_t dropped = 0;
                        for (const auto &q : queue_)
                        {
                            dropped += q.span_count;
                            completed_seq_ = std::max(completed_seq_, q.seq);
                        }
                        queue_.clear();
                        dropped_spans_.fetch_add(dropped);
                    }
                }

                if (queue_.empty())
                {
                    flush_requested_ = false;
                    cv_flushed_.notify_all();
                    if (shutdown_)
                        break;
                    continue;
                }

                const std::size_t take = std::min(options_.max_batch_size, queue_.size());
                batch.reserve(take);
                for (std::size_t i = 0; i < take; ++i)
                {
                    batch_max = std::max(batch_max, queue_.front().seq);
                    batch.push_back(std::move(queue_.front()));
                    queue_.pop_front();
                }
                if (queue_.empty())
                    flush_requested_ = false;
                ++in_flight_;
            }

            bool sent_ok = false;
            try
            {
                const nlohmann::json payload = merge_otlp_batch(batch);
                sent_ok = post_payload(payload);
            }
            catch (const std::exception &e)
            {
                logf(LogLevel::Warning,
                     "OTLP trace worker failed: {}",
                     detail_telemetry::redact_and_bound(e.what(), 512));
            }
            catch (...)
            {
                logf(LogLevel::Warning, "OTLP trace worker failed with unknown error");
            }

            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (in_flight_ > 0)
                    --in_flight_;
                completed_seq_ = std::max(completed_seq_, batch_max);
                if (shutdown_ && !sent_ok && !queue_.empty())
                {
                    std::size_t dropped = 0;
                    for (const auto &q : queue_)
                    {
                        dropped += q.span_count;
                        completed_seq_ = std::max(completed_seq_, q.seq);
                    }
                    queue_.clear();
                    dropped_spans_.fetch_add(dropped);
                }
            }
            cv_flushed_.notify_all();
        }
    }

    OtlpHttpExporterOptions options_;
    std::unique_ptr<HttpTransport> transport_;
    std::mutex sync_send_mutex_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::condition_variable cv_flushed_;
    std::deque<QueuedPayload> queue_;
    std::uint64_t next_seq_ = 1;
    std::uint64_t completed_seq_ = 0;
    std::size_t in_flight_ = 0;
    bool flush_requested_ = false;
    bool shutdown_ = false;
    std::atomic<std::size_t> dropped_spans_{0};
    std::thread worker_;
};

/// Service, redaction, and propagation settings for `Tracer`.
struct TracerOptions
{
    std::string service_name = "agent-sdk-cpp";
    std::string service_version;
    std::vector<Attribute> resource_attributes;
    bool capture_prompts_and_outputs = false;
    bool propagate_traceparent = true;
    std::size_t max_attribute_chars = 4096;

    /// Validate tracer options before constructing `Tracer`.
    void validate() const
    {
        if (detail::trim_copy(service_name).empty())
            throw std::invalid_argument("tracer service_name must not be empty");
        if (max_attribute_chars == 0)
            throw std::invalid_argument("tracer max_attribute_chars must be positive");
    }
};

class Tracer;

/// RAII handle to an active OpenTelemetry span. Ends automatically on destruction.
class Span
{
public:
    Span() = default;

    ~Span()
    {
        try
        {
            end();
        }
        catch (...)
        {
        }
    }

    Span(const Span &) = delete;
    Span &operator=(const Span &) = delete;

    Span(Span &&other) noexcept
        : data_(std::move(other.data_)),
          start_steady_(other.start_steady_),
          on_end_(std::move(other.on_end_)),
          max_attr_chars_(other.max_attr_chars_),
          ended_(other.ended_)
    {
        other.ended_ = true;
    }

    Span &operator=(Span &&other) noexcept
    {
        if (this != &other)
        {
            try
            {
                end();
            }
            catch (...)
            {
            }
            data_ = std::move(other.data_);
            start_steady_ = other.start_steady_;
            on_end_ = std::move(other.on_end_);
            max_attr_chars_ = other.max_attr_chars_;
            ended_ = other.ended_;
            other.ended_ = true;
        }
        return *this;
    }

    /// Set a string attribute (automatically redacted by key and registered secrets).
    Span &set_attribute(std::string key, std::string value)
    {
        if (!ended_)
            upsert_sanitized(std::move(key), AttributeValue::from_string(std::move(value)));
        return *this;
    }

    /// Set a C-string attribute.
    Span &set_attribute(std::string key, const char *value)
    {
        return set_attribute(std::move(key), value ? std::string(value) : std::string{});
    }

    /// Set an integral attribute (excluding `bool`, encoded as OTLP `intValue` decimal string).
    template <typename IntT,
              std::enable_if_t<std::is_integral_v<IntT> && !std::is_same_v<IntT, bool>, int> = 0>
    Span &set_attribute(std::string key, IntT value)
    {
        if (!ended_)
            upsert_sanitized(std::move(key), AttributeValue::from_int(static_cast<std::int64_t>(value)));
        return *this;
    }

    /// Set a floating-point attribute.
    Span &set_attribute(std::string key, double value)
    {
        if (!ended_)
            upsert_sanitized(std::move(key), AttributeValue::from_double(value));
        return *this;
    }

    /// Set a boolean attribute.
    Span &set_attribute(std::string key, bool value)
    {
        if (!ended_)
            upsert_sanitized(std::move(key), AttributeValue::from_bool(value));
        return *this;
    }

    /// Attach a timestamped event with optional attributes to this active span.
    Span &add_event(std::string name, std::vector<Attribute> attrs = {})
    {
        if (!ended_)
        {
            for (auto &a : attrs)
                a = detail_telemetry::sanitize_attribute(std::move(a), max_attr_chars_);
            events_add(std::move(name), std::move(attrs));
        }
        return *this;
    }

    /// Set the span status (`message` is stored only when `code == SpanStatusCode::Error`).
    Span &set_status(SpanStatusCode code, std::string message = {})
    {
        if (!ended_)
        {
            data_.status = code;
            data_.status_message = (code == SpanStatusCode::Error)
                                       ? detail_telemetry::redact_and_bound(
                                             std::move(message), max_attr_chars_)
                                       : std::string{};
        }
        return *this;
    }

    /// Mark the span as failed and record an OpenTelemetry `"exception"` event.
    Span &record_error(const std::string &error_type, const std::string &error_message)
    {
        if (!ended_)
        {
            set_status(SpanStatusCode::Error, error_message);
            add_event(
                "exception",
                {{"exception.type", AttributeValue::from_string(error_type)},
                 {"exception.message", AttributeValue::from_string(error_message)}});
        }
        return *this;
    }

    /// Finish the span idempotently and dispatch it to the configured exporter.
    void end()
    {
        if (ended_)
            return;
        ended_ = true;

        const auto elapsed = std::chrono::steady_clock::now() - start_steady_;
        const auto elapsed_ns =
            std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed).count();
        const std::uint64_t monotonic_end =
            data_.start_time_unix_nano +
            (elapsed_ns > 0 ? static_cast<std::uint64_t>(elapsed_ns) : 0ULL);
        if (data_.end_time_unix_nano < data_.start_time_unix_nano || data_.end_time_unix_nano == 0)
            data_.end_time_unix_nano = monotonic_end;

        if (on_end_)
        {
            try
            {
                on_end_(data_);
            }
            catch (...)
            {
            }
        }
    }

    const SpanData &data() const { return data_; }
    const std::string &trace_id() const { return data_.trace_id; }
    const std::string &span_id() const { return data_.span_id; }
    bool active() const { return !ended_; }

private:
    friend class Tracer;

    Span(SpanData data,
         std::function<void(const SpanData &)> on_end,
         std::size_t max_attr_chars)
        : data_(std::move(data)),
          start_steady_(std::chrono::steady_clock::now()),
          on_end_(std::move(on_end)),
          max_attr_chars_(max_attr_chars),
          ended_(false)
    {
    }

    void upsert_sanitized(std::string key, AttributeValue val)
    {
        Attribute clean = detail_telemetry::sanitize_attribute(
            Attribute{std::move(key), std::move(val)}, max_attr_chars_);
        for (auto &existing : data_.attributes)
        {
            if (existing.key == clean.key)
            {
                existing.value = std::move(clean.value);
                return;
            }
        }
        data_.attributes.push_back(std::move(clean));
    }

    void events_add(std::string name, std::vector<Attribute> attrs)
    {
        SpanEvent ev;
        ev.name = detail_telemetry::redact_and_bound(std::move(name), max_attr_chars_);
        ev.timestamp_unix_nano = detail_telemetry::current_unix_time_nanos();
        ev.attributes = std::move(attrs);
        data_.events.push_back(std::move(ev));
    }

    SpanData data_;
    std::chrono::steady_clock::time_point start_steady_{std::chrono::steady_clock::now()};
    std::function<void(const SpanData &)> on_end_;
    std::size_t max_attr_chars_ = 4096;
    bool ended_ = true;
};

/// OpenTelemetry tracer creating spans and GenAI semantic-convention agent hooks.
class Tracer
{
private:
    struct State
    {
        std::shared_ptr<SpanExporter> exporter;
        TracerOptions options;

        void finish_span(const SpanData &span)
        {
            try
            {
                const nlohmann::json payload = detail_telemetry::build_otlp_export_payload(
                    options.service_name,
                    options.service_version,
                    options.resource_attributes,
                    {span},
                    options.max_attribute_chars);
                exporter->export_spans({span}, payload);
            }
            catch (const std::exception &e)
            {
                logf(LogLevel::Warning,
                     "span export failed: {}",
                     detail_telemetry::redact_and_bound(e.what(), 512));
            }
            catch (...)
            {
                logf(LogLevel::Warning, "span export failed with unknown error");
            }
        }

        static Span start_span(const std::shared_ptr<State> &self,
                               const std::string &name,
                               SpanKind kind,
                               const std::string &parent_trace_id = {},
                               const std::string &parent_span_id = {})
        {
            const std::string norm_trace_id =
                detail_telemetry::normalize_hex_id(parent_trace_id, 32);
            const std::string norm_parent_span_id =
                norm_trace_id.empty() ? std::string{} : detail_telemetry::normalize_hex_id(parent_span_id, 16);

            SpanData data;
            data.trace_id =
                norm_trace_id.empty() ? detail_telemetry::generate_trace_id() : norm_trace_id;
            data.span_id = detail_telemetry::generate_span_id();
            data.parent_span_id = norm_parent_span_id;
            data.name = detail_telemetry::redact_and_bound(name, self->options.max_attribute_chars);
            data.kind = kind;
            data.start_time_unix_nano = detail_telemetry::current_unix_time_nanos();

            return Span(
                std::move(data),
                [self](const SpanData &finished) { self->finish_span(finished); },
                self->options.max_attribute_chars);
        }
    };

public:
    /// Construct a `Tracer` on stack or heap; defaults to an `InMemorySpanExporter`.
    explicit Tracer(std::shared_ptr<SpanExporter> exporter = nullptr,
                    TracerOptions options = {})
    {
        options.validate();
        auto state = std::make_shared<State>();
        state->exporter =
            exporter ? std::move(exporter) : std::make_shared<InMemorySpanExporter>();
        options.service_name =
            detail_telemetry::redact_and_bound(std::move(options.service_name), options.max_attribute_chars);
        options.service_version =
            detail_telemetry::redact_and_bound(std::move(options.service_version), options.max_attribute_chars);
        for (auto &ra : options.resource_attributes)
            ra = detail_telemetry::sanitize_attribute(std::move(ra), options.max_attribute_chars);
        state->options = std::move(options);
        state_ = std::move(state);
    }

    /// Start an active `Span`, optionally parented under a valid W3C trace/span ID pair.
    Span start_span(const std::string &name,
                    SpanKind kind = SpanKind::Internal,
                    const std::string &parent_trace_id = {},
                    const std::string &parent_span_id = {})
    {
        return State::start_span(state_, name, kind, parent_trace_id, parent_span_id);
    }

    /// Create an `AgentHook` emitting `invoke_agent` -> `chat` -> `execute_tool` spans.
    std::shared_ptr<AgentHook> make_hook(std::string system_name = {},
                                         std::string default_model = {})
    {
        return std::make_shared<GenAiHook>(
            state_, std::move(system_name), std::move(default_model));
    }

    /// Flush the underlying `SpanExporter`.
    bool flush(std::chrono::milliseconds timeout = std::chrono::milliseconds(5000))
    {
        return state_->exporter->flush(timeout);
    }

    /// Shut down the underlying `SpanExporter`.
    void shutdown() { state_->exporter->shutdown(); }

    const std::shared_ptr<SpanExporter> &exporter() const { return state_->exporter; }
    const TracerOptions &options() const { return state_->options; }

private:
    class GenAiHook : public AgentHook
    {
    public:
        GenAiHook(std::shared_ptr<State> state,
                  std::string system_name,
                  std::string default_model)
            : state_(std::move(state)),
              system_name_(std::move(system_name)),
              default_model_(std::move(default_model))
        {
        }

        void before_agent(const std::string &user_id,
                          std::vector<nlohmann::json> &messages) override
        {
            if (!state_)
                return;

            Span agent_span = State::start_span(state_, "invoke_agent", SpanKind::Internal);
            agent_span.set_attribute("gen_ai.operation.name", "invoke_agent");
            if (!system_name_.empty())
                agent_span.set_attribute("gen_ai.system", system_name_);
            if (!default_model_.empty())
                agent_span.set_attribute("gen_ai.request.model", default_model_);
            if (!user_id.empty())
                agent_span.set_attribute("enduser.id", user_id);

            if (state_->options.capture_prompts_and_outputs)
            {
                for (auto it = messages.rbegin(); it != messages.rend(); ++it)
                {
                    if (detail::json_string_or(*it, "role") == "user")
                    {
                        agent_span.set_attribute(
                            "gen_ai.prompt", detail::message_content_text(*it));
                        break;
                    }
                }
            }

            std::lock_guard<std::mutex> lock(state_mutex_);
            ActiveRun run;
            run.agent_span = std::make_shared<Span>(std::move(agent_span));
            runs_by_thread_[std::this_thread::get_id()].push_back(std::move(run));
        }

        void before_model(const std::string &,
                          nlohmann::json &request_body,
                          std::map<std::string, std::string> &headers) override
        {
            if (!state_)
                return;

            const auto tid = std::this_thread::get_id();
            std::shared_ptr<Span> dangling_tool;
            std::shared_ptr<Span> dangling_model;
            std::shared_ptr<Span> model_span;

            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                auto it = runs_by_thread_.find(tid);
                if (it == runs_by_thread_.end() || it->second.empty())
                    return;
                ActiveRun &run = it->second.back();

                // Clean up any dangling child spans from blocked tools or failed retries.
                dangling_tool = std::move(run.tool_span);
                dangling_model = std::move(run.model_span);

                const std::string model =
                    detail::json_string_or(request_body, "model", default_model_);
                const std::string span_name =
                    model.empty() ? std::string("chat") : ("chat " + model);

                Span s = State::start_span(
                    state_,
                    span_name,
                    SpanKind::Client,
                    run.agent_span->trace_id(),
                    run.agent_span->span_id());
                s.set_attribute("gen_ai.operation.name", "chat");
                if (!system_name_.empty())
                    s.set_attribute("gen_ai.system", system_name_);
                if (!model.empty())
                    s.set_attribute("gen_ai.request.model", model);

                apply_model_request_attrs(s, request_body);

                if (state_->options.propagate_traceparent &&
                    !detail_telemetry::has_header_ci(headers, "traceparent"))
                {
                    const std::string tp =
                        detail_telemetry::format_traceparent(s.trace_id(), s.span_id());
                    if (!tp.empty())
                        headers["traceparent"] = tp;
                }

                model_span = std::make_shared<Span>(std::move(s));
                run.model_span = model_span;
            }

            if (dangling_tool)
            {
                dangling_tool->set_status(SpanStatusCode::Error, "tool did not complete");
                dangling_tool->end();
            }
            if (dangling_model)
            {
                dangling_model->set_status(SpanStatusCode::Error, "model call did not complete");
                dangling_model->end();
            }
        }

        void after_model(const std::string &,
                         const std::string &text,
                         const std::string &,
                         const std::vector<ToolCall> &tool_calls,
                         const std::optional<Usage> &usage) override
        {
            if (!state_)
                return;

            const auto tid = std::this_thread::get_id();
            std::shared_ptr<Span> model_span;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                auto it = runs_by_thread_.find(tid);
                if (it == runs_by_thread_.end() || it->second.empty())
                    return;
                model_span = std::move(it->second.back().model_span);
            }
            if (!model_span)
                return;

            if (usage)
            {
                model_span->set_attribute("gen_ai.usage.input_tokens", usage->prompt_tokens);
                model_span->set_attribute("gen_ai.usage.output_tokens", usage->completion_tokens);
                model_span->set_attribute("gen_ai.usage.total_tokens", usage->total_tokens);
            }
            model_span->set_attribute("gen_ai.response.tool_call_count",
                                      static_cast<std::int64_t>(tool_calls.size()));
            if (state_->options.capture_prompts_and_outputs && !text.empty())
                model_span->set_attribute("gen_ai.completion", text);
            model_span->set_status(SpanStatusCode::Ok);
            model_span->end();
        }

        ToolDecision before_tool(const std::string &,
                                 const ToolCall &call,
                                 nlohmann::json &) override
        {
            if (!state_)
                return ToolDecision::proceed();

            const auto tid = std::this_thread::get_id();
            std::shared_ptr<Span> dangling_tool;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                auto it = runs_by_thread_.find(tid);
                if (it == runs_by_thread_.end() || it->second.empty())
                    return ToolDecision::proceed();
                ActiveRun &run = it->second.back();

                // Close any prior tool span that was blocked by another hook after our before_tool.
                dangling_tool = std::move(run.tool_span);

                Span s = State::start_span(
                    state_,
                    "execute_tool " + call.name,
                    SpanKind::Internal,
                    run.agent_span->trace_id(),
                    run.agent_span->span_id());
                s.set_attribute("gen_ai.operation.name", "execute_tool");
                s.set_attribute("gen_ai.tool.name", call.name);
                if (!call.id.empty())
                    s.set_attribute("gen_ai.tool.call.id", call.id);

                run.tool_span = std::make_shared<Span>(std::move(s));
            }

            if (dangling_tool)
            {
                dangling_tool->set_status(SpanStatusCode::Error, "tool invocation blocked or aborted");
                dangling_tool->end();
            }
            return ToolDecision::proceed();
        }

        void after_tool(const std::string &, const ToolInvocation &invocation) override
        {
            if (!state_)
                return;

            const auto tid = std::this_thread::get_id();
            std::shared_ptr<Span> tool_span;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                auto it = runs_by_thread_.find(tid);
                if (it == runs_by_thread_.end() || it->second.empty())
                    return;
                tool_span = std::move(it->second.back().tool_span);
            }
            if (!tool_span)
                return;

            tool_span->set_attribute("gen_ai.tool.success", invocation.success);
            tool_span->set_attribute("gen_ai.tool.duration_ms", invocation.duration_ms);
            tool_span->set_attribute("gen_ai.tool.terminal", invocation.terminal);
            if (state_->options.capture_prompts_and_outputs)
            {
                tool_span->set_attribute(
                    "gen_ai.tool.arguments",
                    detail::safe_json_dump(detail::redact_json_value(invocation.arguments)));
                tool_span->set_attribute(
                    "gen_ai.tool.result",
                    detail::safe_json_dump(detail::redact_json_value(invocation.result)));
            }
            if (invocation.success)
            {
                tool_span->set_status(SpanStatusCode::Ok);
            }
            else
            {
                tool_span->set_status(
                    SpanStatusCode::Error,
                    detail::json_string_or(invocation.result, "error", "tool execution failed"));
            }
            tool_span->end();
        }

        void after_agent(const std::string &, const AgentResult &result) override
        {
            if (!state_)
                return;

            const auto tid = std::this_thread::get_id();
            ActiveRun run;
            {
                std::lock_guard<std::mutex> lock(state_mutex_);
                auto it = runs_by_thread_.find(tid);
                if (it == runs_by_thread_.end() || it->second.empty())
                    return;
                run = std::move(it->second.back());
                it->second.pop_back();
                if (it->second.empty())
                    runs_by_thread_.erase(it);
            }

            if (run.tool_span)
            {
                run.tool_span->set_status(SpanStatusCode::Error, "tool interrupted or blocked");
                run.tool_span->end();
            }
            if (run.model_span)
            {
                const std::string msg =
                    result.error ? result.error->message : std::string("model call interrupted");
                if (result.error)
                {
                    run.model_span->set_attribute(
                        "error.type", agent_sdk::to_string(result.error->code));
                    if (result.error->http_status != 0)
                    {
                        run.model_span->set_attribute(
                            "http.response.status_code", result.error->http_status);
                    }
                }
                run.model_span->set_status(SpanStatusCode::Error, msg);
                run.model_span->end();
            }
            if (!run.agent_span)
                return;

            run.agent_span->set_attribute("gen_ai.agent.iterations", result.iterations);
            run.agent_span->set_attribute(
                "gen_ai.agent.stop_reason", agent_sdk::to_string(result.stop_reason));
            if (result.usage)
            {
                run.agent_span->set_attribute(
                    "gen_ai.usage.input_tokens", result.usage->prompt_tokens);
                run.agent_span->set_attribute(
                    "gen_ai.usage.output_tokens", result.usage->completion_tokens);
                run.agent_span->set_attribute(
                    "gen_ai.usage.total_tokens", result.usage->total_tokens);
            }
            if (state_->options.capture_prompts_and_outputs && !result.text.empty())
                run.agent_span->set_attribute("gen_ai.completion", result.text);

            if (result.ok())
            {
                run.agent_span->set_status(SpanStatusCode::Ok);
            }
            else if (result.error)
            {
                run.agent_span->set_attribute("error.type", agent_sdk::to_string(result.error->code));
                run.agent_span->record_error(
                    agent_sdk::to_string(result.error->code), result.error->message);
            }
            else
            {
                run.agent_span->set_status(SpanStatusCode::Error, "agent run failed");
            }
            run.agent_span->end();
        }

    private:
        struct ActiveRun
        {
            std::shared_ptr<Span> agent_span;
            std::shared_ptr<Span> model_span;
            std::shared_ptr<Span> tool_span;
        };

        static void set_clamped_int_attr(Span &span, const char *key, const nlohmann::json &val)
        {
            if (val.is_number_unsigned())
            {
                const std::uint64_t u = val.get<std::uint64_t>();
                const std::int64_t clamped =
                    u > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
                        ? std::numeric_limits<std::int64_t>::max()
                        : static_cast<std::int64_t>(u);
                span.set_attribute(key, clamped);
            }
            else if (val.is_number_integer())
            {
                span.set_attribute(key, val.get<std::int64_t>());
            }
        }

        static void apply_model_request_attrs(Span &span, const nlohmann::json &body)
        {
            if (!body.is_object())
                return;

            auto find_num = [&](std::initializer_list<std::pair<const char *, const char *>> paths,
                                bool integer_only) -> const nlohmann::json *
            {
                for (const auto &p : paths)
                {
                    const nlohmann::json *cur = &body;
                    if (p.first)
                    {
                        if (!cur->contains(p.first) || !(*cur)[p.first].is_object())
                            continue;
                        cur = &(*cur)[p.first];
                    }
                    if (!cur->contains(p.second))
                        continue;
                    const nlohmann::json &val = (*cur)[p.second];
                    if (integer_only ? val.is_number_integer() : val.is_number())
                        return &val;
                }
                return nullptr;
            };

            if (const auto *temp = find_num(
                    {{nullptr, "temperature"},
                     {"generationConfig", "temperature"},
                     {"inferenceConfig", "temperature"},
                     {"options", "temperature"}},
                    false))
            {
                span.set_attribute("gen_ai.request.temperature", temp->get<double>());
            }

            if (const auto *max_tok = find_num(
                    {{nullptr, "max_tokens"},
                     {nullptr, "max_output_tokens"},
                     {"generationConfig", "maxOutputTokens"},
                     {"inferenceConfig", "maxTokens"},
                     {"options", "num_predict"}},
                    true))
            {
                set_clamped_int_attr(span, "gen_ai.request.max_tokens", *max_tok);
            }
        }

        std::shared_ptr<State> state_;
        std::string system_name_;
        std::string default_model_;
        std::mutex state_mutex_;
        std::map<std::thread::id, std::vector<ActiveRun>> runs_by_thread_;
    };

    std::shared_ptr<State> state_;
};

} // namespace telemetry
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_TELEMETRY
