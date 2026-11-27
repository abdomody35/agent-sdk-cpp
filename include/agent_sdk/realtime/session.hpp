/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_REALTIME

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/realtime/protocol.hpp"
#include "agent_sdk/realtime/transport.hpp"
#include "agent_sdk/realtime/types.hpp"
#include "agent_sdk/tool.hpp"

namespace agent_sdk
{
namespace realtime
{

class RealtimeSession
{
public:
    using EventCallback = std::function<void(const RealtimeEvent &)>;

    explicit RealtimeSession(RealtimeOptions options = RealtimeOptions{},
                             std::vector<std::shared_ptr<Tool>> tools = {},
                             std::shared_ptr<WebSocketTransport> transport = nullptr)
        : impl_(std::make_shared<Impl>(
              std::move(options),
              std::move(tools),
              transport ? std::move(transport) : std::make_shared<HttplibWebSocketTransport>()))
    {
    }

    ~RealtimeSession()
    {
        if (impl_)
            impl_->close();
    }

    RealtimeSession(const RealtimeSession &) = delete;
    RealtimeSession &operator=(const RealtimeSession &) = delete;
    RealtimeSession(RealtimeSession &&) noexcept = default;

    RealtimeSession &operator=(RealtimeSession &&other) noexcept
    {
        if (this != &other)
        {
            if (impl_)
                impl_->close();
            impl_ = std::move(other.impl_);
        }
        return *this;
    }

    RealtimeResult connect() { return impl_->connect(); }
    void close() { impl_->close(); }
    bool is_connected() const { return impl_->is_connected(); }

    void on_event(EventCallback callback) { impl_->on_event(std::move(callback)); }

    std::optional<RealtimeEvent> next_event(
        std::chrono::milliseconds timeout = std::chrono::milliseconds(1000))
    {
        return impl_->next_event(timeout);
    }

    std::size_t dropped_events() const { return impl_->dropped_events(); }

    RealtimeResult send_text(const std::string &text, bool trigger_response = true)
    {
        return impl_->send_frames(
            detail_realtime::encode_text_turn(impl_->options(), text, trigger_response));
    }

    RealtimeResult send_audio(const void *data, std::size_t size)
    {
        if (size == 0 || data == nullptr)
            return RealtimeResult::success();
        return send_audio(std::string(static_cast<const char *>(data), size));
    }

    RealtimeResult send_audio(const std::string &pcm_bytes)
    {
        if (pcm_bytes.empty())
            return RealtimeResult::success();
        return send_raw(detail_realtime::encode_audio_chunk(impl_->options(), pcm_bytes));
    }

    RealtimeResult commit_audio(bool trigger_response = true)
    {
        return impl_->send_frames(
            detail_realtime::encode_commit_audio(impl_->options(), trigger_response));
    }

    RealtimeResult clear_audio()
    {
        const auto frame = detail_realtime::encode_clear_audio(impl_->options());
        if (!frame)
            return RealtimeResult::success();
        return send_raw(*frame);
    }

    RealtimeResult send_video_frame(const void *data,
                                    std::size_t size,
                                    const std::string &mime_type = "image/jpeg")
    {
        if (size == 0 || data == nullptr)
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::InvalidConfig, "video frame data must not be empty"));
        }
        return send_video_frame(std::string(static_cast<const char *>(data), size), mime_type);
    }

    RealtimeResult send_video_frame(const std::string &image_bytes,
                                    const std::string &mime_type = "image/jpeg")
    {
        if (image_bytes.empty())
        {
            return RealtimeResult::failure(detail_realtime::make_error(
                ErrorCode::InvalidConfig, "video frame data must not be empty"));
        }
        return send_raw(detail_realtime::encode_video_frame(
            impl_->options(), image_bytes, mime_type));
    }

    RealtimeResult send_tool_result(const std::string &call_id,
                                    const std::string &tool_name,
                                    const nlohmann::json &result,
                                    bool trigger_response = true)
    {
        return impl_->send_frames(detail_realtime::encode_tool_result(
            impl_->options(), call_id, tool_name, result, trigger_response));
    }

    RealtimeResult cancel_response()
    {
        const auto frame = detail_realtime::encode_cancel(impl_->options());
        if (!frame)
            return RealtimeResult::success();
        return send_raw(*frame);
    }

    RealtimeResult send_raw(const nlohmann::json &payload)
    {
        return impl_->send_json(payload);
    }

    const RealtimeOptions &options() const { return impl_->options(); }

