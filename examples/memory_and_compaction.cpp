/*
 * Memory & Compaction Example - Demonstrates local vector memory, episodic
 * recall/extraction hooks, memory tools, and automatic context compaction.
 */

#include "agent_sdk/agent_sdk.hpp"

#include <iostream>
#include <memory>
#include <vector>

int main()
{
    // 1. Create a persistent or in-memory vector store + local deterministic embedder.
    auto store = std::make_shared<agent_sdk::memory::InMemoryVectorStore>();
    auto embedder = std::make_shared<agent_sdk::memory::HashEmbeddingProvider>(128);

    agent_sdk::memory::MemoryManagerOptions mem_opts;
    mem_opts.auto_retrieve = true;
    mem_opts.auto_extract = true;
    auto memory = std::make_shared<agent_sdk::memory::MemoryManager>(
        store, embedder, mem_opts);

    memory->remember("User prefers concise C++17 answers and dark theme.", "user-1",
                     agent_sdk::memory::MemoryKind::Semantic, 0.9);

    const auto hits = memory->recall("What language version does the user prefer?", "user-1");
    std::cout << "Recalled " << hits.size() << " memory hit(s)\n";

    // 2. Configure automatic context compaction and wire MemoryManager into Agent::Builder.
    agent_sdk::memory::CompactionOptions comp_opts;
    comp_opts.enabled = true;
    comp_opts.strategy = agent_sdk::memory::CompactionStrategy::Hybrid;
    comp_opts.max_context_tokens = 8000;
    comp_opts.preserve_recent_turns = 2;

    agent_sdk::Agent agent =
        agent_sdk::Agent::Builder()
            .provider(agent_sdk::LlmProvider::OLLAMA)
            .model("qwen3")
            .systemPrompt("Use remembered context and available memory tools.")
            .memory(memory, /*register_tools=*/true)
            .compaction(comp_opts)
            .build();

    std::cout << "Configured agent with provider=" << agent_sdk::to_string(agent.provider())
              << " and compaction=" << agent_sdk::memory::to_string(comp_opts.strategy) << '\n';
    return 0;
}
