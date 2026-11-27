#include <iostream>
#include <memory>

#include "agent_sdk/agent_sdk.hpp"

int main()
{
    auto echo_tool = agent_sdk::makeTool(
        "lookup_order",
        "Look up an order status by ID",
        agent_sdk::make_schema({{"order_id", {{"type", "string"}}}}, {"order_id"}),
        [](const nlohmann::json &args)
        {
            return nlohmann::json{
                {"order_id", args.value("order_id", "")},
                {"status", "shipped"}};
        });

    agent_sdk::realtime::RealtimeOptions opts;
    opts.provider = agent_sdk::realtime::RealtimeProvider::OpenAiRealtime;
    opts.model = "gpt-4o-realtime-preview";
    opts.system_instructions = "You are a voice support assistant.";
    opts.voice = "alloy";
    opts.input_audio_sample_rate = 24000;
    opts.output_audio_sample_rate = 24000;

    agent_sdk::realtime::RealtimeSession session(opts, {echo_tool});
    session.on_event([](const agent_sdk::realtime::RealtimeEvent &ev)
    {
        if (ev.type == agent_sdk::realtime::RealtimeEventType::TextDelta)
            std::cout << ev.text;
    });

    std::cout << "Configured realtime provider="
              << agent_sdk::realtime::to_string(session.options().provider)
              << " model=" << session.options().model
              << " poll_ms=" << session.options().read_poll_interval.count() << '\n';
    return 0;
}
