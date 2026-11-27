#define AGENT_SDK_NO_MEMORY
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#include <stdexcept>

#if AGENT_SDK_HAS_MEMORY != 0
#error "AGENT_SDK_NO_MEMORY must disable AGENT_SDK_HAS_MEMORY"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 1 || AGENT_SDK_HAS_MCP != 1 || AGENT_SDK_HAS_REALTIME != 1 || AGENT_SDK_HAS_TELEMETRY != 1 || AGENT_SDK_HAS_EVALS != 1 || AGENT_SDK_HAS_DURABLE != 1
#error "AGENT_SDK_NO_MEMORY must leave multimodal, MCP, realtime, telemetry, evals, and durable enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_MEMORY keeps core, multimodal, and MCP functional")
    {
        const auto part = agent_sdk::ContentPart::make_text("ok");
        CHECK(part.is_text());
        agent_sdk::mcp::McpServer server;
        CHECK(server.handle_message({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "ping"}}).has_value());

        CHECK_THROWS_AS(
            agent_sdk::Agent(
                nlohmann::json{{"provider", "OPENAI"},
                               {"model", "gpt-4o"},
                               {"api_key", "k"},
                               {"compaction", {{"enabled", true}}}},
                {}),
            std::invalid_argument);
    }
}
