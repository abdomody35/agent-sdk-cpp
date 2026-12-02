// ODR translation unit A: includes the modular umbrella header.
#include <memory>
#include <string>

#include "agent_sdk/agent_sdk.hpp"

struct OdrReflectedItem
{
    std::string label;
    int weight = 0;
};

AGENT_SDK_STRUCT(OdrReflectedItem, AGENT_SDK_FIELD(label), AGENT_SDK_FIELD(weight))

int odr_translation_unit_a()
{
    auto tool = agent_sdk::makeTool(
        "a", "tool a", agent_sdk::make_schema({}),
        [](const nlohmann::json &) { return nlohmann::json{{"ok", true}}; });
    agent_sdk::Agent agent(agent_sdk::LlmProvider::OLLAMA, "model-a", "system", {tool});
    agent_sdk::Agent gemini(agent_sdk::LlmProvider::GEMINI, "gemini-2.5-flash", "system", {});

    const auto part = agent_sdk::ContentPart::image_bytes("PNG", "image/png");
    const nlohmann::json encoded_parts = agent_sdk::content_parts_to_json({part});

    agent_sdk::mcp::McpServer server;
    server.add_tool(tool);
    auto client = agent_sdk::mcp::McpClient::in_process(
        [&server](const nlohmann::json &msg) { return server.handle_message(msg); });

    auto manager = std::make_shared<agent_sdk::memory::MemoryManager>();
    manager->remember("odr memory a", "a");
    agent_sdk::memory::ContextCompactor compactor;

    agent_sdk::realtime::RealtimeOptions rt_opts;
    rt_opts.url = "ws://127.0.0.1:9999/rt";
    agent_sdk::realtime::RealtimeSession rt_session(rt_opts, {tool});
    const auto rt_init = agent_sdk::realtime::detail_realtime::encode_session_init(rt_opts, {tool});

    auto exporter = std::make_shared<agent_sdk::telemetry::InMemorySpanExporter>();
    agent_sdk::telemetry::Tracer tracer(exporter);
    {
        auto span = tracer.start_span("odr_a");
        span.set_attribute("tu", "a");
    }
    agent_sdk::eval::EvalSuite suite("odr_a_suite");
    suite.add_metric(std::make_shared<agent_sdk::eval::ContainsMetric>());

    auto ckpt_store = std::make_shared<agent_sdk::durable::InMemoryCheckpointStore>();
    agent_sdk::durable::AgentCheckpoint ckpt;
    ckpt.thread_id = "odr_a";
    ckpt.step_label = "init";
    const std::string ckpt_id = ckpt_store->save(ckpt);

    const auto rf = agent_sdk::structured::response_format_for<OdrReflectedItem>();
    const nlohmann::json sample = {{"label", "ok"}, {"weight", 3}};
    const auto vr = agent_sdk::structured::validate_json_schema(sample, rf.schema);

    const bool extra_ok =
        gemini.provider() == agent_sdk::LlmProvider::GEMINI &&
        std::string(agent_sdk::to_string(agent_sdk::LlmProvider::OPENAI)) == "openai" &&
        encoded_parts.size() == 1 && client != nullptr &&
        !compactor.options().summary_prefix.empty() &&
        !rt_session.is_connected() && rt_init.is_object() &&
        exporter->spans().size() == 1 && suite.metrics().size() == 1 &&
        !ckpt_id.empty() && vr.valid;
    return agent.options().max_iterations +
           static_cast<int>(tool->isTerminal() ? 1 : 0) +
           (extra_ok ? 0 : 100);
}
