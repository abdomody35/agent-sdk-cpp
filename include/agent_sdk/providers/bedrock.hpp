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
#include "agent_sdk/detail/crypto.hpp"
#include "agent_sdk/detail/event_stream.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/provider.hpp"

namespace agent_sdk
{
namespace detail
{

inline bool bedrock_is_claude_model(const std::string &model)
{
    return to_lower_ascii(model).find("claude") != std::string::npos;
}

inline std::string infer_aws_region_from_url(const std::string &url)
{
    if (url.empty())
        return {};
    ParsedUrl parsed;
    if (!parse_url(url, parsed))
        return {};

    const std::string host = to_lower_ascii(parsed.host);
    constexpr const char *kPrefix = "bedrock-runtime.";
    if (host.rfind(kPrefix, 0) != 0)
        return {};
    const std::size_t region_start = 16;
    const auto dot = host.find('.', region_start);
    if (dot == std::string::npos || dot == region_start)
        return {};
    const std::string rest = host.substr(dot);
    if (rest != ".amazonaws.com" && rest != ".amazonaws.com.cn")
        return {};
    return host.substr(region_start, dot - region_start);
}

inline std::string resolve_bedrock_region(const std::string &adapter_region,
                                          const std::string &base_url,
                                          const AgentOptions &options)
{
    if (!adapter_region.empty())
        return adapter_region;
    if (!options.cloud.aws_region.empty())
        return options.cloud.aws_region;
    const std::string inferred = infer_aws_region_from_url(base_url);
    return inferred.empty() ? std::string("us-east-1") : inferred;
}

inline std::string bedrock_endpoint(const std::string &base_url,
                                    const std::string &model,
                                    const std::string &aws_region)
{
    const std::string region = aws_region.empty() ? std::string("us-east-1") : aws_region;
    const std::string effective_base =
        base_url.empty()
            ? ("https://bedrock-runtime." + region + ".amazonaws.com")
            : base_url;

    std::string path_part;
    std::string query;
    split_url_query(effective_base, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    if (base.size() >= 16 && base.compare(base.size() - 16, 16, "/converse-stream") == 0)
    {
        const auto model_pos = base.find("/model/");
        if (model_pos != std::string::npos)
        {
            const std::size_t seg_start = model_pos + 7;
            const std::size_t seg_end = base.size() - 16;
            if (seg_start < seg_end)
            {
                const std::string model_seg = base.substr(seg_start, seg_end - seg_start);
                if (model_seg.find('%') == std::string::npos)
                {
                    return base.substr(0, seg_start) + aws_uri_encode(model_seg, true) +
                           base.substr(seg_end) + query;
                }
            }
        }
        return base + query;
    }
    return join_url(base, "model/" + aws_uri_encode(model, true) + "/converse-stream") + query;
}

inline void append_bedrock_message(nlohmann::json &converted,
                                   const std::string &role,
                                   nlohmann::json content_blocks)
{
    if (content_blocks.empty())
        return;
    if (converted.is_array() && !converted.empty() &&
        json_string_or(converted.back(), "role") == role)
    {
        auto &existing = converted.back()["content"];
        if (existing.is_array())
        {
            for (auto &block : content_blocks)
                existing.push_back(std::move(block));
            return;
        }
    }
    converted.push_back({{"role", role}, {"content", std::move(content_blocks)}});
}

#if AGENT_SDK_HAS_MULTIMODAL
inline std::string unique_bedrock_doc_name(const std::string &raw_name,
                                           std::map<std::string, int> *counts)
{
    const std::string base = sanitize_bedrock_doc_name(raw_name);
    if (counts == nullptr)
        return base;

    auto build_suffixed = [&](int n) -> std::string
    {
        const std::string suffix = "-" + std::to_string(n);
        std::string prefix = base;
        if (prefix.size() + suffix.size() > 200)
            prefix.resize(200 - suffix.size());
        while (!prefix.empty() && prefix.back() == ' ')
            prefix.pop_back();
        if (prefix.empty())
            prefix = "doc";
        return prefix + suffix;
    };

    int &seen = (*counts)[base];
    ++seen;
    if (seen == 1)
        return base;

    std::string candidate = build_suffixed(seen);
    while (counts->count(candidate) != 0)
    {
        ++seen;
        candidate = build_suffixed(seen);
    }
    (*counts)[candidate] = 1;
    return candidate;
}

inline nlohmann::json bedrock_content_blocks(const std::vector<ContentPart> &parts,
                                             std::map<std::string, int> *doc_name_counts = nullptr)
{
    nlohmann::json blocks = nlohmann::json::array();
    for (const auto &part : parts)
    {
        switch (part.type)
        {
        case ContentPartType::Text:
            if (!part.text.empty())
                blocks.push_back({{"text", part.text}});
            break;
        case ContentPartType::ImageBytes:
        {
            const std::string fmt = mime_to_bedrock_image_format(part.mime_type);
            if (!fmt.empty())
            {
                blocks.push_back({
                    {"image",
                     {{"format", fmt},
                      {"source", {{"bytes", part.data_base64}}}}}});
            }
            else
            {
                blocks.push_back({{"text", part.describe_text()}});
            }
            break;
        }
        case ContentPartType::ImageUrl:
        {
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                const std::string fmt = mime_to_bedrock_image_format(data_mime);
                if (!fmt.empty())
                {
                    blocks.push_back({
                        {"image",
                         {{"format", fmt},
                          {"source", {{"bytes", data_b64}}}}}});
                    break;
                }
            }
            blocks.push_back({{"text", part.describe_text()}});
            break;
        }
        case ContentPartType::DocumentBytes:
        {
            const std::string fmt = mime_to_bedrock_doc_format(part.mime_type);
            if (!fmt.empty())
            {
                blocks.push_back({
                    {"document",
                     {{"format", fmt},
                      {"name", unique_bedrock_doc_name(part.filename, doc_name_counts)},
                      {"source", {{"bytes", part.data_base64}}}}}});
            }
            else
            {
                blocks.push_back({{"text", part.describe_text()}});
            }
            break;
        }
        case ContentPartType::DocumentUrl:
        {
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                const std::string fmt = mime_to_bedrock_doc_format(data_mime);
                if (!fmt.empty())
                {
                    blocks.push_back({
                        {"document",
                         {{"format", fmt},
                          {"name", unique_bedrock_doc_name(part.filename, doc_name_counts)},
                          {"source", {{"bytes", data_b64}}}}}});
                    break;
                }
            }
            blocks.push_back({{"text", part.describe_text()}});
            break;
        }
        case ContentPartType::FileUri:
        {
            if (part.url.rfind("s3://", 0) == 0)
            {
                const std::string mime =
                    part.mime_type.empty() ? infer_mime_type_from_path(part.url) : part.mime_type;
                const std::string img_fmt = mime_to_bedrock_image_format(mime);
                if (!img_fmt.empty())
                {
                    blocks.push_back({
                        {"image",
                         {{"format", img_fmt},
                          {"source", {{"s3Location", {{"uri", part.url}}}}}}}});
                    break;
                }
                const std::string doc_fmt = mime_to_bedrock_doc_format(mime);
                if (!doc_fmt.empty())
                {
                    blocks.push_back({
                        {"document",
                         {{"format", doc_fmt},
                          {"name", unique_bedrock_doc_name(part.url, doc_name_counts)},
                          {"source", {{"s3Location", {{"uri", part.url}}}}}}}});
                    break;
                }
            }
            blocks.push_back({{"text", part.describe_text()}});
            break;
        }
        case ContentPartType::AudioBytes:
            blocks.push_back({{"text", part.describe_text()}});
            break;
        }
    }
    return blocks;
}
#endif

inline nlohmann::json bedrock_messages(const std::vector<nlohmann::json> &messages,
                                       nlohmann::json &system_blocks)
{
    system_blocks = nlohmann::json::array();
    nlohmann::json converted = nlohmann::json::array();
#if AGENT_SDK_HAS_MULTIMODAL
    std::map<std::string, int> doc_name_counts;
#endif

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        const std::string role = json_string_or(message, "role");
        if (role == "system")
        {
            const std::string text = message_content_text(message);
            if (!text.empty())
                system_blocks.push_back({{"text", text}});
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
                    nlohmann::json blocks = bedrock_content_blocks(parts, &doc_name_counts);
                    if (!blocks.empty())
                    {
                        append_bedrock_message(converted, "user", std::move(blocks));
                        continue;
                    }
                }
            }
#endif
            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back({{"text", message_content_text(message)}});
            append_bedrock_message(converted, "user", std::move(blocks));
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json blocks = nlohmann::json::array();

            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (block.is_object() &&
                        json_string_or(block, "type") == "bedrock_reasoning" &&
                        block.contains("reasoningContent") &&
                        block["reasoningContent"].is_object())
                    {
                        blocks.push_back({{"reasoningContent", block["reasoningContent"]}});
                    }
                }
            }

            const std::string text = message_content_text(message);
            if (!text.empty())
                blocks.push_back({{"text", text}});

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

                    nlohmann::json input = nlohmann::json::object();
                    if (function.contains("arguments"))
                    {
                        const auto &args = function["arguments"];
                        if (args.is_string())
                        {
                            nlohmann::json parsed;
                            std::string ignored;
                            if (parse_json_object(args.get<std::string>(), parsed, ignored))
                                input = std::move(parsed);
                        }
                        else if (args.is_object())
                        {
                            input = args;
                        }
                    }

                    std::string id = json_string_or(tool_call, "id");
                    if (id.empty())
                        id = "tooluse_1";

                    blocks.push_back({
                        {"toolUse",
                         {{"toolUseId", std::move(id)},
                          {"name", json_string_or(function, "name")},
                          {"input", std::move(input)}}}});
                }
            }

            append_bedrock_message(converted, "assistant", std::move(blocks));
            continue;
        }

        if (role == "tool")
        {
            std::string id = json_string_or(message, "tool_call_id");
            if (id.empty())
                id = "tooluse_1";

            const std::string raw = message_content_text(message);
            nlohmann::json result_content = nlohmann::json::array();
            nlohmann::json parsed;
            std::string ignored;
            if (!raw.empty())
            {
                if (parse_json_object(raw, parsed, ignored))
                    result_content.push_back({{"json", std::move(parsed)}});
                else
                    result_content.push_back({{"text", raw}});
            }
#if AGENT_SDK_HAS_MULTIMODAL
            const auto media = extract_tool_media_parts(message);
            if (!media.empty())
            {
                for (auto &media_block : bedrock_content_blocks(media, &doc_name_counts))
                    result_content.push_back(std::move(media_block));
            }
#endif
            if (result_content.empty())
                result_content.push_back({{"json", nlohmann::json::object()}});

            nlohmann::json blocks = nlohmann::json::array();
            blocks.push_back({
                {"toolResult",
                 {{"toolUseId", std::move(id)},
                  {"content", std::move(result_content)}}}});
            append_bedrock_message(converted, "user", std::move(blocks));
            continue;
        }
    }

    return converted;
}

