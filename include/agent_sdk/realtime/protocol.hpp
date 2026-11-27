/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_REALTIME

#include <cctype>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/base64.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/realtime/transport.hpp"
#include "agent_sdk/realtime/types.hpp"
#include "agent_sdk/tool.hpp"

namespace agent_sdk
{
namespace realtime
{
namespace detail_realtime
{

inline std::string to_upper_ascii(const std::string &text)
{
    std::string out;
    out.reserve(text.size());
    for (const unsigned char uc : text)
        out.push_back(static_cast<char>(std::toupper(uc)));
    return out;
}

inline std::string default_realtime_url(const RealtimeOptions &options)
{
    if (!options.url.empty())
        return options.url;

    switch (options.provider)
    {
    case RealtimeProvider::OpenAiRealtime:
        return "wss://api.openai.com/v1/realtime?model=" + detail::url_encode(options.model);
    case RealtimeProvider::GeminiLive:
        return "wss://generativelanguage.googleapis.com/ws/"
               "google.ai.generativelanguage.v1beta.GenerativeService.BidiGenerateContent";
    }
    return {};
}

inline std::map<std::string, std::string> build_connect_headers(const RealtimeOptions &options)
{
    std::map<std::string, std::string> headers;
    switch (options.provider)
    {
    case RealtimeProvider::OpenAiRealtime:
        if (!options.api_key.empty())
            headers["Authorization"] = "Bearer " + options.api_key;
        headers["OpenAI-Beta"] = "realtime=v1";
        break;
    case RealtimeProvider::GeminiLive:
        if (!options.api_key.empty())
            headers["x-goog-api-key"] = options.api_key;
        break;
    }
    for (const auto &kv : options.extra_headers)
        headers[kv.first] = kv.second;
    return headers;
}

inline std::string audio_mime_for_format(AudioFormat fmt, int sample_rate)
{
    switch (fmt)
    {
    case AudioFormat::Pcm16:
        return "audio/pcm;rate=" + std::to_string(sample_rate > 0 ? sample_rate : 24000);
    case AudioFormat::G711Ulaw:
        return "audio/pcmu";
    case AudioFormat::G711Alaw:
        return "audio/pcma";
    }
    return "audio/pcm;rate=24000";
}

inline std::optional<nlohmann::json> unwrap_tool_parameters(
    const nlohmann::json &schema,
    bool omit_empty_for_gemini)
{
    nlohmann::json params = {
        {"type", "object"},
        {"properties", nlohmann::json::object()}};

    if (schema.is_object())
    {
        if (schema.contains("function") && schema["function"].is_object())
        {
            const auto &fn = schema["function"];
            if (fn.contains("parameters") && fn["parameters"].is_object())
                params = fn["parameters"];
        }
        else if (detail::to_lower_ascii(detail::json_string_or(schema, "type")) != "function")
        {
            params = schema;
        }
    }

    if (!params.contains("type"))
        params["type"] = "object";

    if (omit_empty_for_gemini)
    {
        const bool is_obj =
            detail::to_lower_ascii(detail::json_string_or(params, "type")) == "object";
        const bool empty_props =
            !params.contains("properties") ||
            (params["properties"].is_object() && params["properties"].empty());
        if (is_obj && empty_props)
            return std::nullopt;
    }

    return params;
}

inline nlohmann::json encode_session_init(
    const RealtimeOptions &options,
    const std::vector<std::shared_ptr<Tool>> &tools)
{
    if (options.provider == RealtimeProvider::OpenAiRealtime)
    {
        const std::string effective_voice =
            options.voice.empty() ? std::string("alloy") : options.voice;
        nlohmann::json session = {
            {"modalities", options.modalities},
            {"voice", effective_voice},
            {"input_audio_format", to_string(options.input_audio_format)},
            {"output_audio_format", to_string(options.output_audio_format)}};
        if (!options.system_instructions.empty())
            session["instructions"] = options.system_instructions;
        if (options.enable_input_transcription && !options.input_transcription_model.empty())
            session["input_audio_transcription"] = {{"model", options.input_transcription_model}};
        if (options.temperature)
            session["temperature"] = *options.temperature;
        if (options.max_output_tokens)
            session["max_response_output_tokens"] = *options.max_output_tokens;

        if (!tools.empty())
        {
            nlohmann::json decls = nlohmann::json::array();
            for (const auto &tool : tools)
            {
                if (!tool)
                    continue;
                const auto params = unwrap_tool_parameters(tool->getSchema(), false);
                decls.push_back({
                    {"type", "function"},
                    {"name", tool->getName()},
                    {"description", tool->getDescription()},
                    {"parameters", *params}});
            }
            if (!decls.empty())
                session["tools"] = std::move(decls);
        }

        if (options.extra_session_config.is_object() && !options.extra_session_config.empty())
            detail::merge_into(session, options.extra_session_config);

        return {{"type", "session.update"}, {"session", std::move(session)}};
    }

    // Gemini Live BidiGenerateContent setup payload
    const std::string clean_model =
        options.model.rfind("models/", 0) == 0 ? options.model : ("models/" + options.model);

    bool has_text = false;
    bool has_audio = false;
    std::vector<std::string> upper_modalities;
    for (const auto &m : options.modalities)
    {
        const std::string upper = to_upper_ascii(m);
        if (upper.empty())
            continue;
        if (upper == "TEXT")
            has_text = true;
        else if (upper == "AUDIO")
            has_audio = true;
        upper_modalities.push_back(upper);
    }

    nlohmann::json response_modalities = nlohmann::json::array();
    // Gemini Live rejects ["TEXT", "AUDIO"] together; audio + text sessions use ["AUDIO"] + outputAudioTranscription.
    if (has_text && has_audio)
        response_modalities.push_back("AUDIO");
    else
    {
        for (const auto &u : upper_modalities)
            response_modalities.push_back(u);
    }

    nlohmann::json gen_config = {{"responseModalities", std::move(response_modalities)}};
    if (has_audio && !options.voice.empty())
    {
        gen_config["speechConfig"] = {
            {"voiceConfig",
             {{"prebuiltVoiceConfig", {{"voiceName", options.voice}}}}}};
    }
    if (options.temperature)
        gen_config["temperature"] = *options.temperature;
    if (options.max_output_tokens)
        gen_config["maxOutputTokens"] = *options.max_output_tokens;

    nlohmann::json setup = {
        {"model", clean_model},
        {"generationConfig", std::move(gen_config)}};

    if (has_text && has_audio)
        setup["outputAudioTranscription"] = nlohmann::json::object();
    if (options.enable_input_transcription)
        setup["inputAudioTranscription"] = nlohmann::json::object();

    if (!options.system_instructions.empty())
    {
        setup["systemInstruction"] = {
            {"parts", nlohmann::json::array({{{"text", options.system_instructions}}})}};
    }

    if (!tools.empty())
    {
        nlohmann::json decls = nlohmann::json::array();
        for (const auto &tool : tools)
        {
            if (!tool)
                continue;
            nlohmann::json decl = {
                {"name", tool->getName()},
                {"description", tool->getDescription()}};
            if (const auto params = unwrap_tool_parameters(tool->getSchema(), true))
                decl["parameters"] = *params;
            decls.push_back(std::move(decl));
        }
        if (!decls.empty())
            setup["tools"] = nlohmann::json::array({{{"functionDeclarations", std::move(decls)}}});
    }

    if (options.extra_session_config.is_object() && !options.extra_session_config.empty())
        detail::merge_into(setup, options.extra_session_config);

    return {{"setup", std::move(setup)}};
}

inline std::vector<nlohmann::json> encode_text_turn(
    const RealtimeOptions &options,
    const std::string &text,
    bool trigger_response)
{
    if (options.provider == RealtimeProvider::OpenAiRealtime)
    {
        std::vector<nlohmann::json> frames;
        frames.push_back({
            {"type", "conversation.item.create"},
            {"item",
             {{"type", "message"},
              {"role", "user"},
              {"content", nlohmann::json::array({{{"type", "input_text"}, {"text", text}}})}}}});
        if (trigger_response)
            frames.push_back({{"type", "response.create"}});
        return frames;
    }

    return {{
        {"clientContent",
         {{"turns",
           nlohmann::json::array(
               {{{"role", "user"},
                 {"parts", nlohmann::json::array({{{"text", text}}})}}})},
          {"turnComplete", trigger_response}}}}};
}

inline nlohmann::json encode_audio_chunk(const RealtimeOptions &options, const std::string &pcm_bytes)
{
    const std::string b64 = detail::base64_encode(pcm_bytes);
    if (options.provider == RealtimeProvider::OpenAiRealtime)
    {
        return {{"type", "input_audio_buffer.append"}, {"audio", b64}};
    }

    return {
        {"realtimeInput",
         {{"mediaChunks",
           nlohmann::json::array({{
               {"mimeType",
                audio_mime_for_format(options.input_audio_format, options.input_audio_sample_rate)},
               {"data", b64}}})}}}};
}

inline std::vector<nlohmann::json> encode_commit_audio(
    const RealtimeOptions &options,
    bool trigger_response)
{
    std::vector<nlohmann::json> frames;
    if (options.provider == RealtimeProvider::OpenAiRealtime)
    {
        frames.push_back({{"type", "input_audio_buffer.commit"}});
        if (trigger_response)
            frames.push_back({{"type", "response.create"}});
        return frames;
    }

    if (trigger_response)
        frames.push_back({{"clientContent", {{"turnComplete", true}}}});
    return frames;
}

inline std::optional<nlohmann::json> encode_clear_audio(const RealtimeOptions &options)
{
    if (options.provider == RealtimeProvider::OpenAiRealtime)
        return nlohmann::json{{"type", "input_audio_buffer.clear"}};
    return std::nullopt;
}

inline nlohmann::json encode_video_frame(
    const RealtimeOptions &options,
    const std::string &image_bytes,
    const std::string &mime_type)
{
    const std::string clean_mime = mime_type.empty() ? std::string("image/jpeg") : mime_type;
    const std::string b64 = detail::base64_encode(image_bytes);
    if (options.provider == RealtimeProvider::OpenAiRealtime)
    {
        return {
            {"type", "conversation.item.create"},
            {"item",
             {{"type", "message"},
              {"role", "user"},
              {"content",
               nlohmann::json::array(
                   {{{"type", "input_image"},
                     {"image_url", "data:" + clean_mime + ";base64," + b64}}})}}}};
    }

    return {
        {"realtimeInput",
         {{"mediaChunks",
           nlohmann::json::array({{{"mimeType", clean_mime}, {"data", b64}}})}}}};
}

inline nlohmann::json make_gemini_function_response(
    const std::string &call_id,
    const std::string &tool_name,
    const nlohmann::json &result)
{
    const nlohmann::json response_obj =
        result.is_object() ? result : nlohmann::json{{"result", result}};
    return {
        {"id", call_id},
        {"name", tool_name},
        {"response", response_obj}};
}

inline nlohmann::json encode_gemini_tool_responses(
    const std::vector<nlohmann::json> &function_responses)
{
    return {{"toolResponse", {{"functionResponses", function_responses}}}};
}

inline std::vector<nlohmann::json> encode_tool_result(
    const RealtimeOptions &options,
    const std::string &call_id,
    const std::string &tool_name,
    const nlohmann::json &result,
    bool trigger_response)
{
    if (options.provider == RealtimeProvider::OpenAiRealtime)
    {
        std::vector<nlohmann::json> frames;
        frames.push_back({
            {"type", "conversation.item.create"},
            {"item",
             {{"type", "function_call_output"},
              {"call_id", call_id},
              {"output", result.is_string() ? result.get<std::string>() : detail::safe_json_dump(result)}}}});
        if (trigger_response)
            frames.push_back({{"type", "response.create"}});
        return frames;
    }

    return {encode_gemini_tool_responses(
        {make_gemini_function_response(call_id, tool_name, result)})};
}

inline std::optional<nlohmann::json> encode_cancel(const RealtimeOptions &options)
{
    if (options.provider == RealtimeProvider::OpenAiRealtime)
        return nlohmann::json{{"type", "response.cancel"}};
    return std::nullopt;
}

inline void decode_openai_message(
    const RealtimeOptions &options,
    const nlohmann::json &msg,
    std::vector<RealtimeEvent> &out,
    std::map<std::string, std::string> *item_tool_names = nullptr)
{
    const std::string type = detail::json_string_or(msg, "type");
    const std::string event_id = detail::json_string_or(msg, "event_id");
    const std::string response_id = detail::json_string_or(msg, "response_id");
    const std::string item_id = detail::json_string_or(msg, "item_id");

    auto make_base = [&](RealtimeEventType t) -> RealtimeEvent
    {
        RealtimeEvent ev;
        ev.type = t;
        ev.event_id = event_id;
        ev.response_id = response_id;
        ev.item_id = item_id;
        if (options.emit_raw_events)
            ev.raw = msg;
        return ev;
    };

    if (type == "session.created")
    {
        out.push_back(make_base(RealtimeEventType::SessionCreated));
        return;
    }
    if (type == "session.updated")
    {
        out.push_back(make_base(RealtimeEventType::SessionUpdated));
        return;
    }
    if (type == "input_audio_buffer.speech_started")
    {
        out.push_back(make_base(RealtimeEventType::InputSpeechStarted));
        return;
    }
    if (type == "input_audio_buffer.speech_stopped")
    {
        out.push_back(make_base(RealtimeEventType::InputSpeechStopped));
        return;
    }
    if (type == "conversation.item.input_audio_transcription.completed")
    {
        auto ev = make_base(RealtimeEventType::InputAudioTranscript);
        ev.text = detail::json_string_or(msg, "transcript");
        out.push_back(std::move(ev));
        return;
    }
    if (type == "response.text.delta" || type == "response.output_text.delta")
    {
        auto ev = make_base(RealtimeEventType::TextDelta);
        ev.text = detail::json_string_or(msg, "delta");
        out.push_back(std::move(ev));
        return;
    }
    if (type == "response.text.done" || type == "response.output_text.done")
    {
        auto ev = make_base(RealtimeEventType::TextDone);
        ev.text = detail::json_string_or(msg, "text");
        out.push_back(std::move(ev));
        return;
    }
    if (type == "response.audio.delta" || type == "response.output_audio.delta")
    {
        const std::string b64 = detail::json_string_or(msg, "delta");
        std::string bytes;
        if (!detail::base64_decode(b64, bytes))
        {
            auto err_ev = make_base(RealtimeEventType::Error);
            err_ev.error = make_error(ErrorCode::InvalidResponse, "Invalid base64 in OpenAI audio delta");
            out.push_back(std::move(err_ev));
            return;
        }
        auto ev = make_base(RealtimeEventType::AudioDelta);
        ev.audio_bytes = std::move(bytes);
        ev.audio_mime_type = audio_mime_for_format(
            options.output_audio_format, options.output_audio_sample_rate);
        out.push_back(std::move(ev));
        return;
    }
    if (type == "response.audio.done" || type == "response.output_audio.done")
    {
        out.push_back(make_base(RealtimeEventType::AudioDone));
        return;
    }
    if (type == "response.audio_transcript.delta" || type == "response.output_audio_transcript.delta")
    {
        auto ev = make_base(RealtimeEventType::AudioTranscriptDelta);
        ev.text = detail::json_string_or(msg, "delta");
        out.push_back(std::move(ev));
        return;
    }
    if (type == "response.audio_transcript.done" || type == "response.output_audio_transcript.done")
    {
        auto ev = make_base(RealtimeEventType::AudioTranscriptDone);
        ev.text = detail::json_string_or(msg, "transcript");
        out.push_back(std::move(ev));
        return;
    }
    if (type == "response.output_item.added" || type == "response.output_item.done")
    {
        if (item_tool_names && msg.contains("item") && msg["item"].is_object())
        {
            const auto &it = msg["item"];
            if (detail::json_string_or(it, "type") == "function_call")
            {
                const std::string name = detail::json_string_or(it, "name");
                const std::string iid = detail::json_string_or(it, "id");
                const std::string cid = detail::json_string_or(it, "call_id");
                if (!name.empty())
                {
                    if (!iid.empty())
                        (*item_tool_names)[iid] = name;
                    if (!cid.empty())
                        (*item_tool_names)[cid] = name;
                }
            }
        }
        if (options.emit_raw_events)
            out.push_back(make_base(RealtimeEventType::Raw));
        return;
    }
    if (type == "response.function_call_arguments.done")
    {
        agent_sdk::ToolCall tc;
        tc.id = detail::json_string_or(msg, "call_id", item_id);
        tc.name = detail::json_string_or(msg, "name");
        if (tc.name.empty() && item_tool_names)
        {
            auto it = !item_id.empty() ? item_tool_names->find(item_id) : item_tool_names->end();
            if (it == item_tool_names->end() && !tc.id.empty())
                it = item_tool_names->find(tc.id);
            if (it != item_tool_names->end())
                tc.name = it->second;
        }
        tc.arguments = detail::json_string_or(msg, "arguments");
        nlohmann::json parsed_args;
        std::string parse_err;
        const bool valid = detail::parse_json_object(tc.arguments, parsed_args, parse_err);

        auto ev = make_base(RealtimeEventType::ToolCall);
        ev.tool_call = std::move(tc);
        ev.tool_arguments_valid = valid;
        if (!valid)
            ev.tool_parse_error = std::move(parse_err);
        out.push_back(std::move(ev));
        return;
    }
    if (type == "response.done")
    {
        const auto resp_it = msg.find("response");
        if (resp_it != msg.end() && resp_it->is_object())
        {
            const std::string status = detail::json_string_or(*resp_it, "status");
            if (status == "cancelled")
                out.push_back(make_base(RealtimeEventType::Interrupted));
            else if (status == "failed")
            {
                std::string err_msg = "OpenAI realtime response failed";
                if (resp_it->contains("status_details") && (*resp_it)["status_details"].is_object())
                    err_msg = bounded_redacted_json((*resp_it)["status_details"]);
                auto err_ev = make_base(RealtimeEventType::Error);
                err_ev.error = make_error(ErrorCode::ServerError, "Realtime response failed", err_msg, true);
                out.push_back(std::move(err_ev));
            }
        }
        auto ev = make_base(RealtimeEventType::ResponseDone);
        if (resp_it != msg.end() && resp_it->is_object())
        {
            if (ev.response_id.empty())
                ev.response_id = detail::json_string_or(*resp_it, "id");
            if (resp_it->contains("usage") && (*resp_it)["usage"].is_object())
            {
                const auto &u = (*resp_it)["usage"];
                Usage usage;
                usage.prompt_tokens = detail::json_token_count_or(u, "input_tokens");
                usage.completion_tokens = detail::json_token_count_or(u, "output_tokens");
                usage.total_tokens = detail::json_token_count_or(
                    u,
                    "total_tokens",
                    detail::saturating_add_int(usage.prompt_tokens, usage.completion_tokens));
                ev.usage = usage;
            }
        }
        out.push_back(std::move(ev));
        return;
    }
    if (type == "error")
    {
        std::string err_msg = "OpenAI realtime error";
        std::string err_detail;
        const auto err_it = msg.find("error");
        if (err_it != msg.end() && err_it->is_object())
        {
            err_msg = detail::json_string_or(*err_it, "message", err_msg);
            err_detail = bounded_redacted_json(*err_it);
        }
        auto ev = make_base(RealtimeEventType::Error);
        ev.error = make_error(ErrorCode::ServerError, err_msg, err_detail);
        out.push_back(std::move(ev));
        return;
    }

    if (options.emit_raw_events)
    {
        RealtimeEvent ev;
        ev.type = RealtimeEventType::Raw;
        ev.event_id = event_id;
        ev.response_id = response_id;
        ev.item_id = item_id;
        ev.raw = msg;
        out.push_back(std::move(ev));
    }
}

inline void decode_gemini_message(const RealtimeOptions &options,
                                  const nlohmann::json &msg,
                                  std::vector<RealtimeEvent> &out)
{
    auto make_base = [&](RealtimeEventType t) -> RealtimeEvent
    {
        RealtimeEvent ev;
        ev.type = t;
        if (options.emit_raw_events)
            ev.raw = msg;
        return ev;
    };

    bool matched = false;

    if (msg.contains("error") && msg["error"].is_object())
    {
        matched = true;
        const auto &e = msg["error"];
        const std::string err_msg = detail::json_string_or(e, "message", "Gemini Live error");
        const int status = detail::json_int_or(e, "code", 0);
        const ErrorCode code = (status == 401 || status == 403) ? ErrorCode::AuthError
                                                                : ErrorCode::ServerError;
        auto ev = make_base(RealtimeEventType::Error);
        ev.error = make_error(code, err_msg, bounded_redacted_json(e), status >= 500, status);
        out.push_back(std::move(ev));
    }

    auto extract_usage = [&]() -> std::optional<Usage>
    {
        if (!msg.contains("usageMetadata") || !msg["usageMetadata"].is_object())
            return std::nullopt;
        const auto &u = msg["usageMetadata"];
        Usage usage;
        usage.prompt_tokens = detail::json_token_count_or(u, "promptTokenCount");
        usage.completion_tokens = detail::json_token_count_or(
            u, "responseTokenCount", detail::json_token_count_or(u, "candidatesTokenCount"));
        usage.total_tokens = detail::json_token_count_or(
            u,
            "totalTokenCount",
            detail::saturating_add_int(usage.prompt_tokens, usage.completion_tokens));
        return usage;
    };

    if (msg.contains("setupComplete"))
    {
        matched = true;
        out.push_back(make_base(RealtimeEventType::SessionUpdated));
    }

    bool emitted_turn_complete_with_usage = false;
    if (msg.contains("serverContent") && msg["serverContent"].is_object())
    {
        matched = true;
        const auto &sc = msg["serverContent"];
        if (detail::json_bool_or(sc, "interrupted", false))
            out.push_back(make_base(RealtimeEventType::Interrupted));

        if (sc.contains("inputTranscription") && sc["inputTranscription"].is_object())
        {
            const std::string txt = detail::json_string_or(sc["inputTranscription"], "text");
            if (!txt.empty())
            {
                auto ev = make_base(RealtimeEventType::InputAudioTranscript);
                ev.text = txt;
                out.push_back(std::move(ev));
            }
        }
        if (sc.contains("outputTranscription") && sc["outputTranscription"].is_object())
        {
            const std::string txt = detail::json_string_or(sc["outputTranscription"], "text");
            if (!txt.empty())
            {
                auto ev = make_base(RealtimeEventType::AudioTranscriptDelta);
                ev.text = txt;
                out.push_back(std::move(ev));
            }
        }

        if (sc.contains("modelTurn") && sc["modelTurn"].is_object() &&
            sc["modelTurn"].contains("parts") && msg["serverContent"]["modelTurn"]["parts"].is_array())
        {
            for (const auto &part : sc["modelTurn"]["parts"])
            {
                if (!part.is_object())
                    continue;
                if (part.contains("text") && part["text"].is_string())
                {
                    auto ev = make_base(RealtimeEventType::TextDelta);
                    ev.text = part["text"].get<std::string>();
                    out.push_back(std::move(ev));
                }
                if (part.contains("inlineData") && part["inlineData"].is_object())
                {
                    const auto &inl = part["inlineData"];
                    const std::string b64 = detail::json_string_or(inl, "data");
                    std::string bytes;
                    if (!detail::base64_decode(b64, bytes))
                    {
                        auto err_ev = make_base(RealtimeEventType::Error);
                        err_ev.error = make_error(
                            ErrorCode::InvalidResponse, "Invalid base64 in Gemini inlineData");
                        out.push_back(std::move(err_ev));
                    }
                    else
                    {
                        auto ev = make_base(RealtimeEventType::AudioDelta);
                        ev.audio_bytes = std::move(bytes);
                        ev.audio_mime_type = detail::json_string_or(
                            inl,
                            "mimeType",
                            audio_mime_for_format(
                                options.output_audio_format, options.output_audio_sample_rate));
                        out.push_back(std::move(ev));
                    }
                }
            }
        }

        if (detail::json_bool_or(sc, "turnComplete", false))
        {
            auto ev = make_base(RealtimeEventType::ResponseDone);
            ev.usage = extract_usage();
            if (ev.usage)
                emitted_turn_complete_with_usage = true;
            out.push_back(std::move(ev));
        }
    }

    if (!emitted_turn_complete_with_usage)
    {
        if (const auto usage = extract_usage())
        {
            matched = true;
            auto ev = make_base(RealtimeEventType::UsageUpdate);
            ev.usage = usage;
            out.push_back(std::move(ev));
        }
    }

    if (msg.contains("toolCall") && msg["toolCall"].is_object() &&
        msg["toolCall"].contains("functionCalls") && msg["toolCall"]["functionCalls"].is_array())
    {
        matched = true;
        for (const auto &fc : msg["toolCall"]["functionCalls"])
        {
            if (!fc.is_object())
                continue;
            agent_sdk::ToolCall tc;
            tc.id = detail::json_string_or(fc, "id");
            tc.name = detail::json_string_or(fc, "name");
            bool valid = true;
            std::string parse_err;
            if (fc.contains("args"))
            {
                if (fc["args"].is_object())
                {
                    tc.arguments = detail::safe_json_dump(fc["args"]);
                }
                else
                {
                    tc.arguments = detail::safe_json_dump(fc["args"]);
                    valid = false;
                    parse_err = "Gemini toolCall 'args' must be a JSON object";
                }
            }
            else
            {
                tc.arguments = "{}";
            }
            if (tc.id.empty())
                tc.id = tc.name;

            auto ev = make_base(RealtimeEventType::ToolCall);
            ev.tool_call = std::move(tc);
            ev.tool_arguments_valid = valid;
            ev.tool_parse_error = std::move(parse_err);
            out.push_back(std::move(ev));
        }
    }

    if (!matched && options.emit_raw_events)
    {
        RealtimeEvent ev;
        ev.type = RealtimeEventType::Raw;
        ev.raw = msg;
        out.push_back(std::move(ev));
    }
}

inline void decode_server_message(
    const RealtimeOptions &options,
    const nlohmann::json &msg,
    std::vector<RealtimeEvent> &out,
    std::map<std::string, std::string> *item_tool_names = nullptr)
{
    if (!msg.is_object())
    {
        RealtimeEvent err_ev;
        err_ev.type = RealtimeEventType::Error;
        err_ev.error = make_error(
            ErrorCode::InvalidResponse, "Realtime message must be a JSON object");
        out.push_back(std::move(err_ev));
        return;
    }

    switch (options.provider)
    {
    case RealtimeProvider::OpenAiRealtime:
        decode_openai_message(options, msg, out, item_tool_names);
        return;
    case RealtimeProvider::GeminiLive:
        decode_gemini_message(options, msg, out);
        return;
    }
}

} // namespace detail_realtime
} // namespace realtime
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_REALTIME
