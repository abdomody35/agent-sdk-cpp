/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/config.hpp"
#include "agent_sdk/detail/base64.hpp"
#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/content.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/line_buffer.hpp"
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/think_tag.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/provider.hpp"

namespace agent_sdk
{
namespace detail
{

inline std::string ollama_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 9 && base.compare(base.size() - 9, 9, "/api/chat") == 0)
        return base + query;
    return join_url(base, "api/chat") + query;
}

inline nlohmann::json ollama_messages(const std::vector<nlohmann::json> &messages)
{
    nlohmann::json converted = nlohmann::json::array();
    std::map<std::string, std::string> tool_call_names;
#if AGENT_SDK_HAS_MULTIMODAL
    std::vector<std::string> pending_tool_images;
    std::vector<std::string> pending_tool_notes;
    auto flush_tool_images = [&]()
    {
        if (pending_tool_images.empty() && pending_tool_notes.empty())
            return;
        std::string text = pending_tool_images.empty()
                               ? std::string("Attached attachments returned by tool call(s):")
                               : std::string("Attached image(s) returned by tool call(s):");
        for (const auto &note : pending_tool_notes)
        {
            text.push_back('\n');
            text += note;
        }
        nlohmann::json msg = {{"role", "user"}, {"content", std::move(text)}};
        if (!pending_tool_images.empty())
            msg["images"] = std::move(pending_tool_images);
        converted.push_back(std::move(msg));
        pending_tool_images.clear();
        pending_tool_notes.clear();
    };
#endif

    for (const auto &message : messages)
    {
        if (!message.is_object())
        {
#if AGENT_SDK_HAS_MULTIMODAL
            flush_tool_images();
#endif
            converted.push_back(message);
            continue;
        }

        nlohmann::json copy = message;
        copy.erase("thinking_blocks");
        const std::string role = json_string_or(copy, "role");
#if AGENT_SDK_HAS_MULTIMODAL
        if (role != "tool")
            flush_tool_images();
#endif
        if (role == "user")
        {
#if AGENT_SDK_HAS_MULTIMODAL
            if (copy.contains("content") && copy["content"].is_array())
            {
                const auto parts = content_parts_from_json(copy["content"]);
                if (!parts.empty())
                {
                    std::string text;
                    std::vector<std::string> images;
                    auto append_line = [&](const std::string &line)
                    {
                        if (line.empty())
                            return;
                        if (!text.empty())
                            text.push_back('\n');
                        text += line;
                    };
                    for (const auto &part : parts)
                    {
                        if (part.type == ContentPartType::ImageBytes)
                        {
                            images.push_back(part.data_base64);
                        }
                        else if (part.type == ContentPartType::ImageUrl)
                        {
                            std::string data_mime;
                            std::string data_b64;
                            if (parse_data_uri(part.url, data_mime, data_b64))
                                images.push_back(std::move(data_b64));
                            else
                                append_line(part.describe_text());
                        }
                        else
                        {
                            append_line(part.describe_text());
                        }
                    }
                    copy["content"] = std::move(text);
                    if (!images.empty())
                        copy["images"] = std::move(images);
                }
            }
#endif
        }
        else if (role == "assistant" &&
            copy.contains("tool_calls") && copy["tool_calls"].is_array())
        {
            for (auto &tool_call : copy["tool_calls"])
            {
                if (!tool_call.is_object() ||
                    !tool_call.contains("function") ||
                    !tool_call["function"].is_object())
                {
                    continue;
                }

                auto &function = tool_call["function"];
                const std::string call_id = json_string_or(tool_call, "id");
                const std::string call_name = json_string_or(function, "name");
                if (!call_id.empty() && !call_name.empty())
                    tool_call_names[call_id] = call_name;

                if (function.contains("arguments") && function["arguments"].is_string())
                {
                    nlohmann::json parsed;
                    std::string ignored;
                    if (parse_json_object(function["arguments"].get<std::string>(),
                                          parsed, ignored))
                    {
                        function["arguments"] = std::move(parsed);
                    }
                    else
                    {
                        function["arguments"] = nlohmann::json::object();
                    }
                }
            }
        }
        else if (role == "tool")
        {
#if AGENT_SDK_HAS_MULTIMODAL
            const auto media = extract_tool_media_parts(copy);
            for (const auto &part : media)
            {
                if (part.type == ContentPartType::ImageBytes)
                {
                    pending_tool_images.push_back(part.data_base64);
                }
                else if (part.type == ContentPartType::ImageUrl)
                {
                    std::string data_mime;
                    std::string data_b64;
                    if (parse_data_uri(part.url, data_mime, data_b64))
                        pending_tool_images.push_back(std::move(data_b64));
                    else
                        pending_tool_notes.push_back(part.describe_text());
                }
                else
                {
                    pending_tool_notes.push_back(part.describe_text());
                }
            }
#endif
            copy.erase("content_parts");
            if (json_string_or(copy, "tool_name").empty())
            {
                std::string tool_name;
                const std::string call_id = json_string_or(copy, "tool_call_id");
                if (!call_id.empty())
                {
                    const auto it = tool_call_names.find(call_id);
                    if (it != tool_call_names.end())
                        tool_name = it->second;
                }
                if (tool_name.empty())
                    tool_name = json_string_or(copy, "name");
                if (!tool_name.empty())
                    copy["tool_name"] = std::move(tool_name);
            }
        }
        converted.push_back(std::move(copy));
    }
#if AGENT_SDK_HAS_MULTIMODAL
    flush_tool_images();
#endif
    return converted;
}

