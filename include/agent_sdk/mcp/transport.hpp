/*
 * agent-sdk-cpp - A modern C++17 library for building tool-using LLM agents
 * Copyright (c) 2025 Abdelrahman Mostafa <abdomody35@gmail.com>
 * SPDX-License-Identifier: MIT
 */
#pragma once

#include "agent_sdk/config.hpp"

#if AGENT_SDK_HAS_MCP

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#ifndef _WIN32
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include "agent_sdk/detail/json_include.hpp"

#include "agent_sdk/detail/json_utils.hpp"
#include "agent_sdk/detail/line_buffer.hpp"
#include "agent_sdk/detail/redaction.hpp"
#include "agent_sdk/detail/sse.hpp"
#include "agent_sdk/detail/url.hpp"
#include "agent_sdk/logging.hpp"
#include "agent_sdk/mcp/protocol.hpp"
#include "agent_sdk/options.hpp"
#include "agent_sdk/transport.hpp"

namespace agent_sdk
{
namespace mcp
{

class McpTransport
{
public:
    using NotificationHandler =
        std::function<void(const std::string &method, const nlohmann::json &params)>;

    virtual ~McpTransport() = default;

    virtual bool connect(std::string &error) = 0;

    virtual bool request(const nlohmann::json &rpc_request,
                         nlohmann::json &rpc_response,
                         std::chrono::milliseconds timeout,
                         std::string &error) = 0;

    virtual bool notify(const nlohmann::json &rpc_notification,
                        std::chrono::milliseconds timeout,
                        std::string &error) = 0;

    virtual void close() = 0;
    virtual bool is_connected() const = 0;
    virtual void set_notification_handler(NotificationHandler handler) = 0;
    virtual void set_negotiated_protocol_version(const std::string &) {}
};

namespace detail_mcp
{

inline bool is_sensitive_env_name(const std::string &name)
{
    const std::string upper = [&]()
    {
        std::string out = name;
        for (char &c : out)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return out;
    }();
    return upper.find("KEY") != std::string::npos ||
           upper.find("TOKEN") != std::string::npos ||
           upper.find("SECRET") != std::string::npos ||
           upper.find("PASSWORD") != std::string::npos ||
           upper.find("AUTH") != std::string::npos;
}

inline bool is_same_origin(const agent_sdk::detail::ParsedUrl &lhs,
                           const agent_sdk::detail::ParsedUrl &rhs)
{
    return lhs.scheme == rhs.scheme &&
           agent_sdk::detail::to_lower_ascii(lhs.host) ==
               agent_sdk::detail::to_lower_ascii(rhs.host) &&
           lhs.port_number == rhs.port_number;
}

inline std::string quote_windows_arg(const std::string &arg)
{
    if (!arg.empty() && arg.find_first_of(" \t\n\v\"") == std::string::npos)
        return arg;

    std::string quoted = "\"";
    std::size_t backslashes = 0;
    for (const char c : arg)
    {
        if (c == '\\')
        {
            ++backslashes;
        }
        else if (c == '"')
        {
            quoted.append(backslashes * 2 + 1, '\\');
            quoted.push_back('"');
            backslashes = 0;
        }
        else
        {
            quoted.append(backslashes, '\\');
            quoted.push_back(c);
            backslashes = 0;
        }
    }
    quoted.append(backslashes * 2, '\\');
    quoted.push_back('"');
    return quoted;
}

inline std::string resolve_relative_url(const std::string &base_url, const std::string &target)
{
    agent_sdk::detail::ParsedUrl base;
    if (!agent_sdk::detail::parse_url(base_url, base))
        return {};

    const std::string lower_prefix = agent_sdk::detail::to_lower_ascii(target.substr(0, 8));
    if (lower_prefix.rfind("http://", 0) == 0 || lower_prefix.rfind("https://", 0) == 0)
        return target;
    if (target.rfind("//", 0) == 0)
        return base.scheme + ":" + target;
    if (target.find("://") != std::string::npos)
        return {};

    const bool default_port =
        (base.secure && base.port_number == 443) ||
        (!base.secure && base.port_number == 80);
    std::string origin = base.scheme + "://" +
                         (base.host.find(':') != std::string::npos ? ("[" + base.host + "]") : base.host);
    if (!default_port)
        origin += ":" + std::to_string(base.port_number);

    if (target.empty())
        return origin + base.path;
    if (target.front() == '/')
        return origin + target;

    std::string path_only = base.path;
    const auto q = path_only.find('?');
    if (q != std::string::npos)
        path_only.erase(q);
    if (target.front() == '?')
        return origin + path_only + target;

    const auto slash = path_only.rfind('/');
    const std::string dir = slash == std::string::npos ? std::string("/") : path_only.substr(0, slash + 1);
    return origin + dir + target;
}

} // namespace detail_mcp

struct StdioMcpOptions
{
    std::string command;
    std::vector<std::string> args;
    std::map<std::string, std::string> env;
    std::string working_directory;
    bool inherit_environment = true;
    std::chrono::milliseconds shutdown_timeout{2000};
    std::size_t max_line_bytes = 16ULL * 1024ULL * 1024ULL;
};

class StdioMcpTransport : public McpTransport
{
public:
    explicit StdioMcpTransport(StdioMcpOptions options)
        : options_(std::move(options))
    {
        for (const auto &entry : options_.env)
        {
            if (detail_mcp::is_sensitive_env_name(entry.first) && !entry.second.empty())
                agent_sdk::detail::register_secret(entry.second);
        }
    }

    ~StdioMcpTransport() override { close(); }

    StdioMcpTransport(const StdioMcpTransport &) = delete;
    StdioMcpTransport &operator=(const StdioMcpTransport &) = delete;

    void set_notification_handler(NotificationHandler handler) override
    {
        std::lock_guard<std::mutex> lock(notify_mutex_);
        notification_handler_ = std::move(handler);
    }

    bool is_connected() const override
    {
        std::lock_guard<std::mutex> lock(io_mutex_);
        return connected_;
    }

    bool connect(std::string &error) override
    {
        std::lock_guard<std::mutex> lock(io_mutex_);
        error.clear();
        if (connected_)
            return true;
        if (options_.command.empty())
        {
            error = "stdio MCP command must not be empty";
            return false;
        }
        return start_process_locked(error);
    }

    bool request(const nlohmann::json &rpc_request,
                 nlohmann::json &rpc_response,
                 std::chrono::milliseconds timeout,
                 std::string &error) override
    {
        std::lock_guard<std::mutex> lock(io_mutex_);
        rpc_response = nlohmann::json();
        error.clear();
        if (!connected_)
        {
            error = "stdio MCP transport is not connected";
            return false;
        }

        const auto deadline = std::chrono::steady_clock::now() +
                              std::max(timeout, std::chrono::milliseconds(1));
        const std::string line = agent_sdk::detail::safe_json_dump(rpc_request) + "\n";
        if (!write_line_locked(line, deadline, error))
        {
            close_locked();
            return false;
        }

        const nlohmann::json expected_id =
            rpc_request.is_object() && rpc_request.contains("id")
                ? rpc_request["id"]
                : nlohmann::json();
        return read_response_locked(expected_id, rpc_response, deadline, error);
    }

