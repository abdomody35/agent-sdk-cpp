/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_DURABLE

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/error.hpp"
#include "agent_sdk/options.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{
namespace durable
{

/// Lifecycle state recorded in an `AgentCheckpoint`.
enum class RunStatus
{
    Running = 0,
    Suspended = 1,
    Completed = 2,
    Failed = 3
};

inline const char *to_string(RunStatus status)
{
    switch (status)
    {
    case RunStatus::Running:
        return "running";
    case RunStatus::Suspended:
        return "suspended";
    case RunStatus::Completed:
        return "completed";
    case RunStatus::Failed:
        return "failed";
    }
    return "unknown";
}

inline RunStatus run_status_from_string(const std::string &raw)
{
    const std::string lower = detail::to_lower_ascii(detail::trim_copy(raw));
    if (lower == "running")
        return RunStatus::Running;
    if (lower == "suspended")
        return RunStatus::Suspended;
    if (lower == "completed")
        return RunStatus::Completed;
    if (lower == "failed")
        return RunStatus::Failed;
    throw std::invalid_argument("unknown durable RunStatus: " + raw);
}

/// Human-in-the-loop resolution applied to a suspended tool call.
enum class InterruptAction
{
    Approve = 0,
    Reject = 1,
    Edit = 2
};

inline const char *to_string(InterruptAction action)
{
    switch (action)
    {
    case InterruptAction::Approve:
        return "approve";
    case InterruptAction::Reject:
        return "reject";
    case InterruptAction::Edit:
        return "edit";
    }
    return "unknown";
}

inline InterruptAction interrupt_action_from_string(const std::string &raw)
{
    const std::string lower = detail::to_lower_ascii(detail::trim_copy(raw));
    if (lower == "approve")
        return InterruptAction::Approve;
    if (lower == "reject")
        return InterruptAction::Reject;
    if (lower == "edit")
        return InterruptAction::Edit;
    throw std::invalid_argument("unknown durable InterruptAction: " + raw);
}

namespace detail_durable
{

inline std::int64_t current_epoch_ms()
{
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count();
}

inline std::string generate_checkpoint_id(std::uint64_t seq)
{
    static std::mutex rng_mutex;
    static std::mt19937_64 gen([]()
    {
        std::random_device rd;
        std::seed_seq seed{rd(), rd(), rd(), rd(), rd(), rd(), rd(), rd()};
        return std::mt19937_64(seed);
    }());

    std::uint64_t r1 = 0;
    std::uint64_t r2 = 0;
    {
        std::lock_guard<std::mutex> lock(rng_mutex);
        r1 = gen();
        r2 = gen();
    }

    std::ostringstream oss;
    oss << "ckpt-" << seq << "-" << std::hex << std::setfill('0')
        << std::setw(16) << r1 << std::setw(16) << r2;
    return oss.str();
}

inline std::string sanitize_checkpoint_text(const std::string &text, std::size_t limit = 4096)
{
    const std::string clean = detail::sanitize_utf8(detail::redact_secrets(text));
    if (limit == 0 || clean.size() <= limit)
        return clean;
    return detail::utf8_truncate_prefix(clean, limit > 3 ? limit - 3 : limit) +
           (limit > 3 ? "..." : "");
}

inline nlohmann::json sanitize_json_secrets_preserve_shape(const nlohmann::json &value)
{
    if (value.is_string())
        return nlohmann::json(detail::sanitize_utf8(detail::redact_secrets(value.get<std::string>())));
    if (value.is_array())
    {
        nlohmann::json out = nlohmann::json::array();
        for (const auto &item : value)
            out.push_back(sanitize_json_secrets_preserve_shape(item));
        return out;
    }
    if (value.is_object())
    {
        nlohmann::json out = nlohmann::json::object();
        for (auto it = value.begin(); it != value.end(); ++it)
        {
            const std::string safe_key =
                detail::sanitize_utf8(detail::redact_secrets(it.key()));
            if (detail::is_sensitive_json_key(it.key()) && it.value().is_string() &&
                !it.value().get_ref<const std::string &>().empty())
            {
                out[safe_key] = "[REDACTED]";
            }
            else if (it.key() == "arguments" && it.value().is_string())
            {
                const nlohmann::json parsed = nlohmann::json::parse(
                    it.value().get_ref<const std::string &>(), nullptr, false);
                if (!parsed.is_discarded() && (parsed.is_object() || parsed.is_array()))
                {
                    out[safe_key] = detail::safe_json_dump(
                        sanitize_json_secrets_preserve_shape(parsed));
                }
                else
                {
                    out[safe_key] = sanitize_json_secrets_preserve_shape(it.value());
                }
            }
            else
            {
                out[safe_key] = sanitize_json_secrets_preserve_shape(it.value());
            }
        }
        return out;
    }
    return value;
}

inline std::string sanitize_raw_json_string(const std::string &raw)
{
    const nlohmann::json parsed = nlohmann::json::parse(raw, nullptr, false);
    if (!parsed.is_discarded() && (parsed.is_object() || parsed.is_array()))
        return detail::safe_json_dump(sanitize_json_secrets_preserve_shape(parsed));
    return sanitize_checkpoint_text(raw, 0);
}

inline std::string sanitize_signature_text(const std::string &sig)
{
    if (sig.empty())
        return {};

    // Canonical tool signatures look like `name:{...}|name2:{...}|` (or `name:raw|`).
    std::string out;
    out.reserve(sig.size());
    std::size_t pos = 0;
    while (pos < sig.size())
    {
        const std::size_t colon = sig.find(':', pos);
        if (colon == std::string::npos)
        {
            out += sanitize_checkpoint_text(sig.substr(pos), 0);
            break;
        }
        const std::string name = sig.substr(pos, colon - pos);
        const std::size_t val_start = colon + 1;
        std::size_t delim = std::string::npos;

        if (val_start < sig.size() && (sig[val_start] == '{' || sig[val_start] == '['))
        {
            int depth = 0;
            bool in_str = false;
            bool escaped = false;
            std::size_t i = val_start;
            for (; i < sig.size(); ++i)
            {
                const char ch = sig[i];
                if (in_str)
                {
                    if (escaped)
                        escaped = false;
                    else if (ch == '\\')
                        escaped = true;
                    else if (ch == '"')
                        in_str = false;
                    continue;
                }
                if (ch == '"')
                    in_str = true;
                else if (ch == '{' || ch == '[')
                    ++depth;
                else if (ch == '}' || ch == ']')
                {
                    --depth;
                    if (depth == 0)
                    {
                        if (i + 1 < sig.size() && sig[i + 1] == '|')
                            delim = i + 1;
                        else
                            delim = sig.find('|', i + 1);
                        break;
                    }
                }
            }
        }
        if (delim == std::string::npos)
            delim = sig.find('|', val_start);

        const std::string arg_part =
            delim == std::string::npos ? sig.substr(val_start)
                                       : sig.substr(val_start, delim - val_start);
        out += sanitize_checkpoint_text(name, 0);
        out.push_back(':');
        out += sanitize_raw_json_string(arg_part);
        if (delim == std::string::npos)
            break;
        out.push_back('|');
        pos = delim + 1;
    }
    return sanitize_checkpoint_text(out, 0);
}

inline StopReason stop_reason_from_string(const std::string &raw)
{
    const std::string lower = detail::to_lower_ascii(detail::trim_copy(raw));
    if (lower == "completed")
        return StopReason::Completed;
    if (lower == "terminal_tool")
        return StopReason::TerminalTool;
    if (lower == "stop_condition")
        return StopReason::StopCondition;
    if (lower == "max_iterations")
        return StopReason::MaxIterations;
    if (lower == "loop_detected")
        return StopReason::LoopDetected;
    if (lower == "usage_limit_reached")
        return StopReason::UsageLimitReached;
    if (lower == "cancelled")
        return StopReason::Cancelled;
    if (lower == "error")
        return StopReason::Error;
    if (lower == "suspended")
        return StopReason::Suspended;
    throw std::invalid_argument("unknown StopReason: " + raw);
}

inline ErrorCode error_code_from_string(const std::string &raw)
{
    const std::string lower = detail::to_lower_ascii(detail::trim_copy(raw));
    if (lower == "none")
        return ErrorCode::None;
    if (lower == "auth_error")
        return ErrorCode::AuthError;
    if (lower == "rate_limited")
        return ErrorCode::RateLimited;
    if (lower == "http_error")
        return ErrorCode::HttpError;
    if (lower == "server_error")
        return ErrorCode::ServerError;
    if (lower == "timeout")
        return ErrorCode::Timeout;
    if (lower == "network_error")
        return ErrorCode::NetworkError;
    if (lower == "invalid_response")
        return ErrorCode::InvalidResponse;
    if (lower == "invalid_tool_arguments")
        return ErrorCode::InvalidToolArguments;
    if (lower == "unknown_tool")
        return ErrorCode::UnknownTool;
    if (lower == "tool_execution_error")
        return ErrorCode::ToolExecutionError;
    if (lower == "max_iterations_reached")
        return ErrorCode::MaxIterationsReached;
    if (lower == "loop_detected")
        return ErrorCode::LoopDetected;
    if (lower == "usage_limit_reached")
        return ErrorCode::UsageLimitReached;
    if (lower == "cancelled")
        return ErrorCode::Cancelled;
    if (lower == "invalid_config")
        return ErrorCode::InvalidConfig;
    if (lower == "internal_error")
        return ErrorCode::InternalError;
    throw std::invalid_argument("unknown ErrorCode: " + raw);
}

inline nlohmann::json error_to_json(const Error &err)
{
    nlohmann::json obj = {
        {"code", to_string(err.code)},
        {"message", sanitize_checkpoint_text(err.message)}};
    if (!err.detail.empty())
        obj["detail"] = sanitize_checkpoint_text(err.detail);
    if (err.http_status != 0)
        obj["http_status"] = err.http_status;
    if (!err.tool_signature.empty())
        obj["tool_signature"] = sanitize_checkpoint_text(err.tool_signature);
    if (err.retryable)
        obj["retryable"] = true;
    return obj;
}

inline Error error_from_json(const nlohmann::json &j)
{
    if (!j.is_object())
        throw std::invalid_argument("checkpoint error must be a JSON object");
    if (!j.contains("code") || !j["code"].is_string())
        throw std::invalid_argument("checkpoint error missing string 'code'");
    if (!j.contains("message") || !j["message"].is_string())
        throw std::invalid_argument("checkpoint error missing string 'message'");

    Error err;
    err.code = error_code_from_string(j["code"].get<std::string>());
    err.message = j["message"].get<std::string>();
    if (j.contains("detail"))
    {
        if (!j["detail"].is_string())
            throw std::invalid_argument("checkpoint error 'detail' must be a string");
        err.detail = j["detail"].get<std::string>();
    }
    if (j.contains("http_status"))
        err.http_status = detail::require_json_int<int>(j, "http_status");
    if (j.contains("tool_signature"))
    {
        if (!j["tool_signature"].is_string())
            throw std::invalid_argument("checkpoint error 'tool_signature' must be a string");
        err.tool_signature = j["tool_signature"].get<std::string>();
    }
    if (j.contains("retryable"))
    {
        if (!j["retryable"].is_boolean())
            throw std::invalid_argument("checkpoint error 'retryable' must be a boolean");
        err.retryable = j["retryable"].get<bool>();
    }
    return err;
}

inline Usage usage_from_json(const nlohmann::json &j)
{
    if (!j.is_object())
        throw std::invalid_argument("checkpoint usage must be a JSON object");
    Usage u;
    if (j.contains("prompt_tokens"))
        u.prompt_tokens = detail::require_json_int<int>(j, "prompt_tokens");
    if (j.contains("completion_tokens"))
        u.completion_tokens = detail::require_json_int<int>(j, "completion_tokens");
    if (j.contains("total_tokens"))
        u.total_tokens = detail::require_json_int<int>(j, "total_tokens");
    return u;
}

inline nlohmann::json tool_invocation_to_json(const ToolInvocation &inv)
{
    return {
        {"id", detail::sanitize_utf8(inv.id)},
        {"name", detail::sanitize_utf8(inv.name)},
        {"arguments", sanitize_json_secrets_preserve_shape(inv.arguments)},
        {"result", sanitize_json_secrets_preserve_shape(inv.result)},
        {"success", inv.success},
        {"terminal", inv.terminal},
        {"duration_ms", inv.duration_ms}};
}

inline ToolInvocation tool_invocation_from_json(const nlohmann::json &j)
{
    if (!j.is_object())
        throw std::invalid_argument("checkpoint tool invocation must be a JSON object");
    if (!j.contains("name") || !j["name"].is_string())
        throw std::invalid_argument("checkpoint tool invocation missing string 'name'");

    ToolInvocation inv;
    inv.id = detail::json_string_or(j, "id");
    inv.name = j["name"].get<std::string>();
    if (j.contains("arguments"))
    {
        if (!j["arguments"].is_object())
            throw std::invalid_argument("checkpoint tool invocation 'arguments' must be an object");
        inv.arguments = j["arguments"];
    }
    if (j.contains("result"))
        inv.result = j["result"];
    if (j.contains("success"))
    {
        if (!j["success"].is_boolean())
            throw std::invalid_argument("checkpoint tool invocation 'success' must be a boolean");
        inv.success = j["success"].get<bool>();
    }
    if (j.contains("terminal"))
    {
        if (!j["terminal"].is_boolean())
            throw std::invalid_argument("checkpoint tool invocation 'terminal' must be a boolean");
        inv.terminal = j["terminal"].get<bool>();
    }
    if (j.contains("duration_ms"))
        inv.duration_ms = detail::require_json_int<long long>(j, "duration_ms");
    return inv;
}

} // namespace detail_durable

/// Decision supplied by a caller when resuming a suspended tool call.
struct ToolApproval
{
    std::string tool_call_id;
    InterruptAction action = InterruptAction::Approve;
    std::optional<nlohmann::json> edited_arguments;
    std::string rejection_reason;

