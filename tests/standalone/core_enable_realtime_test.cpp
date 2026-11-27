#define AGENT_SDK_CORE_ONLY
#define AGENT_SDK_ENABLE_REALTIME
#include "agent_sdk_standalone.hpp"

#include "doctest.h"

#if AGENT_SDK_HAS_REALTIME != 1
#error "CORE_ONLY + ENABLE_REALTIME must enable AGENT_SDK_HAS_REALTIME"
#endif

#if AGENT_SDK_HAS_MULTIMODAL != 0 || AGENT_SDK_HAS_MCP != 0 || AGENT_SDK_HAS_MEMORY != 0 || AGENT_SDK_HAS_TELEMETRY != 0 || AGENT_SDK_HAS_EVALS != 0 || AGENT_SDK_HAS_DURABLE != 0
#error "CORE_ONLY + ENABLE_REALTIME must keep multimodal, MCP, memory, telemetry, evals, and durable disabled"
#endif

TEST_SUITE("selective core_only toggles")
{
    TEST_CASE("AGENT_SDK_CORE_ONLY with AGENT_SDK_ENABLE_REALTIME works standalone")
    {
        agent_sdk::realtime::RealtimeOptions opts;
        opts.provider = agent_sdk::realtime::RealtimeProvider::GeminiLive;
        opts.model = "gemini-2.0-flash-exp";
        CHECK_NOTHROW(opts.validate());
        const auto init = agent_sdk::realtime::detail_realtime::encode_session_init(opts, {});
        CHECK(init["setup"]["model"] == "models/gemini-2.0-flash-exp");
    }
}
