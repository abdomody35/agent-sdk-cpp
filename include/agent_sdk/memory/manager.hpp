/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MEMORY

#include <algorithm>
#include <cstddef>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/hooks.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/memory/embedding.hpp"
#include "agent_sdk/memory/store.hpp"
#include "agent_sdk/tool.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{
namespace memory
{

struct MemoryManagerOptions
{
    std::string default_namespace = "default";
    bool auto_retrieve = true;
    bool auto_extract = false;
    std::size_t retrieve_top_k = 5;
    double min_retrieve_score = 0.15;
    std::size_t max_injected_chars = 4000;
    std::string memory_block_header = "[Relevant Long-Term Memory]";
    std::string memory_block_footer = "[/Relevant Long-Term Memory]";
    bool redact_before_store = true;
    bool allow_cross_namespace_tools = false;
};

using MemoryExtractor = std::function<std::vector<MemoryItem>(
    const std::string &user_id,
    const std::string &user_text,
    const AgentResult &result)>;

inline std::vector<MemoryItem> default_episodic_extractor(
    const std::string &user_id,
    const std::string &user_text,
    const AgentResult &result)
{
    std::vector<MemoryItem> extracted;
    const std::string clean_user = detail::trim_copy(user_text);
    const std::string clean_reply = detail::trim_copy(result.text);
    if (clean_user.empty() && clean_reply.empty())
        return extracted;

    MemoryItem item;
    item.ns = user_id.empty() ? std::string("default") : user_id;
    item.kind = MemoryKind::Episodic;
    item.importance = result.tool_calls.empty() ? 0.5 : 0.65;

    std::string summary;
    if (!clean_user.empty())
    {
        summary += "User: " +
                   (clean_user.size() > 300 ? detail::utf8_truncate_prefix(clean_user, 300) + "..."
                                            : clean_user);
    }
    if (!clean_reply.empty())
    {
        if (!summary.empty())
            summary.push_back('\n');
        summary += "Assistant: " +
                   (clean_reply.size() > 300 ? detail::utf8_truncate_prefix(clean_reply, 300) + "..."
                                             : clean_reply);
    }
    item.content = std::move(summary);
    item.metadata = {{"user_id", user_id}, {"source", "auto_extract"}};
    extracted.push_back(std::move(item));
    return extracted;
}

class MemoryManager : public std::enable_shared_from_this<MemoryManager>
{
public:
    explicit MemoryManager(std::shared_ptr<MemoryStore> store = nullptr,
                           std::shared_ptr<EmbeddingProvider> embedder = nullptr,
                           MemoryManagerOptions options = {},
                           MemoryExtractor extractor = {})
        : store_(store ? std::move(store) : std::make_shared<InMemoryVectorStore>()),
          embedder_(embedder ? std::move(embedder) : std::make_shared<HashEmbeddingProvider>()),
          options_(std::move(options)),
          extractor_(std::move(extractor))
    {
        if (options_.memory_block_header.empty() || options_.memory_block_footer.empty())
            throw std::invalid_argument("memory block header and footer must not be empty");
        if (options_.memory_block_header == options_.memory_block_footer)
            throw std::invalid_argument("memory block header and footer must differ");
    }

    std::string remember(std::string content,
                         const std::string &ns = {},
                         MemoryKind kind = MemoryKind::Semantic,
                         double importance = 0.5,
                         nlohmann::json metadata = nlohmann::json::object(),
                         std::int64_t ttl_ms = 0)
    {
        MemoryItem item;
        item.ns = ns.empty() ? options_.default_namespace : ns;
        item.kind = kind;
        item.importance = importance;
        item.content = options_.redact_before_store
                           ? detail::redact_secrets(content)
                           : std::move(content);
        item.metadata = options_.redact_before_store
                            ? detail::redact_json_value(metadata)
                            : std::move(metadata);
        if (!item.metadata.is_object())
            item.metadata = nlohmann::json::object();

        if (ttl_ms > 0)
        {
            const std::int64_t now = current_epoch_ms();
            item.expires_at_ms =
                ttl_ms > (std::numeric_limits<std::int64_t>::max() - now)
                    ? std::numeric_limits<std::int64_t>::max()
                    : (now + ttl_ms);
        }

        if (embedder_ && !item.content.empty())
        {
            const auto emb = embedder_->embed_one(item.content);
            if (emb.ok && !emb.embeddings.empty())
                item.embedding = emb.embeddings.front();
            else if (!emb.ok)
                logf(LogLevel::Warning, "memory embedder failed on remember(): {}", emb.error.message);
        }

        return store_->put(std::move(item));
    }

