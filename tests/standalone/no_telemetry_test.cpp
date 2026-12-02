#define AGENT_SDK_NO_TELEMETRY
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_TELEMETRY != 0
#error "AGENT_SDK_NO_TELEMETRY must disable AGENT_SDK_HAS_TELEMETRY"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 1 || AGENT_SDK_HAS_MCP != 1 || AGENT_SDK_HAS_MEMORY != 1 || AGENT_SDK_HAS_REALTIME != 1 || AGENT_SDK_HAS_EVALS != 1 || AGENT_SDK_HAS_DURABLE != 1 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 1
#error "AGENT_SDK_NO_TELEMETRY must keep other modules enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_TELEMETRY keeps evals and other modules functional")
    {
        agent_sdk::eval::EvalSuite suite("no_tel");
        suite.add_metric(std::make_shared<agent_sdk::eval::ExactMatchMetric>());
        agent_sdk::eval::EvalCase c;
        c.id = "c1";
        c.expected_output = "ok";
        suite.add_case(c);
        const auto rep = suite.run([](const agent_sdk::eval::EvalCase &)
        {
            agent_sdk::AgentResult r;
            r.text = "ok";
            return r;
        });
        CHECK(rep.passed_cases == 1);
    }
}
