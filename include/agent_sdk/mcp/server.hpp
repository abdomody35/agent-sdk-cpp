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
#include <cstdint>
#include <deque>
#include <functional>
#include <istream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <ostream>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "agent_sdk/detail/httplib_include.hpp"
#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/content.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/mcp/protocol.hpp"
#include "agent_sdk/tool.hpp"

namespace agent_sdk
{
namespace mcp
{

class McpServer
{
public:
    using ResourceHandler =
        std::function<std::vector<McpResourceContents>(const std::string &uri)>;
    using PromptHandler =
        std::function<McpPromptResult(const std::map<std::string, std::string> &args)>;

    explicit McpServer(McpImplementation server_info = McpImplementation{})
        : server_info_(std::move(server_info))
    {
    }

    void add_tool(std::shared_ptr<Tool> tool)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tools_.add(std::move(tool));
    }

    void add_tools(const std::vector<std::shared_ptr<Tool>> &tools)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        tools_.add_all(tools);
    }

    void add_resource(McpResource resource, ResourceHandler handler)
    {
        if (resource.uri.empty() || !handler)
            throw std::invalid_argument("MCP resource requires non-empty uri and handler");
        std::lock_guard<std::mutex> lock(mutex_);
        resources_.push_back(resource);
        resource_handlers_[resource.uri] = std::move(handler);
    }

    void add_resource_template(McpResourceTemplate tpl, ResourceHandler handler)
    {
        if (tpl.uri_template.empty() || !handler)
            throw std::invalid_argument("MCP resource template requires uri_template and handler");
        std::lock_guard<std::mutex> lock(mutex_);
        resource_templates_.push_back(std::move(tpl));
        template_handlers_.push_back(std::move(handler));
    }

    void add_prompt(McpPrompt prompt, PromptHandler handler)
    {
        if (prompt.name.empty() || !handler)
            throw std::invalid_argument("MCP prompt requires non-empty name and handler");
        std::lock_guard<std::mutex> lock(mutex_);
        prompts_.push_back(prompt);
        prompt_defs_[prompt.name] = prompt;
        prompt_handlers_[prompt.name] = std::move(handler);
    }

    std::optional<nlohmann::json> handle_message(const nlohmann::json &message)
    {
        if (!message.is_object())
            return make_rpc_error_response(nullptr, kRpcInvalidRequest, "JSON-RPC message must be an object");

        const bool has_id = message.contains("id");
        if (has_id)
        {
            const auto &raw_id = message["id"];
            if (raw_id.is_null() || (!raw_id.is_string() && !raw_id.is_number()))
            {
                return make_rpc_error_response(
                    nullptr, kRpcInvalidRequest,
                    "JSON-RPC id must be a non-null string or number");
            }
        }

        const std::string method = agent_sdk::detail::json_string_or(message, "method");
        const nlohmann::json id = has_id ? message["id"] : nlohmann::json(nullptr);

        if (method.empty())
        {
            if (!has_id)
                return std::nullopt;
            return make_rpc_error_response(id, kRpcInvalidRequest, "Missing JSON-RPC method");
        }

        if (!has_id)
            return std::nullopt;

        nlohmann::json params = nlohmann::json::object();
        if (message.contains("params") && !message["params"].is_null())
        {
            if (!message["params"].is_object())
            {
                return make_rpc_error_response(
                    id, kRpcInvalidParams, "JSON-RPC params must be an object");
            }
            params = message["params"];
        }

        if (method == "initialize")
            return handle_initialize(id, params);
        if (method == "ping")
            return make_rpc_response(id, nlohmann::json::object());
        if (method == "tools/list")
            return handle_tools_list(id);
        if (method == "tools/call")
            return handle_tools_call(id, params);
        if (method == "resources/list")
            return handle_resources_list(id);
        if (method == "resources/templates/list")
            return handle_resource_templates_list(id);
        if (method == "resources/read")
            return handle_resources_read(id, params);
        if (method == "prompts/list")
            return handle_prompts_list(id);
        if (method == "prompts/get")
            return handle_prompts_get(id, params);

        return make_rpc_error_response(id, kRpcMethodNotFound, "Method not found: " + method);
    }