    std::string put_item(MemoryItem item)
    {
        if (item.ns.empty())
            item.ns = options_.default_namespace;
        if (options_.redact_before_store)
        {
            item.content = detail::redact_secrets(item.content);
            item.metadata = detail::redact_json_value(item.metadata);
        }
        if (!item.metadata.is_object())
            item.metadata = nlohmann::json::object();
        if (item.embedding.empty() && embedder_ && !item.content.empty())
        {
            const auto emb = embedder_->embed_one(item.content);
            if (emb.ok && !emb.embeddings.empty())
                item.embedding = emb.embeddings.front();
            else if (!emb.ok)
                logf(LogLevel::Warning, "memory embedder failed on put_item(): {}", emb.error.message);
        }
        return store_->put(std::move(item));
    }

    std::vector<MemorySearchResult> recall(const std::string &query_text,
                                           const std::string &ns = {},
                                           std::size_t top_k = 0,
                                           std::optional<double> min_score = std::nullopt,
                                           bool prefix_match = false)
    {
        MemoryQuery q;
        q.ns = ns.empty() ? options_.default_namespace : ns;
        q.prefix_match = prefix_match;
        q.text = query_text;
        q.top_k = top_k > 0 ? top_k : options_.retrieve_top_k;
        q.min_score = min_score ? *min_score : options_.min_retrieve_score;

        if (embedder_ && !query_text.empty())
        {
            const auto emb = embedder_->embed_one(query_text);
            if (emb.ok && !emb.embeddings.empty())
                q.embedding = emb.embeddings.front();
            else if (!emb.ok)
                logf(LogLevel::Warning, "memory embedder failed on recall(): {}", emb.error.message);
        }

        return store_->search(q);
    }

    bool forget(const std::string &id) { return store_->erase(id); }

    std::size_t clear(const std::string &ns = {}, bool prefix_match = false)
    {
        return store_->clear_namespace(
            ns.empty() ? options_.default_namespace : ns, prefix_match);
    }

    std::vector<MemoryItem> list(const std::string &ns = {}, bool prefix_match = false) const
    {
        return store_->list(ns.empty() ? options_.default_namespace : ns, prefix_match);
    }

    std::string format_memories_for_prompt(const std::vector<MemorySearchResult> &hits) const
    {
        if (hits.empty())
            return {};

        std::string body = options_.memory_block_header + "\n";
        const std::size_t budget = options_.max_injected_chars;
        for (const auto &hit : hits)
        {
            const std::string safe_content = sanitize_memory_text(hit.item.content);
            const std::string line =
                "- [" + std::string(to_string(hit.item.kind)) + "] " + safe_content + "\n";
            if (budget > 0 &&
                body.size() + line.size() + options_.memory_block_footer.size() > budget)
            {
                break;
            }
            body += line;
        }
        if (body.size() == options_.memory_block_header.size() + 1U)
            return {};
        body += options_.memory_block_footer;
        return body;
    }

