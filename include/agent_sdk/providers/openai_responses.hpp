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

inline std::string openai_responses_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 10 && base.compare(base.size() - 10, 10, "/responses") == 0)
        return base + query;
    return join_url(base, "responses") + query;
}

inline nlohmann::json responses_tools(const nlohmann::json &tool_schemas)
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
                {"type", "function"},
                {"name", json_string_or(function, "name")},
                {"description", json_string_or(function, "description")},
                {"parameters",
                 function.contains("parameters") && !function["parameters"].is_null()
                     ? function["parameters"]
                     : nlohmann::json{{"type", "object"}, {"properties", nlohmann::json::object()}}}};
            tools.push_back(std::move(tool));
        }
        else
        {
            tools.push_back(schema);
        }
    }
    return tools;
}

inline nlohmann::json responses_tool_choice(const std::string &choice)
{
    if (choice == "auto" || choice == "none")
        return nlohmann::json(choice);
    if (choice == "required" || choice == "any")
        return nlohmann::json("required");
    return {{"type", "function"}, {"name", choice}};
}

#if AGENT_SDK_HAS_MULTIMODAL
inline nlohmann::json responses_content_blocks(const std::vector<ContentPart> &parts)
{
    nlohmann::json blocks = nlohmann::json::array();
    for (const auto &part : parts)
    {
        switch (part.type)
        {
        case ContentPartType::Text:
            blocks.push_back({{"type", "input_text"}, {"text", part.text}});
            break;
        case ContentPartType::ImageBytes:
        {
            nlohmann::json img = {
                {"type", "input_image"},
                {"image_url", "data:" + part.mime_type + ";base64," + part.data_base64}};
            if (!part.detail.empty())
                img["detail"] = part.detail;
            blocks.push_back(std::move(img));
            break;
        }
        case ContentPartType::ImageUrl:
        {
            nlohmann::json img = {{"type", "input_image"}, {"image_url", part.url}};
            if (!part.detail.empty())
                img["detail"] = part.detail;
            blocks.push_back(std::move(img));
            break;
        }
        case ContentPartType::AudioBytes:
        {
            const std::string format = mime_to_openai_audio_format(part.mime_type);
            if (!format.empty())
            {
                blocks.push_back({
                    {"type", "input_audio"},
                    {"input_audio", {{"data", part.data_base64}, {"format", format}}}});
            }
            else
            {
                blocks.push_back({{"type", "input_text"}, {"text", part.describe_text()}});
            }
            break;
        }
        case ContentPartType::DocumentBytes:
        {
            const std::string fname = part.filename.empty() ? std::string("document") : part.filename;
            blocks.push_back({
                {"type", "input_file"},
                {"filename", fname},
                {"file_data", "data:" + part.mime_type + ";base64," + part.data_base64}});
            break;
        }
        case ContentPartType::DocumentUrl:
        {
            nlohmann::json file_block = {{"type", "input_file"}};
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                file_block["file_data"] = "data:" + data_mime + ";base64," + data_b64;
            }
            else
            {
                file_block["file_url"] = part.url;
            }
            if (!part.filename.empty())
                file_block["filename"] = part.filename;
            blocks.push_back(std::move(file_block));
            break;
        }
        case ContentPartType::FileUri:
        {
            if (part.url.rfind("http://", 0) == 0 || part.url.rfind("https://", 0) == 0)
                blocks.push_back({{"type", "input_file"}, {"file_url", part.url}});
            else if (looks_like_openai_file_id(part.url))
                blocks.push_back({{"type", "input_file"}, {"file_id", part.url}});
            else
                blocks.push_back({{"type", "input_text"}, {"text", part.describe_text()}});
            break;
        }
        }
    }
    return blocks;
}
#endif

inline nlohmann::json responses_input(const std::vector<nlohmann::json> &messages,
                                       std::string &instructions)
{
    nlohmann::json input = nlohmann::json::array();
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
                    input.push_back({{"role", "user"},
                                     {"content", responses_content_blocks(parts)}});
                    continue;
                }
            }
