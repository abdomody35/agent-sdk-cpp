/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "agent_sdk/options.hpp"
#include "agent_sdk/providers/anthropic.hpp"
#include "agent_sdk/providers/azure_openai.hpp"
#include "agent_sdk/providers/bedrock.hpp"
#include "agent_sdk/providers/cohere.hpp"
#include "agent_sdk/providers/gemini.hpp"
#include "agent_sdk/providers/ollama.hpp"
#include "agent_sdk/providers/openai_compatible.hpp"
#include "agent_sdk/providers/openai_responses.hpp"
#include "agent_sdk/providers/registry.hpp"
#include "agent_sdk/providers/vertex_ai.hpp"

namespace agent_sdk
{
namespace detail
{

inline std::unique_ptr<ProviderAdapter> make_provider(LlmProvider provider,
                                                      std::string model,
                                                      std::string api_key,
                                                      const AgentOptions &options)
{
    const ProviderSpec &spec = provider_spec(provider);
    std::string base_url =
        options.base_url.empty() ? std::string(spec.default_base_url) : options.base_url;

    switch (spec.dialect)
    {
    case WireDialect::Ollama:
        return std::make_unique<OllamaAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::OpenAiCompatible:
    {
        if (base_url.empty())
        {
            throw std::invalid_argument(
                "OPENAI_COMPATIBLE requires a base_url (for example "
                "'http://127.0.0.1:8888/v1')");
        }
        OpenAiAdapterOptions adapter_options;
        adapter_options.include_stream_usage = spec.include_stream_usage;
        adapter_options.normalize_mistral_tool_ids = spec.normalize_mistral_tool_ids;
        return std::make_unique<OpenAiCompatibleAdapter>(
            provider, std::move(model), std::move(api_key), std::move(base_url), adapter_options);
    }

    case WireDialect::OpenAiResponses:
        return std::make_unique<OpenAiResponsesAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::Anthropic:
        return std::make_unique<AnthropicAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::Gemini:
        return std::make_unique<GeminiAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::AzureOpenAi:
        if (base_url.empty())
        {
            throw std::invalid_argument(
                "AZURE_OPENAI requires a base_url (for example "
                "'https://<resource>.openai.azure.com')");
        }
        return std::make_unique<AzureOpenAiAdapter>(
            std::move(model), std::move(api_key), std::move(base_url),
            options.cloud.azure_api_version);

    case WireDialect::Bedrock:
        return std::make_unique<BedrockAdapter>(
            std::move(model), std::move(api_key), std::move(base_url),
            options.cloud.aws_region);

    case WireDialect::VertexAi:
        if (base_url.empty() && options.cloud.gcp_project.empty())
        {
            throw std::invalid_argument(
                "VERTEX_AI requires either base_url or cloud.gcp_project");
        }
        return std::make_unique<VertexAiAdapter>(
            std::move(model), std::move(api_key), std::move(base_url),
            options.cloud.gcp_project, options.cloud.gcp_location);

    case WireDialect::Cohere:
        return std::make_unique<CohereAdapter>(
            std::move(model), std::move(api_key), std::move(base_url));

    case WireDialect::Custom:
        throw std::invalid_argument(
            "CUSTOM provider requires a user-supplied ProviderAdapter "
            "(use Agent::Builder::adapter or the adapter constructor)");
    }

    throw std::invalid_argument("unsupported LLM provider");
}

inline std::unique_ptr<ProviderAdapter> make_provider(LlmProvider provider,
                                                      std::string model,
                                                      std::string api_key,
                                                      std::string base_url)
{
    AgentOptions options;
    options.base_url = std::move(base_url);
    return make_provider(provider, std::move(model), std::move(api_key), options);
}

} // namespace detail
} // namespace agent_sdk
