#include "doctest.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <vector>

#include "agent_sdk/agent_sdk.hpp"

using namespace agent_sdk;
using namespace agent_sdk::realtime;

namespace
{

class MockWsTransport : public WebSocketTransport
{
public:
    RealtimeResult connect(const std::string &url,
                           const std::map<std::string, std::string> &headers,
                           const RealtimeOptions &) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        connected_url = url;
        connect_headers = headers;
        open_ = true;
        return connect_result_;
    }

    WsReadResult read() override
    {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [&]() { return !open_ || !incoming_.empty(); });
        if (!incoming_.empty())
        {
            WsReadResult next = std::move(incoming_.front());
            incoming_.pop_front();
            return next;
        }
        WsReadResult closed;
        closed.status = WsReadStatus::Closed;
        return closed;
    }

    RealtimeResult send_text(const std::string &text) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!open_)
        {
            return RealtimeResult::failure(
                detail_realtime::make_error(ErrorCode::NetworkError, "closed"));
        }
        sent_texts.push_back(text);
        cv_.notify_all();
        return RealtimeResult::success();
    }

    RealtimeResult send_binary(const std::string &data) override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!open_)
        {
            return RealtimeResult::failure(
                detail_realtime::make_error(ErrorCode::NetworkError, "closed"));
        }
        sent_binaries.push_back(data);
        cv_.notify_all();
        return RealtimeResult::success();
    }

    void close() override
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            open_ = false;
        }
        cv_.notify_all();
    }

    bool is_open() const override
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return open_;
    }

    void push_incoming(WsReadResult r)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            incoming_.push_back(std::move(r));
        }
        cv_.notify_all();
    }

    bool wait_for_sent_count(std::size_t expected, std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        return cv_.wait_for(lock, timeout, [&]() { return sent_texts.size() >= expected; });
    }

    std::vector<std::string> snapshot_sent_texts() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return sent_texts;
    }

    std::string connected_url;
    std::map<std::string, std::string> connect_headers;
    std::vector<std::string> sent_texts;
    std::vector<std::string> sent_binaries;

private:
    RealtimeResult connect_result_ = RealtimeResult::success();
    mutable std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<WsReadResult> incoming_;
    bool open_ = false;
};

} // namespace

