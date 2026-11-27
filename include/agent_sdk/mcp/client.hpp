/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MCP

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/content.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/mcp/protocol.hpp"
#include "agent_sdk/mcp/transport.hpp"
#include "agent_sdk/tool.hpp"

namespace agent_sdk
{
namespace mcp
{

namespace detail_mcp
{

inline nlohmann::json redact_json_value(const nlohmann::json &value)
{
    if (value.is_string())
        return nlohmann::json(agent_sdk::detail::redact_secrets(value.get<std::string>()));
    if (value.is_array())
    {
        nlohmann::json out = nlohmann::json::array();
        for (const auto &item : value)
            out.push_back(redact_json_value(item));
        return out;
    }
    if (value.is_object())
    {
        nlohmann::json out = nlohmann::json::object();
        for (auto it = value.begin(); it != value.end(); ++it)
            out[it.key()] = redact_json_value(it.value());
        return out;
    }
    return value;
}

} // namespace detail_mcp

struct McpClientOptions
{
    McpImplementation client_info;
    std::chrono::milliseconds request_timeout{30000};
    std::size_t max_pagination_pages = 256;
};

struct McpToolFilter
{
    std::vector<std::string> allow_list;
    std::vector<std::string> deny_list;
    std::string name_prefix;

    bool matches(const std::string &tool_name) const
    {
        if (!allow_list.empty())
        {
            if (std::find(allow_list.begin(), allow_list.end(), tool_name) == allow_list.end())
                return false;
        }
        if (std::find(deny_list.begin(), deny_list.end(), tool_name) != deny_list.end())
            return false;
        return true;
    }

    std::string exposed_name(const std::string &tool_name) const
    {
        return name_prefix.empty() ? tool_name : (name_prefix + tool_name);
    }
};

class McpClient;

class McpToolAdapter : public Tool
{
public:
    McpToolAdapter(std::shared_ptr<McpClient> client,
                   McpToolInfo info,
                   std::string exposed_name = {})
        : client_(std::move(client)),
          exposed_name_(exposed_name.empty() ? info.name : std::move(exposed_name)),
          info_(std::move(info))
    {
        if (!client_)
            throw std::invalid_argument("McpToolAdapter requires a non-null McpClient");
        if (exposed_name_.empty())
            throw std::invalid_argument("McpToolAdapter requires a non-empty tool name");
    }

    std::string getName() const override { return exposed_name_; }
    std::string getDescription() const override { return info_.description; }

    nlohmann::json getSchema() const override
    {
        nlohmann::json params = info_.input_schema;
        if (!params.is_object())
            params = {{"type", "object"}, {"properties", nlohmann::json::object()}};
        else if (!params.contains("type"))
            params["type"] = "object";

        return {
            {"type", "function"},
            {"function",
             {{"name", exposed_name_},
              {"description", info_.description},
              {"parameters", std::move(params)}}}};
    }

    inline nlohmann::json execute(const nlohmann::json &parameters) override;

private:
    std::shared_ptr<McpClient> client_;
    std::string exposed_name_;
    McpToolInfo info_;
};

class McpClient : public std::enable_shared_from_this<McpClient>
{
public:
    explicit McpClient(std::unique_ptr<McpTransport> transport,
                       McpClientOptions options = {})
        : transport_(std::move(transport)), options_(std::move(options))
    {
        if (!transport_)
            throw std::invalid_argument("McpClient requires a non-null McpTransport");
    }

    ~McpClient() { close(); }

    McpClient(const McpClient &) = delete;
    McpClient &operator=(const McpClient &) = delete;

    static std::shared_ptr<McpClient> stdio(StdioMcpOptions stdio_opts,
                                            McpClientOptions client_opts = {})
    {
        return std::make_shared<McpClient>(
            std::make_unique<StdioMcpTransport>(std::move(stdio_opts)),
            std::move(client_opts));
    }

