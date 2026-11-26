// ODR translation unit A: includes the modular umbrella header.
#include <memory>
#include <string>

#include "agent_sdk/agent_sdk.hpp"

int odr_translation_unit_a()
{
    auto tool = agent_sdk::makeTool(
        "a", "tool a", agent_sdk::make_schema({}),
        [](const nlohmann::json &) { return nlohmann::json{{"ok", true}}; });
    agent_sdk::Agent agent(agent_sdk::LlmProvider::OLLAMA, "model-a", "system", {tool});
    agent_sdk::Agent gemini(agent_sdk::LlmProvider::GEMINI, "gemini-2.5-flash", "system", {});
    const bool extra_ok =
        gemini.provider() == agent_sdk::LlmProvider::GEMINI &&
        std::string(agent_sdk::to_string(agent_sdk::LlmProvider::OPENAI)) == "openai";
    return agent.options().max_iterations +
           static_cast<int>(tool->isTerminal() ? 1 : 0) +
           (extra_ok ? 0 : 100);
}
