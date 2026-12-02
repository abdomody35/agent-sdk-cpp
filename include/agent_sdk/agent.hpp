/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "agent_sdk/config.hpp"
#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/content.hpp"
#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/durable/durable.hpp"
#include "agent_sdk/error.hpp"
#include "agent_sdk/history.hpp"
#include "agent_sdk/hooks.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/mcp/client.hpp"
#include "agent_sdk/memory/memory.hpp"
#include "agent_sdk/options.hpp"
#include "agent_sdk/provider.hpp"
#include "agent_sdk/providers/factory.hpp"
#include "agent_sdk/structured/structured.hpp"
#include "agent_sdk/telemetry/otel.hpp"
#include "agent_sdk/tool.hpp"
#include "agent_sdk/transport.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{

namespace detail
{

inline nlohmann::json error_to_json(const Error &error)
{
    nlohmann::json data = {
        {"message", error.message},
        {"code", to_string(error.code)}};

    if (!error.detail.empty())
        data["detail"] = error.detail;
    if (error.http_status != 0)
        data["http_status"] = error.http_status;
    if (!error.tool_signature.empty())
        data["tool_signature"] = error.tool_signature;
    if (error.retryable)
        data["retryable"] = true;

    return data;
}

inline StopReason stop_reason_for(ErrorCode code)
{
    switch (code)
    {
    case ErrorCode::MaxIterationsReached:
        return StopReason::MaxIterations;
    case ErrorCode::LoopDetected:
        return StopReason::LoopDetected;
    case ErrorCode::UsageLimitReached:
        return StopReason::UsageLimitReached;
    case ErrorCode::Cancelled:
        return StopReason::Cancelled;
    default:
        return StopReason::Error;
    }
}

inline Error cancelled_error()
{
    Error error;
    error.code = ErrorCode::Cancelled;
    error.message = "Run cancelled";
    return error;
}

inline std::string truncate_error_text(const std::string &text,
                                       std::size_t limit = 4096)
{
    return text.size() <= limit ? text : text.substr(0, limit) + "...";
}

inline std::string sanitize_error_text(const std::string &text,
                                       std::size_t limit = 4096)
{
    return truncate_error_text(redact_secrets(text), limit);
}

inline Error sanitize_error(Error error)
{
    error.message = sanitize_error_text(error.message);
    error.detail = sanitize_error_text(error.detail);
    error.tool_signature = sanitize_error_text(error.tool_signature);
    return error;
}

inline std::string extract_error_detail(const std::string &body)
{
    if (body.empty())
        return {};

    try
    {
        const nlohmann::json parsed = nlohmann::json::parse(body);
        if (parsed.is_object())
        {
            if (parsed.contains("error"))
            {
                const auto &error = parsed["error"];
                if (error.is_string())
                    return error.get<std::string>();
                if (error.is_object() && error.contains("message") && error["message"].is_string())
                    return error["message"].get<std::string>();
            }
            if (parsed.contains("message") && parsed["message"].is_string())
                return parsed["message"].get<std::string>();
            if (parsed.contains("detail") && parsed["detail"].is_string())
                return parsed["detail"].get<std::string>();
        }
    }
    catch (const std::exception &)
    {
        // Fall through to a bounded raw body; sanitize_error() redacts before truncating to 4096.
    }

    constexpr std::size_t kRawCap = 65536;
    return body.size() <= kRawCap ? body : body.substr(0, kRawCap);
}

inline Error map_transport_error(const HttpResponse &response)
{
    Error error;

    if (!response.transport_ok)
    {
        error.code = response.timed_out ? ErrorCode::Timeout : ErrorCode::NetworkError;
        error.message = response.timed_out ? "Request timed out" : "Network error";
        error.detail = response.error;
        error.retryable = true;
        return sanitize_error(std::move(error));
    }

    error.http_status = response.status;
    error.detail = extract_error_detail(response.body);

    if (response.status == 401 || response.status == 403)
    {
        error.code = ErrorCode::AuthError;
        error.message = "Authentication failed";
        error.retryable = false;
    }
    else if (response.status == 429)
    {
        error.code = ErrorCode::RateLimited;
        error.message = "Rate limit exceeded";
        error.retryable = true;
    }
    else if (response.status >= 500)
    {
        error.code = ErrorCode::ServerError;
        error.message = "Server error";
        error.retryable = true;
    }
    else
    {
        error.code = ErrorCode::HttpError;
        error.message = "HTTP request failed";
        error.retryable = false;
    }

    return sanitize_error(std::move(error));
}

inline std::string tool_signature(const std::vector<ToolCall> &calls)
{
    std::string signature;
    for (const auto &call : calls)
    {
        signature += call.name;
        signature += ':';

        nlohmann::json arguments;
        std::string parse_error;
        if (parse_json_object(call.arguments, arguments, parse_error))
            signature += canonical_dump(arguments);
        else
            signature += call.arguments;

        signature += '|';
    }
    return signature;
}

inline nlohmann::json assistant_tool_message(
    const std::string &text,
    const std::vector<ToolCall> &calls,
    const std::vector<nlohmann::json> &thinking_blocks = {})
{
    nlohmann::json message = {{"role", "assistant"}};
    message["content"] = text.empty() ? nlohmann::json(nullptr) : nlohmann::json(text);

    if (!thinking_blocks.empty())
        message["thinking_blocks"] = thinking_blocks;

    nlohmann::json tool_calls = nlohmann::json::array();
    for (const auto &call : calls)
    {
        nlohmann::json entry = {
            {"type", "function"},
            {"function",
             {{"name", call.name},
              {"arguments", call.arguments.empty() ? "{}" : call.arguments}}}};

        if (!call.id.empty())
            entry["id"] = call.id;

        tool_calls.push_back(std::move(entry));
    }

    message["tool_calls"] = std::move(tool_calls);
    return message;
}

inline nlohmann::json tool_result_message(const std::string &tool_call_id,
                                          const nlohmann::json &result)
{
#if AGENT_SDK_HAS_MULTIMODAL
    if (result.is_object() &&
        result.contains("_agent_sdk_content") &&
        result["_agent_sdk_content"].is_array() &&
        has_non_text_parts(result["_agent_sdk_content"]))
    {
        nlohmann::json stripped = result;
        stripped.erase("_agent_sdk_content");
        nlohmann::json message = {
            {"role", "tool"},
            {"content", safe_json_dump(stripped)},
            {"content_parts", result["_agent_sdk_content"]}};
        if (!tool_call_id.empty())
            message["tool_call_id"] = tool_call_id;
        return message;
    }
#endif
    nlohmann::json message = {
        {"role", "tool"},
        {"content", json_to_string(result)}};
    if (!tool_call_id.empty())
        message["tool_call_id"] = tool_call_id;
    return message;
}

inline AgentOptions options_from_json(const nlohmann::json &config)
{
    AgentOptions options;

    if (config.contains("max_iterations"))
        options.max_iterations = require_json_int<int>(config, "max_iterations");
    if (config.contains("detect_repeated_tool_calls"))
        options.loop_detection.enabled = config["detect_repeated_tool_calls"].get<bool>();
    if (config.contains("max_repeated_tool_calls"))
        options.loop_detection.max_repeats = require_json_int<int>(config, "max_repeated_tool_calls");

    if (config.contains("connect_timeout_ms"))
    {
        options.http.connect_timeout =
            std::chrono::milliseconds(require_json_int<long long>(config, "connect_timeout_ms"));
    }
    if (config.contains("read_timeout_ms"))
    {
        options.http.read_timeout =
            std::chrono::milliseconds(require_json_int<long long>(config, "read_timeout_ms"));
    }
    if (config.contains("write_timeout_ms"))
    {
        options.http.write_timeout =
            std::chrono::milliseconds(require_json_int<long long>(config, "write_timeout_ms"));
    }
    if (config.contains("verify_ssl"))
        options.http.verify_ssl = config["verify_ssl"].get<bool>();
    if (config.contains("ca_cert_path"))
        options.http.ca_cert_path = config["ca_cert_path"].get<std::string>();
    if (config.contains("follow_redirects"))
        options.http.follow_redirects = config["follow_redirects"].get<bool>();

    if (config.contains("max_history_messages"))
        options.history.max_messages = require_json_int<std::size_t>(config, "max_history_messages");

    if (config.contains("max_retries"))
        options.retry.max_retries = require_json_int<int>(config, "max_retries");
    if (config.contains("retry_initial_backoff_ms"))
    {
        options.retry.initial_backoff =
            std::chrono::milliseconds(require_json_int<long long>(config, "retry_initial_backoff_ms"));
    }
    if (config.contains("retry_backoff_multiplier"))
        options.retry.backoff_multiplier = config["retry_backoff_multiplier"].get<double>();
    if (config.contains("retry_max_backoff_ms"))
    {
        options.retry.max_backoff =
            std::chrono::milliseconds(require_json_int<long long>(config, "retry_max_backoff_ms"));
    }

    if (config.contains("max_total_tokens"))
        options.usage_limits.max_total_tokens = require_json_int<int>(config, "max_total_tokens");
    if (config.contains("max_tool_calls"))
        options.usage_limits.max_tool_calls = require_json_int<int>(config, "max_tool_calls");

    if (config.contains("temperature"))
        options.model.temperature = config["temperature"].get<double>();
    if (config.contains("top_p"))
        options.model.top_p = config["top_p"].get<double>();
    if (config.contains("max_tokens"))
        options.model.max_tokens = require_json_int<int>(config, "max_tokens");
    if (config.contains("stop"))
        options.model.stop = config["stop"].get<std::vector<std::string>>();
    if (config.contains("tool_choice"))
        options.model.tool_choice = config["tool_choice"].get<std::string>();
    if (config.contains("enable_thinking"))
        options.model.enable_thinking = config["enable_thinking"].get<bool>();
    if (config.contains("response_format"))
    {
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        options.model.response_format =
            structured::ResponseFormat::from_json(config["response_format"]);
#else
        throw std::invalid_argument(
            "agent config 'response_format' requires AGENT_SDK_HAS_STRUCTURED_OUTPUT");
#endif
    }

    if (config.contains("base_url"))
        options.base_url = config["base_url"].get<std::string>();
    if (config.contains("include_tools_when_empty"))
        options.include_tools_when_empty = config["include_tools_when_empty"].get<bool>();

    if (config.contains("azure_api_version"))
        options.cloud.azure_api_version = config["azure_api_version"].get<std::string>();
    if (config.contains("aws_region"))
        options.cloud.aws_region = config["aws_region"].get<std::string>();
    if (config.contains("aws_access_key_id"))
        options.cloud.aws_access_key_id = config["aws_access_key_id"].get<std::string>();
    if (config.contains("aws_secret_access_key"))
        options.cloud.aws_secret_access_key = config["aws_secret_access_key"].get<std::string>();
    if (config.contains("aws_session_token"))
        options.cloud.aws_session_token = config["aws_session_token"].get<std::string>();
    if (config.contains("gcp_project"))
        options.cloud.gcp_project = config["gcp_project"].get<std::string>();
    if (config.contains("gcp_location"))
        options.cloud.gcp_location = config["gcp_location"].get<std::string>();

    if (config.contains("extra_body"))
    {
        if (!config["extra_body"].is_object())
            throw std::invalid_argument("'extra_body' must be a JSON object");
        for (auto it = config["extra_body"].begin(); it != config["extra_body"].end(); ++it)
            options.extra_body[it.key()] = it.value();
    }

    if (config.contains("extra_headers"))
    {
        if (!config["extra_headers"].is_object())
            throw std::invalid_argument("'extra_headers' must be a JSON object");
        for (auto it = config["extra_headers"].begin(); it != config["extra_headers"].end(); ++it)
        {
            if (!it.value().is_string())
                throw std::invalid_argument("'extra_headers' values must be strings");
            options.extra_headers[it.key()] = it.value().get<std::string>();
        }
    }

    return options;
}

} // namespace detail

class Agent
{
public:
    class Builder;

    using LlmProvider = agent_sdk::LlmProvider;
    using StreamChunk = agent_sdk::StreamChunk;
    using StreamCallback = std::function<void(const StreamChunk &)>;

    Agent(LlmProvider provider,
          std::string model,
          std::string system_prompt,
          std::vector<std::shared_ptr<Tool>> tools,
          std::string api_key = "");

    Agent(LlmProvider provider,
          std::string model,
          std::string system_prompt,
          std::vector<std::shared_ptr<Tool>> tools,
          AgentOptions options,
          std::string api_key = "",
          std::unique_ptr<HttpTransport> transport = nullptr);

    Agent(std::unique_ptr<ProviderAdapter> adapter,
          std::string system_prompt,
          std::vector<std::shared_ptr<Tool>> tools,
          AgentOptions options = AgentOptions{},
          std::string api_key = "",
          std::unique_ptr<HttpTransport> transport = nullptr);

    Agent(const nlohmann::json &config, std::vector<std::shared_ptr<Tool>> tools);

    ~Agent();

    Agent(Agent &&) noexcept;
    Agent &operator=(Agent &&) noexcept;
    Agent(const Agent &) = delete;
    Agent &operator=(const Agent &) = delete;

    nlohmann::json processMessage(const std::string &user_id, const std::string &message);

    void processMessageStream(const std::string &user_id,
                              const std::string &message,
                              StreamCallback callback);

    AgentResult run(const std::string &user_id,
                    const std::string &message,
                    RunOptions run_options = RunOptions{});

    AgentResult runStream(const std::string &user_id,
                          const std::string &message,
                          StreamCallback callback,
                          RunOptions run_options = RunOptions{});

#if AGENT_SDK_HAS_MULTIMODAL
    AgentResult run(const std::string &user_id,
                    const std::vector<ContentPart> &parts,
                    RunOptions run_options = RunOptions{});

    AgentResult runStream(const std::string &user_id,
                          const std::vector<ContentPart> &parts,
                          StreamCallback callback,
                          RunOptions run_options = RunOptions{});
#endif

    void clearHistory(const std::string &user_id);
    void clearAllHistories();
    nlohmann::json getHistory(const std::string &user_id) const;
    void setHistory(const std::string &user_id, const nlohmann::json &messages);

#if AGENT_SDK_HAS_MEMORY
    void setCompaction(memory::CompactionOptions options);
    memory::CompactionStats compactHistory(const std::string &user_id);
#endif

#if AGENT_SDK_HAS_DURABLE
    /// Configure checkpoint persistence and human-in-the-loop interrupt policy.
    void setCheckpointStore(std::shared_ptr<durable::CheckpointStore> store,
                            durable::InterruptPolicy interrupt_policy = {});

    /// Configure full durability options (`store`, `interrupt_policy`, checkpointing flags).
    void setDurableOptions(durable::DurableOptions options);

    /// Return the configured `DurableOptions`.
    durable::DurableOptions durableOptions() const;

    /// Return the configured `CheckpointStore`, or nullptr if durability is disabled.
    std::shared_ptr<durable::CheckpointStore> checkpointStore() const;

    /// Run a checkpointed turn under `thread_id`, supporting crash recovery and HITL pauses.
    durable::DurableResult runDurable(const std::string &thread_id,
                                      const std::string &message,
                                      RunOptions run_options = {},
                                      const std::string &user_id = {});

    /// Streaming variant of `runDurable`.
    durable::DurableResult runDurableStream(const std::string &thread_id,
                                            const std::string &message,
                                            StreamCallback callback,
                                            RunOptions run_options = {},
                                            const std::string &user_id = {});

    /// Resume the latest checkpoint saved for `thread_id`.
    durable::DurableResult resumeRun(const std::string &thread_id,
                                     durable::ResumeOptions resume_options = {},
                                     StreamCallback callback = nullptr);

    /// Resume execution directly from an explicit `checkpoint_id`.
    durable::DurableResult resumeFromCheckpoint(const std::string &checkpoint_id,
                                                durable::ResumeOptions resume_options = {},
                                                StreamCallback callback = nullptr);

    /// Time-travel branch from `checkpoint_id` into `new_thread_id`.
    durable::DurableResult forkFromCheckpoint(
        const std::string &checkpoint_id,
        const std::string &new_thread_id,
        const std::optional<std::string> &new_user_message = std::nullopt,
        durable::ResumeOptions resume_options = {},
        StreamCallback callback = nullptr);

    /// List all checkpoints stored for `thread_id` in chronological order.
    std::vector<durable::AgentCheckpoint> getCheckpoints(const std::string &thread_id) const;

    /// Return root-to-target lineage ending at `checkpoint_id`.
    std::vector<durable::AgentCheckpoint> getCheckpointLineage(
        const std::string &checkpoint_id) const;
#endif

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    /// Run a turn enforcing `schema` with bounded automatic repair retries.
    structured::StructuredResult<nlohmann::json> runStructuredJson(
        const std::string &user_id,
        const std::string &message,
        const nlohmann::json &schema,
        std::string schema_name = "structured_output",
        structured::StructuredOptions options = {});

    /// Run a turn enforcing `SchemaTraits<T>` and decoding the typed C++ struct/value.
    template <typename T>
    structured::StructuredResult<T> runStructured(
        const std::string &user_id,
        const std::string &message,
        structured::StructuredOptions options = {},
        std::string schema_name = {});
#endif

    void addHook(std::shared_ptr<AgentHook> hook);

    /// Process-wide log sink. Equivalent to `agent_sdk::set_logger`.
    static void setLogger(LogCallback callback)
    {
        agent_sdk::set_logger(std::move(callback));
    }

    /// Process-wide log threshold. Equivalent to `agent_sdk::set_log_level`.
    static void setLogLevel(LogLevel level)
    {
        agent_sdk::set_log_level(level);
    }

    LlmProvider provider() const;
    const std::string &model() const;
    const AgentOptions &options() const;

private:
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
    template <typename T, typename ParseFn>
    structured::StructuredResult<T> execute_structured_loop(
        const std::string &user_id,
        const std::string &message,
        const std::string &schema_name,
        const nlohmann::json &schema,
        const structured::StructuredOptions &structured_options,
        const ParseFn &parse_fn);
#endif
    class AgentImpl;
    std::unique_ptr<AgentImpl> pImpl;
};

class Agent::Builder
{
public:
    Builder &provider(LlmProvider provider)
    {
        provider_ = provider;
        return *this;
    }

    Builder &model(std::string model)
    {
        model_ = std::move(model);
        return *this;
    }

    Builder &systemPrompt(std::string system_prompt)
    {
        system_prompt_ = std::move(system_prompt);
        return *this;
    }

    Builder &tools(std::vector<std::shared_ptr<Tool>> tools)
    {
        tools_ = std::move(tools);
        return *this;
    }

    Builder &apiKey(std::string api_key)
    {
        api_key_ = std::move(api_key);
        return *this;
    }

    Builder &options(AgentOptions options)
    {
        options_ = std::move(options);
        return *this;
    }

    Builder &baseUrl(std::string base_url)
    {
        options_.base_url = std::move(base_url);
        return *this;
    }

    Builder &maxIterations(int max_iterations)
    {
        options_.max_iterations = max_iterations;
        return *this;
    }

    Builder &adapter(std::unique_ptr<ProviderAdapter> adapter)
    {
        adapter_ = std::move(adapter);
        return *this;
    }

    Builder &transport(std::unique_ptr<HttpTransport> transport)
    {
        transport_ = std::move(transport);
        return *this;
    }

#if AGENT_SDK_HAS_MCP
    Builder &mcpClient(std::shared_ptr<mcp::McpClient> client,
                       mcp::McpToolFilter filter = mcp::McpToolFilter{})
    {
        if (!client)
            throw std::invalid_argument("mcpClient must not be null");
        mcp_clients_.push_back({std::move(client), std::move(filter)});
        return *this;
    }
#endif

#if AGENT_SDK_HAS_MEMORY
    Builder &memory(std::shared_ptr<memory::MemoryManager> manager,
                    bool register_tools = false)
    {
        if (!manager)
            throw std::invalid_argument("memory manager must not be null");
        memory_manager_ = std::move(manager);
        register_memory_tools_ = register_tools;
        return *this;
    }

    Builder &compaction(memory::CompactionOptions options)
    {
        options.validate();
        compaction_options_ = std::move(options);
        return *this;
    }
#endif

#if AGENT_SDK_HAS_TELEMETRY
    Builder &tracer(std::shared_ptr<telemetry::Tracer> tracer,
                    std::string system_name = {})
    {
        if (!tracer)
            throw std::invalid_argument("tracer must not be null");
        tracer_ = std::move(tracer);
        tracer_system_ = std::move(system_name);
        return *this;
    }
#endif

#if AGENT_SDK_HAS_DURABLE
    Builder &checkpointStore(std::shared_ptr<durable::CheckpointStore> store,
                             durable::InterruptPolicy interrupt_policy = {})
    {
        if (!store)
            throw std::invalid_argument("checkpointStore must not be null");
        durable::DurableOptions opts;
        if (durable_options_.has_value())
            opts = *durable_options_;
        opts.store = std::move(store);
        opts.interrupt_policy = std::move(interrupt_policy);
        durable_options_ = std::move(opts);
        return *this;
    }

    Builder &durable(durable::DurableOptions options)
    {
        options.validate();
        durable_options_ = std::move(options);
        return *this;
    }
#endif

    Agent build()
    {
        std::vector<std::shared_ptr<Tool>> all_tools = std::move(tools_);
#if AGENT_SDK_HAS_MCP
        for (const auto &reg : mcp_clients_)
        {
            auto discovered = reg.client->as_tools(reg.filter);
            for (auto &tool : discovered)
                all_tools.push_back(std::move(tool));
        }
#endif
#if AGENT_SDK_HAS_MEMORY
        if (memory_manager_ && register_memory_tools_)
        {
            auto mem_tools = memory_manager_->as_tools();
            for (auto &tool : mem_tools)
                all_tools.push_back(std::move(tool));
        }
#endif
        Agent built =
            adapter_
                ? Agent(std::move(adapter_),
                        std::move(system_prompt_),
                        std::move(all_tools),
                        std::move(options_),
                        std::move(api_key_),
                        std::move(transport_))
                : Agent(provider_,
                        std::move(model_),
                        std::move(system_prompt_),
                        std::move(all_tools),
                        std::move(options_),
                        std::move(api_key_),
                        std::move(transport_));

#if AGENT_SDK_HAS_TELEMETRY
        if (tracer_)
        {
            const std::string sys = tracer_system_.empty()
                                        ? std::string(to_string(built.provider()))
                                        : tracer_system_;
            // Register telemetry before memory so invoke_agent wraps memory recall latency and errors.
            built.addHook(tracer_->make_hook(sys, built.model()));
        }
#endif
#if AGENT_SDK_HAS_MEMORY
        if (compaction_options_.has_value())
            built.setCompaction(std::move(*compaction_options_));
        if (memory_manager_)
            built.addHook(memory_manager_->make_hook());
#endif
#if AGENT_SDK_HAS_DURABLE
        if (durable_options_.has_value())
            built.setDurableOptions(std::move(*durable_options_));
#endif
        return built;
    }

private:
#if AGENT_SDK_HAS_MCP
    struct McpClientRegistration
    {
        std::shared_ptr<mcp::McpClient> client;
        mcp::McpToolFilter filter;
    };
    std::vector<McpClientRegistration> mcp_clients_;
#endif
#if AGENT_SDK_HAS_MEMORY
    std::shared_ptr<memory::MemoryManager> memory_manager_;
    bool register_memory_tools_ = false;
    std::optional<memory::CompactionOptions> compaction_options_;
#endif
#if AGENT_SDK_HAS_TELEMETRY
    std::shared_ptr<telemetry::Tracer> tracer_;
    std::string tracer_system_;
#endif
#if AGENT_SDK_HAS_DURABLE
    std::optional<durable::DurableOptions> durable_options_;
#endif
    LlmProvider provider_ = LlmProvider::OLLAMA;
    std::string model_;
    std::string system_prompt_;
    std::vector<std::shared_ptr<Tool>> tools_;
    std::string api_key_;
    AgentOptions options_;
    std::unique_ptr<ProviderAdapter> adapter_;
    std::unique_ptr<HttpTransport> transport_;
};

class Agent::AgentImpl
{
    friend class Agent;

public:
    AgentImpl(LlmProvider provider,
              std::string model,
              std::string system_prompt,
              std::vector<std::shared_ptr<Tool>> tools,
              AgentOptions options,
              std::string api_key,
              std::unique_ptr<ProviderAdapter> custom_adapter = nullptr,
              std::unique_ptr<HttpTransport> custom_transport = nullptr)
        : provider_(custom_adapter ? custom_adapter->kind() : provider),
          model_(std::move(model)),
          system_prompt_(std::move(system_prompt)),
          api_key_(std::move(api_key)),
          options_(std::move(options))
    {
        if (!api_key_.empty())
            detail::register_secret(api_key_);
        if (!options_.cloud.aws_secret_access_key.empty())
            detail::register_secret(options_.cloud.aws_secret_access_key);
        if (!options_.cloud.aws_session_token.empty())
            detail::register_secret(options_.cloud.aws_session_token);
        detail::register_header_secrets(options_.extra_headers);

        if (!custom_adapter && model_.empty())
            throw std::invalid_argument("model must not be empty");
        if (options_.max_iterations < 1)
            throw std::invalid_argument("max_iterations must be at least 1");
        if (options_.loop_detection.max_repeats < 1)
            throw std::invalid_argument("max_repeats must be at least 1");
        if (options_.http.connect_timeout.count() <= 0)
            throw std::invalid_argument("connect_timeout must be positive");
        if (options_.http.connect_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("connect_timeout exceeds maximum supported duration");
        if (options_.http.read_timeout.count() <= 0)
            throw std::invalid_argument("read_timeout must be positive");
        if (options_.http.read_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("read_timeout exceeds maximum supported duration");
        if (options_.http.write_timeout.count() <= 0)
            throw std::invalid_argument("write_timeout must be positive");
        if (options_.http.write_timeout.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("write_timeout exceeds maximum supported duration");
        if (options_.retry.max_retries < 0)
            throw std::invalid_argument("max_retries must not be negative");
        if (options_.retry.initial_backoff.count() < 0)
            throw std::invalid_argument("initial_backoff must not be negative");
        if (options_.retry.initial_backoff.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("initial_backoff exceeds maximum supported duration");
        if (options_.retry.max_backoff.count() < 0)
            throw std::invalid_argument("max_backoff must not be negative");
        if (options_.retry.max_backoff.count() > detail::kMaxTimeoutMs)
            throw std::invalid_argument("max_backoff exceeds maximum supported duration");
        if (options_.retry.initial_backoff > options_.retry.max_backoff)
            throw std::invalid_argument("initial_backoff must not exceed max_backoff");
        if (!std::isfinite(options_.retry.backoff_multiplier) ||
            options_.retry.backoff_multiplier <= 0.0)
        {
            throw std::invalid_argument("backoff_multiplier must be finite and positive");
        }
        if (options_.usage_limits.max_total_tokens &&
            *options_.usage_limits.max_total_tokens < 1)
        {
            throw std::invalid_argument("max_total_tokens must be at least 1");
        }
        if (options_.usage_limits.max_tool_calls &&
            *options_.usage_limits.max_tool_calls < 0)
        {
            throw std::invalid_argument("max_tool_calls must not be negative");
        }
        if (options_.model.max_tokens && *options_.model.max_tokens < 1)
            throw std::invalid_argument("max_tokens must be at least 1");
        if (options_.model.temperature && !std::isfinite(*options_.model.temperature))
            throw std::invalid_argument("temperature must be finite");
        if (options_.model.top_p && !std::isfinite(*options_.model.top_p))
            throw std::invalid_argument("top_p must be finite");
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (options_.model.response_format)
            options_.model.response_format->validate();
#endif

        if (!custom_adapter)
        {
            const bool is_anthropic_thinking =
                (provider_ == LlmProvider::ANTHROPIC) ||
                (provider_ == LlmProvider::VERTEX_AI &&
                 detail::vertex_is_claude_model(model_, options_.base_url)) ||
                (provider_ == LlmProvider::BEDROCK &&
                 detail::bedrock_is_claude_model(model_));
            if (is_anthropic_thinking && options_.model.enable_thinking &&
                *options_.model.enable_thinking &&
                options_.model.max_tokens.value_or(4096) <= 1024)
            {
                throw std::invalid_argument(
                    "max_tokens must be greater than 1024 when enable_thinking is enabled "
                    "for Anthropic/Vertex/Bedrock Claude");
            }

            if (provider_ == LlmProvider::BEDROCK &&
                options_.cloud.aws_access_key_id.empty() !=
                    options_.cloud.aws_secret_access_key.empty())
            {
                throw std::invalid_argument(
                    "BEDROCK SigV4 authentication requires both aws_access_key_id and aws_secret_access_key");
            }
        }

        tools_.add_all(tools);
        tool_schemas_ = tools_.schemas();

        adapter_ = custom_adapter
                       ? std::move(custom_adapter)
                       : detail::make_provider(provider_, model_, api_key_, options_);
        transport_ = custom_transport
                         ? std::move(custom_transport)
                         : std::make_unique<HttplibTransport>();
    }

    struct ExecuteBudgetState
    {
        Usage prior_usage;
        bool has_prior_usage = false;
        int prior_tool_calls = 0;
        std::string final_turn_text;
    };

    AgentResult execute(const std::string &user_id,
                        const nlohmann::json &user_content,
                        const StreamCallback *callback,
                        const RunOptions &run_options,
                        ExecuteBudgetState *budget_state = nullptr)
    {
        // Serialize runs of the same agent; hooks may re-enter history access.
        std::lock_guard<std::recursive_mutex> run_lock(mutex_);

        AgentResult result;
        bool done_emitted = false;

        auto emit = [&](StreamChunk::Type type, nlohmann::json data)
        {
            if (callback && *callback)
                (*callback)(StreamChunk{type, std::move(data)});
        };

        auto emit_done = [&]()
        {
            if (!done_emitted)
            {
                done_emitted = true;
                emit(StreamChunk::DONE, nlohmann::json::object());
            }
        };

        auto emit_error = [&](const Error &error)
        {
            emit(StreamChunk::ERROR, detail::error_to_json(detail::sanitize_error(error)));
        };

        auto fail = [&](const Error &error)
        {
            Error sanitized = detail::sanitize_error(error);
            result.stop_reason = detail::stop_reason_for(sanitized.code);
            result.error = sanitized;
            emit_error(sanitized);
        };

        if (executing_)
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Re-entrant Agent run is not allowed";
            error.detail = "Agent::run/runStream cannot be called from inside an active hook or callback";
            fail(error);
            emit_done();
            return result;
        }

        struct ExecutingGuard
        {
            bool &flag;
            explicit ExecutingGuard(bool &active) : flag(active) { flag = true; }
            ~ExecutingGuard() { flag = false; }
        } executing_guard{executing_};

        detail::register_header_secrets(run_options.extra_headers);

        if (run_options.max_iterations != -1 && run_options.max_iterations < 1)
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid run configuration";
            error.detail = "max_iterations must be -1 or at least 1";
            fail(error);
            emit_done();
            return result;
        }

        if (run_options.read_timeout &&
            (run_options.read_timeout->count() <= 0 ||
             run_options.read_timeout->count() > detail::kMaxTimeoutMs))
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid run configuration";
            error.detail = run_options.read_timeout->count() <= 0
                               ? "read_timeout must be positive"
                               : "read_timeout exceeds maximum supported duration";
            fail(error);
            emit_done();
            return result;
        }

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (run_options.response_format)
        {
            try
            {
                run_options.response_format->validate();
            }
            catch (const std::exception &e)
            {
                Error error;
                error.code = ErrorCode::InvalidConfig;
                error.message = "Invalid run response_format";
                error.detail = e.what();
                fail(error);
                emit_done();
                return result;
            }
        }
#endif

        struct HistoryCleanupGuard
        {
            std::map<std::string, std::vector<nlohmann::json>> &histories;
            const std::string &user_id;
            bool done = false;

            void run()
            {
                if (done)
                    return;
                done = true;
                const auto it = histories.find(user_id);
                if (it != histories.end())
                    detail::drop_incomplete_tool_turn(it->second);
            }

            ~HistoryCleanupGuard()
            {
                try
                {
                    run();
                }
                catch (...)
                {
                }
            }
        } history_cleanup{histories_, user_id};

        auto history = [&]() -> std::vector<nlohmann::json> &
        {
            return histories_[user_id];
        };

        std::vector<std::shared_ptr<AgentHook>> entered_before_agent_hooks;
        bool all_before_agent_completed = false;

        try
        {
            if (history().empty() && !system_prompt_.empty())
            {
                history().push_back({{"role", "system"}, {"content", system_prompt_}});
            }
            history().push_back({{"role", "user"}, {"content", user_content}});

            const auto before_agent_hooks = hooks_;
            entered_before_agent_hooks.reserve(before_agent_hooks.size());
            for (const auto &hook : before_agent_hooks)
            {
                entered_before_agent_hooks.push_back(hook);
                hook->before_agent(user_id, history());
            }
            all_before_agent_completed = true;

            const int max_iterations =
                run_options.max_iterations >= 0 ? run_options.max_iterations
                                                : options_.max_iterations;

            const bool loop_detection = options_.loop_detection.enabled;
            const int max_repeats = options_.loop_detection.max_repeats;

            std::string last_signature;
            int repeated_signature_count = 0;
            int executed_tool_calls = budget_state ? budget_state->prior_tool_calls : 0;
            int iteration = 0;
            Usage run_usage;
            Usage aggregate_usage = budget_state ? budget_state->prior_usage : Usage{};
            bool have_usage = budget_state ? budget_state->has_prior_usage : false;
            if (budget_state)
                budget_state->final_turn_text.clear();
            bool abort = false;

            for (;;)
            {
                if (is_cancelled(run_options))
                {
                    fail(detail::cancelled_error());
                    break;
                }

                if (iteration >= max_iterations)
                {
                    Error error;
                    error.code = ErrorCode::MaxIterationsReached;
                    error.message = "Agent reached maximum iterations.";
                    error.detail = "max_iterations=" + std::to_string(max_iterations);
                    fail(error);
                    break;
                }

                if (options_.usage_limits.max_total_tokens && have_usage &&
                    aggregate_usage.total_tokens >= *options_.usage_limits.max_total_tokens)
                {
                    Error error;
                    error.code = ErrorCode::UsageLimitReached;
                    error.message = "Token usage limit reached";
                    error.detail = "total_tokens=" + std::to_string(aggregate_usage.total_tokens);
                    fail(error);
                    break;
                }

#if AGENT_SDK_HAS_MEMORY
                if (compaction_options_.enabled)
                    memory::ContextCompactor(compaction_options_).compact(history());
#endif
                detail::trim_history(history(), options_.history.max_messages);

                ProviderRequest provider_request =
                    adapter_->build_request(history(), tool_schemas_, options_, run_options);

                const auto before_model_hooks = hooks_;
                for (const auto &hook : before_model_hooks)
                    hook->before_model(user_id, provider_request.body, provider_request.headers);
                detail::register_header_secrets(provider_request.headers);

                HttpRequest http_request;
                http_request.method = "POST";
                http_request.url = provider_request.url;
                http_request.headers = provider_request.headers;
                http_request.body = detail::safe_json_dump(provider_request.body);
                http_request.content_type = "application/json";
                adapter_->finalize_http_request(http_request, options_, run_options);
                detail::register_header_secrets(http_request.headers);

                ProviderTurn turn;
                Error stream_error;
                if (!stream_turn(http_request, run_options, callback, turn, stream_error))
                {
                    fail(stream_error);
                    break;
                }

                ++iteration;
                result.iterations = iteration;
                result.text += turn.text;
                if (budget_state)
                    budget_state->final_turn_text = turn.text;
                result.thinking += turn.thinking;
                if (!turn.finish_reason.empty())
                    result.finish_reason = turn.finish_reason;

                if (turn.usage)
                {
                    run_usage.add(*turn.usage);
                    aggregate_usage.add(*turn.usage);
                    have_usage = true;
                    result.usage = run_usage;
                    emit(StreamChunk::USAGE, turn.usage->to_json());
                }

                const auto after_model_hooks = hooks_;
                for (const auto &hook : after_model_hooks)
                {
                    hook->after_model(user_id, turn.text, turn.thinking,
                                      turn.tool_calls, turn.usage);
                }

                if (options_.usage_limits.max_total_tokens && have_usage &&
                    aggregate_usage.total_tokens >= *options_.usage_limits.max_total_tokens)
                {
                    Error error;
                    error.code = ErrorCode::UsageLimitReached;
                    error.message = "Token usage limit reached";
                    error.detail = "total_tokens=" + std::to_string(aggregate_usage.total_tokens);
                    fail(error);
                    break;
                }

                if (turn.tool_calls.empty())
                {
                    if (!turn.text.empty() || !turn.thinking_blocks.empty())
                    {
                        nlohmann::json assistant_message = {
                            {"role", "assistant"},
                            {"content", turn.text}};
                        if (!turn.thinking_blocks.empty())
                            assistant_message["thinking_blocks"] = turn.thinking_blocks;
                        history().push_back(std::move(assistant_message));
                    }

                    if (stop_condition_met(result, iteration, aggregate_usage, have_usage))
                        result.stop_reason = StopReason::StopCondition;
                    else
                        result.stop_reason = StopReason::Completed;
                    break;
                }

                const std::string signature = detail::tool_signature(turn.tool_calls);
                if (loop_detection)
                {
                    if (signature == last_signature)
                    {
                        ++repeated_signature_count;
                    }
                    else
                    {
                        last_signature = signature;
                        repeated_signature_count = 1;
                    }

                    if (repeated_signature_count >= max_repeats)
                    {
                        Error error;
                        error.code = ErrorCode::LoopDetected;
                        error.message = "Repeated tool call detected";
                        error.detail = "The model issued the same tool call batch repeatedly.";
                        error.tool_signature = signature;
                        fail(error);
                        break;
                    }
                }

                history().push_back(detail::assistant_tool_message(
                    turn.text, turn.tool_calls, turn.thinking_blocks));

                bool terminal_success = false;

                for (const auto &call : turn.tool_calls)
                {
                    if (is_cancelled(run_options))
                    {
                        fail(detail::cancelled_error());
                        abort = true;
                        break;
                    }

                    if (options_.usage_limits.max_tool_calls &&
                        executed_tool_calls >= *options_.usage_limits.max_tool_calls)
                    {
                        Error error;
                        error.code = ErrorCode::UsageLimitReached;
                        error.message = "Tool call limit reached";
                        error.detail = "tool_calls=" + std::to_string(executed_tool_calls);
                        fail(error);
                        abort = true;
                        break;
                    }

                    nlohmann::json arguments;
                    std::string parse_error;
                    if (!detail::parse_json_object(call.arguments, arguments, parse_error))
                    {
                        record_invalid_tool_args(
                            user_id, call, parse_error, result, executed_tool_calls,
                            emit_error, []() {});
                        continue;
                    }

                    run_single_tool_call(
                        user_id,
                        user_id,
                        call,
                        std::move(arguments),
                        result,
                        terminal_success,
                        executed_tool_calls,
                        emit,
                        emit_error,
                        []() {});
                }

                if (abort)
                    break;

                if (terminal_success)
                {
                    result.stop_reason = StopReason::TerminalTool;
                    break;
                }

                if (stop_condition_met(result, iteration, aggregate_usage, have_usage))
                {
                    result.stop_reason = StopReason::StopCondition;
                    break;
                }
            }
        }
        catch (const std::exception &e)
        {
            Error error;
            error.code = ErrorCode::InternalError;
            error.message = "An internal error occurred.";
            error.detail = e.what();
            fail(error);
        }
        catch (...)
        {
            Error error;
            error.code = ErrorCode::InternalError;
            error.message = "An internal error occurred.";
            error.detail = "unknown exception";
            fail(error);
        }

        history_cleanup.run();

        emit_done();

        const auto after_agent_hooks =
            all_before_agent_completed ? hooks_ : entered_before_agent_hooks;
        for (const auto &hook : after_agent_hooks)
        {
            try
            {
                hook->after_agent(user_id, result);
            }
            catch (const std::exception &e)
            {
                logf(LogLevel::Warning, "after_agent hook threw: {}", e.what());
            }
            catch (...)
            {
                logf(LogLevel::Warning, "after_agent hook threw an unknown exception");
            }
        }

        return result;
    }

    bool is_cancelled(const RunOptions &run_options) const
    {
        return run_options.cancel_flag && run_options.cancel_flag->load();
    }

    bool stream_turn(const HttpRequest &request,
                     const RunOptions &run_options,
                     const StreamCallback *callback,
                     ProviderTurn &turn,
                     Error &error)
    {
        HttpOptions http_options = options_.http;
        if (run_options.read_timeout)
            http_options.read_timeout = *run_options.read_timeout;

        const int max_retries = std::max(0, options_.retry.max_retries);
        auto backoff = std::min(options_.retry.initial_backoff, options_.retry.max_backoff);

        auto sleep_cancellable = [&](std::chrono::milliseconds duration) -> bool
        {
            if (duration.count() <= 0)
                return !is_cancelled(run_options);

            const auto started = std::chrono::steady_clock::now();
            for (;;)
            {
                if (is_cancelled(run_options))
                    return false;
                const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started);
                if (elapsed >= duration)
                    return true;
                const auto remaining = duration - elapsed;
                const auto max_slice = std::chrono::milliseconds(20);
                std::this_thread::sleep_for(remaining < max_slice ? remaining : max_slice);
            }
        };

        // A retry is only safe before anything reached the caller, otherwise the
        // stream would appear to repeat itself.
        auto retry_now = [&](const Error &retry_error, bool emitted_any, int attempt,
                             bool &cancelled)
        {
            cancelled = false;
            if (!retry_error.retryable || emitted_any || attempt >= max_retries)
                return false;

            logf(LogLevel::Warning,
                 "stream failed (attempt {}/{}), retrying: {}",
                 attempt + 1, max_retries + 1,
                 detail::sanitize_error_text(retry_error.message));

            if (!sleep_cancellable(backoff))
            {
                cancelled = true;
                return false;
            }

            const double max_ms = static_cast<double>(options_.retry.max_backoff.count());
            const double scaled_ms =
                static_cast<double>(backoff.count()) * options_.retry.backoff_multiplier;
            if (!std::isfinite(scaled_ms) || scaled_ms >= max_ms)
            {
                backoff = options_.retry.max_backoff;
            }
            else if (scaled_ms <= 0.0)
            {
                backoff = std::chrono::milliseconds(0);
            }
            else
            {
                backoff = std::chrono::milliseconds(static_cast<long long>(scaled_ms));
            }
            return true;
        };

        for (int attempt = 0;; ++attempt)
        {
            if (is_cancelled(run_options))
            {
                error = detail::cancelled_error();
                return false;
            }

            bool emitted_any = false;
            StreamCallbacks callbacks;
            callbacks.on_text = [&](const std::string &text)
            {
                emitted_any = true;
                if (callback && *callback)
                {
                    (*callback)(StreamChunk{
                        StreamChunk::ASSISTANT_MESSAGE,
                        {{"content", text}}});
                }
            };
            callbacks.on_thinking = [&](const std::string &text)
            {
                emitted_any = true;
                if (callback && *callback)
                {
                    (*callback)(StreamChunk{
                        StreamChunk::THINKING,
                        {{"content", text}}});
                }
            };

            auto decoder = adapter_->create_decoder(callbacks);
            if (!decoder)
            {
                error.code = ErrorCode::InternalError;
                error.message = "ProviderAdapter returned a null stream decoder";
                return false;
            }
            HttpResponse response;
            bool cancelled_during_stream = false;

            const bool ok = transport_->stream(
                request, http_options,
                [&](const char *data, std::size_t size)
                {
                    if (is_cancelled(run_options))
                    {
                        cancelled_during_stream = true;
                        return false;
                    }
                    decoder->feed(data, size);
                    return true;
                },
                response);

            if (cancelled_during_stream || is_cancelled(run_options))
            {
                error = detail::cancelled_error();
                return false;
            }

            if (!ok)
            {
                error = detail::map_transport_error(response);
                bool cancelled_during_backoff = false;
                if (retry_now(error, emitted_any, attempt, cancelled_during_backoff))
                    continue;
                if (cancelled_during_backoff)
                    error = detail::cancelled_error();
                return false;
            }

            turn = decoder->finish();
            if (turn.error)
            {
                bool cancelled_during_backoff = false;
                if (retry_now(*turn.error, emitted_any, attempt, cancelled_during_backoff))
                    continue;
                error = cancelled_during_backoff ? detail::cancelled_error()
                                                 : detail::sanitize_error(*turn.error);
                return false;
            }

            if (turn.text.empty() && turn.thinking.empty() && turn.thinking_blocks.empty() &&
                turn.tool_calls.empty() && !turn.usage.has_value() && turn.finish_reason.empty())
            {
                error.code = ErrorCode::InvalidResponse;
                error.message = "Provider returned an empty stream";
                error.detail =
                    "no text, thinking, tool calls, usage or finish reason were received";
                return false;
            }

            if (turn.finish_reason.empty())
            {
                error.code = ErrorCode::InvalidResponse;
                error.message = "Provider stream ended before completion";
                error.detail = "the response was truncated: no finish reason was received";
                return false;
            }

            return true;
        }
    }

