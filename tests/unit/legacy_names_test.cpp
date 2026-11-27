// Verifies the opt-in legacy global names remain available for migration.
#define AGENT_SDK_LEGACY_GLOBAL_NAMES

#include "doctest.h"

#include <map>
#include <string>

#include "agent_sdk/agent_sdk.hpp"

#if defined(__has_include)
#if __has_include("agent_sdk.h")
#include "agent_sdk.h"
#endif
#if __has_include("agent_sdk.hpp")
#include "agent_sdk.hpp"
#endif
#if __has_include("agent_sdk_standalone.hpp")
#include "agent_sdk_standalone.hpp"
#endif
#endif

TEST_SUITE("legacy global names")
{
    TEST_CASE("HttpClient and logging helpers resolve at global scope")
    {
        HttpClient client;
        CHECK(client.urlEncode("a b") == "a%20b");

        const LogLevel previous = get_log_level();
        set_log_level(LogLevel::Off);
        CHECK(get_log_level() == LogLevel::Off);
        set_log_level(previous);

        int calls = 0;
        set_logger([&](LogLevel, const std::string &) { ++calls; });
        set_log_level(LogLevel::Trace);
        log_message(LogLevel::Info, "hello");
        set_log_level(previous);
        set_logger(nullptr);
        CHECK(calls == 1);
    }
}