    bool notify(const nlohmann::json &rpc_notification,
                std::chrono::milliseconds timeout,
                std::string &error) override
    {
        std::lock_guard<std::mutex> lock(io_mutex_);
        error.clear();
        if (!connected_)
        {
            error = "stdio MCP transport is not connected";
            return false;
        }

        const auto deadline = std::chrono::steady_clock::now() +
                              std::max(timeout, std::chrono::milliseconds(1));
        const std::string line = agent_sdk::detail::safe_json_dump(rpc_notification) + "\n";
        if (!write_line_locked(line, deadline, error))
        {
            close_locked();
            return false;
        }
        return true;
    }

    void close() override
    {
        std::lock_guard<std::mutex> lock(io_mutex_);
        close_locked();
    }

private:
    void emit_notification(const nlohmann::json &msg)
    {
        NotificationHandler handler;
        {
            std::lock_guard<std::mutex> lock(notify_mutex_);
            handler = notification_handler_;
        }
        if (!handler)
            return;
        const std::string method = agent_sdk::detail::json_string_or(msg, "method");
        const nlohmann::json params =
            msg.contains("params") ? msg["params"] : nlohmann::json::object();
        handler(method, params);
    }

    bool process_stdout_line(const std::string &line,
                             const nlohmann::json &expected_id,
                             nlohmann::json &rpc_response,
                             bool &got_response)
    {
        if (line.empty())
            return true;

        nlohmann::json msg;
        try
        {
            msg = nlohmann::json::parse(line);
        }
        catch (const std::exception &e)
        {
            logf(LogLevel::Warning, "ignoring malformed MCP stdio line: {}", e.what());
            return true;
        }

        if (!msg.is_object())
        {
            logf(LogLevel::Warning, "ignoring non-object JSON on MCP stdio stdout");
            return true;
        }

        if (msg.contains("method") && !msg.contains("id"))
        {
            emit_notification(msg);
            return true;
        }

        if (msg.contains("id") && rpc_id_matches(msg["id"], expected_id))
        {
            rpc_response = std::move(msg);
            got_response = true;
            return true;
        }

        logf(LogLevel::Debug, "ignoring unexpected MCP JSON-RPC message id");
        return true;
    }

    bool consume_queued_line(const nlohmann::json &expected_id,
                             nlohmann::json &rpc_response,
                             bool &got_response)
    {
        got_response = false;
        while (!queued_lines_.empty())
        {
            std::string line = std::move(queued_lines_.front());
            queued_lines_.pop_front();
            process_stdout_line(line, expected_id, rpc_response, got_response);
            if (got_response)
                return true;
        }
        return false;
    }

#ifndef _WIN32
    static void set_cloexec(int fd)
    {
        const int flags = ::fcntl(fd, F_GETFD);
        if (flags >= 0)
            ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC);
    }

