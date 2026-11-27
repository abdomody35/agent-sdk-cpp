/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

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

inline std::string openai_endpoint(const std::string &base_url)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 17 && base.compare(base.size() - 17, 17, "/chat/completions") == 0)
        return base + query;
    return join_url(base, "chat/completions") + query;
}

struct OpenAiAdapterOptions
{
    bool include_stream_usage = false;
    bool normalize_mistral_tool_ids = false;
};

inline bool is_valid_mistral_tool_id(const std::string &id)
{
    if (id.size() != 9)
        return false;
    for (const char ch : id)
    {
        if (!std::isalnum(static_cast<unsigned char>(ch)))
            return false;
    }
    return true;
}

inline std::string encode_mistral_tool_id(std::uint64_t hash)
{
    static constexpr char kAlphabet[] =
        "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    constexpr std::uint64_t kBase = 62ULL;
    std::string out(9, '0');
    for (std::size_t i = 9; i > 0; --i)
    {
        out[i - 1] = kAlphabet[hash % kBase];
        hash /= kBase;
    }
    return out;
}

inline std::map<std::string, std::string> build_mistral_tool_id_map(
    const std::vector<nlohmann::json> &messages)
{
    std::map<std::string, std::string> mapping;
    std::set<std::string> used;

    auto record_valid = [&](const std::string &id)
    {
        if (is_valid_mistral_tool_id(id))
        {
            mapping[id] = id;
            used.insert(id);
        }
    };

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;
        if (message.contains("tool_calls") && message["tool_calls"].is_array())
        {
            for (const auto &call : message["tool_calls"])
            {
                if (call.is_object())
                    record_valid(json_string_or(call, "id"));
            }
        }
        const std::string tool_call_id = json_string_or(message, "tool_call_id");
        if (!tool_call_id.empty())
            record_valid(tool_call_id);
    }

    auto map_id = [&](const std::string &id)
    {
        if (id.empty() || mapping.find(id) != mapping.end())
            return;

        std::uint64_t hash = 14695981039346656037ULL;
        for (const char ch : id)
        {
            hash ^= static_cast<unsigned char>(ch);
            hash *= 1099511628211ULL;
        }

        std::string candidate = encode_mistral_tool_id(hash);
        while (used.count(candidate) > 0)
        {
            ++hash;
            candidate = encode_mistral_tool_id(hash);
        }
        used.insert(candidate);
        mapping[id] = std::move(candidate);
    };

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;
        if (message.contains("tool_calls") && message["tool_calls"].is_array())
        {
            for (const auto &call : message["tool_calls"])
            {
                if (call.is_object())
                    map_id(json_string_or(call, "id"));
            }
        }
        const std::string tool_call_id = json_string_or(message, "tool_call_id");
        if (!tool_call_id.empty())
            map_id(tool_call_id);
    }

    return mapping;
}

class OpenAiCompatibleAdapter : public ProviderAdapter
{
public:
    OpenAiCompatibleAdapter(LlmProvider kind,
                            std::string model,
                            std::string api_key,
                            std::string base_url,
                            OpenAiAdapterOptions adapter_options = {})
        : kind_(kind),
          model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          adapter_options_(adapter_options)
    {
    }

    LlmProvider kind() const override { return kind_; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = openai_endpoint(base_url_);

        std::map<std::string, std::string> mistral_ids;
        if (adapter_options_.normalize_mistral_tool_ids)
            mistral_ids = build_mistral_tool_id_map(messages);

        nlohmann::json sanitized_messages = nlohmann::json::array();
        for (const auto &message : messages)
        {
            if (message.is_object() &&
                (message.contains("thinking_blocks") ||
                 adapter_options_.normalize_mistral_tool_ids))
            {
                nlohmann::json copy = message;
                copy.erase("thinking_blocks");
                if (adapter_options_.normalize_mistral_tool_ids)
                {
                    if (copy.contains("tool_calls") && copy["tool_calls"].is_array())
                    {
                        for (auto &call : copy["tool_calls"])
                        {
                            if (!call.is_object())
                                continue;
                            const std::string id = json_string_or(call, "id");
                            const auto it = mistral_ids.find(id);
                            if (it != mistral_ids.end())
                                call["id"] = it->second;
                        }
                    }
                    const std::string tool_call_id = json_string_or(copy, "tool_call_id");
                    const auto it = mistral_ids.find(tool_call_id);
                    if (it != mistral_ids.end())
                        copy["tool_call_id"] = it->second;
                }
                sanitized_messages.push_back(std::move(copy));
            }
            else
            {
                sanitized_messages.push_back(message);
            }
        }

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = std::move(sanitized_messages);
        body["stream"] = true;
        if (adapter_options_.include_stream_usage)
            body["stream_options"] = {{"include_usage", true}};

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        apply_model_settings(body, options.model);
        if (kind_ == LlmProvider::MISTRAL &&
            body.contains("tool_choice") && body["tool_choice"] == "required")
        {
            body["tool_choice"] = "any";
        }
        apply_extra_body(body, options.extra_body);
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
    LlmProvider kind_;
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    OpenAiAdapterOptions adapter_options_;
};

class OpenAiStreamDecoder : public StreamDecoder
{
public:
    explicit OpenAiStreamDecoder(StreamCallbacks callbacks)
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
            logf(LogLevel::Warning, "ignoring malformed stream chunk: {}", e.what());
            return;
        }