    static std::shared_ptr<McpClient> streamable_http(
        StreamableHttpMcpOptions http_opts,
        McpClientOptions client_opts = {},
        std::unique_ptr<HttpTransport> http_transport = nullptr)
    {
        return std::make_shared<McpClient>(
            std::make_unique<StreamableHttpMcpTransport>(
                std::move(http_opts), std::move(http_transport)),
            std::move(client_opts));
    }

    static std::shared_ptr<McpClient> legacy_sse(
        LegacySseMcpOptions sse_opts,
        McpClientOptions client_opts = {},
        std::unique_ptr<HttpTransport> http_transport = nullptr)
    {
        return std::make_shared<McpClient>(
            std::make_unique<LegacySseMcpTransport>(
                std::move(sse_opts), std::move(http_transport)),
            std::move(client_opts));
    }

    static std::shared_ptr<McpClient> in_process(
        InProcessMcpTransport::Handler handler,
        McpClientOptions client_opts = {})
    {
        return std::make_shared<McpClient>(
            std::make_unique<InProcessMcpTransport>(std::move(handler)),
            std::move(client_opts));
    }

    void set_notification_handler(McpTransport::NotificationHandler handler)
    {
        transport_->set_notification_handler(std::move(handler));
    }

    bool is_connected() const
    {
        return initialized_.load() && transport_->is_connected();
    }

    McpResult<McpInitializeResult> connect()
    {
        std::lock_guard<std::mutex> lock(rpc_mutex_);
        McpResult<McpInitializeResult> out;
        if (initialized_.load() && transport_->is_connected())
        {
            out.ok = true;
            out.value = init_result_;
            return out;
        }

        std::string transport_error;
        if (!transport_->connect(transport_error))
        {
            out.error = {kRpcInternalError,
                         agent_sdk::detail::redact_secrets(transport_error), nullptr};
            return out;
        }

        const nlohmann::json params = {
            {"protocolVersion", kMcpProtocolVersion},
            {"capabilities", nlohmann::json::object()},
            {"clientInfo", options_.client_info.to_json()}};

        nlohmann::json result_json;
        if (!send_rpc_locked("initialize", params, result_json, out.error))
        {
            transport_->close();
            return out;
        }

        init_result_ = McpInitializeResult::from_json(result_json);
        if (!init_result_.protocol_version.empty())
            transport_->set_negotiated_protocol_version(init_result_.protocol_version);

        std::string notify_error;
        const nlohmann::json initialized_note =
            make_rpc_notification("notifications/initialized", nlohmann::json::object());
        if (!transport_->notify(initialized_note, options_.request_timeout, notify_error))
        {
            transport_->close();
            out.error = {kRpcInternalError,
                         agent_sdk::detail::redact_secrets(notify_error), nullptr};
            return out;
        }

        initialized_.store(true);
        out.ok = true;
        out.value = init_result_;
        return out;
    }

    void close()
    {
        std::lock_guard<std::mutex> lock(rpc_mutex_);
        initialized_.store(false);
        transport_->close();
    }

    McpResult<bool> ping()
    {
        McpResult<bool> out;
        nlohmann::json result;
        std::lock_guard<std::mutex> lock(rpc_mutex_);
        if (!send_rpc_locked("ping", nlohmann::json::object(), result, out.error))
            return out;
        out.ok = true;
        out.value = true;
        return out;
    }

    McpResult<std::vector<McpToolInfo>> list_tools()
    {
        return list_paginated<McpToolInfo>("tools/list", "tools");
    }

    McpResult<McpToolResult> call_tool(
        const std::string &name,
        const nlohmann::json &arguments = nlohmann::json::object())
    {
        McpResult<McpToolResult> out;
        if (name.empty())
        {
            out.error = {kRpcInvalidParams, "MCP tool name must not be empty", nullptr};
            return out;
        }
        const nlohmann::json params = {
            {"name", name},
            {"arguments", arguments.is_object() ? arguments : nlohmann::json::object()}};
        nlohmann::json result;
        std::lock_guard<std::mutex> lock(rpc_mutex_);
        if (!send_rpc_locked("tools/call", params, result, out.error))
            return out;
        out.ok = true;
        out.value = McpToolResult::from_json(result);
        return out;
    }

    McpResult<std::vector<McpResource>> list_resources()
    {
        return list_paginated<McpResource>("resources/list", "resources");
    }

    McpResult<std::vector<McpResourceTemplate>> list_resource_templates()
    {
        return list_paginated<McpResourceTemplate>(
            "resources/templates/list", "resourceTemplates");
    }

    McpResult<std::vector<McpResourceContents>> read_resource(const std::string &uri)
    {
        McpResult<std::vector<McpResourceContents>> out;
        nlohmann::json result;
        std::lock_guard<std::mutex> lock(rpc_mutex_);
        if (!send_rpc_locked("resources/read", {{"uri", uri}}, result, out.error))
            return out;
        if (result.is_object() && result.contains("contents") && result["contents"].is_array())
        {
            for (const auto &item : result["contents"])
                out.value.push_back(McpResourceContents::from_json(item));
        }
        out.ok = true;
        return out;
    }

    McpResult<std::vector<McpPrompt>> list_prompts()
    {
        return list_paginated<McpPrompt>("prompts/list", "prompts");
    }

    McpResult<McpPromptResult> get_prompt(
        const std::string &name,
        const std::map<std::string, std::string> &arguments = {})
    {
        McpResult<McpPromptResult> out;
        nlohmann::json params = {{"name", name}};
        if (!arguments.empty())
            params["arguments"] = arguments;
        nlohmann::json result;
        std::lock_guard<std::mutex> lock(rpc_mutex_);
        if (!send_rpc_locked("prompts/get", params, result, out.error))
            return out;
        out.ok = true;
        out.value = McpPromptResult::from_json(result);
        return out;
    }

    std::vector<std::shared_ptr<Tool>> as_tools(const McpToolFilter &filter = {})
    {
        if (!is_connected())
        {
            const auto conn = connect();
            if (!conn)
            {
                throw std::runtime_error(
                    "failed to connect MCP client: " +
                    agent_sdk::detail::redact_secrets(conn.error.message));
            }
        }

        const auto listed = list_tools();
        if (!listed)
        {
            throw std::runtime_error(
                "failed to list MCP tools: " +
                agent_sdk::detail::redact_secrets(listed.error.message));
        }

        std::vector<std::shared_ptr<Tool>> tools;
        auto self = shared_from_this();
        for (const auto &info : listed.value)
        {
            if (!filter.matches(info.name))
                continue;
            tools.push_back(std::make_shared<McpToolAdapter>(
                self, info, filter.exposed_name(info.name)));
        }
        return tools;
    }

    McpInitializeResult initialize_result() const
    {
        std::lock_guard<std::mutex> lock(rpc_mutex_);
        return init_result_;
    }

private:
    template <typename ItemT>
    McpResult<std::vector<ItemT>> list_paginated(const std::string &method,
                                                 const char *array_key)
    {
        McpResult<std::vector<ItemT>> out;
        std::string cursor;
        std::set<std::string> seen_cursors;

        std::lock_guard<std::mutex> lock(rpc_mutex_);
        for (std::size_t page = 0; page < options_.max_pagination_pages; ++page)
        {
            nlohmann::json params = nlohmann::json::object();
            if (!cursor.empty())
                params["cursor"] = cursor;

            nlohmann::json result;
            if (!send_rpc_locked(method, params, result, out.error))
                return out;

            if (result.is_object() && result.contains(array_key) &&
                result[array_key].is_array())
            {
                for (const auto &item : result[array_key])
                    out.value.push_back(ItemT::from_json(item));
            }

            const std::string next =
                result.is_object() ? agent_sdk::detail::json_string_or(result, "nextCursor")
                                   : std::string{};
            if (next.empty() || seen_cursors.count(next) != 0)
            {
                out.ok = true;
                return out;
            }
            seen_cursors.insert(next);
            cursor = next;
        }

        out.error = {kRpcInternalError, "MCP pagination exceeded max_pagination_pages", nullptr};
        return out;
    }

