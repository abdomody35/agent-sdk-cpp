/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/config.hpp"
#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/content.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/sse.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/provider.hpp"

namespace agent_sdk
{
namespace detail
{

inline std::string cohere_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 5 && base.compare(base.size() - 5, 5, "/chat") == 0)
        return base + query;
    if (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v2") == 0)
        return join_url(base, "chat") + query;
    return join_url(base, "v2/chat") + query;
}

#if AGENT_SDK_HAS_MULTIMODAL
inline nlohmann::json cohere_content_blocks(const std::vector<ContentPart> &parts)
{
    nlohmann::json blocks = nlohmann::json::array();
    for (const auto &part : parts)
    {
        switch (part.type)
        {
        case ContentPartType::Text:
            blocks.push_back({{"type", "text"}, {"text", part.text}});
            break;
        case ContentPartType::ImageBytes:
            blocks.push_back({
                {"type", "image_url"},
                {"image_url", {{"url", "data:" + part.mime_type + ";base64," + part.data_base64}}}});
            break;
        case ContentPartType::ImageUrl:
            blocks.push_back({{"type", "image_url"}, {"image_url", {{"url", part.url}}}});
            break;
        case ContentPartType::AudioBytes:
        case ContentPartType::DocumentBytes:
        case ContentPartType::DocumentUrl:
        case ContentPartType::FileUri:
            blocks.push_back({{"type", "text"}, {"text", part.describe_text()}});
            break;
        }
    }
    return blocks;
}
#endif

inline nlohmann::json cohere_messages(const std::vector<nlohmann::json> &messages)
{
    nlohmann::json converted = nlohmann::json::array();
#if AGENT_SDK_HAS_MULTIMODAL
    std::vector<ContentPart> pending_tool_media;
    auto flush_tool_media = [&]()
    {
        if (pending_tool_media.empty())
            return;
        std::vector<ContentPart> companion;
        companion.reserve(pending_tool_media.size() + 1);
        companion.push_back(ContentPart::make_text("Attached media returned by tool call(s):"));
        for (auto &part : pending_tool_media)
            companion.push_back(std::move(part));
        pending_tool_media.clear();
        converted.push_back({{"role", "user"}, {"content", cohere_content_blocks(companion)}});
    };
#endif

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        nlohmann::json copy = message;
        const std::string role = json_string_or(copy, "role");
#if AGENT_SDK_HAS_MULTIMODAL
        if (role != "tool")
            flush_tool_media();
        if (role == "user" && copy.contains("content") && copy["content"].is_array())
        {
            const auto parts = content_parts_from_json(copy["content"]);
            if (!parts.empty())
                copy["content"] = cohere_content_blocks(parts);
        }
        else if (role == "tool")
        {
            auto media = extract_tool_media_parts(copy);
            for (auto &part : media)
                pending_tool_media.push_back(std::move(part));
        }
#endif
        copy.erase("content_parts");

        if (role == "assistant")
        {
            std::string cohere_thinking;
            if (copy.contains("thinking_blocks") && copy["thinking_blocks"].is_array())
            {
                for (const auto &block : copy["thinking_blocks"])
                {
                    if (!block.is_object())
                        continue;
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "cohere_tool_plan")
                    {
                        const std::string plan = json_string_or(block, "tool_plan");
                        if (!plan.empty())
                            copy["tool_plan"] = plan;
                    }
                    else if (block_type == "cohere_thinking")
                    {
                        cohere_thinking += json_string_or(block, "thinking");
                    }
                }
            }

            const bool has_tool_calls =
                copy.contains("tool_calls") && copy["tool_calls"].is_array() &&
                !copy["tool_calls"].empty();

            if (copy.contains("content") && copy["content"].is_null())
                copy.erase("content");

            if (has_tool_calls)
            {
                const std::string text = message_content_text(copy);
                if (!text.empty() && json_string_or(copy, "tool_plan").empty())
                    copy["tool_plan"] = text;
                copy.erase("content");
                if (!cohere_thinking.empty())
                {
                    copy["content"] = nlohmann::json::array(
                        {{{"type", "thinking"}, {"thinking", cohere_thinking}}});
                }
            }
            else if (!cohere_thinking.empty())
            {
                const std::string text = message_content_text(copy);
                nlohmann::json blocks = nlohmann::json::array();
                blocks.push_back({{"type", "thinking"}, {"thinking", cohere_thinking}});
                if (!text.empty())
                    blocks.push_back({{"type", "text"}, {"text", text}});
                copy["content"] = std::move(blocks);
            }
        }
        copy.erase("thinking_blocks");
        converted.push_back(std::move(copy));
    }