    bool stop_condition_met(const AgentResult &result,
                            int iteration,
                            const Usage &aggregate_usage,
                            bool have_usage) const
    {
        if (options_.stop_conditions.empty())
            return false;

        StopContext context;
        context.iteration = iteration;
        context.text = result.text;
        context.tool_calls = result.tool_calls;
        if (have_usage)
            context.usage = aggregate_usage;

        for (const auto &condition : options_.stop_conditions)
        {
            if (condition && condition(context))
                return true;
        }
        return false;
    }

    LlmProvider provider() const { return provider_; }
    const std::string &model() const { return model_; }
    const AgentOptions &options() const { return options_; }

#if AGENT_SDK_HAS_DURABLE
    struct DurableDispatch
    {
        enum class Mode
        {
            Start = 0,
            ResumeThread,
            ResumeCheckpoint,
            ForkCheckpoint
        };

        Mode mode = Mode::Start;
        std::string thread_id;
        std::string user_id;
        std::string message;
        std::string checkpoint_id;
        std::string new_thread_id;
        std::optional<std::string> fork_message;
        durable::ResumeOptions resume_options;
        RunOptions run_options;
    };

    void set_checkpoint_store(std::shared_ptr<durable::CheckpointStore> store,
                              durable::InterruptPolicy interrupt_policy)
    {
        if (!store)
            throw std::invalid_argument("checkpointStore must not be null");
        durable::DurableOptions opts;
        opts.store = std::move(store);
        opts.interrupt_policy = std::move(interrupt_policy);
        set_durable_options(std::move(opts));
    }

    void set_durable_options(durable::DurableOptions options)
    {
        options.validate();
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        durable_options_ = std::move(options);
    }

    durable::DurableOptions durable_options() const
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return durable_options_;
    }

    std::shared_ptr<durable::CheckpointStore> checkpoint_store() const
    {
        std::lock_guard<std::recursive_mutex> lock(mutex_);
        return durable_options_.store;
    }

    std::vector<durable::AgentCheckpoint> get_checkpoints(const std::string &thread_id) const
    {
        std::shared_ptr<durable::CheckpointStore> store;
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            store = durable_options_.store;
        }
        if (!store)
            throw std::invalid_argument("checkpointStore is not configured on Agent");
        return store->list_checkpoints(thread_id);
    }

    std::vector<durable::AgentCheckpoint> get_checkpoint_lineage(
        const std::string &checkpoint_id) const
    {
        std::shared_ptr<durable::CheckpointStore> store;
        {
            std::lock_guard<std::recursive_mutex> lock(mutex_);
            store = durable_options_.store;
        }
        if (!store)
            throw std::invalid_argument("checkpointStore is not configured on Agent");
        return store->get_lineage(checkpoint_id);
    }

    durable::DurableResult execute_durable(const DurableDispatch &spec,
                                           const StreamCallback *callback)
    {
        std::lock_guard<std::recursive_mutex> run_lock(mutex_);

        const RunOptions &run_options =
            spec.mode == DurableDispatch::Mode::Start ? spec.run_options
                                                      : spec.resume_options.run_options;

        durable::DurableResult out;
        out.thread_id =
            (spec.mode == DurableDispatch::Mode::ForkCheckpoint) ? spec.new_thread_id
                                                                 : spec.thread_id;
        AgentResult &result = out.result;
        bool done_emitted = false;

        auto emit = [&](StreamChunk::Type type, nlohmann::json data)
        {
            if (callback && *callback)
                (*callback)(StreamChunk{type, std::move(data)});
        };

        auto emit_done = [&]()
        {
            if (!done_emitted)
            {
                done_emitted = true;
                emit(StreamChunk::DONE, nlohmann::json::object());
            }
        };

        auto emit_error = [&](const Error &error)
        {
            emit(StreamChunk::ERROR, detail::error_to_json(detail::sanitize_error(error)));
        };

        auto fail = [&](const Error &error)
        {
            Error sanitized = detail::sanitize_error(error);
            result.stop_reason = detail::stop_reason_for(sanitized.code);
            result.error = sanitized;
            out.status = durable::RunStatus::Failed;
            emit_error(sanitized);
        };

        const durable::DurableOptions durable_opts = durable_options_;
        const std::shared_ptr<durable::CheckpointStore> &store = durable_opts.store;
        const durable::InterruptPolicy &policy = durable_opts.interrupt_policy;

        if (!store)
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid durable configuration";
            error.detail = "checkpointStore is not configured on Agent";
            fail(error);
            emit_done();
            return out;
        }

        auto fail_invalid = [&](const std::string &detail_msg) -> durable::DurableResult
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid durable execution arguments";
            error.detail = detail_msg;
            fail(error);
            emit_done();
            return out;
        };

        switch (spec.mode)
        {
        case DurableDispatch::Mode::Start:
        case DurableDispatch::Mode::ResumeThread:
            if (detail::trim_copy(spec.thread_id).empty())
                return fail_invalid("durable thread_id must not be empty");
            break;
        case DurableDispatch::Mode::ResumeCheckpoint:
            if (detail::trim_copy(spec.checkpoint_id).empty())
                return fail_invalid("durable checkpoint_id must not be empty");
            break;
        case DurableDispatch::Mode::ForkCheckpoint:
            if (detail::trim_copy(spec.checkpoint_id).empty())
                return fail_invalid("durable checkpoint_id must not be empty");
            if (detail::trim_copy(spec.new_thread_id).empty())
                return fail_invalid("durable new_thread_id must not be empty");
            break;
        }

        if (executing_)
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Re-entrant Agent run is not allowed";
            error.detail = "Agent durable execution cannot be called inside an active hook or callback";
            fail(error);
            emit_done();
            return out;
        }

        struct ExecutingGuard
        {
            bool &flag;
            explicit ExecutingGuard(bool &active) : flag(active) { flag = true; }
            ~ExecutingGuard() { flag = false; }
        } executing_guard{executing_};

        detail::register_header_secrets(run_options.extra_headers);

        if (run_options.max_iterations != -1 && run_options.max_iterations < 1)
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid run configuration";
            error.detail = "max_iterations must be -1 or at least 1";
            fail(error);
            emit_done();
            return out;
        }

        if (run_options.read_timeout &&
            (run_options.read_timeout->count() <= 0 ||
             run_options.read_timeout->count() > detail::kMaxTimeoutMs))
        {
            Error error;
            error.code = ErrorCode::InvalidConfig;
            error.message = "Invalid run configuration";
            error.detail = run_options.read_timeout->count() <= 0
                               ? "read_timeout must be positive"
                               : "read_timeout exceeds maximum supported duration";
            fail(error);
            emit_done();
            return out;
        }

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (run_options.response_format)
        {
            try
            {
                run_options.response_format->validate();
            }
            catch (const std::exception &e)
            {
                Error error;
                error.code = ErrorCode::InvalidConfig;
                error.message = "Invalid run response_format";
                error.detail = e.what();
                fail(error);
                emit_done();
                return out;
            }
        }