    /// Approve the interrupted tool call using its original arguments.
    static ToolApproval approve(std::string call_id = {})
    {
        ToolApproval a;
        a.tool_call_id = std::move(call_id);
        a.action = InterruptAction::Approve;
        return a;
    }

    /// Reject the interrupted tool call so it never executes and feed `reason` to the model.
    static ToolApproval reject(std::string call_id, std::string reason = {})
    {
        ToolApproval a;
        a.tool_call_id = std::move(call_id);
        a.action = InterruptAction::Reject;
        a.rejection_reason = std::move(reason);
        return a;
    }

    /// Approve the interrupted tool call with modified JSON object arguments.
    static ToolApproval edit(std::string call_id, nlohmann::json args)
    {
        ToolApproval a;
        a.tool_call_id = std::move(call_id);
        a.action = InterruptAction::Edit;
        a.edited_arguments = std::move(args);
        return a;
    }
};

/// Tool call queued in a checkpoint awaiting execution or HITL approval.
struct PendingToolCall
{
    std::string id;
    std::string name;
    std::string raw_arguments;
    nlohmann::json arguments = nlohmann::json::object();
    bool parse_ok = true;
    std::string parse_error;

    nlohmann::json to_json() const
    {
        nlohmann::json obj = {
            {"id", detail::sanitize_utf8(id)},
            {"name", detail::sanitize_utf8(name)},
            {"raw_arguments", detail_durable::sanitize_raw_json_string(raw_arguments)},
            {"arguments", detail_durable::sanitize_json_secrets_preserve_shape(arguments)},
            {"parse_ok", parse_ok}};
        if (!parse_error.empty())
            obj["parse_error"] = detail_durable::sanitize_checkpoint_text(parse_error);
        return obj;
    }

