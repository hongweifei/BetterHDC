#ifndef BHDC_TOOLS_H
#define BHDC_TOOLS_H

#include "store.h"

#include <string>
#include <vector>

namespace Hdc {
namespace Better {

struct ToolPaths {
    bool ok = false;
    std::string error;
    std::string java;
    std::string hapSignTool;
};

struct ProfileInfo {
    std::string bundleName;
    std::string type;
    std::string notBefore;
    std::string notAfter;
    std::vector<std::string> deviceIds;
    long long notAfterEpoch = 0;
};

struct HapInfo {
    std::string bundleName;
    std::string versionName;
    long long versionCode = 0;
    std::string moduleName;
    std::string moduleType;
    long long minApiVersion = 0;
    long long targetApiVersion = 0;
};

ToolPaths DiscoverTools();
bool GenerateKeyAndCsr(const ToolPaths &tools, const std::string &p12Path, const std::string &csrPath,
                       const std::string &alias, const std::string &subject, bool dryRun,
                       std::vector<std::string> &commands, std::string &error);
bool SignHap(const ToolPaths &tools, const SigningMaterial &material, const std::string &input,
             const std::string &output, const std::string &compatibleVersion, bool dryRun,
             std::vector<std::string> &commands, std::string &error);
bool VerifyHap(const ToolPaths &tools, const std::string &hap, bool dryRun, std::vector<std::string> &commands,
               std::string &error);
bool ParseProfile(const ToolPaths &tools, const std::string &profilePath, ProfileInfo &info, std::string &error);
bool ReadHapInfo(const std::string &hapPath, HapInfo &info, std::string &error);
std::string FormatCommand(const std::vector<std::string> &arguments);

}  // namespace Better
}  // namespace Hdc

#endif  // BHDC_TOOLS_H
