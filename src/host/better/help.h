#ifndef BHDC_HELP_H
#define BHDC_HELP_H

#include <string>
#include <vector>

#include "json.h"

namespace Hdc {
namespace Better {

struct SpecOption {
    std::string name;
    std::string argument;
    std::string description;
    std::string fallback;
    bool required = false;
};

struct SpecArgument {
    std::string name;
    std::string description;
    bool required = false;
};

struct SpecField {
    std::string name;
    std::string type;
    std::string description;
};

struct SpecCommand {
    std::string name;
    std::string summary;
    std::vector<std::string> usage;
    std::vector<SpecArgument> arguments;
    std::vector<SpecOption> options;
    std::vector<SpecField> jsonFields;
    bool dryRun = false;
    bool confirmation = false;
};

struct SpecError {
    std::string code;
    std::string exitCode;
    std::string meaning;
    std::string fix;
};

// 命令清单是稳定契约：帮助文本与 help --json 都由它生成。
const std::vector<SpecCommand> &CommandTable();
const std::vector<SpecError> &ErrorTable();
const SpecCommand *FindCommand(const std::string &name);

// 人读的帮助文本。
std::string RenderCommandHelp(const SpecCommand &command);
std::string RenderCommandList();

// 机器可读的清单。
JsonValue RenderSchema();

}  // namespace Better
}  // namespace Hdc

#endif  // BHDC_HELP_H
