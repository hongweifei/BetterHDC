#include "http.h"

#include "runner.h"
#include "store.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <sstream>

#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#else
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#endif

namespace Hdc {
namespace Better {

namespace {

constexpr const char *SuccessPage = "https://devecostudio.huawei.com/console/DevEcoIDE/loginSuccess";
constexpr const char *HttpMarker = "\n__BHDC_HTTP__";

#ifdef _WIN32
using SocketType = SOCKET;
using SocketLength = int;
constexpr SocketType InvalidSocket = INVALID_SOCKET;
#else
using SocketType = int;
using SocketLength = socklen_t;
constexpr SocketType InvalidSocket = -1;
#endif

void CloseSocket(SocketType socket)
{
    if (socket == InvalidSocket) {
        return;
    }
#ifdef _WIN32
    closesocket(socket);
#else
    close(socket);
#endif
}

bool SendAll(SocketType socket, const std::string &data)
{
    size_t sent = 0;
    while (sent < data.size()) {
#ifdef _WIN32
        int count = send(socket, data.data() + sent, static_cast<int>(data.size() - sent), 0);
#else
        ssize_t count = send(socket, data.data() + sent, data.size() - sent, 0);
#endif
        if (count <= 0) {
            return false;
        }
        sent += static_cast<size_t>(count);
    }
    return true;
}

std::string UrlDecode(const std::string &value)
{
    std::string out;
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '+') {
            out.push_back(' ');
        } else if (value[i] == '%' && i + 2 < value.size()) {
            auto hex = [](char ch) -> int {
                if (ch >= '0' && ch <= '9') return ch - '0';
                if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
                if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
                return -1;
            };
            int high = hex(value[i + 1]);
            int low = hex(value[i + 2]);
            if (high >= 0 && low >= 0) {
                out.push_back(static_cast<char>((high << 4) | low));
                i += 2;
            } else {
                out.push_back(value[i]);
            }
        } else {
            out.push_back(value[i]);
        }
    }
    return out;
}

std::map<std::string, std::string> ParseForm(const std::string &text)
{
    std::map<std::string, std::string> result;
    size_t begin = 0;
    while (begin <= text.size()) {
        size_t end = text.find('&', begin);
        if (end == std::string::npos) {
            end = text.size();
        }
        std::string item = text.substr(begin, end - begin);
        size_t equals = item.find('=');
        if (equals != std::string::npos) {
            result[UrlDecode(item.substr(0, equals))] = UrlDecode(item.substr(equals + 1));
        }
        if (end == text.size()) {
            break;
        }
        begin = end + 1;
    }
    return result;
}

std::string HeaderInput(const std::map<std::string, std::string> &headers, std::string &error)
{
    std::string input;
    for (const auto &header : headers) {
        if (header.first.empty() || header.first.find(':') != std::string::npos ||
            header.first.find('\r') != std::string::npos || header.first.find('\n') != std::string::npos) {
            error = "请求头名称无效";
            return "";
        }
        if (header.second.find('\r') != std::string::npos || header.second.find('\n') != std::string::npos) {
            error = "请求头内容无效";
            return "";
        }
        input += header.first + ": " + header.second + "\n";
    }
    return input;
}

std::string StatusError(int httpCode)
{
    if (httpCode == 401 || httpCode == 403) {
        return "登录状态已失效，请重新执行 bhdc login";
    }
    if (httpCode == 429) {
        return "请求过于频繁，请稍后再试";
    }
    if (httpCode >= 500) {
        return "服务暂时不可用，请稍后再试";
    }
    return "请求失败（HTTP " + std::to_string(httpCode) + "）";
}

HttpResult RunCurl(std::vector<std::string> arguments, const std::map<std::string, std::string> &headers)
{
    HttpResult result;
    std::string headerError;
    std::string input = HeaderInput(headers, headerError);
    if (!headerError.empty()) {
        result.error = headerError;
        return result;
    }
    if (!headers.empty()) {
        arguments.insert(arguments.end() - 1, {"--header", "@-"});
    }
    ProcessResult process = RunProcess(arguments, 120, input);
    if (!process.started) {
        result.error = "未找到 curl，请安装 curl 并加入 PATH";
        return result;
    }
    if (process.timedOut) {
        result.error = "网络请求超时";
        return result;
    }
    if (process.exitCode != 0) {
        result.error = "网络请求失败";
        return result;
    }
    size_t position = process.output.rfind(HttpMarker);
    if (position == std::string::npos) {
        result.error = "网络响应格式异常";
        return result;
    }
    result.body = process.output.substr(0, position);
    std::string code = process.output.substr(position + std::strlen(HttpMarker));
    while (!code.empty() && std::isspace(static_cast<unsigned char>(code.back()))) {
        code.pop_back();
    }
    result.httpCode = std::atoi(code.c_str());
    result.ok = result.httpCode >= 200 && result.httpCode < 300;
    if (!result.ok) {
        result.error = StatusError(result.httpCode);
    }
    return result;
}

void Respond(SocketType client, int status, const std::string &reason, const std::string &location = "")
{
    std::string response = "HTTP/1.1 " + std::to_string(status) + " " + reason + "\r\n";
    if (!location.empty()) {
        response += "Location: " + location + "\r\n";
    }
    response += "Content-Length: 0\r\nConnection: close\r\n\r\n";
    SendAll(client, response);
}

bool ParseRequest(const std::string &request, std::string &method, std::string &path,
                  std::map<std::string, std::string> &values)
{
    size_t lineEnd = request.find("\r\n");
    if (lineEnd == std::string::npos) {
        return false;
    }
    std::istringstream line(request.substr(0, lineEnd));
    std::string version;
    if (!(line >> method >> path >> version)) {
        return false;
    }
    size_t headerEnd = request.find("\r\n\r\n");
    std::string body = headerEnd == std::string::npos ? "" : request.substr(headerEnd + 4);
    if (method == "GET") {
        size_t question = path.find('?');
        if (question != std::string::npos) {
            values = ParseForm(path.substr(question + 1));
            path = path.substr(0, question);
        }
    } else if (method == "POST") {
        values = ParseForm(body);
    }
    return true;
}

}  // namespace

