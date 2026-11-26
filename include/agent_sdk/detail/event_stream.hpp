/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>

#include "agent_sdk/detail/crypto.hpp"

namespace agent_sdk
{
namespace detail
{

struct EventStreamFrame
{
    std::map<std::string, std::string> headers;
    std::string payload;
};

/**
 * Incremental decoder for AWS `application/vnd.amazon.eventstream` binary framing.
 *
 * Verifies prelude and trailing CRC-32 checksums on every frame, enforces a
 * bounded frame size, and reports framing/CRC errors via `on_error`.
 */
class AwsEventStreamParser
{
public:
    using FrameHandler = std::function<void(const EventStreamFrame &)>;
    using ErrorHandler = std::function<void(const std::string &)>;

    AwsEventStreamParser(FrameHandler on_frame, ErrorHandler on_error)
        : on_frame_(std::move(on_frame)),
          on_error_(std::move(on_error))
    {
    }

    void feed(const char *data, std::size_t size)
    {
        if (failed_ || size == 0 || data == nullptr)
            return;

        buffer_.append(data, size);
        parse_available();
    }

    void flush()
    {
        if (failed_)
            return;

        parse_available();
        if (!failed_ && !buffer_.empty())
            fail("truncated AWS EventStream frame");
    }

    bool failed() const { return failed_; }

private:
    static constexpr std::uint32_t kMaxFrameBytes = 16u * 1024u * 1024u;

    static std::uint32_t read_u32_be(const std::uint8_t *p)
    {
        return (static_cast<std::uint32_t>(p[0]) << 24) |
               (static_cast<std::uint32_t>(p[1]) << 16) |
               (static_cast<std::uint32_t>(p[2]) << 8) |
               static_cast<std::uint32_t>(p[3]);
    }

    static std::uint16_t read_u16_be(const std::uint8_t *p)
    {
        return static_cast<std::uint16_t>(
            (static_cast<std::uint16_t>(p[0]) << 8) |
            static_cast<std::uint16_t>(p[1]));
    }

    void fail(const std::string &message)
    {
        if (failed_)
            return;
        failed_ = true;
        buffer_.clear();
        if (on_error_)
            on_error_(message);
    }

    bool parse_headers(const std::uint8_t *bytes,
                       std::size_t length,
                       std::map<std::string, std::string> &out)
    {
        std::size_t pos = 0;
        while (pos < length)
        {
            const std::size_t name_len = bytes[pos++];
            if (name_len == 0 || pos + name_len + 1 > length)
                return false;

            const std::string name(reinterpret_cast<const char *>(bytes + pos), name_len);
            pos += name_len;

            const std::uint8_t value_type = bytes[pos++];
            switch (value_type)
            {
            case 0: // bool_true
                out[name] = "true";
                break;
            case 1: // bool_false
                out[name] = "false";
                break;
            case 2: // byte
                if (pos + 1 > length)
                    return false;
                pos += 1;
                break;
            case 3: // short
                if (pos + 2 > length)
                    return false;
                pos += 2;
                break;
            case 4: // int
                if (pos + 4 > length)
                    return false;
                pos += 4;
                break;
            case 5: // long
            case 8: // timestamp
                if (pos + 8 > length)
                    return false;
                pos += 8;
                break;
            case 6: // bytes
            case 7: // string
            {
                if (pos + 2 > length)
                    return false;
                const std::size_t value_len = read_u16_be(bytes + pos);
                pos += 2;
                if (pos + value_len > length)
                    return false;
                out[name] = std::string(reinterpret_cast<const char *>(bytes + pos), value_len);
                pos += value_len;
                break;
            }
            case 9: // uuid
                if (pos + 16 > length)
                    return false;
                pos += 16;
                break;
            default:
                return false;
            }
        }
        return true;
    }

    void parse_available()
    {
        std::size_t consumed = 0;
        while (!failed_ && buffer_.size() - consumed >= 12)
        {
            const auto *frame =
                reinterpret_cast<const std::uint8_t *>(buffer_.data() + consumed);
            const std::uint32_t total_length = read_u32_be(frame);
            const std::uint32_t headers_length = read_u32_be(frame + 4);
            const std::uint32_t expected_prelude_crc = read_u32_be(frame + 8);

            if (total_length < 16 || total_length > kMaxFrameBytes)
            {
                fail("invalid AWS EventStream frame length");
                return;
            }
            if (headers_length > total_length - 16)
            {
                fail("invalid AWS EventStream headers length");
                return;
            }

            const std::uint32_t actual_prelude_crc = crc32(frame, 8);
            if (actual_prelude_crc != expected_prelude_crc)
            {
                fail("AWS EventStream prelude CRC mismatch");
                return;
            }

            if (buffer_.size() - consumed < total_length)
                break;

            const std::uint32_t expected_message_crc = read_u32_be(frame + total_length - 4);
            const std::uint32_t actual_message_crc = crc32(frame, total_length - 4);
            if (actual_message_crc != expected_message_crc)
            {
                fail("AWS EventStream message CRC mismatch");
                return;
            }

            EventStreamFrame parsed;
            if (!parse_headers(frame + 12, headers_length, parsed.headers))
            {
                fail("malformed AWS EventStream headers");
                return;
            }

            const std::size_t payload_offset = 12 + headers_length;
            const std::size_t payload_length = total_length - 16 - headers_length;
            if (payload_length > 0)
            {
                parsed.payload.assign(
                    reinterpret_cast<const char *>(frame + payload_offset),
                    payload_length);
            }

            consumed += total_length;
            if (on_frame_)
                on_frame_(parsed);
        }

        if (!failed_ && consumed > 0)
            buffer_.erase(0, consumed);
    }

    FrameHandler on_frame_;
    ErrorHandler on_error_;
    std::string buffer_;
    bool failed_ = false;
};

} // namespace detail
} // namespace agent_sdk
