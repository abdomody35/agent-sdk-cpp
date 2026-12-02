/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/config.hpp"
#include "agent_sdk/detail/base64.hpp"
#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/content.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/options.hpp"
#include "agent_sdk/structured/schema.hpp"

namespace agent_sdk
{
namespace detail
{

inline nlohmann::json openai_tool_choice(const std::string &choice)
{
    if (choice == "auto" || choice == "none")
        return nlohmann::json(choice);
    if (choice == "required" || choice == "any")
        return nlohmann::json("required");
    return {{"type", "function"}, {"function", {{"name", choice}}}};
}

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
inline const structured::ResponseFormat *effective_response_format(
    const AgentOptions &options,
    const RunOptions &run_options)
{
    const structured::ResponseFormat *rf = nullptr;
    if (run_options.response_format)
        rf = &(*run_options.response_format);
    else if (options.model.response_format)
        rf = &(*options.model.response_format);

    if (!rf || rf->kind == structured::ResponseFormatKind::Text)
        return nullptr;
    return rf;
}

inline nlohmann::json openai_response_format_json(const structured::ResponseFormat &rf)
{
    if (rf.kind == structured::ResponseFormatKind::JsonObject)
        return {{"type", "json_object"}};

    nlohmann::json schema =
        rf.strict ? structured::normalize_strict_object_schema(rf.schema) : rf.schema;
    nlohmann::json js = {
        {"name", rf.name},
        {"schema", std::move(schema)},
        {"strict", rf.strict}};
    if (!rf.description.empty())
        js["description"] = rf.description;
    return {{"type", "json_schema"}, {"json_schema", std::move(js)}};
}

inline nlohmann::json openai_responses_text_format_json(const structured::ResponseFormat &rf)
{
    if (rf.kind == structured::ResponseFormatKind::JsonObject)
        return {{"type", "json_object"}};

    nlohmann::json schema =
        rf.strict ? structured::normalize_strict_object_schema(rf.schema) : rf.schema;
    nlohmann::json fmt = {
        {"type", "json_schema"},
        {"name", rf.name},
        {"schema", std::move(schema)},
        {"strict", rf.strict}};
    if (!rf.description.empty())
        fmt["description"] = rf.description;
    return fmt;
}
#endif

inline void apply_model_settings(nlohmann::json &body, const ModelSettings &settings)
{
    if (settings.temperature)
        body["temperature"] = *settings.temperature;
    if (settings.top_p)
        body["top_p"] = *settings.top_p;
    if (settings.max_tokens)
        body["max_tokens"] = *settings.max_tokens;
    if (!settings.stop.empty())
        body["stop"] = settings.stop;
    if (settings.tool_choice && !settings.tool_choice->empty())
        body["tool_choice"] = openai_tool_choice(*settings.tool_choice);
    if (settings.enable_thinking)
        body["enable_thinking"] = *settings.enable_thinking;
}

inline void merge_extra_body_value(nlohmann::json &target,
                                   const nlohmann::json &overlay,
                                   const std::string &key)
{
    // Tagged format unions must replace cleanly instead of inheriting stale sibling fields.
    if (key == "response_format" || key == "format" || key == "textFormat" ||
        key == "responseJsonSchema" || !target.is_object() || !overlay.is_object())
    {
        target = overlay;
        return;
    }
    if (target.contains("type") && overlay.contains("type") &&
        target["type"].is_string() && overlay["type"].is_string() &&
        target["type"].get_ref<const std::string &>() !=
            overlay["type"].get_ref<const std::string &>())
    {
        target = overlay;
        return;
    }
    for (auto it = overlay.begin(); it != overlay.end(); ++it)
        merge_extra_body_value(target[it.key()], it.value(), it.key());
}

inline void apply_extra_body(nlohmann::json &body,
                             const std::map<std::string, nlohmann::json> &extra)
{
    for (const auto &entry : extra)
    {
        if (body.is_object() && body.contains(entry.first))
            merge_extra_body_value(body[entry.first], entry.second, entry.first);
        else
            body[entry.first] = entry.second;
    }
}

inline void apply_extra_headers(std::map<std::string, std::string> &headers,
                                const std::map<std::string, std::string> &extra)
{
    for (const auto &entry : extra)
        headers[entry.first] = entry.second;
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
    if (content.is_array())
    {
        std::string joined;
        bool all_block_objects = !content.empty();
        for (const auto &item : content)
        {
            if (!item.is_object())
            {
                all_block_objects = false;
                continue;
            }
            const std::string type = json_string_or(item, "type");
            if ((type == "text" || type == "input_text" || type.empty()) &&
                item.contains("text") && item["text"].is_string())
            {
                const std::string text = item["text"].get<std::string>();
                if (!text.empty())
                {
                    if (!joined.empty())
                        joined.push_back('\n');
                    joined += text;
                }
            }
        }
        if (all_block_objects)
            return joined;
    }
    return safe_json_dump(content);
}

#if AGENT_SDK_HAS_MULTIMODAL

inline bool looks_like_openai_file_id(const std::string &value)
{
    return !value.empty() &&
           value.find(':') == std::string::npos &&
           value.find('/') == std::string::npos &&
           value.find('\\') == std::string::npos;
}

inline std::vector<ContentPart> extract_non_text_parts(const nlohmann::json &content_array)
{
    std::vector<ContentPart> media;
    if (!content_array.is_array())
        return media;
    for (const auto &part : content_parts_from_json(content_array))
    {
        if (!part.is_text())
            media.push_back(part);
    }
    return media;
}

inline std::vector<ContentPart> extract_tool_media_parts(const nlohmann::json &message)
{
    if (!message.is_object() || !message.contains("content_parts"))
        return {};
    return extract_non_text_parts(message["content_parts"]);
}

inline nlohmann::json openai_chat_content_blocks(const std::vector<ContentPart> &parts)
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
        {
            nlohmann::json image_url = {
                {"url", "data:" + part.mime_type + ";base64," + part.data_base64}};
            if (!part.detail.empty())
                image_url["detail"] = part.detail;
            blocks.push_back({{"type", "image_url"}, {"image_url", std::move(image_url)}});
            break;
        }
        case ContentPartType::ImageUrl:
        {
            nlohmann::json image_url = {{"url", part.url}};
            if (!part.detail.empty())
                image_url["detail"] = part.detail;
            blocks.push_back({{"type", "image_url"}, {"image_url", std::move(image_url)}});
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
                blocks.push_back({{"type", "text"}, {"text", part.describe_text()}});
            }
            break;
        }
        case ContentPartType::DocumentBytes:
        {
            const std::string fname = part.filename.empty() ? std::string("document") : part.filename;
            blocks.push_back({
                {"type", "file"},
                {"file",
                 {{"filename", fname},
                  {"file_data", "data:" + part.mime_type + ";base64," + part.data_base64}}}});
            break;
        }
        case ContentPartType::DocumentUrl:
        {
            std::string data_mime;
            std::string data_b64;
            if (parse_data_uri(part.url, data_mime, data_b64))
            {
                const std::string fname = part.filename.empty() ? std::string("document") : part.filename;
                blocks.push_back({
                    {"type", "file"},
                    {"file",
                     {{"filename", fname},
                      {"file_data", "data:" + data_mime + ";base64," + data_b64}}}});
            }
            else
            {
                blocks.push_back({{"type", "text"}, {"text", part.describe_text()}});
            }
            break;
        }
        case ContentPartType::FileUri:
        {
            if (looks_like_openai_file_id(part.url))
                blocks.push_back({{"type", "file"}, {"file", {{"file_id", part.url}}}});
            else
                blocks.push_back({{"type", "text"}, {"text", part.describe_text()}});
            break;
        }
        }
    }
    return blocks;
}

