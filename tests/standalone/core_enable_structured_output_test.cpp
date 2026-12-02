#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_STRUCTURED_OUTPUT
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_STRUCTURED_OUTPUT != 1
#error "CORE_ONLY + ENABLE_STRUCTURED_OUTPUT must enable AGENT_SDK_HAS_STRUCTURED_OUTPUT"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 0 || AGENT_SDK_HAS_MCP != 0 || AGENT_SDK_HAS_MEMORY != 0 || AGENT_SDK_HAS_REALTIME != 0 || AGENT_SDK_HAS_TELEMETRY != 0 || AGENT_SDK_HAS_EVALS != 0 || AGENT_SDK_HAS_DURABLE != 0
#error "CORE_ONLY + ENABLE_STRUCTURED_OUTPUT must keep other modules disabled"
#endif

struct StandalonePoint
{
    int x = 0;
    int y = 0;
};

AGENT_SDK_STRUCT(StandalonePoint, AGENT_SDK_FIELD(x), AGENT_SDK_FIELD(y))

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_STRUCTURED_OUTPUT works standalone")
    {
        const auto rf = agent_sdk::structured::response_format_for<StandalonePoint>();
        CHECK(rf.name == "StandalonePoint");
        const auto vr = agent_sdk::structured::validate_json_schema(
            nlohmann::json{{"x", 3}, {"y", 4}}, rf.schema);
        CHECK(vr.valid);

        StandalonePoint p;
        std::string err;
        REQUIRE(agent_sdk::structured::SchemaTraits<StandalonePoint>::from_json(
            nlohmann::json{{"x", 3}, {"y", 4}}, p, err));
        CHECK(p.x == 3);
        CHECK(p.y == 4);
    }
}
