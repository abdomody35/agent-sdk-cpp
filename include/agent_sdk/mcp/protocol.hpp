/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MCP

#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/content.hpp"
#include "agent_sdk/detail/json_utils.hpp"

namespace agent_sdk
{
namespace mcp
{

inline constexpr const char *kMcpProtocolVersion = "2025-06-18";
inline constexpr const char *kMcpLegacyProtocolVersion = "2024-11-05";

inline constexpr int kRpcParseError = -32700;
inline constexpr int kRpcInvalidRequest = -32600;
inline constexpr int kRpcMethodNotFound = -32601;
inline constexpr int kRpcInvalidParams = -32602;
inline constexpr int kRpcInternalError = -32603;

struct McpImplementation
{
    std::string name = "agent-sdk-cpp";
    std::string version = "1.0.0";

    nlohmann::json to_json() const
    {
        return {{"name", name}, {"version", version}};
    }

    static McpImplementation from_json(const nlohmann::json &value)
    {
        McpImplementation impl;
        impl.name = detail::json_string_or(value, "name");
        impl.version = detail::json_string_or(value, "version");
        return impl;
    }
};

struct McpServerCapabilities
{
    bool tools = false;
    bool tools_list_changed = false;
    bool resources = false;
    bool resources_subscribe = false;
    bool resources_list_changed = false;
    bool prompts = false;
    bool prompts_list_changed = false;
    nlohmann::json raw = nlohmann::json::object();

    static McpServerCapabilities from_json(const nlohmann::json &value)
    {
        McpServerCapabilities caps;
        if (!value.is_object())
            return caps;
        caps.raw = value;

        if (value.contains("tools") && value["tools"].is_object())
        {
            caps.tools = true;
            caps.tools_list_changed =
                detail::json_bool_or(value["tools"], "listChanged", false);
        }
        if (value.contains("resources") && value["resources"].is_object())
        {
            caps.resources = true;
            caps.resources_subscribe =
                detail::json_bool_or(value["resources"], "subscribe", false);
            caps.resources_list_changed =
                detail::json_bool_or(value["resources"], "listChanged", false);
        }
        if (value.contains("prompts") && value["prompts"].is_object())
        {
            caps.prompts = true;
            caps.prompts_list_changed =
                detail::json_bool_or(value["prompts"], "listChanged", false);
        }
        return caps;
    }
};

struct McpInitializeResult
{
    std::string protocol_version;
    McpServerCapabilities capabilities;
    McpImplementation server_info;
    std::string instructions;

    static McpInitializeResult from_json(const nlohmann::json &value)
    {
        McpInitializeResult out;
        out.protocol_version = detail::json_string_or(value, "protocolVersion");
        if (value.is_object() && value.contains("capabilities"))
            out.capabilities = McpServerCapabilities::from_json(value["capabilities"]);
        if (value.is_object() && value.contains("serverInfo"))
            out.server_info = McpImplementation::from_json(value["serverInfo"]);
        out.instructions = detail::json_string_or(value, "instructions");
        return out;
    }
};

struct McpToolInfo
{
    std::string name;
    std::string description;
    nlohmann::json input_schema = {{"type", "object"}, {"properties", nlohmann::json::object()}};
    nlohmann::json annotations = nlohmann::json::object();

    nlohmann::json to_json() const
    {
        nlohmann::json out = {
            {"name", name},
            {"description", description},
            {"inputSchema", input_schema.is_object()
                                ? input_schema
                                : nlohmann::json{{"type", "object"}}}};
        if (annotations.is_object() && !annotations.empty())
            out["annotations"] = annotations;
        return out;
    }

    static McpToolInfo from_json(const nlohmann::json &value)
    {
        McpToolInfo tool;
        tool.name = detail::json_string_or(value, "name");
        tool.description = detail::json_string_or(value, "description");
        if (value.is_object() && value.contains("inputSchema") &&
            value["inputSchema"].is_object())
        {
            tool.input_schema = value["inputSchema"];
        }
        if (value.is_object() && value.contains("annotations") &&
            value["annotations"].is_object())
        {
            tool.annotations = value["annotations"];
        }
        return tool;
    }
};

struct McpContentBlock
{
    std::string type = "text";
    std::string text;
    std::string data;
    std::string mime_type;
    std::string uri;
    nlohmann::json resource = nlohmann::json::object();