    static PendingToolCall from_json(const nlohmann::json &j)
    {
        if (!j.is_object())
            throw std::invalid_argument("PendingToolCall must be a JSON object");
        if (!j.contains("id") || !j["id"].is_string() ||
            detail::trim_copy(j["id"].get_ref<const std::string &>()).empty())
        {
            throw std::invalid_argument("PendingToolCall missing non-empty 'id'");
        }
        if (!j.contains("name") || !j["name"].is_string() ||
            detail::trim_copy(j["name"].get_ref<const std::string &>()).empty())
        {
            throw std::invalid_argument("PendingToolCall missing non-empty 'name'");
        }

        PendingToolCall out;
        out.id = j["id"].get<std::string>();
        out.name = j["name"].get<std::string>();
        if (j.contains("raw_arguments"))
        {
            if (!j["raw_arguments"].is_string())
                throw std::invalid_argument("PendingToolCall 'raw_arguments' must be a string");
            out.raw_arguments = j["raw_arguments"].get<std::string>();
        }
        if (j.contains("arguments"))
        {
            if (!j["arguments"].is_object())
                throw std::invalid_argument("PendingToolCall 'arguments' must be an object");
            out.arguments = j["arguments"];
        }
        if (j.contains("parse_ok"))
        {
            if (!j["parse_ok"].is_boolean())
                throw std::invalid_argument("PendingToolCall 'parse_ok' must be a boolean");
            out.parse_ok = j["parse_ok"].get<bool>();
        }
        if (j.contains("parse_error"))
        {
            if (!j["parse_error"].is_string())
                throw std::invalid_argument("PendingToolCall 'parse_error' must be a string");
            out.parse_error = j["parse_error"].get<std::string>();
        }
        return out;
    }
};

/// Rule determining which tool invocations trigger a human-in-the-loop pause.
struct InterruptPolicy
{
    /// Tool names (`"*"` matches all tools) requiring approval before execution.
    std::vector<std::string> interrupt_before_tools;

