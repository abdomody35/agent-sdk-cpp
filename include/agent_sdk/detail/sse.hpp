/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <functional>
#include <string>

#include "agent_sdk/detail/line_buffer.hpp"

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

/// Full Server-Sent Events payload preserving `event`, `data`, and `id` fields.
struct SseEvent
{
    std::string event;
    std::string data;
    std::string id;
};

/**
 * W3C Server-Sent Events parser used by MCP Streamable HTTP and legacy SSE.
 *
 * Events are dispatched on blank lines (and on `flush()` if a trailing event has
 * accumulated `data:` lines). Multi-line `data:` fields are joined with `\n`.
 */
class SseEventParser
{
public:
    using Handler = std::function<void(const SseEvent &)>;

    explicit SseEventParser(Handler handler,
                            std::size_t max_event_bytes = 32ULL * 1024ULL * 1024ULL)
        : handler_(std::move(handler)), max_event_bytes_(max_event_bytes)
    {
    }

    bool feed(const char *data, std::size_t size)
    {
        if (overflowed_)
            return false;
        if (data == nullptr || size == 0)
            return true;

        for (std::size_t i = 0; i < size; ++i)
        {
            const char c = data[i];
            if (c == '\r')
            {
                saw_cr_ = true;
                if (!process_line(pending_line_))
                    return false;
                pending_line_.clear();
                continue;
            }
            if (c == '\n')
            {
                if (saw_cr_)
                {
                    saw_cr_ = false;
                    continue;
                }
                if (!process_line(pending_line_))
                    return false;
                pending_line_.clear();
                continue;
            }
            saw_cr_ = false;
            if (max_event_bytes_ > 0 && pending_line_.size() >= max_event_bytes_)
            {
                fail_overflow();
                return false;
            }
            pending_line_.push_back(c);
        }
        return true;
    }

    void flush()
    {
        if (overflowed_)
            return;
        if (!pending_line_.empty())
        {
            const bool ok = process_line(pending_line_);
            pending_line_.clear();
            if (!ok)
                return;
        }
        saw_cr_ = false;
        dispatch();
    }

    void reset()
    {
        pending_line_.clear();
        saw_cr_ = false;
        current_ = SseEvent{};
        has_data_ = false;
        overflowed_ = false;
    }

    bool overflowed() const { return overflowed_; }

private:
    std::size_t current_event_bytes() const
    {
        return current_.event.size() + current_.data.size() + current_.id.size();
    }

    bool exceeds_limit(std::size_t existing, std::size_t add) const
    {
        return max_event_bytes_ > 0 &&
               (existing > max_event_bytes_ || add > max_event_bytes_ - existing);
    }

    void fail_overflow()
    {
        overflowed_ = true;
        pending_line_.clear();
        current_ = SseEvent{};
        has_data_ = false;
    }

    bool process_line(const std::string &line)
    {
        if (line.empty())
        {
            dispatch();
            return true;
        }
        if (line.front() == ':')
            return true;

        const auto colon = line.find(':');
        const std::string field = colon == std::string::npos ? line : line.substr(0, colon);
        std::string value;
        if (colon != std::string::npos)
        {
            value = line.substr(colon + 1);
            if (!value.empty() && value.front() == ' ')
                value.erase(value.begin());
        }

        if (field == "event")
        {
            const std::size_t other_bytes = current_.data.size() + current_.id.size();
            if (exceeds_limit(other_bytes, value.size()))
            {
                fail_overflow();
                return false;
            }
            current_.event = std::move(value);
        }
        else if (field == "data")
        {
            const std::size_t extra = value.size() + (has_data_ ? 1U : 0U);
            if (exceeds_limit(current_event_bytes(), extra))
            {
                fail_overflow();
                return false;
            }
            if (has_data_)
                current_.data.push_back('\n');
            current_.data += value;
            has_data_ = true;
        }
        else if (field == "id" && value.find('\0') == std::string::npos)
        {
            const std::size_t other_bytes = current_.event.size() + current_.data.size();
            if (exceeds_limit(other_bytes, value.size()))
            {
                fail_overflow();
                return false;
            }
            current_.id = std::move(value);
        }
        return true;
    }

    void dispatch()
    {
        if (!has_data_)
        {
            current_.event.clear();
            return;
        }
        if (handler_)
            handler_(current_);
        current_.event.clear();
        current_.data.clear();
        has_data_ = false;
    }

    Handler handler_;
    std::size_t max_event_bytes_ = 32ULL * 1024ULL * 1024ULL;
    std::string pending_line_;
    bool saw_cr_ = false;
    SseEvent current_;
    bool has_data_ = false;
    bool overflowed_ = false;
};

} // namespace detail
} // namespace agent_sdk
