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
#include "agent_sdk/providers/openai_compatible.hpp"

namespace agent_sdk
{
namespace detail
{

inline void append_query_param(std::string &query,
                               const std::string &key,
                               const std::string &value)
{
    query += (query.empty() ? "?" : "&") + key + "=" + url_encode(value);
}

inline std::string azure_openai_endpoint(const std::string &base_url,
                                         const std::string &model,
                                         const std::string &api_version)
{
    std::string path_part;
    std::string query;
    split_url_query(base_url, path_part, query);
    const std::string base = trim_trailing_slash(path_part);
    const std::string effective_version = api_version.empty() ? std::string("2024-10-21") : api_version;

    auto ensure_api_version = [&]()
    {
        if (!has_query_param(query, "api-version"))
            append_query_param(query, "api-version", effective_version);
    };

    if (base.size() >= 17 && base.compare(base.size() - 17, 17, "/chat/completions") == 0)
    {
        if (!api_version.empty() || base.find("/openai/deployments/") != std::string::npos)
            ensure_api_version();
        return base + query;
    }

    if (base.find("/openai/deployments/") != std::string::npos)
    {
        ensure_api_version();
        return join_url(base, "chat/completions") + query;
    }

    if (base.size() >= 3 && base.compare(base.size() - 3, 3, "/v1") == 0)
    {
        if (!api_version.empty())
            ensure_api_version();
        return join_url(base, "chat/completions") + query;
    }

    ensure_api_version();
    return join_url(base, "openai/deployments/" + url_encode(model) + "/chat/completions") + query;
}

class AzureOpenAiAdapter : public ProviderAdapter
{
public:
    AzureOpenAiAdapter(std::string model,
                       std::string api_key,
                       std::string base_url,
                       std::string api_version = {})
        : model_(std::move(model)),
          api_key_(std::move(api_key)),
          base_url_(std::move(base_url)),
          api_version_(std::move(api_version))
    {
    }

    LlmProvider kind() const override { return LlmProvider::AZURE_OPENAI; }

    ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                  const nlohmann::json &tool_schemas,
                                  const AgentOptions &options,
                                  const RunOptions &run_options) const override
    {
        ProviderRequest request;
        request.url = azure_openai_endpoint(base_url_, model_, api_version_);

        nlohmann::json sanitized_messages = prepare_openai_chat_messages(messages);

        nlohmann::json body = nlohmann::json::object();
        body["model"] = model_;
        body["messages"] = std::move(sanitized_messages);
        body["stream"] = true;
        body["stream_options"] = {{"include_usage", true}};

        if (!tool_schemas.empty() || options.include_tools_when_empty)
            body["tools"] = tool_schemas;

        apply_model_settings(body, options.model);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (options.model.response_format &&
            options.model.response_format->kind != structured::ResponseFormatKind::Text)
        {
            body["response_format"] = openai_response_format_json(*options.model.response_format);
        }
#endif
        apply_extra_body(body, options.extra_body);
#if AGENT_SDK_HAS_STRUCTURED_OUTPUT
        if (run_options.response_format)
        {
            if (run_options.response_format->kind == structured::ResponseFormatKind::Text)
                body.erase("response_format");
            else
                body["response_format"] = openai_response_format_json(*run_options.response_format);
        }
#endif
        apply_extra_body(body, run_options.extra_body);

        request.body = std::move(body);
        request.headers["Content-Type"] = "application/json";
        if (!api_key_.empty())
            request.headers["api-key"] = api_key_;

        apply_extra_headers(request.headers, options.extra_headers);
        apply_extra_headers(request.headers, run_options.extra_headers);

        return request;
    }

    std::unique_ptr<StreamDecoder> create_decoder(
        const StreamCallbacks &callbacks) const override
    {
        return std::make_unique<OpenAiStreamDecoder>(callbacks);
    }

private:
    std::string model_;
    std::string api_key_;
    std::string base_url_;
    std::string api_version_;
};

} // namespace detail
} // namespace agent_sdk
