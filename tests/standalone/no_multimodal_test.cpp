#define AGENT_SDK_NO_MULTIMODAL
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_MULTIMODAL != 0
#error "AGENT_SDK_NO_MULTIMODAL must disable AGENT_SDK_HAS_MULTIMODAL"
#endif

#if AGENT_SDK_HAS_MCP != 1 || AGENT_SDK_HAS_MEMORY != 1 || AGENT_SDK_HAS_REALTIME != 1 || AGENT_SDK_HAS_TELEMETRY != 1 || AGENT_SDK_HAS_EVALS != 1 || AGENT_SDK_HAS_DURABLE != 1 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 1
#error "AGENT_SDK_NO_MULTIMODAL must keep other modules enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_MULTIMODAL keeps MCP client and server operational")
    {
        agent_sdk::mcp::McpServer server;
        server.add_tool(agent_sdk::makeTool(
            "ping_echo", "Echo",
            agent_sdk::make_schema({{"v", {{"type", "string"}}}}, {"v"}),
            [](const nlohmann::json &args) { return nlohmann::json{{"v", args.value("v", "")}}; }));

        auto client = agent_sdk::mcp::McpClient::in_process(
            [&server](const nlohmann::json &msg) { return server.handle_message(msg); });
        REQUIRE(client->connect().ok);
        const auto res = client->call_tool("ping_echo", {{"v", "ok"}});
        REQUIRE(res.ok);
        CHECK(res.value.structured_content["v"] == "ok");
    }
}