std::string UrlEncode(const std::string &value)
{
    static const char *digits = "0123456789ABCDEF";
    std::string out;
    for (unsigned char ch : value) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') {
            out.push_back(static_cast<char>(ch));
        } else {
            out.push_back('%');
            out.push_back(digits[ch >> 4]);
            out.push_back(digits[ch & 0x0F]);
        }
    }
    return out;
}

CallbackServer::~CallbackServer()
{
    Close();
}

bool CallbackServer::Start(const std::string &code, int &port, std::string &error)
{
    expectedCode = code;
#ifdef _WIN32
    static bool winsockReady = false;
    if (!winsockReady) {
        WSADATA data;
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
            error = "Winsock 初始化失败";
            return false;
        }
        winsockReady = true;
    }
#endif
    listen4 = static_cast<SocketType>(socket(AF_INET, SOCK_STREAM, 0));
    if (listen4 == InvalidSocket) {
        error = "无法创建本地回调端口";
        return false;
    }
    int reuse = 1;
    setsockopt(listen4, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = 0;
    if (bind(listen4, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
        listen(listen4, 8) != 0) {
        error = "无法监听本地回调端口";
        Close();
        return false;
    }
    SocketLength length = sizeof(address);
    if (getsockname(listen4, reinterpret_cast<sockaddr *>(&address), &length) != 0) {
        error = "无法读取本地回调端口";
        Close();
        return false;
    }
    port = ntohs(address.sin_port);

    listen6 = static_cast<SocketType>(socket(AF_INET6, SOCK_STREAM, 0));
    if (listen6 != InvalidSocket) {
        int onlyV6 = 1;
        setsockopt(listen6, IPPROTO_IPV6, IPV6_V6ONLY, reinterpret_cast<const char *>(&onlyV6), sizeof(onlyV6));
        setsockopt(listen6, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char *>(&reuse), sizeof(reuse));
        sockaddr_in6 address6 = {};
        address6.sin6_family = AF_INET6;
        address6.sin6_addr = in6addr_loopback;
        address6.sin6_port = htons(static_cast<uint16_t>(port));
        if (bind(listen6, reinterpret_cast<sockaddr *>(&address6), sizeof(address6)) != 0 ||
            listen(listen6, 8) != 0) {
            CloseSocket(listen6);
            listen6 = InvalidSocket;
        }
    }
    return true;
}

CallbackResult CallbackServer::Wait(int timeoutSeconds)
{
    CallbackResult result;
    if (listen4 == InvalidSocket && listen6 == InvalidSocket) {
        result.error = "本地回调服务未启动";
        return result;
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(timeoutSeconds);
    while (true) {
        auto remaining = std::chrono::duration_cast<std::chrono::microseconds>(
            deadline - std::chrono::steady_clock::now());
        if (remaining.count() <= 0) {
            result.error = "等待浏览器授权超时";
            return result;
        }
        fd_set readSet;
        FD_ZERO(&readSet);
        SocketType maxSocket = InvalidSocket;
        if (listen4 != InvalidSocket) {
            FD_SET(listen4, &readSet);
            maxSocket = listen4;
        }
        if (listen6 != InvalidSocket) {
            FD_SET(listen6, &readSet);
#ifndef _WIN32
            if (listen6 > maxSocket) {
                maxSocket = listen6;
            }
#endif
        }
        timeval wait = {};
        wait.tv_sec = static_cast<long>(remaining.count() / 1000000);
        wait.tv_usec = static_cast<long>(remaining.count() % 1000000);
        int ready = select(static_cast<int>(maxSocket) + 1, &readSet, nullptr, nullptr, &wait);
        if (ready <= 0) {
            result.error = "等待浏览器授权超时";
            return result;
        }
        for (SocketType listener : {listen4, listen6}) {
            if (listener == InvalidSocket || !FD_ISSET(listener, &readSet)) {
                continue;
            }
            SocketType client = accept(listener, nullptr, nullptr);
            if (client == InvalidSocket) {
                continue;
            }
#ifdef _WIN32
            DWORD timeout = 3000;
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout), sizeof(timeout));
#else
            timeval timeout = {3, 0};
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
#endif
            std::string request;
            char buffer[2048];
            size_t contentLength = 0;
            size_t headerEnd = std::string::npos;
            while (request.size() < 65536) {
                int count = static_cast<int>(recv(client, buffer, sizeof(buffer), 0));
                if (count <= 0) {
                    break;
                }
                request.append(buffer, static_cast<size_t>(count));
                if (headerEnd == std::string::npos) {
                    headerEnd = request.find("\r\n\r\n");
                    if (headerEnd != std::string::npos) {
                        std::string headers = request.substr(0, headerEnd);
                        std::string lower = headers;
                        std::transform(lower.begin(), lower.end(), lower.begin(),
                                       [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                        size_t position = lower.find("content-length:");
                        if (position != std::string::npos) {
                            contentLength = static_cast<size_t>(std::atoi(headers.c_str() + position + 15));
                            if (contentLength > 8192) {
                                contentLength = 8192;
                            }
                        }
                    }
                }
                if (headerEnd != std::string::npos && request.size() >= headerEnd + 4 + contentLength) {
                    break;
                }
            }
            std::string method;
            std::string path;
            std::map<std::string, std::string> values;
            if (!ParseRequest(request, method, path, values)) {
                Respond(client, 400, "Bad Request");
                CloseSocket(client);
                continue;
            }
            if (path.rfind("/callback", 0) != 0) {
                Respond(client, 404, "Not Found");
                CloseSocket(client);
                continue;
            }
            if (values["code"] != expectedCode) {
                Respond(client, 403, "Forbidden");
                CloseSocket(client);
                continue;
            }
            if (values.find("quit") != values.end()) {
                Respond(client, 302, "Found", SuccessPage);
                CloseSocket(client);
                result.quit = true;
                result.error = "用户在浏览器中取消了登录";
                return result;
            }
            result.tempToken = values["tempToken"];
            result.siteId = values["siteId"];
            if (result.tempToken.empty()) {
                Respond(client, 400, "Bad Request");
                CloseSocket(client);
                continue;
            }
            Respond(client, 302, "Found", SuccessPage);
            CloseSocket(client);
            result.ok = true;
            return result;
        }
    }
}

void CallbackServer::Close()
{
    CloseSocket(listen4);
    CloseSocket(listen6);
    listen4 = InvalidSocket;
    listen6 = InvalidSocket;
}

HttpResult HttpGet(const std::string &url, const std::map<std::string, std::string> &headers)
{
    return RunCurl({"curl", "-sS", "-L", "--max-time", "60", "--write-out", std::string(HttpMarker) + "%{http_code}", url}, headers);
}

HttpResult HttpPostForm(const std::string &url, const std::map<std::string, std::string> &headers,
                        const std::map<std::string, std::string> &fields)
{
    std::vector<std::string> arguments = {"curl", "-sS", "-L", "--max-time", "60",
                                          "--write-out", std::string(HttpMarker) + "%{http_code}"};
    for (const auto &field : fields) {
        arguments.push_back("--data-urlencode");
        arguments.push_back(field.first + "=" + field.second);
    }
    arguments.push_back(url);
    return RunCurl(arguments, headers);
}

HttpResult HttpPostJson(const std::string &url, const std::map<std::string, std::string> &headers,
                        const std::string &body)
{
    auto allHeaders = headers;
    allHeaders["Content-Type"] = "application/json";
    std::vector<std::string> arguments = {"curl", "-sS", "-L", "--max-time", "60",
                                          "--write-out", std::string(HttpMarker) + "%{http_code}",
                                          "--data-binary", body, url};
    return RunCurl(arguments, allHeaders);
}

HttpResult HttpDeleteJson(const std::string &url, const std::map<std::string, std::string> &headers,
                          const std::string &body)
{
    auto allHeaders = headers;
    allHeaders["Content-Type"] = "application/json";
    std::vector<std::string> arguments = {"curl", "-sS", "-L", "--max-time", "60", "-X", "DELETE",
                                          "--write-out", std::string(HttpMarker) + "%{http_code}",
                                          "--data-binary", body, url};
    return RunCurl(arguments, allHeaders);
}

HttpResult HttpDownload(const std::string &url, const std::string &destination)
{
    std::vector<std::string> arguments = {"curl", "-sS", "-L", "--max-time", "120", "-o", destination,
                                          "--write-out", std::string(HttpMarker) + "%{http_code}", url};
    HttpResult result = RunCurl(arguments, {});
    if (!result.ok) {
        std::error_code code;
        std::filesystem::remove(Utf8Path(destination), code);
    }
    return result;
}

bool OpenBrowser(const std::string &url)
{
#ifdef _WIN32
    HINSTANCE result = ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_HIDE);
    return reinterpret_cast<INT_PTR>(result) > 32;
#elif defined(__APPLE__)
    ProcessResult process = RunProcess({"open", url}, 10);
    return process.started && process.exitCode == 0;
#else
    ProcessResult process = RunProcess({"xdg-open", url}, 10);
    return process.started;
#endif
}

}  // namespace Better
}  // namespace Hdc
