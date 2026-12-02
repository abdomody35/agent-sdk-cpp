#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_DURABLE
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_DURABLE != 1
#error "CORE_ONLY + ENABLE_DURABLE must enable AGENT_SDK_HAS_DURABLE"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 0 || AGENT_SDK_HAS_MCP != 0 || AGENT_SDK_HAS_MEMORY != 0 || AGENT_SDK_HAS_REALTIME != 0 || AGENT_SDK_HAS_TELEMETRY != 0 || AGENT_SDK_HAS_EVALS != 0 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 0
#error "CORE_ONLY + ENABLE_DURABLE must keep other modules disabled"
#endif

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_DURABLE works standalone")
    {
        auto store = std::make_shared<agent_sdk::durable::InMemoryCheckpointStore>();
        agent_sdk::durable::AgentCheckpoint ck;
        ck.thread_id = "standalone-durable";
        ck.step_label = "init";
        ck.messages = {{{"role", "user"}, {"content", "hello"}}};
        const std::string id = store->save(ck);
        const auto loaded = store->load(id);
        REQUIRE(loaded.has_value());
        CHECK(loaded->thread_id == "standalone-durable");
    }
}
