/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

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
