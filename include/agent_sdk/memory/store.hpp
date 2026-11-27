/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MEMORY

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <mutex>
#include <optional>
#include <random>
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
#include "agent_sdk/memory/embedding.hpp"

namespace agent_sdk
{
namespace memory
{

enum class MemoryKind
{
    Semantic = 0,
    Episodic,
    Procedural,
    Summary
};

inline const char *to_string(MemoryKind kind)
{
    switch (kind)
    {
    case MemoryKind::Semantic:
        return "semantic";
    case MemoryKind::Episodic:
        return "episodic";
    case MemoryKind::Procedural:
        return "procedural";
    case MemoryKind::Summary:
        return "summary";
    }
    return "semantic";
}

inline MemoryKind memory_kind_from_string(const std::string &name)
{
    const std::string lower = detail::to_lower_ascii(name);
    if (lower == "episodic")
        return MemoryKind::Episodic;
    if (lower == "procedural")
        return MemoryKind::Procedural;
    if (lower == "summary")
        return MemoryKind::Summary;
    return MemoryKind::Semantic;
}

inline std::int64_t current_epoch_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

struct MemoryItem
{
    std::string id;
    std::string ns = "default";
    MemoryKind kind = MemoryKind::Semantic;
    std::string content;
    nlohmann::json metadata = nlohmann::json::object();
    std::vector<float> embedding;
    double importance = 0.5;
    std::int64_t created_at_ms = 0;
    std::int64_t updated_at_ms = 0;
    std::int64_t last_accessed_ms = 0;
    std::int64_t expires_at_ms = 0; ///< 0 means no expiration.

    bool is_expired(std::int64_t now_ms) const
    {
        return expires_at_ms > 0 && now_ms >= expires_at_ms;
    }

    nlohmann::json to_json() const
    {
        nlohmann::json vec = nlohmann::json::array();
        for (const float v : embedding)
            vec.push_back(std::isfinite(v) ? v : 0.0f);

        return {
            {"id", id},
            {"ns", ns},
            {"kind", to_string(kind)},
            {"content", content},
            {"metadata", metadata.is_object() ? metadata : nlohmann::json::object()},
            {"embedding", std::move(vec)},
            {"importance", std::isfinite(importance) ? std::clamp(importance, 0.0, 1.0) : 0.5},
            {"created_at_ms", created_at_ms},
            {"updated_at_ms", updated_at_ms},
            {"last_accessed_ms", last_accessed_ms},
            {"expires_at_ms", expires_at_ms}};
    }

    static bool from_json(const nlohmann::json &value, MemoryItem &out)
    {
        if (!value.is_object())
            return false;

        out = MemoryItem{};
        out.id = detail::json_string_or(value, "id");
        out.ns = detail::json_string_or(value, "ns", "default");
        out.kind = memory_kind_from_string(detail::json_string_or(value, "kind", "semantic"));
        out.content = detail::json_string_or(value, "content");
        if (value.contains("metadata") && value["metadata"].is_object())
            out.metadata = value["metadata"];

        if (value.contains("embedding") && value["embedding"].is_array())
        {
            out.embedding.reserve(value["embedding"].size());
            for (const auto &entry : value["embedding"])
            {
                if (!entry.is_number())
                    return false;
                const double d = entry.get<double>();
                float f = 0.0f;
                if (!detail_memory::checked_float_from_double(d, f))
                    return false;
                out.embedding.push_back(f);
            }
        }

        if (value.contains("importance") && value["importance"].is_number())
        {
            const double imp = value["importance"].get<double>();
            out.importance = std::isfinite(imp) ? std::clamp(imp, 0.0, 1.0) : 0.5;
        }

        auto read_i64 = [&](const char *key) -> std::int64_t
        {
            const auto it = value.find(key);
            if (it == value.end() || !it->is_number_integer())
                return 0;
            return it->get<std::int64_t>();
        };
        out.created_at_ms = read_i64("created_at_ms");
        out.updated_at_ms = read_i64("updated_at_ms");
        out.last_accessed_ms = read_i64("last_accessed_ms");
        out.expires_at_ms = read_i64("expires_at_ms");
        return !out.id.empty();
    }
};

struct MemoryQuery
{
    std::string ns = "default";
    bool prefix_match = false;
    std::optional<MemoryKind> kind;
    std::string text;
    std::vector<float> embedding;
    std::size_t top_k = 5;
    double min_score = 0.0;
    double vector_weight = 0.7;
    double keyword_weight = 0.2;
    double importance_weight = 0.1;
    nlohmann::json metadata_filter = nlohmann::json::object();
    bool include_expired = false;
};

struct MemorySearchResult
{
    MemoryItem item;
    double score = 0.0;
};

class MemoryStore
{
public:
    virtual ~MemoryStore() = default;