inline nlohmann::json bedrock_tool_config(const nlohmann::json &tool_schemas,
                                          const std::optional<std::string> &tool_choice)
{
    nlohmann::json tools = nlohmann::json::array();
    if (tool_schemas.is_array())
    {
        for (const auto &schema : tool_schemas)
        {
            if (!schema.is_object())
                continue;
            if (schema.contains("function") && schema["function"].is_object())
            {
                const auto &function = schema["function"];
                nlohmann::json spec = {
                    {"name", json_string_or(function, "name")},
                    {"inputSchema",
                     {{"json",
                       function.contains("parameters") && !function["parameters"].is_null()
                           ? function["parameters"]
                           : nlohmann::json{{"type", "object"}}}}}};
                const std::string desc = json_string_or(function, "description");
                if (!desc.empty())
                    spec["description"] = desc;
                tools.push_back({{"toolSpec", std::move(spec)}});
            }
            else
            {
                tools.push_back(schema);
            }
        }
    }

    nlohmann::json config = {{"tools", std::move(tools)}};
    if (tool_choice)
    {
        if (*tool_choice == "auto")
            config["toolChoice"] = {{"auto", nlohmann::json::object()}};
        else if (*tool_choice == "required" || *tool_choice == "any")
            config["toolChoice"] = {{"any", nlohmann::json::object()}};
        else if (*tool_choice != "none")
            config["toolChoice"] = {{"tool", {{"name", *tool_choice}}}};
    }
    return config;
}