#if AGENT_SDK_HAS_MULTIMODAL
    flush_tool_media();
#endif
    return converted;
}

inline std::optional<std::string> cohere_tool_choice(const std::string &choice)
{
    if (choice == "none")
        return std::string("NONE");
    if (choice == "auto" || choice.empty())
        return std::nullopt;
    return std::string("REQUIRED");
}

class CohereAdapter : public ProviderAdapter
{
public:
    CohereAdapter(std::string model,
                  std::string api_key,
                  std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::COHERE; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = cohere_endpoint(base_url_);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = cohere_messages(messages);
        body["stream"] = true;

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        if (options.model.temperature)
            body["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            body["p"] = *options.model.top_p;
        if (options.model.max_tokens)
            body["max_tokens"] = *options.model.max_tokens;
        if (!options.model.stop.empty())
            body["stop_sequences"] = options.model.stop;
        if (options.model.tool_choice)
        {
            if (const auto mapped = cohere_tool_choice(*options.model.tool_choice))
            {
                if (*mapped != "REQUIRED" || body.contains("tools"))
                    body["tool_choice"] = *mapped;
            }
        }
        if (options.model.enable_thinking)
        {
            body["thinking"] = {
                {"type", *options.model.enable_thinking ? "enabled" : "disabled"}};
        }
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (options.model.response_format &&
            options.model.response_format->kind != structured::ResponseFormatKind::Text)
        {
            const auto &rf = *options.model.response_format;
            nlohmann::json rf_obj = {{"type", "json_object"}};
            if (rf.kind == structured::ResponseFormatKind::JsonSchema)
            {
                rf_obj["json_schema"] =
                    rf.strict ? structured::normalize_strict_object_schema(rf.schema)
                              : rf.schema;
            }
            body["response_format"] = std::move(rf_obj);
        }
#endif

        apply_extra_body(body, options.extra_body);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (run_options.response_format)
        {
            const auto &rf = *run_options.response_format;
            if (rf.kind == structured::ResponseFormatKind::Text)
            {
                body.erase("response_format");
            }
            else
            {
                nlohmann::json rf_obj = {{"type", "json_object"}};
                if (rf.kind == structured::ResponseFormatKind::JsonSchema)
                {
                    rf_obj["json_schema"] =
                        rf.strict ? structured::normalize_strict_object_schema(rf.schema)
                                  : rf.schema;
                }
                body["response_format"] = std::move(rf_obj);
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

class CohereStreamDecoder : public StreamDecoder
{
public:
    explicit CohereStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_([this](const std::string &payload) { handle_payload(payload); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        while (!tools_.empty())
            finalize_tool(tools_.begin()->first);
        if (!thinking_content_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "cohere_thinking"},
                {"thinking", thinking_content_}});
        }
        if (!tool_plan_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "cohere_tool_plan"},
                {"tool_plan", tool_plan_}});
        }
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string id;
        std::string name;
        std::string arguments;
    };

    void handle_payload(const std::string &payload)
    {
        if (payload == "[DONE]")
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Cohere stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        const std::string type = json_string_or(chunk, "type");
        if (type == "error" || (chunk.contains("error") && !chunk["error"].is_null()))
        {
            set_error(chunk);
            return;
        }

        if (type == "content-delta")
        {
            const auto *content = find_delta_content(chunk);
            if (!content)
                return;

            const std::string text = json_string_or(*content, "text");
            if (!text.empty())
            {
                turn_.text += text;
                if (callbacks_.on_text)
                    callbacks_.on_text(text);
            }

            const std::string thinking = json_string_or(*content, "thinking");
            if (!thinking.empty())
            {
                thinking_content_ += thinking;
                turn_.thinking += thinking;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(thinking);
            }
            return;
        }

        if (type == "tool-plan-delta")
        {
            if (chunk.contains("delta") && chunk["delta"].is_object() &&
                chunk["delta"].contains("message") && chunk["delta"]["message"].is_object())
            {
                const std::string plan = json_string_or(chunk["delta"]["message"], "tool_plan");
                if (!plan.empty())
                {
                    tool_plan_ += plan;
                    turn_.thinking += plan;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(plan);
                }
            }
            return;
        }

        if (type == "tool-call-start")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            const auto *tc = find_delta_tool_calls(chunk);
            if (!tc)
                return;

            auto &tool = tools_[index];
            const std::string id = json_string_or(*tc, "id");
            if (!id.empty())
                tool.id = id;
            if (tc->contains("function") && (*tc)["function"].is_object())
            {
                const auto &fn = (*tc)["function"];
                const std::string name = json_string_or(fn, "name");
                if (!name.empty())
                    tool.name = name;
                append_arguments(tool, fn);
            }
            return;
        }