    std::string strip_injected_memory_block(std::string text) const
    {
        const auto start = text.find(options_.memory_block_header);
        if (start == std::string::npos)
            return text;
        const auto end = text.rfind(options_.memory_block_footer);
        if (end == std::string::npos || end < start + options_.memory_block_header.size())
            return text;

        std::size_t erase_from = start;
        std::size_t erase_to = end + options_.memory_block_footer.size();
        if (erase_from >= 2 && text.compare(erase_from - 2, 2, "\n\n") == 0)
            erase_from -= 2;
        else if (erase_to + 2 <= text.size() && text.compare(erase_to, 2, "\n\n") == 0)
            erase_to += 2;
        else if (erase_from >= 1 && text[erase_from - 1] == '\n')
            erase_from -= 1;
        else if (erase_to < text.size() && text[erase_to] == '\n')
            erase_to += 1;

        text.erase(erase_from, erase_to - erase_from);
        return text;
    }

    std::shared_ptr<AgentHook> make_hook()
    {
        return std::make_shared<Hook>(shared_from_this());
    }

    std::vector<std::shared_ptr<Tool>> as_tools(const std::string &default_ns = {})
    {
        auto self = shared_from_this();
        const std::string fallback_ns =
            default_ns.empty() ? options_.default_namespace : default_ns;

        auto resolve_ns = [self, fallback_ns](const nlohmann::json &args,
                                              std::string &out_ns,
                                              std::string &out_err) -> bool
        {
            const std::string active = self->current_active_tool_namespace(std::this_thread::get_id());
            const std::string base_ns = active.empty() ? fallback_ns : active;
            const std::string requested = detail::json_string_or(args, "namespace");
            if (!requested.empty() && requested != base_ns &&
                !self->options_.allow_cross_namespace_tools)
            {
                out_err = "cross-namespace memory access is not allowed";
                return false;
            }
            out_ns = requested.empty() ? base_ns : requested;
            return true;
        };

        auto save_tool = makeTool(
            "memory_save",
            "Store a fact, user preference, or episodic note in long-term memory",
            make_schema(
                {{"content", {{"type", "string"}, {"description", "Information to remember"}}},
                 {"kind", {{"type", "string"}, {"description", "semantic, episodic, procedural, or summary"}}},
                 {"importance", {{"type", "number"}, {"description", "Importance score from 0.0 to 1.0"}}},
                 {"namespace", {{"type", "string"}, {"description", "Optional memory namespace"}}}},
                {"content"}),
            [self, resolve_ns](const nlohmann::json &args) -> nlohmann::json
            {
                const std::string content = detail::json_string_or(args, "content");
                if (content.empty())
                    return {{"ok", false}, {"error", "content must not be empty"}};
                std::string ns;
                std::string err;
                if (!resolve_ns(args, ns, err))
                    return {{"ok", false}, {"error", err}};
                const std::string kind_str = detail::json_string_or(args, "kind", "semantic");
                double importance = 0.6;
                if (args.contains("importance") && args["importance"].is_number())
                    importance = args["importance"].get<double>();
                const std::string id = self->remember(
                    content, ns, memory_kind_from_string(kind_str), importance);
                return {{"ok", true}, {"id", id}, {"namespace", ns}};
            });

        auto search_tool = makeTool(
            "memory_search",
            "Search long-term memory semantically by query text",
            make_schema(
                {{"query", {{"type", "string"}, {"description", "Search query"}}},
                 {"top_k", {{"type", "integer"}, {"description", "Maximum results to return"}}},
                 {"namespace", {{"type", "string"}, {"description", "Optional memory namespace"}}}},
                {"query"}),
            [self, resolve_ns](const nlohmann::json &args) -> nlohmann::json
            {
                const std::string query = detail::json_string_or(args, "query");
                std::string ns;
                std::string err;
                if (!resolve_ns(args, ns, err))
                    return {{"ok", false}, {"error", err}};
                const int raw_k = detail::json_int_or(args, "top_k", 5);
                const std::size_t k = raw_k > 0 ? static_cast<std::size_t>(raw_k) : 5U;
                const auto hits = self->recall(query, ns, k, 0.0);
                nlohmann::json arr = nlohmann::json::array();
                for (const auto &hit : hits)
                {
                    arr.push_back({
                        {"id", hit.item.id},
                        {"kind", to_string(hit.item.kind)},
                        {"content", hit.item.content},
                        {"score", hit.score}});
                }
                return {{"ok", true}, {"results", std::move(arr)}};
            });

        auto delete_tool = makeTool(
            "memory_delete",
            "Delete a previously saved memory entry by its ID",
            make_schema({{"id", {{"type", "string"}}}}, {"id"}),
            [self, fallback_ns](const nlohmann::json &args) -> nlohmann::json
            {
                const std::string id = detail::json_string_or(args, "id");
                if (id.empty())
                    return {{"ok", false}, {"deleted", false}};
                const std::string active =
                    self->current_active_tool_namespace(std::this_thread::get_id());
                const std::string base_ns = active.empty() ? fallback_ns : active;
                if (!self->options_.allow_cross_namespace_tools)
                {
                    const auto existing = self->store_->get(id);
                    if (!existing)
                        return {{"ok", false}, {"deleted", false}};
                    if (existing->ns != base_ns)
                    {
                        return {{"ok", false},
                                {"deleted", false},
                                {"error", "cross-namespace memory delete is not allowed"}};
                    }
                }
                const bool erased = self->forget(id);
                return {{"ok", erased}, {"deleted", erased}};
            });

        return {save_tool, search_tool, delete_tool};
    }

