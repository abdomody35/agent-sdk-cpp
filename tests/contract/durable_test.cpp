#include "doctest.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"
#include "agent_sdk/durable/durable.hpp"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

using namespace agent_sdk;
using namespace agent_sdk::durable;
using namespace agent_sdk_test;

namespace
{

struct TempDirGuard
{
    std::filesystem::path dir;

    explicit TempDirGuard(const std::string &prefix)
    {
        static std::atomic<int> counter{1};
        const auto suffix =
            std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + "_" +
            std::to_string(counter.fetch_add(1));
        dir = std::filesystem::temp_directory_path() / (prefix + suffix);
        std::filesystem::create_directories(dir);
    }

    ~TempDirGuard()
    {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

} // namespace

TEST_SUITE("durable contract")
{
    TEST_CASE("HITL interrupt pauses stream cleanly, blocks unapproved resume, and supports approve/edit/reject and partial multi-tool resume")
    {
        ScenarioServer server;
        std::atomic<int> llm_calls{0};
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const nlohmann::json body = nlohmann::json::parse(req.body);
            const int n = llm_calls.fetch_add(1);
            if (n == 0)
            {
                // Return 3 parallel tool calls in one assistant turn: [read_bal, wire_transfer, audit_log]
                const std::string sse =
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":["
                    "{\"index\":0,\"id\":\"c1\",\"type\":\"function\",\"function\":{\"name\":\"read_bal\",\"arguments\":\"{}\"}},"
                    "{\"index\":1,\"id\":\"c2\",\"type\":\"function\",\"function\":{\"name\":\"wire_transfer\",\"arguments\":\"{\\\"to\\\":\\\"bob\\\",\\\"amount\\\":500}\"}},"
                    "{\"index\":2,\"id\":\"c3\",\"type\":\"function\",\"function\":{\"name\":\"audit_log\",\"arguments\":\"{\\\"note\\\":\\\"sent\\\"}\"}}"
                    "]},\"finish_reason\":null}]}\n\n"
                    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
                    "data: [DONE]\n\n";
                conn.write(http_response(200, sse));
                return;
            }
            const auto &last = body["messages"].back();
            REQUIRE(last["role"] == "tool");
            conn.write(http_response(200, openai_text_stream("Workflow completed: " + last.dump())));
        });
        server.start();

        std::atomic<int> read_count{0};
        std::atomic<int> wire_count{0};
        std::atomic<int> audit_count{0};
        int last_wire_amount = 0;

        auto read_bal = makeTool(
            "read_bal", "Read balance", make_schema({}),
            [&](const nlohmann::json &)
            {
                ++read_count;
                return nlohmann::json{{"ok", true}, {"balance", 1000}};
            });
        auto wire_transfer = makeTool(
            "wire_transfer", "Wire money",
            make_schema({{"to", {{"type", "string"}}}, {"amount", {{"type", "integer"}}}}, {"to", "amount"}),
            [&](const nlohmann::json &args)
            {
                ++wire_count;
                last_wire_amount = args["amount"].get<int>();
                return nlohmann::json{{"ok", true}, {"wired", last_wire_amount}};
            });
        auto audit_log = makeTool(
            "audit_log", "Audit",
            make_schema({{"note", {{"type", "string"}}}}, {"note"}),
            [&](const nlohmann::json &args)
            {
                ++audit_count;
                return nlohmann::json{{"ok", true}, {"note", args.value("note", "")}};
            });

        TempDirGuard tmp("agent_sdk_durable_hitl_");
        const std::filesystem::path ckpt_file = tmp.dir / "hitl.json";
        auto store = std::make_shared<JsonFileCheckpointStore>(ckpt_file);

        InterruptPolicy policy;
        policy.interrupt_before_tools = {"wire_transfer", "audit_log"};

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("test-durable-model")
                          .tools({read_bal, wire_transfer, audit_log})
                          .options(fast_options(server.base_url() + "/v1"))
                          .apiKey("sk-durable-test")
                          .checkpointStore(store, policy)
                          .build();

        std::vector<StreamChunk::Type> stream_types;
        const DurableResult susp1 = agent.runDurableStream(
            "hitl-thread",
            "Transfer funds",
            [&](const StreamChunk &c) { stream_types.push_back(c.type); });

        CHECK(susp1.ok());
        CHECK(susp1.suspended());
        CHECK(susp1.status == RunStatus::Suspended);
        CHECK(susp1.result.stop_reason == StopReason::Suspended);
        CHECK(read_count.load() == 1);
        CHECK(wire_count.load() == 0);
        CHECK(audit_count.load() == 0);
        REQUIRE(susp1.pending_tools.size() == 2);
        CHECK(susp1.pending_tools[0].id == "c2");
        CHECK(susp1.pending_tools[1].id == "c3");

        int done_count = 0;
        for (auto t : stream_types)
        {
            if (t == StreamChunk::DONE)
                ++done_count;
        }
        CHECK(done_count == 1);

        // 1. Unapproved resume MUST be rejected cleanly without executing pending tools or deleting Suspended state.
        std::vector<StreamChunk::Type> unapproved_types;
        const DurableResult unapproved = agent.resumeRun(
            "hitl-thread",
            ResumeOptions{},
            [&](const StreamChunk &c) { unapproved_types.push_back(c.type); });
        CHECK_FALSE(unapproved.ok());
        REQUIRE(unapproved.result.error.has_value());
        CHECK(unapproved.result.error->code == ErrorCode::InvalidConfig);
        CHECK(wire_count.load() == 0);
        CHECK(unapproved_types.size() == 2);
        CHECK(unapproved_types[0] == StreamChunk::ERROR);
        CHECK(unapproved_types[1] == StreamChunk::DONE);

        // Branch before approving main thread so we can test Reject & Edit from the same Suspended checkpoint.
        const std::string suspended_ckpt_id = susp1.checkpoint_id;

        // Branch A: Edit wire_transfer args to amount=25, approve audit_log
        ResumeOptions edit_opts;
        edit_opts.approvals = {
            ToolApproval::edit("c2", {{"to", "bob"}, {"amount", 25}}),
            ToolApproval::approve("c3")};
        const DurableResult edited_res =
            agent.forkFromCheckpoint(suspended_ckpt_id, "branch-edit", std::nullopt, edit_opts);
        CHECK(edited_res.ok());
        CHECK_FALSE(edited_res.suspended());
        CHECK(edited_res.status == RunStatus::Completed);
        CHECK(last_wire_amount == 25);
        CHECK(read_count.load() == 1); // Never re-ran read_bal!
        CHECK(wire_count.load() == 1);
        CHECK(audit_count.load() == 1);

        // Branch B: Reject wire_transfer (must NOT execute wire_transfer) and approve audit_log
        ResumeOptions reject_opts;
        reject_opts.approvals = {
            ToolApproval::reject("c2", "exceeds budget"),
            ToolApproval::approve("c3")};
        const DurableResult rejected_res =
            agent.forkFromCheckpoint(suspended_ckpt_id, "branch-reject", std::nullopt, reject_opts);
        CHECK(rejected_res.ok());
        CHECK(wire_count.load() == 1); // Still 1! Rejected tool did NOT run.
        CHECK(audit_count.load() == 2);
        bool saw_rejected_inv = false;
        for (const auto &inv : rejected_res.result.tool_calls)
        {
            if (inv.name == "wire_transfer")
            {
                CHECK_FALSE(inv.success);
                CHECK(inv.result.value("rejected", false));
                saw_rejected_inv = true;
            }
        }
        CHECK(saw_rejected_inv);

        // Branch C: Invalid non-object Edit must obey Behavioral Invariant #3 (never execute tool)
        ResumeOptions bad_edit_opts;
        bad_edit_opts.approvals = {
            ToolApproval::edit("c2", nlohmann::json::array({1, 2, 3})),
            ToolApproval::approve("c3")};
        const DurableResult bad_edit_res =
            agent.forkFromCheckpoint(suspended_ckpt_id, "branch-bad-edit", std::nullopt, bad_edit_opts);
        CHECK(bad_edit_res.ok());
        CHECK(wire_count.load() == 1); // Must NOT execute!

        // Main thread: partial resume approving ONLY c2 -> executes wire_transfer, then pauses BEFORE c3!
        ResumeOptions partial_opts;
        partial_opts.approvals = {ToolApproval::approve("c2")};
        const DurableResult susp2 = agent.resumeRun("hitl-thread", partial_opts);
        CHECK(susp2.suspended());
        CHECK(wire_count.load() == 2);
        CHECK(last_wire_amount == 500);
        CHECK(audit_count.load() == 3); // Unchanged on main thread before c3 approval
        REQUIRE(susp2.pending_tools.size() == 1);
        CHECK(susp2.pending_tools[0].id == "c3");

        // Final approval for c3 finishes main thread
        ResumeOptions final_opts;
        final_opts.approvals = {ToolApproval::approve("c3")};
        const DurableResult done = agent.resumeRun("hitl-thread", final_opts);
        CHECK(done.ok());
        CHECK_FALSE(done.suspended());
        CHECK(done.status == RunStatus::Completed);
        CHECK(audit_count.load() == 4);
    }

    TEST_CASE("Crash/reload recovery from JsonFileCheckpointStore resumes pending tools and multi-turn history across Agent instances")
    {
        ScenarioServer server;
        std::atomic<int> llm_calls{0};
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const nlohmann::json body = nlohmann::json::parse(req.body);
            const int n = llm_calls.fetch_add(1);
            if (n == 0)
            {
                const std::string sse =
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":["
                    "{\"index\":0,\"id\":\"k1\",\"type\":\"function\",\"function\":{\"name\":\"step_one\",\"arguments\":\"{}\"}},"
                    "{\"index\":1,\"id\":\"k2\",\"type\":\"function\",\"function\":{\"name\":\"step_two\",\"arguments\":\"{\\\"v\\\":9}\"}}"
                    "]},\"finish_reason\":null}]}\n\n"
                    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
                    "data: [DONE]\n\n";
                conn.write(http_response(200, sse));
                return;
            }
            if (n == 1)
            {
                CHECK(body["messages"].back()["role"] == "tool");
                conn.write(http_response(200, openai_text_stream("Recovered all steps.")));
                return;
            }
            // Second durable turn on a brand new Agent after disk reload
            bool saw_prior_turn = false;
            for (const auto &m : body["messages"])
            {
                if (detail::json_string_or(m, "role") == "assistant" &&
                    detail::message_content_text(m).find("Recovered all steps.") != std::string::npos)
                {
                    saw_prior_turn = true;
                }
            }
            CHECK(saw_prior_turn);
            conn.write(http_response(200, openai_text_stream("Turn 2 saw turn 1 history.")));
        });
        server.start();

        TempDirGuard tmp("agent_sdk_durable_crash_");
        const std::filesystem::path ckpt_file = tmp.dir / "crash.json";

        std::atomic<int> step1_calls{0};
        std::atomic<int> step2_calls{0};
        auto cancel_flag = std::make_shared<std::atomic<bool>>(false);

        auto step1 = makeTool(
            "step_one", "Step 1", make_schema({}),
            [&](const nlohmann::json &)
            {
                ++step1_calls;
                cancel_flag->store(true); // Interrupt right after step_one saves "after_tool" checkpoint!
                return nlohmann::json{{"ok", true}, {"step", 1}};
            });
        auto step2 = makeTool(
            "step_two", "Step 2", make_schema({{"v", {{"type", "integer"}}}}, {"v"}),
            [&](const nlohmann::json &args)
            {
                ++step2_calls;
                return nlohmann::json{{"ok", true}, {"v", args.value("v", 0)}};
            });

        {
            auto store1 = std::make_shared<JsonFileCheckpointStore>(ckpt_file);
            Agent agent1 = Agent::Builder()
                               .provider(LlmProvider::OPENAI_COMPATIBLE)
                               .model("crash-model")
                               .tools({step1, step2})
                               .options(fast_options(server.base_url() + "/v1"))
                               .checkpointStore(store1)
                               .build();

            RunOptions ro;
            ro.cancel_flag = cancel_flag;
            const DurableResult aborted = agent1.runDurable("crash-t", "Run two steps", ro);
            CHECK_FALSE(aborted.ok());
            CHECK(step1_calls.load() == 1);
            CHECK(step2_calls.load() == 0);
        }

        // Simulate process restart: reload store from disk and find the last Running checkpoint before cancel.
        auto store2 = std::make_shared<JsonFileCheckpointStore>(ckpt_file);
        const auto ckpts = store2->list_checkpoints("crash-t");
        REQUIRE(ckpts.size() >= 3);
        std::string crash_ckpt_id;
        for (auto it = ckpts.rbegin(); it != ckpts.rend(); ++it)
        {
            if (it->status == RunStatus::Running && !it->pending_tools.empty())
            {
                crash_ckpt_id = it->checkpoint_id;
                break;
            }
        }
        REQUIRE_FALSE(crash_ckpt_id.empty());

        Agent agent2 = Agent::Builder()
                           .provider(LlmProvider::OPENAI_COMPATIBLE)
                           .model("crash-model")
                           .tools({step1, step2})
                           .options(fast_options(server.base_url() + "/v1"))
                           .checkpointStore(store2)
                           .build();

        const DurableResult recovered = agent2.resumeFromCheckpoint(crash_ckpt_id);
        CHECK(recovered.ok());
        CHECK(recovered.result.text == "Recovered all steps.");
        CHECK(step1_calls.load() == 1); // step_one was NEVER re-executed!
        CHECK(step2_calls.load() == 1); // step_two executed on recovery!
        CHECK(llm_calls.load() == 2);   // Turn 1 LLM call was NOT re-executed!

        // Third fresh Agent reload continuing the completed durable thread seamlessly.
        auto store3 = std::make_shared<JsonFileCheckpointStore>(ckpt_file);
        Agent agent3 = Agent::Builder()
                           .provider(LlmProvider::OPENAI_COMPATIBLE)
                           .model("crash-model")
                           .tools({step1, step2})
                           .options(fast_options(server.base_url() + "/v1"))
                           .checkpointStore(store3)
                           .build();
        const DurableResult turn2 = agent3.runDurable("crash-t", "What happened previously?");
        CHECK(turn2.ok());
        CHECK(turn2.result.text == "Turn 2 saw turn 1 history.");
    }

    TEST_CASE("Time-travel forkFromCheckpoint and terminal tool stop semantics")
    {
        ScenarioServer server;
        std::atomic<int> llm_calls{0};
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const nlohmann::json body = nlohmann::json::parse(req.body);
            const int n = llm_calls.fetch_add(1);
            if (n == 0)
            {
                conn.write(http_response(200, openai_text_stream("Main timeline answer.")));
                return;
            }
            if (n == 1)
            {
                bool has_alt = false;
                for (const auto &m : body["messages"])
                {
                    if (detail::message_content_text(m).find("Alternate timeline") != std::string::npos)
                        has_alt = true;
                }
                CHECK(has_alt);
                conn.write(http_response(200, openai_text_stream("Forked timeline answer.")));
                return;
            }
            conn.write(http_response(200, openai_tool_stream("finish_job", R"({"ok":true})")));
        });
        server.start();

        auto finish_job = makeTool(
            "finish_job", "Terminal tool", make_schema({}),
            [](const nlohmann::json &) { return nlohmann::json{{"done", true}}; },
            /*terminal=*/true);

        auto store = std::make_shared<InMemoryCheckpointStore>();
        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("timetravel-model")
                          .tools({finish_job})
                          .options(fast_options(server.base_url() + "/v1"))
                          .checkpointStore(store)
                          .build();

        const DurableResult main_res = agent.runDurable("main-tl", "Start timeline");
        CHECK(main_res.ok());
        CHECK(main_res.result.text == "Main timeline answer.");

        const DurableResult fork_res = agent.forkFromCheckpoint(
            main_res.checkpoint_id, "fork-tl", "Alternate timeline prompt");
        CHECK(fork_res.ok());
        CHECK(fork_res.result.text == "Forked timeline answer.");

        const auto lineage = agent.getCheckpointLineage(fork_res.checkpoint_id);
        REQUIRE(lineage.size() >= 3);
        CHECK(lineage.front().thread_id == "main-tl");
        CHECK(lineage.back().thread_id == "fork-tl");

        // Terminal tool under durable execution must still stop after 1 model request (Invariant #2).
        const int before_llm = llm_calls.load();
        const DurableResult term = agent.runDurable("term-tl", "Finish now");
        CHECK(term.ok());
        CHECK(term.result.stop_reason == StopReason::TerminalTool);
        CHECK(llm_calls.load() == before_llm + 1);
    }

    TEST_CASE("Timeline & user_id isolation after forkFromCheckpoint and shared-user threads")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const nlohmann::json body = nlohmann::json::parse(req.body);
            std::string all_text;
            for (const auto &m : body["messages"])
                all_text += detail::message_content_text(m) + "|";
            conn.write(http_response(200, openai_text_stream("echo:" + all_text)));
        });
        server.start();

        auto store = std::make_shared<InMemoryCheckpointStore>();
        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("isolation-model")
                          .options(fast_options(server.base_url() + "/v1"))
                          .checkpointStore(store)
                          .build();

        const DurableResult main_t1 = agent.runDurable("main-tl", "alpha-prompt");
        CHECK(main_t1.ok());

        const DurableResult forked =
            agent.forkFromCheckpoint(main_t1.checkpoint_id, "fork-tl", "beta-fork-only");
        CHECK(forked.ok());
        CHECK(forked.result.text.find("beta-fork-only") != std::string::npos);

        // Forking into an existing thread must fail cleanly.
        const DurableResult collide =
            agent.forkFromCheckpoint(main_t1.checkpoint_id, "main-tl", "collision");
        CHECK_FALSE(collide.ok());
        REQUIRE(collide.result.error.has_value());
        CHECK(collide.result.error->code == ErrorCode::InvalidConfig);

        // Continuing main-tl must NOT see beta-fork-only!
        const DurableResult main_t2 = agent.runDurable("main-tl", "gamma-main-turn2");
        CHECK(main_t2.ok());
        CHECK(main_t2.result.text.find("alpha-prompt") != std::string::npos);
        CHECK(main_t2.result.text.find("gamma-main-turn2") != std::string::npos);
        CHECK(main_t2.result.text.find("beta-fork-only") == std::string::npos);

        // Two independent threads sharing the same user_id must NOT cross-contaminate.
        const DurableResult shared_a = agent.runDurable("shared-t1", "secret-A", {}, "alice");
        const DurableResult shared_b = agent.runDurable("shared-t2", "secret-B", {}, "alice");
        CHECK(shared_a.result.text.find("secret-A") != std::string::npos);
        CHECK(shared_b.result.text.find("secret-A") == std::string::npos);
        CHECK(shared_b.result.text.find("secret-B") != std::string::npos);
    }

    TEST_CASE("Durable error paths obey Invariant #1, recover from throwing before_tool & transient 503, synthesize empty IDs, and reject typo approvals")
    {
        // 1. Missing store and throwing store still emit ERROR + single DONE.
        {
            Agent no_store(LlmProvider::OPENAI_COMPATIBLE, "m", "sys", {},
                           fast_options("http://127.0.0.1:1/v1"), "k");
            std::vector<StreamChunk::Type> chunks;
            const DurableResult res = no_store.runDurableStream(
                "t0", "hi", [&](const StreamChunk &c) { chunks.push_back(c.type); });
            CHECK_FALSE(res.ok());
            REQUIRE(chunks.size() == 2);
            CHECK(chunks[0] == StreamChunk::ERROR);
            CHECK(chunks[1] == StreamChunk::DONE);

            struct ThrowingStore : public CheckpointStore
            {
                std::string save(AgentCheckpoint) override { throw std::runtime_error("disk full"); }
                std::optional<AgentCheckpoint> load(const std::string &) const override
                {
                    throw std::runtime_error("read io error");
                }
                std::optional<AgentCheckpoint> load_latest(const std::string &) const override
                {
                    throw std::runtime_error("read io error");
                }
                std::vector<AgentCheckpoint> list_checkpoints(const std::string &) const override { return {}; }
                std::vector<AgentCheckpoint> get_lineage(const std::string &) const override { return {}; }
                bool erase_thread(const std::string &) override { return false; }
                bool erase_checkpoint(const std::string &) override { return false; }
            };
            no_store.setCheckpointStore(std::make_shared<ThrowingStore>());
            chunks.clear();
            const DurableResult io_err = no_store.runDurableStream(
                "t0", "hi", [&](const StreamChunk &c) { chunks.push_back(c.type); });
            CHECK_FALSE(io_err.ok());
            REQUIRE(io_err.result.error.has_value());
            CHECK(io_err.result.error->code == ErrorCode::InternalError);
            REQUIRE(chunks.size() == 2);
            CHECK(chunks[0] == StreamChunk::ERROR);
            CHECK(chunks[1] == StreamChunk::DONE);
        }

        // 2. before_tool throw mid-batch + empty ToolCall::id synthesis + transient 503 mid-turn + idempotent Completed resume + DurableOptions.
        ScenarioServer server;
        std::atomic<int> call_idx{0};
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const int n = call_idx.fetch_add(1);
            if (n == 0)
            {
                // Return 3 tools with EMPTY id on the 2nd tool!
                const std::string sse =
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"tool_calls\":["
                    "{\"index\":0,\"id\":\"x1\",\"type\":\"function\",\"function\":{\"name\":\"op1\",\"arguments\":\"{}\"}},"
                    "{\"index\":1,\"id\":\"\",\"type\":\"function\",\"function\":{\"name\":\"op2\",\"arguments\":\"{}\"}},"
                    "{\"index\":2,\"id\":\"x3\",\"type\":\"function\",\"function\":{\"name\":\"op3\",\"arguments\":\"{}\"}}"
                    "]},\"finish_reason\":null}]}\n\n"
                    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
                    "data: [DONE]\n\n";
                conn.write(http_response(200, sse));
                return;
            }
            if (n == 1)
            {
                // Transient 503 after op1/op2/op3 finished!
                conn.write(http_response(503, R"({"error":"temporary unavailable"})",
                                         "application/json"));
                return;
            }
            if (n == 2)
            {
                const nlohmann::json body = nlohmann::json::parse(req.body);
                CHECK(body["messages"].back()["role"] == "tool");
                conn.write(http_response(200, openai_text_stream("Recovered after 503.")));
                return;
            }
            if (n == 3)
            {
                // Turn 2 fails with 503 right away
                conn.write(http_response(503, R"({"error":"turn2 outage"})", "application/json"));
                return;
            }
            // Turn 3 after Turn 2 failure must still include "Recovered after 503." from Turn 1!
            const nlohmann::json body = nlohmann::json::parse(req.body);
            bool saw_turn1 = false;
            for (const auto &m : body["messages"])
            {
                if (detail::message_content_text(m).find("Recovered after 503.") != std::string::npos)
                    saw_turn1 = true;
            }
            CHECK(saw_turn1);
            conn.write(http_response(200, openai_text_stream("Turn 3 still remembers Turn 1.")));
        });
        server.start();

        std::atomic<int> c1_runs{0};
        std::atomic<int> c2_runs{0};
        std::atomic<int> c3_runs{0};
        auto mk = [](const char *name, std::atomic<int> &cnt)
        {
            return makeTool(name, name, make_schema({}), [&](const nlohmann::json &)
            {
                ++cnt;
                return nlohmann::json{{"ok", true}, {"runs", cnt.load()}};
            });
        };

        struct ThrowOnceOnOp2Hook : public AgentHook
        {
            bool thrown = false;
            ToolDecision before_tool(const std::string &, const ToolCall &call, nlohmann::json &) override
            {
                if (!thrown && call.name == "op2")
                {
                    thrown = true;
                    throw std::runtime_error("transient before_tool hook crash");
                }
                return ToolDecision::proceed();
            }
        };

        TempDirGuard tmp("agent_sdk_durable_edge_");
        const std::filesystem::path store_file = tmp.dir / "edge.json";
        auto store = std::make_shared<JsonFileCheckpointStore>(store_file);

        DurableOptions dopts;
        dopts.store = store;
        dopts.checkpoint_after_every_tool = true;
        dopts.auto_restore_history = true;

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("edge-model")
                          .tools({mk("op1", c1_runs), mk("op2", c2_runs), mk("op3", c3_runs)})
                          .options(fast_options(server.base_url() + "/v1"))
                          .durable(dopts)
                          .build();
        agent.addHook(std::make_shared<ThrowOnceOnOp2Hook>());

        const DurableResult crashed = agent.runDurable("rec-t", "Run batch");
        CHECK_FALSE(crashed.ok());
        CHECK(crashed.status == RunStatus::Failed);
        CHECK(c1_runs.load() == 1);
        CHECK(c2_runs.load() == 0);
        CHECK(c3_runs.load() == 0);
        REQUIRE(crashed.pending_tools.size() == 2); // op2 (with synthesized id) + op3

        // Reload disk store to prove synthesized non-empty id persisted cleanly across JSON reload!
        auto reloaded = std::make_shared<JsonFileCheckpointStore>(store_file);
        agent.setCheckpointStore(reloaded);

        // Resume runs op2 & op3, then hits transient 503 on LLM turn 2 -> fails with empty pending_tools.
        const DurableResult transient_fail = agent.resumeRun("rec-t");
        CHECK_FALSE(transient_fail.ok());
        REQUIRE(transient_fail.result.error.has_value());
        CHECK(transient_fail.result.error->code == ErrorCode::ServerError);
        CHECK(c1_runs.load() == 1);
        CHECK(c2_runs.load() == 1);
        CHECK(c3_runs.load() == 1);
        CHECK(transient_fail.pending_tools.empty());

        // Resuming the failed checkpoint with empty pending_tools retries LLM cleanly!
        const DurableResult recovered = agent.resumeRun("rec-t");
        CHECK(recovered.ok());
        CHECK(recovered.status == RunStatus::Completed);
        CHECK(recovered.result.text == "Recovered after 503.");

        // Idempotent resume on Completed thread emits single DONE with zero extra LLM/tool calls.
        const int before_idem_llm = call_idx.load();
        std::vector<StreamChunk::Type> idem_chunks;
        const DurableResult idem = agent.resumeRun(
            "rec-t", ResumeOptions{}, [&](const StreamChunk &c) { idem_chunks.push_back(c.type); });
        CHECK(idem.ok());
        CHECK(idem.status == RunStatus::Completed);
        CHECK(call_idx.load() == before_idem_llm);
        CHECK(idem_chunks == std::vector<StreamChunk::Type>{StreamChunk::DONE});

        // Turn 2 fails -> Turn 3 after reload retains Turn 1 history!
        const DurableResult t2_fail = agent.runDurable("rec-t", "Turn 2 failing");
        CHECK_FALSE(t2_fail.ok());
        auto reloaded2 = std::make_shared<JsonFileCheckpointStore>(store_file);
        Agent agent2 = Agent::Builder()
                           .provider(LlmProvider::OPENAI_COMPATIBLE)
                           .model("edge-model")
                           .options(fast_options(server.base_url() + "/v1"))
                           .checkpointStore(reloaded2)
                           .build();
        const DurableResult t3_ok = agent2.runDurable("rec-t", "Turn 3");
        CHECK(t3_ok.ok());
        CHECK(t3_ok.result.text == "Turn 3 still remembers Turn 1.");

        // Confirm no duplicate "after_tool" when batch completes -> step labels never repeat same state at end.
        int after_tool_count = 0;
        int after_tools_count = 0;
        for (const auto &ck : agent2.getCheckpoints("rec-t"))
        {
            if (ck.step_label == "after_tool")
                ++after_tool_count;
            if (ck.step_label == "after_tools")
                ++after_tools_count;
        }
        CHECK(after_tools_count == 1);
        CHECK(after_tool_count == 2); // For 3 tools [op1, op2, op3]: after op1 and after op2 only!
    }

    TEST_CASE("HITL rejects typo/duplicate/wildcard approvals on multi-tool batches, preserves pending_terminal_stop, and skips MemoryManager extraction while Suspended")
    {
        ScenarioServer server;
        std::atomic<int> llm_calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = llm_calls.fetch_add(1);
            if (n == 0)
            {
                const std::string sse =
                    "data: {\"choices\":[{\"index\":0,\"delta\":{\"content\":\"Executing terminal action.\",\"tool_calls\":["
                    "{\"index\":0,\"id\":\"t1\",\"type\":\"function\",\"function\":{\"name\":\"finish_now\",\"arguments\":\"{}\"}},"
                    "{\"index\":1,\"id\":\"t2\",\"type\":\"function\",\"function\":{\"name\":\"audit_step\",\"arguments\":\"{}\"}}"
                    "]},\"finish_reason\":null}]}\n\n"
                    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
                    "data: [DONE]\n\n";
                conn.write(http_response(200, sse));
                return;
            }
            conn.write(http_response(200, openai_text_stream("Should not be called")));
        });
        server.start();

        auto finish_now = makeTool(
            "finish_now", "Terminal", make_schema({}),
            [](const nlohmann::json &) { return nlohmann::json{{"done", true}}; },
            /*terminal=*/true);
        std::atomic<int> audit_runs{0};
        auto audit_step = makeTool(
            "audit_step", "Audit", make_schema({}),
            [&](const nlohmann::json &)
            {
                ++audit_runs;
                return nlohmann::json{{"audited", true}};
            });

        TempDirGuard tmp("agent_sdk_durable_mem_term_");
        const std::filesystem::path ckpt_file = tmp.dir / "mem_term.json";
        auto ckpt_store = std::make_shared<JsonFileCheckpointStore>(ckpt_file);

        auto vec_store = std::make_shared<memory::InMemoryVectorStore>();
        auto embedder = std::make_shared<memory::HashEmbeddingProvider>(64);
        memory::MemoryManagerOptions mem_opts;
        mem_opts.auto_retrieve = false;
        mem_opts.auto_extract = true;
        auto mem = std::make_shared<memory::MemoryManager>(vec_store, embedder, mem_opts);

        InterruptPolicy policy;
        policy.interrupt_before_tools = {"finish_now", "audit_step"};

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("mem-term-model")
                          .tools({finish_now, audit_step})
                          .options(fast_options(server.base_url() + "/v1"))
                          .memory(mem)
                          .checkpointStore(ckpt_store, policy)
                          .build();

        const DurableResult paused1 = agent.runDurable("mem-t", "Do finish + audit");
        CHECK(paused1.suspended());
        CHECK(vec_store->list("mem-t").empty()); // MemoryManager must NOT extract while Suspended!

        // Typo tool_call_id must fail cleanly without executing any tools!
        ResumeOptions typo;
        typo.approvals = {ToolApproval::approve("t1"), ToolApproval::approve("t2_typo")};
        const DurableResult typo_res = agent.resumeRun("mem-t", typo);
        CHECK_FALSE(typo_res.ok());
        REQUIRE(typo_res.result.error.has_value());
        CHECK(typo_res.result.error->code == ErrorCode::InvalidConfig);
        CHECK(audit_runs.load() == 0);

        // Duplicate tool_call_id must fail cleanly.
        ResumeOptions dup_id;
        dup_id.approvals = {ToolApproval::approve("t1"), ToolApproval::approve("t1")};
        CHECK_FALSE(agent.resumeRun("mem-t", dup_id).ok());

        // Wildcard on multi-tool batch must fail cleanly.
        ResumeOptions wild;
        wild.approvals = {ToolApproval::approve()};
        CHECK_FALSE(agent.resumeRun("mem-t", wild).ok());

        // Partial approval of terminal tool t1 sets pending_terminal_stop = true and pauses at t2.
        ResumeOptions p1;
        p1.approvals = {ToolApproval::approve("t1")};
        const DurableResult paused2 = agent.resumeRun("mem-t", p1);
        CHECK(paused2.suspended());
        CHECK(vec_store->list("mem-t").empty());

        // Reload across disk to verify pending_terminal_stop == true survives JsonFileCheckpointStore!
        auto ckpt_store2 = std::make_shared<JsonFileCheckpointStore>(ckpt_file);
        Agent agent2 = Agent::Builder()
                           .provider(LlmProvider::OPENAI_COMPATIBLE)
                           .model("mem-term-model")
                           .tools({finish_now, audit_step})
                           .options(fast_options(server.base_url() + "/v1"))
                           .memory(mem)
                           .checkpointStore(ckpt_store2, policy)
                           .build();

        ResumeOptions p2;
        p2.approvals = {ToolApproval::approve("t2")};
        const DurableResult finished = agent2.resumeRun("mem-t", p2);
        CHECK(finished.ok());
        CHECK(finished.status == RunStatus::Completed);
        CHECK(finished.result.stop_reason == StopReason::TerminalTool);
        CHECK(audit_runs.load() == 1);
        CHECK(llm_calls.load() == 1); // Never called LLM a second time because terminal stop survived reload!
        CHECK(vec_store->list("mem-t").size() == 1); // Memory extracted once on completion!
    }
}
