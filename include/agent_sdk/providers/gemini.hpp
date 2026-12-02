/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <map>
#include <memory>
#include <set>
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

inline std::string strip_models_prefix(const std::string &model)
{
    if (model.rfind("models/", 0) == 0)
        return model.substr(7);
    return model;
}

inline std::string gemini_endpoint(const std::string &base_url, const std::string &model)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);

    std::string url = base;
    if (base.find(":streamGenerateContent") == std::string::npos &&
        base.find(":generateContent") == std::string::npos)
    {
        const std::string clean_model = strip_models_prefix(model);
        url = join_url(base, "models/" + url_encode(clean_model) + ":streamGenerateContent");
    }

    if (!has_query_param(query, "alt"))
        query += (query.empty() ? "?alt=sse" : "&alt=sse");

    return url + query;
}

inline void append_gemini_content(nlohmann::json &contents,
                                  const std::string &role,
                                  nlohmann::json parts)
{
    if (parts.empty())
        return;
    if (contents.is_array() && !contents.empty() &&
        json_string_or(contents.back(), "role") == role)
    {
        auto &existing = contents.back()["parts"];
        if (existing.is_array())
        {
            for (auto &part : parts)
                existing.push_back(std::move(part));
            return;
        }
    }
    contents.push_back({{"role", role}, {"parts", std::move(parts)}});
}

inline nlohmann::json gemini_tools(const nlohmann::json &tool_schemas)
{
    nlohmann::json declarations = nlohmann::json::array();
    if (tool_schemas.is_array())
    {
        for (const auto &schema : tool_schemas)
        {
            if (!schema.is_object())
                continue;
            if (schema.contains("function") && schema["function"].is_object())
            {
                const auto &function = schema["function"];
                nlohmann::json decl = {
                    {"name", json_string_or(function, "name")},
                    {"description", json_string_or(function, "description")}};
                if (function.contains("parameters") && function["parameters"].is_object())
                {
                    nlohmann::json params = function["parameters"];
                    if (!params.contains("type"))
                        params["type"] = "object";
                    const bool is_object_schema =
                        to_lower_ascii(json_string_or(params, "type")) == "object";
                    const bool empty_properties =
                        !params.contains("properties") ||
                        (params["properties"].is_object() && params["properties"].empty());
                    if (!is_object_schema || !empty_properties)
                        decl["parameters"] = std::move(params);
                }
                declarations.push_back(std::move(decl));
            }
            else
            {
                declarations.push_back(schema);
            }
        }
    }
    return nlohmann::json::array({{{"functionDeclarations", std::move(declarations)}}});
}

inline nlohmann::json gemini_tool_config(const std::string &choice)
{
    if (choice == "auto")
        return {{"functionCallingConfig", {{"mode", "AUTO"}}}};
    if (choice == "required" || choice == "any")
        return {{"functionCallingConfig", {{"mode", "ANY"}}}};
    if (choice == "none")
        return {{"functionCallingConfig", {{"mode", "NONE"}}}};
    return {{"functionCallingConfig",
             {{"mode", "ANY"}, {"allowedFunctionNames", nlohmann::json::array({choice})}}}};
}

#if AGENT_SDK_HAS_MULTIMODAL
inline std::string normalize_gemini_mime(const std::string &mime)
{
    std::string clean = normalize_mime_type(mime);
    if (clean == "image/jpg")
        clean = "image/jpeg";
    return clean;
}