    virtual std::string put(MemoryItem item) = 0;
    virtual std::optional<MemoryItem> get(const std::string &id) const = 0;
    virtual bool erase(const std::string &id) = 0;
    virtual std::size_t clear_namespace(const std::string &ns, bool prefix_match = false) = 0;
    virtual std::vector<MemoryItem> list(const std::string &ns = {},
                                         bool prefix_match = false,
                                         bool include_expired = false) const = 0;
    virtual std::vector<MemorySearchResult> search(const MemoryQuery &query) = 0;
    virtual std::size_t size() const = 0;
};

namespace detail_memory
{

inline bool namespace_matches(const std::string &item_ns,
                              const std::string &query_ns,
                              bool prefix_match,
                              bool allow_empty_wildcard = false)
{
    if (query_ns.empty())
    {
        if (prefix_match || allow_empty_wildcard)
            return true;
        return item_ns == "default";
    }
    if (!prefix_match)
        return item_ns == query_ns;
    return item_ns == query_ns || item_ns.rfind(query_ns, 0) == 0;
}

inline bool metadata_matches(const nlohmann::json &item_meta, const nlohmann::json &filter)
{
    if (!filter.is_object() || filter.empty())
        return true;
    if (!item_meta.is_object())
        return false;
    for (auto it = filter.begin(); it != filter.end(); ++it)
    {
        const auto found = item_meta.find(it.key());
        if (found == item_meta.end() || *found != it.value())
            return false;
    }
    return true;
}

} // namespace detail_memory

class InMemoryVectorStore : public MemoryStore
{
public:
    explicit InMemoryVectorStore(std::size_t max_items = 10000) : max_items_(max_items) {}

    std::string put(MemoryItem item) override
    {
        const std::int64_t now = current_epoch_ms();
        std::lock_guard<std::mutex> lock(mutex_);

        if (item.id.empty())
            item.id = generate_id_locked();
        if (item.ns.empty())
            item.ns = "default";
        item.importance = std::isfinite(item.importance)
                              ? std::clamp(item.importance, 0.0, 1.0)
                              : 0.5;
        const auto existing = items_.find(item.id);
        const bool inserting_new = (existing == items_.end());
        if (item.created_at_ms <= 0)
        {
            item.created_at_ms =
                (!inserting_new && existing->second.created_at_ms > 0)
                    ? existing->second.created_at_ms
                    : now;
        }
        item.updated_at_ms = now;
        if (item.last_accessed_ms <= 0)
            item.last_accessed_ms = now;

        if (inserting_new && max_items_ > 0 && items_.size() >= max_items_)
            evict_for_capacity_locked(now);

        items_[item.id] = item;
        return item.id;
    }

    std::optional<MemoryItem> get(const std::string &id) const override
    {
        const std::int64_t now = current_epoch_ms();
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = items_.find(id);
        if (it == items_.end() || it->second.is_expired(now))
            return std::nullopt;
        return it->second;
    }

    bool erase(const std::string &id) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return items_.erase(id) > 0;
    }