    static void set_nonblock(int fd)
    {
        const int flags = ::fcntl(fd, F_GETFL);
        if (flags >= 0)
            ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    static void close_fd(int &fd)
    {
        if (fd >= 0)
        {
            ::close(fd);
            fd = -1;
        }
    }

    static std::string resolve_executable_posix(
        const std::string &command,
        const std::map<std::string, std::string> &env_map)
    {
        if (command.empty())
            return {};
        if (command.find('/') != std::string::npos)
            return command;

        std::string path_env;
        const auto env_it = env_map.find("PATH");
        if (env_it != env_map.end() && !env_it->second.empty())
        {
            path_env = env_it->second;
        }
        else if (const char *sys_path = std::getenv("PATH"))
        {
            path_env = sys_path;
        }
        else
        {
            path_env = "/bin:/usr/bin";
        }

        std::size_t start = 0;
        while (start <= path_env.size())
        {
            const auto colon = path_env.find(':', start);
            const std::size_t end = colon == std::string::npos ? path_env.size() : colon;
            std::string dir = path_env.substr(start, end - start);
            if (dir.empty())
                dir = ".";
            if (dir.back() != '/')
                dir.push_back('/');
            const std::string candidate = dir + command;
            struct stat st{};
            if (::stat(candidate.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
                ::access(candidate.c_str(), X_OK) == 0)
            {
                return candidate;
            }
            if (colon == std::string::npos)
                break;
            start = colon + 1;
        }
        return {};
    }

    static ssize_t write_no_sigpipe(int fd, const char *buf, std::size_t len)
    {
#ifdef F_SETNOSIGPIPE
        return ::write(fd, buf, len);
#elif defined(__linux__) || defined(_POSIX_REALTIME_SIGNALS)
        sigset_t pipe_set;
        sigemptyset(&pipe_set);
        sigaddset(&pipe_set, SIGPIPE);
        sigset_t old_mask;
        sigemptyset(&old_mask);
        bool unblocked_initially = false;
        const bool mask_ok = (::pthread_sigmask(SIG_BLOCK, &pipe_set, &old_mask) == 0);
        if (mask_ok)
            unblocked_initially = (::sigismember(&old_mask, SIGPIPE) == 0);

        sigset_t pending_before;
        sigemptyset(&pending_before);
        bool had_pending = false;
        if (mask_ok && ::sigpending(&pending_before) == 0)
            had_pending = (::sigismember(&pending_before, SIGPIPE) == 1);

        const ssize_t n = ::write(fd, buf, len);
        const int saved_errno = errno;

        if (mask_ok && unblocked_initially)
        {
            if (n < 0 && saved_errno == EPIPE && !had_pending)
            {
                struct timespec zero{};
                while (::sigtimedwait(&pipe_set, nullptr, &zero) < 0 && errno == EINTR)
                {
                }
            }
            ::pthread_sigmask(SIG_SETMASK, &old_mask, nullptr);
        }
        errno = saved_errno;
        return n;
#else
        return ::write(fd, buf, len);
#endif
    }

    bool start_process_locked(std::string &error)
    {
        // Build argv, envp, and resolved binary path before fork() so the child calls
        // strictly async-signal-safe primitives between fork() and execve().
        std::map<std::string, std::string> env_map;
        if (options_.inherit_environment && ::environ != nullptr)
        {
            for (char **entry = ::environ; *entry != nullptr; ++entry)
            {
                const std::string raw(*entry);
                const auto eq = raw.find('=');
                if (eq != std::string::npos)
                    env_map[raw.substr(0, eq)] = raw.substr(eq + 1);
            }
        }
        for (const auto &kv : options_.env)
            env_map[kv.first] = kv.second;

        const std::string resolved_exec = resolve_executable_posix(options_.command, env_map);
        if (resolved_exec.empty())
        {
            error = "executable not found in PATH: " + options_.command;
            return false;
        }

        std::vector<std::string> argv_storage;
        argv_storage.reserve(options_.args.size() + 1);
        argv_storage.push_back(options_.command);
        for (const auto &arg : options_.args)
            argv_storage.push_back(arg);

        std::vector<char *> argv;
        argv.reserve(argv_storage.size() + 1);
        for (auto &s : argv_storage)
            argv.push_back(&s[0]);
        argv.push_back(nullptr);

        std::vector<std::string> env_storage;
        env_storage.reserve(env_map.size());
        for (const auto &kv : env_map)
            env_storage.push_back(kv.first + "=" + kv.second);

        std::vector<char *> envp;
        envp.reserve(env_storage.size() + 1);
        for (auto &s : env_storage)
            envp.push_back(&s[0]);
        envp.push_back(nullptr);

        const char *wd_ptr =
            options_.working_directory.empty() ? nullptr : options_.working_directory.c_str();

        int in_pipe[2] = {-1, -1};
        int out_pipe[2] = {-1, -1};
        int err_pipe[2] = {-1, -1};

        auto cleanup_pipes = [&]()
        {
            close_fd(in_pipe[0]);
            close_fd(in_pipe[1]);
            close_fd(out_pipe[0]);
            close_fd(out_pipe[1]);
            close_fd(err_pipe[0]);
            close_fd(err_pipe[1]);
        };

        auto make_cloexec_pipe = [](int fds[2]) -> bool
        {
#if defined(__linux__) && defined(O_CLOEXEC)
            if (::pipe2(fds, O_CLOEXEC) == 0)
                return true;
            if (errno != ENOSYS)
                return false;
#endif
            if (::pipe(fds) != 0)
                return false;
            set_cloexec(fds[0]);
            set_cloexec(fds[1]);
            return true;
        };

        if (!make_cloexec_pipe(in_pipe) ||
            !make_cloexec_pipe(out_pipe) ||
            !make_cloexec_pipe(err_pipe))
        {
            error = "failed to create stdio pipes: " + std::string(std::strerror(errno));
            cleanup_pipes();
            return false;
        }

        const pid_t pid = ::fork();
        if (pid < 0)
        {
            error = "failed to fork stdio MCP process: " + std::string(std::strerror(errno));
            cleanup_pipes();
            return false;
        }

        if (pid == 0)
        {
            ::close(in_pipe[1]);
            ::close(out_pipe[0]);
            ::close(err_pipe[0]);

            auto ensure_above_stdio = [](int &fd) -> bool
            {
                if (fd > STDERR_FILENO || fd < 0)
                    return true;
#ifdef F_DUPFD_CLOEXEC
                const int moved = ::fcntl(fd, F_DUPFD_CLOEXEC, STDERR_FILENO + 1);
#else
                const int moved = ::fcntl(fd, F_DUPFD, STDERR_FILENO + 1);
                if (moved >= 0)
                    set_cloexec(moved);
#endif
                if (moved < 0)
                    return false;
                ::close(fd);
                fd = moved;
                return true;
            };

            auto safe_dup2 = [](int src, int dst) -> bool
            {
                while (::dup2(src, dst) < 0)
                {
                    if (errno != EINTR)
                        return false;
                }
                return true;
            };

            if (!ensure_above_stdio(in_pipe[0]) ||
                !ensure_above_stdio(out_pipe[1]) ||
                !ensure_above_stdio(err_pipe[1]))
            {
                ::_exit(127);
            }

            if (!safe_dup2(in_pipe[0], STDIN_FILENO) ||
                !safe_dup2(out_pipe[1], STDOUT_FILENO) ||
                !safe_dup2(err_pipe[1], STDERR_FILENO))
            {
                ::_exit(127);
            }

            ::close(in_pipe[0]);
            ::close(out_pipe[1]);
            ::close(err_pipe[1]);

            if (wd_ptr != nullptr && ::chdir(wd_ptr) != 0)
                ::_exit(127);

            ::execve(resolved_exec.c_str(), argv.data(), envp.data());
            ::_exit(127);
        }

        close_fd(in_pipe[0]);
        close_fd(out_pipe[1]);
        close_fd(err_pipe[1]);

        set_cloexec(in_pipe[1]);
        set_cloexec(out_pipe[0]);
        set_cloexec(err_pipe[0]);
        set_nonblock(in_pipe[1]);
        set_nonblock(out_pipe[0]);
        set_nonblock(err_pipe[0]);
#ifdef F_SETNOSIGPIPE
        ::fcntl(in_pipe[1], F_SETNOSIGPIPE, 1);
#endif

        pid_ = pid;
        stdin_fd_ = in_pipe[1];
        stdout_fd_ = out_pipe[0];
        stderr_fd_ = err_pipe[0];
        stdout_buffer_.clear();
        stderr_buffer_.clear();
        queued_lines_.clear();
        connected_ = true;
        return true;
    }

    std::size_t max_stderr_line_bytes() const
    {
        return options_.max_line_bytes > 0
                   ? std::min<std::size_t>(options_.max_line_bytes, 65536U)
                   : 65536U;
    }

    void flush_stderr_locked()
    {
        const std::size_t cap = max_stderr_line_bytes();
        stderr_buffer_.flush([cap](const std::string &line)
        {
            if (!line.empty())
                logf(LogLevel::Debug, "mcp stdio stderr: {}", line.substr(0, cap));
        });
    }

    void drain_stderr_locked()
    {
        if (stderr_fd_ < 0)
            return;
        const std::size_t cap = max_stderr_line_bytes();
        char buf[4096];
        for (;;)
        {
            const ssize_t n = ::read(stderr_fd_, buf, sizeof(buf));
            if (n > 0)
            {
                stderr_buffer_.feed(buf, static_cast<std::size_t>(n), [cap](const std::string &line)
                {
                    if (!line.empty())
                        logf(LogLevel::Debug, "mcp stdio stderr: {}", line.substr(0, cap));
                });
                if (stderr_buffer_.remainder().size() > cap)
                {
                    logf(LogLevel::Debug, "mcp stdio stderr (truncated): {}",
                         stderr_buffer_.remainder().substr(0, cap));
                    stderr_buffer_.clear();
                }
                continue;
            }
            if (n == 0)
            {
                flush_stderr_locked();
                close_fd(stderr_fd_);
                break;
            }
            if (errno == EINTR)
                continue;
            break;
        }
    }

    bool write_line_locked(const std::string &data,
                           std::chrono::steady_clock::time_point deadline,
                           std::string &error)
    {
        std::size_t sent = 0;
        while (sent < data.size())
        {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
            {
                error = "timed out writing to stdio MCP server";
                return false;
            }
            const auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            const int poll_ms = static_cast<int>(std::max<long long>(1, std::min<long long>(rem_ms, 60000)));

            pollfd pfd{};
            pfd.fd = stdin_fd_;
            pfd.events = POLLOUT;
            const int rc = ::poll(&pfd, 1, poll_ms);
            if (rc < 0)
            {
                if (errno == EINTR)
                    continue;
                error = "poll failed writing to stdio MCP server: " + std::string(std::strerror(errno));
                return false;
            }
            if (rc == 0)
                continue;
            if ((pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0)
            {
                error = "stdio MCP server closed stdin pipe";
                return false;
            }

            const ssize_t n = write_no_sigpipe(
                stdin_fd_, data.data() + sent, data.size() - sent);
            if (n > 0)
            {
                sent += static_cast<std::size_t>(n);
                continue;
            }
            if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
                continue;

            error = "failed writing to stdio MCP server: " + std::string(std::strerror(errno));
            return false;
        }
        return true;
    }

    bool read_response_locked(const nlohmann::json &expected_id,
                              nlohmann::json &rpc_response,
                              std::chrono::steady_clock::time_point deadline,
                              std::string &error)
    {
        bool line_too_long = false;
        auto enqueue = [&](const std::string &line)
        {
            if (options_.max_line_bytes > 0 && line.size() > options_.max_line_bytes)
            {
                line_too_long = true;
                return;
            }
            if (queued_lines_.size() < 65536)
                queued_lines_.push_back(line);
        };

        for (;;)
        {
            drain_stderr_locked();

            bool got_response = false;
            if (consume_queued_line(expected_id, rpc_response, got_response))
                return true;

            if (stdout_fd_ < 0)
            {
                error = "stdio MCP server exited before replying";
                close_locked();
                return false;
            }

            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
            {
                error = "timed out waiting for stdio MCP response";
                return false;
            }
            const auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            const int poll_ms = static_cast<int>(std::max<long long>(1, std::min<long long>(rem_ms, 60000)));

            pollfd pfds[2]{};
            nfds_t nfds = 0;
            pfds[nfds].fd = stdout_fd_;
            pfds[nfds].events = POLLIN;
            ++nfds;
            if (stderr_fd_ >= 0)
            {
                pfds[nfds].fd = stderr_fd_;
                pfds[nfds].events = POLLIN;
                ++nfds;
            }

            const int rc = ::poll(pfds, nfds, poll_ms);
            if (rc < 0)
            {
                if (errno == EINTR)
                    continue;
                error = "poll failed reading stdio MCP server: " + std::string(std::strerror(errno));
                close_locked();
                return false;
            }
            if (rc == 0)
                continue;

            char buf[8192];
            for (;;)
            {
                const ssize_t n = ::read(stdout_fd_, buf, sizeof(buf));
                if (n > 0)
                {
                    stdout_buffer_.feed(buf, static_cast<std::size_t>(n), enqueue);
                    if (line_too_long ||
                        (options_.max_line_bytes > 0 &&
                         stdout_buffer_.remainder().size() > options_.max_line_bytes))
                    {
                        error = "stdio MCP server line exceeded max_line_bytes";
                        close_locked();
                        return false;
                    }
                    continue;
                }
                if (n == 0)
                {
                    stdout_buffer_.flush(enqueue);
                    close_fd(stdout_fd_);
                    if (line_too_long)
                    {
                        error = "stdio MCP server line exceeded max_line_bytes";
                        close_locked();
                        return false;
                    }
                    if (consume_queued_line(expected_id, rpc_response, got_response))
                        return true;
                    error = "stdio MCP server closed stdout before replying";
                    close_locked();
                    return false;
                }
                if (errno == EINTR)
                    continue;
                if (errno == EAGAIN || errno == EWOULDBLOCK)
                    break;
                error = "read failed from stdio MCP server: " + std::string(std::strerror(errno));
                close_locked();
                return false;
            }
        }
    }

    void close_locked()
    {
        connected_ = false;
        close_fd(stdin_fd_);
        close_fd(stdout_fd_);
        drain_stderr_locked();
        flush_stderr_locked();
        close_fd(stderr_fd_);
        queued_lines_.clear();
        stdout_buffer_.clear();
        stderr_buffer_.clear();

        if (pid_ > 0)
        {
            const auto wait_exit = [&](std::chrono::milliseconds budget) -> bool
            {
                const auto end = std::chrono::steady_clock::now() + budget;
                for (;;)
                {
                    int status = 0;
                    const pid_t res = ::waitpid(pid_, &status, WNOHANG);
                    if (res == pid_ || res < 0)
                        return true;
                    if (std::chrono::steady_clock::now() >= end)
                        return false;
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
            };

            if (!wait_exit(options_.shutdown_timeout))
            {
                ::kill(pid_, SIGTERM);
                if (!wait_exit(std::chrono::milliseconds(200)))
                {
                    ::kill(pid_, SIGKILL);
                    int status = 0;
                    while (::waitpid(pid_, &status, 0) < 0 && errno == EINTR)
                    {
                    }
                }
            }
            pid_ = -1;
        }
    }

    pid_t pid_ = -1;
    int stdin_fd_ = -1;
    int stdout_fd_ = -1;
    int stderr_fd_ = -1;
#else
    static std::string build_windows_env_block(
        bool inherit_env,
        const std::map<std::string, std::string> &overrides)
    {
        std::map<std::string, std::string> merged;
        std::map<std::string, std::string> lower_to_key;

        auto insert_var = [&](const std::string &key, const std::string &val)
        {
            const std::string lower = agent_sdk::detail::to_lower_ascii(key);
            const auto existing = lower_to_key.find(lower);
            if (existing != lower_to_key.end())
            {
                merged.erase(existing->second);
            }
            lower_to_key[lower] = key;
            merged[key] = val;
        };

        if (inherit_env)
        {
            LPCH env_strings = GetEnvironmentStringsA();
            if (env_strings != nullptr)
            {
                for (const char *p = env_strings; *p != '\0'; p += std::strlen(p) + 1)
                {
                    const std::string entry(p);
                    const auto eq = entry.find('=', entry.front() == '=' ? 1 : 0);
                    if (eq != std::string::npos)
                        insert_var(entry.substr(0, eq), entry.substr(eq + 1));
                }
                FreeEnvironmentStringsA(env_strings);
            }
        }

        for (const auto &kv : overrides)
            insert_var(kv.first, kv.second);

        std::string block;
        for (const auto &kv : merged)
        {
            block += kv.first;
            block.push_back('=');
            block += kv.second;
            block.push_back('\0');
        }
        block.push_back('\0');
        if (block.size() == 1)
            block.push_back('\0');
        return block;
    }

    bool start_process_locked(std::string &error)
    {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof(sa);
        sa.bInheritHandle = TRUE;

        HANDLE in_read = nullptr;
        HANDLE in_write = nullptr;
        HANDLE out_read = nullptr;
        HANDLE out_write = nullptr;
        if (!CreatePipe(&in_read, &in_write, &sa, 0) ||
            !CreatePipe(&out_read, &out_write, &sa, 0))
        {
            error = "failed to create Windows stdio pipes";
            if (in_read) CloseHandle(in_read);
            if (in_write) CloseHandle(in_write);
            if (out_read) CloseHandle(out_read);
            if (out_write) CloseHandle(out_write);
            return false;
        }

        SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);

        std::string cmdline = detail_mcp::quote_windows_arg(options_.command);
        for (const auto &arg : options_.args)
        {
            cmdline.push_back(' ');
            cmdline += detail_mcp::quote_windows_arg(arg);
        }

        std::string env_block;
        LPVOID env_ptr = nullptr;
        if (!options_.inherit_environment || !options_.env.empty())
        {
            env_block = build_windows_env_block(options_.inherit_environment, options_.env);
            env_ptr = &env_block[0];
        }

        STARTUPINFOA si{};
        si.cb = sizeof(si);
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = in_read;
        si.hStdOutput = out_write;
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);

        PROCESS_INFORMATION pi{};
        const char *wd =
            options_.working_directory.empty() ? nullptr : options_.working_directory.c_str();
        const BOOL ok = CreateProcessA(
            nullptr, &cmdline[0], nullptr, nullptr, TRUE, 0, env_ptr, wd, &si, &pi);

        CloseHandle(in_read);
        CloseHandle(out_write);

        if (!ok)
        {
            CloseHandle(in_write);
            CloseHandle(out_read);
            error = "CreateProcessA failed for command: " + options_.command;
            return false;
        }

        CloseHandle(pi.hThread);
        process_handle_ = pi.hProcess;
        stdin_handle_ = in_write;
        stdout_handle_ = out_read;
        stdout_buffer_.clear();
        stderr_buffer_.clear();
        queued_lines_.clear();
        connected_ = true;
        return true;
    }

    bool write_line_locked(const std::string &data,
                           std::chrono::steady_clock::time_point deadline,
                           std::string &error)
    {
        std::size_t total = 0;
        while (total < data.size())
        {
            if (std::chrono::steady_clock::now() >= deadline)
            {
                error = "timed out writing to stdio MCP server";
                return false;
            }
            const DWORD chunk = static_cast<DWORD>(
                std::min<std::size_t>(data.size() - total, 65536U));
            DWORD written = 0;
            if (!WriteFile(stdin_handle_, data.data() + total, chunk, &written, nullptr))
            {
                error = "WriteFile failed writing to stdio MCP server";
                return false;
            }
            total += static_cast<std::size_t>(written);
        }
        return true;
    }

    bool read_response_locked(const nlohmann::json &expected_id,
                              nlohmann::json &rpc_response,
                              std::chrono::steady_clock::time_point deadline,
                              std::string &error)
    {
        bool line_too_long = false;
        auto enqueue = [&](const std::string &line)
        {
            if (options_.max_line_bytes > 0 && line.size() > options_.max_line_bytes)
            {
                line_too_long = true;
                return;
            }
            if (queued_lines_.size() < 65536)
                queued_lines_.push_back(line);
        };
        for (;;)
        {
            bool got_response = false;
            if (consume_queued_line(expected_id, rpc_response, got_response))
                return true;

            if (std::chrono::steady_clock::now() >= deadline)
            {
                error = "timed out waiting for stdio MCP response";
                return false;
            }

            DWORD avail = 0;
            if (!PeekNamedPipe(stdout_handle_, nullptr, 0, nullptr, &avail, nullptr))
            {
                stdout_buffer_.flush(enqueue);
                if (!line_too_long &&
                    consume_queued_line(expected_id, rpc_response, got_response))
                {
                    return true;
                }
                error = line_too_long ? "stdio MCP server line exceeded max_line_bytes"
                                      : "stdio MCP server closed stdout";
                close_locked();
                return false;
            }
            if (avail == 0)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }

            char buf[8192];
            DWORD got = 0;
            if (!ReadFile(stdout_handle_, buf, sizeof(buf), &got, nullptr) || got == 0)
            {
                stdout_buffer_.flush(enqueue);
                if (!line_too_long &&
                    consume_queued_line(expected_id, rpc_response, got_response))
                {
                    return true;
                }
                error = line_too_long ? "stdio MCP server line exceeded max_line_bytes"
                                      : "stdio MCP server closed stdout";
                close_locked();
                return false;
            }
            stdout_buffer_.feed(buf, static_cast<std::size_t>(got), enqueue);
            if (line_too_long ||
                (options_.max_line_bytes > 0 &&
                 stdout_buffer_.remainder().size() > options_.max_line_bytes))
            {
                error = "stdio MCP server line exceeded max_line_bytes";
                close_locked();
                return false;
            }
        }
    }

    void close_locked()
    {
        connected_ = false;
        queued_lines_.clear();
        stdout_buffer_.clear();
        stderr_buffer_.clear();
        if (stdin_handle_)
        {
            CloseHandle(stdin_handle_);
            stdin_handle_ = nullptr;
        }
        if (stdout_handle_)
        {
            CloseHandle(stdout_handle_);
            stdout_handle_ = nullptr;
        }
        if (process_handle_)
        {
            const DWORD ms = static_cast<DWORD>(std::max<long long>(0, options_.shutdown_timeout.count()));
            if (WaitForSingleObject(process_handle_, ms) != WAIT_OBJECT_0)
            {
                TerminateProcess(process_handle_, 1);
                WaitForSingleObject(process_handle_, 1000);
            }
            CloseHandle(process_handle_);
            process_handle_ = nullptr;
        }
    }

    HANDLE process_handle_ = nullptr;
    HANDLE stdin_handle_ = nullptr;
    HANDLE stdout_handle_ = nullptr;
#endif

    StdioMcpOptions options_;
    mutable std::mutex io_mutex_;
    std::mutex notify_mutex_;
    NotificationHandler notification_handler_;
    agent_sdk::detail::LineBuffer stdout_buffer_;
    agent_sdk::detail::LineBuffer stderr_buffer_;
    std::deque<std::string> queued_lines_;
    bool connected_ = false;
};

struct StreamableHttpMcpOptions
{
    std::string endpoint_url;
    std::map<std::string, std::string> headers;
    HttpOptions http;
    std::string protocol_version = kMcpProtocolVersion;
    std::size_t max_response_bytes = 32ULL * 1024ULL * 1024ULL;
};

class StreamableHttpMcpTransport : public McpTransport
{
public:
    explicit StreamableHttpMcpTransport(StreamableHttpMcpOptions options,
                                        std::unique_ptr<HttpTransport> http_transport = nullptr)
        : options_(std::move(options)),
          http_(http_transport ? std::move(http_transport) : std::make_unique<HttplibTransport>()),
          protocol_version_(options_.protocol_version)
    {
        agent_sdk::detail::register_header_secrets(options_.headers);
    }