    bool send_rpc_locked(const std::string &method,
                         const nlohmann::json &params,
                         nlohmann::json &result_out,
                         McpRpcError &error_out)
    {
        const std::uint64_t id = next_id_.fetch_add(1);
        const nlohmann::json req = make_rpc_request(id, method, params);
        nlohmann::json resp;
        std::string transport_error;
        if (!transport_->request(req, resp, options_.request_timeout, transport_error))
        {
            if (resp.is_object() && resp.contains("error") && resp["error"].is_object())
            {
                error_out.code = agent_sdk::detail::json_int_or(
                    resp["error"], "code", kRpcInternalError);
                error_out.message = agent_sdk::detail::redact_secrets(
                    agent_sdk::detail::json_string_or(resp["error"], "message", transport_error));
                if (resp["error"].contains("data"))
                    error_out.data = detail_mcp::redact_json_value(resp["error"]["data"]);
                return false;
            }
            error_out = {kRpcInternalError,
                         agent_sdk::detail::redact_secrets(transport_error), nullptr};
            return false;
        }

        if (!resp.is_object())
        {
            error_out = {kRpcInternalError, "invalid MCP JSON-RPC response", nullptr};
            return false;
        }

        if (resp.contains("error") && resp["error"].is_object())
        {
            error_out.code = agent_sdk::detail::json_int_or(
                resp["error"], "code", kRpcInternalError);
            error_out.message = agent_sdk::detail::redact_secrets(
                agent_sdk::detail::json_string_or(resp["error"], "message", "MCP RPC error"));
            if (resp["error"].contains("data"))
                error_out.data = detail_mcp::redact_json_value(resp["error"]["data"]);
            return false;
        }

        result_out = resp.contains("result") ? resp["result"] : nlohmann::json::object();
        return true;
    }

    std::unique_ptr<McpTransport> transport_;
    McpClientOptions options_;
    std::atomic<std::uint64_t> next_id_{1};
    std::atomic<bool> initialized_{false};
    McpInitializeResult init_result_;
    mutable std::mutex rpc_mutex_;
};

inline nlohmann::json McpToolAdapter::execute(const nlohmann::json &parameters)
{
    const auto result = client_->call_tool(info_.name, parameters);
    if (!result)
    {
        return {
            {"ok", false},
            {"error", agent_sdk::detail::redact_secrets(result.error.message)}};
    }

    if (result.value.is_error)
    {
        const std::string err_text = result.value.text_summary();
        return {
            {"ok", false},
            {"error", agent_sdk::detail::redact_secrets(
                          err_text.empty() ? std::string("MCP tool returned an error") : err_text)}};
    }

#if AGENT_SDK_HAS_MULTIMODAL
    std::vector<ContentPart> parts;
    bool has_non_text = false;
    for (const auto &block : result.value.content)
    {
        if (const auto converted = block.to_content_part())
        {
            if (!converted->is_text())
                has_non_text = true;
            parts.push_back(*converted);
        }
    }
    if (has_non_text)
    {
        nlohmann::json meta = nlohmann::json::object();
        if (result.value.structured_content.is_object() &&
            !result.value.structured_content.empty())
        {
            meta["structured_content"] = result.value.structured_content;
        }
        return make_multimodal_tool_result(parts, true, std::move(meta));
    }
#endif

    nlohmann::json out = {{"ok", true}, {"text", result.value.text_summary()}};
    if (result.value.structured_content.is_object() &&
        !result.value.structured_content.empty())
    {
        out["structured_content"] = result.value.structured_content;
    }
    return out;
}

} // namespace mcp
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MCP