    const std::shared_ptr<MemoryStore> &store() const { return store_; }
    const std::shared_ptr<EmbeddingProvider> &embedder() const { return embedder_; }
    const MemoryManagerOptions &options() const { return options_; }

private:
    std::string sanitize_memory_text(std::string text) const
    {
        auto strip_marker = [](std::string &s, const std::string &marker)
        {
            if (marker.empty())
                return;
            std::size_t pos = 0;
            while ((pos = s.find(marker, pos)) != std::string::npos)
                s.erase(pos, marker.size());
        };
        strip_marker(text, options_.memory_block_header);
        strip_marker(text, options_.memory_block_footer);
        return text;
    }

    void push_active_tool_namespace(std::thread::id tid, const std::string &ns)
    {
        std::lock_guard<std::mutex> lock(active_ns_mutex_);
        active_tool_ns_[tid].push_back(ns);
    }

    void pop_active_tool_namespace(std::thread::id tid)
    {
        std::lock_guard<std::mutex> lock(active_ns_mutex_);
        auto it = active_tool_ns_.find(tid);
        if (it == active_tool_ns_.end())
            return;
        if (!it->second.empty())
            it->second.pop_back();
        if (it->second.empty())
            active_tool_ns_.erase(it);
    }

    std::string current_active_tool_namespace(std::thread::id tid) const
    {
        std::lock_guard<std::mutex> lock(active_ns_mutex_);
        const auto it = active_tool_ns_.find(tid);
        if (it == active_tool_ns_.end() || it->second.empty())
            return {};
        return it->second.back();
    }

    class Hook : public AgentHook
    {
    public:
        explicit Hook(std::shared_ptr<MemoryManager> manager)
            : manager_(std::move(manager))
        {
        }

