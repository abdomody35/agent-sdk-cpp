#define AGENT_SDK_NO_REALTIME
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#include <stdexcept>

#if AGENT_SDK_HAS_REALTIME != 0
#error "AGENT_SDK_NO_REALTIME must disable AGENT_SDK_HAS_REALTIME"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 1 || AGENT_SDK_HAS_MCP != 1 || AGENT_SDK_HAS_MEMORY != 1 || AGENT_SDK_HAS_TELEMETRY != 1 || AGENT_SDK_HAS_EVALS != 1 || AGENT_SDK_HAS_DURABLE != 1 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 1
#error "AGENT_SDK_NO_REALTIME must keep multimodal, MCP, memory, telemetry, evals, durable, and structured_output enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_REALTIME keeps core, multimodal, MCP, and memory functional")
    {
        const auto part = agent_sdk::ContentPart::make_text("ok");
        CHECK(part.is_text());
        agent_sdk::memory::InMemoryVectorStore store;
        CHECK(store.size() == 0);
        agent_sdk::mcp::McpServer server;
        CHECK(server.handle_message({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "ping"}}).has_value());
    }
}
