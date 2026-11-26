// ODR translation unit B: includes the same umbrella header independently.
#include <memory>

#include "agent_sdk/agent_sdk.hpp"

int odr_translation_unit_b()
{
    auto tool = agent_sdk::makeTool(
        "b", "tool b", agent_sdk::make_schema({{"x", {{"type", "integer"}}}}),
        [](const nlohmann::json &arguments) { return nlohmann::json{{"value", arguments}}; });
    agent_sdk::Agent agent(agent_sdk::LlmProvider::OLLAMA, "model-b", "system", {tool});
    agent_sdk::Agent bedrock(agent_sdk::LlmProvider::BEDROCK, "anthropic.claude-3-5-sonnet-20241022-v2:0", "system", {});
    const auto history = agent.getHistory("nobody");
    const bool extra_ok = bedrock.provider() == agent_sdk::LlmProvider::BEDROCK;
    return static_cast<int>(history.size()) +
           (agent.provider() == agent_sdk::LlmProvider::OLLAMA ? 1 : 0) +
           (extra_ok ? 0 : 100);
}