    /// Optional custom predicate inspected when `interrupt_before_tools` does not match.
    std::function<bool(const ToolCall &, const nlohmann::json &)> should_interrupt;

    bool matches(const ToolCall &call, const nlohmann::json &parsed_args) const
    {
        for (const auto &pattern : interrupt_before_tools)
        {
            if (pattern == "*" || pattern == call.name)
                return true;
        }
        if (should_interrupt)
            return should_interrupt(call, parsed_args);
        return false;
    }
};

/// Serializable snapshot of an agent execution step supporting crash recovery and time-travel.
struct AgentCheckpoint
{
    static constexpr int kSchemaVersion = 1;

    int schema_version = kSchemaVersion;
    std::string checkpoint_id;
    std::string parent_checkpoint_id;
    std::string thread_id;
    std::string user_id;
    std::string step_label;
    std::int64_t created_at_ms = 0;

    RunStatus status = RunStatus::Running;
    int iteration = 0;
    int executed_tool_calls = 0;
    std::string last_signature;
    int repeated_signature_count = 0;
    bool pending_terminal_stop = false;

    std::vector<nlohmann::json> messages;
    std::vector<PendingToolCall> pending_tools;
    std::vector<ToolInvocation> completed_tool_calls;

    std::string accumulated_text;
    std::string accumulated_thinking;
    std::string finish_reason;
    std::optional<Usage> usage;
    StopReason stop_reason = StopReason::Completed;
    std::optional<Error> error;
    nlohmann::json metadata = nlohmann::json::object();

    nlohmann::json to_json() const
    {
        nlohmann::json msgs = nlohmann::json::array();
        for (const auto &m : messages)
            msgs.push_back(detail_durable::sanitize_json_secrets_preserve_shape(m));

        nlohmann::json pending = nlohmann::json::array();
        for (const auto &p : pending_tools)
            pending.push_back(p.to_json());

        nlohmann::json completed = nlohmann::json::array();
        for (const auto &c : completed_tool_calls)
            completed.push_back(detail_durable::tool_invocation_to_json(c));

        nlohmann::json obj = {
            {"schema_version", schema_version},
            {"checkpoint_id", detail::sanitize_utf8(checkpoint_id)},
            {"parent_checkpoint_id", detail::sanitize_utf8(parent_checkpoint_id)},
            {"thread_id", detail::sanitize_utf8(thread_id)},
            {"user_id", detail_durable::sanitize_checkpoint_text(user_id, 0)},
            {"step_label", detail_durable::sanitize_checkpoint_text(step_label, 0)},
            {"created_at_ms", created_at_ms},
            {"status", to_string(status)},
            {"iteration", iteration},
            {"executed_tool_calls", executed_tool_calls},
            {"last_signature", detail_durable::sanitize_signature_text(last_signature)},
            {"repeated_signature_count", repeated_signature_count},
            {"pending_terminal_stop", pending_terminal_stop},
            {"messages", std::move(msgs)},
            {"pending_tools", std::move(pending)},
            {"completed_tool_calls", std::move(completed)},
            {"accumulated_text", detail_durable::sanitize_checkpoint_text(accumulated_text, 0)},
            {"accumulated_thinking",
             detail_durable::sanitize_checkpoint_text(accumulated_thinking, 0)},
            {"finish_reason", detail_durable::sanitize_checkpoint_text(finish_reason, 0)},
            {"stop_reason", agent_sdk::to_string(stop_reason)},
            {"metadata", detail_durable::sanitize_json_secrets_preserve_shape(metadata)}};

        if (usage)
            obj["usage"] = usage->to_json();
        if (error)
            obj["error"] = detail_durable::error_to_json(*error);
        return obj;
    }

