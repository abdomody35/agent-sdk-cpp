/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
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
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/sse.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/provider.hpp"

namespace agent_sdk
{
namespace detail
{

inline std::string anthropic_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 12 && base.compare(base.size() - 12, 12, "/v1/messages") == 0)
        return base + query;
    if (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0)
        return join_url(base, "messages") + query;
    return join_url(base, "v1/messages") + query;
}

inline nlohmann::json anthropic_text_block(const std::string &text)
{
    return {{"type", "text"}, {"text", text}};
}

inline nlohmann::json anthropic_tool_use_block(const nlohmann::json &tool_call)
{
    const auto &function = tool_call.contains("function") && tool_call["function"].is_object()
                               ? tool_call["function"]
                               : nlohmann::json::object();

    nlohmann::json input = nlohmann::json::object();
    if (function.contains("arguments"))
    {
        const auto &arguments = function["arguments"];
        if (arguments.is_string())
        {
            std::string ignored;
            nlohmann::json parsed;
            if (parse_json_object(arguments.get<std::string>(), parsed, ignored))
                input = std::move(parsed);
        }
        else if (arguments.is_object())
        {
            input = arguments;
        }
    }

    std::string id = json_string_or(tool_call, "id");
    if (id.empty())
        id = "tool_call";

    return {
        {"type", "tool_use"},
        {"id", std::move(id)},
        {"name", json_string_or(function, "name")},
        {"input", std::move(input)}};
}

#if AGENT_SDK_HAS_MULTIMODAL
inline std::string normalize_anthropic_image_mime(const std::string &mime)
{
    std::string clean = normalize_mime_type(mime);
    if (clean == "image/jpg")
        clean = "image/jpeg";
    if (clean == "image/jpeg" || clean == "image/png" ||
        clean == "image/gif" || clean == "image/webp")
    {
        return clean;
    }
    return {};
}

inline nlohmann::json anthropic_document_from_base64(const std::string &mime,
                                                     const std::string &b64,
                                                     const ContentPart &part)
{
    const std::string clean = normalize_mime_type(mime);
    if (clean == "application/pdf")
    {
        nlohmann::json doc = {
            {"type", "document"},
            {"source",
             {{"type", "base64"},
              {"media_type", "application/pdf"},
              {"data", b64}}}};
        if (!part.filename.empty())
            doc["title"] = part.filename;
        return doc;
    }
    if (clean == "text/plain")
    {
        std::string decoded;
        if (base64_decode(b64, decoded) && !decoded.empty())
        {
            nlohmann::json doc = {
                {"type", "document"},
                {"source",
                 {{"type", "text"},
                  {"media_type", "text/plain"},
                  {"data", std::move(decoded)}}}};
            if (!part.filename.empty())
                doc["title"] = part.filename;
            return doc;
        }
    }
    return anthropic_text_block(part.describe_text());
}

inline nlohmann::json anthropic_content_blocks(const std::vector<ContentPart> &parts)
{
    nlohmann::json blocks = nlohmann::json::array();
    for (const auto &part : parts)
    {
        switch (part.type)
        {
        case ContentPartType::Text:
            if (!part.text.empty())
                blocks.push_back(anthropic_text_block(part.text));
            break;
        case ContentPartType::ImageBytes:
        {
            const std::string media = normalize_anthropic_image_mime(part.mime_type);
            if (!media.empty())
            {
                blocks.push_back({
                    {"type", "image"},
                    {"source",
                     {{"type", "base64"},
                      {"media_type", media},
                      {"data", part.data_base64}}}});
            }
            else
            {
                blocks.push_back(anthropic_text_block(part.describe_text()));
            }
            break;
        }
        case ContentPartType::ImageUrl:
        {
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                const std::string media = normalize_anthropic_image_mime(data_mime);
                if (!media.empty())
                {
                    blocks.push_back({
                        {"type", "image"},
                        {"source",
                         {{"type", "base64"},
                          {"media_type", media},
                          {"data", data_b64}}}});
                }
                else
                {
                    blocks.push_back(anthropic_text_block(part.describe_text()));
                }
            }
            else
            {
                blocks.push_back({
                    {"type", "image"},
                    {"source", {{"type", "url"}, {"url", part.url}}}});
            }
            break;
        }
        case ContentPartType::DocumentBytes:
            blocks.push_back(
                anthropic_document_from_base64(part.mime_type, part.data_base64, part));
            break;
        case ContentPartType::DocumentUrl:
        {
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                blocks.push_back(anthropic_document_from_base64(data_mime, data_b64, part));
            }
            else
            {
                nlohmann::json doc = {
                    {"type", "document"},
                    {"source", {{"type", "url"}, {"url", part.url}}}};
                if (!part.filename.empty())
                    doc["title"] = part.filename;
                blocks.push_back(std::move(doc));
            }
            break;
        }
        case ContentPartType::AudioBytes:
        case ContentPartType::FileUri:
            blocks.push_back(anthropic_text_block(part.describe_text()));
            break;
        }
    }
    return blocks;
}
#endif