    std::size_t clear_namespace(const std::string &ns, bool prefix_match = false) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t removed = 0;
        for (auto it = items_.begin(); it != items_.end();)
        {
            if (detail_memory::namespace_matches(it->second.ns, ns, prefix_match))
            {
                it = items_.erase(it);
                ++removed;
            }
            else
            {
                ++it;
            }
        }
        return removed;
    }

    std::vector<MemoryItem> list(const std::string &ns = {},
                                 bool prefix_match = false,
                                 bool include_expired = false) const override
    {
        const std::int64_t now = current_epoch_ms();
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<MemoryItem> out;
        for (const auto &entry : items_)
        {
            if (!include_expired && entry.second.is_expired(now))
                continue;
            if (!detail_memory::namespace_matches(entry.second.ns, ns, prefix_match, true))
                continue;
            out.push_back(entry.second);
        }
        return out;
    }

    std::vector<MemorySearchResult> search(const MemoryQuery &query) override
    {
        if (query.top_k == 0)
            return {};

        const std::int64_t now = current_epoch_ms();
        std::lock_guard<std::mutex> lock(mutex_);

        const bool has_query_vec = !query.embedding.empty();
        const bool has_query_text = !query.text.empty();
        const double vec_weight =
            (has_query_vec && std::isfinite(query.vector_weight) && query.vector_weight > 0.0)
                ? query.vector_weight
                : 0.0;
        const double kw_weight =
            (has_query_text && std::isfinite(query.keyword_weight) && query.keyword_weight > 0.0)
                ? query.keyword_weight
                : 0.0;
        const double imp_weight =
            (std::isfinite(query.importance_weight) && query.importance_weight > 0.0)
                ? query.importance_weight
                : 0.0;
        const double weight_sum = vec_weight + kw_weight + imp_weight;
        const double min_score = std::isfinite(query.min_score) ? query.min_score : 0.0;

        std::vector<MemorySearchResult> scored;
        for (const auto &entry : items_)
        {
            const MemoryItem &item = entry.second;
            if (!query.include_expired && item.is_expired(now))
                continue;
            if (!detail_memory::namespace_matches(item.ns, query.ns, query.prefix_match))
                continue;
            if (query.kind && item.kind != *query.kind)
                continue;
            if (!detail_memory::metadata_matches(item.metadata, query.metadata_filter))
                continue;

            double score = 0.0;
            if (weight_sum > 0.0)
            {
                const double vec_sim =
                    (vec_weight > 0.0 && item.embedding.size() == query.embedding.size())
                        ? std::clamp<double>(cosine_similarity(query.embedding, item.embedding),
                                               0.0, 1.0)
                        : 0.0;
                const double kw_sim =
                    kw_weight > 0.0 ? keyword_overlap_score(query.text, item.content) : 0.0;
                const double imp = std::clamp(item.importance, 0.0, 1.0);
                score = (vec_weight * vec_sim + kw_weight * kw_sim + imp_weight * imp) /
                        weight_sum;
            }

            if (score >= min_score)
                scored.push_back({item, score});
        }

        std::sort(scored.begin(), scored.end(),
                  [](const MemorySearchResult &a, const MemorySearchResult &b)
                  {
                      if (a.score != b.score)
                          return a.score > b.score;
                      if (a.item.updated_at_ms != b.item.updated_at_ms)
                          return a.item.updated_at_ms > b.item.updated_at_ms;
                      return a.item.id < b.item.id;
                  });

        if (scored.size() > query.top_k)
            scored.resize(query.top_k);

        for (auto &hit : scored)
        {
            auto it = items_.find(hit.item.id);
            if (it != items_.end())
            {
                it->second.last_accessed_ms = now;
                hit.item.last_accessed_ms = now;
            }
        }
        return scored;
    }