    static AgentCheckpoint from_json(const nlohmann::json &j)
    {
        if (!j.is_object())
            throw std::invalid_argument("AgentCheckpoint must be a JSON object");

        const int ver = detail::require_json_int<int>(j, "schema_version");
        if (ver != kSchemaVersion)
        {
            throw std::invalid_argument(
                "unsupported AgentCheckpoint schema_version: " + std::to_string(ver));
        }

        auto req_non_empty_str = [&](const char *key) -> std::string
        {
            if (!j.contains(key) || !j[key].is_string() ||
                detail::trim_copy(j[key].get_ref<const std::string &>()).empty())
            {
                throw std::invalid_argument(
                    std::string("AgentCheckpoint missing non-empty string '") + key + "'");
            }
            return j[key].get<std::string>();
        };

        auto opt_str = [&](const char *key) -> std::string
        {
            if (!j.contains(key))
                return {};
            if (!j[key].is_string())
            {
                throw std::invalid_argument(
                    std::string("AgentCheckpoint field '") + key + "' must be a string");
            }
            return j[key].get<std::string>();
        };

        AgentCheckpoint out;
        out.schema_version = ver;
        out.checkpoint_id = req_non_empty_str("checkpoint_id");
        out.parent_checkpoint_id = opt_str("parent_checkpoint_id");
        out.thread_id = req_non_empty_str("thread_id");
        out.user_id = opt_str("user_id");
        out.step_label = opt_str("step_label");

        if (j.contains("created_at_ms"))
            out.created_at_ms = detail::require_json_int<std::int64_t>(j, "created_at_ms");

        if (!j.contains("status") || !j["status"].is_string())
            throw std::invalid_argument("AgentCheckpoint missing string 'status'");
        out.status = run_status_from_string(j["status"].get<std::string>());

        if (j.contains("iteration"))
        {
            out.iteration = detail::require_json_int<int>(j, "iteration");
            if (out.iteration < 0)
                throw std::invalid_argument("AgentCheckpoint 'iteration' must be non-negative");
        }
        if (j.contains("executed_tool_calls"))
        {
            out.executed_tool_calls = detail::require_json_int<int>(j, "executed_tool_calls");
            if (out.executed_tool_calls < 0)
            {
                throw std::invalid_argument(
                    "AgentCheckpoint 'executed_tool_calls' must be non-negative");
            }
        }
        out.last_signature = opt_str("last_signature");
        if (j.contains("repeated_signature_count"))
        {
            out.repeated_signature_count =
                detail::require_json_int<int>(j, "repeated_signature_count");
            if (out.repeated_signature_count < 0)
            {
                throw std::invalid_argument(
                    "AgentCheckpoint 'repeated_signature_count' must be non-negative");
            }
        }
        if (j.contains("pending_terminal_stop"))
        {
            if (!j["pending_terminal_stop"].is_boolean())
                throw std::invalid_argument("AgentCheckpoint 'pending_terminal_stop' must be bool");
            out.pending_terminal_stop = j["pending_terminal_stop"].get<bool>();
        }

        if (!j.contains("messages") || !j["messages"].is_array())
            throw std::invalid_argument("AgentCheckpoint missing array 'messages'");
        for (const auto &m : j["messages"])
        {
            if (!m.is_object())
                throw std::invalid_argument("AgentCheckpoint messages entries must be objects");
            out.messages.push_back(m);
        }

        if (j.contains("pending_tools"))
        {
            if (!j["pending_tools"].is_array())
                throw std::invalid_argument("AgentCheckpoint 'pending_tools' must be an array");
            for (const auto &p : j["pending_tools"])
                out.pending_tools.push_back(PendingToolCall::from_json(p));
        }

        if (j.contains("completed_tool_calls"))
        {
            if (!j["completed_tool_calls"].is_array())
            {
                throw std::invalid_argument(
                    "AgentCheckpoint 'completed_tool_calls' must be an array");
            }
            for (const auto &c : j["completed_tool_calls"])
                out.completed_tool_calls.push_back(detail_durable::tool_invocation_from_json(c));
        }

        out.accumulated_text = opt_str("accumulated_text");
        out.accumulated_thinking = opt_str("accumulated_thinking");
        out.finish_reason = opt_str("finish_reason");

        if (j.contains("usage"))
            out.usage = detail_durable::usage_from_json(j["usage"]);

        if (j.contains("stop_reason"))
        {
            if (!j["stop_reason"].is_string())
                throw std::invalid_argument("AgentCheckpoint 'stop_reason' must be a string");
            out.stop_reason = detail_durable::stop_reason_from_string(
                j["stop_reason"].get<std::string>());
        }

        if (j.contains("error"))
            out.error = detail_durable::error_from_json(j["error"]);

        if (j.contains("metadata"))
        {
            if (!j["metadata"].is_object())
                throw std::invalid_argument("AgentCheckpoint 'metadata' must be a JSON object");
            out.metadata = j["metadata"];
        }

        return out;
    }

    AgentResult to_agent_result() const
    {
        AgentResult r;
        r.text = accumulated_text;
        r.thinking = accumulated_thinking;
        r.tool_calls = completed_tool_calls;
        r.usage = usage;
        r.stop_reason = stop_reason;
        r.iterations = iteration;
        r.finish_reason = finish_reason;
        r.error = error;
        return r;
    }
};

/// Result returned by `Agent::runDurable`, `resumeRun`, `resumeFromCheckpoint`, and `forkFromCheckpoint`.
struct DurableResult
{
    AgentResult result;
    std::string thread_id;
    std::string checkpoint_id;
    std::string parent_checkpoint_id;
    RunStatus status = RunStatus::Completed;
    std::vector<PendingToolCall> pending_tools;

    bool suspended() const { return status == RunStatus::Suspended; }
    bool ok() const { return status != RunStatus::Failed && result.ok(); }
};

/// Parameters controlling resume or branch replay from a saved checkpoint.
struct ResumeOptions
{
    std::vector<ToolApproval> approvals;
    std::optional<std::string> inject_user_message;
    std::optional<nlohmann::json> override_history;
    RunOptions run_options;
};

/// Abstract persistence backend for `AgentCheckpoint` instances.
class CheckpointStore
{
public:
    virtual ~CheckpointStore() = default;

    /// Save a checkpoint (assigning a unique `checkpoint_id` if empty) and return its ID.
    virtual std::string save(AgentCheckpoint checkpoint) = 0;

    /// Load a specific checkpoint by ID.
    virtual std::optional<AgentCheckpoint> load(const std::string &checkpoint_id) const = 0;

    /// Load the most recently saved checkpoint for `thread_id`.
    virtual std::optional<AgentCheckpoint> load_latest(const std::string &thread_id) const = 0;

    /// List all checkpoints saved under `thread_id` in chronological order.
    virtual std::vector<AgentCheckpoint> list_checkpoints(const std::string &thread_id) const = 0;

    /// Return the ancestor lineage chain ending at `checkpoint_id` (root-to-target order).
    virtual std::vector<AgentCheckpoint> get_lineage(const std::string &checkpoint_id) const = 0;

    /// Delete every checkpoint associated with `thread_id`.
    virtual bool erase_thread(const std::string &thread_id) = 0;

    /// Delete a single checkpoint by ID.
    virtual bool erase_checkpoint(const std::string &checkpoint_id) = 0;
};

/// Durability configuration pairing a `CheckpointStore` with an `InterruptPolicy`.
struct DurableOptions
{
    std::shared_ptr<CheckpointStore> store;
    InterruptPolicy interrupt_policy;
    bool checkpoint_after_every_tool = true;
    bool auto_restore_history = true;

    void validate() const
    {
        if (!store)
            throw std::invalid_argument("DurableOptions requires a non-null CheckpointStore");
    }
};

/// Thread-safe in-memory `CheckpointStore` supporting branching and time-travel lineage.
class InMemoryCheckpointStore : public CheckpointStore
{
public:
    struct SnapshotState
    {
        std::map<std::string, AgentCheckpoint> checkpoints;
        std::map<std::string, std::vector<std::string>> thread_order;
        std::uint64_t seq = 1;
    };