    void serve_stdio(std::istream &in,
                     std::ostream &out,
                     std::size_t max_line_bytes = 16ULL * 1024ULL * 1024ULL)
    {
        for (;;)
        {
            std::string line;
            bool too_long = false;
            bool got_any = false;
            char ch = '\0';
            while (in.get(ch))
            {
                got_any = true;
                if (ch == '\n')
                    break;
                if (max_line_bytes > 0 && line.size() >= max_line_bytes)
                {
                    too_long = true;
                    continue;
                }
                if (!too_long)
                    line.push_back(ch);
            }
            if (!got_any && !in)
                break;

            if (too_long)
            {
                const auto err = make_rpc_error_response(
                    nullptr, kRpcInvalidRequest, "Input line exceeded max_line_bytes");
                out << agent_sdk::detail::safe_json_dump(err) << '\n';
                out.flush();
                if (!in)
                    break;
                continue;
            }

            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (agent_sdk::detail::trim_copy(line).empty())
            {
                if (!in)
                    break;
                continue;
            }

            nlohmann::json parsed;
            try
            {
                parsed = nlohmann::json::parse(line);
            }
            catch (const std::exception &e)
            {
                const auto err = make_rpc_error_response(
                    nullptr, kRpcParseError, std::string("Parse error: ") + e.what());
                out << agent_sdk::detail::safe_json_dump(err) << '\n';
                out.flush();
                if (!in)
                    break;
                continue;
            }

            const auto response = handle_message(parsed);
            if (response.has_value())
            {
                out << agent_sdk::detail::safe_json_dump(*response) << '\n';
                out.flush();
            }
            if (!in)
                break;
        }
    }

private:
    nlohmann::json handle_initialize(const nlohmann::json &id, const nlohmann::json &params) const
    {
        const std::string requested_version =
            agent_sdk::detail::json_string_or(params, "protocolVersion");
        const std::string version =
            (requested_version == kMcpLegacyProtocolVersion ||
             requested_version == "2025-03-26" ||
             requested_version == kMcpProtocolVersion)
                ? requested_version
                : std::string(kMcpProtocolVersion);

        nlohmann::json caps = nlohmann::json::object();
        caps["tools"] = nlohmann::json::object();
        caps["resources"] = nlohmann::json::object();
        caps["prompts"] = nlohmann::json::object();

        return make_rpc_response(id, {
            {"protocolVersion", version},
            {"capabilities", std::move(caps)},
            {"serverInfo", server_info_.to_json()}});
    }

    nlohmann::json handle_tools_list(const nlohmann::json &id) const
    {
        std::vector<std::shared_ptr<Tool>> snapshot;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (const auto &entry : tools_.all())
                snapshot.push_back(entry.second);
        }

