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

#include <nlohmann/json.hpp>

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
    const std::string base = trim_trailing_slash(base_url);
    if (base.size() >= 12 && base.compare(base.size() - 12, 12, "/v1/messages") == 0)
        return base;
    if (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0)
        return join_url(base, "messages");
    return join_url(base, "v1/messages");
}

inline std::string message_content_text(const nlohmann::json &message)
{
    if (!message.is_object() || !message.contains("content"))
        return {};
    const auto &content = message["content"];
    if (content.is_string())
        return content.get<std::string>();
    if (content.is_null())
        return {};
    return content.dump();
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

    return {
        {"type", "tool_use"},
        {"id", tool_call.value("id", std::string{"tool_call"})},
        {"name", function.value("name", std::string{})},
        {"input", std::move(input)}};
}

inline nlohmann::json anthropic_tool_result_block(const nlohmann::json &message)
{
    return {
        {"type", "tool_result"},
        {"tool_use_id", message.value("tool_call_id", std::string{"tool_call"})},
        {"content", message_content_text(message)}};
}

inline void append_anthropic_message(nlohmann::json &messages,
                                     const std::string &role,
                                     nlohmann::json blocks)
{
    if (messages.is_array() && !messages.empty() &&
        messages.back().value("role", std::string{}) == role)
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

        const std::string role = message.value("role", std::string{});
        if (role == "system")
        {
            const std::string text = message_content_text(message);
            if (!text.empty())
                system_parts.push_back(text);
            continue;
        }

        if (role == "user")
        {
            nlohmann::json blocks = nlohmann::json::array();
            const std::string text = message_content_text(message);
            if (!text.empty())
                blocks.push_back(anthropic_text_block(text));
            if (!blocks.empty())
                append_anthropic_message(converted, "user", std::move(blocks));
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json blocks = nlohmann::json::array();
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
                {"name", function.value("name", std::string{})},
                {"description", function.value("description", std::string{})},
                {"input_schema", function.value("parameters", nlohmann::json{{"type", "object"}})}};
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

        std::string system;
        nlohmann::json converted = anthropic_messages(messages, system);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["max_tokens"] = options.model.max_tokens.value_or(4096);
        body["stream"] = true;
        body["messages"] = std::move(converted);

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

        if (options.model.enable_thinking && *options.model.enable_thinking)
        {
            const int max_tokens = options.model.max_tokens.value_or(4096);
            body["thinking"] = {
                {"type", "enabled"},
                {"budget_tokens", std::max(1024, max_tokens / 2)}};
        }

        apply_extra_body(body, options.extra_body);
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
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
        for (auto &entry : tools_)
            finalize_tool(entry.first);
        tools_.clear();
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

        const std::string type = chunk.value("type", std::string{});

        if (type == "error")
        {
            Error error;
            error.code = ErrorCode::InvalidResponse;
            if (chunk.contains("error") && chunk["error"].is_object())
            {
                error.message = chunk["error"].value("message", "Anthropic stream error");
                error.detail = chunk["error"].value("type", std::string{});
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
                    input_tokens_ = message["usage"].value("input_tokens", 0);
                if (message.contains("model") && message["model"].is_string())
                    turn_.finish_reason.clear();
            }
            return;
        }

        if (type == "content_block_start")
        {
            const std::size_t index = chunk.value("index", std::size_t{0});
            if (!chunk.contains("content_block") || !chunk["content_block"].is_object())
                return;

            const auto &block = chunk["content_block"];
            const std::string block_type = block.value("type", std::string{});

            if (block_type == "tool_use")
            {
                AccumulatedTool tool;
                tool.id = block.value("id", std::string{"tool_call"});
                tool.name = block.value("name", std::string{});
                if (block.contains("input") && block["input"].is_object() &&
                    !block["input"].empty())
                {
                    tool.base_input = block["input"];
                }
                tools_[index] = std::move(tool);
            }
            else if (block_type == "thinking" && block.contains("thinking") &&
                     block["thinking"].is_string())
            {
                const std::string thinking = block["thinking"].get<std::string>();
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }
            return;
        }

        if (type == "content_block_delta")
        {
            const std::size_t index = chunk.value("index", std::size_t{0});
            if (!chunk.contains("delta") || !chunk["delta"].is_object())
                return;

            const auto &delta = chunk["delta"];
            const std::string delta_type = delta.value("type", std::string{});

            if (delta_type == "text_delta" && delta.contains("text") &&
                delta["text"].is_string())
            {
                const std::string text = delta["text"].get<std::string>();
                if (!text.empty())
                {
                    turn_.text += text;
                    if (callbacks_.on_text)
                        callbacks_.on_text(text);
                }
            }
            else if (delta_type == "thinking_delta" && delta.contains("thinking") &&
                     delta["thinking"].is_string())
            {
                const std::string thinking = delta["thinking"].get<std::string>();
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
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
            finalize_tool(chunk.value("index", std::size_t{0}));
            return;
        }

        if (type == "message_delta")
        {
            if (chunk.contains("delta") && chunk["delta"].is_object())
            {
                const auto &delta = chunk["delta"];
                if (delta.contains("stop_reason") && delta["stop_reason"].is_string())
                    turn_.finish_reason = delta["stop_reason"].get<std::string>();
            }
            if (chunk.contains("usage") && chunk["usage"].is_object())
                output_tokens_ = chunk["usage"].value("output_tokens", output_tokens_);
            return;
        }

        if (type == "message_stop")
        {
            if (input_tokens_ > 0 || output_tokens_ > 0)
            {
                Usage usage;
                usage.prompt_tokens = input_tokens_;
                usage.completion_tokens = output_tokens_;
                usage.total_tokens = input_tokens_ + output_tokens_;
                turn_.usage = usage;
            }
            return;
        }
    }

    void finalize_tool(std::size_t index)
    {
        const auto it = tools_.find(index);
        if (it == tools_.end())
            return;

        AccumulatedTool &tool = it->second;
        if (tool.name.empty())
        {
            tools_.erase(it);
            return;
        }

        nlohmann::json input = tool.base_input;
        if (!tool.partial_json.empty())
        {
            std::string ignored;
            nlohmann::json parsed;
            if (parse_json_object(tool.partial_json, parsed, ignored))
                input = std::move(parsed);
        }

        ToolCall call;
        call.id = tool.id;
        call.name = tool.name;
        call.arguments = input.dump();
        turn_.tool_calls.push_back(std::move(call));
        tools_.erase(it);
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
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
