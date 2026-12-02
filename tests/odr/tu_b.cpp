// ODR translation unit B: includes the same umbrella header independently.
#include <memory>

#include "agent_sdk/agent_sdk.hpp"

struct OdrReflectedItem
{
    std::string label;
    int weight = 0;
};

AGENT_SDK_STRUCT(OdrReflectedItem, AGENT_SDK_FIELD(label), AGENT_SDK_FIELD(weight))

int odr_translation_unit_b()
{
    auto tool = agent_sdk::makeTool(
        "b", "tool b", agent_sdk::make_schema({{"x", {{"type", "integer"}}}}),
        [](const nlohmann::json &arguments) { return nlohmann::json{{"value", arguments}}; });
    agent_sdk::Agent agent(agent_sdk::LlmProvider::OLLAMA, "model-b", "system", {tool});
    agent_sdk::Agent bedrock(agent_sdk::LlmProvider::BEDROCK, "anthropic.claude-3-5-sonnet-20241022-v2:0", "system", {});
    const auto history = agent.getHistory("nobody");

    const auto part = agent_sdk::ContentPart::pdf_bytes("%PDF", "b.pdf");
    const nlohmann::json encoded_parts = agent_sdk::content_parts_to_json({part});

    agent_sdk::mcp::McpServer server;
    server.add_tool(tool);
    auto client = agent_sdk::mcp::McpClient::in_process(
        [&server](const nlohmann::json &msg) { return server.handle_message(msg); });

    auto manager = std::make_shared<agent_sdk::memory::MemoryManager>();
    const auto hits = manager->recall("odr memory b", "b");

    agent_sdk::realtime::RealtimeOptions rt_opts;
    rt_opts.provider = agent_sdk::realtime::RealtimeProvider::GeminiLive;
    rt_opts.model = "gemini-2.0-flash-exp";
    agent_sdk::realtime::RealtimeSession rt_session(rt_opts, {tool});
    const auto rt_turn = agent_sdk::realtime::detail_realtime::encode_text_turn(rt_opts, "odr", true);

    auto exporter = std::make_shared<agent_sdk::telemetry::InMemorySpanExporter>();
    agent_sdk::telemetry::Tracer tracer(exporter);
    {
        auto span = tracer.start_span("odr_b");
        span.set_status(agent_sdk::telemetry::SpanStatusCode::Ok);
    }
    agent_sdk::eval::EvalSuite suite("odr_b_suite");
    suite.add_metric(std::make_shared<agent_sdk::eval::ExactMatchMetric>());

    auto ckpt_store = std::make_shared<agent_sdk::durable::InMemoryCheckpointStore>();
    agent_sdk::durable::AgentCheckpoint ckpt;
    ckpt.thread_id = "odr_b";
    ckpt.step_label = "init";
    const std::string ckpt_id = ckpt_store->save(ckpt);

    OdrReflectedItem item;
    std::string perr;
    const bool parsed_item = agent_sdk::structured::SchemaTraits<OdrReflectedItem>::from_json(
        nlohmann::json{{"label", "b"}, {"weight", 4}}, item, perr);

    const bool extra_ok =
        bedrock.provider() == agent_sdk::LlmProvider::BEDROCK &&
        encoded_parts.size() == 1 && client->connect().ok && hits.empty() &&
        !rt_session.is_connected() && rt_turn.size() == 1 &&
        exporter->spans().size() == 1 && suite.metrics().size() == 1 &&
        !ckpt_id.empty() && parsed_item;
    return static_cast<int>(history.size()) +
           (agent.provider() == agent_sdk::LlmProvider::OLLAMA ? 1 : 0) +
           (extra_ok ? 0 : 100);
}