    void set_notification_handler(NotificationHandler handler) override
    {
        std::lock_guard<std::mutex> lock(notify_mutex_);
        notification_handler_ = std::move(handler);
    }

    void set_negotiated_protocol_version(const std::string &version) override
    {
        if (version.empty())
            return;
        std::lock_guard<std::mutex> lock(session_mutex_);
        protocol_version_ = version;
    }

    bool is_connected() const override { return connected_.load(); }

    bool connect(std::string &error) override
    {
        error.clear();
        agent_sdk::detail::ParsedUrl parsed;
        if (!agent_sdk::detail::parse_url(options_.endpoint_url, parsed, &error))
            return false;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            protocol_version_ = options_.protocol_version;
            session_id_.clear();
        }
        connected_.store(true);
        return true;
    }

    bool request(const nlohmann::json &rpc_request,
                 nlohmann::json &rpc_response,
                 std::chrono::milliseconds timeout,
                 std::string &error) override
    {
        rpc_response = nlohmann::json();
        error.clear();
        if (!connected_.load())
        {
            error = "Streamable HTTP MCP transport is not connected";
            return false;
        }

        HttpRequest req = make_post_request(rpc_request);
        HttpOptions http_opts = options_.http;
        http_opts.read_timeout = std::max(timeout, std::chrono::milliseconds(1));

        const nlohmann::json expected_id =
            rpc_request.is_object() && rpc_request.contains("id")
                ? rpc_request["id"]
                : nlohmann::json();

        enum class WireMode
        {
            Unknown,
            Json,
            Sse
        };
        WireMode mode = WireMode::Unknown;
        std::string full_body;
        std::size_t total_bytes = 0;
        bool exceeded = false;
        std::optional<nlohmann::json> sse_response;
        agent_sdk::detail::SseEventParser sse_parser(
            [&](const agent_sdk::detail::SseEvent &ev)
            {
                if (ev.data.empty())
                    return;
                const nlohmann::json parsed = nlohmann::json::parse(ev.data, nullptr, false);
                if (!parsed.is_object())
                    return;
                if (parsed.contains("method") && !parsed.contains("id"))
                {
                    emit_notification(parsed);
                    return;
                }
                if (parsed.contains("id") && rpc_id_matches(parsed["id"], expected_id))
                    sse_response = parsed;
            },
            options_.max_response_bytes);

        HttpResponse resp;
        const bool ok = http_->stream(
            req, http_opts,
            [&](const char *data, std::size_t size) -> bool
            {
                if (options_.max_response_bytes > 0 &&
                    (total_bytes > options_.max_response_bytes ||
                     size > options_.max_response_bytes - total_bytes))
                {
                    exceeded = true;
                    return false;
                }
                total_bytes += size;

                if (mode == WireMode::Unknown)
                {
                    for (std::size_t i = 0; i < size; ++i)
                    {
                        const unsigned char ch = static_cast<unsigned char>(data[i]);
                        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n')
                            continue;
                        mode = (ch == '{' || ch == '[') ? WireMode::Json : WireMode::Sse;
                        break;
                    }
                }

                if (mode == WireMode::Json)
                {
                    full_body.append(data, size);
                }
                else if (mode == WireMode::Sse)
                {
                    if (!sse_parser.feed(data, size))
                    {
                        exceeded = true;
                        return false;
                    }
                }
                return true;
            },
            resp);

        sse_parser.flush();
        if (sse_parser.overflowed())
            exceeded = true;
        capture_session_id(resp.headers);

        if (exceeded)
        {
            error = "MCP Streamable HTTP response exceeded max_response_bytes";
            return false;
        }

        if (!ok)
        {
            const std::string body = full_body.empty() ? resp.body : full_body;
            const nlohmann::json err_json = nlohmann::json::parse(body, nullptr, false);
            if (err_json.is_object() && err_json.contains("error") &&
                err_json["error"].is_object())
            {
                rpc_response = err_json;
                error = agent_sdk::detail::redact_secrets(
                    "HTTP " + std::to_string(resp.status) + ": " +
                    agent_sdk::detail::json_string_or(err_json["error"], "message", "MCP error"));
                return false;
            }
            if (!resp.transport_ok)
            {
                error = agent_sdk::detail::redact_secrets(
                    resp.error.empty() ? "MCP HTTP transport failed" : resp.error);
            }
            else
            {
                error = "MCP HTTP status " + std::to_string(resp.status);
            }
            return false;
        }

        const std::string content_type = agent_sdk::detail::to_lower_ascii(
            agent_sdk::detail::find_header_ci(resp.headers, "content-type"));
        const bool is_sse = content_type.find("text/event-stream") != std::string::npos;

        if ((is_sse && mode != WireMode::Json) || sse_response.has_value())
        {
            if (!sse_response.has_value())
            {
                error = "MCP SSE response ended without matching JSON-RPC id";
                return false;
            }
            rpc_response = std::move(*sse_response);
            return true;
        }

        const std::string &payload = full_body.empty() ? resp.body : full_body;
        try
        {
            rpc_response = nlohmann::json::parse(payload);
        }
        catch (const std::exception &e)
        {
            error = std::string("invalid JSON-RPC response from MCP server: ") + e.what();
            return false;
        }

        if (!rpc_response.is_object())
        {
            error = "MCP JSON-RPC response must be an object";
            return false;
        }
        return true;
    }

