/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_REALTIME

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/error.hpp"
#include "agent_sdk/options.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{
namespace realtime
{

enum class RealtimeProvider
{
    OpenAiRealtime,
    GeminiLive
};

inline const char *to_string(RealtimeProvider provider)
{
    switch (provider)
    {
    case RealtimeProvider::OpenAiRealtime:
        return "openai_realtime";
    case RealtimeProvider::GeminiLive:
        return "gemini_live";
    }
    return "openai_realtime";
}

inline RealtimeProvider realtime_provider_from_string(const std::string &name)
{
    const std::string lower = detail::to_lower_ascii(name);
    if (lower == "openai" || lower == "openai_realtime" || lower == "openai-realtime")
        return RealtimeProvider::OpenAiRealtime;
    if (lower == "gemini" || lower == "gemini_live" || lower == "gemini-live" || lower == "google")
        return RealtimeProvider::GeminiLive;
    throw std::invalid_argument("unknown realtime provider: " + name);
}

enum class AudioFormat
{
    Pcm16,
    G711Ulaw,
    G711Alaw
};

inline const char *to_string(AudioFormat fmt)
{
    switch (fmt)
    {
    case AudioFormat::Pcm16:
        return "pcm16";
    case AudioFormat::G711Ulaw:
        return "g711_ulaw";
    case AudioFormat::G711Alaw:
        return "g711_alaw";
    }
    return "pcm16";
}

enum class RealtimeEventType
{
    SessionCreated,
    SessionUpdated,
    InputSpeechStarted,
    InputSpeechStopped,
    InputAudioTranscript,
    TextDelta,
    TextDone,
    AudioDelta,
    AudioDone,
    AudioTranscriptDelta,
    AudioTranscriptDone,
    ToolCall,
    ResponseDone,
    UsageUpdate,
    Interrupted,
    Error,
    Closed,
    Raw
};

inline const char *to_string(RealtimeEventType type)
{
    switch (type)
    {
    case RealtimeEventType::SessionCreated:
        return "session_created";
    case RealtimeEventType::SessionUpdated:
        return "session_updated";
    case RealtimeEventType::InputSpeechStarted:
        return "input_speech_started";
    case RealtimeEventType::InputSpeechStopped:
        return "input_speech_stopped";
    case RealtimeEventType::InputAudioTranscript:
        return "input_audio_transcript";
    case RealtimeEventType::TextDelta:
        return "text_delta";
    case RealtimeEventType::TextDone:
        return "text_done";
    case RealtimeEventType::AudioDelta:
        return "audio_delta";
    case RealtimeEventType::AudioDone:
        return "audio_done";
    case RealtimeEventType::AudioTranscriptDelta:
        return "audio_transcript_delta";
    case RealtimeEventType::AudioTranscriptDone:
        return "audio_transcript_done";
    case RealtimeEventType::ToolCall:
        return "tool_call";
    case RealtimeEventType::ResponseDone:
        return "response_done";
    case RealtimeEventType::UsageUpdate:
        return "usage_update";
    case RealtimeEventType::Interrupted:
        return "interrupted";
    case RealtimeEventType::Error:
        return "error";
    case RealtimeEventType::Closed:
        return "closed";
    case RealtimeEventType::Raw:
        return "raw";
    }
    return "raw";
}

struct RealtimeEvent
{
    RealtimeEventType type = RealtimeEventType::Raw;
    std::string event_id;
    std::string response_id;
    std::string item_id;
    std::string text;
    std::string audio_bytes;
    std::string audio_mime_type;
    std::optional<agent_sdk::ToolCall> tool_call;
    bool tool_arguments_valid = true;
    std::string tool_parse_error;
    std::optional<agent_sdk::Usage> usage;
    std::optional<agent_sdk::Error> error;
    nlohmann::json raw = nlohmann::json::object();
};

struct RealtimeResult
{
    bool ok = false;
    std::optional<agent_sdk::Error> error;

    static RealtimeResult success()
    {
        RealtimeResult r;
        r.ok = true;
        return r;
    }

    static RealtimeResult failure(agent_sdk::Error err)
    {
        RealtimeResult r;
        r.ok = false;
        r.error = std::move(err);
        return r;
    }
};

struct RealtimeOptions
{
    RealtimeProvider provider = RealtimeProvider::OpenAiRealtime;
    std::string url;
    std::string model = "gpt-4o-realtime-preview";
    std::string api_key;
    std::string system_instructions;
    std::string voice;
    std::vector<std::string> modalities = {"text", "audio"};
    AudioFormat input_audio_format = AudioFormat::Pcm16;
    AudioFormat output_audio_format = AudioFormat::Pcm16;
    int input_audio_sample_rate = 24000;
    int output_audio_sample_rate = 24000;
    std::optional<double> temperature;
    std::optional<int> max_output_tokens;
    bool enable_input_transcription = true;
    std::string input_transcription_model = "whisper-1";
    bool auto_execute_tools = true;
    bool emit_raw_events = false;
    std::size_t max_event_queue_size = 1024;
    std::size_t max_frame_bytes = 16ULL * 1024ULL * 1024ULL;
    std::chrono::milliseconds read_poll_interval{250};
    HttpOptions http;
    std::map<std::string, std::string> extra_headers;
    nlohmann::json extra_session_config = nlohmann::json::object();

    void validate() const
    {
        if (model.empty())
            throw std::invalid_argument("realtime model must not be empty");
        if (input_audio_sample_rate <= 0)
            throw std::invalid_argument("realtime input_audio_sample_rate must be positive");
        if (output_audio_sample_rate <= 0)
            throw std::invalid_argument("realtime output_audio_sample_rate must be positive");
        if (temperature && (!std::isfinite(*temperature) || *temperature < 0.0 || *temperature > 2.0))
            throw std::invalid_argument("realtime temperature must be in [0.0, 2.0]");
        if (max_output_tokens && *max_output_tokens <= 0)
            throw std::invalid_argument("realtime max_output_tokens must be positive");
        if (max_event_queue_size == 0)
            throw std::invalid_argument("realtime max_event_queue_size must be positive");
        constexpr std::size_t kMaxWsFrameBytes = 16ULL * 1024ULL * 1024ULL;
        if (max_frame_bytes == 0 || max_frame_bytes > kMaxWsFrameBytes)
            throw std::invalid_argument("realtime max_frame_bytes must be in (0, 16MiB]");
        constexpr long long kMaxTimeoutMs = static_cast<long long>(std::numeric_limits<int>::max());
        if (read_poll_interval.count() <= 0 || read_poll_interval.count() > kMaxTimeoutMs)
            throw std::invalid_argument("realtime read_poll_interval is out of range");
        if (http.connect_timeout.count() <= 0 || http.connect_timeout.count() > kMaxTimeoutMs)
            throw std::invalid_argument("realtime connect_timeout is out of range");
        if (http.write_timeout.count() <= 0 || http.write_timeout.count() > kMaxTimeoutMs)
            throw std::invalid_argument("realtime write_timeout is out of range");
        if (!extra_session_config.is_object())
            throw std::invalid_argument("realtime extra_session_config must be a JSON object");
    }
};

} // namespace realtime
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_REALTIME
