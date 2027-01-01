#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>

namespace callsign::live {

struct Request {
    std::string method;
    std::string path;                            // без того, что после «?»
    std::map<std::string, std::string> values;  // из адреса или из формы
    std::string value(const std::string& name) const;  // нет такого: пусто
};

inline constexpr const char* html = "text/html; charset=utf-8";
inline constexpr const char* plain = "text/plain; charset=utf-8";
inline constexpr const char* json = "application/json";

struct Answer {
    int status = 200;
    const char* type = plain;
    std::string body;
    std::string location;  // куда перейти, для 303
};

// Отвечает браузеру только на этом же компьютере: слушает 127.0.0.1, из сети не виден.
// Чужим сайтам, открытым в том же браузере, отказывает: смотрит, к какому имени обратились и откуда пришла форма.
class Server {
public:
    // Порт 0: любой свободный. Занятый порт: std::runtime_error.
    explicit Server(std::uint16_t port);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    std::string address() const;  // http://127.0.0.1:порт

    // Не возвращается, пока не позвали stop. Каждый запрос в своём потоке: браузер держит и пустые соединения.
    void run(const std::function<Answer(const Request&)>& answer);
    void stop();

private:
    struct Shared;
    int socket_ = -1;
    std::uint16_t port_ = 0;
    std::unique_ptr<Shared> shared_;
};

}  // namespace callsign::live
