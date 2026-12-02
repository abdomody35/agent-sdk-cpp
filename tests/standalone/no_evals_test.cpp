#define AGENT_SDK_NO_EVALS
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_EVALS != 0
#error "AGENT_SDK_NO_EVALS must disable AGENT_SDK_HAS_EVALS"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 1 || AGENT_SDK_HAS_MCP != 1 || AGENT_SDK_HAS_MEMORY != 1 || AGENT_SDK_HAS_REALTIME != 1 || AGENT_SDK_HAS_TELEMETRY != 1 || AGENT_SDK_HAS_DURABLE != 1 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 1
#error "AGENT_SDK_NO_EVALS must keep other modules enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_EVALS keeps telemetry and other modules functional")
    {
        auto exporter = std::make_shared<agent_sdk::telemetry::InMemorySpanExporter>();
        agent_sdk::telemetry::Tracer tracer(exporter);
        {
            auto s = tracer.start_span("op");
            s.set_attribute("k", "v");
        }
        CHECK(exporter->spans().size() == 1);
    }
}