#endif

        if (spec.mode != DurableDispatch::Mode::Start && spec.resume_options.override_history)
        {
            const nlohmann::json &ov = *spec.resume_options.override_history;
            bool valid_hist = ov.is_array();
            if (valid_hist)
            {
                for (const auto &entry : ov)
                {
                    if (!entry.is_object())
                    {
                        valid_hist = false;
                        break;
                    }
                }
            }
            if (!valid_hist)
            {
                Error error;
                error.code = ErrorCode::InvalidConfig;
                error.message = "Invalid resume override_history";
                error.detail = "override_history must be a JSON array of message objects";
                fail(error);
                emit_done();
                return out;
            }
        }

        std::string effective_thread_id;
        std::string effective_user_id;

        struct HistoryCleanupGuard
        {
            std::map<std::string, std::vector<nlohmann::json>> &histories;
            const std::string &thread_id;
            bool done = false;

            void run()
            {
                if (done)
                    return;
                done = true;
                if (thread_id.empty())
                    return;
                const auto it = histories.find(thread_id);
                if (it != histories.end())
                    detail::drop_incomplete_tool_turn(it->second);
            }

            ~HistoryCleanupGuard()
            {
                try
                {
                    run();
                }
                catch (...)
                {
                }
            }
        } history_cleanup{histories_, effective_thread_id};

        auto history = [&]() -> std::vector<nlohmann::json> &
        {
            return histories_[effective_thread_id];
        };

        std::string prev_ckpt_id;
        int iteration = 0;
        int executed_tool_calls = 0;
        std::string last_signature;
        int repeated_signature_count = 0;
        bool terminal_success = false;
        Usage aggregate_usage{};
        bool have_usage = false;
        nlohmann::json run_metadata = nlohmann::json::object();
        std::deque<durable::PendingToolCall> pending_batch;
        std::vector<bool> used_approvals;
        bool saved_terminal_state = false;
        bool checkpointing_active = false;

        auto save_ckpt = [&](const std::string &step_label, durable::RunStatus st)
        {
            durable::AgentCheckpoint ck;
            ck.parent_checkpoint_id = prev_ckpt_id;
            ck.thread_id = effective_thread_id;
            ck.user_id = effective_user_id;
            ck.step_label = step_label;
            ck.status = st;
            ck.iteration = iteration;
            ck.executed_tool_calls = executed_tool_calls;
            ck.last_signature = last_signature;
            ck.repeated_signature_count = repeated_signature_count;
            ck.pending_terminal_stop = terminal_success;
            ck.messages = history();
            if (st == durable::RunStatus::Failed && pending_batch.empty())
                detail::drop_incomplete_tool_turn(ck.messages);
            ck.pending_tools.assign(pending_batch.begin(), pending_batch.end());
            ck.completed_tool_calls = result.tool_calls;
            ck.accumulated_text = result.text;
            ck.accumulated_thinking = result.thinking;
            ck.finish_reason = result.finish_reason;
            if (have_usage)
                ck.usage = aggregate_usage;
            ck.stop_reason = result.stop_reason;
            ck.error = result.error;
            ck.metadata = run_metadata;

            const std::string saved_id = store->save(std::move(ck));
            out.parent_checkpoint_id = prev_ckpt_id;
            out.checkpoint_id = saved_id;
            out.status = st;
            out.pending_tools.assign(pending_batch.begin(), pending_batch.end());
            prev_ckpt_id = saved_id;
        };

        std::vector<std::shared_ptr<AgentHook>> entered_before_agent_hooks;
        bool all_before_agent_completed = false;

        try
        {
            durable::AgentCheckpoint work;
            bool is_new_start = false;
            bool save_fork_clone_only = false;

            if (spec.mode == DurableDispatch::Mode::Start)
            {
                const std::optional<durable::AgentCheckpoint> latest =
                    store->load_latest(spec.thread_id);
                if (latest &&
                    (latest->status == durable::RunStatus::Running ||
                     latest->status == durable::RunStatus::Suspended))
                {
                    Error error;
                    error.code = ErrorCode::InvalidConfig;
                    error.message = "Thread '" + spec.thread_id + "' has an active " +
                                    std::string(durable::to_string(latest->status)) + " checkpoint";
                    error.detail = "Call resumeRun or forkFromCheckpoint instead of starting a new run";
                    out.thread_id = spec.thread_id;
                    out.checkpoint_id = latest->checkpoint_id;
                    out.parent_checkpoint_id = latest->parent_checkpoint_id;
                    fail(error);
                    emit_done();
                    return out;
                }

                work.thread_id = spec.thread_id;
                work.user_id = spec.user_id.empty() ? spec.thread_id : spec.user_id;
                if (latest)
                {
                    prev_ckpt_id = latest->checkpoint_id;
                    work.parent_checkpoint_id = latest->checkpoint_id;
                    if (durable_opts.auto_restore_history)
                    {
                        if (latest->status == durable::RunStatus::Completed)
                        {
                            work.messages = latest->messages;
                        }
                        else
                        {
                            bool restored = false;
                            const auto lineage = store->get_lineage(latest->checkpoint_id);
                            for (auto rit = lineage.rbegin(); rit != lineage.rend(); ++rit)
                            {
                                if (rit->status == durable::RunStatus::Completed)
                                {
                                    work.messages = rit->messages;
                                    restored = true;
                                    break;
                                }
                            }
                            if (!restored)
                            {
                                work.messages = latest->messages;
                                detail::drop_incomplete_tool_turn(work.messages);
                            }
                        }
                    }
                    else
                    {
                        const auto hist_it = histories_.find(spec.thread_id);
                        if (hist_it != histories_.end() && !hist_it->second.empty())
                            work.messages = hist_it->second;
                    }
                }
                else
                {
                    const auto hist_it = histories_.find(spec.thread_id);
                    if (hist_it != histories_.end() && !hist_it->second.empty())
                        work.messages = hist_it->second;
                }

                if (work.messages.empty() && !system_prompt_.empty())
                    work.messages.push_back({{"role", "system"}, {"content", system_prompt_}});
                work.messages.push_back({{"role", "user"}, {"content", spec.message}});
                is_new_start = true;
            }
            else
            {
                const std::optional<durable::AgentCheckpoint> loaded =
                    (spec.mode == DurableDispatch::Mode::ResumeThread)
                        ? store->load_latest(spec.thread_id)
                        : store->load(spec.checkpoint_id);
                if (!loaded)
                {
                    Error error;
                    error.code = ErrorCode::InvalidConfig;
                    error.message = (spec.mode == DurableDispatch::Mode::ResumeThread)
                                        ? ("No checkpoint found for thread '" + spec.thread_id + "'")
                                        : ("Checkpoint not found: '" + spec.checkpoint_id + "'");
                    out.thread_id =
                        spec.mode == DurableDispatch::Mode::ForkCheckpoint ? spec.new_thread_id
                                                                           : spec.thread_id;
                    fail(error);
                    emit_done();
                    return out;
                }

                if (spec.mode == DurableDispatch::Mode::ForkCheckpoint &&
                    store->load_latest(spec.new_thread_id).has_value())
                {
                    Error error;
                    error.code = ErrorCode::InvalidConfig;
                    error.message = "Target fork thread '" + spec.new_thread_id + "' already exists";
                    error.detail = "Choose an unused new_thread_id when forking a checkpoint";
                    out.thread_id = spec.new_thread_id;
                    out.checkpoint_id = loaded->checkpoint_id;
                    out.parent_checkpoint_id = loaded->parent_checkpoint_id;
                    fail(error);
                    emit_done();
                    return out;
                }

                work = *loaded;
                prev_ckpt_id = loaded->checkpoint_id;
                work.parent_checkpoint_id = loaded->checkpoint_id;
                if (spec.mode == DurableDispatch::Mode::ForkCheckpoint)
                {
                    work.thread_id = spec.new_thread_id;
                    if (loaded->user_id.empty() || loaded->user_id == loaded->thread_id)
                        work.user_id = spec.new_thread_id;
                }
                else if (work.user_id.empty())
                {
                    work.user_id = work.thread_id;
                }

                const std::optional<std::string> extra_msg =
                    (spec.mode == DurableDispatch::Mode::ForkCheckpoint && spec.fork_message)
                        ? spec.fork_message
                        : spec.resume_options.inject_user_message;

                if (spec.resume_options.override_history || extra_msg)
                {
                    if (spec.resume_options.override_history)
                    {
                        work.messages.clear();
                        for (const auto &entry : *spec.resume_options.override_history)
                            work.messages.push_back(entry);
                    }
                    else
                    {
                        detail::drop_incomplete_tool_turn(work.messages);
                    }

                    work.pending_tools.clear();
                    work.completed_tool_calls.clear();
                    work.accumulated_text.clear();
                    work.accumulated_thinking.clear();
                    work.finish_reason.clear();
                    work.usage.reset();
                    work.error.reset();
                    work.iteration = 0;
                    work.executed_tool_calls = 0;
                    work.last_signature.clear();
                    work.repeated_signature_count = 0;
                    work.pending_terminal_stop = false;
                    work.stop_reason = StopReason::Completed;
                    work.status = durable::RunStatus::Running;

                    if (work.messages.empty() && !system_prompt_.empty())
                        work.messages.push_back({{"role", "system"}, {"content", system_prompt_}});
                    if (extra_msg)
                        work.messages.push_back({{"role", "user"}, {"content", *extra_msg}});
                }
                else if (work.status == durable::RunStatus::Completed)
                {
                    if (spec.mode != DurableDispatch::Mode::ForkCheckpoint)
                    {
                        histories_[work.thread_id] = work.messages;
                        out.result = work.to_agent_result();
                        out.thread_id = work.thread_id;
                        out.checkpoint_id = loaded->checkpoint_id;
                        out.parent_checkpoint_id = loaded->parent_checkpoint_id;
                        out.status = durable::RunStatus::Completed;
                        emit_done();
                        return out;
                    }
                    save_fork_clone_only = true;
                }
                else
                {
                    if (!spec.resume_options.approvals.empty())
                    {
                        std::set<std::string> pending_ids;
                        for (const auto &pt : work.pending_tools)
                            pending_ids.insert(pt.id);
                        std::set<std::string> seen_approval_ids;
                        for (const auto &app : spec.resume_options.approvals)
                        {
                            if (app.tool_call_id.empty())
                            {
                                if (spec.resume_options.approvals.size() != 1 ||
                                    work.pending_tools.size() != 1)
                                {
                                    Error error;
                                    error.code = ErrorCode::InvalidConfig;
                                    error.message = "Wildcard ToolApproval requires exactly one pending tool call";
                                    error.detail = "Specify explicit tool_call_id values for multi-tool batches";
                                    out.thread_id = work.thread_id;
                                    out.checkpoint_id = loaded->checkpoint_id;
                                    out.parent_checkpoint_id = loaded->parent_checkpoint_id;
                                    out.pending_tools = work.pending_tools;
                                    fail(error);
                                    emit_done();
                                    return out;
                                }
                                continue;
                            }
                            if (pending_ids.find(app.tool_call_id) == pending_ids.end())
                            {
                                Error error;
                                error.code = ErrorCode::InvalidConfig;
                                error.message = "ToolApproval references unknown tool_call_id '" +
                                                app.tool_call_id + "'";
                                error.detail = "Verify pending_tools IDs on the suspended checkpoint";
                                out.thread_id = work.thread_id;
                                out.checkpoint_id = loaded->checkpoint_id;
                                out.parent_checkpoint_id = loaded->parent_checkpoint_id;
                                out.pending_tools = work.pending_tools;
                                fail(error);
                                emit_done();
                                return out;
                            }
                            if (!seen_approval_ids.insert(app.tool_call_id).second)
                            {
                                Error error;
                                error.code = ErrorCode::InvalidConfig;
                                error.message = "Duplicate ToolApproval for tool_call_id '" +
                                                app.tool_call_id + "'";
                                error.detail = "Provide at most one approval decision per tool_call_id";
                                out.thread_id = work.thread_id;
                                out.checkpoint_id = loaded->checkpoint_id;
                                out.parent_checkpoint_id = loaded->parent_checkpoint_id;
                                out.pending_tools = work.pending_tools;
                                fail(error);
                                emit_done();
                                return out;
                            }
                        }
                    }

                    if (work.status == durable::RunStatus::Suspended && !work.pending_tools.empty())
                    {
                        const durable::PendingToolCall &front = work.pending_tools.front();
                        bool has_matching_approval = false;
                        for (const auto &app : spec.resume_options.approvals)
                        {
                            if (app.tool_call_id == front.id ||
                                (app.tool_call_id.empty() &&
                                 spec.resume_options.approvals.size() == 1 &&
                                 work.pending_tools.size() == 1))
                            {
                                has_matching_approval = true;
                                break;
                            }
                        }
                        if (!has_matching_approval)
                        {
                            Error error;
                            error.code = ErrorCode::InvalidConfig;
                            error.message = "Suspended checkpoint requires explicit ToolApproval for pending tool '" +
                                            front.name + "'";
                            error.detail = "pending_tool_call_id=" + front.id;
                            out.thread_id = work.thread_id;
                            out.checkpoint_id = loaded->checkpoint_id;
                            out.parent_checkpoint_id = loaded->parent_checkpoint_id;
                            out.pending_tools = work.pending_tools;
                            // Preserve the Suspended checkpoint so callers can still resume with approval.
                            fail(error);
                            emit_done();
                            return out;
                        }
                    }

                    if (work.status == durable::RunStatus::Failed && work.pending_tools.empty())
                    {
                        detail::drop_incomplete_tool_turn(work.messages);
                        if (work.messages.empty())
                        {
                            Error error;
                            error.code = ErrorCode::InvalidConfig;
                            error.message = "Cannot resume failed checkpoint with empty message history";
                            error.detail = "Supply inject_user_message or override_history";
                            out.thread_id = work.thread_id;
                            out.checkpoint_id = loaded->checkpoint_id;
                            out.parent_checkpoint_id = loaded->parent_checkpoint_id;
                            fail(error);
                            emit_done();
                            return out;
                        }
                        if (work.error && work.error->code == ErrorCode::LoopDetected)
                        {
                            work.last_signature.clear();
                            work.repeated_signature_count = 0;
                        }
                        work.status = durable::RunStatus::Running;
                        work.error.reset();
                        work.stop_reason = StopReason::Completed;
                    }
                }
            }

            if (save_fork_clone_only)
            {
                work.checkpoint_id.clear();
                work.created_at_ms = 0;
                work.step_label = "fork";
                const std::string saved_id = store->save(work);
                histories_[work.thread_id] = work.messages;
                out.result = work.to_agent_result();
                out.thread_id = work.thread_id;
                out.checkpoint_id = saved_id;
                out.parent_checkpoint_id = work.parent_checkpoint_id;
                out.status = durable::RunStatus::Completed;
                emit_done();
                return out;
            }

            effective_thread_id = work.thread_id;
            effective_user_id = work.user_id;
            out.thread_id = effective_thread_id;

            histories_[effective_thread_id] = std::move(work.messages);
            result = work.to_agent_result();
            result.error.reset();
            result.stop_reason = StopReason::Completed;

            iteration = work.iteration;
            executed_tool_calls = work.executed_tool_calls;
            last_signature = work.last_signature;
            repeated_signature_count = work.repeated_signature_count;
            terminal_success = work.pending_terminal_stop;
            aggregate_usage = work.usage.value_or(Usage{});
            have_usage = work.usage.has_value();
            run_metadata = std::move(work.metadata);
            pending_batch.assign(work.pending_tools.begin(), work.pending_tools.end());
            used_approvals.assign(
                spec.mode == DurableDispatch::Mode::Start ? 0 : spec.resume_options.approvals.size(),
                false);
            checkpointing_active = !is_new_start;

            auto take_matching_approval =
                [&](const std::string &call_id) -> const durable::ToolApproval *
            {
                if (spec.mode == DurableDispatch::Mode::Start)
                    return nullptr;
                const auto &apps = spec.resume_options.approvals;
                for (std::size_t i = 0; i < apps.size(); ++i)
                {
                    if (!used_approvals[i] && apps[i].tool_call_id == call_id)
                    {
                        used_approvals[i] = true;
                        return &apps[i];
                    }
                }
                if (apps.size() == 1 && !used_approvals[0] &&
                    apps[0].tool_call_id.empty() && pending_batch.size() == 1)
                {
                    used_approvals[0] = true;
                    return &apps[0];
                }
                return nullptr;
            };

            const auto before_agent_hooks = hooks_;
            entered_before_agent_hooks.reserve(before_agent_hooks.size());
            for (const auto &hook : before_agent_hooks)
            {
                entered_before_agent_hooks.push_back(hook);
                hook->before_agent(effective_user_id, history());
            }
            all_before_agent_completed = true;

            if (is_new_start)
            {
                save_ckpt("start", durable::RunStatus::Running);
                checkpointing_active = true;
            }

            const int max_iterations =
                run_options.max_iterations >= 0 ? run_options.max_iterations
                                                : options_.max_iterations;
            const bool loop_detection = options_.loop_detection.enabled;
            const int max_repeats = options_.loop_detection.max_repeats;
            bool abort = false;

            auto drain_pending = [&]()
            {
                while (!pending_batch.empty())
                {
                    if (is_cancelled(run_options))
                    {
                        fail(detail::cancelled_error());
                        abort = true;
                        break;
                    }

                    if (options_.usage_limits.max_tool_calls &&
                        executed_tool_calls >= *options_.usage_limits.max_tool_calls)
                    {
                        Error error;
                        error.code = ErrorCode::UsageLimitReached;
                        error.message = "Tool call limit reached";
                        error.detail = "tool_calls=" + std::to_string(executed_tool_calls);
                        fail(error);
                        abort = true;
                        break;
                    }

                    durable::PendingToolCall front = pending_batch.front();
                    ToolCall call{front.id, front.name, front.raw_arguments};

                    if (!front.parse_ok)
                    {
                        record_invalid_tool_args(
                            effective_thread_id,
                            call,
                            front.parse_error,
                            result,
                            executed_tool_calls,
                            emit_error,
                            [&]() { pending_batch.pop_front(); });
                        if (durable_opts.checkpoint_after_every_tool && !pending_batch.empty())
                            save_ckpt("after_tool", durable::RunStatus::Running);
                        continue;
                    }

                    const durable::ToolApproval *approval = take_matching_approval(front.id);
                    if (approval)
                    {
                        if (approval->action == durable::InterruptAction::Reject)
                        {
                            const std::string safe_reason = detail::sanitize_error_text(
                                approval->rejection_reason.empty()
                                    ? std::string("Tool call rejected by human reviewer")
                                    : approval->rejection_reason);
                            const nlohmann::json result_json = {
                                {"ok", false},
                                {"rejected", true},
                                {"error", safe_reason}};

                            history().push_back(detail::tool_result_message(call.id, result_json));

                            ToolInvocation inv;
                            inv.id = call.id;
                            inv.name = call.name;
                            inv.arguments = front.arguments;
                            inv.result = result_json;
                            inv.success = false;
                            inv.terminal = false;
                            result.tool_calls.push_back(std::move(inv));
                            ++executed_tool_calls;
                            pending_batch.pop_front();

                            emit(StreamChunk::TOOL_RESULT,
                                 {{"tool_name", call.name},
                                  {"result", result_json},
                                  {"tool_call_id", call.id},
                                  {"success", false},
                                  {"terminal", false},
                                  {"rejected", true}});

                            if (durable_opts.checkpoint_after_every_tool && !pending_batch.empty())
                                save_ckpt("after_tool_rejected", durable::RunStatus::Running);
                            continue;
                        }

                        nlohmann::json exec_args = front.arguments;
                        if (approval->action == durable::InterruptAction::Edit)
                        {
                            if (!approval->edited_arguments || !approval->edited_arguments->is_object())
                            {
                                record_invalid_tool_args(
                                    effective_thread_id,
                                    call,
                                    "edited tool arguments must be a JSON object",
                                    result,
                                    executed_tool_calls,
                                    emit_error,
                                    [&]() { pending_batch.pop_front(); });
                                if (durable_opts.checkpoint_after_every_tool && !pending_batch.empty())
                                    save_ckpt("after_tool", durable::RunStatus::Running);
                                continue;
                            }
                            exec_args = *approval->edited_arguments;
                        }

                        run_single_tool_call(
                            effective_user_id,
                            effective_thread_id,
                            call,
                            std::move(exec_args),
                            result,
                            terminal_success,
                            executed_tool_calls,
                            emit,
                            emit_error,
                            [&]() { pending_batch.pop_front(); });
                        if (durable_opts.checkpoint_after_every_tool && !pending_batch.empty())
                            save_ckpt("after_tool", durable::RunStatus::Running);
                        continue;
                    }

                    if (policy.matches(call, front.arguments))
                    {
                        result.stop_reason = StopReason::Suspended;
                        save_ckpt("before_tool_interrupt", durable::RunStatus::Suspended);
                        saved_terminal_state = true;
                        abort = true;
                        break;
                    }

                    run_single_tool_call(
                        effective_user_id,
                        effective_thread_id,
                        call,
                        front.arguments,
                        result,
                        terminal_success,
                        executed_tool_calls,
                        emit,
                        emit_error,
                        [&]() { pending_batch.pop_front(); });
                    if (durable_opts.checkpoint_after_every_tool && !pending_batch.empty())
                        save_ckpt("after_tool", durable::RunStatus::Running);
                }
            };

            bool finished_early = false;
            if (!pending_batch.empty())
            {
                drain_pending();
                if (abort)
                {
                    finished_early = true;
                }
                else if (terminal_success)
                {
                    result.stop_reason = StopReason::TerminalTool;
                    save_ckpt("terminal_tool", durable::RunStatus::Completed);
                    saved_terminal_state = true;
                    finished_early = true;
                }
                else if (stop_condition_met(result, iteration, aggregate_usage, have_usage))
                {
                    result.stop_reason = StopReason::StopCondition;
                    save_ckpt("stop_condition", durable::RunStatus::Completed);
                    saved_terminal_state = true;
                    finished_early = true;
                }
                else
                {
                    save_ckpt("after_tools", durable::RunStatus::Running);
                }
            }

            if (!finished_early)
            {
                for (;;)
                {
                    if (is_cancelled(run_options))
                    {
                        fail(detail::cancelled_error());
                        break;
                    }

                    if (iteration >= max_iterations)
                    {
                        Error error;
                        error.code = ErrorCode::MaxIterationsReached;
                        error.message = "Agent reached maximum iterations.";
                        error.detail = "max_iterations=" + std::to_string(max_iterations);
                        fail(error);
                        break;
                    }

                    if (options_.usage_limits.max_total_tokens && have_usage &&
                        aggregate_usage.total_tokens >= *options_.usage_limits.max_total_tokens)
                    {
                        Error error;
                        error.code = ErrorCode::UsageLimitReached;
                        error.message = "Token usage limit reached";
                        error.detail = "total_tokens=" + std::to_string(aggregate_usage.total_tokens);
                        fail(error);
                        break;
                    }

#if AGENT_SDK_HAS_MEMORY
                    if (compaction_options_.enabled)
                        memory::ContextCompactor(compaction_options_).compact(history());
#endif
                    detail::trim_history(history(), options_.history.max_messages);

                    ProviderRequest provider_request =
                        adapter_->build_request(history(), tool_schemas_, options_, run_options);

                    const auto before_model_hooks = hooks_;
                    for (const auto &hook : before_model_hooks)
                        hook->before_model(effective_user_id, provider_request.body, provider_request.headers);
                    detail::register_header_secrets(provider_request.headers);

                    HttpRequest http_request;
                    http_request.method = "POST";
                    http_request.url = provider_request.url;
                    http_request.headers = provider_request.headers;
                    http_request.body = detail::safe_json_dump(provider_request.body);
                    http_request.content_type = "application/json";
                    adapter_->finalize_http_request(http_request, options_, run_options);
                    detail::register_header_secrets(http_request.headers);

                    ProviderTurn turn;
                    Error stream_error;
                    if (!stream_turn(http_request, run_options, callback, turn, stream_error))
                    {
                        fail(stream_error);
                        break;
                    }

                    ++iteration;
                    result.iterations = iteration;
                    result.text += turn.text;
                    result.thinking += turn.thinking;
                    if (!turn.finish_reason.empty())
                        result.finish_reason = turn.finish_reason;

                    if (turn.usage)
                    {
                        aggregate_usage.add(*turn.usage);
                        have_usage = true;
                        result.usage = aggregate_usage;
                        emit(StreamChunk::USAGE, turn.usage->to_json());
                    }

                    const auto after_model_hooks = hooks_;
                    for (const auto &hook : after_model_hooks)
                    {
                        hook->after_model(effective_user_id, turn.text, turn.thinking,
                                          turn.tool_calls, turn.usage);
                    }

                    if (options_.usage_limits.max_total_tokens && have_usage &&
                        aggregate_usage.total_tokens >= *options_.usage_limits.max_total_tokens)
                    {
                        Error error;
                        error.code = ErrorCode::UsageLimitReached;
                        error.message = "Token usage limit reached";
                        error.detail = "total_tokens=" + std::to_string(aggregate_usage.total_tokens);
                        fail(error);
                        break;
                    }

                    if (turn.tool_calls.empty())
                    {
                        if (!turn.text.empty() || !turn.thinking_blocks.empty())
                        {
                            nlohmann::json assistant_message = {
                                {"role", "assistant"},
                                {"content", turn.text}};
                            if (!turn.thinking_blocks.empty())
                                assistant_message["thinking_blocks"] = turn.thinking_blocks;
                            history().push_back(std::move(assistant_message));
                        }

                        if (stop_condition_met(result, iteration, aggregate_usage, have_usage))
                            result.stop_reason = StopReason::StopCondition;
                        else
                            result.stop_reason = StopReason::Completed;
                        save_ckpt("completed", durable::RunStatus::Completed);
                        saved_terminal_state = true;
                        break;
                    }

                    // Ensure every tool call has a deterministic non-empty ID so pending_tools round-trips cleanly.
                    {
                        std::set<std::string> used_ids;
                        for (const auto &call : turn.tool_calls)
                        {
                            if (!detail::trim_copy(call.id).empty())
                                used_ids.insert(call.id);
                        }
                        for (std::size_t idx = 0; idx < turn.tool_calls.size(); ++idx)
                        {
                            if (detail::trim_copy(turn.tool_calls[idx].id).empty())
                            {
                                std::string candidate = "call_" + std::to_string(iteration) +
                                                        "_" + std::to_string(idx);
                                std::size_t suffix = 1;
                                while (used_ids.find(candidate) != used_ids.end())
                                {
                                    candidate = "call_" + std::to_string(iteration) + "_" +
                                                std::to_string(idx) + "_" + std::to_string(suffix++);
                                }
                                used_ids.insert(candidate);
                                turn.tool_calls[idx].id = std::move(candidate);
                            }
                        }
                    }

                    const std::string signature = detail::tool_signature(turn.tool_calls);
                    if (loop_detection)
                    {
                        if (signature == last_signature)
                        {
                            ++repeated_signature_count;
                        }
                        else
                        {
                            last_signature = signature;
                            repeated_signature_count = 1;
                        }

                        if (repeated_signature_count >= max_repeats)
                        {
                            Error error;
                            error.code = ErrorCode::LoopDetected;
                            error.message = "Repeated tool call detected";
                            error.detail = "The model issued the same tool call batch repeatedly.";
                            error.tool_signature = signature;
                            fail(error);
                            break;
                        }
                    }

                    history().push_back(detail::assistant_tool_message(
                        turn.text, turn.tool_calls, turn.thinking_blocks));

                    pending_batch.clear();
                    for (const auto &call : turn.tool_calls)
                    {
                        durable::PendingToolCall pt;
                        pt.id = call.id;
                        pt.name = call.name;
                        pt.raw_arguments = call.arguments;
                        pt.parse_ok = detail::parse_json_object(
                            call.arguments, pt.arguments, pt.parse_error);
                        if (!pt.parse_ok)
                            pt.arguments = nlohmann::json::object();
                        pending_batch.push_back(std::move(pt));
                    }
                    terminal_success = false;
                    save_ckpt("after_model", durable::RunStatus::Running);

                    drain_pending();
                    if (abort)
                        break;

                    if (terminal_success)
                    {
                        result.stop_reason = StopReason::TerminalTool;
                        save_ckpt("terminal_tool", durable::RunStatus::Completed);
                        saved_terminal_state = true;
                        break;
                    }

                    if (stop_condition_met(result, iteration, aggregate_usage, have_usage))
                    {
                        result.stop_reason = StopReason::StopCondition;
                        save_ckpt("stop_condition", durable::RunStatus::Completed);
                        saved_terminal_state = true;
                        break;
                    }

                    save_ckpt("after_tools", durable::RunStatus::Running);
                }
            }
        }
        catch (const std::exception &e)
        {
            Error error;
            error.code = ErrorCode::InternalError;
            error.message = "An internal error occurred.";
            error.detail = e.what();
            fail(error);
        }
        catch (...)
        {
            Error error;
            error.code = ErrorCode::InternalError;
            error.message = "An internal error occurred.";
            error.detail = "unknown exception";
            fail(error);
        }

        if (!saved_terminal_state && checkpointing_active)
        {
            try
            {
                save_ckpt("failed", durable::RunStatus::Failed);
            }
            catch (const std::exception &e)
            {
                logf(LogLevel::Warning,
                     "failed to save failure checkpoint: {}",
                     detail::sanitize_error_text(e.what()));
            }
            catch (...)
            {
                logf(LogLevel::Warning, "failed to save failure checkpoint");
            }
        }

        history_cleanup.run();
        emit_done();

        const auto after_agent_hooks =
            all_before_agent_completed ? hooks_ : entered_before_agent_hooks;
        for (const auto &hook : after_agent_hooks)
        {
            try
            {
                hook->after_agent(effective_user_id, result);
            }
            catch (const std::exception &e)
            {
                logf(LogLevel::Warning, "after_agent hook threw: {}", e.what());
            }
            catch (...)
            {
                logf(LogLevel::Warning, "after_agent hook threw an unknown exception");
            }
        }

        return out;
    }
#endif

private:
    template <typename EmitErrorFn, typename OnCommittedFn>
    void record_invalid_tool_args(const std::string &history_key,
                                  const ToolCall &call,
                                  const std::string &parse_error,
                                  AgentResult &result,
                                  int &executed_tool_calls,
                                  const EmitErrorFn &emit_error,
                                  const OnCommittedFn &on_committed)
    {
        const std::string safe_parse_error = detail::sanitize_error_text(parse_error);
        Error error;
        error.code = ErrorCode::InvalidToolArguments;
        error.message = "Invalid tool arguments for '" + call.name + "'";
        error.detail = safe_parse_error;
        error.tool_signature = call.name;
        emit_error(error);

        const nlohmann::json result_json = {
            {"ok", false},
            {"error", detail::sanitize_error_text("invalid arguments: " + safe_parse_error)}};
        histories_[history_key].push_back(detail::tool_result_message(call.id, result_json));

        ToolInvocation invocation;
        invocation.id = call.id;
        invocation.name = call.name;
        invocation.arguments = nlohmann::json::object();
        invocation.result = result_json;
        invocation.success = false;
        result.tool_calls.push_back(std::move(invocation));
        ++executed_tool_calls;
        on_committed();
    }

    template <typename EmitFn, typename EmitErrorFn, typename OnCommittedFn>
    void run_single_tool_call(const std::string &hook_user_id,
                              const std::string &history_key,
                              const ToolCall &call,
                              nlohmann::json arguments,
                              AgentResult &result,
                              bool &terminal_success,
                              int &executed_tool_calls,
                              const EmitFn &emit,
                              const EmitErrorFn &emit_error,
                              const OnCommittedFn &on_committed)
    {
        ToolInvocation invocation;
        invocation.id = call.id;
        invocation.name = call.name;
        invocation.arguments = arguments;

        std::string block_message;
        const auto before_tool_hooks = hooks_;
        for (const auto &hook : before_tool_hooks)
        {
            ToolDecision decision = hook->before_tool(hook_user_id, call, arguments);
            if (!decision.allow)
            {
                block_message = decision.block_message.empty()
                                    ? "Tool call blocked by hook"
                                    : decision.block_message;
                break;
            }
            if (decision.arguments)
                arguments = *decision.arguments;
            if (!arguments.is_object())
                break;
        }

        if (!block_message.empty())
        {
            const std::string safe_block = detail::sanitize_error_text(block_message);
            Error error;
            error.code = ErrorCode::ToolExecutionError;
            error.message = "Tool call blocked: " + call.name;
            error.detail = safe_block;
            error.tool_signature = call.name;
            emit_error(error);

            const nlohmann::json result_json = {
                {"ok", false},
                {"error", safe_block}};
            histories_[history_key].push_back(detail::tool_result_message(call.id, result_json));

            invocation.arguments = arguments.is_object() ? arguments : nlohmann::json::object();
            invocation.result = result_json;
            invocation.success = false;
            result.tool_calls.push_back(std::move(invocation));
            ++executed_tool_calls;
            on_committed();
            return;
        }

        if (!arguments.is_object())
        {
            Error error;
            error.code = ErrorCode::InvalidToolArguments;
            error.message = "Invalid tool arguments for '" + call.name + "'";
            error.detail = "before_tool hook modified arguments to non-object " +
                           std::string(arguments.type_name());
            error.tool_signature = call.name;
            emit_error(error);

            const nlohmann::json result_json = {
                {"ok", false},
                {"error", error.detail}};
            histories_[history_key].push_back(detail::tool_result_message(call.id, result_json));

            invocation.arguments = nlohmann::json::object();
            invocation.result = result_json;
            invocation.success = false;
            result.tool_calls.push_back(std::move(invocation));
            ++executed_tool_calls;
            on_committed();
            return;
        }

        invocation.arguments = arguments;

        emit(StreamChunk::TOOL_CALL,
             {{"tool_name", call.name},
              {"arguments", arguments},
              {"tool_call_id", call.id}});

        const auto started = std::chrono::steady_clock::now();
        nlohmann::json tool_result;
        bool success = true;
        std::shared_ptr<Tool> tool = tools_.find(call.name);

        if (!tool)
        {
            success = false;
            tool_result = {
                {"ok", false},
                {"error", detail::sanitize_error_text("unknown tool: " + call.name)}};

            Error error;
            error.code = ErrorCode::UnknownTool;
            error.message = "Unknown tool: " + call.name;
            error.tool_signature = call.name;
            emit_error(error);
        }
        else
        {
            try
            {
                tool_result = tool->execute(arguments);
            }
            catch (const std::exception &e)
            {
                success = false;
                const std::string safe_error = detail::sanitize_error_text(e.what());
                tool_result = {{"ok", false}, {"error", safe_error}};

                Error error;
                error.code = ErrorCode::ToolExecutionError;
                error.message = "Tool '" + call.name + "' failed";
                error.detail = safe_error;
                error.tool_signature = call.name;
                emit_error(error);
            }
            catch (...)
            {
                success = false;
                tool_result = {
                    {"ok", false},
                    {"error", "tool threw an unknown exception"}};

                Error error;
                error.code = ErrorCode::ToolExecutionError;
                error.message = "Tool '" + call.name + "' failed";
                error.detail = "unknown exception";
                error.tool_signature = call.name;
                emit_error(error);
            }
        }

        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started);

        invocation.duration_ms = elapsed.count();
        invocation.result = tool_result;
        invocation.success = success;

        bool terminal = false;
        if (success && tool)
            terminal = tool->isTerminalResult(tool_result);
        invocation.terminal = terminal;

        // Commit history, result record, and durable pending-queue removal atomically before emitting/after_tool.
        histories_[history_key].push_back(detail::tool_result_message(call.id, tool_result));
        const ToolInvocation committed_invocation = invocation;
        result.tool_calls.push_back(std::move(invocation));
        ++executed_tool_calls;
        if (terminal)
            terminal_success = true;
        on_committed();

        emit(StreamChunk::TOOL_RESULT,
             {{"tool_name", call.name},
              {"result", tool_result},
              {"tool_call_id", call.id},
              {"success", success},
              {"terminal", terminal}});

        const auto after_tool_hooks = hooks_;
        for (const auto &hook : after_tool_hooks)
            hook->after_tool(hook_user_id, committed_invocation);
    }

    LlmProvider provider_;
    std::string model_;
    std::string system_prompt_;
    std::string api_key_;
    AgentOptions options_;
    std::unique_ptr<ProviderAdapter> adapter_;
    std::unique_ptr<HttpTransport> transport_;
    ToolRegistry tools_;
    nlohmann::json tool_schemas_ = nlohmann::json::array();

    std::map<std::string, std::vector<nlohmann::json>> histories_;
    std::vector<std::shared_ptr<AgentHook>> hooks_;
#if AGENT_SDK_HAS_MEMORY
    memory::CompactionOptions compaction_options_;
#endif
#if AGENT_SDK_HAS_DURABLE
    durable::DurableOptions durable_options_;
#endif
    bool executing_ = false;
    mutable std::recursive_mutex mutex_;
};

inline Agent::Agent(LlmProvider provider,
                    std::string model,
                    std::string system_prompt,
                    std::vector<std::shared_ptr<Tool>> tools,
                    std::string api_key)
    : pImpl(std::make_unique<AgentImpl>(provider,
                                        std::move(model),
                                        std::move(system_prompt),
                                        std::move(tools),
                                        AgentOptions{},
                                        std::move(api_key)))
{
}

inline Agent::Agent(LlmProvider provider,
                    std::string model,
                    std::string system_prompt,
                    std::vector<std::shared_ptr<Tool>> tools,
                    AgentOptions options,
                    std::string api_key,
                    std::unique_ptr<HttpTransport> transport)
    : pImpl(std::make_unique<AgentImpl>(provider,
                                        std::move(model),
                                        std::move(system_prompt),
                                        std::move(tools),
                                        std::move(options),
                                        std::move(api_key),
                                        nullptr,
                                        std::move(transport)))
{
}

inline Agent::Agent(std::unique_ptr<ProviderAdapter> adapter,
                    std::string system_prompt,
                    std::vector<std::shared_ptr<Tool>> tools,
                    AgentOptions options,
                    std::string api_key,
                    std::unique_ptr<HttpTransport> transport)
{
    if (!adapter)
        throw std::invalid_argument("adapter must not be null");
    const LlmProvider kind = adapter->kind();
    pImpl = std::make_unique<AgentImpl>(kind,
                                        std::string{},
                                        std::move(system_prompt),
                                        std::move(tools),
                                        std::move(options),
                                        std::move(api_key),
                                        std::move(adapter),
                                        std::move(transport));
}

inline Agent::Agent(const nlohmann::json &config, std::vector<std::shared_ptr<Tool>> tools)
{
    if (!config.is_object())
        throw std::invalid_argument("agent config must be a JSON object");
    if (!config.contains("model"))
        throw std::invalid_argument("agent config is missing required key 'model'");

    try
    {
        const std::string provider_name = config.value("provider", "OLLAMA");
        const LlmProvider provider = detail::parse_provider(provider_name);

        std::string api_key = config.value("api_key", std::string{});
        if (api_key.empty())
            api_key = detail::env_api_key(provider);

        AgentOptions options = detail::options_from_json(config);

        if (provider == LlmProvider::BEDROCK)
        {
            if (options.cloud.aws_region.empty())
                options.cloud.aws_region = detail::read_env_or("AWS_REGION", "AWS_DEFAULT_REGION");
            if (api_key.empty() && options.cloud.aws_access_key_id.empty() &&
                options.cloud.aws_secret_access_key.empty())
            {
                options.cloud.aws_access_key_id = detail::read_env_or("AWS_ACCESS_KEY_ID");
                options.cloud.aws_secret_access_key = detail::read_env_or("AWS_SECRET_ACCESS_KEY");
                if (options.cloud.aws_session_token.empty())
                    options.cloud.aws_session_token = detail::read_env_or("AWS_SESSION_TOKEN");
            }
        }
        else if (provider == LlmProvider::VERTEX_AI)
        {
            if (options.cloud.gcp_project.empty())
                options.cloud.gcp_project = detail::read_env_or("GOOGLE_CLOUD_PROJECT", "GCLOUD_PROJECT");
            if (options.cloud.gcp_location.empty())
                options.cloud.gcp_location = detail::read_env_or("GOOGLE_CLOUD_LOCATION", "VERTEX_AI_LOCATION");
        }

        pImpl = std::make_unique<AgentImpl>(
            provider,
            config["model"].get<std::string>(),
            config.value("system_prompt", std::string{}),
            std::move(tools),
            std::move(options),
            std::move(api_key));

#if AGENT_SDK_HAS_MEMORY
        if (config.contains("compaction"))
        {
            const auto &comp = config["compaction"];
            if (!comp.is_object())
                throw std::invalid_argument("'compaction' must be a JSON object");

            memory::CompactionOptions comp_opts;
            if (comp.contains("enabled"))
                comp_opts.enabled = comp["enabled"].get<bool>();
            if (comp.contains("strategy"))
            {
                comp_opts.strategy = memory::compaction_strategy_from_string(
                    comp["strategy"].get<std::string>());
            }
            if (comp.contains("max_context_tokens"))
            {
                comp_opts.max_context_tokens =
                    detail::require_json_int<std::size_t>(comp, "max_context_tokens");
            }
            if (comp.contains("trigger_ratio"))
                comp_opts.trigger_ratio = comp["trigger_ratio"].get<double>();
            if (comp.contains("target_tokens"))
            {
                comp_opts.target_tokens =
                    detail::require_json_int<std::size_t>(comp, "target_tokens");
            }
            if (comp.contains("preserve_recent_turns"))
            {
                comp_opts.preserve_recent_turns =
                    detail::require_json_int<std::size_t>(comp, "preserve_recent_turns");
            }
            if (comp.contains("max_old_tool_result_chars"))
            {
                comp_opts.max_old_tool_result_chars =
                    detail::require_json_int<std::size_t>(comp, "max_old_tool_result_chars");
            }
            if (comp.contains("max_summary_chars"))
            {
                comp_opts.max_summary_chars =
                    detail::require_json_int<std::size_t>(comp, "max_summary_chars");
            }
            if (comp.contains("summary_prefix"))
                comp_opts.summary_prefix = comp["summary_prefix"].get<std::string>();
            comp_opts.validate();
            pImpl->compaction_options_ = std::move(comp_opts);
        }
#else
        if (config.contains("compaction"))
            throw std::invalid_argument("agent config 'compaction' requires AGENT_SDK_HAS_MEMORY");
#endif
    }
    catch (const nlohmann::json::exception &e)
    {
        throw std::invalid_argument(std::string("invalid agent config: ") + e.what());
    }
}

inline Agent::~Agent() = default;
inline Agent::Agent(Agent &&) noexcept = default;
inline Agent &Agent::operator=(Agent &&) noexcept = default;

inline nlohmann::json Agent::processMessage(const std::string &user_id,
                                            const std::string &message)
{
    nlohmann::json response = nlohmann::json::array();

    processMessageStream(user_id, message, [&](const StreamChunk &chunk)
                         {
        nlohmann::json item;
        switch (chunk.type) {
            case StreamChunk::THINKING:
                item = {{"type", "thinking"}, {"content", chunk.data.value("content", std::string{})}};
                break;
            case StreamChunk::TOOL_CALL:
                item = {{"type", "tool_call"},
                        {"tool_name", chunk.data.value("tool_name", std::string{})},
                        {"arguments", chunk.data.value("arguments", nlohmann::json::object())}};
                if (chunk.data.contains("tool_call_id"))
                    item["tool_call_id"] = chunk.data["tool_call_id"];
                break;
            case StreamChunk::TOOL_RESULT:
                item = {{"type", "tool_result"},
                        {"tool_name", chunk.data.value("tool_name", std::string{})},
                        {"result", chunk.data.value("result", nlohmann::json::object())}};
                if (chunk.data.contains("tool_call_id"))
                    item["tool_call_id"] = chunk.data["tool_call_id"];
                if (chunk.data.contains("success"))
                    item["success"] = chunk.data["success"];
                if (chunk.data.contains("terminal"))
                    item["terminal"] = chunk.data["terminal"];
                break;
            case StreamChunk::ASSISTANT_MESSAGE:
                item = {{"type", "assistant"}, {"content", chunk.data.value("content", std::string{})}};
                break;
            case StreamChunk::ERROR:
                item = {{"type", "error"}, {"message", chunk.data.value("message", std::string{})}};
                if (chunk.data.contains("code"))
                    item["code"] = chunk.data["code"];
                if (chunk.data.contains("detail"))
                    item["detail"] = chunk.data["detail"];
                if (chunk.data.contains("http_status"))
                    item["http_status"] = chunk.data["http_status"];
                if (chunk.data.contains("tool_signature"))
                    item["tool_signature"] = chunk.data["tool_signature"];
                if (chunk.data.contains("retryable"))
                    item["retryable"] = chunk.data["retryable"];
                break;
            case StreamChunk::USAGE:
                item = {{"type", "usage"},
                        {"prompt_tokens", chunk.data.value("prompt_tokens", 0)},
                        {"completion_tokens", chunk.data.value("completion_tokens", 0)},
                        {"total_tokens", chunk.data.value("total_tokens", 0)}};
                break;
            case StreamChunk::DONE:
                item = {{"type", "done"}};
                break;
        }
        response.push_back(std::move(item)); });

    return response;
}

inline void Agent::processMessageStream(const std::string &user_id,
                                        const std::string &message,
                                        StreamCallback callback)
{
    pImpl->execute(user_id, nlohmann::json(message), &callback, RunOptions{});
}

inline AgentResult Agent::run(const std::string &user_id,
                              const std::string &message,
                              RunOptions run_options)
{
    return pImpl->execute(user_id, nlohmann::json(message), nullptr, run_options);
}

inline AgentResult Agent::runStream(const std::string &user_id,
                                    const std::string &message,
                                    StreamCallback callback,
                                    RunOptions run_options)
{
    return pImpl->execute(user_id, nlohmann::json(message), &callback, run_options);
}

#if AGENT_SDK_HAS_MULTIMODAL
namespace detail
{

inline nlohmann::json parts_to_user_content(const std::vector<ContentPart> &parts)
{
    if (parts.empty())
        return nlohmann::json("");
    if (parts.size() == 1 && parts.front().is_text())
        return nlohmann::json(parts.front().text);
    return content_parts_to_json(parts);
}

} // namespace detail

inline AgentResult Agent::run(const std::string &user_id,
                              const std::vector<ContentPart> &parts,
                              RunOptions run_options)
{
    return pImpl->execute(user_id, detail::parts_to_user_content(parts), nullptr, run_options);
}

inline AgentResult Agent::runStream(const std::string &user_id,
                                    const std::vector<ContentPart> &parts,
                                    StreamCallback callback,
                                    RunOptions run_options)
{
    return pImpl->execute(
        user_id, detail::parts_to_user_content(parts), &callback, run_options);
}
#endif

inline void Agent::clearHistory(const std::string &user_id)
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    pImpl->histories_.erase(user_id);
}

inline void Agent::clearAllHistories()
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    pImpl->histories_.clear();
}

inline nlohmann::json Agent::getHistory(const std::string &user_id) const
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    nlohmann::json history = nlohmann::json::array();
    const auto it = pImpl->histories_.find(user_id);
    if (it != pImpl->histories_.end())
    {
        for (const auto &message : it->second)
            history.push_back(message);
    }
    return history;
}

inline void Agent::setHistory(const std::string &user_id, const nlohmann::json &messages)
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    if (!messages.is_array())
        throw std::invalid_argument("history must be a JSON array");

    std::vector<nlohmann::json> converted;
    converted.reserve(messages.size());
    for (const auto &message : messages)
    {
        if (!message.is_object())
            throw std::invalid_argument("history entries must be JSON objects");
        converted.push_back(message);
    }

    pImpl->histories_[user_id] = std::move(converted);
}

#if AGENT_SDK_HAS_MEMORY
inline void Agent::setCompaction(memory::CompactionOptions options)
{
    options.validate();
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    pImpl->compaction_options_ = std::move(options);
}