    bool notify(const nlohmann::json &rpc_notification,
                std::chrono::milliseconds timeout,
                std::string &error) override
    {
        error.clear();
        if (!connected_.load())
        {
            error = "Streamable HTTP MCP transport is not connected";
            return false;
        }

        HttpRequest req = make_post_request(rpc_notification);
        HttpOptions http_opts = options_.http;
        http_opts.read_timeout = std::max(timeout, std::chrono::milliseconds(1));
        const HttpResponse resp = http_->send(req, http_opts);
        capture_session_id(resp.headers);
        if (!resp.ok())
        {
            error = resp.transport_ok
                        ? ("MCP notification failed with HTTP status " + std::to_string(resp.status))
                        : agent_sdk::detail::redact_secrets(resp.error);
            return false;
        }
        return true;
    }

    void close() override
    {
        const bool was_connected = connected_.exchange(false);
        std::string sid;
        std::string proto_ver;
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            sid.swap(session_id_);
            proto_ver = protocol_version_.empty() ? options_.protocol_version : protocol_version_;
        }
        if (was_connected && !sid.empty())
        {
            HttpRequest del;
            del.method = "DELETE";
            del.url = options_.endpoint_url;
            del.headers = options_.headers;
            del.headers["Mcp-Session-Id"] = sid;
            if (!proto_ver.empty())
                del.headers["MCP-Protocol-Version"] = proto_ver;
            del.content_type.clear();
            http_->send(del, options_.http);
        }
    }

    std::string session_id() const
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        return session_id_;
    }

    std::string protocol_version() const
    {
        std::lock_guard<std::mutex> lock(session_mutex_);
        return protocol_version_;
    }

private:
    HttpRequest make_post_request(const nlohmann::json &payload) const
    {
        HttpRequest req;
        req.method = "POST";
        req.url = options_.endpoint_url;
        req.headers = options_.headers;
        req.headers["Content-Type"] = "application/json";
        req.headers["Accept"] = "application/json, text/event-stream";
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            const std::string &ver =
                protocol_version_.empty() ? options_.protocol_version : protocol_version_;
            if (!ver.empty())
                req.headers["MCP-Protocol-Version"] = ver;
            if (!session_id_.empty())
                req.headers["Mcp-Session-Id"] = session_id_;
        }
        req.body = agent_sdk::detail::safe_json_dump(payload);
        req.content_type = "application/json";
        return req;
    }

    void capture_session_id(const std::map<std::string, std::string> &headers)
    {
        const std::string sid = agent_sdk::detail::find_header_ci(headers, "mcp-session-id");
        if (!sid.empty())
        {
            std::lock_guard<std::mutex> lock(session_mutex_);
            session_id_ = sid;
        }
    }

    void emit_notification(const nlohmann::json &msg)
    {
        NotificationHandler handler;
        {
            std::lock_guard<std::mutex> lock(notify_mutex_);
            handler = notification_handler_;
        }
        if (!handler)
            return;
        handler(agent_sdk::detail::json_string_or(msg, "method"),
                msg.contains("params") ? msg["params"] : nlohmann::json::object());
    }

    StreamableHttpMcpOptions options_;
    std::unique_ptr<HttpTransport> http_;
    std::atomic<bool> connected_{false};
    mutable std::mutex session_mutex_;
    std::string session_id_;
    std::string protocol_version_;
    std::mutex notify_mutex_;
    NotificationHandler notification_handler_;
};

struct LegacySseMcpOptions
{
    std::string sse_url;
    std::map<std::string, std::string> headers;
    HttpOptions http;
    std::chrono::milliseconds connect_timeout{5000};
    std::chrono::milliseconds sse_read_timeout{0};
    std::size_t max_event_bytes = 16ULL * 1024ULL * 1024ULL;
    std::size_t max_pending_responses = 1024;
};

class LegacySseMcpTransport : public McpTransport
{
public:
    explicit LegacySseMcpTransport(LegacySseMcpOptions options,
                                   std::unique_ptr<HttpTransport> http_transport = nullptr)
        : options_(std::move(options)),
          http_(http_transport ? std::move(http_transport) : std::make_unique<HttplibTransport>())
    {
        agent_sdk::detail::register_header_secrets(options_.headers);
    }

    ~LegacySseMcpTransport() override { close(); }

    LegacySseMcpTransport(const LegacySseMcpTransport &) = delete;
    LegacySseMcpTransport &operator=(const LegacySseMcpTransport &) = delete;

    void set_notification_handler(NotificationHandler handler) override
    {
        std::lock_guard<std::mutex> lock(notify_mutex_);
        notification_handler_ = std::move(handler);
    }

    bool is_connected() const override
    {
        std::lock_guard<std::mutex> lock(state_mutex_);
        return connected_ && !stream_ended_;
    }

    bool connect(std::string &error) override
    {
        error.clear();
        agent_sdk::detail::ParsedUrl parsed;
        if (!agent_sdk::detail::parse_url(options_.sse_url, parsed, &error))
            return false;

        close();
        std::shared_ptr<HttpStreamCancel> cancel = std::make_shared<HttpStreamCancel>();
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            stop_requested_ = false;
            stream_ended_ = false;
            connected_ = false;
            post_url_.clear();
            stream_error_.clear();
            responses_.clear();
            response_order_.clear();
            stream_cancel_ = cancel;
        }

        reader_thread_ = std::thread([this, parsed, cancel]() { run_sse_loop(parsed, cancel); });

        std::unique_lock<std::mutex> lock(state_mutex_);
        const bool ready = cv_.wait_for(
            lock, options_.connect_timeout,
            [&]() { return !post_url_.empty() || stream_ended_ || stop_requested_; });

        if (!ready)
        {
            error = "timed out waiting for MCP legacy SSE endpoint event";
            lock.unlock();
            close();
            return false;
        }
        if (post_url_.empty())
        {
            error = stream_error_.empty()
                        ? "legacy SSE stream ended before sending endpoint event"
                        : stream_error_;
            lock.unlock();
            close();
            return false;
        }
        connected_ = true;
        return true;
    }

    bool request(const nlohmann::json &rpc_request,
                 nlohmann::json &rpc_response,
                 std::chrono::milliseconds timeout,
                 std::string &error) override
    {
        rpc_response = nlohmann::json();
        error.clear();

        HttpResponse resp;
        if (!send_post(rpc_request, timeout, "MCP POST", resp, error))
            return false;

        const nlohmann::json expected_id =
            rpc_request.is_object() && rpc_request.contains("id")
                ? rpc_request["id"]
                : nlohmann::json();
        const std::string key = rpc_id_key(expected_id);

        // Some legacy bridges echo the JSON-RPC response synchronously on POST.
        if (!resp.body.empty())
        {
            const nlohmann::json direct = nlohmann::json::parse(resp.body, nullptr, false);
            if (direct.is_object() && direct.contains("id") &&
                rpc_id_matches(direct["id"], expected_id))
            {
                rpc_response = direct;
                return true;
            }
        }

        std::unique_lock<std::mutex> lock(state_mutex_);
        const bool got = cv_.wait_for(
            lock, std::max(timeout, std::chrono::milliseconds(1)),
            [&]() {
                return responses_.count(key) != 0 || stream_ended_ || stop_requested_;
            });

        const auto it = responses_.find(key);
        if (it != responses_.end())
        {
            rpc_response = std::move(it->second);
            responses_.erase(it);
            return true;
        }

        if (!got)
            error = "timed out waiting for MCP legacy SSE response";
        else
            error = stream_error_.empty() ? "legacy SSE stream closed" : stream_error_;
        return false;
    }

    bool notify(const nlohmann::json &rpc_notification,
                std::chrono::milliseconds timeout,
                std::string &error) override
    {
        HttpResponse ignored;
        return send_post(rpc_notification, timeout, "MCP notification", ignored, error);
    }

    void close() override
    {
        std::shared_ptr<HttpStreamCancel> cancel;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            stop_requested_ = true;
            connected_ = false;
            cancel = stream_cancel_;
        }
        cv_.notify_all();
        if (cancel)
            cancel->cancel();

        if (reader_thread_.joinable())
        {
            // Keep nudging cancel in case the reader thread was between stream() setup and send().
            std::unique_lock<std::mutex> lock(state_mutex_);
            while (!stream_ended_)
            {
                lock.unlock();
                if (cancel)
                    cancel->cancel();
                lock.lock();
                if (stream_ended_)
                    break;
                cv_.wait_for(lock, std::chrono::milliseconds(10), [&]() { return stream_ended_; });
            }
            lock.unlock();
            reader_thread_.join();
        }
    }