inline nlohmann::json gemini_parts_from_content(const std::vector<ContentPart> &parts)
{
    nlohmann::json out = nlohmann::json::array();
    for (const auto &part : parts)
    {
        switch (part.type)
        {
        case ContentPartType::Text:
            out.push_back({{"text", part.text}});
            break;
        case ContentPartType::ImageBytes:
        case ContentPartType::AudioBytes:
        case ContentPartType::DocumentBytes:
            out.push_back({
                {"inlineData",
                 {{"mimeType", normalize_gemini_mime(part.mime_type)},
                  {"data", part.data_base64}}}});
            break;
        case ContentPartType::ImageUrl:
        {
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                out.push_back({
                    {"inlineData",
                     {{"mimeType", normalize_gemini_mime(data_mime)}, {"data", data_b64}}}});
            }
            else
            {
                const std::string mime = normalize_gemini_mime(
                    !part.mime_type.empty() ? part.mime_type : infer_mime_type_from_path(part.url));
                if (!mime.empty())
                {
                    out.push_back({
                        {"fileData", {{"fileUri", part.url}, {"mimeType", mime}}}});
                }
                else
                {
                    out.push_back({{"text", part.describe_text()}});
                }
            }
            break;
        }
        case ContentPartType::DocumentUrl:
        {
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                out.push_back({
                    {"inlineData",
                     {{"mimeType", normalize_gemini_mime(data_mime)}, {"data", data_b64}}}});
            }
            else
            {
                std::string mime = normalize_gemini_mime(
                    !part.mime_type.empty() ? part.mime_type : infer_mime_type_from_path(part.url));
                if (mime.empty())
                    mime = "application/pdf";
                out.push_back({
                    {"fileData", {{"fileUri", part.url}, {"mimeType", mime}}}});
            }
            break;
        }
        case ContentPartType::FileUri:
        {
            nlohmann::json fd = {{"fileUri", part.url}};
            const std::string mime = normalize_gemini_mime(
                !part.mime_type.empty() ? part.mime_type : infer_mime_type_from_path(part.url));
            if (!mime.empty())
                fd["mimeType"] = mime;
            out.push_back({{"fileData", std::move(fd)}});
            break;
        }
        }
    }
    return out;
}
#endif

inline nlohmann::json gemini_build_body(const std::vector<nlohmann::json> &messages,
                                        const nlohmann::json &tool_schemas,
                                        const AgentOptions &options,
                                        const RunOptions &run_options,
                                        bool include_call_ids = true)
{
    std::vector<std::string> system_parts;
    nlohmann::json contents = nlohmann::json::array();
    std::map<std::string, std::string> tool_call_names;
    std::set<std::string> synthetic_ids;
#if AGENT_SDK_HAS_MULTIMODAL
    nlohmann::json pending_tool_media = nlohmann::json::array();
    auto flush_tool_media = [&]()
    {
        if (pending_tool_media.empty())
            return;
        append_gemini_content(contents, "user", std::move(pending_tool_media));
        pending_tool_media = nlohmann::json::array();
    };
#endif

    for (const auto &message : messages)
    {
        if (!message.is_object())
            continue;

        const std::string role = json_string_or(message, "role");
#if AGENT_SDK_HAS_MULTIMODAL
        if (role != "tool")
            flush_tool_media();
#endif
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
                const auto content_parts = content_parts_from_json(message["content"]);
                if (!content_parts.empty())
                {
                    append_gemini_content(
                        contents, "user", gemini_parts_from_content(content_parts));
                    continue;
                }
            }
#endif
            nlohmann::json parts = nlohmann::json::array();
            parts.push_back({{"text", message_content_text(message)}});
            append_gemini_content(contents, "user", std::move(parts));
            continue;
        }

        if (role == "assistant")
        {
            nlohmann::json parts = nlohmann::json::array();
            std::map<std::string, std::string> call_signatures;
            std::string text_sig;

            if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
            {
                for (const auto &block : message["thinking_blocks"])
                {
                    if (!block.is_object() ||
                        json_string_or(block, "provider") != "gemini")
                    {
                        continue;
                    }
                    const std::string block_type = json_string_or(block, "type");
                    if (block_type == "thought_part")
                    {
                        nlohmann::json thought_part = {
                            {"thought", true},
                            {"text", json_string_or(block, "text")}};
                        const std::string sig = json_string_or(block, "thoughtSignature");
                        if (!sig.empty())
                            thought_part["thoughtSignature"] = sig;
                        parts.push_back(std::move(thought_part));
                    }
                    else if (block_type == "text_signature")
                    {
                        const std::string sig = json_string_or(block, "thoughtSignature");
                        if (!sig.empty())
                            text_sig = sig;
                    }
                    else if (block_type == "tool_call_signature")
                    {
                        const std::string id = json_string_or(block, "id");
                        const std::string sig = json_string_or(block, "thoughtSignature");
                        if (!id.empty() && !sig.empty())
                            call_signatures[id] = sig;
                    }
                    else if (block_type == "synthetic_call_id")
                    {
                        const std::string id = json_string_or(block, "id");
                        if (!id.empty())
                            synthetic_ids.insert(id);
                    }
                }
            }

            const std::string text = message_content_text(message);
            if (!text.empty() || !text_sig.empty())
            {
                nlohmann::json text_part = {{"text", text}};
                if (!text_sig.empty())
                    text_part["thoughtSignature"] = text_sig;
                parts.push_back(std::move(text_part));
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

                    const std::string id = json_string_or(tool_call, "id");
                    const std::string name = json_string_or(function, "name");
                    if (!id.empty() && !name.empty())
                        tool_call_names[id] = name;

                    nlohmann::json args_obj = nlohmann::json::object();
                    if (function.contains("arguments"))
                    {
                        const auto &args = function["arguments"];
                        if (args.is_string())
                        {
                            nlohmann::json parsed;
                            std::string ignored;
                            if (parse_json_object(args.get<std::string>(), parsed, ignored))
                                args_obj = std::move(parsed);
                        }
                        else if (args.is_object())
                        {
                            args_obj = args;
                        }
                    }

                    nlohmann::json fc = {{"name", name}, {"args", std::move(args_obj)}};
                    if (include_call_ids && !id.empty() && synthetic_ids.count(id) == 0)
                        fc["id"] = id;

                    nlohmann::json part = {{"functionCall", std::move(fc)}};
                    const auto sig_it = call_signatures.find(id);
                    if (sig_it != call_signatures.end())
                        part["thoughtSignature"] = sig_it->second;

                    parts.push_back(std::move(part));
                }
            }

            append_gemini_content(contents, "model", std::move(parts));
            continue;
        }

        if (role == "tool")
        {
            const std::string call_id = json_string_or(message, "tool_call_id");
            std::string name;
            const auto name_it = tool_call_names.find(call_id);
            if (name_it != tool_call_names.end())
                name = name_it->second;
            if (name.empty())
                name = json_string_or(message, "name", "tool");

            const std::string raw = message_content_text(message);
            nlohmann::json response_obj;
            std::string ignored;
            if (!raw.empty() && parse_json_object(raw, response_obj, ignored))
            {
                // parsed JSON object used directly
            }
            else
            {
                response_obj = {{"result", raw}};
            }

            nlohmann::json fr = {{"name", name}, {"response", std::move(response_obj)}};
            if (include_call_ids && !call_id.empty() && synthetic_ids.count(call_id) == 0)
                fr["id"] = call_id;

            nlohmann::json parts = nlohmann::json::array();
            parts.push_back({{"functionResponse", std::move(fr)}});
            append_gemini_content(contents, "user", std::move(parts));
#if AGENT_SDK_HAS_MULTIMODAL
            const auto media = extract_tool_media_parts(message);
            if (!media.empty())
            {
                for (auto &media_part : gemini_parts_from_content(media))
                    pending_tool_media.push_back(std::move(media_part));
            }
#endif
            continue;
        }
    }

