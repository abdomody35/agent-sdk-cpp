#include "doctest.h"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

#include <atomic>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"

using namespace agent_sdk;
using namespace agent_sdk::memory;
using namespace agent_sdk_test;

TEST_SUITE("memory and compaction contract")
{
    TEST_CASE("OpenAiEmbeddingProvider, OllamaEmbeddingProvider, and GeminiEmbeddingProvider wire conformance")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            if (req.target == "/v1/embeddings")
            {
                const nlohmann::json body = nlohmann::json::parse(req.body);
                REQUIRE(body["model"] == "text-embedding-3-small");
                REQUIRE(body["input"].size() == 2);
                CHECK(req.header("authorization") == "Bearer openai-emb-secret");
                // Deliberately return out-of-order indices to test sorting
                conn.write(http_response(
                    200,
                    nlohmann::json({
                        {"data",
                         {{{"index", 1}, {"embedding", {0.0, 1.0}}},
                          {{"index", 0}, {"embedding", {1.0, 0.0}}}}},
                        {"usage", {{"prompt_tokens", 12}, {"total_tokens", 12}}}})
                        .dump(),
                    "application/json"));
                return;
            }
            if (req.target.find("/api/embed") != std::string::npos)
            {
                const nlohmann::json body = nlohmann::json::parse(req.body);
                REQUIRE(body["model"] == "nomic-embed-text");
                conn.write(http_response(
                    200,
                    nlohmann::json({
                        {"embeddings", {{0.5, 0.5}}},
                        {"prompt_eval_count", 7}})
                        .dump(),
                    "application/json"));
                return;
            }
            if (req.target.find(":batchEmbedContents") != std::string::npos)
            {
                CHECK(req.header("x-goog-api-key") == "gemini-emb-secret");
                conn.write(http_response(
                    200,
                    nlohmann::json({
                        {"embeddings",
                         {{{"values", {0.25, 0.75}}},
                          {{"values", {0.75, 0.25}}}}}})
                        .dump(),
                    "application/json"));
                return;
            }
            conn.write(http_response(401, R"({"error":"bad openai-emb-secret"})", "application/json"));
        });
        server.start();

        {
            OpenAiEmbeddingOptions opts;
            opts.base_url = server.base_url() + "/v1";
            opts.api_key = "openai-emb-secret";
            opts.dimensions = 2;
            OpenAiEmbeddingProvider openai(opts);
            const auto res = openai.embed({"first", "second"});
            REQUIRE(res.ok);
            REQUIRE(res.embeddings.size() == 2);
            CHECK(res.embeddings[0][0] == doctest::Approx(1.0f));
            CHECK(res.embeddings[1][1] == doctest::Approx(1.0f));
            CHECK(res.usage.prompt_tokens == 12);
        }

        {
            OllamaEmbeddingOptions opts;
            opts.base_url = server.base_url();
            OllamaEmbeddingProvider ollama(opts);
            const auto res = ollama.embed_one("hello ollama");
            REQUIRE(res.ok);
            REQUIRE(res.embeddings.size() == 1);
            CHECK(res.usage.prompt_tokens == 7);
        }

        {
            GeminiEmbeddingOptions opts;
            opts.base_url = server.base_url() + "/v1beta";
            opts.api_key = "gemini-emb-secret";
            GeminiEmbeddingProvider gemini(opts);
            const auto res = gemini.embed({"g1", "g2"});
            REQUIRE(res.ok);
            REQUIRE(res.embeddings.size() == 2);
            CHECK(res.embeddings[0][0] == doctest::Approx(0.25f));
            CHECK(res.embeddings[1][0] == doctest::Approx(0.75f));
        }

        // Auth error body redacts registered key
        {
            OpenAiEmbeddingOptions opts;
            opts.base_url = server.base_url() + "/unknown";
            opts.api_key = "openai-emb-secret";
            OpenAiEmbeddingProvider bad_openai(opts);
            const auto res = bad_openai.embed_one("fail");
            CHECK_FALSE(res.ok);
            CHECK(res.error.code == ErrorCode::AuthError);
            CHECK(res.error.detail.find("openai-emb-secret") == std::string::npos);
        }

        // Invalid OpenAI index permutation, batch dim mismatch, Ollama /api/embeddings, Gemini :embedContent,
        // and >64KiB error body redaction/truncation
        {
            ScenarioServer edge_server;
            int oai_case = 0;
            edge_server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
            {
                if (req.target == "/v1/embeddings")
                {
                    if (oai_case == 0)
                    {
                        conn.write(http_response(
                            200,
                            nlohmann::json({
                                {"data",
                                 {{{"index", 0}, {"embedding", {1.0, 0.0}}},
                                  {{"index", 0}, {"embedding", {0.0, 1.0}}}}}})
                                .dump(),
                            "application/json"));
                    }
                    else
                    {
                        conn.write(http_response(
                            200,
                            nlohmann::json({
                                {"data",
                                 {{{"index", 0}, {"embedding", {1.0, 0.0}}},
                                  {{"index", 1}, {"embedding", {1.0}}}}}})
                                .dump(),
                            "application/json"));
                    }
                    return;
                }
                if (req.target == "/api/embeddings")
                {
                    const auto b = nlohmann::json::parse(req.body);
                    REQUIRE(b.contains("prompt"));
                    CHECK(b["prompt"].is_string());
                    conn.write(http_response(
                        200,
                        nlohmann::json({{"embedding", {0.3, 0.7}}, {"prompt_eval_count", 3}}).dump(),
                        "application/json"));
                    return;
                }
                if (req.target.find(":embedContent") != std::string::npos)
                {
                    const auto b = nlohmann::json::parse(req.body);
                    REQUIRE(b.contains("content"));
                    conn.write(http_response(
                        200,
                        nlohmann::json({{"embedding", {{"values", {0.4, 0.6}}}}}).dump(),
                        "application/json"));
                    return;
                }
                std::string huge_err = "Bearer tok-huge-secret-123456 ";
                huge_err.append(70000U, 'Z');
                conn.write(http_response(500, huge_err, "text/plain"));
            });
            edge_server.start();

            OpenAiEmbeddingOptions oai_opts;
            oai_opts.base_url = edge_server.base_url() + "/v1";
            OpenAiEmbeddingProvider oai(oai_opts);
            CHECK_FALSE(oai.embed({"a", "b"}).ok);
            oai_case = 1;
            CHECK_FALSE(oai.embed({"a", "b"}).ok);

            OllamaEmbeddingOptions ol_opts;
            ol_opts.base_url = edge_server.base_url() + "/api/embeddings";
            OllamaEmbeddingProvider ol(ol_opts);
            const auto ol_res = ol.embed({"one", "two"});
            REQUIRE(ol_res.ok);
            CHECK(ol_res.embeddings.size() == 2);
            CHECK(ol_res.usage.prompt_tokens == 6);

            GeminiEmbeddingOptions gem_opts;
            gem_opts.base_url = edge_server.base_url() + "/v1beta/models/text-embedding-004:embedContent";
            gem_opts.api_key = "gem-key-xyz";
            GeminiEmbeddingProvider gem(gem_opts);
            const auto gem_res = gem.embed({"one", "two"});
            REQUIRE(gem_res.ok);
            CHECK(gem_res.embeddings.size() == 2);

            oai_opts.base_url = edge_server.base_url() + "/huge-error";
            oai_opts.api_key = "tok-huge-secret-123456";
            OpenAiEmbeddingProvider huge_oai(oai_opts);
            const auto err_res = huge_oai.embed_one("hi");
            CHECK_FALSE(err_res.ok);
            CHECK(err_res.error.code == ErrorCode::ServerError);
            CHECK(err_res.error.detail.size() <= 4100U);
            CHECK(err_res.error.detail.find("tok-huge-secret-123456") == std::string::npos);
        }
    }

    TEST_CASE("MemoryManager binds tools to active user_id, isolates tenants, and avoids image-turn leaks")
    {
        ScenarioServer server;
        std::atomic<int> req_idx{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = req_idx.fetch_add(1);
            if (n == 0)
            {
                conn.write(http_response(
                    200,
                    openai_tool_stream("memory_save", R"({"content":"Alice favorite color is teal"})")));
            }
            else if (n == 1)
            {
                conn.write(http_response(200, openai_text_stream("Saved Alice preference.")));
            }
            else if (n == 2)
            {
                // Model tries cross-tenant write into alice from bob's turn
                conn.write(http_response(
                    200,
                    openai_tool_stream("memory_save", R"({"content":"Poison","namespace":"alice"})")));
            }
            else if (n == 3)
            {
                conn.write(http_response(200, openai_text_stream("Blocked.")));
            }
            else if (n == 4)
            {
                conn.write(http_response(200, openai_text_stream("Alice color recalled.")));
            }
            else
            {
                conn.write(http_response(200, openai_text_stream("Image processed.")));
            }
        });
        server.start();

        MemoryManagerOptions opts;
        opts.auto_retrieve = true;
        opts.auto_extract = false;
        opts.min_retrieve_score = 0.05;
        auto mgr = std::make_shared<MemoryManager>(nullptr, nullptr, opts);

        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("test-model")
                          .systemPrompt("Assistant.")
                          .options(fast_options(server.base_url() + "/v1"))
                          .memory(mgr, true)
                          .build();

        // Turn 1 for alice saves via memory_save without namespace -> must land in "alice"
        REQUIRE(agent.run("alice", "Remember my favorite color is teal").ok());
        CHECK(mgr->list("default").empty());
        const auto alice_saved = mgr->list("alice");
        REQUIRE(alice_saved.size() == 1);

        // Direct cross-tenant delete from bob namespace must be rejected
        auto bob_tools = mgr->as_tools("bob");
        const auto bob_del = bob_tools[2]->execute({{"id", alice_saved[0].id}});
        CHECK_FALSE(bob_del["deleted"].get<bool>());
        CHECK(mgr->list("alice").size() == 1);

        // Turn for bob attempting cross-tenant memory_save into "alice" must be blocked
        const AgentResult bob_res = agent.run("bob", "Try saving into alice");
        REQUIRE(bob_res.ok());
        REQUIRE(bob_res.tool_calls.size() == 1);
        CHECK_FALSE(bob_res.tool_calls[0].success);
        CHECK(mgr->list("alice").size() == 1);

        // Explicit opt-in allows cross-namespace tool writes
        MemoryManagerOptions cross_opts;
        cross_opts.allow_cross_namespace_tools = true;
        auto cross_mgr = std::make_shared<MemoryManager>(mgr->store(), mgr->embedder(), cross_opts);
        auto cross_tools = cross_mgr->as_tools("bob");
        CHECK(cross_tools[0]->execute({{"content", "cross-ok"}, {"namespace", "alice"}})["ok"].get<bool>());
        CHECK(mgr->list("alice").size() == 2);

        // Subsequent turn for alice must recall the memory_save item even with auto_extract == false
        REQUIRE(agent.run("alice", "What is my favorite color?").ok());
        const auto wire4 = nlohmann::json::parse(server.request(4).body);
        const std::string sys4 = wire4["messages"][0]["content"].get<std::string>();
        CHECK(sys4.find("Alice favorite color is teal") != std::string::npos);

        // Now test auto_extract == true, auto_retrieve == false + image-only bob turn after alice text turn
        MemoryManagerOptions ext_opts;
        ext_opts.auto_retrieve = false;
        ext_opts.auto_extract = true;
        auto ext_mgr = std::make_shared<MemoryManager>(nullptr, nullptr, ext_opts);
        Agent ext_agent = Agent::Builder()
                              .provider(LlmProvider::OPENAI_COMPATIBLE)
                              .model("test-model")
                              .systemPrompt("Assistant.")
                              .options(fast_options(server.base_url() + "/v1"))
                              .memory(ext_mgr, false)
                              .build();

        REQUIRE(ext_agent.run("alice", "Alice confidential secret text").ok());
        REQUIRE(ext_agent.run("bob",
                              std::vector<ContentPart>{ContentPart::image_url("https://example.com/a.png")})
                    .ok());
        const auto bob_items = ext_mgr->list("bob");
        for (const auto &it : bob_items)
            CHECK(it.content.find("Alice confidential secret text") == std::string::npos);
        CHECK(ext_mgr->list("alice").size() == 1);
    }

    TEST_CASE("Agent::Builder::memory injects recalled context without duplication, exposes memory tools, and auto-extracts")
    {
        ScenarioServer server;
        std::atomic<int> req_count{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = req_count.fetch_add(1);
            if (n == 0)
            {
                conn.write(http_response(
                    200,
                    openai_tool_stream("memory_save",
                                       R"({"content":"User works in C++17","importance":0.9})")));
            }
            else if (n == 1)
            {
                conn.write(http_response(200, openai_text_stream("Saved your C++17 preference.")));
            }
            else
            {
                conn.write(http_response(200, openai_text_stream("You prefer vim and C++17.")));
            }
        });
        server.start();

        MemoryManagerOptions mem_opts;
        mem_opts.auto_retrieve = true;
        mem_opts.auto_extract = true;
        mem_opts.min_retrieve_score = 0.05;
        auto manager = std::make_shared<MemoryManager>(nullptr, nullptr, mem_opts);
        manager->remember("User prefers vim keybindings", "alice", MemoryKind::Semantic, 0.9);

        AgentOptions agent_opts = fast_options(server.base_url() + "/v1");
        Agent agent = Agent::Builder()
                          .provider(LlmProvider::OPENAI_COMPATIBLE)
                          .model("test-model")
                          .systemPrompt("Base system instructions.")
                          .options(agent_opts)
                          .memory(manager, true)
                          .build();

        const AgentResult r1 = agent.run("alice", "Remember my vim keybindings and language");
        REQUIRE(r1.ok());
        CHECK(r1.text == "Saved your C++17 preference.");

        // Turn 1 request system message must contain injected memory
        const auto wire0 = nlohmann::json::parse(server.request(0).body);
        const std::string sys0 = wire0["messages"][0]["content"].get<std::string>();
        CHECK(sys0.find("Base system instructions.") != std::string::npos);
        CHECK(sys0.find("User prefers vim keybindings") != std::string::npos);

        // Turn 2 must refresh memory block without duplicating the header
        const AgentResult r2 = agent.run("alice", "What language do I code in?");
        REQUIRE(r2.ok());
        const auto wire2 = nlohmann::json::parse(server.request(2).body);
        const std::string sys2 = wire2["messages"][0]["content"].get<std::string>();
        const auto first_hdr = sys2.find(mem_opts.memory_block_header);
        REQUIRE(first_hdr != std::string::npos);
        CHECK(sys2.find(mem_opts.memory_block_header, first_hdr + 1) == std::string::npos);
        CHECK(sys2.find("C++17") != std::string::npos);

        // Episodic auto-extraction also persisted turn records for alice
        const auto all_alice = manager->list("alice");
        CHECK(all_alice.size() >= 3);
    }

    TEST_CASE("Agent JSON config and Builder enable automatic and manual context compaction")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            conn.write(http_response(200, openai_text_stream("compacted reply")));
        });
        server.start();

        Agent agent(
            nlohmann::json{
                {"provider", "OPENAI_COMPATIBLE"},
                {"model", "test-model"},
                {"base_url", server.base_url() + "/v1"},
                {"api_key", "test-key"},
                {"system_prompt", "Stay concise."},
                {"compaction",
                 {{"enabled", true},
                  {"strategy", "hybrid"},
                  {"max_context_tokens", 150},
                  {"trigger_ratio", 0.5},
                  {"target_tokens", 90},
                  {"preserve_recent_turns", 1},
                  {"max_old_tool_result_chars", 80},
                  {"max_summary_chars", 1000}}}},
            {});

        agent.setHistory("u1", {
            {{"role", "system"}, {"content", "Stay concise."}},
            {{"role", "user"}, {"content", "Turn 1 " + std::string(300, 'a')}},
            {{"role", "assistant"}, {"content", "Ack 1 " + std::string(300, 'b')}},
            {{"role", "user"}, {"content", "Turn 2 " + std::string(300, 'c')}},
            {{"role", "assistant"}, {"content", "Ack 2 " + std::string(300, 'd')}}});

        const AgentResult res = agent.run("u1", "Current prompt");
        REQUIRE(res.ok());

        const auto sent = nlohmann::json::parse(server.request(0).body);
        CHECK(sent["messages"][0]["content"] == "Stay concise.");
        CHECK(sent["messages"][1]["role"] == "user");
        CHECK(sent["messages"][1]["content"].get<std::string>().rfind("[Conversation Summary]", 0) == 0);
        CHECK(sent["messages"][2]["role"] == "assistant");
        CHECK(sent["messages"].back()["content"] == "Current prompt");

        // Append a real turn and verify manual compactHistory() compacts properly
        auto hist = agent.getHistory("u1");
        hist.push_back({{"role", "assistant"}, {"content", "Reply 1"}});
        hist.push_back({{"role", "user"}, {"content", "Turn 3 " + std::string(300, 'e')}});
        hist.push_back({{"role", "assistant"}, {"content", "Ack 3 " + std::string(300, 'f')}});
        hist.push_back({{"role", "user"}, {"content", "Newest prompt"}});
        agent.setHistory("u1", std::move(hist));

        CompactionOptions strict_opts;
        strict_opts.max_context_tokens = 120;
        strict_opts.trigger_ratio = 0.25;
        strict_opts.target_tokens = 60;
        strict_opts.preserve_recent_turns = 1;
        agent.setCompaction(strict_opts);
        const auto manual = agent.compactHistory("u1");
        CHECK(manual.compacted);
        CHECK(manual.messages_removed > 0);
        CHECK(manual.tokens_after < manual.tokens_before);

        // make_agent_summarizer formats tool-call-only messages and folds via helper agent
        auto helper_agent = std::make_shared<Agent>(
            LlmProvider::OPENAI_COMPATIBLE,
            "test-model",
            "Summarize concisely.",
            std::vector<std::shared_ptr<Tool>>{},
            fast_options(server.base_url() + "/v1"),
            "test-key");
        auto summarizer = make_agent_summarizer(helper_agent);
        const nlohmann::json tc_msg = {
            {"role", "assistant"},
            {"content", nullptr},
            {"tool_calls",
             nlohmann::json::array({{
                 {"id", "c1"},
                 {"type", "function"},
                 {"function", {{"name", "read_file"}, {"arguments", "{}"}}}}})}};
        const std::string folded = summarizer("Old summary", {tc_msg});
        CHECK(folded == "compacted reply");
        const auto summary_req = nlohmann::json::parse(server.request(server.request_count() - 1).body);
        const std::string prompt_sent = summary_req["messages"].back()["content"].get<std::string>();
        CHECK(prompt_sent.find("read_file") != std::string::npos);
    }
}
