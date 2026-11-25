/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstddef>
#include <functional>
#include <string>

namespace agent_sdk
{
namespace detail
{

/**
 * Splits a text stream into visible text and ` thinking ... </think>` blocks.
 *
 * Tags may be split across arbitrary chunk boundaries. The splitter keeps only
 * the shortest suffix that could be a tag prefix, so memory stays bounded.
 */
class ThinkTagSplitter
{
public:
    using Emit = std::function<void(const std::string &, bool thinking)>;

    void feed(const std::string &text, const Emit &emit)
    {
        buffer_ += text;
        process(emit, false);
    }

    void flush(const Emit &emit)
    {
        process(emit, true);
    }

    bool thinking() const { return thinking_; }

private:
    static constexpr const char *kOpen = "<think>";
    static constexpr const char *kClose = "</think>";

    static std::size_t longest_suffix_prefix(const std::string &text, const char *tag)
    {
        const std::size_t tag_len = std::char_traits<char>::length(tag);
        const std::size_t limit = text.size() < tag_len ? text.size() : tag_len;
        for (std::size_t len = limit; len > 0; --len)
        {
            if (text.compare(text.size() - len, len, tag, len) == 0)
                return len;
        }
        return 0;
    }

    void process(const Emit &emit, bool flush)
    {
        std::size_t pos = 0;

        while (pos < buffer_.size())
        {
            if (!thinking_)
            {
                const auto open = buffer_.find(kOpen, pos);
                if (open != std::string::npos)
                {
                    if (open > pos)
                        emit(buffer_.substr(pos, open - pos), false);
                    thinking_ = true;
                    pos = open + std::char_traits<char>::length(kOpen);
                    continue;
                }

                std::size_t emit_end = buffer_.size();
                if (!flush)
                    emit_end -= longest_suffix_prefix(buffer_, kOpen);

                if (emit_end > pos)
                    emit(buffer_.substr(pos, emit_end - pos), false);

                buffer_.erase(0, emit_end);
                return;
            }

            const auto close = buffer_.find(kClose, pos);
            if (close != std::string::npos)
            {
                if (close > pos)
                    emit(buffer_.substr(pos, close - pos), true);
                thinking_ = false;
                pos = close + std::char_traits<char>::length(kClose);
                continue;
            }

            std::size_t emit_end = buffer_.size();
            if (!flush)
                emit_end -= longest_suffix_prefix(buffer_, kClose);

            if (emit_end > pos)
                emit(buffer_.substr(pos, emit_end - pos), true);

            buffer_.erase(0, emit_end);
            return;
        }

        buffer_.clear();
    }

    std::string buffer_;
    bool thinking_ = false;
};

} // namespace detail
} // namespace agent_sdk
