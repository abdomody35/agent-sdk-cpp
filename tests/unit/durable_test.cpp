#include "doctest.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "agent_sdk/agent_sdk.hpp"
#include "agent_sdk/durable/durable.hpp"

using namespace agent_sdk;
using namespace agent_sdk::durable;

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

TEST_SUITE("durable unit")
{
    TEST_CASE("StopReason::Suspended string conversion and AgentResult::ok semantics")
    {
        CHECK(std::string(to_string(StopReason::Suspended)) == "suspended");
        AgentResult r;
        r.stop_reason = StopReason::Suspended;
        CHECK(r.ok());

        DurableResult dr;
        dr.result = r;
        dr.status = RunStatus::Suspended;
        CHECK(dr.suspended());
        CHECK(dr.ok());

        dr.status = RunStatus::Failed;
        CHECK_FALSE(dr.ok());
    }

    TEST_CASE("AgentCheckpoint roundtrip serialization, secret redaction, and strict from_json validation")
    {
        detail::register_secret("ckpt-secret-key-9988");

        AgentCheckpoint ck;
        ck.checkpoint_id = "ckpt-1";
        ck.parent_checkpoint_id = "ckpt-0";
        ck.thread_id = "thread-alpha";
        ck.user_id = "user-1";
        ck.step_label = "before_tool_interrupt";
        ck.created_at_ms = 1700000000123LL;
        ck.status = RunStatus::Suspended;
        ck.iteration = 2;
        ck.executed_tool_calls = 1;
        ck.last_signature = "wire_transfer";
        ck.repeated_signature_count = 1;
        ck.pending_terminal_stop = false;
        ck.messages = {
            {{"role", "user"}, {"content", "Transfer 100"}},
            {{"role", "assistant"}, {"content", ""}}};

        PendingToolCall pt;
        pt.id = "call_1";
        pt.name = "wire_transfer";
        pt.raw_arguments = R"({"amount":100})";
        pt.arguments = {{"amount", 100}};
        pt.parse_ok = true;
        ck.pending_tools.push_back(pt);

        ToolInvocation done_inv;
        done_inv.id = "call_0";
        done_inv.name = "get_balance";
        done_inv.arguments = {{"acct", "checking"}};
        done_inv.result = {{"ok", true}, {"balance", 500}, {"api_key", "ckpt-secret-key-9988"}};
        done_inv.success = true;
        done_inv.duration_ms = 7;
        ck.completed_tool_calls.push_back(done_inv);

        ck.accumulated_text = "Checking balance...";
        ck.accumulated_thinking = "Plan transfer";
        ck.finish_reason = "tool_calls";
        Usage u;
        u.prompt_tokens = 30;
        u.completion_tokens = 12;
        u.total_tokens = 42;
        ck.usage = u;
        ck.stop_reason = StopReason::Suspended;
        Error err;
        err.code = ErrorCode::NetworkError;
        err.message = "retry with key ckpt-secret-key-9988";
        err.detail = "Bearer ckpt-secret-key-9988";
        err.http_status = 502;
        err.retryable = true;
        ck.error = err;
        ck.metadata = {{"token", "hidden-token-value"}};

        const nlohmann::json j = ck.to_json();
        CHECK(j["error"]["message"].get<std::string>().find("ckpt-secret-key-9988") ==
              std::string::npos);
        CHECK(j["error"]["detail"].get<std::string>().find("ckpt-secret-key-9988") ==
              std::string::npos);
        CHECK(j["metadata"]["token"] == "[REDACTED]");
        CHECK(j["completed_tool_calls"][0]["result"]["api_key"] == "[REDACTED]");

        const AgentCheckpoint decoded = AgentCheckpoint::from_json(j);
        CHECK(decoded.checkpoint_id == "ckpt-1");
        CHECK(decoded.parent_checkpoint_id == "ckpt-0");
        CHECK(decoded.thread_id == "thread-alpha");
        CHECK(decoded.status == RunStatus::Suspended);
        CHECK(decoded.iteration == 2);
        CHECK(decoded.executed_tool_calls == 1);
        CHECK(decoded.messages.size() == 2);
        REQUIRE(decoded.pending_tools.size() == 1);
        CHECK(decoded.pending_tools[0].name == "wire_transfer");
        REQUIRE(decoded.completed_tool_calls.size() == 1);
        CHECK(decoded.completed_tool_calls[0].duration_ms == 7);
        REQUIRE(decoded.usage.has_value());
        CHECK(decoded.usage->total_tokens == 42);
        CHECK(decoded.stop_reason == StopReason::Suspended);
        REQUIRE(decoded.error.has_value());
        CHECK(decoded.error->code == ErrorCode::NetworkError);
        CHECK(decoded.error->http_status == 502);

        // Strict validation checks
        CHECK_THROWS_AS(AgentCheckpoint::from_json(nlohmann::json::array()), std::invalid_argument);
        nlohmann::json bad_ver = j;
        bad_ver["schema_version"] = 99;
        CHECK_THROWS_AS(AgentCheckpoint::from_json(bad_ver), std::invalid_argument);
        nlohmann::json bad_iter = j;
        bad_iter["iteration"] = -1;
        CHECK_THROWS_AS(AgentCheckpoint::from_json(bad_iter), std::invalid_argument);
        nlohmann::json bad_status = j;
        bad_status["status"] = "bogus";
        CHECK_THROWS_AS(AgentCheckpoint::from_json(bad_status), std::invalid_argument);
        nlohmann::json bad_msgs = j;
        bad_msgs["messages"] = nlohmann::json::object();
        CHECK_THROWS_AS(AgentCheckpoint::from_json(bad_msgs), std::invalid_argument);

        // Secret redaction in last_signature, messages, raw_arguments, arguments & non-UTF-8 dump safety.
        AgentCheckpoint secret_ck;
        secret_ck.checkpoint_id = "ckpt-\xff\xfe-sec";
        secret_ck.thread_id = "thread-\xff\xfe-sec";
        secret_ck.user_id = "user-ckpt-secret-key-9988-\xff";
        secret_ck.step_label = "step-\xff";
        secret_ck.finish_reason = "stop-\xff";
        secret_ck.last_signature =
            R"(login:{"password":"unreg-password-1","token":"ckpt-secret-key-9988"}|end)"
            "\xff";
        secret_ck.messages = {
            nlohmann::json{
                {"role", "assistant"},
                {"tool_calls",
                 nlohmann::json::array({nlohmann::json{
                     {"id", "c1"},
                     {"type", "function"},
                     {"function",
                      {{"name", "login"},
                       {"arguments",
                        R"({"access_token":"tok-99","api_key":"ckpt-secret-key-9988"})"}}}}})}}};
        PendingToolCall spt;
        spt.id = "c1-\xff";
        spt.name = "login-\xff";
        spt.raw_arguments = R"({"client_secret":"cs-42","private_key":"pk-99"})";
        spt.arguments = {{"password", "pw-77"}, {"secret_ref", "ckpt-secret-key-9988"}};
        secret_ck.pending_tools.push_back(spt);

        ToolInvocation sinv;
        sinv.id = "c0-\xff";
        sinv.name = "login-\xff";
        sinv.arguments = {{"access_token", "acc-88"}, {"k", "ckpt-secret-key-9988"}};
        sinv.result = {{"ok", true}, {"payload", std::string("bad-\xff\xfe")}, {"password", "p"}};
        secret_ck.completed_tool_calls.push_back(sinv);
        secret_ck.metadata = {{"bad\xffkey", std::string("val\xfe")}, {"client_secret", "sec-123"}};

        const nlohmann::json sj = secret_ck.to_json();
        std::string dumped;
        CHECK_NOTHROW(dumped = sj.dump());
        CHECK(dumped.find("ckpt-secret-key-9988") == std::string::npos);
        CHECK(dumped.find("unreg-password-1") == std::string::npos);
        CHECK(dumped.find("tok-99") == std::string::npos);
        CHECK(dumped.find("cs-42") == std::string::npos);
        CHECK(dumped.find("pk-99") == std::string::npos);
        CHECK(dumped.find("pw-77") == std::string::npos);
        CHECK(dumped.find("acc-88") == std::string::npos);
        CHECK(dumped.find("sec-123") == std::string::npos);
    }

    TEST_CASE("InMemoryCheckpointStore ordering, branching, and get_lineage cycle protection")
    {
        InMemoryCheckpointStore store;

        AgentCheckpoint bad;
        CHECK_THROWS_AS(store.save(bad), std::invalid_argument);

        AgentCheckpoint ws_id;
        ws_id.thread_id = "t-ws";
        ws_id.checkpoint_id = "   ";
        CHECK_THROWS_AS(store.save(ws_id), std::invalid_argument);

        AgentCheckpoint bad_pt;
        bad_pt.thread_id = "t-pt";
        PendingToolCall empty_pt;
        empty_pt.name = "tool";
        bad_pt.pending_tools.push_back(empty_pt);
        CHECK_THROWS_AS(store.save(bad_pt), std::invalid_argument);

        AgentCheckpoint c1;
        c1.thread_id = "t1";
        c1.step_label = "s1";
        const std::string id1 = store.save(c1);

        AgentCheckpoint c2;
        c2.thread_id = "t1";
        c2.parent_checkpoint_id = id1;
        c2.step_label = "s2";
        const std::string id2 = store.save(c2);

        AgentCheckpoint b1;
        b1.thread_id = "t2";
        b1.parent_checkpoint_id = id1;
        b1.step_label = "branch";
        const std::string ib1 = store.save(b1);

        CHECK(store.list_checkpoints("t1").size() == 2);
        REQUIRE(store.load_latest("t1").has_value());
        CHECK(store.load_latest("t1")->checkpoint_id == id2);

        const auto lin_t2 = store.get_lineage(ib1);
        REQUIRE(lin_t2.size() == 2);
        CHECK(lin_t2[0].checkpoint_id == id1);
        CHECK(lin_t2[1].checkpoint_id == ib1);

        // Cycle protection: A -> B -> A must terminate cleanly
        AgentCheckpoint cyc_a;
        cyc_a.checkpoint_id = "cyc-a";
        cyc_a.parent_checkpoint_id = "cyc-b";
        cyc_a.thread_id = "cyc";
        store.save(cyc_a);
        AgentCheckpoint cyc_b;
        cyc_b.checkpoint_id = "cyc-b";
        cyc_b.parent_checkpoint_id = "cyc-a";
        cyc_b.thread_id = "cyc";
        store.save(cyc_b);
        CHECK(store.get_lineage("cyc-b").size() == 2);

        CHECK(store.erase_checkpoint(id2));
        CHECK(store.load_latest("t1")->checkpoint_id == id1);
        CHECK(store.erase_thread("t1"));
        CHECK_FALSE(store.load_latest("t1").has_value());
    }

    TEST_CASE("JsonFileCheckpointStore atomic persistence, 0600 permissions, symlink and corrupt-file guards")
    {
        TempDirGuard tmp("agent_sdk_durable_unit_");
        const std::filesystem::path store_path = tmp.dir / "sub" / "checkpoints.json";

        {
            JsonFileCheckpointStore store(store_path);
            AgentCheckpoint c1;
            c1.thread_id = "persist-t1";
            c1.step_label = "start";
            c1.messages = {{{"role", "user"}, {"content", "remember this"}}};
            const std::string id1 = store.save(c1);

            AgentCheckpoint c2;
            c2.thread_id = "persist-t1";
            c2.parent_checkpoint_id = id1;
            c2.step_label = "after_model";
            c2.status = RunStatus::Suspended;
            store.save(c2);
        }

        // Reload in a fresh instance
        JsonFileCheckpointStore reloaded(store_path);
        const auto latest = reloaded.load_latest("persist-t1");
        REQUIRE(latest.has_value());
        CHECK(latest->step_label == "after_model");
        CHECK(latest->status == RunStatus::Suspended);
        CHECK(reloaded.get_lineage(latest->checkpoint_id).size() == 2);

#ifndef _WIN32
        struct stat st {};
        REQUIRE(::stat(store_path.c_str(), &st) == 0);
        CHECK((st.st_mode & 0777) == 0600);

        const std::filesystem::path symlink_path = tmp.dir / "link.json";
        REQUIRE(::symlink(store_path.c_str(), symlink_path.c_str()) == 0);
        CHECK_THROWS_AS(JsonFileCheckpointStore{symlink_path}, std::invalid_argument);
#endif

        // Directory path rejected
        CHECK_THROWS_AS(JsonFileCheckpointStore{tmp.dir}, std::invalid_argument);

        // Corrupt JSON rejected on load
        const std::filesystem::path corrupt_path = tmp.dir / "corrupt.json";
        {
            std::ofstream out(corrupt_path);
            out << "{not valid json";
        }
        CHECK_THROWS_AS(JsonFileCheckpointStore{corrupt_path}, std::runtime_error);
    }

    TEST_CASE("InterruptPolicy matching and DurableOptions validation")
    {
        ToolCall c1{"id1", "delete_file", R"({"path":"/tmp/x"})"};
        ToolCall c2{"id2", "read_file", R"({"path":"/tmp/x"})"};

        InterruptPolicy p;
        p.interrupt_before_tools = {"delete_file"};
        p.should_interrupt = [](const ToolCall &, const nlohmann::json &args)
        {
            return args.value("dangerous", false);
        };

        CHECK(p.matches(c1, {{"path", "/tmp/x"}}));
        CHECK_FALSE(p.matches(c2, {{"path", "/tmp/x"}}));
        CHECK(p.matches(c2, {{"dangerous", true}}));

        InterruptPolicy wild;
        wild.interrupt_before_tools = {"*"};
        CHECK(wild.matches(c2, nlohmann::json::object()));

        DurableOptions opts;
        CHECK_THROWS_AS(opts.validate(), std::invalid_argument);
        opts.store = std::make_shared<InMemoryCheckpointStore>();
        CHECK_NOTHROW(opts.validate());
    }

    TEST_CASE("Snapshot validation, flush rollback on failure, and multi-threaded JsonFileCheckpointStore contention")
    {
        TempDirGuard tmp("agent_sdk_durable_mt_");
        const std::filesystem::path store_path = tmp.dir / "concurrent.json";

        // 1. Snapshot validation checks
        InMemoryCheckpointStore mem;
        AgentCheckpoint valid;
        valid.checkpoint_id = "c-1";
        valid.thread_id = "t-a";
        valid.messages = {{{"role", "user"}, {"content", "hi"}}};
        mem.save(valid);
        nlohmann::json snap = mem.snapshot_json();

        nlohmann::json mismatch = snap;
        mismatch["threads"]["t-b"] = mismatch["threads"]["t-a"];
        mismatch["threads"].erase("t-a");
        CHECK_THROWS_AS(mem.load_snapshot_json(mismatch), std::invalid_argument);

        nlohmann::json dup = snap;
        dup["threads"]["t-a"].push_back(dup["threads"]["t-a"][0]);
        CHECK_THROWS_AS(mem.load_snapshot_json(dup), std::invalid_argument);

        nlohmann::json bad_seq = snap;
        bad_seq["seq"] = "not-an-int";
        CHECK_THROWS_AS(mem.load_snapshot_json(bad_seq), std::invalid_argument);

        // 2. Rollback memory on flush failure (replace target file with a directory so rename fails with EISDIR).
        {
            JsonFileCheckpointStore store(store_path);
            AgentCheckpoint c1;
            c1.checkpoint_id = "ok-1";
            c1.thread_id = "rb";
            store.save(c1);

            std::error_code ec;
            std::filesystem::remove(store_path, ec);
            std::filesystem::create_directory(store_path, ec);

            AgentCheckpoint c2;
            c2.checkpoint_id = "fail-2";
            c2.thread_id = "rb";
            CHECK_THROWS_AS(store.save(c2), std::runtime_error);
            CHECK_FALSE(store.load("fail-2").has_value());
            REQUIRE(store.load_latest("rb").has_value());
            CHECK(store.load_latest("rb")->checkpoint_id == "ok-1");

            std::filesystem::remove_all(store_path, ec);
        }

        // 3. Multi-threaded save/load/erase/flush contention.
        {
            JsonFileCheckpointStore store(store_path);
            std::vector<std::thread> workers;
            for (int t = 0; t < 4; ++t)
            {
                workers.emplace_back([&, t]()
                {
                    const std::string tid = "mt-" + std::to_string(t);
                    std::string prev;
                    for (int i = 0; i < 6; ++i)
                    {
                        AgentCheckpoint ck;
                        ck.thread_id = tid;
                        ck.parent_checkpoint_id = prev;
                        ck.step_label = "step-" + std::to_string(i);
                        prev = store.save(ck);
                        if (i == 1)
                            store.erase_checkpoint(prev);
                        (void)store.load_latest(tid);
                    }
                    store.flush();
                });
            }
            for (auto &w : workers)
                w.join();

            JsonFileCheckpointStore reloaded(store_path);
            for (int t = 0; t < 4; ++t)
            {
                const auto list = reloaded.list_checkpoints("mt-" + std::to_string(t));
                CHECK(list.size() == 5);
            }
        }
    }
}
