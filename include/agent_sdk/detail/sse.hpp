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

} // namespace detail
} // namespace agent_sdk