private:
    struct Impl : public std::enable_shared_from_this<Impl>
    {
        Impl(RealtimeOptions opts,
             std::vector<std::shared_ptr<Tool>> tools_in,
             std::shared_ptr<WebSocketTransport> ws)
            : options_(std::move(opts)),
              transport_(std::move(ws))
        {
            options_.validate();
            tools_.add_all(tools_in);
            for (const auto &entry : tools_.all())
                tools_list_.push_back(entry.second);

            if (!options_.api_key.empty())
                detail::register_secret(options_.api_key);
            detail::register_header_secrets(options_.extra_headers);
        }

        ~Impl()
        {
            if (reader_thread_.joinable())
            {
                if (reader_thread_.get_id() == std::this_thread::get_id())
                    reader_thread_.detach();
                else
                    reader_thread_.join();
            }
        }

        RealtimeResult connect()
        {
            if (std::this_thread::get_id() == get_reader_id())
            {
                return RealtimeResult::failure(detail_realtime::make_error(
                    ErrorCode::InvalidConfig,
                    "cannot call connect() re-entrantly from on_event callback"));
            }

            std::lock_guard<std::mutex> lifecycle(lifecycle_mutex_);
            close_locked();

            const std::uint64_t next_gen = active_generation_.fetch_add(1) + 1;
            const std::string url = detail_realtime::default_realtime_url(options_);
            const auto headers = detail_realtime::build_connect_headers(options_);
            const RealtimeResult cr = transport_->connect(url, headers, options_);
            if (!cr.ok)
                return cr;

            const nlohmann::json init_frame =
                detail_realtime::encode_session_init(options_, tools_list_);

            {
                // Keep send_mutex_ held until init_frame lands on the wire so no media/text
                // frame from another thread can ever precede session setup.
                std::lock_guard<std::mutex> send_lock(send_mutex_);
                const RealtimeResult sr = transport_->send_text(detail::safe_json_dump(init_frame));
                if (!sr.ok)
                {
                    initialized_ = false;
                    transport_->close();
                    return sr;
                }
                initialized_ = true;
            }

            {
                std::lock_guard<std::mutex> qlock(queue_mutex_);
                stop_requested_ = false;
                closed_emitted_ = false;
                events_.clear();
            }

            auto self = shared_from_this();
            reader_thread_ = std::thread([self, next_gen]() { self->reader_loop(next_gen); });
            return RealtimeResult::success();
        }

        void close()
        {
            if (std::this_thread::get_id() == get_reader_id())
            {
                {
                    std::lock_guard<std::mutex> qlock(queue_mutex_);
                    stop_requested_ = true;
                }
                {
                    std::lock_guard<std::mutex> send_lock(send_mutex_);
                    initialized_ = false;
                }
                queue_cv_.notify_all();
                transport_->close();
                return;
            }

            std::lock_guard<std::mutex> lifecycle(lifecycle_mutex_);
            close_locked();
        }

        bool is_connected() const
        {
            std::lock_guard<std::mutex> qlock(queue_mutex_);
            return !stop_requested_ && transport_->is_open();
        }

        void on_event(EventCallback callback)
        {
            std::lock_guard<std::mutex> lock(callback_mutex_);
            callback_ = std::move(callback);
        }

        std::optional<RealtimeEvent> next_event(std::chrono::milliseconds timeout)
        {
            std::unique_lock<std::mutex> qlock(queue_mutex_);
            if (events_.empty() && timeout.count() > 0)
            {
                queue_cv_.wait_for(
                    qlock,
                    timeout,
                    [&]() { return !events_.empty() || stop_requested_ || closed_emitted_; });
            }
            if (events_.empty())
                return std::nullopt;
            RealtimeEvent ev = std::move(events_.front());
            events_.pop_front();
            return ev;
        }

        std::size_t dropped_events() const
        {
            return dropped_events_.load();
        }

        RealtimeResult send_json(const nlohmann::json &payload)
        {
            std::lock_guard<std::mutex> send_lock(send_mutex_);
            if (!initialized_ || !transport_->is_open())
            {
                return RealtimeResult::failure(detail_realtime::make_error(
                    ErrorCode::NetworkError, "Realtime session is not connected"));
            }
            return transport_->send_text(detail::safe_json_dump(payload));
        }

        RealtimeResult send_frames(const std::vector<nlohmann::json> &frames)
        {
            if (frames.empty())
                return RealtimeResult::success();
            std::lock_guard<std::mutex> send_lock(send_mutex_);
            if (!initialized_ || !transport_->is_open())
            {
                return RealtimeResult::failure(detail_realtime::make_error(
                    ErrorCode::NetworkError, "Realtime session is not connected"));
            }
            for (const auto &frame : frames)
            {
                const RealtimeResult r = transport_->send_text(detail::safe_json_dump(frame));
                if (!r.ok)
                    return r;
            }
            return RealtimeResult::success();
        }

        const RealtimeOptions &options() const { return options_; }

    private:
        std::thread::id get_reader_id() const
        {
            std::lock_guard<std::mutex> lock(reader_id_mutex_);
            return reader_thread_id_;
        }

        void set_reader_id(std::thread::id id)
        {
            std::lock_guard<std::mutex> lock(reader_id_mutex_);
            reader_thread_id_ = id;
        }

        void close_locked()
        {
            active_generation_.fetch_add(1);
            {
                std::lock_guard<std::mutex> qlock(queue_mutex_);
                stop_requested_ = true;
            }
            {
                std::lock_guard<std::mutex> send_lock(send_mutex_);
                initialized_ = false;
            }
            queue_cv_.notify_all();
            transport_->close();
            if (reader_thread_.joinable())
            {
                if (reader_thread_.get_id() == std::this_thread::get_id())
                    reader_thread_.detach();
                else
                    reader_thread_.join();
            }
            set_reader_id(std::thread::id{});
        }

        void emit_event(RealtimeEvent ev)
        {
            {
                std::lock_guard<std::mutex> qlock(queue_mutex_);
                if (events_.size() >= options_.max_event_queue_size)
                {
                    events_.pop_front();
                    dropped_events_.fetch_add(1);
                }
                events_.push_back(ev);
            }
            queue_cv_.notify_all();

            EventCallback cb;
            {
                std::lock_guard<std::mutex> cblock(callback_mutex_);
                cb = callback_;
            }
            if (cb)
            {
                try
                {
                    cb(ev);
                }
                catch (const std::exception &e)
                {
                    logf(LogLevel::Warning, "realtime on_event callback threw: {}", e.what());
                }
                catch (...)
                {
                    logf(LogLevel::Warning, "realtime on_event callback threw unknown exception");
                }
            }
        }

        void emit_closed_once()
        {
            bool should_emit = false;
            {
                std::lock_guard<std::mutex> qlock(queue_mutex_);
                if (!closed_emitted_)
                {
                    closed_emitted_ = true;
                    should_emit = true;
                }
            }
            if (should_emit)
            {
                RealtimeEvent closed_ev;
                closed_ev.type = RealtimeEventType::Closed;
                emit_event(std::move(closed_ev));
            }
            queue_cv_.notify_all();
        }

        nlohmann::json execute_tool_locally(const agent_sdk::ToolCall &call,
                                            bool args_valid,
                                            const std::string &args_error,
                                            bool &out_is_terminal)
        {
            out_is_terminal = false;
            if (!args_valid)
            {
                RealtimeEvent err_ev;
                err_ev.type = RealtimeEventType::Error;
                err_ev.error = detail_realtime::make_error(
                    ErrorCode::InvalidToolArguments,
                    "Malformed tool call arguments for '" + call.name + "'",
                    args_error);
                emit_event(std::move(err_ev));
                return {
                    {"ok", false},
                    {"error",
                     detail_realtime::sanitize_tool_error("Invalid tool arguments: " + args_error)}};
            }

            const std::shared_ptr<Tool> tool = tools_.find(call.name);
            if (!tool)
            {
                RealtimeEvent err_ev;
                err_ev.type = RealtimeEventType::Error;
                err_ev.error = detail_realtime::make_error(
                    ErrorCode::UnknownTool, "Unknown realtime tool: " + call.name);
                emit_event(std::move(err_ev));
                return {
                    {"ok", false},
                    {"error", detail_realtime::sanitize_tool_error("unknown tool: " + call.name)}};
            }

            nlohmann::json parsed_args = nlohmann::json::object();
            std::string parse_err;
            if (!detail::parse_json_object(call.arguments, parsed_args, parse_err))
            {
                RealtimeEvent err_ev;
                err_ev.type = RealtimeEventType::Error;
                err_ev.error = detail_realtime::make_error(
                    ErrorCode::InvalidToolArguments,
                    "Tool arguments must be a JSON object",
                    parse_err);
                emit_event(std::move(err_ev));
                return {
                    {"ok", false},
                    {"error", detail_realtime::sanitize_tool_error(parse_err)}};
            }

            nlohmann::json tool_out;
            try
            {
                tool_out = tool->execute(parsed_args);
                out_is_terminal = tool->isTerminalResult(tool_out);
            }
            catch (const std::exception &e)
            {
                tool_out = {{"ok", false}, {"error", detail_realtime::sanitize_tool_error(e.what())}};
            }
            catch (...)
            {
                tool_out = {{"ok", false}, {"error", "tool threw unknown exception"}};
            }
            return tool_out;
        }

        void reader_loop(std::uint64_t generation)
        {
            set_reader_id(std::this_thread::get_id());
            std::map<std::string, std::string> item_tool_names;
            bool pending_openai_tool_outputs = false;
            bool pending_openai_terminal_done = false;

            auto is_stopped = [&]() -> bool
            {
                if (generation != active_generation_.load())
                    return true;
                std::lock_guard<std::mutex> qlock(queue_mutex_);
                return stop_requested_;
            };

            for (;;)
            {
                if (is_stopped())
                    break;

                const WsReadResult rr = transport_->read();
                if (generation != active_generation_.load())
                    return;
                if (rr.status == WsReadStatus::Timeout)
                    continue;
                if (rr.status == WsReadStatus::Closed)
                    break;
                if (rr.status == WsReadStatus::Error)
                {
                    RealtimeEvent ev;
                    ev.type = RealtimeEventType::Error;
                    ev.error = detail_realtime::make_error(
                        ErrorCode::NetworkError,
                        rr.error_message.empty() ? std::string("Realtime WebSocket read error")
                                                 : rr.error_message);
                    emit_event(std::move(ev));
                    break;
                }

                if (rr.payload.size() > options_.max_frame_bytes)
                {
                    RealtimeEvent ev;
                    ev.type = RealtimeEventType::Error;
                    ev.error = detail_realtime::make_error(
                        ErrorCode::InvalidResponse,
                        "Realtime WebSocket frame exceeds max_frame_bytes limit");
                    emit_event(std::move(ev));
                    transport_->close();
                    break;
                }

                nlohmann::json parsed;
                try
                {
                    parsed = nlohmann::json::parse(rr.payload);
                }
                catch (const std::exception &e)
                {
                    RealtimeEvent ev;
                    ev.type = RealtimeEventType::Error;
                    ev.error = detail_realtime::make_error(
                        ErrorCode::InvalidResponse,
                        "Invalid JSON frame from realtime server",
                        e.what());
                    emit_event(std::move(ev));
                    continue;
                }

                std::vector<RealtimeEvent> decoded;
                detail_realtime::decode_server_message(options_, parsed, decoded, &item_tool_names);

                struct PendingCall
                {
                    agent_sdk::ToolCall call;
                    bool valid = true;
                    std::string parse_err;
                };
                std::vector<PendingCall> gemini_batch;
                bool saw_openai_done = false;

                for (auto &ev : decoded)
                {
                    const auto tc_copy = ev.tool_call;
                    const bool args_valid = ev.tool_arguments_valid;
                    const std::string parse_err = ev.tool_parse_error;
                    const bool is_tc = (ev.type == RealtimeEventType::ToolCall && tc_copy.has_value());
                    if (options_.provider == RealtimeProvider::OpenAiRealtime &&
                        ev.type == RealtimeEventType::ResponseDone)
                    {
                        saw_openai_done = true;
                    }
                    emit_event(std::move(ev));

                    if (is_tc && options_.auto_execute_tools && !is_stopped())
                    {
                        if (options_.provider == RealtimeProvider::OpenAiRealtime)
                        {
                            bool is_term = false;
                            const nlohmann::json tool_out =
                                execute_tool_locally(*tc_copy, args_valid, parse_err, is_term);
                            if (generation != active_generation_.load())
                                return;
                            (void)send_frames(detail_realtime::encode_tool_result(
                                options_, tc_copy->id, tc_copy->name, tool_out, false));
                            pending_openai_tool_outputs = true;
                            if (is_term)
                                pending_openai_terminal_done = true;
                        }
                        else
                        {
                            gemini_batch.push_back({*tc_copy, args_valid, parse_err});
                        }
                    }
                }

                if (!gemini_batch.empty() && !is_stopped())
                {
                    std::vector<nlohmann::json> responses;
                    responses.reserve(gemini_batch.size());
                    for (const auto &pc : gemini_batch)
                    {
                        bool is_term = false;
                        const nlohmann::json tool_out =
                            execute_tool_locally(pc.call, pc.valid, pc.parse_err, is_term);
                        if (generation != active_generation_.load())
                            return;
                        responses.push_back(detail_realtime::make_gemini_function_response(
                            pc.call.id, pc.call.name, tool_out));
                    }
                    (void)send_json(detail_realtime::encode_gemini_tool_responses(responses));
                }

                if (saw_openai_done)
                {
                    if (pending_openai_tool_outputs && !pending_openai_terminal_done && !is_stopped())
                        (void)send_json(nlohmann::json{{"type", "response.create"}});
                    pending_openai_tool_outputs = false;
                    pending_openai_terminal_done = false;
                    item_tool_names.clear();
                }
            }

            if (generation == active_generation_.load())
                emit_closed_once();
        }

        RealtimeOptions options_;
        ToolRegistry tools_;
        std::vector<std::shared_ptr<Tool>> tools_list_;
        std::shared_ptr<WebSocketTransport> transport_;

        mutable std::mutex lifecycle_mutex_;
        std::mutex send_mutex_;
        bool initialized_ = false;
        mutable std::mutex callback_mutex_;
        EventCallback callback_;

        mutable std::mutex queue_mutex_;
        std::condition_variable queue_cv_;
        std::deque<RealtimeEvent> events_;
        std::atomic<std::size_t> dropped_events_{0};
        bool stop_requested_ = false;
        bool closed_emitted_ = false;

        std::atomic<std::uint64_t> active_generation_{0};
        std::thread reader_thread_;
        mutable std::mutex reader_id_mutex_;
        std::thread::id reader_thread_id_;
    };

    std::shared_ptr<Impl> impl_;
};

} // namespace realtime
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_REALTIME
