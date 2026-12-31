#ifndef BETTERHDC_AGC_H
#define BETTERHDC_AGC_H

#include "auth.h"

#include <string>
#include <vector>

namespace Hdc {
namespace Better {

struct TeamInfo {
    std::string id;
    std::string name;
};

struct DeviceInfo {
    std::string id;
    std::string name;
    std::string udid;
};

struct CertInfo {
    std::string id;
    std::string name;
    std::string objectId;
    std::string certType;
    long long createTime = 0;
    long long expireTime = 0;
};

struct ProfileInfoAgc {
    std::string id;
    std::string name;
    std::string fileUrl;
};

bool GetTeams(const Credentials &credentials, std::vector<TeamInfo> &teams, std::string &error);
bool ListCerts(const Credentials &credentials, const std::string &teamId, std::vector<CertInfo> &certs,
               std::string &error);
bool EnsureDevice(const Credentials &credentials, const std::string &teamId, const std::string &udid,
                  const std::string &deviceName, DeviceInfo &device, std::string &error);
bool ApplyCert(const Credentials &credentials, const std::string &teamId, const std::string &csrPem,
               const std::string &certName, CertInfo &cert, std::string &error);
bool ApplyProfile(const Credentials &credentials, const std::string &teamId, const std::string &bundleName,
                  const std::string &certId, const std::string &deviceId, const std::string &profileName,
                  ProfileInfoAgc &profile, std::string &error);
bool DownloadObject(const Credentials &credentials, const std::string &teamId, const std::string &source,
                    const std::string &destination, std::string &error);
bool DownloadFile(const std::string &url, const std::string &destination, std::string &error);

}  // namespace Better
}  // namespace Hdc

#endif  // BETTERHDC_AGC_H