inline nlohmann::json anthropic_tool_result_block(const nlohmann::json &message)
{
    std::string id = json_string_or(message, "tool_call_id");
    if (id.empty())
        id = "tool_call";

#if AGENT_SDK_HAS_MULTIMODAL
    const auto media = extract_tool_media_parts(message);
    if (!media.empty())
    {
        nlohmann::json blocks = nlohmann::json::array();
        const std::string text = message_content_text(message);
        if (!text.empty())
            blocks.push_back(anthropic_text_block(text));
        for (auto &block : anthropic_content_blocks(media))
            blocks.push_back(std::move(block));
        return {
            {"type", "tool_result"},
            {"tool_use_id", std::move(id)},
            {"content", std::move(blocks)}};
    }
#endif

    return {
        {"type", "tool_result"},
        {"tool_use_id", std::move(id)},
        {"content", message_content_text(message)}};
}

inline void append_anthropic_message(nlohmann::json &messages,
                                     const std::string &role,
                                     nlohmann::json blocks)
{
    if (messages.is_array() && !messages.empty() &&
        json_string_or(messages.back(), "role") == role)
    {
        auto &content = messages.back()["content"];
        if (content.is_string())
        {
            nlohmann::json converted = nlohmann::json::array();
            if (!content.get<std::string>().empty())
                converted.push_back(anthropic_text_block(content.get<std::string>()));
            content = std::move(converted);
        }
        for (auto &block : blocks)
            content.push_back(std::move(block));
        return;
    }

    messages.push_back({{"role", role}, {"content", std::move(blocks)}});
}

inline nlohmann::json anthropic_messages(const std::vector<nlohmann::json> &messages,
                                         std::string &system)
{
    nlohmann::json converted = nlohmann::json::array();
    std::vector<std::string> system_parts;

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        const std::string role = json_string_or(message, "role");
        if (role == "system")
        {
            const std::string text = message_content_text(message);
            if (!text.empty())
                system_parts.push_back(text);
            continue;
        }

        if (role == "user")
        {
#if AGENT_SDK_HAS_MULTIMODAL
            if (message.contains("content") && message["content"].is_array())
            {
                const auto parts = content_parts_from_json(message["content"]);
                if (!parts.empty())
                {
                    nlohmann::json blocks = anthropic_content_blocks(parts);
                    if (!blocks.empty())
                    {
                        append_anthropic_message(converted, "user", std::move(blocks));
                        continue;
                    }
                }
            }
#endif
            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back(anthropic_text_block(message_content_text(message)));
            append_anthropic_message(converted, "user", std::move(blocks));
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json blocks = nlohmann::json::array();
            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (!block.is_object())
                        continue;
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "thinking" || block_type == "redacted_thinking")
                        blocks.push_back(block);
                }
            }

            const std::string text = message_content_text(message);
            if (!text.empty())
                blocks.push_back(anthropic_text_block(text));

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                    blocks.push_back(anthropic_tool_use_block(tool_call));
            }

            if (!blocks.empty())
                append_anthropic_message(converted, "assistant", std::move(blocks));
            continue;
        }

        if (role == "tool")
        {
            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back(anthropic_tool_result_block(message));
            append_anthropic_message(converted, "user", std::move(blocks));
            continue;
        }
    }

    for (std::size_t index = 0; index < system_parts.size(); ++index)
    {
        if (index > 0)
            system += "\n\n";
        system += system_parts[index];
    }

    return converted;
}