#endif // AGENT_SDK_HAS_MULTIMODAL

inline nlohmann::json prepare_openai_chat_messages(
    const std::vector<nlohmann::json> &messages,
    const std::map<std::string, std::string> *mistral_ids = nullptr)
{
    nlohmann::json sanitized = nlohmann::json::array();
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
        sanitized.push_back({{"role", "user"},
                             {"content", openai_chat_content_blocks(companion)}});
    };
#endif

    for (const auto &message : messages)
    {
        if (!message.is_object())
        {
#if AGENT_SDK_HAS_MULTIMODAL
            flush_tool_media();
#endif
            sanitized.push_back(message);
            continue;
        }

        const std::string role = json_string_or(message, "role");
#if AGENT_SDK_HAS_MULTIMODAL
        if (role != "tool")
            flush_tool_media();
#endif

        nlohmann::json copy = message;
        copy.erase("thinking_blocks");

        if (mistral_ids != nullptr && !mistral_ids->empty())
        {
            if (copy.contains("tool_calls") && copy["tool_calls"].is_array())
            {
                for (auto &call : copy["tool_calls"])
                {
                    if (!call.is_object())
                        continue;
                    const std::string id = json_string_or(call, "id");
                    const auto it = mistral_ids->find(id);
                    if (it != mistral_ids->end())
                        call["id"] = it->second;
                }
            }
            const std::string tool_call_id = json_string_or(copy, "tool_call_id");
            const auto it = mistral_ids->find(tool_call_id);
            if (it != mistral_ids->end())
                copy["tool_call_id"] = it->second;
        }

#if AGENT_SDK_HAS_MULTIMODAL
        if (role == "user" && copy.contains("content") && copy["content"].is_array())
        {
            const auto parts = content_parts_from_json(copy["content"]);
            if (!parts.empty())
                copy["content"] = openai_chat_content_blocks(parts);
        }
        else if (role == "tool")
        {
            auto media = extract_tool_media_parts(copy);
            for (auto &part : media)
                pending_tool_media.push_back(std::move(part));
            copy.erase("content_parts");
        }
#else
        if (role == "tool")
            copy.erase("content_parts");
#endif

        sanitized.push_back(std::move(copy));
    }

#if AGENT_SDK_HAS_MULTIMODAL
    flush_tool_media();
#endif
    return sanitized;
}

} // namespace detail
} // namespace agent_sdk