        if (type == "tool-call-delta")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            const auto *tc = find_delta_tool_calls(chunk);
            if (!tc)
                return;

            if (tc->contains("function") && (*tc)["function"].is_object())
                append_arguments(tools_[index], (*tc)["function"]);
            return;
        }

        if (type == "tool-call-end")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            finalize_tool(index);
            return;
        }

        if (type == "message-end")
        {
            if (chunk.contains("delta") && chunk["delta"].is_object())
            {
                const auto &delta = chunk["delta"];
                const std::string finish = json_string_or(delta, "finish_reason");
                turn_.finish_reason = finish.empty() ? std::string("COMPLETE") : finish;

                if (delta.contains("usage") && delta["usage"].is_object())
                    parse_usage(delta["usage"]);
            }
            else
            {
                turn_.finish_reason = "COMPLETE";
            }
            return;
        }
    }

    static const nlohmann::json *find_delta_content(const nlohmann::json &chunk)
    {
        if (!chunk.contains("delta") || !chunk["delta"].is_object())
            return nullptr;
        const auto &delta = chunk["delta"];
        if (!delta.contains("message") || !delta["message"].is_object())
            return nullptr;
        const auto &msg = delta["message"];
        if (!msg.contains("content") || !msg["content"].is_object())
            return nullptr;
        return &msg["content"];
    }

    static const nlohmann::json *find_delta_tool_calls(const nlohmann::json &chunk)
    {
        if (!chunk.contains("delta") || !chunk["delta"].is_object())
            return nullptr;
        const auto &delta = chunk["delta"];
        if (!delta.contains("message") || !delta["message"].is_object())
            return nullptr;
        const auto &msg = delta["message"];
        if (!msg.contains("tool_calls") || !msg["tool_calls"].is_object())
            return nullptr;
        return &msg["tool_calls"];
    }

    static void append_arguments(AccumulatedTool &tool, const nlohmann::json &fn)
    {
        if (!fn.contains("arguments"))
            return;
        const auto &args = fn["arguments"];
        if (args.is_string())
            tool.arguments += args.get<std::string>();
        else if (!args.is_null())
            tool.arguments += safe_json_dump(args);
    }

    void finalize_tool(std::size_t index)
    {
        const auto it = tools_.find(index);
        if (it == tools_.end())
            return;

        AccumulatedTool tool = std::move(it->second);
        tools_.erase(it);
        if (tool.name.empty())
            return;

        ToolCall call;
        call.id = tool.id.empty() ? "cohere_call_" + std::to_string(index) : std::move(tool.id);
        call.name = std::move(tool.name);
        call.arguments = tool.arguments.empty() ? "{}" : std::move(tool.arguments);
        turn_.tool_calls.push_back(std::move(call));
    }

    void parse_usage(const nlohmann::json &usage)
    {
        const nlohmann::json *source = nullptr;
        if (usage.contains("tokens") && usage["tokens"].is_object())
            source = &usage["tokens"];
        else if (usage.contains("billed_units") && usage["billed_units"].is_object())
            source = &usage["billed_units"];

        if (!source)
            return;

        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(*source, "input_tokens", 0);
        parsed.completion_tokens = json_token_count_or(*source, "output_tokens", 0);
        parsed.total_tokens = saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
        turn_.usage = parsed;
    }

    void set_error(const nlohmann::json &chunk)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        if (chunk.contains("error") && chunk["error"].is_string())
        {
            error.message = chunk["error"].get<std::string>();
        }
        else if (chunk.contains("error") && chunk["error"].is_object())
        {
            error.message = json_string_or(chunk["error"], "message", "Cohere stream error");
            error.http_status = json_int_or(chunk["error"], "code", 0);
        }
        else
        {
            error.message = json_string_or(chunk, "message", "Cohere stream error");
            error.http_status = json_int_or(chunk, "code", 0);
        }

        if (error.http_status == 429)
        {
            error.code = ErrorCode::RateLimited;
            error.retryable = true;
        }
        turn_.error = std::move(error);
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::string thinking_content_;
    std::string tool_plan_;
};

inline std::unique_ptr<StreamDecoder> CohereAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<CohereStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk
