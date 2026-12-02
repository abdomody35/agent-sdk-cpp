#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_MULTIMODAL
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_MULTIMODAL != 1
#error "CORE_ONLY + ENABLE_MULTIMODAL must enable AGENT_SDK_HAS_MULTIMODAL"
#endif

#if AGENT_SDK_HAS_MCP != 0
#error "CORE_ONLY + ENABLE_MULTIMODAL must keep AGENT_SDK_HAS_MCP disabled"
#endif

#if AGENT_SDK_HAS_MEMORY != 0 || AGENT_SDK_HAS_REALTIME != 0 || AGENT_SDK_HAS_TELEMETRY != 0 || AGENT_SDK_HAS_EVALS != 0 || AGENT_SDK_HAS_DURABLE != 0 || AGENT_SDK_HAS_STRUCTURED_OUTPUT != 0
#error "CORE_ONLY + ENABLE_MULTIMODAL must keep other modules disabled"
#endif

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_MULTIMODAL works standalone")
    {
        const auto part = agent_sdk::ContentPart::pdf_bytes("%PDF", "demo.pdf");
        CHECK(part.type == agent_sdk::ContentPartType::DocumentBytes);
        CHECK(part.mime_type == "application/pdf");
        const nlohmann::json serialized = agent_sdk::content_parts_to_json({part});
        CHECK(agent_sdk::has_non_text_parts(serialized));
    }
}