#if AGENT_SDK_HAS_MULTIMODAL
    flush_tool_media();
#endif

    nlohmann::json body = nlohmann::json::object();
    if (!system_parts.empty())
    {
        std::string combined_system;
        for (std::size_t i = 0; i < system_parts.size(); ++i)
        {
            if (i > 0)
                combined_system += "\n\n";
            combined_system += system_parts[i];
        }
        body["systemInstruction"] = {{"parts", nlohmann::json::array({{{"text", combined_system}}})}};
    }

    body["contents"] = std::move(contents);

    if (!tool_schemas.empty() || options.include_tools_when_empty)
        body["tools"] = gemini_tools(tool_schemas);

    if (options.model.tool_choice)
        body["toolConfig"] = gemini_tool_config(*options.model.tool_choice);

    nlohmann::json generation_config = nlohmann::json::object();
    if (options.model.temperature)
        generation_config["temperature"] = *options.model.temperature;
    if (options.model.top_p)
        generation_config["topP"] = *options.model.top_p;
    if (options.model.max_tokens)
        generation_config["maxOutputTokens"] = *options.model.max_tokens;
    if (!options.model.stop.empty())
        generation_config["stopSequences"] = options.model.stop;
    if (options.model.enable_thinking)
    {
        if (*options.model.enable_thinking)
            generation_config["thinkingConfig"] = {{"includeThoughts", true}};
        else
            generation_config["thinkingConfig"] = {{"thinkingBudget", 0}};
    }
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    if (options.model.response_format &&
        options.model.response_format->kind != structured::ResponseFormatKind::Text)
    {
        const auto &rf = *options.model.response_format;
        generation_config["responseMimeType"] = "application/json";
        if (rf.kind == structured::ResponseFormatKind::JsonSchema)
        {
            generation_config["responseJsonSchema"] =
                rf.strict ? structured::normalize_strict_object_schema(rf.schema) : rf.schema;
        }
    }
