#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_MEMORY
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_MEMORY != 1
#error "CORE_ONLY + ENABLE_MEMORY must enable AGENT_SDK_HAS_MEMORY"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 0 || AGENT_SDK_HAS_MCP != 0 || AGENT_SDK_HAS_REALTIME != 0 || AGENT_SDK_HAS_TELEMETRY != 0 || AGENT_SDK_HAS_EVALS != 0 || AGENT_SDK_HAS_DURABLE != 0
#error "CORE_ONLY + ENABLE_MEMORY must keep multimodal, MCP, realtime, telemetry, evals, and durable disabled"
#endif

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_MEMORY works standalone")
    {
        auto manager = std::make_shared<agent_sdk::memory::MemoryManager>();
        manager->remember("Standalone memory entry", "u1");
        const auto hits = manager->recall("Standalone memory", "u1");
        REQUIRE(hits.size() == 1);
        CHECK(hits[0].item.content == "Standalone memory entry");
    }
}