inline nlohmann::json anthropic_tools(const nlohmann::json &tool_schemas)
{
    nlohmann::json tools = nlohmann::json::array();
    if (!tool_schemas.is_array())
        return tools;

    for (const auto &schema : tool_schemas)
    {
        if (!schema.is_object())
            continue;

        if (schema.contains("function") && schema["function"].is_object())
        {
            const auto &function = schema["function"];
            nlohmann::json tool = {
                {"name", json_string_or(function, "name")},
                {"description", json_string_or(function, "description")},
                {"input_schema",
                 function.contains("parameters") && !function["parameters"].is_null()
                     ? function["parameters"]
                     : nlohmann::json{{"type", "object"}}}};
            tools.push_back(std::move(tool));
        }
        else
        {
            tools.push_back(schema);
        }
    }

    return tools;
}

inline nlohmann::json anthropic_tool_choice(const std::string &choice)
{
    if (choice == "auto")
        return {{"type", "auto"}};
    if (choice == "required" || choice == "any")
        return {{"type", "any"}};
    if (choice == "none")
        return {{"type", "none"}};
    return {{"type", "tool"}, {"name", choice}};
}

inline nlohmann::json anthropic_build_request_body(const std::string &model,
                                                    const std::vector<nlohmann::json> &messages,
                                                    const nlohmann::json &tool_schemas,
                                                    const AgentOptions &options,
                                                    const RunOptions &run_options,
                                                    bool include_model = true)
{
    std::string system;
    nlohmann::json converted = anthropic_messages(messages, system);

    nlohmann::json body = nlohmann::json::object();
    if (include_model)
        body["model"] = model;
    body["max_tokens"] = options.model.max_tokens.value_or(4096);
    body["stream"] = true;
    body["messages"] = std::move(converted);

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    if (!run_options.response_format && options.model.response_format)
    {
        const auto &rf = *options.model.response_format;
        if (rf.kind == structured::ResponseFormatKind::JsonObject &&
            options.extra_body.count("output_config") == 0)
        {
            if (!system.empty())
                system += "\n\n";
            system += "Respond with a valid JSON object only. Do not include markdown fences or extra prose.";
        }
        else if (rf.kind == structured::ResponseFormatKind::JsonSchema)
        {
            nlohmann::json schema =
                rf.strict ? structured::normalize_strict_object_schema(rf.schema) : rf.schema;
            body["output_config"] = {
                {"format",
                 {{"type", "json_schema"}, {"schema", std::move(schema)}}}};
        }
    }
#endif

    if (!system.empty())
        body["system"] = system;

    if (!tool_schemas.empty() || options.include_tools_when_empty)
        body["tools"] = anthropic_tools(tool_schemas);

    if (options.model.temperature)
        body["temperature"] = *options.model.temperature;
    if (options.model.top_p)
        body["top_p"] = *options.model.top_p;
    if (!options.model.stop.empty())
        body["stop_sequences"] = options.model.stop;
    if (options.model.tool_choice)
        body["tool_choice"] = anthropic_tool_choice(*options.model.tool_choice);

    auto has_thinking_field = [](const std::map<std::string, nlohmann::json> &extra,
                                 const char *field) -> bool
    {
        const auto it = extra.find("thinking");
        return it != extra.end() && it->second.is_object() &&
               it->second.contains(field);
    };
    const bool options_explicit_budget = has_thinking_field(options.extra_body, "budget_tokens");
    const bool run_explicit_budget = has_thinking_field(run_options.extra_body, "budget_tokens");
    const bool run_overrides_type = has_thinking_field(run_options.extra_body, "type");
    const bool explicit_budget =
        run_explicit_budget || (options_explicit_budget && !run_overrides_type);

    if (options.model.enable_thinking && *options.model.enable_thinking)
    {
        const int max_tokens = options.model.max_tokens.value_or(4096);
        body["thinking"] = {
            {"type", "enabled"},
            {"budget_tokens", std::max(1024, max_tokens / 2)}};
    }

    apply_extra_body(body, options.extra_body);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    if (run_options.response_format)
    {
        if (body.contains("output_config") && body["output_config"].is_object())
        {
            body["output_config"].erase("format");
            if (body["output_config"].empty())
                body.erase("output_config");
        }
        const auto &rf = *run_options.response_format;
        if (rf.kind == structured::ResponseFormatKind::JsonSchema)
        {
            if (!body.contains("output_config") || !body["output_config"].is_object())
                body["output_config"] = nlohmann::json::object();
            nlohmann::json schema =
                rf.strict ? structured::normalize_strict_object_schema(rf.schema) : rf.schema;
            body["output_config"]["format"] = {
                {"type", "json_schema"}, {"schema", std::move(schema)}};
        }
        else if (rf.kind == structured::ResponseFormatKind::JsonObject &&
                 run_options.extra_body.count("output_config") == 0)
        {
            const std::string json_note =
                "Respond with a valid JSON object only. Do not include markdown fences or extra prose.";
            if (!body.contains("system"))
            {
                body["system"] = json_note;
            }
            else if (body["system"].is_string())
            {
                std::string &sys_str = body["system"].get_ref<std::string &>();
                if (!sys_str.empty())
                    sys_str += "\n\n";
                sys_str += json_note;
            }
            else if (body["system"].is_array())
            {
                body["system"].push_back({{"type", "text"}, {"text", json_note}});
            }
        }
    }
#endif
    apply_extra_body(body, run_options.extra_body);

    if (body.contains("thinking") && body["thinking"].is_object())
    {
        const std::string thinking_type = json_string_or(body["thinking"], "type");
        if (thinking_type == "enabled")
        {
            if (options.model.enable_thinking && *options.model.enable_thinking &&
                !explicit_budget)
            {
                const int effective_max_tokens = json_int_or(body, "max_tokens", 4096);
                if (effective_max_tokens > 1024)
                {
                    body["thinking"]["budget_tokens"] = std::min(
                        std::max(1024, effective_max_tokens / 2),
                        effective_max_tokens - 1);
                }
            }
        }
        else if (!explicit_budget)
        {
            body["thinking"].erase("budget_tokens");
        }
    }

    return body;
}

