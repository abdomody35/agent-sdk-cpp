/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MEMORY

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/error.hpp"
#include "agent_sdk/options.hpp"
#include "agent_sdk/transport.hpp"
#include "agent_sdk/types.hpp"

namespace agent_sdk
{
namespace memory
{

namespace detail_memory
{

inline bool checked_float_from_double(double d, float &out)
{
    if (!std::isfinite(d) ||
        std::abs(d) > static_cast<double>(std::numeric_limits<float>::max()))
    {
        return false;
    }
    out = static_cast<float>(d);
    return true;
}

} // namespace detail_memory

inline float dot_product(const std::vector<float> &lhs, const std::vector<float> &rhs)
{
    if (lhs.empty() || lhs.size() != rhs.size())
        return 0.0f;

    double sum = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i)
    {
        if (!std::isfinite(lhs[i]) || !std::isfinite(rhs[i]))
            return 0.0f;
        sum += static_cast<double>(lhs[i]) * static_cast<double>(rhs[i]);
    }
    float out = 0.0f;
    return detail_memory::checked_float_from_double(sum, out) ? out : 0.0f;
}

inline float l2_norm(const std::vector<float> &vec)
{
    double sum = 0.0;
    for (const float v : vec)
    {
        if (!std::isfinite(v))
            return 0.0f;
        sum += static_cast<double>(v) * static_cast<double>(v);
    }
    const double norm = std::sqrt(sum);
    float out = 0.0f;
    return detail_memory::checked_float_from_double(norm, out) ? out : 0.0f;
}

inline float cosine_similarity(const std::vector<float> &lhs, const std::vector<float> &rhs)
{
    if (lhs.empty() || lhs.size() != rhs.size())
        return 0.0f;

    double dot = 0.0;
    double norm_a = 0.0;
    double norm_b = 0.0;
    for (std::size_t i = 0; i < lhs.size(); ++i)
    {
        if (!std::isfinite(lhs[i]) || !std::isfinite(rhs[i]))
            return 0.0f;
        const double a = static_cast<double>(lhs[i]);
        const double b = static_cast<double>(rhs[i]);
        dot += a * b;
        norm_a += a * a;
        norm_b += b * b;
    }

    if (norm_a <= 0.0 || norm_b <= 0.0)
        return 0.0f;

    const double denom = std::sqrt(norm_a) * std::sqrt(norm_b);
    if (denom <= 0.0 || !std::isfinite(denom))
        return 0.0f;

    const double cos_val = dot / denom;
    if (!std::isfinite(cos_val))
        return 0.0f;
    return static_cast<float>(std::clamp(cos_val, -1.0, 1.0));
}

inline std::vector<float> l2_normalize(std::vector<float> vec)
{
    const float norm = l2_norm(vec);
    if (norm <= 0.0f)
    {
        for (float &v : vec)
        {
            if (!std::isfinite(v))
                v = 0.0f;
        }
        return vec;
    }
    for (float &v : vec)
        v = std::isfinite(v) ? (v / norm) : 0.0f;
    return vec;
}

inline std::vector<std::string> tokenize_keywords(const std::string &text)
{
    std::vector<std::string> tokens;
    std::string current;
    for (const unsigned char uc : text)
    {
        if (std::isalnum(uc) || uc >= 0x80U)
        {
            const char ch = uc < 0x80U
                                ? static_cast<char>(std::tolower(uc))
                                : static_cast<char>(uc);
            current.push_back(ch);
        }
        else if (!current.empty())
        {
            tokens.push_back(std::move(current));
            current.clear();
        }
    }
    if (!current.empty())
        tokens.push_back(std::move(current));
    return tokens;
}

inline double keyword_overlap_score(const std::string &query_text, const std::string &doc_text)
{
    const auto q_tokens = tokenize_keywords(query_text);
    const auto d_tokens = tokenize_keywords(doc_text);
    if (q_tokens.empty() || d_tokens.empty())
        return 0.0;

    std::set<std::string> q_set(q_tokens.begin(), q_tokens.end());
    std::set<std::string> d_set(d_tokens.begin(), d_tokens.end());
    std::size_t overlap = 0;
    for (const auto &tok : q_set)
    {
        if (d_set.count(tok) != 0)
            ++overlap;
    }
    return static_cast<double>(overlap) / static_cast<double>(q_set.size());
}

struct EmbeddingResult
{
    bool ok = false;
    std::vector<std::vector<float>> embeddings;
    Usage usage;
    Error error;

    explicit operator bool() const { return ok; }
};

class EmbeddingProvider
{
public:
    virtual ~EmbeddingProvider() = default;

    virtual EmbeddingResult embed(const std::vector<std::string> &texts) = 0;
    virtual std::size_t dimensions() const = 0;

    EmbeddingResult embed_one(const std::string &text)
    {
        return embed(std::vector<std::string>{text});
    }
};

/**
 * Deterministic zero-network local embedding generator using signed FNV-1a
 * feature hashing over lowercased word unigrams and character trigrams.
 */
class HashEmbeddingProvider : public EmbeddingProvider
{
public:
    explicit HashEmbeddingProvider(std::size_t dims = 128) : dims_(dims)
    {
        if (dims_ == 0)
            throw std::invalid_argument("HashEmbeddingProvider dimensions must be positive");
    }

    std::size_t dimensions() const override { return dims_; }

    EmbeddingResult embed(const std::vector<std::string> &texts) override
    {
        EmbeddingResult result;
        result.ok = true;
        result.embeddings.reserve(texts.size());
        for (const auto &text : texts)
            result.embeddings.push_back(embed_text(text));
        return result;
    }

private:
    static std::uint64_t fnv1a_64(const char *data, std::size_t len, std::uint64_t seed)
    {
        std::uint64_t h = 14695981039346656037ULL ^ seed;
        for (std::size_t i = 0; i < len; ++i)
        {
            h ^= static_cast<unsigned char>(data[i]);
            h *= 1099511628211ULL;
        }
        return h;
    }

    std::vector<float> embed_text(const std::string &text) const
    {
        std::vector<float> vec(dims_, 0.0f);
        auto project = [&](const std::string &feature, float weight)
        {
            const std::uint64_t h1 = fnv1a_64(feature.data(), feature.size(), 0x9e3779b97f4a7c15ULL);
            const std::uint64_t h2 = fnv1a_64(feature.data(), feature.size(), 0xc2b2ae3d27d4eb4fULL);
            const std::size_t idx = static_cast<std::size_t>(h1 % dims_);
            const float sign = (h2 & 1ULL) == 0ULL ? 1.0f : -1.0f;
            vec[idx] += sign * weight;
        };

        const auto tokens = tokenize_keywords(text);
        for (const auto &tok : tokens)
        {
            project("w:" + tok, 2.0f);
            if (tok.size() >= 3)
            {
                for (std::size_t i = 0; i + 3 <= tok.size(); ++i)
                    project("g:" + tok.substr(i, 3), 1.0f);
            }
        }

        return l2_normalize(std::move(vec));
    }

    std::size_t dims_ = 128;
};

class FunctionEmbeddingProvider : public EmbeddingProvider
{
public:
    using EmbedFn = std::function<EmbeddingResult(const std::vector<std::string> &)>;

    FunctionEmbeddingProvider(EmbedFn fn, std::size_t dims = 0)
        : fn_(std::move(fn)), dims_(dims)
    {
        if (!fn_)
            throw std::invalid_argument("FunctionEmbeddingProvider callback must not be null");
    }

    EmbeddingResult embed(const std::vector<std::string> &texts) override { return fn_(texts); }
    std::size_t dimensions() const override { return dims_; }

private:
    EmbedFn fn_;
    std::size_t dims_ = 0;
};

namespace detail_memory
{

inline void validate_http_embedding_options(const std::string &provider_name,
                                          const std::string &base_url,
                                          const std::string &model,
                                          const HttpOptions &http,
                                          const std::optional<int> &dims = std::nullopt)
{
    if (base_url.empty())
        throw std::invalid_argument(provider_name + " base_url must not be empty");
    if (model.empty())
        throw std::invalid_argument(provider_name + " model must not be empty");
    if (dims && *dims < 1)
        throw std::invalid_argument(provider_name + " dimensions must be positive");
    if (http.connect_timeout.count() <= 0 || http.connect_timeout.count() > detail::kMaxTimeoutMs)
        throw std::invalid_argument(provider_name + " connect_timeout is out of range");
    if (http.read_timeout.count() <= 0 || http.read_timeout.count() > detail::kMaxTimeoutMs)
        throw std::invalid_argument(provider_name + " read_timeout is out of range");
    if (http.write_timeout.count() <= 0 || http.write_timeout.count() > detail::kMaxTimeoutMs)
        throw std::invalid_argument(provider_name + " write_timeout is out of range");
}

inline Error make_invalid_response(std::string message, std::string detail_msg = {})
{
    Error err;
    err.code = ErrorCode::InvalidResponse;
    err.message = std::move(message);
    if (!detail_msg.empty())
    {
        if (detail_msg.size() > 65536U)
            detail_msg.resize(65536U);
        std::string clean = detail::redact_secrets(detail_msg);
        err.detail = clean.size() <= 4096U
                         ? std::move(clean)
                         : detail::utf8_truncate_prefix(clean, 4096U) + "...";
    }
    return err;
}

inline Error make_http_embedding_error(const HttpResponse &resp, const char *provider_name)
{
    Error err;
    if (!resp.transport_ok)
    {
        err.code = resp.timed_out ? ErrorCode::Timeout : ErrorCode::NetworkError;
        err.message = std::string(provider_name) + " embedding request failed: " +
                      detail::redact_secrets(resp.error);
        err.retryable = true;
        return err;
    }

    err.http_status = resp.status;
    if (resp.status == 401 || resp.status == 403)
    {
        err.code = ErrorCode::AuthError;
    }
    else if (resp.status == 429)
    {
        err.code = ErrorCode::RateLimited;
        err.retryable = true;
    }
    else if (resp.status >= 500)
    {
        err.code = ErrorCode::ServerError;
        err.retryable = true;
    }
    else
    {
        err.code = ErrorCode::HttpError;
    }

    err.message = std::string(provider_name) + " embedding HTTP error (" +
                  std::to_string(resp.status) + ")";
    const std::string bounded =
        resp.body.size() > 65536U ? resp.body.substr(0, 65536U) : resp.body;
    std::string clean_body = detail::redact_secrets(bounded);
    err.detail = clean_body.size() <= 4096U
                     ? std::move(clean_body)
                     : detail::utf8_truncate_prefix(clean_body, 4096U) + "...";
    return err;
}

inline bool parse_float_vector(const nlohmann::json &arr,
                               std::vector<float> &out,
                               std::string &error)
{
    out.clear();
    if (!arr.is_array() || arr.empty())
    {
        error = "embedding vector must be a non-empty array";
        return false;
    }
    out.reserve(arr.size());
    for (const auto &val : arr)
    {
        if (!val.is_number())
        {
            error = "embedding vector contains non-numeric entry";
            return false;
        }
        const double num = val.get<double>();
        float f = 0.0f;
        if (!checked_float_from_double(num, f))
        {
            error = "embedding vector contains non-finite or out-of-range value";
            return false;
        }
        out.push_back(f);
    }
    return true;
}

inline bool validate_batch_dimensions(const std::vector<std::vector<float>> &vectors,
                                      const std::optional<int> &expected_dim,
                                      std::string &error)
{
    if (vectors.empty())
        return true;
    const std::size_t ref_dim =
        expected_dim ? static_cast<std::size_t>(*expected_dim) : vectors.front().size();
    if (ref_dim == 0)
    {
        error = "embedding vector must not be empty";
        return false;
    }
    for (const auto &v : vectors)
    {
        if (v.size() != ref_dim)
        {
            error = "embedding dimension mismatch: expected " + std::to_string(ref_dim) +
                    ", got " + std::to_string(v.size());
            return false;
        }
    }
    return true;
}

inline bool path_ends_with(const std::string &url, const std::string &suffix)
{
    std::string path_part;
    std::string query;
    detail::split_url_query(url, path_part, query);
    const std::string trimmed = detail::trim_trailing_slash(path_part);
    return trimmed.size() >= suffix.size() &&
           trimmed.compare(trimmed.size() - suffix.size(), suffix.size(), suffix) == 0;
}

inline std::string append_endpoint_suffix(const std::string &base_url,
                                          const std::string &suffix,
                                          const std::string &alt_suffix = {})
{
    std::string path_part;
    std::string query;
    detail::split_url_query(base_url, path_part, query);
    const std::string base = detail::trim_trailing_slash(path_part);
    const std::string clean_suffix =
        !suffix.empty() && suffix.front() == '/' ? suffix : ("/" + suffix);
    if (base.size() >= clean_suffix.size() &&
        base.compare(base.size() - clean_suffix.size(), clean_suffix.size(), clean_suffix) == 0)
    {
        return base + query;
    }
    if (!alt_suffix.empty())
    {
        const std::string clean_alt =
            alt_suffix.front() == '/' ? alt_suffix : ("/" + alt_suffix);
        if (base.size() >= clean_alt.size() &&
            base.compare(base.size() - clean_alt.size(), clean_alt.size(), clean_alt) == 0)
        {
            return base + query;
        }
    }
    return detail::join_url(base, clean_suffix.substr(1)) + query;
}

} // namespace detail_memory

struct OpenAiEmbeddingOptions
{
    std::string base_url = "https://api.openai.com/v1";
    std::string model = "text-embedding-3-small";
    std::string api_key;
    std::optional<int> dimensions;
    HttpOptions http;
    std::map<std::string, std::string> extra_headers;
};

class OpenAiEmbeddingProvider : public EmbeddingProvider
{
public:
    explicit OpenAiEmbeddingProvider(OpenAiEmbeddingOptions options,
                                     std::unique_ptr<HttpTransport> http_transport = nullptr)
        : options_(std::move(options)),
          http_(http_transport ? std::move(http_transport) : std::make_unique<HttplibTransport>())
    {
        detail_memory::validate_http_embedding_options(
            "OpenAI", options_.base_url, options_.model, options_.http, options_.dimensions);
        if (!options_.api_key.empty())
            detail::register_secret(options_.api_key);
        detail::register_header_secrets(options_.extra_headers);
    }

    std::size_t dimensions() const override
    {
        return options_.dimensions ? static_cast<std::size_t>(*options_.dimensions) : 0U;
    }

    EmbeddingResult embed(const std::vector<std::string> &texts) override
    {
        EmbeddingResult result;
        if (texts.empty())
        {
            result.ok = true;
            return result;
        }

        HttpRequest req;
        req.method = "POST";
        req.url = detail_memory::append_endpoint_suffix(options_.base_url, "/embeddings");
        req.headers["Content-Type"] = "application/json";
        if (!options_.api_key.empty())
            req.headers["Authorization"] = "Bearer " + options_.api_key;
        for (const auto &kv : options_.extra_headers)
            req.headers[kv.first] = kv.second;

        nlohmann::json body = {
            {"model", options_.model},
            {"input", texts},
            {"encoding_format", "float"}};
        if (options_.dimensions)
            body["dimensions"] = *options_.dimensions;
        req.body = detail::safe_json_dump(body);

        const HttpResponse resp = http_->send(req, options_.http);
        if (!resp.ok())
        {
            result.error = detail_memory::make_http_embedding_error(resp, "OpenAI");
            return result;
        }

        nlohmann::json parsed;
        try
        {
            parsed = nlohmann::json::parse(resp.body);
        }
        catch (const std::exception &e)
        {
            result.error = detail_memory::make_invalid_response("Invalid OpenAI embedding JSON", e.what());
            return result;
        }

        if (!parsed.is_object() || !parsed.contains("data") || !parsed["data"].is_array())
        {
            result.error = detail_memory::make_invalid_response("OpenAI embedding response missing 'data'");
            return result;
        }

        const auto &data = parsed["data"];
        if (data.size() != texts.size())
        {
            result.error = detail_memory::make_invalid_response(
                "OpenAI embedding count mismatch: expected " + std::to_string(texts.size()) +
                ", got " + std::to_string(data.size()));
            return result;
        }

        std::vector<std::vector<float>> ordered(texts.size());
        std::vector<bool> seen(texts.size(), false);
        bool all_have_index = true;
        for (const auto &entry : data)
        {
            if (!entry.is_object() || !entry.contains("index"))
            {
                all_have_index = false;
                break;
            }
        }

        std::size_t pos = 0;
        for (const auto &entry : data)
        {
            if (!entry.is_object() || !entry.contains("embedding"))
            {
                result.error = detail_memory::make_invalid_response("OpenAI embedding entry missing 'embedding'");
                return result;
            }
            std::vector<float> vec;
            std::string vec_err;
            if (!detail_memory::parse_float_vector(entry["embedding"], vec, vec_err))
            {
                result.error = detail_memory::make_invalid_response(std::move(vec_err));
                return result;
            }

            std::size_t idx = pos;
            if (all_have_index)
            {
                const auto &idx_val = entry["index"];
                if (!idx_val.is_number_integer())
                {
                    result.error = detail_memory::make_invalid_response(
                        "OpenAI embedding 'index' must be an integer");
                    return result;
                }
                const auto raw_idx = idx_val.get<std::int64_t>();
                if (raw_idx < 0 || static_cast<std::uint64_t>(raw_idx) >= texts.size())
                {
                    result.error = detail_memory::make_invalid_response(
                        "OpenAI embedding 'index' out of range");
                    return result;
                }
                idx = static_cast<std::size_t>(raw_idx);
                if (seen[idx])
                {
                    result.error = detail_memory::make_invalid_response(
                        "OpenAI embedding response contains duplicate 'index'");
                    return result;
                }
            }
            seen[idx] = true;
            ordered[idx] = std::move(vec);
            ++pos;
        }

        std::string dim_err;
        if (!detail_memory::validate_batch_dimensions(ordered, options_.dimensions, dim_err))
        {
            result.error = detail_memory::make_invalid_response(std::move(dim_err));
            return result;
        }

        result.embeddings = std::move(ordered);

        if (parsed.contains("usage") && parsed["usage"].is_object())
        {
            result.usage.prompt_tokens = detail::json_token_count_or(parsed["usage"], "prompt_tokens");
            result.usage.total_tokens = detail::json_token_count_or(
                parsed["usage"], "total_tokens", result.usage.prompt_tokens);
        }

        result.ok = true;
        return result;
    }

private:
    OpenAiEmbeddingOptions options_;
    std::unique_ptr<HttpTransport> http_;
};

struct OllamaEmbeddingOptions
{
    std::string base_url = "http://localhost:11434";
    std::string model = "nomic-embed-text";
    std::string api_key;
    HttpOptions http;
    std::map<std::string, std::string> extra_headers;
};

class OllamaEmbeddingProvider : public EmbeddingProvider
{
public:
    explicit OllamaEmbeddingProvider(OllamaEmbeddingOptions options,
                                     std::unique_ptr<HttpTransport> http_transport = nullptr)
        : options_(std::move(options)),
          http_(http_transport ? std::move(http_transport) : std::make_unique<HttplibTransport>())
    {
        detail_memory::validate_http_embedding_options(
            "Ollama", options_.base_url, options_.model, options_.http);
        if (!options_.api_key.empty())
            detail::register_secret(options_.api_key);
        detail::register_header_secrets(options_.extra_headers);
    }

