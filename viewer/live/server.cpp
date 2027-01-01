#include "server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <condition_variable>
#include <csignal>
#include <cstring>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <thread>

namespace callsign::live {
namespace {

constexpr std::size_t most_request_bytes = 64 * 1024;
constexpr int most_connections = 32;
constexpr int silence_s = 10;  // столько ждём молчащее соединение

int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

std::string decoded(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '+') out += ' ';
        else if (text[i] == '%' && i + 2 < text.size() && hex(text[i + 1]) >= 0 && hex(text[i + 2]) >= 0) {
            out += static_cast<char>(hex(text[i + 1]) * 16 + hex(text[i + 2]));
            i += 2;
        } else out += text[i];
    }
    return out;
}

void read_values(std::string_view text, std::map<std::string, std::string>& values) {
    while (!text.empty()) {
        const std::string_view pair = text.substr(0, text.find('&'));
        const std::size_t equals = pair.find('=');
        if (equals != std::string_view::npos) values[decoded(pair.substr(0, equals))] = decoded(pair.substr(equals + 1));
        text.remove_prefix(std::min(text.size(), pair.size() + 1));
    }
}

// Значение заголовка, имя в любом регистре.
std::optional<std::string> header(std::string_view head, std::string_view name) {
    for (std::size_t at = head.find("\r\n"); at != std::string_view::npos; at = head.find("\r\n", at + 2)) {
        const std::string_view line = head.substr(at + 2, head.find("\r\n", at + 2) - at - 2);
        if (line.size() <= name.size() || line[name.size()] != ':') continue;
        const bool same = std::equal(name.begin(), name.end(), line.begin(), [](char a, char b) {
            return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
        });
        if (!same) continue;
        const std::size_t from = line.find_first_not_of(' ', name.size() + 1);
        return from == std::string_view::npos ? std::string{} : std::string(line.substr(from));
    }
    return std::nullopt;
}

bool send_all(int connection, std::string_view text) {
    while (!text.empty()) {
        const ssize_t sent = send(connection, text.data(), text.size(), 0);
        if (sent <= 0) return false;
        text.remove_prefix(static_cast<std::size_t>(sent));
    }
    return true;
}

const char* phrase(int status) {
    switch (status) {
        case 200: return "OK";
        case 303: return "See Other";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 409: return "Conflict";
        default: return "Internal Server Error";
    }
}

void send_answer(int connection, const Answer& answer) {
    std::string head = "HTTP/1.1 " + std::to_string(answer.status) + " " + phrase(answer.status) + "\r\nContent-Type: " + answer.type +
                       "\r\nContent-Length: " + std::to_string(answer.body.size()) +
                       "\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\nConnection: close\r\n";
    if (!answer.location.empty()) head += "Location: " + answer.location + "\r\n";
    if (send_all(connection, head + "\r\n")) send_all(connection, answer.body);
}

// Пусто: соединение закрылось или замолчало, отвечать некому.
std::optional<std::string> read_request(int connection, std::size_t& body_at) {
    std::string text;
    std::size_t whole = most_request_bytes;
    body_at = std::string::npos;
    char buffer[4096];
    while (text.size() < whole) {
        const ssize_t got = recv(connection, buffer, sizeof(buffer), 0);
        if (got <= 0) return std::nullopt;
        text.append(buffer, static_cast<std::size_t>(got));
        if (body_at != std::string::npos) continue;
        const std::size_t end = text.find("\r\n\r\n");
        if (end == std::string::npos) continue;
        body_at = end + 4;
        std::size_t length = 0;
        if (const auto said = header(std::string_view(text).substr(0, end), "Content-Length")) {
            std::from_chars(said->data(), said->data() + said->size(), length);
        }
        if (length > most_request_bytes - std::min(body_at, most_request_bytes)) return std::nullopt;
        whole = body_at + length;
    }
    if (body_at == std::string::npos) return std::nullopt;
    return text;
}

void serve(int connection, const std::string& host, const std::function<Answer(const Request&)>& answer) {
    std::size_t body_at = 0;
    const auto text = read_request(connection, body_at);
    if (!text) return;
    const std::string_view head = std::string_view(*text).substr(0, body_at - 4);
    const std::string_view first = head.substr(0, head.find("\r\n"));
    const std::size_t a = first.find(' '), b = first.rfind(' ');
    if (a == std::string_view::npos || a == b) return send_answer(connection, {400, plain, "Непонятный запрос", {}});
    // Чужой сайт может заставить браузер обратиться сюда, но имя и место, откуда он пришёл, подделать не может.
    const auto origin = header(head, "Origin");
    if (header(head, "Host") != host) return send_answer(connection, {403, plain, "Открой http://" + host, {}});
    // Картинка или ссылка с чужого сайта приходит без Origin, зато браузер сам пишет, откуда она.
    const auto site = header(head, "Sec-Fetch-Site");
    if ((origin && *origin != "http://" + host) || (site && *site != "same-origin" && *site != "none")) {
        return send_answer(connection, {403, plain, "Отвечаю только своей странице", {}});
    }
    Request request;
    request.method = first.substr(0, a);
    const std::string_view target = first.substr(a + 1, b - a - 1);
    const std::size_t question = target.find('?');
    request.path = target.substr(0, question);
    if (question != std::string_view::npos) read_values(target.substr(question + 1), request.values);
    if (request.method == "POST") {
        if (!origin) return send_answer(connection, {403, plain, "Отвечаю только своей странице", {}});
        read_values(std::string_view(*text).substr(body_at), request.values);
    }
    send_answer(connection, answer(request));
}

}  // namespace

std::string Request::value(const std::string& name) const {
    const auto found = values.find(name);
    return found == values.end() ? std::string{} : found->second;
}

struct Server::Shared {
    std::atomic<bool> stopping = false;
    std::mutex mutex;
    std::condition_variable less;
    int connections = 0;
};

Server::Server(std::uint16_t port) {
    std::signal(SIGPIPE, SIG_IGN);  // закрытая вкладка не должна ронять программу
    socket_ = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_ < 0) throw std::runtime_error("не удалось открыть соединение");
    const int yes = 1;
    setsockopt(socket_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(address);
    auto* plain_address = reinterpret_cast<sockaddr*>(&address);
    if (bind(socket_, plain_address, size) != 0 || listen(socket_, 16) != 0 || getsockname(socket_, plain_address, &size) != 0) {
        close(socket_);
        throw std::runtime_error("порт " + std::to_string(port) + " занят");
    }
    port_ = ntohs(address.sin_port);
    shared_ = std::make_unique<Shared>();
}

Server::~Server() { close(socket_); }

std::string Server::address() const { return "http://127.0.0.1:" + std::to_string(port_); }

void Server::stop() { shared_->stopping = true; }

void Server::run(const std::function<Answer(const Request&)>& answer) {
    const std::string host = "127.0.0.1:" + std::to_string(port_);
    while (!shared_->stopping) {
        pollfd waiting{socket_, POLLIN, 0};
        if (poll(&waiting, 1, 100) <= 0) continue;
        const int connection = accept(socket_, nullptr, nullptr);
        if (connection < 0) continue;
        const timeval patience{silence_s, 0};
        setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof(patience));
        setsockopt(connection, SOL_SOCKET, SO_SNDTIMEO, &patience, sizeof(patience));
        {
            std::unique_lock lock(shared_->mutex);
            shared_->less.wait(lock, [&] { return shared_->connections < most_connections; });
            ++shared_->connections;
        }
        std::thread([this, connection, host, &answer] {
            serve(connection, host, answer);
            close(connection);
            const std::lock_guard lock(shared_->mutex);
            --shared_->connections;
            shared_->less.notify_all();
        }).detach();
    }
    std::unique_lock lock(shared_->mutex);
    shared_->less.wait(lock, [&] { return shared_->connections == 0; });
}

}  // namespace callsign::live
