#define AGENT_SDK_NO_STRUCTURED_OUTPUT
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#include <stdexcept>

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT != 0
#error "AGENT_SDK_NO_STRUCTURED_OUTPUT must disable AGENT_SDK_HAS_STRUCTURED_OUTPUT"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 1 || AGENT_SDK_HAS_MCP != 1 || AGENT_SDK_HAS_MEMORY != 1 || AGENT_SDK_HAS_REALTIME != 1 || AGENT_SDK_HAS_TELEMETRY != 1 || AGENT_SDK_HAS_EVALS != 1 || AGENT_SDK_HAS_DURABLE != 1
#error "AGENT_SDK_NO_STRUCTURED_OUTPUT must keep other modules enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_STRUCTURED_OUTPUT keeps durable and core functional and rejects response_format JSON config")
    {
        auto store = std::make_shared<agent_sdk::durable::InMemoryCheckpointStore>();
        agent_sdk::durable::AgentCheckpoint ck;
        ck.thread_id = "no-struct-t1";
        CHECK_FALSE(store->save(ck).empty());

        CHECK_THROWS_AS(
            agent_sdk::Agent(
                nlohmann::json{{"model", "m"},
                               {"response_format", {{"type", "json_object"}}}},
                {}),
            std::invalid_argument);
    }
}