    std::string save(AgentCheckpoint checkpoint) override
    {
        if (detail::trim_copy(checkpoint.thread_id).empty())
            throw std::invalid_argument("checkpoint thread_id must not be empty");
        if (!checkpoint.checkpoint_id.empty() &&
            detail::trim_copy(checkpoint.checkpoint_id).empty())
        {
            throw std::invalid_argument("checkpoint_id must not be whitespace-only");
        }
        for (const auto &pt : checkpoint.pending_tools)
        {
            if (detail::trim_copy(pt.id).empty())
                throw std::invalid_argument("PendingToolCall id must not be empty");
            if (detail::trim_copy(pt.name).empty())
                throw std::invalid_argument("PendingToolCall name must not be empty");
        }

        std::lock_guard<std::mutex> lock(mutex_);
        if (checkpoint.checkpoint_id.empty())
            checkpoint.checkpoint_id = detail_durable::generate_checkpoint_id(seq_.fetch_add(1));
        if (checkpoint.created_at_ms <= 0)
            checkpoint.created_at_ms = detail_durable::current_epoch_ms();
        checkpoint.schema_version = AgentCheckpoint::kSchemaVersion;

        const std::string id = checkpoint.checkpoint_id;
        const std::string tid = checkpoint.thread_id;
        const auto existing = checkpoints_.find(id);
        if (existing != checkpoints_.end())
        {
            const std::string old_tid = existing->second.thread_id;
            if (old_tid != tid)
                remove_from_thread_order_locked(old_tid, id);
            checkpoints_[id] = std::move(checkpoint);
            if (old_tid != tid)
                thread_order_[tid].push_back(id);
        }
        else
        {
            checkpoints_[id] = std::move(checkpoint);
            thread_order_[tid].push_back(id);
        }
        return id;
    }

    std::optional<AgentCheckpoint> load(const std::string &checkpoint_id) const override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = checkpoints_.find(checkpoint_id);
        if (it == checkpoints_.end())
            return std::nullopt;
        return it->second;
    }

    std::optional<AgentCheckpoint> load_latest(const std::string &thread_id) const override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = thread_order_.find(thread_id);
        if (it == thread_order_.end() || it->second.empty())
            return std::nullopt;
        for (auto rit = it->second.rbegin(); rit != it->second.rend(); ++rit)
        {
            const auto ck = checkpoints_.find(*rit);
            if (ck != checkpoints_.end())
                return ck->second;
        }
        return std::nullopt;
    }

    std::vector<AgentCheckpoint> list_checkpoints(const std::string &thread_id) const override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<AgentCheckpoint> out;
        const auto it = thread_order_.find(thread_id);
        if (it == thread_order_.end())
            return out;
        out.reserve(it->second.size());
        for (const auto &id : it->second)
        {
            const auto ck = checkpoints_.find(id);
            if (ck != checkpoints_.end())
                out.push_back(ck->second);
        }
        return out;
    }

    std::vector<AgentCheckpoint> get_lineage(const std::string &checkpoint_id) const override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<AgentCheckpoint> chain;
        std::set<std::string> visited;
        std::string cur = checkpoint_id;
        const std::size_t max_steps = checkpoints_.size() + 1;

        while (!cur.empty() && visited.size() < max_steps)
        {
            if (!visited.insert(cur).second)
                break;
            const auto it = checkpoints_.find(cur);
            if (it == checkpoints_.end())
                break;
            chain.push_back(it->second);
            cur = it->second.parent_checkpoint_id;
        }

        std::reverse(chain.begin(), chain.end());
        return chain;
    }

    bool erase_thread(const std::string &thread_id) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = thread_order_.find(thread_id);
        if (it == thread_order_.end())
            return false;
        for (const auto &id : it->second)
            checkpoints_.erase(id);
        thread_order_.erase(it);
        return true;
    }

    bool erase_checkpoint(const std::string &checkpoint_id) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = checkpoints_.find(checkpoint_id);
        if (it == checkpoints_.end())
            return false;
        const std::string tid = it->second.thread_id;
        checkpoints_.erase(it);
        remove_from_thread_order_locked(tid, checkpoint_id);
        return true;
    }

    /// Export the in-memory store state as a JSON snapshot.
    nlohmann::json snapshot_json() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return snapshot_json_locked();
    }

    /// Replace the in-memory store state from a validated JSON snapshot.
    void load_snapshot_json(const nlohmann::json &snapshot)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        load_snapshot_json_locked(snapshot);
    }

    SnapshotState capture_state() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return SnapshotState{checkpoints_, thread_order_, seq_.load()};
    }

    void restore_state(SnapshotState state)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        checkpoints_ = std::move(state.checkpoints);
        thread_order_ = std::move(state.thread_order);
        seq_.store(state.seq);
    }

