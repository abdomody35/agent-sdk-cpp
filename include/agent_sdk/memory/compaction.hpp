/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MEMORY

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/history.hpp"
#include "agent_sdk/logging.hpp"

namespace agent_sdk
{
namespace memory
{

using TokenEstimator = std::function<std::size_t(const nlohmann::json &message)>;

inline std::size_t default_estimate_message_tokens(const nlohmann::json &message)
{
    if (!message.is_object())
        return 4;

    std::size_t tokens = 4;
    if (message.contains("content"))
    {
        const auto &content = message["content"];
        if (content.is_string())
        {
            const std::string &s = content.get_ref<const std::string &>();
            tokens += (s.size() + 3U) / 4U;
        }
        else if (content.is_array())
        {
            for (const auto &part : content)
            {
                if (!part.is_object())
                    continue;
                const std::string kind = detail::json_string_or(part, "type");
                if (kind == "text" || kind == "input_text")
                {
                    const std::string text = detail::json_string_or(part, "text");
                    tokens += (text.size() + 3U) / 4U;
                }
                else if (kind == "image" || kind == "image_url" || kind == "input_image")
                {
                    tokens += 256;
                }
                else
                {
                    tokens += 128;
                }
            }
        }
    }

    if (message.contains("content_parts") && message["content_parts"].is_array())
    {
        for (const auto &part : message["content_parts"])
        {
            if (!part.is_object())
                continue;
            const std::string kind = detail::json_string_or(part, "type");
            if (kind == "image" || kind == "image_url")
                tokens += 256;
            else if (kind != "text" && kind != "input_text")
                tokens += 128;
        }
    }

    if (message.contains("thinking_blocks") && message["thinking_blocks"].is_array())
    {
        for (const auto &tb : message["thinking_blocks"])
        {
            if (!tb.is_object())
                continue;
            const std::string txt = detail::json_string_or(
                tb, "thinking", detail::json_string_or(tb, "text"));
            tokens += (txt.size() + 3U) / 4U;
        }
    }

    if (message.contains("tool_calls") && message["tool_calls"].is_array())
    {
        const std::string dumped = detail::safe_json_dump(message["tool_calls"]);
        tokens += (dumped.size() + 3U) / 4U;
    }

    return tokens;
}

inline std::size_t estimate_history_tokens(const std::vector<nlohmann::json> &messages,
                                           const TokenEstimator &estimator = {})
{
    std::size_t total = 0;
    for (const auto &message : messages)
    {
        total += estimator ? estimator(message) : default_estimate_message_tokens(message);
    }
    return total;
}

enum class CompactionStrategy
{
    SlidingWindow = 0,
    ToolOutputTruncation,
    Summarize,
    Hybrid
};

inline const char *to_string(CompactionStrategy strategy)
{
    switch (strategy)
    {
    case CompactionStrategy::SlidingWindow:
        return "sliding_window";
    case CompactionStrategy::ToolOutputTruncation:
        return "tool_output_truncation";
    case CompactionStrategy::Summarize:
        return "summarize";
    case CompactionStrategy::Hybrid:
        return "hybrid";
    }
    return "hybrid";
}

inline CompactionStrategy compaction_strategy_from_string(const std::string &name)
{
    const std::string lower = detail::to_lower_ascii(name);
    if (lower == "sliding_window" || lower == "slidingwindow")
        return CompactionStrategy::SlidingWindow;
    if (lower == "tool_output_truncation" || lower == "tooloutputtruncation")
        return CompactionStrategy::ToolOutputTruncation;
    if (lower == "summarize")
        return CompactionStrategy::Summarize;
    if (lower == "hybrid")
        return CompactionStrategy::Hybrid;
    throw std::invalid_argument("unknown compaction strategy: " + name);
}

using SummaryCallback = std::function<std::string(
    const std::string &existing_summary,
    const std::vector<nlohmann::json> &evicted_messages)>;

struct CompactionOptions
{
    bool enabled = false;
    CompactionStrategy strategy = CompactionStrategy::Hybrid;
    std::size_t max_context_tokens = 16000;
    double trigger_ratio = 0.8;
    std::size_t target_tokens = 0;
    std::size_t preserve_recent_turns = 2;
    std::size_t max_old_tool_result_chars = 1000;
    std::size_t max_summary_chars = 4000;
    std::string summary_prefix = "[Conversation Summary]\n";
    TokenEstimator token_estimator;
    SummaryCallback summarizer;

    void validate() const
    {
        if (max_context_tokens == 0)
            throw std::invalid_argument("compaction max_context_tokens must be positive");
        if (!std::isfinite(trigger_ratio) || trigger_ratio <= 0.0 || trigger_ratio > 1.0)
            throw std::invalid_argument("compaction trigger_ratio must be in (0.0, 1.0]");
        if (target_tokens > max_context_tokens)
            throw std::invalid_argument("compaction target_tokens must not exceed max_context_tokens");
        if (max_summary_chars == 0)
            throw std::invalid_argument("compaction max_summary_chars must be positive");
        if (summary_prefix.empty())
            throw std::invalid_argument("compaction summary_prefix must not be empty");
    }
};

struct CompactionStats
{
    bool compacted = false;
    std::size_t tokens_before = 0;
    std::size_t tokens_after = 0;
    std::size_t messages_removed = 0;
    std::size_t tool_outputs_truncated = 0;
    std::string summary_text;
};

namespace detail_memory
{

inline std::string format_message_for_summary(const nlohmann::json &msg)
{
    if (!msg.is_object())
        return {};
    const std::string role = detail::json_string_or(msg, "role");
    std::string body = detail::trim_copy(detail::message_content_text(msg));
    if (body.empty() && role == "assistant" &&
        msg.contains("tool_calls") && msg["tool_calls"].is_array())
    {
        std::string names;
        for (const auto &tc : msg["tool_calls"])
        {
            if (!tc.is_object() || !tc.contains("function"))
                continue;
            const std::string fn = detail::json_string_or(tc["function"], "name");
            if (!fn.empty())
            {
                if (!names.empty())
                    names += ", ";
                names += fn;
            }
        }
        if (!names.empty())
            body = "Called tools: " + names;
    }
    return body;
}

} // namespace detail_memory

inline SummaryCallback make_deterministic_summarizer(std::size_t max_chars = 4000)
{
    return [max_chars](const std::string &existing_summary,
                       const std::vector<nlohmann::json> &evicted) -> std::string
    {
        std::string out;
        if (!existing_summary.empty())
            out = existing_summary;

        for (const auto &msg : evicted)
        {
            const std::string role = detail::json_string_or(msg, "role");
            std::string body = detail_memory::format_message_for_summary(msg);
            if (body.empty())
                continue;
            if (body.size() > 240)
                body = detail::utf8_truncate_prefix(body, 240) + "...";
            if (!out.empty())
                out.push_back('\n');
            out += role + ": " + body;
        }

        out = detail::redact_secrets(out);
        if (max_chars > 0 && out.size() > max_chars)
        {
            // Keep the newest lines at the tail when truncating an older running summary.
            const std::size_t keep = max_chars > 4 ? (max_chars - 4) : max_chars;
            out = "..." + (keep > 0 ? detail::utf8_truncate_suffix(out, keep) : std::string{});
        }
        return out;
    };
}

template <typename AgentT>
inline SummaryCallback make_agent_summarizer(
    std::shared_ptr<AgentT> agent,
    std::string user_id = "__compaction_summarizer__")
{
    if (!agent)
        throw std::invalid_argument("make_agent_summarizer requires a non-null agent");

    return [agent = std::move(agent), user_id = std::move(user_id)](
               const std::string &existing_summary,
               const std::vector<nlohmann::json> &evicted) -> std::string
    {
        std::string prompt =
            "Summarize the following earlier conversation turns concisely, preserving key "
            "facts, user preferences, decisions, and tool outcomes.\n\n";
        if (!existing_summary.empty())
            prompt += "Existing summary:\n" + existing_summary + "\n\n";
        prompt += "New turns to fold in:\n";
        for (const auto &msg : evicted)
        {
            const std::string role = detail::json_string_or(msg, "role");
            const std::string body = detail_memory::format_message_for_summary(msg);
            if (!body.empty())
                prompt += role + ": " + body + "\n";
        }

        agent->clearHistory(user_id);
        const auto res = agent->run(user_id, prompt);
        agent->clearHistory(user_id);
        if (!res.ok())
        {
            logf(LogLevel::Warning,
                 "make_agent_summarizer agent call failed ({}): {}",
                 res.error ? static_cast<int>(res.error->code) : 0,
                 res.error ? res.error->message : std::string("unknown error"));
            return {};
        }
        return res.text;
    };
}

class ContextCompactor
{
public:
    explicit ContextCompactor(CompactionOptions options = CompactionOptions{})
        : options_(std::move(options))
    {
        options_.validate();
    }

    const CompactionOptions &options() const { return options_; }

