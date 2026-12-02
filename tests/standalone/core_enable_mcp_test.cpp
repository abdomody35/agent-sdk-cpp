#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_MCP
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_MULTIMODAL != 0
#error "CORE_ONLY + ENABLE_MCP must keep AGENT_SDK_HAS_MULTIMODAL disabled"
#endif

#if AGENT_SDK_HAS_MCP != 1
#error "CORE_ONLY + ENABLE_MCP must enable AGENT_SDK_HAS_MCP"
#endif

#if AGENT_SDK_HAS_MEMORY != 0 || AGENT_SDK_HAS_REALTIME != 0 || AGENT_SDK_HAS_TELEMETRY != 0 || AGENT_SDK_HAS_EVALS != 0 || AGENT_SDK_HAS_DURABLE != 0 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 0
#error "CORE_ONLY + ENABLE_MCP must keep other modules disabled"
#endif

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_MCP works standalone")
    {
        agent_sdk::mcp::McpServer server;
        server.add_tool(agent_sdk::makeTool(
            "add1", "Add 1",
            agent_sdk::make_schema({{"x", {{"type", "integer"}}}}, {"x"}),
            [](const nlohmann::json &args) { return nlohmann::json{{"y", args.value("x", 0) + 1}}; }));

        auto client = agent_sdk::mcp::McpClient::in_process(
            [&server](const nlohmann::json &msg) { return server.handle_message(msg); });
        REQUIRE(client->connect().ok);
        const auto res = client->call_tool("add1", {{"x", 41}});
        REQUIRE(res.ok);
        CHECK(res.value.structured_content["y"] == 42);
    }
}