TEST_SUITE("realtime protocol and session unit")
{
    TEST_CASE("RealtimeProvider, AudioFormat, and RealtimeOptions validation")
    {
        CHECK(std::string(to_string(RealtimeProvider::OpenAiRealtime)) == "openai_realtime");
        CHECK(std::string(to_string(RealtimeProvider::GeminiLive)) == "gemini_live");
        CHECK(std::string(to_string(RealtimeEventType::UsageUpdate)) == "usage_update");
        CHECK(realtime_provider_from_string("openai") == RealtimeProvider::OpenAiRealtime);
        CHECK(realtime_provider_from_string("gemini_live") == RealtimeProvider::GeminiLive);
        CHECK_THROWS_AS(realtime_provider_from_string("unknown"), std::invalid_argument);

        CHECK(std::string(to_string(AudioFormat::Pcm16)) == "pcm16");
        CHECK(std::string(to_string(AudioFormat::G711Ulaw)) == "g711_ulaw");
        CHECK(std::string(to_string(AudioFormat::G711Alaw)) == "g711_alaw");

        RealtimeOptions opts;
        CHECK(opts.voice.empty());
        CHECK(opts.read_poll_interval == std::chrono::milliseconds(250));
        CHECK_NOTHROW(opts.validate());

        {
            auto bad = opts;
            bad.model.clear();
            CHECK_THROWS_AS(bad.validate(), std::invalid_argument);
        }
        {
            auto bad = opts;
            bad.input_audio_sample_rate = 0;
            CHECK_THROWS_AS(bad.validate(), std::invalid_argument);
        }
        {
            auto bad = opts;
            bad.temperature = 3.0;
            CHECK_THROWS_AS(bad.validate(), std::invalid_argument);
        }
        {
            auto bad = opts;
            bad.max_event_queue_size = 0;
            CHECK_THROWS_AS(bad.validate(), std::invalid_argument);
        }
        {
            auto bad = opts;
            bad.max_frame_bytes = 0;
            CHECK_THROWS_AS(bad.validate(), std::invalid_argument);
        }
        {
            auto bad = opts;
            bad.max_frame_bytes = 17ULL * 1024ULL * 1024ULL;
            CHECK_THROWS_AS(bad.validate(), std::invalid_argument);
        }
        {
            auto bad = opts;
            bad.extra_session_config = nlohmann::json::array();
            CHECK_THROWS_AS(bad.validate(), std::invalid_argument);
        }

        // ToolRegistry validation rejects null, empty-name, and duplicate tools
        auto good_tool = makeTool("t1", "ok", make_schema({}), [](const nlohmann::json &) { return nlohmann::json::object(); });
        auto bad_empty = makeTool("", "empty", make_schema({}), [](const nlohmann::json &) { return nlohmann::json::object(); });
        auto dup_tool = makeTool("t1", "dup", make_schema({}), [](const nlohmann::json &) { return nlohmann::json::object(); });
        CHECK_THROWS_AS(RealtimeSession(opts, {nullptr}), std::invalid_argument);
        CHECK_THROWS_AS(RealtimeSession(opts, {bad_empty}), std::invalid_argument);
        CHECK_THROWS_AS(RealtimeSession(opts, {good_tool, dup_tool}), std::invalid_argument);
    }

    TEST_CASE("URL normalization handles missing paths, slashes inside query strings, empty hosts, and schemes")
    {
        std::string scheme;
        std::string err;
        CHECK(detail_realtime::normalize_ws_url("ws://127.0.0.1:8080", scheme, err) ==
              "ws://127.0.0.1:8080/");
        CHECK(scheme == "ws");
        CHECK(err.empty());

        CHECK(detail_realtime::normalize_ws_url("ws://example.com?next=a/b", scheme, err) ==
              "ws://example.com/?next=a/b");
        CHECK(scheme == "ws");
        CHECK(err.empty());

        CHECK(detail_realtime::normalize_ws_url("WSS://example.com?a=1#frag", scheme, err) ==
              "wss://example.com/?a=1");
        CHECK(scheme == "wss");

        CHECK(detail_realtime::normalize_ws_url("ws://", scheme, err).empty());
        CHECK_FALSE(err.empty());

        CHECK(detail_realtime::normalize_ws_url("wss://", scheme, err).empty());
        CHECK_FALSE(err.empty());

        CHECK(detail_realtime::normalize_ws_url("https://example.com/rt", scheme, err).empty());
        CHECK_FALSE(err.empty());
    }

    TEST_CASE("OpenAI Realtime and Gemini Live codecs unwrap schemas, merge configs safely, bound errors, and avoid UB")
    {
        auto tool = makeTool(
            "get_weather",
            "Fetch weather",
            make_schema({{"city", {{"type", "string"}}}}, {"city"}),
            [](const nlohmann::json &args) { return nlohmann::json{{"city", args["city"]}, {"temp", 22}}; });
        auto empty_tool = makeTool(
            "get_time",
            "Get current time",
            make_schema({}),
            [](const nlohmann::json &) { return nlohmann::json{{"time", "12:00"}}; });

        // OpenAI Realtime
        {
            RealtimeOptions oai;
            oai.provider = RealtimeProvider::OpenAiRealtime;
            oai.model = "gpt-4o-realtime-preview";
            oai.api_key = "sk-realtime-secret-test-9999";
            oai.system_instructions = "Be concise.";
            oai.emit_raw_events = true;
            detail::register_secret(oai.api_key);

            const auto headers = detail_realtime::build_connect_headers(oai);
            CHECK(headers.at("Authorization") == "Bearer sk-realtime-secret-test-9999");
            CHECK(headers.at("OpenAI-Beta") == "realtime=v1");

            const auto init = detail_realtime::encode_session_init(oai, {tool});
            CHECK(init["type"] == "session.update");
            CHECK(init["session"]["voice"] == "alloy");
            CHECK(init["session"]["instructions"] == "Be concise.");
            REQUIRE(init["session"]["tools"].size() == 1);
            CHECK(init["session"]["tools"][0]["name"] == "get_weather");
            CHECK(init["session"]["tools"][0]["parameters"]["type"] == "object");
            REQUIRE(init["session"]["tools"][0]["parameters"]["properties"].contains("city"));

            const auto text_frames = detail_realtime::encode_text_turn(oai, "hello", true);
            REQUIRE(text_frames.size() == 2);
            CHECK(text_frames[0]["type"] == "conversation.item.create");
            CHECK(text_frames[1]["type"] == "response.create");

            const std::string pcm = "\x01\x02\x03\x04";
            const auto audio_frame = detail_realtime::encode_audio_chunk(oai, pcm);
            CHECK(audio_frame["type"] == "input_audio_buffer.append");
            std::string decoded_pcm;
            REQUIRE(detail::base64_decode(audio_frame["audio"].get<std::string>(), decoded_pcm));
            CHECK(decoded_pcm == pcm);

            const auto video_frame = detail_realtime::encode_video_frame(oai, "JPEG", "image/jpeg");
            CHECK(video_frame["item"]["content"][0]["type"] == "input_image");
            CHECK(video_frame["item"]["content"][0]["image_url"].get<std::string>().rfind(
                      "data:image/jpeg;base64,", 0) == 0);

            std::vector<RealtimeEvent> events;
            detail_realtime::decode_server_message(
                oai,
                {{"type", "response.audio.delta"},
                 {"delta", detail::base64_encode(pcm)},
                 {"response_id", "r1"}},
                events);
            REQUIRE(events.size() == 1);
            CHECK(events[0].type == RealtimeEventType::AudioDelta);
            CHECK(events[0].audio_bytes == pcm);

            // Invalid base64 emits Error(InvalidResponse)
            events.clear();
            detail_realtime::decode_server_message(
                oai, {{"type", "response.audio.delta"}, {"delta", "!!!"}}, events);
            REQUIRE(events.size() == 1);
            CHECK(events[0].type == RealtimeEventType::Error);
            CHECK(events[0].error->code == ErrorCode::InvalidResponse);

            // Error events redact and bound huge error messages
            events.clear();
            const std::string huge_msg =
                "bad key sk-realtime-secret-test-9999 " + std::string(10000, 'X');
            detail_realtime::decode_server_message(
                oai, {{"type", "error"}, {"error", {{"message", huge_msg}}}}, events);
            REQUIRE(events.size() == 1);
            CHECK(events[0].type == RealtimeEventType::Error);
            CHECK(events[0].error->message.find("sk-realtime-secret-test-9999") == std::string::npos);
            CHECK(events[0].error->message.size() <= 4100U);

            // OpenAI item_id -> name tracking when .done omits "name"
            events.clear();
            std::map<std::string, std::string> item_names;
            detail_realtime::decode_server_message(
                oai,
                {{"type", "response.output_item.added"},
                 {"item", {{"id", "item_42"}, {"type", "function_call"}, {"call_id", "call_42"}, {"name", "get_weather"}}}},
                events,
                &item_names);
            detail_realtime::decode_server_message(
                oai,
                {{"type", "response.function_call_arguments.done"},
                 {"item_id", "item_42"},
                 {"call_id", "call_42"},
                 {"arguments", R"({"city":"Giza"})"}},
                events,
                &item_names);
            REQUIRE(events.size() == 2);
            REQUIRE(events[1].tool_call.has_value());
            CHECK(events[1].tool_call->name == "get_weather");
            CHECK(events[1].tool_arguments_valid);

            // Saturating usage addition avoids signed overflow UB
            events.clear();
            const std::int64_t big_tok = std::numeric_limits<int>::max();
            detail_realtime::decode_server_message(
                oai,
                {{"type", "response.done"},
                 {"response",
                  {{"id", "r_big"},
                   {"usage", {{"input_tokens", big_tok}, {"output_tokens", big_tok}}}}}},
                events);
            REQUIRE(events.size() == 1);
            REQUIRE(events[0].usage.has_value());
            CHECK(events[0].usage->total_tokens == std::numeric_limits<int>::max());
        }

        // Gemini Live
        {
            RealtimeOptions gem;
            gem.provider = RealtimeProvider::GeminiLive;
            gem.model = "gemini-2.0-flash-exp";
            gem.api_key = "AIzaTestGeminiRealtimeKey123456";
            gem.system_instructions = "Speak clearly.";
            gem.extra_session_config = {{"generationConfig", {{"topP", 0.9}}}};

            const auto init = detail_realtime::encode_session_init(gem, {tool, empty_tool});
            CHECK(init["setup"]["model"] == "models/gemini-2.0-flash-exp");
            CHECK(init["setup"]["generationConfig"]["responseModalities"] ==
                  nlohmann::json::array({"AUDIO"}));
            CHECK(init["setup"]["generationConfig"]["topP"] == doctest::Approx(0.9));
            CHECK_FALSE(init["setup"]["generationConfig"].contains("speechConfig"));
            CHECK(init["setup"].contains("outputAudioTranscription"));
            CHECK(init["setup"].contains("inputAudioTranscription"));

            const auto &decls = init["setup"]["tools"][0]["functionDeclarations"];
            REQUIRE(decls.size() == 2);
            CHECK(decls[0]["name"] == "get_weather");
            CHECK(decls[0]["parameters"]["type"] == "object");
            REQUIRE(decls[0]["parameters"]["properties"].contains("city"));
            CHECK(decls[1]["name"] == "get_time");
            CHECK_FALSE(decls[1].contains("parameters"));

            // Explicit voice emits speechConfig
            gem.voice = "Aoede";
            const auto init_voice = detail_realtime::encode_session_init(gem, {});
            CHECK(init_voice["setup"]["generationConfig"]["speechConfig"]["voiceConfig"]["prebuiltVoiceConfig"]["voiceName"] ==
                  "Aoede");

            // Standalone usageMetadata emits UsageUpdate
            std::vector<RealtimeEvent> events;
            detail_realtime::decode_server_message(
                gem,
                {{"usageMetadata", {{"promptTokenCount", 12}, {"responseTokenCount", 8}}}},
                events);
            REQUIRE(events.size() == 1);
            CHECK(events[0].type == RealtimeEventType::UsageUpdate);
            REQUIRE(events[0].usage.has_value());
            CHECK(events[0].usage->total_tokens == 20);
        }
    }

    TEST_CASE("RealtimeSession lifecycle: move-assign, self-destroy/reentrant close & connect, terminal tools, and parallel Gemini batch")
    {
        // Move-assignment and destroying handle from inside on_event must never std::terminate()
        {
            auto m1 = std::make_shared<MockWsTransport>();
            auto m2 = std::make_shared<MockWsTransport>();
            RealtimeOptions opts;
            opts.provider = RealtimeProvider::OpenAiRealtime;
            opts.url = "ws://127.0.0.1:1234/rt";

            RealtimeSession s1(opts, {}, m1);
            RealtimeSession s2(opts, {}, m2);
            REQUIRE(s1.connect().ok);
            REQUIRE(s2.connect().ok);
            s1 = std::move(s2); // closes m1 cleanly before adopting s2

            // Test destroying last unique_ptr<RealtimeSession> from inside on_event + reentrant connect failure
            auto m3 = std::make_shared<MockWsTransport>();
            auto holder = std::make_shared<std::unique_ptr<RealtimeSession>>(
                std::make_unique<RealtimeSession>(opts, std::vector<std::shared_ptr<Tool>>{}, m3));
            std::atomic<bool> reentrant_connect_blocked{false};
            std::atomic<bool> self_destroyed{false};
            (*holder)->on_event([&](const RealtimeEvent &ev)
            {
                if (ev.type == RealtimeEventType::TextDelta && ev.text == "kill")
                {
                    const RealtimeResult cr = (*holder)->connect();
                    if (!cr.ok && cr.error && cr.error->code == ErrorCode::InvalidConfig)
                        reentrant_connect_blocked.store(true);
                    holder->reset();
                    self_destroyed.store(true);
                }
            });
            REQUIRE((*holder)->connect().ok);
            m3->push_incoming({
                WsReadStatus::Text,
                nlohmann::json({{"type", "response.text.delta"}, {"delta", "kill"}}).dump(),
                {},
                1000});
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1000);
            while (!self_destroyed.load() && std::chrono::steady_clock::now() < deadline)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            CHECK(reentrant_connect_blocked.load());
            CHECK(self_destroyed.load());
        }

        // OpenAI deferred response.create & terminal tool invariant (#2)
        {
            class FinishTool : public Tool
            {
            public:
                std::string getName() const override { return "finish"; }
                std::string getDescription() const override { return "Complete turn"; }
                nlohmann::json getSchema() const override
                {
                    return make_schema({{"ok", {{"type", "boolean"}}}}, {"ok"});
                }
                nlohmann::json execute(const nlohmann::json &args) override
                {
                    return nlohmann::json{{"ok", args.value("ok", true)}};
                }
                bool isTerminal() const override { return true; }
            };

            auto mock = std::make_shared<MockWsTransport>();
            RealtimeOptions opts;
            opts.provider = RealtimeProvider::OpenAiRealtime;
            opts.url = "ws://127.0.0.1:1234/rt";
            RealtimeSession session(opts, {std::make_shared<FinishTool>()}, mock);
            REQUIRE(session.connect().ok);
            REQUIRE(mock->wait_for_sent_count(1, std::chrono::milliseconds(500)));

            // 1. Failed terminal tool MUST trigger response.create once response.done arrives
            mock->push_incoming({
                WsReadStatus::Text,
                nlohmann::json({
                    {"type", "response.function_call_arguments.done"},
                    {"call_id", "f_bad"},
                    {"name", "finish"},
                    {"arguments", R"({"ok":false})"}})
                    .dump(),
                {},
                1000});
            mock->push_incoming({
                WsReadStatus::Text,
                nlohmann::json({{"type", "response.done"}, {"response", {{"id", "r1"}}}}).dump(),
                {},
                1000});
            // Expected: init (0), function_call_output (1), response.create (2)
            REQUIRE(mock->wait_for_sent_count(3, std::chrono::milliseconds(1000)));
            auto sent = mock->snapshot_sent_texts();
            CHECK(nlohmann::json::parse(sent[1])["item"]["type"] == "function_call_output");
            CHECK(nlohmann::json::parse(sent[2])["type"] == "response.create");

            // 2. Successful terminal tool MUST NOT trigger response.create after response.done
            mock->push_incoming({
                WsReadStatus::Text,
                nlohmann::json({
                    {"type", "response.function_call_arguments.done"},
                    {"call_id", "f_ok"},
                    {"name", "finish"},
                    {"arguments", R"({"ok":true})"}})
                    .dump(),
                {},
                1000});
            mock->push_incoming({
                WsReadStatus::Text,
                nlohmann::json({{"type", "response.done"}, {"response", {{"id", "r2"}}}}).dump(),
                {},
                1000});
            REQUIRE(mock->wait_for_sent_count(4, std::chrono::milliseconds(1000)));
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
            CHECK(mock->snapshot_sent_texts().size() == 4);
        }

        // Parallel Gemini Live functionCalls must batch into ONE toolResponse frame
        {
            auto t1 = makeTool("t1", "T1", make_schema({}), [](const nlohmann::json &) { return nlohmann::json{{"v", 1}}; });
            auto t2 = makeTool("t2", "T2", make_schema({}), [](const nlohmann::json &) { return nlohmann::json{{"v", 2}}; });

            auto mock = std::make_shared<MockWsTransport>();
            RealtimeOptions gem;
            gem.provider = RealtimeProvider::GeminiLive;
            gem.model = "gemini-2.0-flash-exp";
            gem.url = "ws://127.0.0.1:1234/ws";
            RealtimeSession session(gem, {t1, t2}, mock);
            REQUIRE(session.connect().ok);
            REQUIRE(mock->wait_for_sent_count(1, std::chrono::milliseconds(500)));

            mock->push_incoming({
                WsReadStatus::Text,
                nlohmann::json({
                    {"toolCall",
                     {{"functionCalls",
                       {{{"id", "c1"}, {"name", "t1"}, {"args", nlohmann::json::object()}},
                        {{"id", "c2"}, {"name", "t2"}, {"args", nlohmann::json::object()}}}}}}})
                    .dump(),
                {},
                1000});
            // Expected: setup (0) + single batched toolResponse (1)
            REQUIRE(mock->wait_for_sent_count(2, std::chrono::milliseconds(1000)));
            const auto sent = mock->snapshot_sent_texts();
            CHECK(sent.size() == 2);
            const nlohmann::json tr = nlohmann::json::parse(sent[1]);
            REQUIRE(tr["toolResponse"]["functionResponses"].size() == 2);
            CHECK(tr["toolResponse"]["functionResponses"][0]["id"] == "c1");
            CHECK(tr["toolResponse"]["functionResponses"][1]["id"] == "c2");
        }
    }

    TEST_CASE("RealtimeSession enforces bounded queues, callback safety, max_frame_bytes, and malformed/unknown tool invariants")
    {
        auto mock = std::make_shared<MockWsTransport>();
        std::atomic<int> tool_exec_count{0};
        auto weather_tool = makeTool(
            "weather",
            "Weather",
            make_schema({{"city", {{"type", "string"}}}}, {"city"}),
            [&](const nlohmann::json &args)
            {
                tool_exec_count.fetch_add(1);
                return nlohmann::json{{"city", args["city"]}, {"sunny", true}};
            });

        RealtimeOptions opts;
        opts.provider = RealtimeProvider::OpenAiRealtime;
        opts.url = "ws://127.0.0.1:1234/rt";
        opts.max_event_queue_size = 3;
        opts.max_frame_bytes = 512;

        RealtimeSession session(opts, {weather_tool}, mock);
        REQUIRE(session.connect().ok);
        CHECK(mock->wait_for_sent_count(1, std::chrono::milliseconds(500)));

        session.on_event([&](const RealtimeEvent &ev)
        {
            if (ev.type == RealtimeEventType::TextDelta && ev.text == "boom")
                throw std::runtime_error("user callback exception");
        });

        for (int i = 0; i < 5; ++i)
        {
            mock->push_incoming({
                WsReadStatus::Text,
                nlohmann::json({{"type", "response.text.delta"}, {"delta", i == 1 ? "boom" : std::to_string(i)}}).dump(),
                {},
                1000});
        }

        // Malformed tool args & unknown tool must NEVER invoke weather_tool
        mock->push_incoming({
            WsReadStatus::Text,
            nlohmann::json({
                {"type", "response.function_call_arguments.done"},
                {"call_id", "bad1"},
                {"name", "weather"},
                {"arguments", "[not an object]"}})
                .dump(),
            {},
            1000});
        mock->push_incoming({
            WsReadStatus::Text,
            nlohmann::json({
                {"type", "response.function_call_arguments.done"},
                {"call_id", "unk1"},
                {"name", "no_such_tool"},
                {"arguments", "{}"}})
                .dump(),
            {},
            1000});
        mock->push_incoming({
            WsReadStatus::Text,
            nlohmann::json({
                {"type", "response.function_call_arguments.done"},
                {"call_id", "ok1"},
                {"name", "weather"},
                {"arguments", R"({"city":"Cairo"})"}})
                .dump(),
            {},
            1000});
        mock->push_incoming({
            WsReadStatus::Text,
            nlohmann::json({{"type", "response.done"}, {"response", {{"id", "r1"}}}}).dump(),
            {},
            1000});

        // Expected: init (1) + 3 tool outputs (3) + single deferred response.create (1) = 5
        REQUIRE(mock->wait_for_sent_count(5, std::chrono::milliseconds(1000)));
        CHECK(tool_exec_count.load() == 1);
        CHECK(session.dropped_events() > 0);

        mock->push_incoming({WsReadStatus::Text, std::string(600, 'X'), {}, 1000});
        bool saw_error = false;
        bool saw_closed = false;
        for (int i = 0; i < 20; ++i)
        {
            const auto ev = session.next_event(std::chrono::milliseconds(200));
            if (!ev)
                break;
            if (ev->type == RealtimeEventType::Error)
                saw_error = true;
            if (ev->type == RealtimeEventType::Closed)
            {
                saw_closed = true;
                break;
            }
        }
        CHECK(saw_error);
        CHECK(saw_closed);
    }
}