inline memory::CompactionStats Agent::compactHistory(const std::string &user_id)
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    const auto it = pImpl->histories_.find(user_id);
    if (it == pImpl->histories_.end())
        return memory::CompactionStats{};
    memory::CompactionOptions opts = pImpl->compaction_options_;
    opts.enabled = true;
    return memory::ContextCompactor(std::move(opts)).compact(it->second);
}
#endif

#if AGENT_SDK_HAS_DURABLE
inline void Agent::setCheckpointStore(std::shared_ptr<durable::CheckpointStore> store,
                                      durable::InterruptPolicy interrupt_policy)
{
    pImpl->set_checkpoint_store(std::move(store), std::move(interrupt_policy));
}

inline void Agent::setDurableOptions(durable::DurableOptions options)
{
    pImpl->set_durable_options(std::move(options));
}

inline durable::DurableOptions Agent::durableOptions() const
{
    return pImpl->durable_options();
}

inline std::shared_ptr<durable::CheckpointStore> Agent::checkpointStore() const
{
    return pImpl->checkpoint_store();
}

inline durable::DurableResult Agent::runDurable(const std::string &thread_id,
                                                const std::string &message,
                                                RunOptions run_options,
                                                const std::string &user_id)
{
    AgentImpl::DurableDispatch spec;
    spec.mode = AgentImpl::DurableDispatch::Mode::Start;
    spec.thread_id = thread_id;
    spec.user_id = user_id;
    spec.message = message;
    spec.run_options = std::move(run_options);
    return pImpl->execute_durable(spec, nullptr);
}

inline durable::DurableResult Agent::runDurableStream(const std::string &thread_id,
                                                      const std::string &message,
                                                      StreamCallback callback,
                                                      RunOptions run_options,
                                                      const std::string &user_id)
{
    AgentImpl::DurableDispatch spec;
    spec.mode = AgentImpl::DurableDispatch::Mode::Start;
    spec.thread_id = thread_id;
    spec.user_id = user_id;
    spec.message = message;
    spec.run_options = std::move(run_options);
    return pImpl->execute_durable(spec, &callback);
}

inline durable::DurableResult Agent::resumeRun(const std::string &thread_id,
                                               durable::ResumeOptions resume_options,
                                               StreamCallback callback)
{
    AgentImpl::DurableDispatch spec;
    spec.mode = AgentImpl::DurableDispatch::Mode::ResumeThread;
    spec.thread_id = thread_id;
    spec.resume_options = std::move(resume_options);
    const StreamCallback *cb_ptr = callback ? &callback : nullptr;
    return pImpl->execute_durable(spec, cb_ptr);
}

inline durable::DurableResult Agent::resumeFromCheckpoint(const std::string &checkpoint_id,
                                                          durable::ResumeOptions resume_options,
                                                          StreamCallback callback)
{
    AgentImpl::DurableDispatch spec;
    spec.mode = AgentImpl::DurableDispatch::Mode::ResumeCheckpoint;
    spec.checkpoint_id = checkpoint_id;
    spec.resume_options = std::move(resume_options);
    const StreamCallback *cb_ptr = callback ? &callback : nullptr;
    return pImpl->execute_durable(spec, cb_ptr);
}

inline durable::DurableResult Agent::forkFromCheckpoint(
    const std::string &checkpoint_id,
    const std::string &new_thread_id,
    const std::optional<std::string> &new_user_message,
    durable::ResumeOptions resume_options,
    StreamCallback callback)
{
    AgentImpl::DurableDispatch spec;
    spec.mode = AgentImpl::DurableDispatch::Mode::ForkCheckpoint;
    spec.checkpoint_id = checkpoint_id;
    spec.new_thread_id = new_thread_id;
    spec.fork_message = new_user_message;
    spec.resume_options = std::move(resume_options);
    const StreamCallback *cb_ptr = callback ? &callback : nullptr;
    return pImpl->execute_durable(spec, cb_ptr);
}

inline std::vector<durable::AgentCheckpoint> Agent::getCheckpoints(
    const std::string &thread_id) const
{
    return pImpl->get_checkpoints(thread_id);
}

inline std::vector<durable::AgentCheckpoint> Agent::getCheckpointLineage(
    const std::string &checkpoint_id) const
{
    return pImpl->get_checkpoint_lineage(checkpoint_id);
}
#endif

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
template <typename T, typename ParseFn>
inline structured::StructuredResult<T> Agent::execute_structured_loop(
    const std::string &user_id,
    const std::string &message,
    const std::string &schema_name,
    const nlohmann::json &schema,
    const structured::StructuredOptions &structured_options,
    const ParseFn &parse_fn)
{
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    detail::register_header_secrets(structured_options.run_options.extra_headers);

    structured::StructuredResult<T> out;
    const std::string effective_name =
        schema_name.empty() ? std::string("structured_output") : schema_name;

    structured::ResponseFormat rf;
    try
    {
        structured_options.validate();
        if (!structured::is_valid_schema_name(effective_name))
        {
            throw std::invalid_argument(
                "ResponseFormat json_schema name must match [A-Za-z0-9_-]{1,64}");
        }
        if (!schema.is_object() && !schema.is_boolean())
        {
            throw std::invalid_argument(
                "ResponseFormat schema must be a JSON object or boolean");
        }

        const bool is_unconstrained_schema = schema.is_object() && schema.empty();
        if (is_unconstrained_schema)
        {
            rf = structured::ResponseFormat::json_object();
            rf.name = effective_name;
            rf.schema = schema;
        }
        else
        {
            rf = structured::ResponseFormat::json_schema(
                effective_name, schema, structured_options.strict_schema);
            rf.validate();
        }
        if (structured_options.run_options.response_format)
            structured_options.run_options.response_format->validate();
    }
    catch (const std::exception &e)
    {
        Error error;
        error.code = ErrorCode::InvalidConfig;
        error.message = "Invalid structured output configuration";
        error.detail = detail::sanitize_error_text(e.what());
        out.agent_result.stop_reason = StopReason::Error;
        out.agent_result.error = std::move(error);
        return out;
    }

    RunOptions eff_run_opts = structured_options.run_options;
    if (!eff_run_opts.response_format.has_value())
    {
        if (structured_options.use_provider_response_format)
            eff_run_opts.response_format = rf;
        else
            eff_run_opts.response_format = structured::ResponseFormat::text();
    }

    Usage agg_usage;
    bool have_usage = false;
    int total_iterations = 0;
    std::vector<ToolInvocation> all_tool_calls;
    std::string all_thinking;
    std::string last_failure;

    for (int attempt = 0; attempt <= structured_options.max_validation_retries; ++attempt)
    {
        if (attempt > 0)
        {
            if (eff_run_opts.cancel_flag && eff_run_opts.cancel_flag->load())
            {
                out.agent_result.stop_reason = StopReason::Cancelled;
                out.agent_result.error = detail::cancelled_error();
                out.agent_result.iterations = total_iterations;
                out.agent_result.tool_calls = std::move(all_tool_calls);
                out.agent_result.thinking = std::move(all_thinking);
                if (have_usage)
                    out.agent_result.usage = agg_usage;
                return out;
            }
            if (options().usage_limits.max_total_tokens && have_usage &&
                agg_usage.total_tokens >= *options().usage_limits.max_total_tokens)
            {
                Error error;
                error.code = ErrorCode::UsageLimitReached;
                error.message = "Token usage limit reached";
                error.detail = "total_tokens=" + std::to_string(agg_usage.total_tokens);
                out.agent_result.stop_reason = StopReason::UsageLimitReached;
                out.agent_result.error = std::move(error);
                out.agent_result.iterations = total_iterations;
                out.agent_result.tool_calls = std::move(all_tool_calls);
                out.agent_result.thinking = std::move(all_thinking);
                out.agent_result.usage = agg_usage;
                return out;
            }
        }

        const std::string prompt =
            (attempt == 0)
                ? message
                : ("Your previous response did not conform to the required JSON schema '" +
                   rf.name + "'.\nValidation error: " +
                   detail::sanitize_error_text(last_failure, 1024) +
                   "\nReturn ONLY valid JSON matching schema '" + rf.name + "'.");

        AgentImpl::ExecuteBudgetState budget_state;
        budget_state.prior_usage = agg_usage;
        budget_state.has_prior_usage = have_usage;
        budget_state.prior_tool_calls = static_cast<int>(all_tool_calls.size());

        AgentResult turn_res =
            pImpl->execute(user_id, nlohmann::json(prompt), nullptr, eff_run_opts, &budget_state);
        out.attempts = attempt + 1;
        total_iterations += turn_res.iterations;
        all_thinking += turn_res.thinking;
        all_tool_calls.insert(all_tool_calls.end(),
                              std::make_move_iterator(turn_res.tool_calls.begin()),
                              std::make_move_iterator(turn_res.tool_calls.end()));
        if (turn_res.usage)
        {
            agg_usage.add(*turn_res.usage);
            have_usage = true;
        }

        out.agent_result.text = turn_res.text;
        out.agent_result.thinking = all_thinking;
        out.agent_result.tool_calls = all_tool_calls;
        out.agent_result.usage = have_usage ? std::optional<Usage>(agg_usage) : std::nullopt;
        out.agent_result.stop_reason = turn_res.stop_reason;
        out.agent_result.iterations = total_iterations;
        out.agent_result.finish_reason = turn_res.finish_reason;
        out.agent_result.error = turn_res.error;

        if (!turn_res.ok() || turn_res.stop_reason != StopReason::Completed)
            return out;

        if (options().usage_limits.max_total_tokens && have_usage &&
            agg_usage.total_tokens >= *options().usage_limits.max_total_tokens)
        {
            Error error;
            error.code = ErrorCode::UsageLimitReached;
            error.message = "Token usage limit reached";
            error.detail = "total_tokens=" + std::to_string(agg_usage.total_tokens);
            out.agent_result.stop_reason = StopReason::UsageLimitReached;
            out.agent_result.error = std::move(error);
            return out;
        }

        const std::string &final_text = budget_state.final_turn_text;
        const std::vector<nlohmann::json> candidates =
            structured::extract_json_candidates(final_text, structured_options.extract_fenced_json);
        if (candidates.empty())
        {
            const std::string raw_err = detail::trim_copy(final_text).empty()
                                            ? std::string("model response is empty")
                                            : std::string("response did not contain valid JSON");
            const std::string safe_err = detail::sanitize_error_text(raw_err);
            out.validation_errors = {{"$", safe_err}};
            last_failure = safe_err;
            continue;
        }

        std::vector<structured::ValidationError> best_errors;
        std::string best_failure;
        bool have_preferred_failure = false;

        for (std::size_t idx = 0; idx < candidates.size(); ++idx)
        {
            const nlohmann::json &cand = candidates[idx];
            structured::ValidationResult vr = structured::validate_structured_output(
                cand, rf.schema, structured_options.strict_schema);
            if (!vr.valid)
            {
                for (auto &ve : vr.errors)
                {
                    ve.path = detail::sanitize_error_text(ve.path);
                    ve.message = detail::sanitize_error_text(ve.message);
                }
                const bool skip_citation_penalty =
                    (candidates.size() > 1 && idx == 0 && cand.is_array() && cand.size() == 1 &&
                     cand[0].is_number_integer());
                if (!have_preferred_failure && !skip_citation_penalty)
                {
                    const std::string summary =
                        structured::ValidationResult{false, vr.errors}.summary();
                    best_failure = summary.empty() ? std::string("schema validation failed") : summary;
                    best_errors = std::move(vr.errors);
                    have_preferred_failure = true;
                }
                else if (best_errors.empty())
                {
                    const std::string summary =
                        structured::ValidationResult{false, vr.errors}.summary();
                    best_failure = summary.empty() ? std::string("schema validation failed") : summary;
                    best_errors = std::move(vr.errors);
                }
                continue;
            }

            T typed_val{};
            std::string type_err;
            if (!parse_fn(cand, typed_val, type_err))
            {
                const std::string safe_type_err = detail::sanitize_error_text(type_err);
                if (!have_preferred_failure)
                {
                    best_errors = {{"$", safe_type_err}};
                    best_failure = safe_type_err;
                    have_preferred_failure = true;
                }
                continue;
            }

            out.raw_json = cand;
            out.value = std::move(typed_val);
            out.validation_errors.clear();
            return out;
        }

        out.validation_errors = std::move(best_errors);
        last_failure = best_failure.empty() ? std::string("schema validation failed") : best_failure;
    }

    Error exhausted;
    exhausted.code = ErrorCode::InvalidResponse;
    exhausted.message = "Structured output failed validation after retries";
    exhausted.detail = detail::sanitize_error_text(last_failure);
    out.agent_result.stop_reason = StopReason::Error;
    out.agent_result.error = std::move(exhausted);
    return out;
}

inline structured::StructuredResult<nlohmann::json> Agent::runStructuredJson(
    const std::string &user_id,
    const std::string &message,
    const nlohmann::json &schema,
    std::string schema_name,
    structured::StructuredOptions options)
{
    return execute_structured_loop<nlohmann::json>(
        user_id,
        message,
        schema_name,
        schema,
        options,
        [](const nlohmann::json &j, nlohmann::json &out, std::string &)
        {
            out = j;
            return true;
        });
}

template <typename T>
inline structured::StructuredResult<T> Agent::runStructured(
    const std::string &user_id,
    const std::string &message,
    structured::StructuredOptions options,
    std::string schema_name)
{
    const std::string effective_name =
        schema_name.empty() ? structured::detail_structured::resolve_schema_name<T>()
                            : std::move(schema_name);
    const nlohmann::json schema = structured::SchemaTraits<T>::schema();
    return execute_structured_loop<T>(
        user_id,
        message,
        effective_name,
        schema,
        options,
        [](const nlohmann::json &j, T &out, std::string &err)
        {
            return structured::SchemaTraits<T>::from_json(j, out, err);
        });
}
#endif

inline void Agent::addHook(std::shared_ptr<AgentHook> hook)
{
    if (!hook)
        throw std::invalid_argument("hook must not be null");
    std::lock_guard<std::recursive_mutex> lock(pImpl->mutex_);
    pImpl->hooks_.push_back(std::move(hook));
}

inline LlmProvider Agent::provider() const
{
    return pImpl->provider();
}

inline const std::string &Agent::model() const
{
    return pImpl->model();
}

inline const AgentOptions &Agent::options() const
{
    return pImpl->options();
}

} // namespace agent_sdk
