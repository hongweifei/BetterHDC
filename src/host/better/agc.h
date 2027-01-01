#ifndef BHDC_AGC_H
#define BHDC_AGC_H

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
    // AGC 的 createTime 在设备接口里是 "YYYY-MM-DD HH:MM:SS.mmm" 字符串，在证书接口里是毫秒时间戳。
    std::string registeredAt;
    long long createTime = 0;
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

// 设备标识统一成大写后比对。
std::string NormalizeUdid(const std::string &udid);
bool GetTeams(const Credentials &credentials, std::vector<TeamInfo> &teams, std::string &error);
bool ListCerts(const Credentials &credentials, const std::string &teamId, std::vector<CertInfo> &certs,
               std::string &error);
bool DeleteCert(const Credentials &credentials, const std::string &teamId, const std::string &certId,
                std::string &error);
bool ListDevices(const Credentials &credentials, const std::string &teamId, std::vector<DeviceInfo> &devices,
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

#endif  // BHDC_AGC_H
