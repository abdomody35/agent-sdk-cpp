// Verifies root agent_sdk.hpp compiles when copied without access to include/.
#include "agent_sdk.hpp"

#include "doctest.h"
#include "scenario_server.hpp"

#include <chrono>
#include <string>

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("single header distribution")
{
    TEST_CASE("amalgamated single header defines expected macros")
    {
#ifdef AGENT_SDK_AMALGAMATED
        CHECK(true);
#else
        CHECK(false);
#endif
#ifdef AGENT_SDK_STANDALONE
        CHECK(false);
#else
        CHECK(true);
#endif
        CHECK(std::string(AGENT_SDK_VERSION_STRING) == "1.0.0");
    }

    TEST_CASE("single header executes a request against scenario server")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string body =
                                   "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"single\"},"
                                   "\"finish_reason\":null}]}\n\n"
                                   "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
                                   "data: [DONE]\n\n";
                               connection.write(http_response(200, body));
                           });
        server.start();

        AgentOptions options;
        options.base_url = server.base_url() + "/v1";
        options.http.read_timeout = std::chrono::milliseconds(2000);
        Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {}, options, "key");

        const AgentResult result = agent.run("u", "hi");
        CHECK(result.ok());
        CHECK(result.text == "single");
        CHECK(server.request_count() == 1);
    }
}