    static McpContentBlock make_text(std::string value)
    {
        McpContentBlock block;
        block.type = "text";
        block.text = std::move(value);
        return block;
    }

    static McpContentBlock make_image(std::string base64_data, std::string mime)
    {
        McpContentBlock block;
        block.type = "image";
        block.data = std::move(base64_data);
        block.mime_type = std::move(mime);
        return block;
    }

    static McpContentBlock make_audio(std::string base64_data, std::string mime)
    {
        McpContentBlock block;
        block.type = "audio";
        block.data = std::move(base64_data);
        block.mime_type = std::move(mime);
        return block;
    }

    nlohmann::json to_json() const
    {
        if (type == "text")
            return {{"type", "text"}, {"text", text}};
        if (type == "image" || type == "audio")
            return {{"type", type}, {"data", data}, {"mimeType", mime_type}};
        if (type == "resource_link")
        {
            nlohmann::json out = {
                {"type", "resource_link"},
                {"uri", uri},
                {"name", text.empty() ? uri : text}};
            if (!mime_type.empty())
                out["mimeType"] = mime_type;
            return out;
        }
        if (type == "resource")
        {
            return {{"type", "resource"},
                    {"resource", resource.is_object() ? resource : nlohmann::json::object()}};
        }
        return {{"type", type}, {"text", text}};
    }

    static McpContentBlock from_json(const nlohmann::json &value)
    {
        McpContentBlock block;
        if (!value.is_object())
            return block;
        block.type = detail::json_string_or(value, "type", "text");
        block.text = detail::json_string_or(
            value, "text", detail::json_string_or(value, "name"));
        block.data = detail::json_string_or(value, "data");
        block.mime_type = detail::json_string_or(
            value, "mimeType", detail::json_string_or(value, "mime_type"));
        block.uri = detail::json_string_or(value, "uri");
        if (value.contains("resource") && value["resource"].is_object())
            block.resource = value["resource"];
        return block;
    }

#if AGENT_SDK_HAS_MULTIMODAL
    std::optional<ContentPart> to_content_part() const
    {
        if (type == "text")
            return ContentPart::make_text(text);
        if (type == "image" && !data.empty() && !mime_type.empty())
            return ContentPart::image_base64(data, mime_type);
        if (type == "audio" && !data.empty() && !mime_type.empty())
            return ContentPart::audio_base64(data, mime_type);
        if (type == "resource_link" && !uri.empty())
            return ContentPart::file_uri(uri, mime_type);
        if (type == "resource" && resource.is_object())
        {
            if (resource.contains("text") && resource["text"].is_string())
                return ContentPart::make_text(resource["text"].get<std::string>());
            const std::string res_blob = detail::json_string_or(resource, "blob");
            const std::string res_mime = detail::json_string_or(resource, "mimeType");
            const std::string res_uri = detail::json_string_or(resource, "uri");
            if (!res_blob.empty() && !res_mime.empty())
            {
                if (res_mime.rfind("image/", 0) == 0)
                    return ContentPart::image_base64(res_blob, res_mime);
                if (res_mime.rfind("audio/", 0) == 0)
                    return ContentPart::audio_base64(res_blob, res_mime);
                return ContentPart::document_base64(
                    res_blob, res_mime, detail::path_basename(res_uri));
            }
            if (!res_uri.empty())
                return ContentPart::file_uri(res_uri, res_mime);
        }
        return std::nullopt;
    }

    static McpContentBlock from_content_part(const ContentPart &part)
    {
        switch (part.type)
        {
        case ContentPartType::Text:
            return make_text(part.text);
        case ContentPartType::ImageBytes:
            return make_image(part.data_base64, part.mime_type);
        case ContentPartType::AudioBytes:
            return make_audio(part.data_base64, part.mime_type);
        case ContentPartType::DocumentBytes:
        {
            McpContentBlock block;
            block.type = "resource";
            block.resource = {
                {"uri", part.filename.empty() ? "urn:document" : ("file:///" + part.filename)},
                {"mimeType", part.mime_type},
                {"blob", part.data_base64}};
            return block;
        }
        case ContentPartType::ImageUrl:
        case ContentPartType::DocumentUrl:
        case ContentPartType::FileUri:
        {
            McpContentBlock block;
            block.type = "resource_link";
            block.uri = part.url;
            block.mime_type = part.mime_type;
            block.text = part.filename;
            return block;
        }
        }
        return make_text(part.describe_text());
    }
#endif
};

struct McpToolResult
{
    std::vector<McpContentBlock> content;
    bool is_error = false;
    nlohmann::json structured_content = nlohmann::json::object();

    std::string text_summary() const
    {
        std::string out;
        for (const auto &block : content)
        {
            std::string piece;
            if (block.type == "text")
                piece = block.text;
            else if (block.type == "resource" && block.resource.is_object())
                piece = detail::json_string_or(block.resource, "text");

            if (piece.empty())
                continue;
            if (!out.empty())
                out.push_back('\n');
            out += piece;
        }
        if (out.empty() && structured_content.is_object() && !structured_content.empty())
            out = detail::safe_json_dump(structured_content);
        return out;
    }

    nlohmann::json to_json() const
    {
        nlohmann::json blocks = nlohmann::json::array();
        for (const auto &block : content)
            blocks.push_back(block.to_json());
        nlohmann::json out = {
            {"content", std::move(blocks)},
            {"isError", is_error}};
        if (structured_content.is_object() && !structured_content.empty())
            out["structuredContent"] = structured_content;
        return out;
    }

    static McpToolResult from_json(const nlohmann::json &value)
    {
        McpToolResult result;
        if (!value.is_object())
            return result;
        result.is_error = detail::json_bool_or(value, "isError", false);
        if (value.contains("content") && value["content"].is_array())
        {
            for (const auto &item : value["content"])
                result.content.push_back(McpContentBlock::from_json(item));
        }
        if (value.contains("structuredContent") && value["structuredContent"].is_object())
            result.structured_content = value["structuredContent"];
        return result;
    }
};

struct McpResource
{
    std::string uri;
    std::string name;
    std::string description;
    std::string mime_type;

    nlohmann::json to_json() const
    {
        nlohmann::json out = {{"uri", uri}, {"name", name}};
        if (!description.empty())
            out["description"] = description;
        if (!mime_type.empty())
            out["mimeType"] = mime_type;
        return out;
    }

    static McpResource from_json(const nlohmann::json &value)
    {
        McpResource res;
        res.uri = detail::json_string_or(value, "uri");
        res.name = detail::json_string_or(value, "name");
        res.description = detail::json_string_or(value, "description");
        res.mime_type = detail::json_string_or(value, "mimeType");
        return res;
    }
};

struct McpResourceTemplate
{
    std::string uri_template;
    std::string name;
    std::string description;
    std::string mime_type;

    nlohmann::json to_json() const
    {
        nlohmann::json out = {{"uriTemplate", uri_template}, {"name", name}};
        if (!description.empty())
            out["description"] = description;
        if (!mime_type.empty())
            out["mimeType"] = mime_type;
        return out;
    }

    static McpResourceTemplate from_json(const nlohmann::json &value)
    {
        McpResourceTemplate tpl;
        tpl.uri_template = detail::json_string_or(value, "uriTemplate");
        tpl.name = detail::json_string_or(value, "name");
        tpl.description = detail::json_string_or(value, "description");
        tpl.mime_type = detail::json_string_or(value, "mimeType");
        return tpl;
    }
};

struct McpResourceContents
{
    std::string uri;
    std::string mime_type;
    std::string text;
    std::string blob;

    nlohmann::json to_json() const
    {
        nlohmann::json out = {{"uri", uri}};
        if (!mime_type.empty())
            out["mimeType"] = mime_type;
        if (!blob.empty())
            out["blob"] = blob;
        else
            out["text"] = text;
        return out;
    }

    static McpResourceContents from_json(const nlohmann::json &value)
    {
        McpResourceContents contents;
        contents.uri = detail::json_string_or(value, "uri");
        contents.mime_type = detail::json_string_or(value, "mimeType");
        contents.text = detail::json_string_or(value, "text");
        contents.blob = detail::json_string_or(value, "blob");
        return contents;
    }
};

struct McpPromptArgument
{
    std::string name;
    std::string description;
    bool required = false;

    nlohmann::json to_json() const
    {
        nlohmann::json out = {{"name", name}, {"required", required}};
        if (!description.empty())
            out["description"] = description;
        return out;
    }