class OllamaAdapter : public ProviderAdapter
{
public:
    OllamaAdapter(std::string model,
                  std::string api_key,
                  std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::OLLAMA; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = ollama_endpoint(base_url_);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = ollama_messages(messages);
        body["stream"] = true;

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        if (options.model.temperature)
            body["options"]["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            body["options"]["top_p"] = *options.model.top_p;
        if (options.model.max_tokens)
            body["options"]["num_predict"] = *options.model.max_tokens;
        if (options.model.stop.size() > 0)
            body["options"]["stop"] = options.model.stop;
        if (options.model.enable_thinking)
            body["think"] = *options.model.enable_thinking;
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (options.model.response_format &&
            options.model.response_format->kind != structured::ResponseFormatKind::Text)
        {
            const auto &rf = *options.model.response_format;
            if (rf.kind == structured::ResponseFormatKind::JsonObject)
            {
                body["format"] = "json";
            }
            else if (rf.kind == structured::ResponseFormatKind::JsonSchema)
            {
                body["format"] =
                    rf.strict ? structured::normalize_strict_object_schema(rf.schema)
                              : rf.schema;
            }
        }
#endif

        apply_extra_body(body, options.extra_body);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (run_options.response_format)
        {
            const auto &rf = *run_options.response_format;
            if (rf.kind == structured::ResponseFormatKind::Text)
            {
                body.erase("format");
            }
            else if (rf.kind == structured::ResponseFormatKind::JsonObject)
            {
                body["format"] = "json";
            }
            else if (rf.kind == structured::ResponseFormatKind::JsonSchema)
            {
                body["format"] =
                    rf.strict ? structured::normalize_strict_object_schema(rf.schema)
                              : rf.schema;
            }
        }
#endif
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
};

class OllamaStreamDecoder : public StreamDecoder
{
public:
    explicit OllamaStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks))
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        lines_.feed(data, size, [this](const std::string &line) { handle_line(line); });
    }

    ProviderTurn finish() override
    {
        lines_.flush([this](const std::string &line) { handle_line(line); });
        if (!turn_.error.has_value())
        {
            splitter_.flush([this](const std::string &text, bool thinking)
                            {
                                emit_text(text, thinking);
                            });
        }
        return std::move(turn_);
    }

private:
    void emit_text(const std::string &text, bool thinking)
    {
        if (text.empty())
            return;

        if (thinking)
        {
            turn_.thinking += text;
            if (callbacks_.on_thinking)
                callbacks_.on_thinking(text);
        }
        else
        {
            turn_.text += text;
            if (callbacks_.on_text)
                callbacks_.on_text(text);
        }
    }

    void handle_line(const std::string &line)
    {
        if (trim_copy(line).empty())
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(line);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Ollama stream line: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        if (chunk.contains("error") && !chunk["error"].is_null())
        {
            Error error;
            error.code = ErrorCode::InvalidResponse;
            if (chunk["error"].is_string())
                error.message = chunk["error"].get<std::string>();
            else
                error.message = "Ollama stream error";
            turn_.error = std::move(error);
            return;
        }

        if (chunk.contains("message") && chunk["message"].is_object())
        {
            const auto &message = chunk["message"];

            if (message.contains("content") && message["content"].is_string())
            {
                splitter_.feed(message["content"].get<std::string>(),
                               [this](const std::string &text, bool thinking)
                               {
                                   emit_text(text, thinking);
                               });
            }

            if (message.contains("thinking") && message["thinking"].is_string())
            {
                const std::string thinking = message["thinking"].get<std::string>();
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                {
                    if (!tool_call.is_object() || !tool_call.contains("function"))
                        continue;

                    const auto &function = tool_call["function"];
                    if (!function.is_object() || !function.contains("name") ||
                        !function["name"].is_string())
                    {
                        continue;
                    }

                    ToolCall call;
                    call.name = function["name"].get<std::string>();
                    if (call.name.empty())
                        continue;

                    call.id = json_string_or(tool_call, "id");
                    if (call.id.empty())
                    {
                        call.id = "ollama_" + call.name + "_" +
                                  std::to_string(turn_.tool_calls.size());
                    }

                    if (function.contains("arguments"))
                    {
                        const auto &arguments = function["arguments"];
                        if (arguments.is_string())
                            call.arguments = arguments.get<std::string>();
                        else if (!arguments.is_null())
                            call.arguments = safe_json_dump(arguments);
                    }
                    if (call.arguments.empty())
                        call.arguments = "{}";

                    turn_.tool_calls.push_back(std::move(call));
                }
            }
        }

        if (json_bool_or(chunk, "done", false))
        {
            const std::string done_reason = json_string_or(chunk, "done_reason");
            if (!done_reason.empty())
                turn_.finish_reason = done_reason;
            if (turn_.finish_reason.empty())
                turn_.finish_reason = "stop";

            Usage usage;
            usage.prompt_tokens = json_token_count_or(chunk, "prompt_eval_count", 0);
            usage.completion_tokens = json_token_count_or(chunk, "eval_count", 0);
            usage.total_tokens = saturating_add_int(usage.prompt_tokens, usage.completion_tokens);
            if (usage.total_tokens > 0)
                turn_.usage = usage;
        }
    }

    StreamCallbacks callbacks_;
    LineBuffer lines_;
    ThinkTagSplitter splitter_;
    ProviderTurn turn_;
};

inline std::unique_ptr<StreamDecoder> OllamaAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<OllamaStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk
