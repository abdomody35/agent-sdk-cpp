/*
 * Multimodal & MCP Example - Demonstrates multimodal ContentPart messages and
 * connecting an MCP server (in-process or Streamable HTTP) to an Agent.
 */

#include "agent_sdk/agent_sdk.hpp"

#include <iostream>
#include <memory>
#include <vector>

int main()
{
    // 1. Build a minimal MCP server exposing a custom tool.
    agent_sdk::mcp::McpServer server(
        agent_sdk::mcp::McpImplementation{"example-mcp-server", "1.0.0"});

    server.add_tool(agent_sdk::makeTool(
        "inspect_diagram", "Return an annotated diagram snapshot",
        agent_sdk::make_schema({{"name", {{"type", "string"}}}}, {"name"}),
        [](const nlohmann::json &args)
        {
            return agent_sdk::make_multimodal_tool_result({
                agent_sdk::ContentPart::make_text(
                    "Rendered diagram: " + args.value("name", std::string{})),
                agent_sdk::ContentPart::image_bytes("\x89PNG\r\n\x1a\n", "image/png")});
        }));

    // 2. Connect via InProcessMcpTransport (or McpClient::stdio / streamable_http).
    auto client = agent_sdk::mcp::McpClient::in_process(
        [&server](const nlohmann::json &msg) { return server.handle_message(msg); });

    const auto init = client->connect();
    if (!init)
    {
        std::cerr << "Failed to connect MCP client: " << init.error.message << '\n';
        return 1;
    }

    const auto tools = client->as_tools();
    std::cout << "Discovered " << tools.size() << " MCP tool(s)\n";

    // 3. Configure an Agent with discovered MCP tools and multimodal input parts.
    agent_sdk::Agent agent =
        agent_sdk::Agent::Builder()
            .provider(agent_sdk::LlmProvider::OLLAMA)
            .model("qwen3")
            .systemPrompt("Use tools when asked to inspect diagrams.")
            .mcpClient(client)
            .build();

    std::cout << "Configured agent with provider=" << agent_sdk::to_string(agent.provider())
              << '\n';

    const std::vector<agent_sdk::ContentPart> user_parts = {
        agent_sdk::ContentPart::make_text("Please describe this image and diagram."),
        agent_sdk::ContentPart::image_bytes("\x89PNG\r\n\x1a\n", "image/png")};
    std::cout << "Prepared " << user_parts.size() << " multimodal content parts\n";
    return 0;
}
