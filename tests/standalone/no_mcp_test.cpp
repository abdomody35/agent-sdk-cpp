#define AGENT_SDK_NO_MCP
#include "agent_sdk/agent_sdk.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_MULTIMODAL != 1
#error "AGENT_SDK_NO_MCP must keep AGENT_SDK_HAS_MULTIMODAL enabled"
#endif

#if AGENT_SDK_HAS_MCP != 0
#error "AGENT_SDK_NO_MCP must disable AGENT_SDK_HAS_MCP"
#endif

#if AGENT_SDK_HAS_MEMORY != 1
#error "AGENT_SDK_NO_MCP must keep AGENT_SDK_HAS_MEMORY enabled"
#endif

#if AGENT_SDK_HAS_REALTIME != 1 || AGENT_SDK_HAS_TELEMETRY != 1 || AGENT_SDK_HAS_EVALS != 1 || AGENT_SDK_HAS_DURABLE != 1 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 1
#error "AGENT_SDK_NO_MCP must keep realtime, telemetry, evals, durable, and structured_output enabled"
#endif

TEST_SUITE("modular feature toggles")
{
    TEST_CASE("AGENT_SDK_NO_MCP retains multimodal ContentPart support")
    {
        const auto part = agent_sdk::ContentPart::image_bytes("PNG", "image/png");
        CHECK(part.type == agent_sdk::ContentPartType::ImageBytes);
        CHECK(part.mime_type == "image/png");
    }
}
