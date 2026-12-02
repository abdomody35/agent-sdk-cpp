#define AGENT_SDK_CORE_ONLY
#include "agent_sdk_standalone.hpp"

#include "doctest.h"
#include "scenario_server.hpp"

#include <chrono>

#if AGENT_SDK_HAS_MULTIMODAL != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_MULTIMODAL"
#endif

#if AGENT_SDK_HAS_MCP != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_MCP"
#endif

#if AGENT_SDK_HAS_MEMORY != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_MEMORY"
#endif

#if AGENT_SDK_HAS_REALTIME != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_REALTIME"
#endif

#if AGENT_SDK_HAS_TELEMETRY != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_TELEMETRY"
#endif

#if AGENT_SDK_HAS_EVALS != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_EVALS"
#endif

#if AGENT_SDK_HAS_DURABLE != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_DURABLE"
#endif

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT != 0
#error "AGENT_SDK_CORE_ONLY must disable AGENT_SDK_HAS_STRUCTURED_OUTPUT"
#endif

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("core-only standalone build")
{
    TEST_CASE("core-only standalone header compiles and runs a basic text agent")
    {
        ScenarioServer server;
        server.set_handler([](const ScenarioRequest &, RawConnection &conn)
        {
            const std::string body =
                "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"core-ok\"},"
                "\"finish_reason\":null}]}\n\n"
                "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
                "data: [DONE]\n\n";
            conn.write(http_response(200, body));
        });
        server.start();

        AgentOptions opts;
        opts.base_url = server.base_url() + "/v1";
        opts.http.read_timeout = std::chrono::milliseconds(2000);
        Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {}, opts, "key");
        const AgentResult res = agent.run("u", "hi");
        CHECK(res.ok());
        CHECK(res.text == "core-ok");
    }
}
