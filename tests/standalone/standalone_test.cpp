// Verifies the standalone single-file header is self-contained: this target is
// compiled without the modular include/ or third_party/ include paths.
#include "agent_sdk_standalone.hpp"

#include "doctest.h"
#include "scenario_server.hpp"

#include <atomic>
#include <chrono>
#include <string>

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("standalone distribution")
{
    TEST_CASE("marker macros are defined")
    {
#ifdef AGENT_SDK_STANDALONE
        CHECK(true);
#else
        CHECK(false);
#endif
#ifdef AGENT_SDK_AMALGAMATED
        CHECK(true);
#else
        CHECK(false);
#endif
        CHECK(std::string(AGENT_SDK_VERSION_STRING) == "1.0.0");
    }

    TEST_CASE("API is available and usable without external headers")
    {
        auto tool = makeTool("echo", "Echo", make_schema({{"text", {{"type", "string"}}}}),
                             [](const nlohmann::json &arguments)
                             {
                                 return nlohmann::json{{"ok", true},
                                                       {"echo", arguments.value("text", "")}};
                             });
        AgentOptions options;
        options.base_url = "http://127.0.0.1:9/v1";
        Agent agent(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {tool}, options, "key");
        CHECK(agent.provider() == LlmProvider::OPENAI_COMPATIBLE);
        CHECK(agent.getHistory("u").empty());
    }

    TEST_CASE("embedded HTTP transport performs a real request")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const std::string body =
                                   "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"standalone\"},"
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
        CHECK(result.text == "standalone");
        CHECK(server.request_count() == 1);
    }
}
