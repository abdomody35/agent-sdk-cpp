/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "agent_sdk/types.hpp"

namespace agent_sdk
{
namespace detail
{

enum class WireDialect
{
    Ollama,
    OpenAiCompatible,
    OpenAiResponses,
    Anthropic,
    Gemini,
    AzureOpenAi,
    Bedrock,
    VertexAi,
    Cohere,
    Custom
};

struct ProviderSpec
{
    LlmProvider provider;
    const char *canonical_name;
    WireDialect dialect;
    const char *default_base_url;
    const char *env_api_key;
    const char *fallback_env_api_key;
    bool include_stream_usage;
    bool normalize_mistral_tool_ids;
};

inline const ProviderSpec &provider_spec(LlmProvider provider)
{
    static constexpr ProviderSpec kSpecs[] = {
        {LlmProvider::OLLAMA, "ollama", WireDialect::Ollama,
         "http://localhost:11434", "", "", false, false},
        {LlmProvider::OPENROUTER, "openrouter", WireDialect::OpenAiCompatible,
         "https://openrouter.ai/api/v1", "OPENROUTER_API_KEY", "", true, false},
        {LlmProvider::OPENAI_COMPATIBLE, "openai_compatible", WireDialect::OpenAiCompatible,
         "", "OPENAI_API_KEY", "", false, false},
        {LlmProvider::ANTHROPIC, "anthropic", WireDialect::Anthropic,
         "https://api.anthropic.com", "ANTHROPIC_API_KEY", "", false, false},
        {LlmProvider::OPENAI, "openai", WireDialect::OpenAiCompatible,
         "https://api.openai.com/v1", "OPENAI_API_KEY", "", true, false},
        {LlmProvider::OPENAI_RESPONSES, "openai_responses", WireDialect::OpenAiResponses,
         "https://api.openai.com/v1", "OPENAI_API_KEY", "", false, false},
        {LlmProvider::GEMINI, "gemini", WireDialect::Gemini,
         "https://generativelanguage.googleapis.com/v1beta", "GEMINI_API_KEY", "GOOGLE_API_KEY", false, false},
        {LlmProvider::AZURE_OPENAI, "azure_openai", WireDialect::AzureOpenAi,
         "", "AZURE_OPENAI_API_KEY", "", true, false},
        {LlmProvider::BEDROCK, "bedrock", WireDialect::Bedrock,
         "", "AWS_BEARER_TOKEN_BEDROCK", "", false, false},
        {LlmProvider::VERTEX_AI, "vertex_ai", WireDialect::VertexAi,
         "", "GOOGLE_CLOUD_ACCESS_TOKEN", "VERTEX_AI_ACCESS_TOKEN", false, false},
        {LlmProvider::COHERE, "cohere", WireDialect::Cohere,
         "https://api.cohere.com/v2", "COHERE_API_KEY", "", false, false},
        {LlmProvider::DEEPSEEK, "deepseek", WireDialect::OpenAiCompatible,
         "https://api.deepseek.com/v1", "DEEPSEEK_API_KEY", "", true, false},
        {LlmProvider::GROQ, "groq", WireDialect::OpenAiCompatible,
         "https://api.groq.com/openai/v1", "GROQ_API_KEY", "", true, false},
        {LlmProvider::XAI, "xai", WireDialect::OpenAiCompatible,
         "https://api.x.ai/v1", "XAI_API_KEY", "GROK_API_KEY", true, false},
        {LlmProvider::MISTRAL, "mistral", WireDialect::OpenAiCompatible,
         "https://api.mistral.ai/v1", "MISTRAL_API_KEY", "", false, true},
        {LlmProvider::TOGETHER, "together", WireDialect::OpenAiCompatible,
         "https://api.together.ai/v1", "TOGETHER_API_KEY", "TOGETHERAI_API_KEY", true, false},
        {LlmProvider::FIREWORKS, "fireworks", WireDialect::OpenAiCompatible,
         "https://api.fireworks.ai/inference/v1", "FIREWORKS_API_KEY", "", true, false},
        {LlmProvider::CEREBRAS, "cerebras", WireDialect::OpenAiCompatible,
         "https://api.cerebras.ai/v1", "CEREBRAS_API_KEY", "", true, false},
        {LlmProvider::PERPLEXITY, "perplexity", WireDialect::OpenAiCompatible,
         "https://api.perplexity.ai", "PERPLEXITY_API_KEY", "", true, false},
        {LlmProvider::NVIDIA, "nvidia", WireDialect::OpenAiCompatible,
         "https://integrate.api.nvidia.com/v1", "NVIDIA_API_KEY", "", true, false},
        {LlmProvider::SAMBANOVA, "sambanova", WireDialect::OpenAiCompatible,
         "https://api.sambanova.ai/v1", "SAMBANOVA_API_KEY", "", true, false},
        {LlmProvider::GITHUB_MODELS, "github_models", WireDialect::OpenAiCompatible,
         "https://models.github.ai/inference", "GITHUB_TOKEN", "", true, false},
        {LlmProvider::MOONSHOT, "moonshot", WireDialect::OpenAiCompatible,
         "https://api.moonshot.ai/v1", "MOONSHOT_API_KEY", "", true, false},
        {LlmProvider::DASHSCOPE, "dashscope", WireDialect::OpenAiCompatible,
         "https://dashscope-intl.aliyuncs.com/compatible-mode/v1", "DASHSCOPE_API_KEY", "", true, false},
        {LlmProvider::LM_STUDIO, "lm_studio", WireDialect::OpenAiCompatible,
         "http://localhost:1234/v1", "LM_STUDIO_API_KEY", "", false, false},
        {LlmProvider::LLAMA_CPP, "llama_cpp", WireDialect::OpenAiCompatible,
         "http://localhost:8080/v1", "LLAMA_API_KEY", "", false, false},
        {LlmProvider::VLLM, "vllm", WireDialect::OpenAiCompatible,
         "http://localhost:8000/v1", "VLLM_API_KEY", "", false, false},
        {LlmProvider::UNSLOTH, "unsloth", WireDialect::OpenAiCompatible,
         "http://localhost:8888/v1", "UNSLOTH_STUDIO_AUTH_TOKEN", "UNSLOTH_API_KEY", true, false},
        {LlmProvider::CUSTOM, "custom", WireDialect::Custom,
         "", "", "", false, false},
    };

    for (const auto &spec : kSpecs)
    {
        if (spec.provider == provider)
            return spec;
    }

    throw std::invalid_argument("unsupported LLM provider");
}

inline std::string read_env_or(const char *primary, const char *fallback = nullptr)
{
    if (primary != nullptr && primary[0] != '\0')
    {
        if (const char *value = std::getenv(primary))
        {
            if (value[0] != '\0')
                return std::string(value);
        }
    }
    if (fallback != nullptr && fallback[0] != '\0')
    {
        if (const char *value = std::getenv(fallback))
        {
            if (value[0] != '\0')
                return std::string(value);
        }
    }
    return {};
}

inline std::string default_base_url(LlmProvider provider)
{
    return provider_spec(provider).default_base_url;
}

inline std::string env_api_key(LlmProvider provider)
{
    const ProviderSpec &spec = provider_spec(provider);
    return read_env_or(spec.env_api_key, spec.fallback_env_api_key);
}

inline LlmProvider parse_provider(const std::string &value)
{
    std::string normalized;
    normalized.reserve(value.size());
    for (const char c : value)
    {
        if (c == '-' || c == '.' || c == ' ')
            normalized.push_back('_');
        else
            normalized.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }

    struct ProviderAlias
    {
        const char *name;
        LlmProvider provider;
    };

    static constexpr ProviderAlias kAliases[] = {
        {"ollama", LlmProvider::OLLAMA},
        {"openrouter", LlmProvider::OPENROUTER},
        {"openai_compatible", LlmProvider::OPENAI_COMPATIBLE},
        {"anthropic", LlmProvider::ANTHROPIC},
        {"claude", LlmProvider::ANTHROPIC},
        {"openai", LlmProvider::OPENAI},
        {"openai_responses", LlmProvider::OPENAI_RESPONSES},
        {"responses", LlmProvider::OPENAI_RESPONSES},
        {"gemini", LlmProvider::GEMINI},
        {"google", LlmProvider::GEMINI},
        {"google_gemini", LlmProvider::GEMINI},
        {"azure_openai", LlmProvider::AZURE_OPENAI},
        {"azure", LlmProvider::AZURE_OPENAI},
        {"bedrock", LlmProvider::BEDROCK},
        {"aws_bedrock", LlmProvider::BEDROCK},
        {"vertex_ai", LlmProvider::VERTEX_AI},
        {"vertex", LlmProvider::VERTEX_AI},
        {"google_vertex", LlmProvider::VERTEX_AI},
        {"cohere", LlmProvider::COHERE},
        {"deepseek", LlmProvider::DEEPSEEK},
        {"groq", LlmProvider::GROQ},
        {"xai", LlmProvider::XAI},
        {"grok", LlmProvider::XAI},
        {"mistral", LlmProvider::MISTRAL},
        {"mistral_ai", LlmProvider::MISTRAL},
        {"together", LlmProvider::TOGETHER},
        {"together_ai", LlmProvider::TOGETHER},
        {"fireworks", LlmProvider::FIREWORKS},
        {"fireworks_ai", LlmProvider::FIREWORKS},
        {"cerebras", LlmProvider::CEREBRAS},
        {"perplexity", LlmProvider::PERPLEXITY},
        {"nvidia", LlmProvider::NVIDIA},
        {"nvidia_nim", LlmProvider::NVIDIA},
        {"nim", LlmProvider::NVIDIA},
        {"sambanova", LlmProvider::SAMBANOVA},
        {"github_models", LlmProvider::GITHUB_MODELS},
        {"github", LlmProvider::GITHUB_MODELS},
        {"moonshot", LlmProvider::MOONSHOT},
        {"kimi", LlmProvider::MOONSHOT},
        {"dashscope", LlmProvider::DASHSCOPE},
        {"qwen", LlmProvider::DASHSCOPE},
        {"lm_studio", LlmProvider::LM_STUDIO},
        {"lmstudio", LlmProvider::LM_STUDIO},
        {"llama_cpp", LlmProvider::LLAMA_CPP},
        {"llamacpp", LlmProvider::LLAMA_CPP},
        {"vllm", LlmProvider::VLLM},
        {"unsloth", LlmProvider::UNSLOTH},
        {"unsloth_studio", LlmProvider::UNSLOTH},
    };

    for (const auto &entry : kAliases)
    {
        if (normalized == entry.name)
            return entry.provider;
    }

    throw std::invalid_argument("unknown provider '" + value + "'");
}

} // namespace detail
} // namespace agent_sdk