        if (!chunk.is_object())
            return;

        if (chunk.contains("error") && !chunk["error"].is_null())
        {
            set_error(chunk["error"]);
            return;
        }

        if (chunk.contains("usage") && chunk["usage"].is_object())
            parse_usage(chunk["usage"]);

        if (!chunk.contains("choices") || !chunk["choices"].is_array() ||
            chunk["choices"].empty())
        {
            return;
        }

        const auto &choice = chunk["choices"][0];
        if (!choice.is_object())
            return;

        if (choice.contains("delta") && choice["delta"].is_object())
            handle_delta(choice["delta"]);

        const std::string finish_reason = json_string_or(choice, "finish_reason");
        if (!finish_reason.empty())
        {
            turn_.finish_reason = finish_reason;
            if (turn_.finish_reason == "error" && !turn_.error.has_value())
            {
                Error error;
                error.code = ErrorCode::InvalidResponse;
                error.message = "provider returned finish_reason=error";
                turn_.error = std::move(error);
            }
        }
    }

    void handle_delta(const nlohmann::json &delta)
    {
        if (delta.contains("content") && delta["content"].is_string())
        {
            const std::string text = delta["content"].get<std::string>();
            if (!text.empty())
            {
                turn_.text += text;
                if (callbacks_.on_text)
                    callbacks_.on_text(text);
            }
        }

        bool emitted_reasoning = false;
        if (delta.contains("reasoning") && delta["reasoning"].is_string())
        {
            const std::string thinking = delta["reasoning"].get<std::string>();
            if (!thinking.empty())
            {
                emitted_reasoning = true;
                turn_.thinking += thinking;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(thinking);
            }
        }

        if (delta.contains("reasoning_content") && delta["reasoning_content"].is_string())
        {
            const std::string thinking = delta["reasoning_content"].get<std::string>();
            if (!thinking.empty())
            {
                emitted_reasoning = true;
                turn_.thinking += thinking;
                if (callbacks_.on_thinking)
                    callbacks_.on_thinking(thinking);
            }
        }

        if (!emitted_reasoning && delta.contains("reasoning_details") &&
            delta["reasoning_details"].is_array())
        {
            for (const auto &item : delta["reasoning_details"])
            {
                if (!item.is_object())
                    continue;
                std::string thinking = json_string_or(item, "text");
                if (thinking.empty())
                    thinking = json_string_or(item, "summary");
                if (!thinking.empty())
                {
                    turn_.thinking += thinking;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(thinking);
                }
            }
        }

        if (delta.contains("tool_calls") && delta["tool_calls"].is_array())
        {
            for (const auto &tool_delta : delta["tool_calls"])
            {
                if (!tool_delta.is_object())
                    continue;

                const std::size_t index = json_size_or(tool_delta, "index", 0);
                auto &accumulated = tools_[index];

                const std::string id = json_string_or(tool_delta, "id");
                if (!id.empty())
                    accumulated.id = id;

                if (tool_delta.contains("function") && tool_delta["function"].is_object())
                {
                    const auto &function = tool_delta["function"];
                    accumulated.name += json_string_or(function, "name");
                    if (function.contains("arguments"))
                    {
                        const auto &arguments = function["arguments"];
                        if (arguments.is_string())
                            accumulated.arguments += arguments.get<std::string>();
                        else if (!arguments.is_null())
                            accumulated.arguments += safe_json_dump(arguments);
                    }
                }
            }
        }
    }

    void parse_usage(const nlohmann::json &usage)
    {
        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(
            usage, "prompt_tokens", json_token_count_or(usage, "input_tokens", 0));
        parsed.completion_tokens = json_token_count_or(
            usage, "completion_tokens", json_token_count_or(usage, "output_tokens", 0));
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
            error.message = json_string_or(error_value, "message", "provider stream error");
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
                }
            }
        }
        else
        {
            error.message = "provider stream error";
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
            call.id = tool.id.empty() ? "call_" + std::to_string(entry.first) : tool.id;
            call.name = std::move(tool.name);
            call.arguments = tool.arguments.empty() ? "{}" : std::move(tool.arguments);
            turn_.tool_calls.push_back(std::move(call));
        }
        tools_.clear();
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
};

inline std::unique_ptr<StreamDecoder> OpenAiCompatibleAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<OpenAiStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk
