#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_TELEMETRY
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_TELEMETRY != 1
#error "CORE_ONLY + ENABLE_TELEMETRY must enable AGENT_SDK_HAS_TELEMETRY"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 0 || AGENT_SDK_HAS_MCP != 0 || AGENT_SDK_HAS_MEMORY != 0 || AGENT_SDK_HAS_REALTIME != 0 || AGENT_SDK_HAS_EVALS != 0 || AGENT_SDK_HAS_DURABLE != 0 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 0
#error "CORE_ONLY + ENABLE_TELEMETRY must keep other modules disabled"
#endif

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_TELEMETRY works standalone")
    {
        auto exporter = std::make_shared<agent_sdk::telemetry::InMemorySpanExporter>();
        agent_sdk::telemetry::Tracer tracer(exporter);
        {
            auto s = tracer.start_span("standalone_span");
            s.set_status(agent_sdk::telemetry::SpanStatusCode::Ok);
        }
        REQUIRE(exporter->spans().size() == 1);
        CHECK(exporter->spans()[0].name == "standalone_span");
    }
}
