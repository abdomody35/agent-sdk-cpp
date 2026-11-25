/*
 * agent-sdk-cpp test support: deterministic raw HTTP scenario server.
 *
 * The server owns a POSIX listening socket on 127.0.0.1 with an ephemeral
 * port. Each handler receives the parsed request and a raw connection, so a
 * test can send a well-formed response, fragment it across writes, delay it,
 * or reset the connection mid-stream.
 */
#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace agent_sdk_test
{

struct ScenarioRequest
{
    std::string method;
    std::string target;
    std::string version;
    std::map<std::string, std::string> headers;
    std::string body;
    std::string raw;

    std::string header(const std::string &name) const
    {
        auto it = headers.find(name);
        return it == headers.end() ? std::string{} : it->second;
    }
};

class RawConnection
{
public:
    explicit RawConnection(int fd) : fd_(fd) {}

    ~RawConnection() { close_socket(false); }

    RawConnection(const RawConnection &) = delete;
    RawConnection &operator=(const RawConnection &) = delete;

    void write(const std::string &data)
    {
        std::size_t sent = 0;
        while (sent < data.size())
        {
            const ssize_t n = ::send(fd_, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
            if (n <= 0)
                return;
            sent += static_cast<std::size_t>(n);
        }
    }

    void write_chunks(const std::vector<std::string> &chunks,
                      std::chrono::milliseconds delay = std::chrono::milliseconds(0))
    {
        for (const auto &chunk : chunks)
        {
            write(chunk);
            if (delay.count() > 0)
                std::this_thread::sleep_for(delay);
        }
    }

    void close() { close_socket(false); }

    /// Close with SO_LINGER 0 so the peer observes a TCP reset.
    void reset() { close_socket(true); }

private:
    void close_socket(bool reset_connection)
    {
        if (fd_ < 0)
            return;

        if (reset_connection)
        {
            linger linger_option{};
            linger_option.l_onoff = 1;
            linger_option.l_linger = 0;
            ::setsockopt(fd_, SOL_SOCKET, SO_LINGER, &linger_option, sizeof(linger_option));
        }

        ::shutdown(fd_, SHUT_RDWR);
        ::close(fd_);
        fd_ = -1;
    }

    int fd_ = -1;
};

class ScenarioServer
{
public:
    using Handler = std::function<void(const ScenarioRequest &, RawConnection &)>;

    ScenarioServer() = default;
    ~ScenarioServer() { stop(); }

    ScenarioServer(const ScenarioServer &) = delete;
    ScenarioServer &operator=(const ScenarioServer &) = delete;

    void set_handler(Handler handler)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        handler_ = std::move(handler);
    }

    void start()
    {
        if (running_.load())
            return;

        listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (listen_fd_ < 0)
            throw std::runtime_error("failed to create test socket");

        int reuse = 1;
        ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = 0;

        if (::bind(listen_fd_, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0)
        {
            ::close(listen_fd_);
            listen_fd_ = -1;
            throw std::runtime_error("failed to bind test socket");
        }

        if (::listen(listen_fd_, 64) != 0)
        {
            ::close(listen_fd_);
            listen_fd_ = -1;
            throw std::runtime_error("failed to listen on test socket");
        }

        socklen_t length = sizeof(address);
        if (::getsockname(listen_fd_, reinterpret_cast<sockaddr *>(&address), &length) != 0)
        {
            ::close(listen_fd_);
            listen_fd_ = -1;
            throw std::runtime_error("failed to read test socket port");
        }
        port_ = ntohs(address.sin_port);

        running_.store(true);
        accept_thread_ = std::thread([this]() { accept_loop(); });
    }

    void stop()
    {
        if (!running_.exchange(false))
            return;

        if (listen_fd_ >= 0)
        {
            ::shutdown(listen_fd_, SHUT_RDWR);
            ::close(listen_fd_);
            listen_fd_ = -1;
        }

        if (accept_thread_.joinable())
            accept_thread_.join();

        std::vector<std::thread> workers;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            workers.swap(workers_);
        }
        for (auto &worker : workers)
        {
            if (worker.joinable())
                worker.join();
        }
    }

    std::string base_url() const
    {
        return "http://127.0.0.1:" + std::to_string(port_);
    }

    int port() const { return port_; }

    std::vector<ScenarioRequest> requests() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return requests_;
    }

    std::size_t request_count() const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return requests_.size();
    }

    ScenarioRequest request(std::size_t index) const
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (index >= requests_.size())
            throw std::out_of_range("scenario request index out of range");
        return requests_[index];
    }

private:
    void accept_loop()
    {
        while (running_.load())
        {
            sockaddr_in peer{};
            socklen_t peer_length = sizeof(peer);
            const int fd = ::accept(listen_fd_, reinterpret_cast<sockaddr *>(&peer), &peer_length);
            if (fd < 0)
            {
                if (!running_.load())
                    break;
                continue;
            }

            std::lock_guard<std::mutex> lock(mutex_);
            workers_.emplace_back([this, fd]() { serve_connection(fd); });
        }
    }

    static bool read_until(int fd, std::string &buffer, const std::string &delimiter)
    {
        while (buffer.find(delimiter) == std::string::npos)
        {
            char chunk[4096];
            const ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0)
                return false;
            buffer.append(chunk, static_cast<std::size_t>(n));
            if (buffer.size() > 16 * 1024 * 1024)
                return false;
        }
        return true;
    }

    static std::string lowercase(std::string value)
    {
        for (char &c : value)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return value;
    }

    static std::string trim(std::string value)
    {
        while (!value.empty() && (value.back() == '\r' || value.back() == ' ' || value.back() == '\t'))
            value.pop_back();
        std::size_t begin = 0;
        while (begin < value.size() && (value[begin] == ' ' || value[begin] == '\t'))
            ++begin;
        return value.substr(begin);
    }

    void serve_connection(int fd)
    {
        std::string buffer;
        if (!read_until(fd, buffer, "\r\n\r\n"))
        {
            ::close(fd);
            return;
        }

        const auto header_end = buffer.find("\r\n\r\n");
        const std::string head = buffer.substr(0, header_end);
        std::string body = buffer.substr(header_end + 4);

        std::istringstream stream(head);
        std::string request_line;
        std::getline(stream, request_line);
        if (!request_line.empty() && request_line.back() == '\r')
            request_line.pop_back();

        ScenarioRequest request;
        request.raw = head + "\r\n\r\n";

        {
            std::istringstream line_stream(request_line);
            line_stream >> request.method >> request.target >> request.version;
        }

        std::string line;
        while (std::getline(stream, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto colon = line.find(':');
            if (colon == std::string::npos)
                continue;
            request.headers[lowercase(trim(line.substr(0, colon)))] = trim(line.substr(colon + 1));
        }

        std::size_t content_length = 0;
        const auto length_it = request.headers.find("content-length");
        if (length_it != request.headers.end())
        {
            try
            {
                content_length = static_cast<std::size_t>(std::stoull(length_it->second));
            }
            catch (const std::exception &)
            {
                content_length = 0;
            }
        }

        while (body.size() < content_length)
        {
            char chunk[4096];
            const ssize_t n = ::recv(fd, chunk, sizeof(chunk), 0);
            if (n <= 0)
                break;
            body.append(chunk, static_cast<std::size_t>(n));
        }

        request.body = body;
        request.raw += body;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            requests_.push_back(request);
        }

        Handler handler;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            handler = handler_;
        }

        RawConnection connection(fd);
        if (handler)
        {
            try
            {
                handler(request, connection);
            }
            catch (...)
            {
                // A test handler must never take down the accept loop.
            }
        }
        connection.close();
    }

    int listen_fd_ = -1;
    int port_ = 0;
    std::atomic<bool> running_{false};
    std::thread accept_thread_;
    mutable std::mutex mutex_;
    std::vector<ScenarioRequest> requests_;
    std::vector<std::thread> workers_;
    Handler handler_;
};

inline std::string http_reason(int status)
{
    switch (status)
    {
    case 200:
        return "OK";
    case 201:
        return "Created";
    case 202:
        return "Accepted";
    case 400:
        return "Bad Request";
    case 401:
        return "Unauthorized";
    case 403:
        return "Forbidden";
    case 429:
        return "Too Many Requests";
    case 500:
        return "Internal Server Error";
    case 503:
        return "Service Unavailable";
    default:
        return "Status";
    }
}

inline std::string http_response(int status,
                                 const std::string &body,
                                 const std::string &content_type = "text/event-stream",
                                 const std::map<std::string, std::string> &headers = {})
{
    std::ostringstream response;
    response << "HTTP/1.1 " << status << " " << http_reason(status) << "\r\n";
    response << "Content-Type: " << content_type << "\r\n";
    response << "Content-Length: " << body.size() << "\r\n";
    response << "Connection: close\r\n";
    for (const auto &header : headers)
        response << header.first << ": " << header.second << "\r\n";
    response << "\r\n";
    response << body;
    return response.str();
}

} // namespace agent_sdk_test