        nlohmann::json list = nlohmann::json::array();
        for (const auto &tool : snapshot)
        {
            const nlohmann::json full_schema = tool->getSchema();
            nlohmann::json params = {{"type", "object"}, {"properties", nlohmann::json::object()}};
            if (full_schema.is_object() && full_schema.contains("function") &&
                full_schema["function"].is_object() &&
                full_schema["function"].contains("parameters") &&
                full_schema["function"]["parameters"].is_object())
            {
                params = full_schema["function"]["parameters"];
            }
            McpToolInfo info;
            info.name = tool->getName();
            info.description = tool->getDescription();
            info.input_schema = std::move(params);
            list.push_back(info.to_json());
        }
        return make_rpc_response(id, {{"tools", std::move(list)}});
    }

    nlohmann::json handle_tools_call(const nlohmann::json &id, const nlohmann::json &params) const
    {
        const std::string name = agent_sdk::detail::json_string_or(params, "name");
        if (name.empty())
            return make_rpc_error_response(id, kRpcInvalidParams, "Missing tool name");

        std::shared_ptr<Tool> tool;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tool = tools_.find(name);
        }
        if (!tool)
            return make_rpc_error_response(id, kRpcInvalidParams, "Unknown tool: " + name);

        nlohmann::json args = nlohmann::json::object();
        if (params.contains("arguments"))
        {
            if (!params["arguments"].is_object() && !params["arguments"].is_null())
                return make_rpc_error_response(id, kRpcInvalidParams, "Tool arguments must be an object");
            if (params["arguments"].is_object())
                args = params["arguments"];
        }

        McpToolResult rpc_res;
        try
        {
            const nlohmann::json tool_out = tool->execute(args);
#if AGENT_SDK_HAS_MULTIMODAL
            if (tool_out.is_object() &&
                tool_out.contains("_agent_sdk_content") &&
                tool_out["_agent_sdk_content"].is_array())
            {
                const auto parts = content_parts_from_json(tool_out["_agent_sdk_content"]);
                for (const auto &part : parts)
                    rpc_res.content.push_back(McpContentBlock::from_content_part(part));
                rpc_res.is_error =
                    tool_out.contains("ok") && tool_out["ok"].is_boolean() && !tool_out["ok"].get<bool>();
                return make_rpc_response(id, rpc_res.to_json());
            }
#endif
            if (tool_out.is_object())
            {
                const bool has_ok_false =
                    tool_out.contains("ok") && tool_out["ok"].is_boolean() && !tool_out["ok"].get<bool>();
                rpc_res.is_error = has_ok_false;
                rpc_res.structured_content = tool_out;
                rpc_res.content.push_back(
                    McpContentBlock::make_text(agent_sdk::detail::json_to_string(tool_out)));
            }
            else
            {
                rpc_res.content.push_back(
                    McpContentBlock::make_text(agent_sdk::detail::json_to_string(tool_out)));
            }
        }
        catch (const std::exception &e)
        {
            rpc_res.is_error = true;
            rpc_res.content.push_back(
                McpContentBlock::make_text(agent_sdk::detail::redact_secrets(e.what())));
        }
        catch (...)
        {
            rpc_res.is_error = true;
            rpc_res.content.push_back(
                McpContentBlock::make_text("tool threw an unknown exception"));
        }

        return make_rpc_response(id, rpc_res.to_json());
    }

    nlohmann::json handle_resources_list(const nlohmann::json &id) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        nlohmann::json list = nlohmann::json::array();
        for (const auto &res : resources_)
            list.push_back(res.to_json());
        return make_rpc_response(id, {{"resources", std::move(list)}});
    }

    nlohmann::json handle_resource_templates_list(const nlohmann::json &id) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        nlohmann::json list = nlohmann::json::array();
        for (const auto &tpl : resource_templates_)
            list.push_back(tpl.to_json());
        return make_rpc_response(id, {{"resourceTemplates", std::move(list)}});
    }

    nlohmann::json handle_resources_read(const nlohmann::json &id, const nlohmann::json &params) const
    {
        const std::string uri = agent_sdk::detail::json_string_or(params, "uri");
        if (uri.empty())
            return make_rpc_error_response(id, kRpcInvalidParams, "Missing resource uri");

        ResourceHandler handler;
        std::vector<ResourceHandler> template_handlers;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto it = resource_handlers_.find(uri);
            if (it != resource_handlers_.end())
                handler = it->second;
            else
                template_handlers = template_handlers_;
        }

        try
        {
            std::vector<McpResourceContents> contents;
            if (handler)
            {
                contents = handler(uri);
            }
            else
            {
                bool found = false;
                for (const auto &tpl_handler : template_handlers)
                {
                    auto res = tpl_handler(uri);
                    if (!res.empty())
                    {
                        contents = std::move(res);
                        found = true;
                        break;
                    }
                }
                if (!found)
                    return make_rpc_error_response(id, kRpcInvalidParams, "Resource not found: " + uri);
            }

            nlohmann::json arr = nlohmann::json::array();
            for (const auto &item : contents)
                arr.push_back(item.to_json());
            return make_rpc_response(id, {{"contents", std::move(arr)}});
        }
        catch (const std::exception &e)
        {
            return make_rpc_error_response(
                id, kRpcInternalError, agent_sdk::detail::redact_secrets(e.what()));
        }
    }

    nlohmann::json handle_prompts_list(const nlohmann::json &id) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        nlohmann::json list = nlohmann::json::array();
        for (const auto &prompt : prompts_)
            list.push_back(prompt.to_json());
        return make_rpc_response(id, {{"prompts", std::move(list)}});
    }

    nlohmann::json handle_prompts_get(const nlohmann::json &id, const nlohmann::json &params) const
    {
        const std::string name = agent_sdk::detail::json_string_or(params, "name");
        if (name.empty())
            return make_rpc_error_response(id, kRpcInvalidParams, "Missing prompt name");

        McpPrompt prompt_def;
        PromptHandler handler;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            const auto it = prompt_handlers_.find(name);
            if (it == prompt_handlers_.end())
                return make_rpc_error_response(id, kRpcInvalidParams, "Prompt not found: " + name);
            handler = it->second;
            const auto def_it = prompt_defs_.find(name);
            if (def_it != prompt_defs_.end())
                prompt_def = def_it->second;
        }

        std::map<std::string, std::string> args;
        if (params.contains("arguments") && !params["arguments"].is_null())
        {
            if (!params["arguments"].is_object())
            {
                return make_rpc_error_response(
                    id, kRpcInvalidParams, "Prompt arguments must be an object");
            }
            for (auto it = params["arguments"].begin(); it != params["arguments"].end(); ++it)
            {
                if (it.value().is_string())
                    args[it.key()] = it.value().get<std::string>();
                else
                    args[it.key()] = agent_sdk::detail::json_to_string(it.value());
            }
        }

        for (const auto &arg_def : prompt_def.arguments)
        {
            if (!arg_def.required)
                continue;
            const auto it = args.find(arg_def.name);
            if (it == args.end() || it->second.empty())
            {
                return make_rpc_error_response(
                    id, kRpcInvalidParams, "Missing required prompt argument: " + arg_def.name);
            }
        }

        try
        {
            return make_rpc_response(id, handler(args).to_json());
        }
        catch (const std::exception &e)
        {
            return make_rpc_error_response(
                id, kRpcInternalError, agent_sdk::detail::redact_secrets(e.what()));
        }
    }

    McpImplementation server_info_;
    ToolRegistry tools_;
    mutable std::mutex mutex_;
    std::vector<McpResource> resources_;
    std::map<std::string, ResourceHandler> resource_handlers_;
    std::vector<McpResourceTemplate> resource_templates_;
    std::vector<ResourceHandler> template_handlers_;
    std::vector<McpPrompt> prompts_;
    std::map<std::string, McpPrompt> prompt_defs_;
    std::map<std::string, PromptHandler> prompt_handlers_;
};

struct McpHttpServerOptions
{
    std::string path = "/mcp";
    bool require_session_id = true;
    bool enable_sse_response = false;
    std::size_t max_request_bytes = 16ULL * 1024ULL * 1024ULL;
    std::size_t max_sessions = 1024;
    std::chrono::seconds session_ttl{3600};
    bool validate_origin = true;
    std::vector<std::string> allowed_origins;
};

class McpHttpServer
{
public:
    explicit McpHttpServer(McpServer &mcp_server,
                           McpHttpServerOptions options = McpHttpServerOptions{})
        : mcp_server_(mcp_server), options_(std::move(options))
    {
        if (options_.path.empty() || options_.path.front() != '/')
            options_.path = "/" + options_.path;
        if (options_.max_request_bytes > 0)
            http_.set_payload_max_length(options_.max_request_bytes);
        configure_routes();
    }

    ~McpHttpServer() { stop(); }

    McpHttpServer(const McpHttpServer &) = delete;
    McpHttpServer &operator=(const McpHttpServer &) = delete;

    bool start_background(const std::string &host = "127.0.0.1", int port = 0)
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        stop_locked();
        host_ = host;
        const std::string lower_host = agent_sdk::detail::to_lower_ascii(host_);
        loopback_bound_.store(
            lower_host == "localhost" || lower_host == "127.0.0.1" ||
            lower_host == "::1" || lower_host.rfind("127.", 0) == 0);

        if (port == 0)
        {
            const int bound = http_.bind_to_any_port(host_.c_str());
            if (bound <= 0)
                return false;
            port_.store(bound);
        }
        else
        {
            if (!http_.bind_to_port(host_.c_str(), port))
                return false;
            port_.store(port);
        }

        listening_done_.store(false);
        thread_ = std::thread([this]()
        {
            http_.listen_after_bind();
            listening_done_.store(true);
        });

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!http_.is_running() && !listening_done_.load() &&
               std::chrono::steady_clock::now() < deadline)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (!http_.is_running())
        {
            stop_locked();
            return false;
        }
        return true;
    }

    void stop()
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        stop_locked();
    }

    int port() const { return port_.load(); }
    std::string url() const
    {
        std::lock_guard<std::mutex> lock(lifecycle_mutex_);
        const std::string host_part =
            host_.find(':') != std::string::npos ? ("[" + host_ + "]") : host_;
        return "http://" + host_part + ":" + std::to_string(port_.load()) + options_.path;
    }

private:
    void stop_locked()
    {
        http_.stop();
        if (thread_.joinable())
            thread_.join();
        port_.store(0);
    }

    std::string generate_session_id()
    {
        const std::uint64_t seq = session_seq_.fetch_add(1);
        std::random_device rd;
        std::ostringstream oss;
        oss << "mcp-" << seq << "-" << std::hex << rd() << rd();
        return oss.str();
    }

    bool is_origin_allowed(const std::string &origin) const
    {
        if (!options_.validate_origin || origin.empty())
            return true;

        if (!options_.allowed_origins.empty())
        {
            return std::find(options_.allowed_origins.begin(),
                             options_.allowed_origins.end(),
                             origin) != options_.allowed_origins.end();
        }

        if (!loopback_bound_.load())
            return true;

        agent_sdk::detail::ParsedUrl parsed;
        if (!agent_sdk::detail::parse_url(origin, parsed))
            return false;
        const std::string host = agent_sdk::detail::to_lower_ascii(parsed.host);
        return host == "localhost" || host == "127.0.0.1" ||
               host == "::1" || host.rfind("127.", 0) == 0;
    }

    bool enforce_origin(const httplib::Request &req, httplib::Response &res) const
    {
        const std::string origin =
            agent_sdk::detail::find_header_ci(req.headers, "origin");
        if (is_origin_allowed(origin))
            return true;
        res.status = 403;
        res.set_content(
            agent_sdk::detail::safe_json_dump(make_rpc_error_response(
                nullptr, kRpcInvalidRequest, "Forbidden Origin header")),
            "application/json");
        return false;
    }

    void prune_sessions_locked(std::chrono::steady_clock::time_point now)
    {
        if (options_.session_ttl.count() <= 0)
            return;
        while (!session_order_.empty())
        {
            const std::string &oldest = session_order_.front();
            const auto it = sessions_.find(oldest);
            if (it == sessions_.end())
            {
                session_order_.pop_front();
                continue;
            }
            if (now - it->second < options_.session_ttl)
                break;
            sessions_.erase(it);
            session_order_.pop_front();
        }
    }

    std::string create_session()
    {
        const std::string sid = generate_session_id();
        const auto now = std::chrono::steady_clock::now();
        std::lock_guard<std::mutex> lock(session_mutex_);
        prune_sessions_locked(now);
        while (options_.max_sessions > 0 && sessions_.size() >= options_.max_sessions &&
               !session_order_.empty())
        {
            sessions_.erase(session_order_.front());
            session_order_.pop_front();
        }
        sessions_[sid] = now;
        session_order_.push_back(sid);
        return sid;
    }

    void configure_routes()
    {
        http_.Post(options_.path, [this](const httplib::Request &req, httplib::Response &res)
        {
            if (!enforce_origin(req, res))
                return;

            nlohmann::json msg;
            try
            {
                msg = nlohmann::json::parse(req.body);
            }
            catch (const std::exception &e)
            {
                res.status = 400;
                res.set_content(
                    agent_sdk::detail::safe_json_dump(make_rpc_error_response(
                        nullptr, kRpcParseError, std::string("Parse error: ") + e.what())),
                    "application/json");
                return;
            }

            const std::string method = agent_sdk::detail::json_string_or(msg, "method");
            const std::string sid =
                agent_sdk::detail::find_header_ci(req.headers, "mcp-session-id");

            if (method != "initialize" && options_.require_session_id)
            {
                const nlohmann::json id =
                    msg.is_object() && msg.contains("id") ? msg["id"] : nlohmann::json(nullptr);
                if (sid.empty())
                {
                    res.status = 400;
                    res.set_content(
                        agent_sdk::detail::safe_json_dump(make_rpc_error_response(
                            id, kRpcInvalidRequest, "Missing Mcp-Session-Id")),
                        "application/json");
                    return;
                }

                const auto now = std::chrono::steady_clock::now();
                std::lock_guard<std::mutex> lock(session_mutex_);
                prune_sessions_locked(now);
                const auto it = sessions_.find(sid);
                if (it == sessions_.end())
                {
                    res.status = 404;
                    res.set_content(
                        agent_sdk::detail::safe_json_dump(make_rpc_error_response(
                            id, kRpcInvalidRequest, "Unknown or expired Mcp-Session-Id")),
                        "application/json");
                    return;
                }
                it->second = now;
            }

            const auto reply = mcp_server_.handle_message(msg);
            if (!reply.has_value())
            {
                res.status = 202;
                return;
            }

            if (method == "initialize" && reply->is_object() && reply->contains("result"))
                res.set_header("Mcp-Session-Id", create_session());

            const std::string accept = agent_sdk::detail::to_lower_ascii(
                agent_sdk::detail::find_header_ci(req.headers, "accept"));
            const std::string dumped = agent_sdk::detail::safe_json_dump(*reply);
            if (options_.enable_sse_response &&
                accept.find("text/event-stream") != std::string::npos)
            {
                res.status = 200;
                res.set_content("event: message\ndata: " + dumped + "\n\n", "text/event-stream");
                return;
            }

            res.status = 200;
            res.set_content(dumped, "application/json");
        });

        http_.Get(options_.path, [this](const httplib::Request &req, httplib::Response &res)
        {
            if (!enforce_origin(req, res))
                return;
            res.status = 405;
            res.set_header("Allow", "POST, DELETE");
            res.set_content("SSE GET stream not enabled; use POST", "text/plain");
        });

        http_.Delete(options_.path, [this](const httplib::Request &req, httplib::Response &res)
        {
            if (!enforce_origin(req, res))
                return;
            const std::string sid =
                agent_sdk::detail::find_header_ci(req.headers, "mcp-session-id");
            std::lock_guard<std::mutex> lock(session_mutex_);
            if (!sid.empty() && sessions_.erase(sid) > 0)
            {
                res.status = 204;
                return;
            }
            res.status = 404;
        });
    }

    McpServer &mcp_server_;
    McpHttpServerOptions options_;
    httplib::Server http_;
    mutable std::mutex lifecycle_mutex_;
    std::thread thread_;
    std::atomic<bool> listening_done_{false};
    std::string host_ = "127.0.0.1";
    std::atomic<int> port_{0};
    std::atomic<bool> loopback_bound_{true};
    std::mutex session_mutex_;
    std::map<std::string, std::chrono::steady_clock::time_point> sessions_;
    std::deque<std::string> session_order_;
    std::atomic<std::uint64_t> session_seq_{1};
};

} // namespace mcp
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MCP
