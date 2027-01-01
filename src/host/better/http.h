#ifndef BHDC_HTTP_H
#define BHDC_HTTP_H

#include <map>
#include <string>

namespace Hdc {
namespace Better {

struct HttpResult {
    bool ok = false;
    int httpCode = 0;
    std::string body;
    std::string error;
};

struct CallbackResult {
    bool ok = false;
    bool quit = false;
    std::string tempToken;
    std::string siteId;
    std::string error;
};

class CallbackServer {
public:
    CallbackServer() = default;
    ~CallbackServer();
    CallbackServer(const CallbackServer &) = delete;
    CallbackServer &operator=(const CallbackServer &) = delete;

    bool Start(const std::string &expectedCode, int &port, std::string &error);
    CallbackResult Wait(int timeoutSeconds);
    void Close();

private:
    int listen4 = -1;
    int listen6 = -1;
    std::string expectedCode;
};

HttpResult HttpGet(const std::string &url, const std::map<std::string, std::string> &headers);
HttpResult HttpPostForm(const std::string &url, const std::map<std::string, std::string> &headers,
                        const std::map<std::string, std::string> &fields);
HttpResult HttpPostJson(const std::string &url, const std::map<std::string, std::string> &headers,
                        const std::string &body);
HttpResult HttpDeleteJson(const std::string &url, const std::map<std::string, std::string> &headers,
                          const std::string &body);
HttpResult HttpDownload(const std::string &url, const std::string &destination);
bool OpenBrowser(const std::string &url);
std::string UrlEncode(const std::string &value);

}  // namespace Better
}  // namespace Hdc

#endif  // BHDC_HTTP_H
