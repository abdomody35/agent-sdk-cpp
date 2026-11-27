#include "doctest.h"
#include "protocol_helpers.hpp"
#include "scenario_server.hpp"

#include <atomic>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"

using namespace agent_sdk;
using namespace agent_sdk_test;

namespace
{

std::shared_ptr<Tool> multimodal_screenshot_tool(const std::string &tool_name = "take_screenshot")
{
    return makeTool(
        tool_name, "Capture a PNG screenshot",
        make_schema({{"target", {{"type", "string"}}}}, {"target"}),
        [](const nlohmann::json &args)
        {
            return make_multimodal_tool_result(
                {ContentPart::make_text("Captured " + args.value("target", std::string{})),
                 ContentPart::image_bytes("PNG_BYTES", "image/png")},
                true,
                {{"target", args.value("target", std::string{})}});
        });
}

std::vector<ContentPart> sample_user_parts()
{
    return {
        ContentPart::make_text("Inspect these attachments"),
        ContentPart::image_bytes("IMG", "image/png", "high"),
        ContentPart::image_url("https://example.com/pic.jpg"),
        ContentPart::pdf_bytes("%PDF", "report.pdf"),
        ContentPart::audio_bytes("RIFF", "audio/wav")};
}

} // namespace

TEST_SUITE("multimodal contract")
{
    TEST_CASE("OpenAI Chat, Azure, and Responses handle multimodal parts, audio fallback, and FileUri filtering")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = calls.fetch_add(1);
            if (n == 0 || n == 2)
            {
                conn.write(http_response(
                    200,
                    openai_multi_tool_stream({
                        {"take_screenshot", R"({"target":"home"})"},
                        {"echo_text", R"({"text":"ok"})"}})));
            }
            else
            {
                conn.write(http_response(200, openai_text_stream("inspected")));
            }
        });
        server.start();

        auto echo_text = makeTool(
            "echo_text", "Echo text",
            make_schema({{"text", {{"type", "string"}}}}, {"text"}),
            [](const nlohmann::json &args)
            {
                return nlohmann::json{{"echo", args.value("text", std::string{})}};
            });

        {
            auto agent = make_openai_agent(
                server.base_url(), {multimodal_screenshot_tool(), echo_text});
            auto parts = sample_user_parts();
            parts.push_back(ContentPart::audio_bytes("OGG", "audio/ogg"));
            parts.push_back(ContentPart::file_uri("s3://bucket/data.csv", "text/csv"));
            parts.push_back(ContentPart::file_uri("file-openai-123"));
            const AgentResult res = agent.run("u1", parts);
            CHECK(res.ok());
            CHECK(res.text == "inspected");

            const auto req0 = nlohmann::json::parse(server.request(0).body);
            const auto &user_content = req0["messages"][1]["content"];
            REQUIRE(user_content.is_array());
            REQUIRE(user_content.size() == 8);
            CHECK(user_content[0] == nlohmann::json{{"type", "text"}, {"text", "Inspect these attachments"}});
            CHECK(user_content[1]["type"] == "image_url");
            CHECK(user_content[1]["image_url"]["url"] == "data:image/png;base64,SU1H");
            CHECK(user_content[1]["image_url"]["detail"] == "high");
            CHECK(user_content[2]["image_url"]["url"] == "https://example.com/pic.jpg");
            CHECK(user_content[3]["type"] == "file");
            CHECK(user_content[3]["file"]["filename"] == "report.pdf");
            CHECK(user_content[4]["type"] == "input_audio");
            CHECK(user_content[4]["input_audio"]["format"] == "wav");
            CHECK(user_content[5]["type"] == "text");
            CHECK(user_content[6]["type"] == "text");
            CHECK(user_content[6]["text"] == "[file_uri: s3://bucket/data.csv]");
            CHECK(user_content[7]["type"] == "file");
            CHECK(user_content[7]["file"]["file_id"] == "file-openai-123");

            const auto req1 = nlohmann::json::parse(server.request(1).body);
            REQUIRE(req1["messages"].size() == 6);
            CHECK(req1["messages"][3]["role"] == "tool");
            CHECK_FALSE(req1["messages"][3].contains("content_parts"));
            CHECK(req1["messages"][4]["role"] == "tool");
            CHECK(req1["messages"][5]["role"] == "user");
            CHECK(req1["messages"][5]["content"][1]["type"] == "image_url");
        }

        {
            auto azure = make_azure_agent(
                server.base_url(), {multimodal_screenshot_tool(), echo_text});
            const AgentResult res = azure.run("u1", {
                ContentPart::image_bytes("AZ", "image/png"),
                ContentPart::file_uri("mem://notes/readme", "text/plain")});
            CHECK(res.ok());
            const auto req2 = nlohmann::json::parse(server.request(2).body);
            CHECK(req2["messages"][1]["content"][0]["type"] == "image_url");
            CHECK(req2["messages"][1]["content"][1]["type"] == "text");
            const auto req3 = nlohmann::json::parse(server.request(3).body);
            CHECK(req3["messages"][3]["role"] == "tool");
            CHECK(req3["messages"][5]["role"] == "user");
        }
    }

    TEST_CASE("OpenAI Responses encodes input_* blocks, non-HTTP FileUri fallback, and multimodal tool output")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = calls.fetch_add(1);
            if (n == 0)
            {
                conn.write(http_response(
                    200,
                    responses_tool_stream("take_screenshot", R"({"target":"nav"})", "fc_1")));
            }
            else
            {
                conn.write(http_response(200, responses_text_stream("responses ok")));
            }
        });
        server.start();

        auto agent = make_responses_agent(server.base_url(), {multimodal_screenshot_tool()});
        auto parts = sample_user_parts();
        parts.push_back(ContentPart::file_uri("gs://bucket/data.pdf", "application/pdf"));
        parts.push_back(ContentPart::file_uri("https://example.com/manual.pdf", "application/pdf"));
        parts.push_back(ContentPart::file_uri("file-resp-99"));
        const AgentResult res = agent.run("u", parts);
        CHECK(res.ok());
        CHECK(res.text == "responses ok");

        const auto req0 = nlohmann::json::parse(server.request(0).body);
        const auto &content = req0["input"][0]["content"];
        REQUIRE(content.size() == 8);
        CHECK(content[0]["type"] == "input_text");
        CHECK(content[1]["type"] == "input_image");
        CHECK(content[1]["image_url"] == "data:image/png;base64,SU1H");
        CHECK(content[3]["type"] == "input_file");
        CHECK(content[4]["type"] == "input_audio");
        CHECK(content[5]["type"] == "input_text");
        CHECK(content[5]["text"] == "[file_uri: gs://bucket/data.pdf]");
        CHECK(content[6]["type"] == "input_file");
        CHECK(content[6]["file_url"] == "https://example.com/manual.pdf");
        CHECK(content[7]["type"] == "input_file");
        CHECK(content[7]["file_id"] == "file-resp-99");

        const auto req1 = nlohmann::json::parse(server.request(1).body);
        const auto &tool_out = req1["input"].back();
        CHECK(tool_out["type"] == "function_call_output");
        REQUIRE(tool_out["output"].is_array());
        CHECK(tool_out["output"][1]["type"] == "input_image");
    }

    TEST_CASE("Anthropic and Vertex Claude normalize images/documents, skip empty text, and encode tool_result arrays")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = calls.fetch_add(1);
            if (n == 0 || n == 2)
            {
                conn.write(http_response(
                    200,
                    anthropic_tool_stream("take_screenshot", R"({"target":"dash"})", "toolu_1")));
            }
            else
            {
                conn.write(http_response(200, anthropic_text_stream("claude ok")));
            }
        });
        server.start();

        {
            auto agent = make_anthropic_agent(server.base_url(), {multimodal_screenshot_tool()});
            const AgentResult res = agent.run("u", {
                ContentPart::make_text(""),
                ContentPart::make_text("Review"),
                ContentPart::image_bytes("IMG", "image/jpg;charset=binary"),
                ContentPart::pdf_bytes("%PDF", "spec.pdf"),
                ContentPart::document_bytes("hello txt", "text/plain", "note.txt"),
                ContentPart::document_bytes("a,b\n1,2", "text/csv", "grid.csv")});
            CHECK(res.ok());

            const auto req0 = nlohmann::json::parse(server.request(0).body);
            const auto &blocks = req0["messages"][0]["content"];
            REQUIRE(blocks.size() == 5);
            CHECK(blocks[0]["type"] == "text");
            CHECK(blocks[0]["text"] == "Review");
            CHECK(blocks[1]["type"] == "image");
            CHECK(blocks[1]["source"]["type"] == "base64");
            CHECK(blocks[1]["source"]["media_type"] == "image/jpeg");
            CHECK(blocks[2]["type"] == "document");
            CHECK(blocks[2]["source"]["type"] == "base64");
            CHECK(blocks[2]["title"] == "spec.pdf");
            CHECK(blocks[3]["type"] == "document");
            CHECK(blocks[3]["source"]["type"] == "text");
            CHECK(blocks[3]["source"]["media_type"] == "text/plain");
            CHECK(blocks[3]["source"]["data"] == "hello txt");
            CHECK(blocks[4]["type"] == "text");

            const auto req1 = nlohmann::json::parse(server.request(1).body);
            const auto &tool_res = req1["messages"][2]["content"][0];
            CHECK(tool_res["type"] == "tool_result");
            REQUIRE(tool_res["content"].is_array());
            CHECK(tool_res["content"][1]["type"] == "image");
        }

        {
            auto vertex_claude = make_vertex_agent(
                server.base_url(), "claude-sonnet-4-5@20250929", {multimodal_screenshot_tool()});
            CHECK(vertex_claude.run("u", {ContentPart::image_url("https://example.com/a.png")}).ok());
            const auto req2 = nlohmann::json::parse(server.request(2).body);
            CHECK(req2["messages"][0]["content"][0]["source"]["type"] == "url");
        }
    }

    TEST_CASE("Gemini and Vertex Gemini handle presigned URLs and contiguous multi-tool functionResponse batches")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            const int n = calls.fetch_add(1);
            if (n == 0 || n == 2)
            {
                const nlohmann::json multi_fc = {
                    {"candidates",
                     {{{"content",
                        {{"role", "model"},
                         {"parts",
                          {{{"functionCall", {{"id", "c1"}, {"name", "take_screenshot"}, {"args", {{"target", "map"}}}}}},
                           {{"functionCall", {{"id", "c2"}, {"name", "echo_note"}, {"args", nlohmann::json::object()}}}}}}}},
                       {"finishReason", "STOP"},
                       {"index", 0}}}}};
                conn.write(http_response(200, sse(multi_fc)));
            }
            else
            {
                conn.write(http_response(200, gemini_text_stream("gemini ok")));
            }
        });
        server.start();

        auto echo_note = makeTool(
            "echo_note", "Echo note", make_schema({}),
            [](const nlohmann::json &) { return nlohmann::json{{"status", "noted"}}; });

        {
            auto agent = make_gemini_agent(
                server.base_url(), {multimodal_screenshot_tool(), echo_note});
            const AgentResult res = agent.run("u", {
                ContentPart::make_text("Analyze"),
                ContentPart::image_url("https://cdn.example.com/pic.png?X-Goog-Signature=abc"),
                ContentPart::file_uri("gs://bucket/doc.pdf")});
            CHECK(res.ok());

            const auto req0 = nlohmann::json::parse(server.request(0).body);
            const auto &parts = req0["contents"][0]["parts"];
            REQUIRE(parts.size() == 3);
            CHECK(parts[0]["text"] == "Analyze");
            CHECK(parts[1]["fileData"]["mimeType"] == "image/png");
            CHECK(parts[2]["fileData"]["fileUri"] == "gs://bucket/doc.pdf");
            CHECK(parts[2]["fileData"]["mimeType"] == "application/pdf");

            const auto req1 = nlohmann::json::parse(server.request(1).body);
            const auto &tool_parts = req1["contents"][2]["parts"];
            REQUIRE(tool_parts.size() == 3);
            CHECK(tool_parts[0].contains("functionResponse"));
            CHECK(tool_parts[1].contains("functionResponse"));
            CHECK(tool_parts[2]["inlineData"]["mimeType"] == "image/png");
        }

        {
            auto vertex_gemini = make_vertex_agent(
                server.base_url(), "gemini-2.5-flash",
                {multimodal_screenshot_tool(), echo_note});
            const AgentResult res = vertex_gemini.run("u", {
                ContentPart::image_bytes("VG", "image/jpg"),
                ContentPart::file_uri("gs://vertex-bucket/spec.pdf")});
            CHECK(res.ok());

            const auto req2 = nlohmann::json::parse(server.request(2).body);
            const auto &vparts = req2["contents"][0]["parts"];
            REQUIRE(vparts.size() == 2);
            CHECK(vparts[0]["inlineData"]["mimeType"] == "image/jpeg");
            CHECK(vparts[1]["fileData"]["mimeType"] == "application/pdf");
        }
    }

    TEST_CASE("Bedrock, Ollama, and Cohere handle multimodal user parts and tool outputs")
    {
        ScenarioServer server;
        std::atomic<int> calls{0};
        server.set_handler([&](const ScenarioRequest &req, RawConnection &conn)
        {
            const int n = calls.fetch_add(1);
            if (req.target.find("/converse-stream") != std::string::npos)
            {
                if (n == 0)
                {
                    conn.write(http_response(
                        200,
                        bedrock_tool_stream("take_screenshot", R"({"target":"bed"})", "tool_b1"),
                        "application/vnd.amazon.eventstream"));
                }
                else
                {
                    conn.write(http_response(
                        200, bedrock_text_stream("bedrock ok"),
                        "application/vnd.amazon.eventstream"));
                }
            }
            else if (req.target.find("/api/chat") != std::string::npos)
            {
                if (n == 2)
                {
                    conn.write(http_response(
                        200,
                        ollama_tool_stream("mixed_media", nlohmann::json::object()),
                        "application/x-ndjson"));
                }
                else
                {
                    conn.write(http_response(200, ollama_text_stream("ollama ok"), "application/x-ndjson"));
                }
            }
            else
            {
                if (n == 4)
                {
                    conn.write(http_response(
                        200,
                        cohere_tool_stream("take_screenshot", R"({"target":"coh"})", "call_coh1")));
                }
                else
                {
                    conn.write(http_response(200, cohere_text_stream("cohere ok")));
                }
            }
        });
        server.start();

        auto mixed_media = makeTool(
            "mixed_media", "Return image and PDF", make_schema({}),
            [](const nlohmann::json &)
            {
                return make_multimodal_tool_result({
                    ContentPart::make_text("mixed"),
                    ContentPart::image_bytes("OL2", "image/png"),
                    ContentPart::pdf_bytes("%PDF", "attached.pdf"),
                    ContentPart::file_uri("mem://doc/1")});
            });

        {
            auto bedrock = make_bedrock_agent(server.base_url(), {multimodal_screenshot_tool()});
            const AgentResult res = bedrock.run("u", {
                ContentPart::make_text(""),
                ContentPart::make_text("Read doc"),
                ContentPart::image_bytes("BIMG", "image/jpeg"),
                ContentPart::pdf_bytes("%PDF", ""),
                ContentPart::pdf_bytes("%PDF", ""),
                ContentPart::file_uri("s3://bucket/chart.png", "image/png")});
            CHECK(res.ok());

            const auto req0 = nlohmann::json::parse(server.request(0).body);
            const auto &content = req0["messages"][0]["content"];
            REQUIRE(content.size() == 5);
            CHECK(content[0]["text"] == "Read doc");
            CHECK(content[1]["image"]["format"] == "jpeg");
            CHECK(content[2]["document"]["name"] == "document");
            CHECK(content[3]["document"]["name"] == "document-2");
            CHECK(content[4]["image"]["source"]["s3Location"]["uri"] == "s3://bucket/chart.png");

            const auto req1 = nlohmann::json::parse(server.request(1).body);
            const auto &tool_res = req1["messages"][2]["content"][0]["toolResult"]["content"];
            REQUIRE(tool_res.size() >= 2);
            CHECK(tool_res[1].contains("image"));
        }

        {
            auto ollama = make_ollama_agent(server.base_url(), {mixed_media});
            const AgentResult res = ollama.run("u", {
                ContentPart::make_text("Look"),
                ContentPart::image_bytes("OLIMG", "image/png")});
            CHECK(res.ok());

            const auto req2 = nlohmann::json::parse(server.request(2).body);
            CHECK(req2["messages"][1]["content"] == "Look");
            CHECK(req2["messages"][1]["images"].size() == 1);

            const auto req3 = nlohmann::json::parse(server.request(3).body);
            const auto &companion = req3["messages"].back();
            CHECK(companion["role"] == "user");
            CHECK(companion["images"].size() == 1);
            CHECK(companion["content"].get<std::string>().find("attached.pdf") != std::string::npos);
            CHECK(companion["content"].get<std::string>().find("mem://doc/1") != std::string::npos);
        }

        {
            auto cohere = make_cohere_agent(server.base_url(), {multimodal_screenshot_tool()});
            const AgentResult res = cohere.run("u", {
                ContentPart::make_text("Describe"),
                ContentPart::image_bytes("COIMG", "image/png")});
            CHECK(res.ok());

            const auto req4 = nlohmann::json::parse(server.request(4).body);
            CHECK(req4["messages"][1]["content"][1]["type"] == "image_url");

            const auto req5 = nlohmann::json::parse(server.request(5).body);
            const auto &companion = req5["messages"].back();
            CHECK(companion["role"] == "user");
            REQUIRE(companion["content"].is_array());
            CHECK(companion["content"][1]["type"] == "image_url");
        }
    }

    TEST_CASE("runStream with ContentPart vector and getHistory/setHistory preservation")
    {
        ScenarioServer server;
        server.set_handler([&](const ScenarioRequest &, RawConnection &conn)
        {
            conn.write(http_response(200, openai_text_stream("streamed ok")));
        });
        server.start();

        auto agent = make_openai_agent(server.base_url());
        std::vector<StreamChunk> chunks;
        const AgentResult res = agent.runStream(
            "u",
            {ContentPart::make_text("Hello"), ContentPart::image_bytes("ABC", "image/png")},
            [&](const StreamChunk &c) { chunks.push_back(c); });
        CHECK(res.ok());
        REQUIRE(!chunks.empty());
        CHECK(chunks.back().type == StreamChunk::DONE);

        const nlohmann::json saved = agent.getHistory("u");
        auto agent2 = make_openai_agent(server.base_url());
        agent2.setHistory("u2", saved);
        CHECK(agent2.run("u2", "Follow up").ok());
        const auto req1 = nlohmann::json::parse(server.request(1).body);
        CHECK(req1["messages"][1]["content"][1]["type"] == "image_url");
    }
}