    static McpPromptArgument from_json(const nlohmann::json &value)
    {
        McpPromptArgument arg;
        arg.name = detail::json_string_or(value, "name");
        arg.description = detail::json_string_or(value, "description");
        arg.required = detail::json_bool_or(value, "required", false);
        return arg;
    }
};

struct McpPrompt
{
    std::string name;
    std::string description;
    std::vector<McpPromptArgument> arguments;

    nlohmann::json to_json() const
    {
        nlohmann::json out = {{"name", name}};
        if (!description.empty())
            out["description"] = description;
        if (!arguments.empty())
        {
            nlohmann::json args = nlohmann::json::array();
            for (const auto &arg : arguments)
                args.push_back(arg.to_json());
            out["arguments"] = std::move(args);
        }
        return out;
    }

    static McpPrompt from_json(const nlohmann::json &value)
    {
        McpPrompt prompt;
        prompt.name = detail::json_string_or(value, "name");
        prompt.description = detail::json_string_or(value, "description");
        if (value.is_object() && value.contains("arguments") && value["arguments"].is_array())
        {
            for (const auto &item : value["arguments"])
                prompt.arguments.push_back(McpPromptArgument::from_json(item));
        }
        return prompt;
    }
};

struct McpPromptMessage
{
    std::string role = "user";
    McpContentBlock content;

    nlohmann::json to_json() const
    {
        return {{"role", role}, {"content", content.to_json()}};
    }

    static McpPromptMessage from_json(const nlohmann::json &value)
    {
        McpPromptMessage msg;
        msg.role = detail::json_string_or(value, "role", "user");
        if (value.is_object() && value.contains("content"))
            msg.content = McpContentBlock::from_json(value["content"]);
        return msg;
    }
};

struct McpPromptResult
{
    std::string description;
    std::vector<McpPromptMessage> messages;

    nlohmann::json to_json() const
    {
        nlohmann::json msgs = nlohmann::json::array();
        for (const auto &msg : messages)
            msgs.push_back(msg.to_json());
        nlohmann::json out = {{"messages", std::move(msgs)}};
        if (!description.empty())
            out["description"] = description;
        return out;
    }

    static McpPromptResult from_json(const nlohmann::json &value)
    {
        McpPromptResult result;
        result.description = detail::json_string_or(value, "description");
        if (value.is_object() && value.contains("messages") && value["messages"].is_array())
        {
            for (const auto &item : value["messages"])
                result.messages.push_back(McpPromptMessage::from_json(item));
        }
        return result;
    }
};

struct McpRpcError
{
    int code = 0;
    std::string message;
    nlohmann::json data = nullptr;
};

template <typename T>
struct McpResult
{
    bool ok = false;
    T value{};
    McpRpcError error;

    explicit operator bool() const { return ok; }
};

inline nlohmann::json make_rpc_request(const nlohmann::json &id,
                                       const std::string &method,
                                       const nlohmann::json &params = nullptr)
{
    nlohmann::json req = {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"method", method}};
    if (!params.is_null())
        req["params"] = params;
    return req;
}

inline nlohmann::json make_rpc_notification(const std::string &method,
                                            const nlohmann::json &params = nullptr)
{
    nlohmann::json note = {
        {"jsonrpc", "2.0"},
        {"method", method}};
    if (!params.is_null())
        note["params"] = params;
    return note;
}

inline nlohmann::json make_rpc_response(const nlohmann::json &id,
                                        const nlohmann::json &result)
{
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result}};
}

inline nlohmann::json make_rpc_error_response(const nlohmann::json &id,
                                              int code,
                                              const std::string &message,
                                              const nlohmann::json &data = nullptr)
{
    nlohmann::json err = {{"code", code}, {"message", message}};
    if (!data.is_null())
        err["data"] = data;
    return {
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", std::move(err)}};
}

inline std::string rpc_id_key(const nlohmann::json &id)
{
    if (id.is_number_float())
    {
        const double value = id.get<double>();
        if (std::isfinite(value) && std::trunc(value) == value &&
            value >= -9007199254740992.0 && value <= 9007199254740992.0)
        {
            return std::to_string(static_cast<std::int64_t>(value));
        }
    }
    return detail::safe_json_dump(id);
}

inline bool rpc_id_matches(const nlohmann::json &lhs, const nlohmann::json &rhs)
{
    if (lhs.is_null() || rhs.is_null())
        return false;
    return lhs == rhs;
}

} // namespace mcp
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MCP