protected:
    nlohmann::json snapshot_json_locked() const
    {
        nlohmann::json threads_obj = nlohmann::json::object();
        for (const auto &kv : thread_order_)
        {
            nlohmann::json arr = nlohmann::json::array();
            for (const auto &id : kv.second)
            {
                const auto ck = checkpoints_.find(id);
                if (ck != checkpoints_.end())
                    arr.push_back(ck->second.to_json());
            }
            threads_obj[kv.first] = std::move(arr);
        }
        return {{"schema_version", AgentCheckpoint::kSchemaVersion},
                {"seq", seq_.load()},
                {"threads", std::move(threads_obj)}};
    }

    void load_snapshot_json_locked(const nlohmann::json &snapshot)
    {
        if (!snapshot.is_object())
            throw std::invalid_argument("checkpoint store snapshot must be a JSON object");
        const int ver = detail::require_json_int<int>(snapshot, "schema_version");
        if (ver != AgentCheckpoint::kSchemaVersion)
        {
            throw std::invalid_argument(
                "unsupported checkpoint store schema_version: " + std::to_string(ver));
        }
        if (!snapshot.contains("threads") || !snapshot["threads"].is_object())
            throw std::invalid_argument("checkpoint store snapshot missing object 'threads'");

        std::map<std::string, AgentCheckpoint> loaded_ckpts;
        std::map<std::string, std::vector<std::string>> loaded_order;

        for (auto it = snapshot["threads"].begin(); it != snapshot["threads"].end(); ++it)
        {
            if (detail::trim_copy(it.key()).empty())
                throw std::invalid_argument("checkpoint store thread key must not be empty");
            if (!it.value().is_array())
                throw std::invalid_argument("checkpoint store thread entry must be a JSON array");
            std::vector<std::string> ids;
            ids.reserve(it.value().size());
            for (const auto &entry : it.value())
            {
                AgentCheckpoint ck = AgentCheckpoint::from_json(entry);
                if (ck.thread_id != it.key())
                {
                    throw std::invalid_argument(
                        "checkpoint thread_id '" + ck.thread_id +
                        "' does not match store thread key '" + it.key() + "'");
                }
                const std::string id = ck.checkpoint_id;
                if (loaded_ckpts.find(id) != loaded_ckpts.end())
                {
                    throw std::invalid_argument(
                        "duplicate checkpoint_id in snapshot: '" + id + "'");
                }
                loaded_ckpts.emplace(id, std::move(ck));
                ids.push_back(id);
            }
            loaded_order[it.key()] = std::move(ids);
        }

        std::uint64_t next_seq = static_cast<std::uint64_t>(loaded_ckpts.size() + 1);
        if (snapshot.contains("seq"))
            next_seq = std::max(next_seq, detail::require_json_int<std::uint64_t>(snapshot, "seq"));

        checkpoints_ = std::move(loaded_ckpts);
        thread_order_ = std::move(loaded_order);
        seq_.store(next_seq);
    }

    mutable std::mutex mutex_;

private:
    void remove_from_thread_order_locked(const std::string &tid, const std::string &id)
    {
        auto ot = thread_order_.find(tid);
        if (ot == thread_order_.end())
            return;
        auto &vec = ot->second;
        vec.erase(std::remove(vec.begin(), vec.end(), id), vec.end());
        if (vec.empty())
            thread_order_.erase(ot);
    }

    std::map<std::string, AgentCheckpoint> checkpoints_;
    std::map<std::string, std::vector<std::string>> thread_order_;
    std::atomic<std::uint64_t> seq_{1};
};

/// Options for atomic disk-backed checkpoint persistence (`JsonFileCheckpointStore`).
struct JsonFileCheckpointStoreOptions
{
    std::filesystem::path path;
    std::size_t max_file_bytes = 64ULL * 1024ULL * 1024ULL;
    bool auto_flush = true;
};

/// Crash-safe JSON file `CheckpointStore` using `0600` POSIX `O_EXCL` temp write + `fsync` + atomic rename.
class JsonFileCheckpointStore : public CheckpointStore
{
public:
    explicit JsonFileCheckpointStore(JsonFileCheckpointStoreOptions options)
        : options_(std::move(options))
    {
        if (options_.path.empty())
            throw std::invalid_argument("JsonFileCheckpointStore path must not be empty");

        std::error_code ec;
        const std::filesystem::file_status sym_st = std::filesystem::symlink_status(options_.path, ec);
        if (ec && ec != std::make_error_code(std::errc::no_such_file_or_directory))
        {
            throw std::runtime_error(
                "failed to inspect checkpoint store path: " + ec.message());
        }
        if (!ec && std::filesystem::is_symlink(sym_st))
            throw std::invalid_argument("JsonFileCheckpointStore path must not be a symlink");

        if (!ec && std::filesystem::exists(sym_st))
        {
            if (!std::filesystem::is_regular_file(sym_st))
                throw std::invalid_argument("JsonFileCheckpointStore path must be a regular file");
            load_from_disk();
        }
    }

    explicit JsonFileCheckpointStore(std::filesystem::path file_path, bool auto_flush = true)
        : JsonFileCheckpointStore(
              JsonFileCheckpointStoreOptions{std::move(file_path), 64ULL * 1024ULL * 1024ULL, auto_flush})
    {
    }

    std::string save(AgentCheckpoint checkpoint) override
    {
        if (!options_.auto_flush)
            return mem_.save(std::move(checkpoint));

        std::lock_guard<std::mutex> flush_lock(flush_mutex_);
        auto prev = mem_.capture_state();
        std::string id = mem_.save(std::move(checkpoint));
        try
        {
            flush_locked();
        }
        catch (...)
        {
            mem_.restore_state(std::move(prev));
            throw;
        }
        return id;
    }

    std::optional<AgentCheckpoint> load(const std::string &checkpoint_id) const override
    {
        return mem_.load(checkpoint_id);
    }

    std::optional<AgentCheckpoint> load_latest(const std::string &thread_id) const override
    {
        return mem_.load_latest(thread_id);
    }

    std::vector<AgentCheckpoint> list_checkpoints(const std::string &thread_id) const override
    {
        return mem_.list_checkpoints(thread_id);
    }

    std::vector<AgentCheckpoint> get_lineage(const std::string &checkpoint_id) const override
    {
        return mem_.get_lineage(checkpoint_id);
    }

    bool erase_thread(const std::string &thread_id) override
    {
        if (!options_.auto_flush)
            return mem_.erase_thread(thread_id);

        std::lock_guard<std::mutex> flush_lock(flush_mutex_);
        auto prev = mem_.capture_state();
        const bool removed = mem_.erase_thread(thread_id);
        if (removed)
        {
            try
            {
                flush_locked();
            }
            catch (...)
            {
                mem_.restore_state(std::move(prev));
                throw;
            }
        }
        return removed;
    }