    CompactionStats compact(std::vector<nlohmann::json> &messages) const
    {
        CompactionStats stats;
        stats.tokens_before = estimate_history_tokens(messages, options_.token_estimator);
        stats.tokens_after = stats.tokens_before;

        if (!options_.enabled || messages.empty())
            return stats;

        const std::size_t trigger = std::max<std::size_t>(
            1U,
            static_cast<std::size_t>(
                static_cast<double>(options_.max_context_tokens) * options_.trigger_ratio));
        if (stats.tokens_before <= trigger)
            return stats;

        const std::size_t target = options_.target_tokens > 0
                                       ? options_.target_tokens
                                       : std::max<std::size_t>(1U, (trigger * 3U) / 4U);

        const auto groups = detail::group_history(messages);
        if (groups.empty())
            return stats;

        const std::size_t first_non_system = groups.front().system ? 1U : 0U;
        if (groups.size() <= first_non_system)
            return stats;

        auto find_protected_user_start = [&](std::size_t turns_to_keep) -> std::size_t
        {
            if (turns_to_keep == 0)
                return groups.size();
            std::size_t found_users = 0;
            std::size_t start = groups.size();
            for (std::size_t idx = groups.size(); idx > first_non_system; --idx)
            {
                const auto &grp = groups[idx - 1];
                if (detail::json_string_or(messages[grp.begin], "role") == "user")
                {
                    start = idx - 1;
                    ++found_users;
                    if (found_users >= turns_to_keep)
                        break;
                }
            }
            return start < groups.size() ? start : first_non_system;
        };

        // Never split or drop the most recent user turn.
        const std::size_t newest_user_group = find_protected_user_start(1);
        const std::size_t protected_group_start =
            std::min(find_protected_user_start(std::max<std::size_t>(1U, options_.preserve_recent_turns)),
                     newest_user_group);

        // Phase 1: truncate oversized tool outputs in older turns when enabled.
        if (options_.strategy == CompactionStrategy::ToolOutputTruncation ||
            options_.strategy == CompactionStrategy::Hybrid)
        {
            for (std::size_t g = first_non_system; g < protected_group_start; ++g)
            {
                for (std::size_t m = groups[g].begin; m < groups[g].end; ++m)
                {
                    auto &msg = messages[m];
                    if (detail::json_string_or(msg, "role") != "tool")
                        continue;

                    const bool has_parts =
                        msg.contains("content_parts") && !msg["content_parts"].empty();
                    const bool has_str = msg.contains("content") && msg["content"].is_string();
                    const bool over_limit =
                        has_str && options_.max_old_tool_result_chars > 0 &&
                        msg["content"].get_ref<const std::string &>().size() >
                            options_.max_old_tool_result_chars;

                    if (over_limit || has_parts)
                    {
                        if (over_limit)
                        {
                            const std::string &content = msg["content"].get_ref<const std::string &>();
                            msg["content"] =
                                detail::utf8_truncate_prefix(content, options_.max_old_tool_result_chars) +
                                "\n...[truncated for context compaction]";
                        }
                        else if (has_parts)
                        {
                            const std::string existing_text = detail::message_content_text(msg);
                            msg["content"] =
                                existing_text.empty()
                                    ? std::string("[attachments stripped for context compaction]")
                                    : (existing_text + "\n[attachments stripped for context compaction]");
                        }
                        msg.erase("content_parts");
                        ++stats.tool_outputs_truncated;
                    }
                }
            }

            stats.tokens_after = estimate_history_tokens(messages, options_.token_estimator);
            if (stats.tokens_after <= target ||
                options_.strategy == CompactionStrategy::ToolOutputTruncation)
            {
                stats.compacted =
                    (stats.tokens_after < stats.tokens_before) || (stats.tool_outputs_truncated > 0);
                return stats;
            }
        }

        // Detect a previously injected compaction summary pair `[summary_user, summary_ack]`.
        std::string existing_summary;
        std::size_t evict_group_start = first_non_system;
        if (first_non_system + 1 < protected_group_start)
        {
            const auto &g0 = groups[first_non_system];
            const auto &g1 = groups[first_non_system + 1];
            const auto &m0 = messages[g0.begin];
            const auto &m1 = messages[g1.begin];
            const std::string c0 = detail::json_string_or(m0, "content");
            const bool is_prefix_user =
                detail::json_string_or(m0, "role") == "user" &&
                !options_.summary_prefix.empty() &&
                c0.rfind(options_.summary_prefix, 0) == 0;
            const bool is_ack_assistant =
                g1.end == g1.begin + 1 &&
                detail::json_string_or(m1, "role") == "assistant" &&
                (!m1.contains("tool_calls") || m1["tool_calls"].empty());
            if (is_prefix_user && is_ack_assistant)
            {
                existing_summary = c0.substr(options_.summary_prefix.size());
                evict_group_start = first_non_system + 2;
            }
        }

        const bool use_summary =
            (options_.strategy == CompactionStrategy::Summarize ||
             options_.strategy == CompactionStrategy::Hybrid);

        // Collect candidate user-turn cut points strictly between evict_group_start and protected_group_start.
        std::vector<std::size_t> cut_candidates;
        for (std::size_t g = evict_group_start + 1; g <= protected_group_start; ++g)
        {
            if (g == protected_group_start ||
                detail::json_string_or(messages[groups[g].begin], "role") == "user")
            {
                cut_candidates.push_back(g);
            }
        }
        if (cut_candidates.empty())
        {
            stats.tokens_after = estimate_history_tokens(messages, options_.token_estimator);
            stats.compacted =
                (stats.tokens_after < stats.tokens_before) || (stats.tool_outputs_truncated > 0);
            return stats;
        }

        auto estimate_one = [&](const nlohmann::json &msg) -> std::size_t
        {
            return options_.token_estimator ? options_.token_estimator(msg)
                                            : default_estimate_message_tokens(msg);
        };

        const std::size_t system_tokens =
            first_non_system == 1 ? estimate_one(messages.front()) : 0U;

        auto group_slice_tokens = [&](std::size_t from_group, std::size_t to_group) -> std::size_t
        {
            std::size_t total = 0;
            for (std::size_t g = from_group; g < to_group; ++g)
            {
                for (std::size_t m = groups[g].begin; m < groups[g].end; ++m)
                    total += estimate_one(messages[m]);
            }
            return total;
        };

        std::size_t summary_overhead_budget = 0U;
        if (use_summary)
        {
            const std::size_t est_summary_chars = std::min(
                options_.max_summary_chars,
                std::max<std::size_t>(existing_summary.size() + 400U, 480U));
            const nlohmann::json sample_user = {
                {"role", "user"},
                {"content", options_.summary_prefix + std::string(est_summary_chars, 'x')}};
            const nlohmann::json sample_ack = {
                {"role", "assistant"},
                {"content", "Understood. I will keep this summary in mind."}};
            summary_overhead_budget = estimate_one(sample_user) + estimate_one(sample_ack);
        }

        std::size_t chosen_cut = cut_candidates.back();
        for (const std::size_t cand : cut_candidates)
        {
            const std::size_t kept_tokens =
                system_tokens + summary_overhead_budget + group_slice_tokens(cand, groups.size());
            if (kept_tokens <= target)
            {
                chosen_cut = cand;
                break;
            }
        }

        std::vector<nlohmann::json> evicted_messages;
        for (std::size_t g = evict_group_start; g < chosen_cut; ++g)
        {
            for (std::size_t m = groups[g].begin; m < groups[g].end; ++m)
                evicted_messages.push_back(messages[m]);
        }

        if (evicted_messages.empty())
        {
            stats.tokens_after = estimate_history_tokens(messages, options_.token_estimator);
            stats.compacted =
                (stats.tokens_after < stats.tokens_before) || (stats.tool_outputs_truncated > 0);
            return stats;
        }

        std::vector<nlohmann::json> compacted;
        if (first_non_system == 1)
            compacted.push_back(messages.front());

        if (use_summary)
        {
            std::string summary;
            if (options_.summarizer)
            {
                try
                {
                    summary = options_.summarizer(existing_summary, evicted_messages);
                }
                catch (const std::exception &e)
                {
                    logf(LogLevel::Warning,
                         "compaction summarizer threw ({}); falling back to deterministic summary",
                         e.what());
                }
                catch (...)
                {
                    logf(LogLevel::Warning,
                         "compaction summarizer threw unknown exception; falling back to deterministic summary");
                }
            }
            if (detail::trim_copy(summary).empty())
                summary = make_deterministic_summarizer(options_.max_summary_chars)(
                    existing_summary, evicted_messages);

            summary = detail::redact_secrets(summary);
            if (summary.size() > options_.max_summary_chars)
                summary = detail::utf8_truncate_prefix(summary, options_.max_summary_chars);

            compacted.push_back({
                {"role", "user"},
                {"content", options_.summary_prefix + summary}});
            compacted.push_back({
                {"role", "assistant"},
                {"content", "Understood. I will keep this summary in mind."}});
            stats.summary_text = std::move(summary);
        }

        for (std::size_t g = chosen_cut; g < groups.size(); ++g)
        {
            for (std::size_t m = groups[g].begin; m < groups[g].end; ++m)
                compacted.push_back(std::move(messages[m]));
        }

        messages = std::move(compacted);
        stats.messages_removed = evicted_messages.size();
        stats.tokens_after = estimate_history_tokens(messages, options_.token_estimator);
        stats.compacted =
            (stats.messages_removed > 0) ||
            (stats.tool_outputs_truncated > 0) ||
            (stats.tokens_after < stats.tokens_before);
        return stats;
    }

private:
    CompactionOptions options_;
};

} // namespace memory
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MEMORY
