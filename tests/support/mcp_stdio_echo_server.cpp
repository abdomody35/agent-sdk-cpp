#include "agent_sdk/agent_sdk.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

int main(int argc, char **argv)
{
    bool noisy = false;
    bool emit_pipelined = false;
    for (int i = 1; i < argc; ++i)
    {
        const std::string arg(argv[i]);
        if (arg == "--noisy")
            noisy = true;
        else if (arg == "--emit-pipelined")
            emit_pipelined = true;
    }

    agent_sdk::mcp::McpServer server(
        agent_sdk::mcp::McpImplementation{"echo-stdio-server", "1.0.0"});

    server.add_tool(agent_sdk::makeTool(
        "echo", "Echoes the supplied text",
        agent_sdk::make_schema({{"text", {{"type", "string"}}}}, {"text"}),
        [](const nlohmann::json &args)
        {
            return nlohmann::json{{"echo", args.value("text", std::string{})}};
        }));

    server.add_tool(agent_sdk::makeTool(
        "sleep_ms", "Sleeps for N milliseconds",
        agent_sdk::make_schema({{"ms", {{"type", "integer"}}}}, {"ms"}),
        [](const nlohmann::json &args)
        {
            const int ms = args.value("ms", 0);
            if (ms > 0)
                std::this_thread::sleep_for(std::chrono::milliseconds(ms));
            return nlohmann::json{{"slept_ms", ms}};
        }));

    server.add_tool(agent_sdk::makeTool(
        "env_value", "Reads an environment variable",
        agent_sdk::make_schema({{"name", {{"type", "string"}}}}, {"name"}),
        [](const nlohmann::json &args)
        {
            const std::string key = args.value("name", std::string{});
            const char *val = std::getenv(key.c_str());
            return nlohmann::json{{"value", val != nullptr ? std::string(val) : std::string{}}};
        }));

    server.add_tool(agent_sdk::makeTool(
        "render_badge", "Returns a small PNG image",
        agent_sdk::make_schema({{"label", {{"type", "string"}}}}, {"label"}),
        [](const nlohmann::json &args)
        {
            return agent_sdk::make_multimodal_tool_result({
                agent_sdk::ContentPart::make_text("Badge: " + args.value("label", std::string{})),
                agent_sdk::ContentPart::image_bytes("\x89PNG\r\n\x1a\n", "image/png")});
        }));

    server.add_tool(agent_sdk::makeTool(
        "crash_now", "Terminates the child process immediately",
        agent_sdk::make_schema({}),
        [](const nlohmann::json &) -> nlohmann::json
        {
            std::cout.flush();
            std::_Exit(1);
        }));

    if (noisy)
    {
        std::cout << "non-json diagnostic banner on stdout\n";
        std::cout.flush();
    }

    if (emit_pipelined)
    {
        // Serve handshake and first RPC manually so response(id=2) and a trailing
        // notification arrive in a single write/read chunk.
        std::string line;
        while (std::getline(std::cin, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty())
                continue;
            const nlohmann::json req = nlohmann::json::parse(line, nullptr, false);
            const auto reply = server.handle_message(req);
            if (reply.has_value())
            {
                std::string chunk = agent_sdk::detail::safe_json_dump(*reply) + "\n";
                if (agent_sdk::detail::json_string_or(req, "method") == "tools/call")
                {
                    chunk += agent_sdk::detail::safe_json_dump(
                                 agent_sdk::mcp::make_rpc_notification(
                                     "notifications/pipelined", {{"ok", true}})) +
                             "\n";
                }
                std::cout << chunk;
                std::cout.flush();
            }
        }
        return 0;
    }

    server.serve_stdio(std::cin, std::cout);
    return 0;
}