    std::size_t size() const override
    {
        const std::int64_t now = current_epoch_ms();
        std::lock_guard<std::mutex> lock(mutex_);
        std::size_t count = 0;
        for (const auto &entry : items_)
        {
            if (!entry.second.is_expired(now))
                ++count;
        }
        return count;
    }

    nlohmann::json snapshot_json() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return snapshot_json_locked();
    }

    virtual void load_json(const nlohmann::json &snapshot)
    {
        if (!snapshot.is_object() || !snapshot.contains("items") || !snapshot["items"].is_array())
            throw std::invalid_argument("memory snapshot must contain an 'items' array");

        std::map<std::string, MemoryItem> loaded;
        for (const auto &raw : snapshot["items"])
        {
            MemoryItem item;
            if (!MemoryItem::from_json(raw, item))
                throw std::invalid_argument("invalid memory item in snapshot");
            loaded[item.id] = std::move(item);
        }

        std::lock_guard<std::mutex> lock(mutex_);
        items_ = std::move(loaded);
        if (max_items_ > 0)
        {
            const std::int64_t now = current_epoch_ms();
            while (items_.size() > max_items_)
                evict_for_capacity_locked(now);
        }
    }

protected:
    nlohmann::json snapshot_json_locked() const
    {
        nlohmann::json arr = nlohmann::json::array();
        for (const auto &entry : items_)
            arr.push_back(entry.second.to_json());
        return {{"version", 1}, {"items", std::move(arr)}};
    }

    mutable std::mutex mutex_;

private:
    std::string generate_id_locked()
    {
        const std::uint64_t seq = id_seq_.fetch_add(1);
        std::random_device rd;
        std::ostringstream oss;
        oss << "mem-" << seq << "-" << std::hex << rd();
        return oss.str();
    }

    void evict_for_capacity_locked(std::int64_t now_ms)
    {
        // Purge expired records first before evicting active low-importance entries.
        for (auto it = items_.begin(); it != items_.end();)
        {
            if (it->second.is_expired(now_ms))
                it = items_.erase(it);
            else
                ++it;
        }
        if (items_.size() < max_items_ || items_.empty())
            return;

        auto victim = items_.begin();
        for (auto it = items_.begin(); it != items_.end(); ++it)
        {
            if (it->second.importance < victim->second.importance ||
                (it->second.importance == victim->second.importance &&
                 it->second.last_accessed_ms < victim->second.last_accessed_ms))
            {
                victim = it;
            }
        }
        items_.erase(victim);
    }

    std::size_t max_items_ = 10000;
    std::map<std::string, MemoryItem> items_;
    std::atomic<std::uint64_t> id_seq_{1};
};

struct JsonFileMemoryStoreOptions
{
    std::filesystem::path path;
    std::size_t max_items = 10000;
    std::size_t max_file_bytes = 64ULL * 1024ULL * 1024ULL;
    bool auto_flush = true;
    bool redact_on_write = true;
};

class JsonFileMemoryStore : public InMemoryVectorStore
{
public:
    explicit JsonFileMemoryStore(JsonFileMemoryStoreOptions options)
        : InMemoryVectorStore(options.max_items), options_(std::move(options))
    {
        if (options_.path.empty())
            throw std::invalid_argument("JsonFileMemoryStore path must not be empty");

        std::error_code ec;
        const std::filesystem::file_status st = std::filesystem::status(options_.path, ec);
        if (ec && ec != std::make_error_code(std::errc::no_such_file_or_directory))
        {
            throw std::runtime_error(
                "failed to inspect memory store path: " + ec.message());
        }
        if (!ec && std::filesystem::exists(st))
        {
            if (!std::filesystem::is_regular_file(st))
                throw std::invalid_argument("JsonFileMemoryStore path must be a regular file");
            load_from_disk();
        }
    }

    std::string put(MemoryItem item) override
    {
        if (options_.redact_on_write)
        {
            item.content = detail::redact_secrets(item.content);
            item.metadata = detail::redact_json_value(item.metadata);
        }
        std::string id = InMemoryVectorStore::put(std::move(item));
        if (options_.auto_flush)
            flush();
        return id;
    }

