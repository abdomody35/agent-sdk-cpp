#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_EVALS
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_EVALS != 1
#error "CORE_ONLY + ENABLE_EVALS must enable AGENT_SDK_HAS_EVALS"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 0 || AGENT_SDK_HAS_MCP != 0 || AGENT_SDK_HAS_MEMORY != 0 || AGENT_SDK_HAS_REALTIME != 0 || AGENT_SDK_HAS_TELEMETRY != 0 || AGENT_SDK_HAS_DURABLE != 0 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 0
#error "CORE_ONLY + ENABLE_EVALS must keep other modules disabled"
#endif

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_EVALS works standalone")
    {
        agent_sdk::eval::EvalSuite suite("standalone_eval");
        suite.add_metric(std::make_shared<agent_sdk::eval::ContainsMetric>());
        suite.add_case({"c1", "u", "p", "needle", {}, false, nlohmann::json::object()});
        const auto rep = suite.run([](const agent_sdk::eval::EvalCase &)
        {
            agent_sdk::AgentResult r;
            r.text = "Found NEEDLE inside response";
            return r;
        });
        CHECK(rep.passed_cases == 1);
    }
}