class AnthropicAdapter : public ProviderAdapter
{
public:
    AnthropicAdapter(std::string model,
                     std::string api_key,
                     std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::ANTHROPIC; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = anthropic_endpoint(base_url_);
        request.body = anthropic_build_request_body(
            model_, messages, tool_schemas, options, run_options, true);
        request.headers["Content-Type"] = "application/json";
        request.headers["anthropic-version"] = "2023-06-01";
        if (!api_key_.empty())
            request.headers["x-api-key"] = api_key_;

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

class AnthropicStreamDecoder : public StreamDecoder
{
public:
    explicit AnthropicStreamDecoder(StreamCallbacks callbacks)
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
        while (!thinking_blocks_.empty())
            finalize_thinking(thinking_blocks_.begin()->first);
        while (!tools_.empty())
            finalize_tool(tools_.begin()->first);
        if (input_tokens_ > 0 || output_tokens_ > 0)
        {
            Usage usage;
            usage.prompt_tokens = input_tokens_;
            usage.completion_tokens = output_tokens_;
            usage.total_tokens = saturating_add_int(input_tokens_, output_tokens_);
            turn_.usage = usage;
        }
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string id;
        std::string name;
        nlohmann::json base_input = nlohmann::json::object();
        std::string partial_json;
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
            logf(LogLevel::Warning, "ignoring malformed Anthropic stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        const std::string type = json_string_or(chunk, "type");

        if (type == "error")
        {
            Error error;
            error.code = ErrorCode::InvalidResponse;
            if (chunk.contains("error") && chunk["error"].is_object())
            {
                error.message = json_string_or(chunk["error"], "message", "Anthropic stream error");
                error.detail = json_string_or(chunk["error"], "type");
            }
            else
            {
                error.message = "Anthropic stream error";
            }
            turn_.error = std::move(error);
            return;
        }

        if (type == "message_start")
        {
            if (chunk.contains("message") && chunk["message"].is_object())
            {
                const auto &message = chunk["message"];
                if (message.contains("usage") && message["usage"].is_object())
                {
                    const auto &u = message["usage"];
                    const int base_input = json_token_count_or(u, "input_tokens", 0);
                    const int cache_create = json_token_count_or(u, "cache_creation_input_tokens", 0);
                    const int cache_read = json_token_count_or(u, "cache_read_input_tokens", 0);
                    input_tokens_ = saturating_add_int(
                        base_input, saturating_add_int(cache_create, cache_read));
                }
                if (message.contains("model") && message["model"].is_string())
                    turn_.finish_reason.clear();
            }
            return;
        }

        if (type == "content_block_start")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            if (!chunk.contains("content_block") || !chunk["content_block"].is_object())
                return;

            const auto &block = chunk["content_block"];
            const std::string block_type = json_string_or(block, "type");

            if (block_type == "tool_use")
            {
                AccumulatedTool tool;
                tool.id = json_string_or(block, "id");
                if (tool.id.empty())
                    tool.id = "tool_call_" + std::to_string(index);
                tool.name = json_string_or(block, "name");
                if (block.contains("input") && !block["input"].is_null())
                {
                    if (!block["input"].is_object() || !block["input"].empty())
                        tool.base_input = block["input"];
                }
                tools_[index] = std::move(tool);
            }
            else if (block_type == "text")
            {
                const std::string text = json_string_or(block, "text");
                if (!text.empty())
                {
                    turn_.text += text;
                    if (callbacks_.on_text)
                        callbacks_.on_text(text);
                }
            }
            else if (block_type == "thinking")
            {
                const std::string thinking = json_string_or(block, "thinking");
                thinking_blocks_[index] = {
                    {"type", "thinking"},
                    {"thinking", thinking},
                    {"signature", json_string_or(block, "signature")}};
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }
            else if (block_type == "redacted_thinking")
            {
                thinking_blocks_[index] = {
                    {"type", "redacted_thinking"},
                    {"data", json_string_or(block, "data")}};
            }
            return;
        }

        if (type == "content_block_delta")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            if (!chunk.contains("delta") || !chunk["delta"].is_object())
                return;

            const auto &delta = chunk["delta"];
            const std::string delta_type = json_string_or(delta, "type");

            if (delta_type == "text_delta")
            {
                const std::string text = json_string_or(delta, "text");
                if (!text.empty())
                {
                    turn_.text += text;
                    if (callbacks_.on_text)
                        callbacks_.on_text(text);
                }
            }
            else if (delta_type == "thinking_delta")
            {
                const std::string thinking = json_string_or(delta, "thinking");
                if (!thinking.empty())
                {
                    auto &block = thinking_blocks_[index];
                    if (!block.is_object())
                        block = {{"type", "thinking"}, {"thinking", ""}, {"signature", ""}};
                    block["thinking"] = json_string_or(block, "thinking") + thinking;
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }
            else if (delta_type == "signature_delta")
            {
                const std::string signature = json_string_or(delta, "signature");
                if (!signature.empty())
                {
                    auto &block = thinking_blocks_[index];
                    if (!block.is_object())
                        block = {{"type", "thinking"}, {"thinking", ""}, {"signature", ""}};
                    block["signature"] = json_string_or(block, "signature") + signature;
                }
            }
            else if (delta_type == "input_json_delta" && delta.contains("partial_json") &&
                     delta["partial_json"].is_string())
            {
                tools_[index].partial_json += delta["partial_json"].get<std::string>();
            }
            return;
        }

        if (type == "content_block_stop")
        {
            const std::size_t index = json_size_or(chunk, "index", 0);
            finalize_thinking(index);
            finalize_tool(index);
            return;
        }

        if (type == "message_delta")
        {
            if (chunk.contains("delta") && chunk["delta"].is_object())
            {
                const std::string stop_reason = json_string_or(chunk["delta"], "stop_reason");
                if (!stop_reason.empty())
                    turn_.finish_reason = stop_reason;
            }
            if (chunk.contains("usage") && chunk["usage"].is_object())
                output_tokens_ = json_token_count_or(chunk["usage"], "output_tokens", output_tokens_);
            return;
        }

        if (type == "message_stop")
        {
            return;
        }
    }

    void finalize_thinking(std::size_t index)
    {
        const auto it = thinking_blocks_.find(index);
        if (it == thinking_blocks_.end())
            return;

        nlohmann::json block = std::move(it->second);
        thinking_blocks_.erase(it);
        if (!block.is_object())
            return;

        const std::string type = json_string_or(block, "type");
        if (type == "thinking" && !json_string_or(block, "signature").empty())
        {
            turn_.thinking_blocks.push_back(std::move(block));
        }
        else if (type == "redacted_thinking" && !json_string_or(block, "data").empty())
        {
            turn_.thinking_blocks.push_back(std::move(block));
        }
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
        call.id = std::move(tool.id);
        call.name = std::move(tool.name);
        if (!trim_copy(tool.partial_json).empty())
            call.arguments = std::move(tool.partial_json);
        else
            call.arguments = safe_json_dump(tool.base_input);
        turn_.tool_calls.push_back(std::move(call));
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::map<std::size_t, nlohmann::json> thinking_blocks_;
    int input_tokens_ = 0;
    int output_tokens_ = 0;
};

inline std::unique_ptr<StreamDecoder> AnthropicAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<AnthropicStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk
