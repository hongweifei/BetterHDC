#ifndef BHDC_RUNNER_H
#define BHDC_RUNNER_H

#include <string>
#include <vector>

namespace Hdc {
namespace Better {

struct ProcessResult {
    int exitCode = -1;
    std::string output;
    std::string error;
    bool started = false;
    bool timedOut = false;
};

ProcessResult RunProcess(const std::vector<std::string> &arguments, int timeoutSeconds = 60,
                         const std::string &input = "");

}  // namespace Better
}  // namespace Hdc

#endif  // BHDC_RUNNER_H