#endif
            input.push_back({{"role", "user"}, {"content", message_content_text(message)}});
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json reasoning_items = nlohmann::json::array();
            std::string message_item_id;
            std::map<std::string, std::string> call_item_ids;

            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (!block.is_object())
                        continue;
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "reasoning")
                    {
                        reasoning_items.push_back(block);
                    }
                    else if (json_string_or(block, "provider") == "openai_responses")
                    {
                        if (block_type == "message_item_id")
                        {
                            const std::string id = json_string_or(block, "id");
                            if (!id.empty())
                                message_item_id = id;
                        }
                        else if (block_type == "call_item_id")
                        {
                            const std::string cid = json_string_or(block, "call_id");
                            const std::string iid = json_string_or(block, "id");
                            if (!cid.empty() && !iid.empty())
                                call_item_ids[cid] = iid;
                        }
                    }
                }
            }

            nlohmann::json following_items = nlohmann::json::array();
            const std::string text = message_content_text(message);
            if (!text.empty())
            {
                if (!message_item_id.empty())
                {
                    following_items.push_back({
                        {"type", "message"},
                        {"id", message_item_id},
                        {"role", "assistant"},
                        {"status", "completed"},
                        {"content",
                         nlohmann::json::array({{{"type", "output_text"}, {"text", text}}})}});
                }
                else
                {
                    following_items.push_back({{"role", "assistant"}, {"content", text}});
                }
            }

            if (message.contains("tool_calls") && message["tool_calls"].is_array())
            {
                for (const auto &tool_call : message["tool_calls"])
                {
                    if (!tool_call.is_object())
                        continue;
                    const auto &function =
                        tool_call.contains("function") && tool_call["function"].is_object()
                            ? tool_call["function"]
                            : nlohmann::json::object();

                    std::string args_str = "{}";
                    if (function.contains("arguments"))
                    {
                        const auto &args = function["arguments"];
                        if (args.is_string())
                            args_str = args.get<std::string>();
                        else if (!args.is_null())
                            args_str = safe_json_dump(args);
                    }
                    if (args_str.empty())
                        args_str = "{}";

                    std::string call_id = json_string_or(tool_call, "id");
                    if (call_id.empty())
                        call_id = "fc_call";

                    nlohmann::json fc = {
                        {"type", "function_call"},
                        {"call_id", call_id},
                        {"name", json_string_or(function, "name")},
                        {"arguments", std::move(args_str)}};
                    const auto iid_it = call_item_ids.find(call_id);
                    if (iid_it != call_item_ids.end())
                        fc["id"] = iid_it->second;

                    following_items.push_back(std::move(fc));
                }
            }

            if (!following_items.empty())
            {
                for (auto &reasoning_item : reasoning_items)
                    input.push_back(std::move(reasoning_item));
                for (auto &item : following_items)
                    input.push_back(std::move(item));
            }
            continue;
        }

        if (role == "tool")
        {
            std::string call_id = json_string_or(message, "tool_call_id");
            if (call_id.empty())
                call_id = "fc_call";
#if AGENT_SDK_HAS_MULTIMODAL
            const auto media = extract_tool_media_parts(message);
            if (!media.empty())
            {
                nlohmann::json output_blocks = nlohmann::json::array();
                const std::string text = message_content_text(message);
                if (!text.empty())
                    output_blocks.push_back({{"type", "input_text"}, {"text", text}});
                for (auto &block : responses_content_blocks(media))
                    output_blocks.push_back(std::move(block));
                input.push_back({
                    {"type", "function_call_output"},
                    {"call_id", std::move(call_id)},
                    {"output", std::move(output_blocks)}});
                continue;
            }
#endif
            input.push_back({
                {"type", "function_call_output"},
                {"call_id", std::move(call_id)},
                {"output", message_content_text(message)}});
            continue;
        }
    }

    for (std::size_t i = 0; i < system_parts.size(); ++i)
    {
        if (i > 0)
            instructions += "\n\n";
        instructions += system_parts[i];
    }

    return input;
}

class OpenAiResponsesAdapter : public ProviderAdapter
{
public:
    OpenAiResponsesAdapter(std::string model,
                           std::string api_key,
                           std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::OPENAI_RESPONSES; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = openai_responses_endpoint(base_url_);

        std::string instructions;
        nlohmann::json input = responses_input(messages, instructions);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["stream"] = true;
        body["input"] = std::move(input);

        if (!instructions.empty())
            body["instructions"] = instructions;

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = responses_tools(tool_schemas);

        if (options.model.temperature)
            body["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            body["top_p"] = *options.model.top_p;
        if (options.model.max_tokens)
            body["max_output_tokens"] = *options.model.max_tokens;
        if (options.model.tool_choice)
            body["tool_choice"] = responses_tool_choice(*options.model.tool_choice);
        if (options.model.enable_thinking && *options.model.enable_thinking)
        {
            body["reasoning"] = {{"summary", "auto"}};
            body["include"] = nlohmann::json::array({"reasoning.encrypted_content"});
        }
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (options.model.response_format &&
            options.model.response_format->kind != structured::ResponseFormatKind::Text)
        {
            body["text"]["format"] =
                openai_responses_text_format_json(*options.model.response_format);
        }
#endif

        apply_extra_body(body, options.extra_body);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (run_options.response_format)
        {
            if (run_options.response_format->kind == structured::ResponseFormatKind::Text)
            {
                if (body.contains("text") && body["text"].is_object())
                {
                    body["text"].erase("format");
                    if (body["text"].empty())
                        body.erase("text");
                }
            }
            else
            {
                if (!body.contains("text") || !body["text"].is_object())
                    body["text"] = nlohmann::json::object();
                body["text"]["format"] =
                    openai_responses_text_format_json(*run_options.response_format);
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

class OpenAiResponsesStreamDecoder : public StreamDecoder
{
public:
    explicit OpenAiResponsesStreamDecoder(StreamCallbacks callbacks)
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
        finalize_tools();
        if (!message_item_id_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"provider", "openai_responses"},
                {"type", "message_item_id"},
                {"id", message_item_id_}});
        }
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string item_id;
        std::string call_id;
        std::string name;
        std::string arguments;
    };

    std::size_t resolve_index(const nlohmann::json &chunk) const
    {
        if (chunk.contains("output_index") && chunk["output_index"].is_number_integer())
            return json_size_or(chunk, "output_index", 0);
        const std::string item_id = json_string_or(chunk, "item_id");
        if (!item_id.empty())
        {
            const auto it = item_id_to_index_.find(item_id);
            if (it != item_id_to_index_.end())
                return it->second;
        }
        return 0;
    }

    std::size_t resolve_added_index(const nlohmann::json &chunk, const std::string &item_id)
    {
        if (chunk.contains("output_index") && chunk["output_index"].is_number_integer())
        {
            const std::size_t idx = json_size_or(chunk, "output_index", 0);
            next_fallback_index_ = std::max(next_fallback_index_, idx + 1);
            return idx;
        }
        if (!item_id.empty())
        {
            const auto it = item_id_to_index_.find(item_id);
            if (it != item_id_to_index_.end())
                return it->second;
        }
        return next_fallback_index_++;
    }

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
            logf(LogLevel::Warning, "ignoring malformed Responses stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        const std::string type = json_string_or(chunk, "type");

        if (type == "error")
        {
            set_error(chunk.contains("error") ? chunk["error"] : chunk);
            return;
        }

        if (type == "response.failed")
        {
            if (chunk.contains("response") && chunk["response"].is_object() &&
                chunk["response"].contains("error") && !chunk["response"]["error"].is_null())
            {
                set_error(chunk["response"]["error"]);
            }
            else
            {
                set_error(nlohmann::json{{"message", "response failed"}});
            }
            return;
        }

        if (type == "response.output_text.delta")
        {
            const std::string delta = json_string_or(chunk, "delta");
            if (!delta.empty())
            {
                streamed_text_ = true;
                turn_.text += delta;
                if (callbacks_.on_text)
                    callbacks_.on_text(delta);
            }
            return;
        }

        if (type == "response.reasoning_summary_text.delta" ||
            type == "response.reasoning_text.delta")
        {
            const std::string delta = json_string_or(chunk, "delta");
            if (!delta.empty())
            {
                streamed_thinking_ = true;
                turn_.thinking += delta;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(delta);
            }
            return;
        }

        if (type == "response.output_item.added")
        {
            if (!chunk.contains("item") || !chunk["item"].is_object())
                return;
            const auto &item = chunk["item"];
            const std::string item_id = json_string_or(item, "id");
            const std::size_t index = resolve_added_index(chunk, item_id);
            if (!item_id.empty())
                item_id_to_index_[item_id] = index;

            const std::string item_type = json_string_or(item, "type");
            if (item_type == "function_call")
            {
                auto &tool = tools_[index];
                if (!item_id.empty())
                    tool.item_id = item_id;
                const std::string call_id = json_string_or(item, "call_id");
                if (!call_id.empty())
                    tool.call_id = call_id;
                else if (tool.call_id.empty() && !item_id.empty())
                    tool.call_id = item_id;

                const std::string name = json_string_or(item, "name");
                if (!name.empty())
                    tool.name = name;

                if (item.contains("arguments"))
                {
                    const auto &args = item["arguments"];
                    if (args.is_string() && !args.get<std::string>().empty())
                        tool.arguments = args.get<std::string>();
                    else if (!args.is_null() && !args.is_string())
                        tool.arguments = safe_json_dump(args);
                }
            }
            else if (item_type == "message" && !item_id.empty())
            {
                message_item_id_ = item_id;
            }
            return;
        }

        if (type == "response.function_call_arguments.delta")
        {
            const std::size_t index = resolve_index(chunk);
            if (chunk.contains("delta") && chunk["delta"].is_string())
                tools_[index].arguments += chunk["delta"].get<std::string>();
            return;
        }

        if (type == "response.function_call_arguments.done")
        {
            const std::size_t index = resolve_index(chunk);
            if (chunk.contains("arguments") && chunk["arguments"].is_string())
            {
                const std::string done_args = chunk["arguments"].get<std::string>();
                if (!done_args.empty())
                    tools_[index].arguments = done_args;
            }
            const std::string name = json_string_or(chunk, "name");
            if (!name.empty() && tools_[index].name.empty())
                tools_[index].name = name;
            return;
        }

        if (type == "response.output_item.done")
        {
            if (!chunk.contains("item") || !chunk["item"].is_object())
                return;
            const auto &item = chunk["item"];
            const std::string item_type = json_string_or(item, "type");
            const std::string item_id = json_string_or(item, "id");
            const std::size_t index =
                chunk.contains("output_index") && chunk["output_index"].is_number_integer()
                    ? resolve_added_index(chunk, item_id)
                    : (!item_id.empty() && item_id_to_index_.count(item_id) > 0
                           ? item_id_to_index_.at(item_id)
                           : resolve_added_index(chunk, item_id));

            if (item_type == "function_call")
            {
                auto &tool = tools_[index];
                if (!item_id.empty())
                {
                    tool.item_id = item_id;
                    item_id_to_index_[item_id] = index;
                }
                const std::string call_id = json_string_or(item, "call_id");
                if (!call_id.empty())
                    tool.call_id = call_id;
                else if (tool.call_id.empty())
                    tool.call_id = item_id;

                const std::string name = json_string_or(item, "name");
                if (!name.empty())
                    tool.name = name;

                if (item.contains("arguments"))
                {
                    const auto &args = item["arguments"];
                    if (args.is_string())
                    {
                        const std::string str = args.get<std::string>();
                        if (!str.empty())
                            tool.arguments = str;
                    }
                    else if (!args.is_null())
                    {
                        tool.arguments = safe_json_dump(args);
                    }
                }
            }
            else if (item_type == "reasoning")
            {
                turn_.thinking_blocks.push_back(item);
                if (!streamed_thinking_ && item.contains("summary") && item["summary"].is_array())
                {
                    for (const auto &entry : item["summary"])
                    {
                        if (!entry.is_object())
                            continue;
                        const std::string text = json_string_or(entry, "text");
                        if (!text.empty())
                        {
                            turn_.thinking += text;
                            if (callbacks_.on_thinking)
                                callbacks_.on_thinking(text);
                        }
                    }
                }
            }
            else if (item_type == "message")
            {
                if (!item_id.empty())
                    message_item_id_ = item_id;
                if (!streamed_text_ &&
                    item.contains("content") && item["content"].is_array())
                {
                    for (const auto &part : item["content"])
                    {
                        if (!part.is_object())
                            continue;
                        if (json_string_or(part, "type") == "output_text")
                        {
                            const std::string text = json_string_or(part, "text");
                            if (!text.empty())
                            {
                                turn_.text += text;
                                if (callbacks_.on_text)
                                    callbacks_.on_text(text);
                            }
                        }
                    }
                }
            }
            return;
        }

        if (type == "response.completed" || type == "response.incomplete")
        {
            if (chunk.contains("response") && chunk["response"].is_object())
            {
                const auto &response = chunk["response"];
                if (response.contains("usage") && response["usage"].is_object())
                    parse_usage(response["usage"]);

                if (type == "response.completed")
                {
                    const std::string status = json_string_or(response, "status");
                    turn_.finish_reason = status.empty() ? std::string("completed") : status;
                }
                else
                {
                    std::string reason;
                    if (response.contains("incomplete_details") &&
                        response["incomplete_details"].is_object())
                    {
                        reason = json_string_or(response["incomplete_details"], "reason");
                    }
                    turn_.finish_reason = reason.empty() ? std::string("incomplete") : reason;
                }
            }
            else
            {
                turn_.finish_reason =
                    (type == "response.completed") ? "completed" : "incomplete";
            }
            return;
        }
    }

    void parse_usage(const nlohmann::json &usage)
    {
        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(
            usage, "input_tokens", json_token_count_or(usage, "prompt_tokens", 0));
        parsed.completion_tokens = json_token_count_or(
            usage, "output_tokens", json_token_count_or(usage, "completion_tokens", 0));
        parsed.total_tokens = json_token_count_or(usage, "total_tokens", 0);
        if (parsed.total_tokens == 0)
            parsed.total_tokens = saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
        turn_.usage = parsed;
    }

    void set_error(const nlohmann::json &error_value)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        if (error_value.is_string())
        {
            error.message = error_value.get<std::string>();
        }
        else if (error_value.is_object())
        {
            error.message = json_string_or(error_value, "message", "Responses stream error");
            if (error_value.contains("code"))
            {
                if (error_value["code"].is_number_integer())
                {
                    error.http_status = json_int_or(error_value, "code", 0);
                    if (error.http_status == 429)
                    {
                        error.code = ErrorCode::RateLimited;
                        error.retryable = true;
                    }
                }
                else if (error_value["code"].is_string())
                {
                    error.detail = error_value["code"].get<std::string>();
                    if (error.detail == "rate_limit_exceeded")
                    {
                        error.code = ErrorCode::RateLimited;
                        error.retryable = true;
                    }
                }
            }
        }
        else
        {
            error.message = "Responses stream error";
        }
        turn_.error = std::move(error);
    }

    void finalize_tools()
    {
        for (auto &entry : tools_)
        {
            AccumulatedTool &tool = entry.second;
            if (tool.name.empty())
                continue;

            ToolCall call;
            call.id = tool.call_id.empty() ? "call_" + std::to_string(entry.first) : tool.call_id;
            call.name = std::move(tool.name);
            call.arguments = tool.arguments.empty() ? "{}" : std::move(tool.arguments);
            if (!tool.item_id.empty())
            {
                turn_.thinking_blocks.push_back({
                    {"provider", "openai_responses"},
                    {"type", "call_item_id"},
                    {"call_id", call.id},
                    {"id", tool.item_id}});
            }
            turn_.tool_calls.push_back(std::move(call));
        }
        tools_.clear();
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::map<std::string, std::size_t> item_id_to_index_;
    std::string message_item_id_;
    std::size_t next_fallback_index_ = 0;
    bool streamed_text_ = false;
    bool streamed_thinking_ = false;
};

inline std::unique_ptr<StreamDecoder> OpenAiResponsesAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<OpenAiResponsesStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk
