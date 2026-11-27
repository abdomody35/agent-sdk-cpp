/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/provider_utils.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/provider.hpp"
#include "agent_sdk/providers/anthropic.hpp"
#include "agent_sdk/providers/gemini.hpp"

namespace agent_sdk
{
namespace detail
{

inline bool vertex_is_claude_model(const std::string &model, const std::string &base_url)
{
    std::string lower_model = to_lower_ascii(model);
    constexpr const char *kPublishersPrefix = "publishers/anthropic/models/";
    if (lower_model.rfind(kPublishersPrefix, 0) == 0)
        lower_model = lower_model.substr(28);
    else if (lower_model.rfind("models/", 0) == 0)
        lower_model = lower_model.substr(7);

    return lower_model.rfind("claude", 0) == 0 ||
           base_url.find("/publishers/anthropic/") != std::string::npos ||
           base_url.find(":streamRawPredict") != std::string::npos;
}

inline std::string vertex_ai_endpoint(const std::string &base_url,
                                      const std::string &model,
                                      const std::string &gcp_project,
                                      const std::string &gcp_location)
{
    const std::string location = gcp_location.empty() ? std::string("us-central1") : gcp_location;
    const bool is_claude = vertex_is_claude_model(model, base_url);
    const std::string clean_model = strip_models_prefix(model);
    const std::string suffix =
        is_claude
            ? ("publishers/anthropic/models/" + url_encode_path_segment(clean_model) +
               ":streamRawPredict")
            : ("publishers/google/models/" + url_encode_path_segment(clean_model) +
               ":streamGenerateContent");

    auto ensure_alt_sse = [&](std::string &query)
    {
        if (!is_claude && !has_query_param(query, "alt"))
            query += (query.empty() ? "?alt=sse" : "&alt=sse");
    };

    if (base_url.empty())
    {
        const std::string host =
            (location == "global")
                ? std::string("https://aiplatform.googleapis.com")
                : ("https://" + location + "-aiplatform.googleapis.com");
        const std::string path =
            "/v1/projects/" + url_encode(gcp_project) +
            "/locations/" + url_encode(location) + "/" + suffix;
        std::string query;
        ensure_alt_sse(query);
        return host + path + query;
    }

    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);

    if (base.find(":streamGenerateContent") != std::string::npos ||
        base.find(":generateContent") != std::string::npos ||
        base.find(":streamRawPredict") != std::string::npos)
    {
        ensure_alt_sse(query);
        return base + query;
    }

    std::string full_url;
    if (!gcp_project.empty() && base.find("/projects/") == std::string::npos)
    {
        const bool has_version =
            (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0) ||
            (base.size() >= 8 && base.compare(base.size() - 8, 8, "/v1beta1") == 0);
        const std::string prefix = has_version ? std::string{} : std::string("v1/");
        full_url = join_url(
            base,
            prefix + "projects/" + url_encode(gcp_project) +
                "/locations/" + url_encode(location) + "/" + suffix);
    }
    else
    {
        full_url = join_url(base, suffix);
    }

    ensure_alt_sse(query);
    return full_url + query;
}

class VertexAiAdapter : public ProviderAdapter
{
public:
    VertexAiAdapter(std::string model,
                    std::string api_key,
                    std::string base_url,
                    std::string gcp_project = {},
                    std::string gcp_location = {})
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          gcp_project_(std::move(gcp_project)),
          gcp_location_(std::move(gcp_location))
    {
    }

    LlmProvider kind() const override { return LlmProvider::VERTEX_AI; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = vertex_ai_endpoint(base_url_, model_, gcp_project_, gcp_location_);

        if (vertex_is_claude_model(model_, base_url_))
        {
            nlohmann::json body = anthropic_build_request_body(
                model_, messages, tool_schemas, options, run_options, false);
            if (!body.contains("anthropic_version"))
                body["anthropic_version"] = "vertex-2023-10-16";
            request.body = std::move(body);
        }
        else
        {
            request.body = gemini_build_body(messages, tool_schemas, options, run_options, false);
        }

        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["Authorization"] = "Bearer " + api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        if (vertex_is_claude_model(model_, base_url_))
            return std::make_unique<AnthropicStreamDecoder>(callbacks);
        return std::make_unique<GeminiStreamDecoder>(callbacks);
    }

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    std::string gcp_project_;
    std::string gcp_location_;
};

} // namespace detail
} // namespace agent_sdk