class BedrockAdapter : public ProviderAdapter
{
public:
    BedrockAdapter(std::string model,
                   std::string api_key,
                   std::string base_url,
                   std::string aws_region = {})
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          aws_region_(std::move(aws_region))
    {
    }

    LlmProvider kind() const override { return LlmProvider::BEDROCK; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        const std::string region = resolve_bedrock_region(aws_region_, base_url_, options);
        request.url = bedrock_endpoint(base_url_, model_, region);

        nlohmann::json system_blocks;
        nlohmann::json converted = bedrock_messages(messages, system_blocks);

        nlohmann::json body = nlohmann::json::object();
        body["messages"] = std::move(converted);

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (!run_options.response_format && options.model.response_format)
        {
            const auto &rf = *options.model.response_format;
            if (rf.kind == structured::ResponseFormatKind::JsonObject &&
                options.extra_body.count("outputConfig") == 0)
            {
                if (!system_blocks.is_array())
                    system_blocks = nlohmann::json::array();
                system_blocks.push_back(
                    {{"text", "Respond with a valid JSON object only. Do not include markdown fences or extra prose."}});
            }
            else if (rf.kind == structured::ResponseFormatKind::JsonSchema)
            {
                const nlohmann::json effective_schema =
                    rf.strict ? structured::normalize_strict_object_schema(rf.schema)
                              : rf.schema;
                nlohmann::json js_cfg = {
                    {"schema", safe_json_dump(effective_schema)},
                    {"name", rf.name}};
                if (!rf.description.empty())
                    js_cfg["description"] = rf.description;
                body["outputConfig"] = {
                    {"textFormat",
                     {{"type", "json_schema"},
                      {"structure", {{"jsonSchema", std::move(js_cfg)}}}}}};
            }
        }
#endif

        if (!system_blocks.empty())
            body["system"] = std::move(system_blocks);

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["toolConfig"] = bedrock_tool_config(tool_schemas, options.model.tool_choice);

        nlohmann::json inference_config = nlohmann::json::object();
        if (options.model.temperature)
            inference_config["temperature"] = *options.model.temperature;
        if (options.model.top_p)
            inference_config["topP"] = *options.model.top_p;
        if (options.model.max_tokens)
            inference_config["maxTokens"] = *options.model.max_tokens;
        else if (options.model.enable_thinking && *options.model.enable_thinking)
            inference_config["maxTokens"] = 4096;
        if (!options.model.stop.empty())
            inference_config["stopSequences"] = options.model.stop;
        if (!inference_config.empty())
            body["inferenceConfig"] = std::move(inference_config);

        auto has_thinking_field = [](const std::map<std::string, nlohmann::json> &extra,
                                     const char *field) -> bool
        {
            const auto it = extra.find("additionalModelRequestFields");
            if (it == extra.end() || !it->second.is_object() ||
                !it->second.contains("thinking") || !it->second["thinking"].is_object())
            {
                return false;
            }
            return it->second["thinking"].contains(field);
        };
        const bool options_explicit_budget = has_thinking_field(options.extra_body, "budget_tokens");
        const bool run_explicit_budget = has_thinking_field(run_options.extra_body, "budget_tokens");
        const bool run_overrides_type = has_thinking_field(run_options.extra_body, "type");
        const bool explicit_budget =
            run_explicit_budget || (options_explicit_budget && !run_overrides_type);

        if (options.model.enable_thinking && *options.model.enable_thinking)
        {
            const int max_tokens = options.model.max_tokens.value_or(4096);
            body["additionalModelRequestFields"]["thinking"] = {
                {"type", "enabled"},
                {"budget_tokens", std::max(1024, max_tokens / 2)}};
        }

        apply_extra_body(body, options.extra_body);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (run_options.response_format)
        {
            if (body.contains("outputConfig") && body["outputConfig"].is_object())
            {
                body["outputConfig"].erase("textFormat");
                if (body["outputConfig"].empty())
                    body.erase("outputConfig");
            }
            const auto &rf = *run_options.response_format;
            if (rf.kind == structured::ResponseFormatKind::JsonSchema)
            {
                const nlohmann::json effective_schema =
                    rf.strict ? structured::normalize_strict_object_schema(rf.schema)
                              : rf.schema;
                nlohmann::json js_cfg = {
                    {"schema", safe_json_dump(effective_schema)},
                    {"name", rf.name}};
                if (!rf.description.empty())
                    js_cfg["description"] = rf.description;
                if (!body.contains("outputConfig") || !body["outputConfig"].is_object())
                    body["outputConfig"] = nlohmann::json::object();
                body["outputConfig"]["textFormat"] = {
                    {"type", "json_schema"},
                    {"structure", {{"jsonSchema", std::move(js_cfg)}}}};
            }
            else if (rf.kind == structured::ResponseFormatKind::JsonObject &&
                     run_options.extra_body.count("outputConfig") == 0)
            {
                if (!body.contains("system") || !body["system"].is_array())
                    body["system"] = nlohmann::json::array();
                body["system"].push_back(
                    {{"text", "Respond with a valid JSON object only. Do not include markdown fences or extra prose."}});
            }
        }
#endif
        apply_extra_body(body, run_options.extra_body);

        if (body.contains("additionalModelRequestFields") &&
            body["additionalModelRequestFields"].is_object() &&
            body["additionalModelRequestFields"].contains("thinking") &&
            body["additionalModelRequestFields"]["thinking"].is_object())
        {
            auto &thinking = body["additionalModelRequestFields"]["thinking"];
            const std::string thinking_type = json_string_or(thinking, "type");
            if (thinking_type == "enabled")
            {
                if (options.model.enable_thinking && *options.model.enable_thinking &&
                    !explicit_budget)
                {
                    int effective_max_tokens = 4096;
                    if (body.contains("inferenceConfig") && body["inferenceConfig"].is_object())
                        effective_max_tokens = json_int_or(body["inferenceConfig"], "maxTokens", 4096);
                    if (effective_max_tokens > 1024)
                    {
                        thinking["budget_tokens"] = std::min(
                            std::max(1024, effective_max_tokens / 2),
                            effective_max_tokens - 1);
                    }
                }
            }
            else if (!explicit_budget)
            {
                thinking.erase("budget_tokens");
            }
        }

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        request.headers["Accept"] = "application/vnd.amazon.eventstream";

        const bool use_sigv4 =
            !options.cloud.aws_access_key_id.empty() &&
            !options.cloud.aws_secret_access_key.empty();
        if (!use_sigv4 && !api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    void finalize_http_request(HttpRequest &request,
                               const AgentOptions &options,
                               const RunOptions & /*run_options*/) const override
    {
        if (options.cloud.aws_access_key_id.empty() ||
            options.cloud.aws_secret_access_key.empty())
        {
            return;
        }

        const std::string region = resolve_bedrock_region(aws_region_, base_url_, options);
        sign_aws_sigv4(request.method,
                       request.url,
                       request.headers,
                       request.body,
                       options.cloud.aws_access_key_id,
                       options.cloud.aws_secret_access_key,
                       options.cloud.aws_session_token,
                       region,
                       "bedrock");
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override;

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    std::string aws_region_;
};

class BedrockStreamDecoder : public StreamDecoder
{
public:
    explicit BedrockStreamDecoder(StreamCallbacks callbacks)
        : callbacks_(std::move(callbacks)),
          parser_(
              [this](const EventStreamFrame &frame) { handle_frame(frame); },
              [this](const std::string &err) { set_framing_error(err); })
    {
    }

    void feed(const char *data, std::size_t size) override
    {
        parser_.feed(data, size);
    }

    ProviderTurn finish() override
    {
        parser_.flush();
        while (!reasoning_.empty())
            finalize_reasoning(reasoning_.begin()->first);
        while (!tools_.empty())
            finalize_tool(tools_.begin()->first);
        return std::move(turn_);
    }

private:
    struct AccumulatedTool
    {
        std::string id;
        std::string name;
        std::string partial_json;
    };

    struct AccumulatedReasoning
    {
        std::string text;
        std::string signature;
        std::string redacted;
    };

    static std::string header_or(const EventStreamFrame &frame, const char *name)
    {
        const auto it = frame.headers.find(name);
        return it == frame.headers.end() ? std::string{} : it->second;
    }

    void set_framing_error(const std::string &message)
    {
        if (!turn_.error.has_value())
        {
            Error error;
            error.code = ErrorCode::InvalidResponse;
            error.message = message;
            turn_.error = std::move(error);
        }
    }

    void handle_exception_frame(const std::string &exception_type,
                                const std::string &header_message,
                                const std::string &payload)
    {
        Error error;
        error.code = ErrorCode::InvalidResponse;
        error.detail = exception_type;
        if (!header_message.empty())
            error.message = header_message;
        else if (!exception_type.empty())
            error.message = exception_type;
        else
            error.message = "Bedrock stream error";

        if (!payload.empty())
        {
            try
            {
                const nlohmann::json parsed = nlohmann::json::parse(payload);
                if (parsed.is_object())
                {
                    const std::string msg = json_string_or(parsed, "message");
                    if (!msg.empty())
                        error.message = msg;
                }
            }
            catch (const std::exception &)
            {
            }
        }

        const std::string lower_type = to_lower_ascii(exception_type);
        if (lower_type.find("throttling") != std::string::npos)
        {
            error.code = ErrorCode::RateLimited;
            error.http_status = 429;
            error.retryable = true;
        }
        else if (lower_type.find("accessdenied") != std::string::npos ||
                 lower_type.find("unrecognizedclient") != std::string::npos ||
                 lower_type.find("invalidsignature") != std::string::npos)
        {
            error.code = ErrorCode::AuthError;
            error.http_status = 403;
            error.retryable = false;
        }
        else if (lower_type.find("internalserver") != std::string::npos ||
                 lower_type.find("serviceunavailable") != std::string::npos)
        {
            error.code = ErrorCode::ServerError;
            error.http_status = 500;
            error.retryable = true;
        }

        turn_.error = std::move(error);
    }

    void handle_frame(const EventStreamFrame &frame)
    {
        const std::string msg_type = header_or(frame, ":message-type");
        if (msg_type == "exception" || msg_type == "error")
        {
            std::string err_type = header_or(frame, ":exception-type");
            if (err_type.empty())
                err_type = header_or(frame, ":error-code");
            handle_exception_frame(err_type, header_or(frame, ":error-message"), frame.payload);
            return;
        }

        if (frame.payload.empty())
            return;

        nlohmann::json chunk;
        try
        {
            chunk = nlohmann::json::parse(frame.payload);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed Bedrock EventStream payload: {}", e.what());
            return;
        }
        if (!chunk.is_object())
            return;

        const std::string event_type = header_or(frame, ":event-type");

        if (event_type == "contentBlockStart")
        {
            const std::size_t index = json_size_or(chunk, "contentBlockIndex", 0);
            if (chunk.contains("start") && chunk["start"].is_object() &&
                chunk["start"].contains("toolUse") && chunk["start"]["toolUse"].is_object())
            {
                const auto &tu = chunk["start"]["toolUse"];
                AccumulatedTool tool;
                tool.id = json_string_or(tu, "toolUseId");
                if (tool.id.empty())
                    tool.id = "tooluse_" + std::to_string(index);
                tool.name = json_string_or(tu, "name");
                tools_[index] = std::move(tool);
            }
            return;
        }

        if (event_type == "contentBlockDelta")
        {
            const std::size_t index = json_size_or(chunk, "contentBlockIndex", 0);
            if (!chunk.contains("delta") || !chunk["delta"].is_object())
                return;
            const auto &delta = chunk["delta"];

            if (delta.contains("text") && delta["text"].is_string())
            {
                const std::string text = delta["text"].get<std::string>();
                if (!text.empty())
                {
                    turn_.text += text;
                    if (callbacks_.on_text)
                        callbacks_.on_text(text);
                }
            }

            if (delta.contains("toolUse") && delta["toolUse"].is_object() &&
                delta["toolUse"].contains("input"))
            {
                const auto &input = delta["toolUse"]["input"];
                if (input.is_string())
                    tools_[index].partial_json += input.get<std::string>();
                else if (!input.is_null())
                    tools_[index].partial_json += safe_json_dump(input);
            }

            if (delta.contains("reasoningContent") && delta["reasoningContent"].is_object())
            {
                const auto &rc = delta["reasoningContent"];
                auto &acc = reasoning_[index];
                const std::string rtext = json_string_or(rc, "text");
                if (!rtext.empty())
                {
                    acc.text += rtext;
                    turn_.thinking += rtext;
                    if (callbacks_.on_thinking)
                        callbacks_.on_thinking(rtext);
                }
                const std::string sig = json_string_or(rc, "signature");
                if (!sig.empty())
                    acc.signature += sig;
                const std::string redacted = json_string_or(rc, "redactedContent");
                if (!redacted.empty())
                    acc.redacted = redacted;
            }
            return;
        }

        if (event_type == "contentBlockStop")
        {
            const std::size_t index = json_size_or(chunk, "contentBlockIndex", 0);
            finalize_reasoning(index);
            finalize_tool(index);
            return;
        }

        if (event_type == "messageStop")
        {
            const std::string stop = json_string_or(chunk, "stopReason");
            turn_.finish_reason = stop.empty() ? std::string("end_turn") : stop;
            return;
        }

        if (event_type == "metadata")
        {
            if (chunk.contains("usage") && chunk["usage"].is_object())
            {
                const auto &u = chunk["usage"];
                Usage parsed;
                parsed.prompt_tokens = json_token_count_or(u, "inputTokens", 0);
                parsed.completion_tokens = json_token_count_or(u, "outputTokens", 0);
                parsed.total_tokens = json_token_count_or(u, "totalTokens", 0);
                if (parsed.total_tokens == 0)
                    parsed.total_tokens =
                        saturating_add_int(parsed.prompt_tokens, parsed.completion_tokens);
                turn_.usage = parsed;
            }
            return;
        }
    }

    void finalize_reasoning(std::size_t index)
    {
        const auto it = reasoning_.find(index);
        if (it == reasoning_.end())
            return;

        AccumulatedReasoning acc = std::move(it->second);
        reasoning_.erase(it);

        if (!acc.signature.empty() && !acc.text.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "bedrock_reasoning"},
                {"reasoningContent",
                 {{"reasoningText", {{"text", acc.text}, {"signature", acc.signature}}}}}});
        }
        else if (!acc.redacted.empty())
        {
            turn_.thinking_blocks.push_back({
                {"type", "bedrock_reasoning"},
                {"reasoningContent", {{"redactedContent", acc.redacted}}}});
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
        call.arguments = trim_copy(tool.partial_json).empty() ? "{}" : std::move(tool.partial_json);
        turn_.tool_calls.push_back(std::move(call));
    }

    StreamCallbacks callbacks_;
    AwsEventStreamParser parser_;
    ProviderTurn turn_;
    std::map<std::size_t, AccumulatedTool> tools_;
    std::map<std::size_t, AccumulatedReasoning> reasoning_;
};

inline std::unique_ptr<StreamDecoder> BedrockAdapter::create_decoder(
    const StreamCallbacks &callbacks) const
{
    return std::make_unique<BedrockStreamDecoder>(callbacks);
}

} // namespace detail
} // namespace agent_sdk
