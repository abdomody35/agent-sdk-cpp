// Verifies root agent_sdk.h works when copied on its own (without access to include/),
// preserving the legacy 4-arg constructor, processMessage, and processMessageStream.
#include "agent_sdk.h"

#include "doctest.h"
#include "scenario_server.hpp"

#include <atomic>
#include <string>
#include <vector>

using namespace agent_sdk_test;

TEST_SUITE("legacy root header")
{
    TEST_CASE("amalgamated root agent_sdk.h defines expected macros")
    {
#ifdef AGENT_SDK_AMALGAMATED
        CHECK(true);
#else
        CHECK(false);
#endif
#ifdef AGENT_SDK_STANDALONE
        CHECK(false);
#else
        CHECK(true);
#endif
        CHECK(std::string(AGENT_SDK_VERSION_STRING) == "1.0.0");
    }

    TEST_CASE("4-arg constructor, processMessage, and processMessageStream work")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &connection)
                           {
                               const int index = calls.fetch_add(1);
                               const std::string text = index == 0 ? "first" : "second";
                               const std::string body =
                                   "{\"model\":\"m\",\"message\":{\"role\":\"assistant\",\"content\":\"" +
                                   text + "\"},\"done\":false}\n"
                                   "{\"model\":\"m\",\"message\":{\"role\":\"assistant\",\"content\":\"\"},"
                                   "\"done\":true,\"done_reason\":\"stop\"}\n";
                               connection.write(http_response(200, body, "application/x-ndjson"));
                           });
        server.start();

        agent_sdk::Agent::LlmProvider provider = agent_sdk::Agent::LlmProvider::OLLAMA;
        agent_sdk::AgentOptions options;
        options.base_url = server.base_url();

        // Verify 4-argument legacy constructor compiles cleanly.
        agent_sdk::Agent default_four_arg(provider, "m", "sys", {});
        CHECK(default_four_arg.provider() == agent_sdk::LlmProvider::OLLAMA);

        agent_sdk::Agent agent(provider, "m", "sys", {}, options);
        const nlohmann::json items = agent.processMessage("u1", "hello");
        REQUIRE(items.is_array());
        REQUIRE(items.size() == 2);
        CHECK(items[0]["type"] == "assistant");
        CHECK(items[0]["content"] == "first");
        CHECK(items[1]["type"] == "done");

        std::vector<agent_sdk::Agent::StreamChunk> chunks;
        agent.processMessageStream("u2", "hello",
                                   [&](const agent_sdk::Agent::StreamChunk &chunk)
                                   { chunks.push_back(chunk); });
        REQUIRE(chunks.size() == 2);
        CHECK(chunks[0].type == agent_sdk::Agent::StreamChunk::ASSISTANT_MESSAGE);
        CHECK(chunks[0].data["content"] == "second");
        CHECK(chunks[1].type == agent_sdk::Agent::StreamChunk::DONE);
    }
}
