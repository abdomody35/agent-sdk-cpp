#include "doctest.h"

#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"

using namespace agent_sdk;
using namespace agent_sdk::realtime;

namespace
{

template <typename ServerT>
class LoopbackServerGuard
{
public:
    template <typename... Args>
    explicit LoopbackServerGuard(Args &&...args) : server_(std::forward<Args>(args)...)
    {
    }

    ~LoopbackServerGuard() { stop(); }

    ServerT &raw() { return server_; }
    bool stopping() const { return stopping_.load(); }
    int port() const { return port_; }

    void start()
    {
        port_ = server_.bind_to_any_port("127.0.0.1");
        REQUIRE(port_ > 0);
        stopping_.store(false);
        thread_ = std::thread([this]() { server_.listen_after_bind(); });
        server_.wait_until_ready();
    }

    void stop()
    {
        stopping_.store(true);
        server_.stop();
        if (thread_.joinable())
            thread_.join();
    }

private:
    ServerT server_;
    int port_ = 0;
    std::atomic<bool> stopping_{false};
    std::thread thread_;
};

inline bool safe_parse(const std::string &payload, nlohmann::json &out)
{
    try
    {
        out = nlohmann::json::parse(payload);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

} // namespace

TEST_SUITE("realtime websocket contract")
{
    TEST_CASE("OpenAI Realtime bidirectional text, audio, video, auto-tool, and usage over loopback WS")
    {
        std::mutex rec_mutex;
        std::string seen_auth;
        std::string seen_beta;
        std::vector<nlohmann::json> client_frames;

        LoopbackServerGuard<httplib::Server> srv;
        srv.raw().WebSocket(
            "/v1/realtime",
            [&](const httplib::Request &req, httplib::ws::WebSocket &ws)
            {
                {
                    std::lock_guard<std::mutex> lock(rec_mutex);
                    seen_auth = req.get_header_value("Authorization");
                    seen_beta = req.get_header_value("OpenAI-Beta");
                }
                ws.set_read_timeout(std::chrono::milliseconds(100));

                ws.send(nlohmann::json({{"type", "session.created"}, {"event_id", "ev_init"}}).dump());

                int response_create_count = 0;
                while (!srv.stopping() && ws.is_open())
                {
                    std::string payload;
                    const auto rr = ws.read(payload);
                    if (rr == httplib::ws::ReadResult::Timeout)
                        continue;
                    if (rr == httplib::ws::ReadResult::Fail)
                        break;

                    nlohmann::json msg;
                    if (!safe_parse(payload, msg))
                        break;

                    const std::string kind = msg.value("type", "");
                    {
                        std::lock_guard<std::mutex> lock(rec_mutex);
                        client_frames.push_back(msg);
                    }

                    if (kind == "session.update")
                    {
                        ws.send(nlohmann::json({{"type", "session.updated"}}).dump());
                    }
                    else if (kind == "response.create")
                    {
                        ++response_create_count;
                        if (response_create_count == 1)
                        {
                            // Emulate real OpenAI flow: item added + args done + response.done
                            ws.send(nlohmann::json({
                                {"type", "response.output_item.added"},
                                {"item",
                                 {{"id", "item_tc1"},
                                  {"type", "function_call"},
                                  {"call_id", "call_1"},
                                  {"name", "add_nums"}}}})
                                        .dump());
                            ws.send(nlohmann::json({
                                {"type", "response.function_call_arguments.done"},
                                {"item_id", "item_tc1"},
                                {"call_id", "call_1"},
                                {"arguments", R"({"a":20,"b":22})"}})
                                        .dump());
                            ws.send(nlohmann::json({
                                {"type", "response.done"},
                                {"response", {{"id", "resp_call"}, {"status", "completed"}}}})
                                        .dump());
                        }
                        else
                        {
                            ws.send(nlohmann::json({{"type", "response.text.delta"}, {"delta", "42"}}).dump());
                            ws.send(nlohmann::json({
                                {"type", "response.audio.delta"},
                                {"delta", detail::base64_encode("PCMOUT")}})
                                        .dump());
                            ws.send(nlohmann::json({
                                {"type", "response.done"},
                                {"response",
                                 {{"id", "resp_final"},
                                  {"status", "completed"},
                                  {"usage", {{"input_tokens", 14}, {"output_tokens", 8}, {"total_tokens", 22}}}}}})
                                        .dump());
                        }
                    }
                }
            });
        srv.start();

        auto add_tool = makeTool(
            "add_nums",
            "Add two integers",
            make_schema({{"a", {{"type", "integer"}}}, {"b", {{"type", "integer"}}}}, {"a", "b"}),
            [](const nlohmann::json &args)
            {
                return nlohmann::json{{"sum", args["a"].get<int>() + args["b"].get<int>()}};
            });

        RealtimeOptions opts;
        opts.provider = RealtimeProvider::OpenAiRealtime;
        opts.url = "ws://127.0.0.1:" + std::to_string(srv.port()) + "/v1/realtime?model=gpt-4o-realtime-preview";
        opts.model = "gpt-4o-realtime-preview";
        opts.api_key = "sk-loopback-oai-secret";
        opts.system_instructions = "Be concise.";

        RealtimeSession session(opts, {add_tool});
        const RealtimeResult cr = session.connect();
        REQUIRE(cr.ok);

        CHECK(session.send_audio("AUDIO_IN_PCM").ok);
        CHECK(session.commit_audio(false).ok);
        CHECK(session.send_video_frame("PNGDATA", "image/png").ok);
        CHECK(session.send_text("Compute 20+22", true).ok);

        bool saw_session_created = false;
        bool saw_session_updated = false;
        bool saw_tool_call = false;
        std::string collected_text;
        std::string collected_audio;
        std::optional<Usage> done_usage;

        for (int i = 0; i < 40; ++i)
        {
            const auto ev = session.next_event(std::chrono::milliseconds(500));
            if (!ev)
                break;
            if (ev->type == RealtimeEventType::SessionCreated)
                saw_session_created = true;
            else if (ev->type == RealtimeEventType::SessionUpdated)
                saw_session_updated = true;
            else if (ev->type == RealtimeEventType::ToolCall)
                saw_tool_call = true;
            else if (ev->type == RealtimeEventType::TextDelta)
                collected_text += ev->text;
            else if (ev->type == RealtimeEventType::AudioDelta)
                collected_audio += ev->audio_bytes;
            else if (ev->type == RealtimeEventType::ResponseDone && ev->usage.has_value())
            {
                done_usage = ev->usage;
                break;
            }
        }

        session.close();
        srv.stop();

        CHECK(saw_session_created);
        CHECK(saw_session_updated);
        CHECK(saw_tool_call);
        CHECK(collected_text == "42");
        CHECK(collected_audio == "PCMOUT");
        REQUIRE(done_usage.has_value());
        CHECK(done_usage->total_tokens == 22);

        std::lock_guard<std::mutex> lock(rec_mutex);
        CHECK(seen_auth == "Bearer sk-loopback-oai-secret");
        CHECK(seen_beta == "realtime=v1");

        bool saw_init = false;
        bool saw_tool_output = false;
        bool saw_video = false;
        int seen_response_creates = 0;
        for (const auto &f : client_frames)
        {
            if (f.value("type", "") == "session.update")
            {
                saw_init = true;
                REQUIRE(f["session"]["tools"].size() == 1);
                CHECK(f["session"]["tools"][0]["parameters"]["type"] == "object");
                CHECK(f["session"]["tools"][0]["parameters"]["properties"].contains("a"));
            }
            if (f.value("type", "") == "response.create")
                ++seen_response_creates;
            if (f.value("type", "") == "conversation.item.create" && f.contains("item"))
            {
                const std::string itype = f["item"].value("type", "");
                if (itype == "function_call_output")
                {
                    saw_tool_output = true;
                    CHECK(f["item"]["output"].get<std::string>().find("42") != std::string::npos);
                }
                if (itype == "message" && f["item"].contains("content") &&
                    f["item"]["content"][0].value("type", "") == "input_image")
                {
                    saw_video = true;
                }
            }
        }
        CHECK(saw_init);
        CHECK(saw_tool_output);
        CHECK(saw_video);
        CHECK(seen_response_creates == 2);
    }

    TEST_CASE("Gemini Live session handles setup, binary UTF-8 frames, audio/video input, toolResponse, interrupt, and 401 redaction")
    {
        std::mutex rec_mutex;
        std::string seen_google_key;
        bool saw_tool_response = false;
        bool saw_setup = false;
        bool saw_media_chunk = false;

        LoopbackServerGuard<httplib::Server> srv;
        srv.raw().set_pre_routing_handler(
            [](const httplib::Request &req, httplib::Response &res)
            {
                if (req.path == "/unauthorized")
                {
                    res.status = 401;
                    res.set_content(R"({"error":"bad key AIzaSecretLoopback123456"})", "application/json");
                    return httplib::Server::HandlerResponse::Handled;
                }
                return httplib::Server::HandlerResponse::Unhandled;
            });

        srv.raw().WebSocket(
            "/ws/gemini",
            [&](const httplib::Request &req, httplib::ws::WebSocket &ws)
            {
                {
                    std::lock_guard<std::mutex> lock(rec_mutex);
                    seen_google_key = req.get_header_value("x-goog-api-key");
                }
                ws.set_read_timeout(std::chrono::milliseconds(100));

                while (!srv.stopping() && ws.is_open())
                {
                    std::string payload;
                    const auto rr = ws.read(payload);
                    if (rr == httplib::ws::ReadResult::Timeout)
                        continue;
                    if (rr == httplib::ws::ReadResult::Fail)
                        break;

                    nlohmann::json msg;
                    if (!safe_parse(payload, msg))
                        break;

                    if (msg.contains("setup"))
                    {
                        {
                            std::lock_guard<std::mutex> lock(rec_mutex);
                            saw_setup = true;
                        }
                        const std::string ack =
                            nlohmann::json({{"setupComplete", nlohmann::json::object()}}).dump();
                        ws.send(ack.data(), ack.size());
                    }
                    else if (msg.contains("realtimeInput"))
                    {
                        std::lock_guard<std::mutex> lock(rec_mutex);
                        saw_media_chunk = true;
                    }
                    else if (msg.contains("clientContent"))
                    {
                        ws.send(nlohmann::json({{"serverContent", {{"interrupted", true}}}}).dump());
                        ws.send(nlohmann::json({
                            {"toolCall",
                             {{"functionCalls",
                               {{{"id", "g_call_1"},
                                 {"name", "ping_tool"},
                                 {"args", {{"msg", "live"}}}}}}}}})
                                    .dump());
                    }
                    else if (msg.contains("toolResponse"))
                    {
                        {
                            std::lock_guard<std::mutex> lock(rec_mutex);
                            saw_tool_response = true;
                        }
                        const std::string reply = nlohmann::json({
                            {"serverContent",
                             {{"modelTurn",
                               {{"parts",
                                 {{{"text", "Gemini live ok"}},
                                  {{"inlineData",
                                    {{"mimeType", "audio/pcm;rate=24000"},
                                     {"data", detail::base64_encode("GEM_PCM")}}}}}}}},
                              {"turnComplete", true}}},
                            {"usageMetadata",
                             {{"promptTokenCount", 9},
                              {"candidatesTokenCount", 4},
                              {"totalTokenCount", 13}}}})
                                                      .dump();
                        ws.send(reply.data(), reply.size());
                    }
                }
            });

        srv.raw().WebSocket(
            "/drop",
            [](const httplib::Request &, httplib::ws::WebSocket &ws)
            {
                ws.send(nlohmann::json({{"type", "session.created"}}).dump());
                ws.close(httplib::ws::CloseStatus::Normal, "bye");
            });

        srv.start();

        auto ping_tool = makeTool(
            "ping_tool",
            "Ping",
            make_schema({{"msg", {{"type", "string"}}}}, {"msg"}),
            [](const nlohmann::json &args) { return nlohmann::json{{"pong", args["msg"]}}; });

        const std::string ws_base = "ws://127.0.0.1:" + std::to_string(srv.port());

        RealtimeOptions gem;
        gem.provider = RealtimeProvider::GeminiLive;
        gem.url = ws_base + "/ws/gemini";
        gem.model = "gemini-2.0-flash-exp";
        gem.api_key = "AIzaSecretLoopback123456";

        RealtimeSession session(gem, {ping_tool});
        REQUIRE(session.connect().ok);

        CHECK(session.send_audio("RAWPCM").ok);
        CHECK(session.send_video_frame("FRAME", "image/jpeg").ok);
        CHECK(session.send_text("Hello Gemini", true).ok);

        bool saw_setup_done = false;
        bool saw_interrupted = false;
        std::string txt;
        std::string aud;
        std::optional<Usage> usage;
        for (int i = 0; i < 40; ++i)
        {
            const auto ev = session.next_event(std::chrono::milliseconds(500));
            if (!ev)
                break;
            if (ev->type == RealtimeEventType::SessionUpdated)
                saw_setup_done = true;
            else if (ev->type == RealtimeEventType::Interrupted)
                saw_interrupted = true;
            else if (ev->type == RealtimeEventType::TextDelta)
                txt += ev->text;
            else if (ev->type == RealtimeEventType::AudioDelta)
                aud += ev->audio_bytes;
            else if (ev->type == RealtimeEventType::ResponseDone)
            {
                usage = ev->usage;
                break;
            }
        }
        session.close();

        // 401 AuthError and secret redaction check
        RealtimeOptions bad = gem;
        bad.url = ws_base + "/unauthorized";
        RealtimeSession bad_session(bad);
        const RealtimeResult fail_res = bad_session.connect();
        CHECK_FALSE(fail_res.ok);
        REQUIRE(fail_res.error.has_value());
        CHECK(fail_res.error->code == ErrorCode::AuthError);
        CHECK(fail_res.error->http_status == 401);
        CHECK(fail_res.error->message.find("AIzaSecretLoopback123456") == std::string::npos);
        CHECK(fail_res.error->detail.find("AIzaSecretLoopback123456") == std::string::npos);

        // Server-initiated close emits Closed event cleanly
        RealtimeOptions drop_opts;
        drop_opts.provider = RealtimeProvider::OpenAiRealtime;
        drop_opts.url = ws_base + "/drop";
        drop_opts.read_poll_interval = std::chrono::milliseconds(50);
        RealtimeSession drop_session(drop_opts);
        REQUIRE(drop_session.connect().ok);
        bool saw_closed = false;
        for (int i = 0; i < 20; ++i)
        {
            const auto ev = drop_session.next_event(std::chrono::milliseconds(200));
            if (!ev)
                break;
            if (ev->type == RealtimeEventType::Closed)
            {
                saw_closed = true;
                break;
            }
        }
        drop_session.close();
        srv.stop();

        CHECK(saw_setup_done);
        CHECK(saw_interrupted);
        CHECK(txt == "Gemini live ok");
        CHECK(aud == "GEM_PCM");
        REQUIRE(usage.has_value());
        CHECK(usage->total_tokens == 13);
        CHECK(saw_closed);

        std::lock_guard<std::mutex> lock(rec_mutex);
        CHECK(seen_google_key == "AIzaSecretLoopback123456");
        CHECK(saw_setup);
        CHECK(saw_media_chunk);
        CHECK(saw_tool_response);
    }

#ifdef CPPHTTPLIB_SSL_ENABLED
    TEST_CASE("wss:// transport enforces TLS certificate verification and accepts pinned CA or opt-out")
    {
        const std::string cert = std::string(AGENT_SDK_TEST_CERT_DIR) + "/cert.pem";
        const std::string key = std::string(AGENT_SDK_TEST_CERT_DIR) + "/key.pem";
        LoopbackServerGuard<httplib::SSLServer> tls_srv(cert.c_str(), key.c_str());
        REQUIRE(tls_srv.raw().is_valid());

        tls_srv.raw().WebSocket(
            "/wss",
            [&](const httplib::Request &, httplib::ws::WebSocket &ws)
            {
                ws.set_read_timeout(std::chrono::milliseconds(100));
                ws.send(nlohmann::json({{"type", "response.text.delta"}, {"delta", "tls-ok"}}).dump());
                while (!tls_srv.stopping() && ws.is_open())
                {
                    std::string payload;
                    const auto rr = ws.read(payload);
                    if (rr == httplib::ws::ReadResult::Fail)
                        break;
                }
            });
        tls_srv.start();

        const std::string wss_url =
            "wss://127.0.0.1:" + std::to_string(tls_srv.port()) + "/wss";

        // Default verify_ssl == true must reject self-signed server cert
        {
            RealtimeOptions opts;
            opts.provider = RealtimeProvider::OpenAiRealtime;
            opts.url = wss_url;
            RealtimeSession rejected(opts);
            const RealtimeResult res = rejected.connect();
            CHECK_FALSE(res.ok);
            REQUIRE(res.error.has_value());
            CHECK(res.error->code == ErrorCode::NetworkError);
        }

        // Pinned CA cert succeeds
        {
            RealtimeOptions opts;
            opts.provider = RealtimeProvider::OpenAiRealtime;
            opts.url = wss_url;
            opts.http.ca_cert_path = cert;
            RealtimeSession pinned(opts);
            REQUIRE(pinned.connect().ok);
            const auto ev = pinned.next_event(std::chrono::milliseconds(500));
            REQUIRE(ev.has_value());
            CHECK(ev->type == RealtimeEventType::TextDelta);
            CHECK(ev->text == "tls-ok");
            pinned.close();
        }

        // Explicit verify_ssl = false succeeds
        {
            RealtimeOptions opts;
            opts.provider = RealtimeProvider::OpenAiRealtime;
            opts.url = wss_url;
            opts.http.verify_ssl = false;
            RealtimeSession insecure(opts);
            REQUIRE(insecure.connect().ok);
            const auto ev = insecure.next_event(std::chrono::milliseconds(500));
            REQUIRE(ev.has_value());
            CHECK(ev->text == "tls-ok");
            insecure.close();
        }

        tls_srv.stop();
    }
#endif
}