    std::size_t dimensions() const override { return 0U; }

    EmbeddingResult embed(const std::vector<std::string> &texts) override
    {
        EmbeddingResult result;
        if (texts.empty())
        {
            result.ok = true;
            return result;
        }

        const std::string target_url = detail_memory::append_endpoint_suffix(
            options_.base_url, "/api/embed", "/api/embeddings");

        if (detail_memory::path_ends_with(target_url, "/api/embeddings"))
        {
            int total_prompt_tokens = 0;
            for (const auto &text : texts)
            {
                HttpRequest req;
                req.method = "POST";
                req.url = target_url;
                req.headers["Content-Type"] = "application/json";
                if (!options_.api_key.empty())
                    req.headers["Authorization"] = "Bearer " + options_.api_key;
                for (const auto &kv : options_.extra_headers)
                    req.headers[kv.first] = kv.second;
                req.body = detail::safe_json_dump({
                    {"model", options_.model},
                    {"prompt", text}});

                const HttpResponse resp = http_->send(req, options_.http);
                if (!resp.ok())
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_http_embedding_error(resp, "Ollama");
                    return result;
                }

                nlohmann::json parsed;
                try
                {
                    parsed = nlohmann::json::parse(resp.body);
                }
                catch (const std::exception &e)
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_invalid_response(
                        "Invalid Ollama embedding JSON", e.what());
                    return result;
                }

                if (!parsed.is_object() || !parsed.contains("embedding"))
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_invalid_response(
                        "Ollama legacy /api/embeddings response missing 'embedding'");
                    return result;
                }
                std::vector<float> vec;
                std::string vec_err;
                if (!detail_memory::parse_float_vector(parsed["embedding"], vec, vec_err))
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_invalid_response(std::move(vec_err));
                    return result;
                }
                result.embeddings.push_back(std::move(vec));
                const int pt = detail::json_token_count_or(parsed, "prompt_eval_count");
                if (pt > 0)
                    total_prompt_tokens += pt;
            }

            std::string dim_err;
            if (!detail_memory::validate_batch_dimensions(
                    result.embeddings, std::nullopt, dim_err))
            {
                result.embeddings.clear();
                result.error = detail_memory::make_invalid_response(std::move(dim_err));
                return result;
            }
            if (total_prompt_tokens > 0)
            {
                result.usage.prompt_tokens = total_prompt_tokens;
                result.usage.total_tokens = total_prompt_tokens;
            }
            result.ok = true;
            return result;
        }

        HttpRequest req;
        req.method = "POST";
        req.url = target_url;
        req.headers["Content-Type"] = "application/json";
        if (!options_.api_key.empty())
            req.headers["Authorization"] = "Bearer " + options_.api_key;
        for (const auto &kv : options_.extra_headers)
            req.headers[kv.first] = kv.second;

        req.body = detail::safe_json_dump({
            {"model", options_.model},
            {"input", texts}});

        const HttpResponse resp = http_->send(req, options_.http);
        if (!resp.ok())
        {
            result.error = detail_memory::make_http_embedding_error(resp, "Ollama");
            return result;
        }

        nlohmann::json parsed;
        try
        {
            parsed = nlohmann::json::parse(resp.body);
        }
        catch (const std::exception &e)
        {
            result.error = detail_memory::make_invalid_response("Invalid Ollama embedding JSON", e.what());
            return result;
        }

        if (!parsed.is_object())
        {
            result.error = detail_memory::make_invalid_response("Ollama embedding response must be an object");
            return result;
        }

        if (parsed.contains("embeddings") && parsed["embeddings"].is_array())
        {
            for (const auto &arr : parsed["embeddings"])
            {
                std::vector<float> vec;
                std::string vec_err;
                if (!detail_memory::parse_float_vector(arr, vec, vec_err))
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_invalid_response(std::move(vec_err));
                    return result;
                }
                result.embeddings.push_back(std::move(vec));
            }
        }
        else if (texts.size() == 1 && parsed.contains("embedding"))
        {
            std::vector<float> vec;
            std::string vec_err;
            if (!detail_memory::parse_float_vector(parsed["embedding"], vec, vec_err))
            {
                result.embeddings.clear();
                result.error = detail_memory::make_invalid_response(std::move(vec_err));
                return result;
            }
            result.embeddings.push_back(std::move(vec));
        }
        else
        {
            result.error = detail_memory::make_invalid_response("Ollama embedding response missing 'embeddings'");
            return result;
        }

        if (result.embeddings.size() != texts.size())
        {
            result.error = detail_memory::make_invalid_response("Ollama embedding count mismatch");
            result.embeddings.clear();
            return result;
        }

        std::string dim_err;
        if (!detail_memory::validate_batch_dimensions(result.embeddings, std::nullopt, dim_err))
        {
            result.error = detail_memory::make_invalid_response(std::move(dim_err));
            result.embeddings.clear();
            return result;
        }

        const int prompt_tokens = detail::json_token_count_or(parsed, "prompt_eval_count");
        if (prompt_tokens > 0)
        {
            result.usage.prompt_tokens = prompt_tokens;
            result.usage.total_tokens = prompt_tokens;
        }

        result.ok = true;
        return result;
    }

private:
    OllamaEmbeddingOptions options_;
    std::unique_ptr<HttpTransport> http_;
};

struct GeminiEmbeddingOptions
{
    std::string base_url = "https://generativelanguage.googleapis.com/v1beta";
    std::string model = "text-embedding-004";
    std::string api_key;
    std::optional<int> output_dimensionality;
    std::string task_type;
    HttpOptions http;
    std::map<std::string, std::string> extra_headers;
};

class GeminiEmbeddingProvider : public EmbeddingProvider
{
public:
    explicit GeminiEmbeddingProvider(GeminiEmbeddingOptions options,
                                     std::unique_ptr<HttpTransport> http_transport = nullptr)
        : options_(std::move(options)),
          http_(http_transport ? std::move(http_transport) : std::make_unique<HttplibTransport>())
    {
        detail_memory::validate_http_embedding_options(
            "Gemini", options_.base_url, options_.model, options_.http,
            options_.output_dimensionality);
        if (!options_.api_key.empty())
            detail::register_secret(options_.api_key);
        detail::register_header_secrets(options_.extra_headers);
    }

    std::size_t dimensions() const override
    {
        return options_.output_dimensionality
                   ? static_cast<std::size_t>(*options_.output_dimensionality)
                   : 0U;
    }

    EmbeddingResult embed(const std::vector<std::string> &texts) override
    {
        EmbeddingResult result;
        if (texts.empty())
        {
            result.ok = true;
            return result;
        }

        const std::string clean_model =
            options_.model.rfind("models/", 0) == 0 ? options_.model.substr(7) : options_.model;
        const std::string model_resource = "models/" + clean_model;

        std::string path_part;
        std::string query;
        detail::split_url_query(options_.base_url, path_part, query);
        const std::string base = detail::trim_trailing_slash(path_part);
        std::string url = base;
        if (base.find(":batchEmbedContents") == std::string::npos &&
            base.find(":embedContent") == std::string::npos)
        {
            url = detail::join_url(
                base, "models/" + detail::url_encode(clean_model) + ":batchEmbedContents");
        }
        url += query;

        if (detail_memory::path_ends_with(url, ":embedContent"))
        {
            for (const auto &text : texts)
            {
                nlohmann::json item = {
                    {"model", model_resource},
                    {"content", {{"parts", nlohmann::json::array({{{"text", text}}})}}}};
                if (!options_.task_type.empty())
                    item["taskType"] = options_.task_type;
                if (options_.output_dimensionality)
                    item["outputDimensionality"] = *options_.output_dimensionality;

                HttpRequest req;
                req.method = "POST";
                req.url = url;
                req.headers["Content-Type"] = "application/json";
                if (!options_.api_key.empty())
                    req.headers["x-goog-api-key"] = options_.api_key;
                for (const auto &kv : options_.extra_headers)
                    req.headers[kv.first] = kv.second;
                req.body = detail::safe_json_dump(item);

                const HttpResponse resp = http_->send(req, options_.http);
                if (!resp.ok())
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_http_embedding_error(resp, "Gemini");
                    return result;
                }

                nlohmann::json parsed;
                try
                {
                    parsed = nlohmann::json::parse(resp.body);
                }
                catch (const std::exception &e)
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_invalid_response(
                        "Invalid Gemini embedding JSON", e.what());
                    return result;
                }

                if (!parsed.is_object() || !parsed.contains("embedding") ||
                    !parsed["embedding"].is_object() ||
                    !parsed["embedding"].contains("values"))
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_invalid_response(
                        "Gemini :embedContent response missing 'embedding.values'");
                    return result;
                }

                std::vector<float> vec;
                std::string vec_err;
                if (!detail_memory::parse_float_vector(
                        parsed["embedding"]["values"], vec, vec_err))
                {
                    result.embeddings.clear();
                    result.error = detail_memory::make_invalid_response(std::move(vec_err));
                    return result;
                }
                result.embeddings.push_back(std::move(vec));
            }

            std::string dim_err;
            if (!detail_memory::validate_batch_dimensions(
                    result.embeddings, options_.output_dimensionality, dim_err))
            {
                result.embeddings.clear();
                result.error = detail_memory::make_invalid_response(std::move(dim_err));
                return result;
            }
            result.ok = true;
            return result;
        }

        nlohmann::json requests = nlohmann::json::array();
        for (const auto &text : texts)
        {
            nlohmann::json item = {
                {"model", model_resource},
                {"content", {{"parts", nlohmann::json::array({{{"text", text}}})}}}};
            if (!options_.task_type.empty())
                item["taskType"] = options_.task_type;
            if (options_.output_dimensionality)
                item["outputDimensionality"] = *options_.output_dimensionality;
            requests.push_back(std::move(item));
        }

        HttpRequest req;
        req.method = "POST";
        req.url = std::move(url);
        req.headers["Content-Type"] = "application/json";
        if (!options_.api_key.empty())
            req.headers["x-goog-api-key"] = options_.api_key;
        for (const auto &kv : options_.extra_headers)
            req.headers[kv.first] = kv.second;
        req.body = detail::safe_json_dump({{"requests", std::move(requests)}});

        const HttpResponse resp = http_->send(req, options_.http);
        if (!resp.ok())
        {
            result.error = detail_memory::make_http_embedding_error(resp, "Gemini");
            return result;
        }

        nlohmann::json parsed;
        try
        {
            parsed = nlohmann::json::parse(resp.body);
        }
        catch (const std::exception &e)
        {
            result.error = detail_memory::make_invalid_response("Invalid Gemini embedding JSON", e.what());
            return result;
        }

        if (!parsed.is_object() || !parsed.contains("embeddings") ||
            !parsed["embeddings"].is_array())
        {
            result.error = detail_memory::make_invalid_response("Gemini embedding response missing 'embeddings'");
            return result;
        }

        for (const auto &entry : parsed["embeddings"])
        {
            if (!entry.is_object() || !entry.contains("values"))
            {
                result.embeddings.clear();
                result.error = detail_memory::make_invalid_response("Gemini embedding entry missing 'values'");
                return result;
            }
            std::vector<float> vec;
            std::string vec_err;
            if (!detail_memory::parse_float_vector(entry["values"], vec, vec_err))
            {
                result.embeddings.clear();
                result.error = detail_memory::make_invalid_response(std::move(vec_err));
                return result;
            }
            result.embeddings.push_back(std::move(vec));
        }

        if (result.embeddings.size() != texts.size())
        {
            result.error = detail_memory::make_invalid_response("Gemini embedding count mismatch");
            result.embeddings.clear();
            return result;
        }

        std::string dim_err;
        if (!detail_memory::validate_batch_dimensions(
                result.embeddings, options_.output_dimensionality, dim_err))
        {
            result.error = detail_memory::make_invalid_response(std::move(dim_err));
            result.embeddings.clear();
            return result;
        }

        result.ok = true;
        return result;
    }

private:
    GeminiEmbeddingOptions options_;
    std::unique_ptr<HttpTransport> http_;
};

} // namespace memory
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MEMORY
