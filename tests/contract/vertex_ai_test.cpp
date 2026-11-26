#include "doctest.h"

#include <atomic>
#include <string>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("vertex-ai contract")
{
    TEST_CASE("routes Gemini models through publishers/google with Bearer auth")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &request, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       200,
                                       gemini_tool_stream("echo", {{"text", "vg"}})));
                                   return;
                               }
                               const auto body = nlohmann::json::parse(request.body);
                               REQUIRE(body["contents"].size() == 3);
                               const auto &fc = body["contents"][1]["parts"][0]["functionCall"];
                               const auto &fr = body["contents"][2]["parts"][0]["functionResponse"];
                               CHECK(fc["name"] == "echo");
                               CHECK_FALSE(fc.contains("id"));
                               CHECK(fr["name"] == "echo");
                               CHECK_FALSE(fr.contains("id"));
                               connection.write(http_response(
                                   200, gemini_text_stream("vertex gemini done")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.cloud.gcp_project = "my-project";
        options.cloud.gcp_location = "us-central1";
        auto agent = make_vertex_agent(
            server.base_url(), "gemini-2.5-flash", {echo_tool()}, options);

        const AgentResult result = agent.run("user", "go");
        CHECK(result.ok());
        CHECK(result.text == "vertex gemini done");
        CHECK(calls.load() == 2);

        const auto request = server.request(0);
        CHECK(request.target ==
              "/v1/projects/my-project/locations/us-central1/publishers/google/models/"
              "gemini-2.5-flash:streamGenerateContent?alt=sse");
        CHECK(request.header("authorization") == "Bearer test-vertex-token");
    }

    TEST_CASE("routes Claude models through publishers/anthropic without body model")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, anthropic_text_stream("vertex claude done", 15, 7)));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.cloud.gcp_project = "my-project";
        options.cloud.gcp_location = "us-east5";
        options.model.enable_thinking = true;
        options.model.max_tokens = 2048;

        auto agent = make_vertex_agent(
            server.base_url(), "claude-sonnet-4-5@20250929", {terminal_write_tool()}, options);

        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "vertex claude done");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->total_tokens == 22);

        const auto request = server.request(0);
        CHECK(request.target ==
              "/v1/projects/my-project/locations/us-east5/publishers/anthropic/models/"
              "claude-sonnet-4-5%4020250929:streamRawPredict");
        CHECK(request.header("authorization") == "Bearer test-vertex-token");

        const auto body = nlohmann::json::parse(request.body);
        CHECK_FALSE(body.contains("model"));
        CHECK(body["anthropic_version"] == "vertex-2023-10-16");
        CHECK(body["thinking"]["type"] == "enabled");
    }

    TEST_CASE("terminal tool and endpoint defaults work on Vertex AI")
    {
        CHECK(detail::vertex_ai_endpoint("", "gemini-2.5-flash", "proj", "global") ==
              "https://aiplatform.googleapis.com/v1/projects/proj/locations/global/"
              "publishers/google/models/gemini-2.5-flash:streamGenerateContent?alt=sse");
        CHECK(detail::vertex_ai_endpoint("", "claude-3-7-sonnet", "proj", "") ==
              "https://us-central1-aiplatform.googleapis.com/v1/projects/proj/locations/us-central1/"
              "publishers/anthropic/models/claude-3-7-sonnet:streamRawPredict");

        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   anthropic_tool_stream(
                                       "write_file", R"({"path":"v.txt","content":"ok"})")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.cloud.gcp_project = "p";
        auto agent = make_vertex_agent(
            server.base_url(), "claude-sonnet-4-5", {terminal_write_tool()}, options);
        const AgentResult result = agent.run("user", "write");
        CHECK(result.ok());
        CHECK(result.stop_reason == StopReason::TerminalTool);
        CHECK(server.request_count() == 1);
    }

    TEST_CASE("models/claude-* prefix routes to publishers/anthropic")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, anthropic_text_stream("prefixed claude ok")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.cloud.gcp_project = "my-project";
        options.cloud.gcp_location = "us-east5";
        auto agent = make_vertex_agent(
            server.base_url(), "models/claude-sonnet-4-5@20250929", {}, options);
        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "prefixed claude ok");

        const auto request = server.request(0);
        CHECK(request.target ==
              "/v1/projects/my-project/locations/us-east5/publishers/anthropic/models/"
              "claude-sonnet-4-5%4020250929:streamRawPredict");
    }
}