    bool erase_checkpoint(const std::string &checkpoint_id) override
    {
        if (!options_.auto_flush)
            return mem_.erase_checkpoint(checkpoint_id);

        std::lock_guard<std::mutex> flush_lock(flush_mutex_);
        auto prev = mem_.capture_state();
        const bool removed = mem_.erase_checkpoint(checkpoint_id);
        if (removed)
        {
            try
            {
                flush_locked();
            }
            catch (...)
            {
                mem_.restore_state(std::move(prev));
                throw;
            }
        }
        return removed;
    }

    /// Persist the entire store atomically to disk.
    void flush() const
    {
        // Serialize disk swaps via flush_mutex_ BEFORE mem_.snapshot_json() locks mem_.
        std::lock_guard<std::mutex> flush_lock(flush_mutex_);
        flush_locked();
    }

    const std::filesystem::path &path() const { return options_.path; }

private:
    void flush_locked() const
    {
        const std::string payload = detail::safe_json_dump(mem_.snapshot_json());

        const std::filesystem::path parent = options_.path.parent_path();
        if (!parent.empty())
        {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
            if (ec)
            {
                throw std::runtime_error(
                    "failed to create directory for checkpoint store: " + ec.message());
            }
        }

        auto make_tmp_path = [&]() -> std::filesystem::path
        {
            const std::uint64_t seq = tmp_seq_.fetch_add(1);
            std::random_device rd;
            const std::uint64_t rnd =
                (static_cast<std::uint64_t>(rd()) << 32) ^ static_cast<std::uint64_t>(rd());
            std::ostringstream oss;
            oss << options_.path.filename().string() << ".tmp." << seq << "." << std::hex << rnd;
            return parent / oss.str();
        };

#ifndef _WIN32
        std::filesystem::path tmp_path;
        int fd = -1;
        for (int attempt = 0; attempt < 8; ++attempt)
        {
            tmp_path = make_tmp_path();
            fd = ::open(tmp_path.c_str(),
                        O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC,
                        S_IRUSR | S_IWUSR);
            if (fd >= 0)
                break;
            if (errno != EEXIST)
            {
                throw std::runtime_error(
                    "failed to create temp checkpoint file: " + std::string(std::strerror(errno)));
            }
        }
        if (fd < 0)
            throw std::runtime_error("failed to create unique temp checkpoint file");

        std::size_t written = 0;
        while (written < payload.size())
        {
            const ssize_t n = ::write(fd, payload.data() + written, payload.size() - written);
            if (n < 0)
            {
                if (errno == EINTR)
                    continue;
                const int err = errno;
                ::close(fd);
                std::error_code rm_ec;
                std::filesystem::remove(tmp_path, rm_ec);
                throw std::runtime_error(
                    "failed writing checkpoint file: " + std::string(std::strerror(err)));
            }
            written += static_cast<std::size_t>(n);
        }
        if (::fsync(fd) != 0 && errno != EINVAL && errno != ENOTSUP)
        {
            const int err = errno;
            ::close(fd);
            std::error_code rm_ec;
            std::filesystem::remove(tmp_path, rm_ec);
            throw std::runtime_error(
                "failed fsync on temp checkpoint file: " + std::string(std::strerror(err)));
        }
        if (::close(fd) != 0)
        {
            const int err = errno;
            std::error_code rm_ec;
            std::filesystem::remove(tmp_path, rm_ec);
            throw std::runtime_error(
                "failed closing temp checkpoint file: " + std::string(std::strerror(err)));
        }
#else
        const std::filesystem::path tmp_path = make_tmp_path();
        {
            std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
            if (!out)
                throw std::runtime_error("failed to open temp checkpoint file: " + tmp_path.string());
            out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            out.flush();
            if (!out.good())
            {
                out.close();
                std::error_code rm_ec;
                std::filesystem::remove(tmp_path, rm_ec);
                throw std::runtime_error("failed writing checkpoint file: " + tmp_path.string());
            }
        }
#endif

        std::error_code rename_ec;
        std::filesystem::rename(tmp_path, options_.path, rename_ec);
        if (rename_ec)
        {
            std::error_code rm_ec;
            std::filesystem::remove(tmp_path, rm_ec);
            throw std::runtime_error(
                "failed to replace checkpoint file: " + rename_ec.message());
        }
    }

    void load_from_disk()
    {
        std::error_code size_ec;
        const std::uintmax_t file_bytes = std::filesystem::file_size(options_.path, size_ec);
        if (size_ec)
        {
            throw std::runtime_error(
                "failed to stat checkpoint file: " + size_ec.message());
        }
        if (options_.max_file_bytes > 0 &&
            file_bytes > static_cast<std::uintmax_t>(options_.max_file_bytes))
        {
            throw std::runtime_error("checkpoint file exceeds max_file_bytes limit");
        }

        std::ifstream in(options_.path, std::ios::binary);
        if (!in)
            throw std::runtime_error("failed to open checkpoint file: " + options_.path.string());

        std::string contents(static_cast<std::size_t>(file_bytes), '\0');
        if (file_bytes > 0 &&
            !in.read(&contents[0], static_cast<std::streamsize>(file_bytes)))
        {
            throw std::runtime_error("failed to read checkpoint file: " + options_.path.string());
        }

        if (detail::trim_copy(contents).empty())
            return;

        nlohmann::json parsed;
        try
        {
            parsed = nlohmann::json::parse(contents);
        }
        catch (const std::exception &e)
        {
            throw std::runtime_error(
                std::string("corrupted JSON checkpoint store: ") + e.what());
        }
        mem_.load_snapshot_json(parsed);
    }

    JsonFileCheckpointStoreOptions options_;
    InMemoryCheckpointStore mem_;
    mutable std::mutex flush_mutex_;
    mutable std::atomic<std::uint64_t> tmp_seq_{1};
};

} // namespace durable
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_DURABLE