#endif
    if (!generation_config.empty())
        body["generationConfig"] = std::move(generation_config);

    apply_extra_body(body, options.extra_body);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    if (run_options.response_format)
    {
        const auto &rf = *run_options.response_format;
        if (rf.kind == structured::ResponseFormatKind::Text)
        {
            if (body.contains("generationConfig") && body["generationConfig"].is_object())
            {
                body["generationConfig"].erase("responseMimeType");
                body["generationConfig"].erase("responseJsonSchema");
                if (body["generationConfig"].empty())
                    body.erase("generationConfig");
            }
        }
        else
        {
            if (!body.contains("generationConfig") || !body["generationConfig"].is_object())
                body["generationConfig"] = nlohmann::json::object();
            body["generationConfig"]["responseMimeType"] = "application/json";
            if (rf.kind == structured::ResponseFormatKind::JsonSchema)
            {
                body["generationConfig"]["responseJsonSchema"] =
                    rf.strict ? structured::normalize_strict_object_schema(rf.schema) : rf.schema;
            }
            else
            {
                body["generationConfig"].erase("responseJsonSchema");
            }
        }
    }
#endif
    apply_extra_body(body, run_options.extra_body);

    return body;
}

class GeminiStreamDecoder : public StreamDecoder
{
public:
    explicit GeminiStreamDecoder(StreamCallbacks callbacks)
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
        flush_pending_thought();
        return std::move(turn_);
    }