    bool erase(const std::string &id) override
    {
        const bool removed = InMemoryVectorStore::erase(id);
        if (removed && options_.auto_flush)
            flush();
        return removed;
    }

    std::size_t clear_namespace(const std::string &ns, bool prefix_match = false) override
    {
        const std::size_t removed = InMemoryVectorStore::clear_namespace(ns, prefix_match);
        if (removed > 0 && options_.auto_flush)
            flush();
        return removed;
    }

    void load_json(const nlohmann::json &snapshot) override
    {
        InMemoryVectorStore::load_json(snapshot);
        if (options_.auto_flush)
            flush();
    }

    void flush() const
    {
        // Acquire flush_mutex_ BEFORE mutex_ so concurrent writers serialize disk swaps
        // without holding mutex_ across filesystem I/O.
        std::lock_guard<std::mutex> flush_lock(flush_mutex_);
        std::string payload;
        {
            std::lock_guard<std::mutex> data_lock(mutex_);
            payload = detail::safe_json_dump(snapshot_json_locked());
        }

        const std::filesystem::path parent = options_.path.parent_path();
        if (!parent.empty())
        {
            std::error_code ec;
            std::filesystem::create_directories(parent, ec);
            if (ec)
            {
                throw std::runtime_error(
                    "failed to create directory for memory store: " + ec.message());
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
                    "failed to create temp memory file: " + std::string(std::strerror(errno)));
            }
        }
        if (fd < 0)
            throw std::runtime_error("failed to create unique temp memory file");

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
                    "failed writing memory file: " + std::string(std::strerror(err)));
            }
            written += static_cast<std::size_t>(n);
        }
        if (::close(fd) != 0)
        {
            const int err = errno;
            std::error_code rm_ec;
            std::filesystem::remove(tmp_path, rm_ec);
            throw std::runtime_error(
                "failed closing temp memory file: " + std::string(std::strerror(err)));
        }
#else
        const std::filesystem::path tmp_path = make_tmp_path();
        {
            std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
            if (!out)
                throw std::runtime_error("failed to open temp memory file: " + tmp_path.string());
            out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
            out.flush();
            if (!out.good())
            {
                out.close();
                std::error_code rm_ec;
                std::filesystem::remove(tmp_path, rm_ec);
                throw std::runtime_error("failed writing memory file: " + tmp_path.string());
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
                "failed to replace memory file: " + rename_ec.message());
        }
    }

    const std::filesystem::path &path() const { return options_.path; }

private:
    void load_from_disk()
    {
        std::error_code size_ec;
        const std::uintmax_t file_bytes = std::filesystem::file_size(options_.path, size_ec);
        if (size_ec)
        {
            throw std::runtime_error(
                "failed to stat memory file: " + size_ec.message());
        }
        if (options_.max_file_bytes > 0 &&
            file_bytes > static_cast<std::uintmax_t>(options_.max_file_bytes))
        {
            throw std::runtime_error("memory file exceeds max_file_bytes limit");
        }

        std::ifstream in(options_.path, std::ios::binary);
        if (!in)
            throw std::runtime_error("failed to open memory file: " + options_.path.string());

        std::string contents(static_cast<std::size_t>(file_bytes), '\0');
        if (file_bytes > 0 &&
            !in.read(&contents[0], static_cast<std::streamsize>(file_bytes)))
        {
            throw std::runtime_error("failed to read memory file: " + options_.path.string());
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
                std::string("corrupted JSON memory store: ") + e.what());
        }
        InMemoryVectorStore::load_json(parsed);
    }

    JsonFileMemoryStoreOptions options_;
    mutable std::mutex flush_mutex_;
    mutable std::atomic<std::uint64_t> tmp_seq_{1};
};

} // namespace memory
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MEMORY
