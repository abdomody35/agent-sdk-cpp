#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"

namespace
{

class DemoTransport : public agent_sdk::HttpTransport
{
public:
    agent_sdk::HttpResponse send(const agent_sdk::HttpRequest &,
                                 const agent_sdk::HttpOptions &) override
    {
        agent_sdk::HttpResponse response;
        response.transport_ok = true;
        response.status = 200;
        return response;
    }

    bool stream(const agent_sdk::HttpRequest &,
                const agent_sdk::HttpOptions &,
                const std::function<bool(const char *, std::size_t)> &,
                agent_sdk::HttpResponse &response) override
    {
        response.transport_ok = true;
        response.status = 200;
        return true;
    }
};

class ScriptedDurableAdapter : public agent_sdk::ProviderAdapter
{
public:
    agent_sdk::LlmProvider kind() const override { return agent_sdk::LlmProvider::CUSTOM; }

    agent_sdk::ProviderRequest build_request(const std::vector<nlohmann::json> &messages,
                                             const nlohmann::json &,
                                             const agent_sdk::AgentOptions &,
                                             const agent_sdk::RunOptions &) const override
    {
        agent_sdk::ProviderRequest req;
        req.url = "in-process://durable-demo";
        req.body = {{"messages", messages}};
        return req;
    }

    std::unique_ptr<agent_sdk::StreamDecoder> create_decoder(
        const agent_sdk::StreamCallbacks &callbacks) const override
    {
        class Decoder : public agent_sdk::StreamDecoder
        {
        public:
            Decoder(agent_sdk::StreamCallbacks cb, int call_index)
                : cb_(std::move(cb)), call_index_(call_index)
            {
            }

            void feed(const char *, std::size_t) override {}

            agent_sdk::ProviderTurn finish() override
            {
                agent_sdk::ProviderTurn turn;
                if (call_index_ == 0)
                {
                    turn.tool_calls.push_back(
                        agent_sdk::ToolCall{"call_transfer_1", "transfer", R"({"amount":100,"to":"alice"})"});
                    turn.finish_reason = "tool_calls";
                }
                else
                {
                    turn.text = call_index_ == 1 ? "Transfer edited and completed."
                                                 : "Forked branch completed.";
                    turn.finish_reason = "stop";
                    if (cb_.on_text)
                        cb_.on_text(turn.text);
                }
                return turn;
            }

        private:
            agent_sdk::StreamCallbacks cb_;
            int call_index_;
        };
        return std::make_unique<Decoder>(callbacks, next_call_++);
    }

private:
    mutable int next_call_ = 0;
};

} // namespace

int main()
{
    auto store = std::make_shared<agent_sdk::durable::InMemoryCheckpointStore>();

    auto transfer = agent_sdk::makeTool(
        "transfer",
        "Transfer funds",
        agent_sdk::make_schema(
            {{"to", {{"type", "string"}}}, {"amount", {{"type", "integer"}}}},
            {"to", "amount"}),
        [](const nlohmann::json &args)
        {
            return nlohmann::json{{"ok", true}, {"sent", args.value("amount", 0)}};
        });

    agent_sdk::durable::DurableOptions durable_opts;
    durable_opts.store = store;
    durable_opts.interrupt_policy.interrupt_before_tools = {"transfer"};

    agent_sdk::Agent agent = agent_sdk::Agent::Builder()
                                 .adapter(std::make_unique<ScriptedDurableAdapter>())
                                 .transport(std::make_unique<DemoTransport>())
                                 .tools({transfer})
                                 .durable(durable_opts)
                                 .build();

    const agent_sdk::durable::DurableResult paused =
        agent.runDurable("demo-thread", "Send $100 to Alice");

    agent_sdk::durable::ResumeOptions edit_opts;
    edit_opts.approvals = {agent_sdk::durable::ToolApproval::edit(
        paused.pending_tools.front().id, {{"to", "alice"}, {"amount", 50}})};
    const agent_sdk::durable::DurableResult resumed =
        agent.resumeRun("demo-thread", edit_opts);

    const agent_sdk::durable::DurableResult forked = agent.forkFromCheckpoint(
        paused.checkpoint_id, "demo-branch", "Send $25 instead");

    const auto lineage = agent.getCheckpointLineage(forked.checkpoint_id);
    std::cout << "Suspended=" << paused.suspended()
              << " resumed_status=" << agent_sdk::durable::to_string(resumed.status)
              << " forked_checkpoints=" << lineage.size()
              << " root=" << lineage.front().thread_id
              << " leaf=" << lineage.back().thread_id << '\n';
    return (paused.suspended() && resumed.ok() && forked.ok()) ? 0 : 1;
}
