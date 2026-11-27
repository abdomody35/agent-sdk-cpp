#include "doctest.h"

#include <atomic>
#include <string>

#include <nlohmann/json.hpp>

#include "agent_sdk/agent_sdk.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

TEST_SUITE("azure-openai contract")
{
    TEST_CASE("deployment URL, api-key auth, and stream_options.include_usage are sent")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200,
                                   openai_text_stream(
                                       "azure ok",
                                       "stop",
                                       {{"prompt_tokens", 5},
                                        {"completion_tokens", 3},
                                        {"total_tokens", 8}})));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url());
        options.cloud.azure_api_version = "2024-12-01-preview";
        auto agent = make_azure_agent(server.base_url(), {}, options);

        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "azure ok");
        REQUIRE(result.usage.has_value());
        CHECK(result.usage->total_tokens == 8);

        const auto request = server.request(0);
        CHECK(request.target ==
              "/openai/deployments/gpt-4o-deployment/chat/completions?api-version=2024-12-01-preview");
        CHECK(request.header("api-key") == "test-azure-key");
        CHECK(request.header("authorization").empty());

        const auto body = nlohmann::json::parse(request.body);
        CHECK(body["stream_options"]["include_usage"] == true);
    }

    TEST_CASE("supports Entra ID Bearer override and Foundry v1 endpoints")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               connection.write(http_response(
                                   200, openai_text_stream("foundry ok")));
                           });
        server.start();

        AgentOptions options = fast_options(server.base_url() + "/openai/v1");
        options.extra_headers["Authorization"] = "Bearer entra-oauth-token";
        auto agent = make_azure_agent(server.base_url() + "/openai/v1", {}, options, "");

        const AgentResult result = agent.run("user", "hi");
        CHECK(result.ok());
        CHECK(result.text == "foundry ok");

        const auto request = server.request(0);
        CHECK(request.target == "/openai/v1/chat/completions");
        CHECK(request.header("api-key").empty());
        CHECK(request.header("authorization") == "Bearer entra-oauth-token");
    }

    TEST_CASE("tool calls, terminal tools, retries, and api-key redaction work")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               if (calls.fetch_add(1) == 0)
                               {
                                   connection.write(http_response(
                                       401, R"({"error":{"message":"invalid api-key=test-azure-key"}})",
                                       "application/json"));
                                   return;
                               }
                               connection.write(http_response(
                                   200,
                                   openai_tool_stream(
                                       "write_file",
                                       R"({"path":"out.txt","content":"done"})")));
                           });
        server.start();

        {
            auto agent = make_azure_agent(server.base_url());
            const AgentResult err = agent.run("user", "fail");
            CHECK_FALSE(err.ok());
            REQUIRE(err.error.has_value());
            CHECK(err.error->code == ErrorCode::AuthError);
            CHECK(err.error->detail.find("test-azure-key") == std::string::npos);
        }

        {
            AgentOptions options = fast_options(server.base_url());
            options.model.tool_choice = "write_file";
            auto agent = make_azure_agent(server.base_url(), {terminal_write_tool()}, options);
            const AgentResult ok = agent.run("user", "write");
            CHECK(ok.ok());
            CHECK(ok.stop_reason == StopReason::TerminalTool);

            const auto body = nlohmann::json::parse(server.request(1).body);
            CHECK(body["tool_choice"] ==
                  nlohmann::json{{"type", "function"}, {"function", {{"name", "write_file"}}}});
        }
    }
}