        void before_agent(const std::string &user_id,
                          std::vector<nlohmann::json> &messages) override
        {
            if (!manager_)
                return;

            const auto tid = std::this_thread::get_id();
            const std::string ns =
                user_id.empty() ? manager_->options().default_namespace : user_id;
            manager_->push_active_tool_namespace(tid, ns);

            // Always strip any stale injected memory block first, even on empty/image-only turns.
            if (manager_->options().auto_retrieve && !messages.empty() &&
                detail::json_string_or(messages.front(), "role") == "system")
            {
                const std::string cleaned = manager_->strip_injected_memory_block(
                    detail::message_content_text(messages.front()));
                if (cleaned.empty())
                    messages.erase(messages.begin());
                else
                    messages.front()["content"] = cleaned;
            }

            // Inspect only the current turn's trailing user message so empty/image-only
            // turns never inherit an older turn or an injected summary message.
            std::string latest_user;
            for (auto it = messages.rbegin(); it != messages.rend(); ++it)
            {
                if (detail::json_string_or(*it, "role") == "user")
                {
                    latest_user = detail::message_content_text(*it);
                    break;
                }
            }

            if (manager_->options().auto_extract)
            {
                std::lock_guard<std::mutex> lock(pending_mutex_);
                pending_user_texts_[std::make_pair(tid, ns)].push_back(latest_user);
            }

            if (!manager_->options().auto_retrieve || latest_user.empty())
                return;

            const auto hits = manager_->recall(latest_user, ns);
            const std::string formatted = manager_->format_memories_for_prompt(hits);
            if (formatted.empty())
                return;

            if (!messages.empty() && detail::json_string_or(messages.front(), "role") == "system")
            {
                const std::string base = detail::message_content_text(messages.front());
                messages.front()["content"] =
                    base.empty() ? formatted : (base + "\n\n" + formatted);
            }
            else
            {
                messages.insert(messages.begin(), {{"role", "system"}, {"content", formatted}});
            }
        }

        ToolDecision before_tool(const std::string &user_id,
                                 const ToolCall &call,
                                 nlohmann::json &arguments) override
        {
            if (!manager_ || manager_->options().allow_cross_namespace_tools)
                return ToolDecision::proceed();

            if (call.name == "memory_save" || call.name == "memory_search" ||
                call.name == "memory_delete")
            {
                const std::string active_ns =
                    user_id.empty() ? manager_->options().default_namespace : user_id;
                if (arguments.is_object() && arguments.contains("namespace") &&
                    arguments["namespace"].is_string())
                {
                    const std::string requested = arguments["namespace"].get<std::string>();
                    if (!requested.empty() && requested != active_ns)
                        return ToolDecision::block("cross-namespace memory access is not allowed");
                }
            }
            return ToolDecision::proceed();
        }

        void after_agent(const std::string &user_id, const AgentResult &result) override
        {
            if (!manager_)
                return;

            const auto tid = std::this_thread::get_id();
            const std::string ns =
                user_id.empty() ? manager_->options().default_namespace : user_id;
            manager_->pop_active_tool_namespace(tid);

            std::string user_text;
            if (manager_->options().auto_extract)
            {
                std::lock_guard<std::mutex> lock(pending_mutex_);
                const auto key = std::make_pair(tid, ns);
                auto it = pending_user_texts_.find(key);
                if (it != pending_user_texts_.end())
                {
                    if (!it->second.empty())
                    {
                        user_text = std::move(it->second.back());
                        it->second.pop_back();
                    }
                    if (it->second.empty())
                        pending_user_texts_.erase(it);
                }
            }

            if (!manager_->options().auto_extract || !result.ok() ||
                result.stop_reason == StopReason::Suspended)
                return;

            if (user_text.empty() && result.text.empty())
                return;

            const auto extractor = manager_->extractor_
                                       ? manager_->extractor_
                                       : MemoryExtractor(default_episodic_extractor);
            const auto items = extractor(user_id, user_text, result);
            for (auto item : items)
            {
                if (item.ns.empty())
                    item.ns = ns;
                manager_->put_item(std::move(item));
            }
        }

    private:
        std::shared_ptr<MemoryManager> manager_;
        std::mutex pending_mutex_;
        std::map<std::pair<std::thread::id, std::string>, std::vector<std::string>>
            pending_user_texts_;
    };

    std::shared_ptr<MemoryStore> store_;
    std::shared_ptr<EmbeddingProvider> embedder_;
    MemoryManagerOptions options_;
    MemoryExtractor extractor_;
    mutable std::mutex active_ns_mutex_;
    std::map<std::thread::id, std::vector<std::string>> active_tool_ns_;
};

} // namespace memory
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MEMORY
