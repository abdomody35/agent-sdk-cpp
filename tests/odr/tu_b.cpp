// ODR translation unit B: includes the same umbrella header independently.
#include <memory>

#include "agent_sdk/agent_sdk.hpp"

int odr_translation_unit_b()
{
    auto tool = agent_sdk::makeTool(
        "b", "tool b", agent_sdk::make_schema({{"x", {{"type", "integer"}}}}),
        [](const nlohmann::json &arguments) { return nlohmann::json{{"value", arguments}}; });
    agent_sdk::Agent agent(agent_sdk::LlmProvider::OLLAMA, "model-b", "system", {tool});
    const auto history = agent.getHistory("nobody");
    return static_cast<int>(history.size()) + (agent.provider() == agent_sdk::LlmProvider::OLLAMA ? 1 : 0);
}