private:
    void flush_pending_thought()
    {
        if (!in_thought_)
            return;
        if (!pending_thought_sig_.empty())
        {
            turn_.thinking_blocks.push_back({
                {"provider", "gemini"},
                {"type", "thought_part"},
                {"text", pending_thought_text_},
                {"thoughtSignature", pending_thought_sig_}});
        }
        in_thought_ = false;
        pending_thought_text_.clear();
        pending_thought_sig_.clear();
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
            logf(LogLevel::Warning, "ignoring malformed Gemini stream chunk: {}", e.what());
            return;
        }

        if (chunk.is_array() && !chunk.empty())
            chunk = chunk[0];
        if (!chunk.is_object())
            return;

        if (chunk.contains("error") && !chunk["error"].is_null())
        {
            set_error(chunk["error"]);
            return;
        }

        if (chunk.contains("usageMetadata") && chunk["usageMetadata"].is_object())
            parse_usage(chunk["usageMetadata"]);

        if (chunk.contains("candidates") && chunk["candidates"].is_array() &&
            !chunk["candidates"].empty() && chunk["candidates"][0].is_object())
        {
            const auto &candidate = chunk["candidates"][0];
            if (candidate.contains("content") && candidate["content"].is_object() &&
                candidate["content"].contains("parts") &&
                candidate["content"]["parts"].is_array())
            {
                for (const auto &part : candidate["content"]["parts"])
                {
                    if (!part.is_object())
                        continue;

                    if (json_bool_or(part, "thought", false))
                    {
                        const std::string thinking = json_string_or(part, "text");
                        const std::string sig = json_string_or(part, "thoughtSignature");
                        if (!thinking.empty())
                        {
                            turn_.thinking += thinking;
                            if (callbacks_.on_thinking)
                                callbacks_.on_thinking(thinking);
                        }
                        in_thought_ = true;
                        pending_thought_text_ += thinking;
                        if (!sig.empty())
                        {
                            pending_thought_sig_ = sig;
                            flush_pending_thought();
                        }
                        continue;
                    }

                    flush_pending_thought();

                    if (part.contains("text") && part["text"].is_string())
                    {
                        const std::string text = part["text"].get<std::string>();
                        if (!text.empty())
                        {
                            turn_.text += text;
                            if (callbacks_.on_text)
                                callbacks_.on_text(text);
                        }
                    }

                    const std::string part_sig = json_string_or(part, "thoughtSignature");
                    if (!part_sig.empty() && !part.contains("functionCall"))
                    {
                        turn_.thinking_blocks.push_back({
                            {"provider", "gemini"},
                            {"type", "text_signature"},
                            {"thoughtSignature", part_sig}});
                    }

                    if (part.contains("functionCall") && part["functionCall"].is_object())
                    {
                        const auto &fc = part["functionCall"];
                        const std::string name = json_string_or(fc, "name");
                        if (name.empty())
                            continue;

                        ToolCall call;
                        call.name = name;
                        call.id = json_string_or(fc, "id");
                        const bool synthetic_id = call.id.empty();
                        if (synthetic_id)
                        {
                            call.id = "gemini_" + call.name + "_" +
                                      std::to_string(tool_call_counter_);
                            turn_.thinking_blocks.push_back({
                                {"provider", "gemini"},
                                {"type", "synthetic_call_id"},
                                {"id", call.id}});
                        }
                        ++tool_call_counter_;

                        if (!fc.contains("args") || fc["args"].is_null())
                        {
                            call.arguments = "{}";
                        }
                        else if (fc["args"].is_string())
                        {
                            call.arguments = fc["args"].get<std::string>();
                            if (call.arguments.empty())
                                call.arguments = "{}";
                        }
                        else
                        {
                            call.arguments = safe_json_dump(fc["args"]);
                        }

                        if (!part_sig.empty())
                        {
                            turn_.thinking_blocks.push_back({
                                {"provider", "gemini"},
                                {"type", "tool_call_signature"},
                                {"id", call.id},
                                {"thoughtSignature", part_sig}});
                        }

                        turn_.tool_calls.push_back(std::move(call));
                    }
                }
            }

            const std::string finish_reason = json_string_or(candidate, "finishReason");
            if (!finish_reason.empty())
                turn_.finish_reason = finish_reason;
        }
        else if (chunk.contains("promptFeedback") && chunk["promptFeedback"].is_object())
        {
            const std::string block_reason =
                json_string_or(chunk["promptFeedback"], "blockReason");
            if (!block_reason.empty() && !turn_.error.has_value())
            {
                Error error;
                error.code = ErrorCode::InvalidResponse;
                error.message = "Gemini prompt blocked";
                error.detail = block_reason;
                turn_.error = std::move(error);
            }
        }
    }

    void parse_usage(const nlohmann::json &usage)
    {
        Usage parsed;
        parsed.prompt_tokens = json_token_count_or(usage, "promptTokenCount", 0);
        const int candidates_tokens = json_token_count_or(usage, "candidatesTokenCount", 0);
        const int thoughts_tokens = json_token_count_or(usage, "thoughtsTokenCount", 0);
        parsed.completion_tokens = saturating_add_int(candidates_tokens, thoughts_tokens);
        parsed.total_tokens = json_token_count_or(usage, "totalTokenCount", 0);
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
            error.message = json_string_or(error_value, "message", "Gemini stream error");
            error.http_status = json_int_or(error_value, "code", 0);
            error.detail = json_string_or(error_value, "status");
            if (error.http_status == 429 || error.detail == "RESOURCE_EXHAUSTED")
            {
                error.code = ErrorCode::RateLimited;
                error.retryable = true;
            }
        }
        else
        {
            error.message = "Gemini stream error";
        }
        turn_.error = std::move(error);
    }

    StreamCallbacks callbacks_;
    SseParser parser_;
    ProviderTurn turn_;
    std::size_t tool_call_counter_ = 0;
    bool in_thought_ = false;
    std::string pending_thought_text_;
    std::string pending_thought_sig_;
};

class GeminiAdapter : public ProviderAdapter
{
public:
    GeminiAdapter(std::string model,
                  std::string api_key,
                  std::string base_url)
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url))
    {
    }

    LlmProvider kind() const override { return LlmProvider::GEMINI; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = gemini_endpoint(base_url_, model_);
        request.body = gemini_build_body(messages, tool_schemas, options, run_options);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["x-goog-api-key"] = api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        return std::make_unique<GeminiStreamDecoder>(callbacks);
    }

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
};

} // namespace detail
} // namespace agent_sdk