private:
    bool send_post(const nlohmann::json &payload,
                   std::chrono::milliseconds timeout,
                   const char *op_label,
                   HttpResponse &resp_out,
                   std::string &error)
    {
        error.clear();
        std::string post_url;
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (!connected_ || post_url_.empty())
            {
                error = "legacy SSE MCP transport is not connected";
                return false;
            }
            post_url = post_url_;
        }

        HttpRequest req;
        req.method = "POST";
        req.url = post_url;
        req.headers = options_.headers;
        req.headers["Content-Type"] = "application/json";
        req.body = agent_sdk::detail::safe_json_dump(payload);
        req.content_type = "application/json";

        HttpOptions post_opts = options_.http;
        post_opts.read_timeout = std::max(timeout, std::chrono::milliseconds(1));
        resp_out = http_->send(req, post_opts);
        if (!resp_out.ok())
        {
            error = resp_out.transport_ok
                        ? (std::string(op_label) + " failed with HTTP status " +
                           std::to_string(resp_out.status))
                        : agent_sdk::detail::redact_secrets(resp_out.error);
            return false;
        }
        return true;
    }

    void run_sse_loop(agent_sdk::detail::ParsedUrl base_parsed,
                      std::shared_ptr<HttpStreamCancel> cancel)
    {
        HttpRequest get_req;
        get_req.method = "GET";
        get_req.url = options_.sse_url;
        get_req.headers = options_.headers;
        get_req.headers["Accept"] = "text/event-stream";
        get_req.content_type.clear();

        HttpOptions sse_opts = options_.http;
        if (options_.sse_read_timeout.count() > 0)
            sse_opts.read_timeout = options_.sse_read_timeout;

        bool abort_stream = false;
        agent_sdk::detail::SseEventParser parser(
            [&](const agent_sdk::detail::SseEvent &ev)
            {
                if (ev.event == "endpoint")
                {
                    const std::string trimmed = agent_sdk::detail::trim_copy(ev.data);
                    std::string resolved = detail_mcp::resolve_relative_url(options_.sse_url, trimmed);
                    agent_sdk::detail::ParsedUrl check;
                    if (resolved.empty() ||
                        !agent_sdk::detail::parse_url(resolved, check) ||
                        !detail_mcp::is_same_origin(base_parsed, check))
                    {
                        {
                            std::lock_guard<std::mutex> lock(state_mutex_);
                            if (post_url_.empty())
                                stream_error_ = "rejected cross-origin or invalid MCP SSE endpoint";
                        }
                        abort_stream = true;
                        cv_.notify_all();
                        return;
                    }

                    {
                        std::lock_guard<std::mutex> lock(state_mutex_);
                        if (post_url_.empty())
                            post_url_ = std::move(resolved);
                    }
                    cv_.notify_all();
                    return;
                }

                if ((ev.event.empty() || ev.event == "message") && !ev.data.empty())
                {
                    const nlohmann::json msg = nlohmann::json::parse(ev.data, nullptr, false);
                    if (!msg.is_object())
                        return;
                    if (msg.contains("method") && !msg.contains("id"))
                    {
                        NotificationHandler handler;
                        {
                            std::lock_guard<std::mutex> lock(notify_mutex_);
                            handler = notification_handler_;
                        }
                        if (handler)
                        {
                            handler(agent_sdk::detail::json_string_or(msg, "method"),
                                    msg.contains("params") ? msg["params"] : nlohmann::json::object());
                        }
                        return;
                    }
                    if (msg.contains("id"))
                    {
                        const std::string key = rpc_id_key(msg["id"]);
                        std::lock_guard<std::mutex> lock(state_mutex_);
                        if (responses_.count(key) == 0)
                        {
                            if (options_.max_pending_responses > 0 &&
                                response_order_.size() >= options_.max_pending_responses)
                            {
                                responses_.erase(response_order_.front());
                                response_order_.pop_front();
                            }
                            response_order_.push_back(key);
                        }
                        responses_[key] = msg;
                        cv_.notify_all();
                    }
                }
            },
            options_.max_event_bytes);

        HttpResponse resp;
        const bool ok = http_->stream(
            get_req, sse_opts,
            [&](const char *data, std::size_t size) -> bool
            {
                {
                    std::lock_guard<std::mutex> lock(state_mutex_);
                    if (stop_requested_)
                        return false;
                }
                if (!parser.feed(data, size))
                {
                    {
                        std::lock_guard<std::mutex> lock(state_mutex_);
                        if (stream_error_.empty())
                            stream_error_ = "legacy SSE event exceeded max_event_bytes";
                    }
                    return false;
                }
                if (abort_stream)
                    return false;
                return true;
            },
            resp, cancel);

        parser.flush();
        if (parser.overflowed())
        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            if (stream_error_.empty())
                stream_error_ = "legacy SSE event exceeded max_event_bytes";
        }

        {
            std::lock_guard<std::mutex> lock(state_mutex_);
            stream_ended_ = true;
            if (!ok && !stop_requested_ && stream_error_.empty())
            {
                stream_error_ = resp.transport_ok
                                    ? ("legacy SSE HTTP status " + std::to_string(resp.status))
                                    : agent_sdk::detail::redact_secrets(resp.error);
            }
        }
        cv_.notify_all();
    }

    LegacySseMcpOptions options_;
    std::unique_ptr<HttpTransport> http_;
    mutable std::mutex state_mutex_;
    std::condition_variable cv_;
    std::thread reader_thread_;
    std::shared_ptr<HttpStreamCancel> stream_cancel_;
    bool stop_requested_ = false;
    bool stream_ended_ = false;
    bool connected_ = false;
    std::string post_url_;
    std::string stream_error_;
    std::map<std::string, nlohmann::json> responses_;
    std::deque<std::string> response_order_;
    std::mutex notify_mutex_;
    NotificationHandler notification_handler_;
};

class InProcessMcpTransport : public McpTransport
{
public:
    using Handler = std::function<std::optional<nlohmann::json>(const nlohmann::json &)>;

    explicit InProcessMcpTransport(Handler handler) : handler_(std::move(handler)) {}

    void set_notification_handler(NotificationHandler) override {}

    bool connect(std::string &error) override
    {
        error.clear();
        if (!handler_)
        {
            error = "in-process MCP handler must not be null";
            return false;
        }
        connected_ = true;
        return true;
    }

    bool request(const nlohmann::json &rpc_request,
                 nlohmann::json &rpc_response,
                 std::chrono::milliseconds,
                 std::string &error) override
    {
        rpc_response = nlohmann::json();
        error.clear();
        if (!connected_ || !handler_)
        {
            error = "in-process MCP transport is not connected";
            return false;
        }
        try
        {
            auto reply = handler_(rpc_request);
            if (!reply.has_value())
            {
                error = "in-process MCP handler returned no response";
                return false;
            }
            rpc_response = std::move(*reply);
            return true;
        }
        catch (const std::exception &e)
        {
            error = agent_sdk::detail::redact_secrets(e.what());
            return false;
        }
        catch (...)
        {
            error = "in-process MCP handler threw an unknown exception";
            return false;
        }
    }

    bool notify(const nlohmann::json &rpc_notification,
                std::chrono::milliseconds,
                std::string &error) override
    {
        error.clear();
        if (!connected_ || !handler_)
        {
            error = "in-process MCP transport is not connected";
            return false;
        }
        try
        {
            handler_(rpc_notification);
            return true;
        }
        catch (const std::exception &e)
        {
            error = agent_sdk::detail::redact_secrets(e.what());
            return false;
        }
        catch (...)
        {
            error = "in-process MCP handler threw an unknown exception";
            return false;
        }
    }

    void close() override { connected_ = false; }
    bool is_connected() const override { return connected_; }

private:
    Handler handler_;
    std::atomic<bool> connected_{false};
};

} // namespace mcp
} // namespace agent_sdk

#endif // AGENT_SDK_HAS_MCP
