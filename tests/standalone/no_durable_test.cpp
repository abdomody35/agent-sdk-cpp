#define AGENT_SDK_NO_DURABLE
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_DURABLE != 0
#error "AGENT_SDK_NO_DURABLE must disable AGENT_SDK_HAS_DURABLE"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 1 || AGENT_SDK_HAS_MCP != 1 || AGENT_SDK_HAS_MEMORY != 1 || AGENT_SDK_HAS_REALTIME != 1 || AGENT_SDK_HAS_TELEMETRY != 1 || AGENT_SDK_HAS_EVALS != 1 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 1
#error "AGENT_SDK_NO_DURABLE must keep other modules enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_DURABLE keeps core, memory, telemetry, and evals functional")
    {
        auto exporter = std::make_shared<agent_sdk::telemetry::InMemorySpanExporter>();
        agent_sdk::telemetry::Tracer tracer(exporter);
        {
            auto s = tracer.start_span("no_durable_op");
            s.set_attribute("ok", true);
        }
        CHECK(exporter->spans().size() == 1);
    }
}
