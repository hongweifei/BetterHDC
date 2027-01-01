#include "help.h"

#include <sstream>

#ifndef BHDC_VERSION
#define BHDC_VERSION "0.0.0"
#endif

namespace Hdc {
namespace Better {

namespace {

std::vector<SpecOption> CommonOptions(bool dryRun, bool confirmation)
{
    std::vector<SpecOption> options;
    options.push_back({"--target", "<连接键>", "只对指定设备执行，默认使用唯一已连接设备", "全部设备", false});
    options.push_back({"--json", "", "输出结构化结果，字段见 json 段", "人读文本", false});
    options.push_back({"--help", "", "打印本命令的帮助", "", false});
    if (dryRun) {
        options.push_back({"--dry-run", "", "只打印将要执行的命令，不写任何数据", "false", false});
    }
    if (confirmation) {
        options.push_back({"--yes", "", "跳过确认；非交互环境下必须显式给出", "false", false});
    }
    return options;
}

std::vector<SpecError> BuildErrorTable()
{
    return {
        {"usage", "2", "命令或参数不合法，例如未知命令、未知选项、缺少必填参数", "bhdc help --json 查看命令与参数"},
        {"login-required", "1", "凭据缺失或已失效，需要先完成浏览器授权", "bhdc login"},
        {"agc", "1", "AppGallery Connect 拒绝了请求，例如令牌失效、网络不可达", "bhdc doctor 查看体检结果"},
        {"certificate-quota", "1", "团队的调试证书名额已用满，每个团队最多 3 张", "bhdc cert list 后执行 bhdc cert delete <证书ID> --yes"},
        {"device-not-found", "1", "没有可用的设备，或者连接键不匹配", "bhdc targets --json 查看已连接设备"},
        {"device-unauthorized", "1", "设备未授权调试，需要在设备上允许 USB 调试", "在设备上允许调试后执行 bhdc targets --json"},
        {"device-not-registered", "1", "设备未登记到账号，无法申请包含该设备的 Profile", "bhdc device register"},
        {"signing", "1", "签名、验签或密钥材料生成失败", "bhdc doctor 查看签名工具与材料"},
        {"install", "1", "安装失败，bundle manager 返回了错误码", "bhdc install --auto-sign <hap> 重试，或按输出的错误码处理"},
        {"io", "1", "文件读写失败，例如路径不可写、磁盘已满", "检查输出目录与材料目录的权限"},
        {"confirmation-required", "1", "需要确认但没有交互终端，且未给出 --yes", "在命令后加 --yes"},
        {"unsupported", "1", "当前平台或账号不支持该操作", "按提示改用支持的组合"},
        {"internal", "1", "未预期的内部错误", "bhdc doctor 后带上输出反馈"},
    };
}

}  // namespace

const std::vector<SpecCommand> &CommandTable()
{
    static const std::vector<SpecCommand> table = {
        {"targets",
         "列出已连接设备",
         {"bhdc targets [--json]"},
         {},
         CommonOptions(false, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"targets", "array",
           "设备数组，元素含 connectKey、connType、status、devName、authorized"}},
         false,
         false},
        {"login",
         "在浏览器里完成华为账号授权，写入凭据",
         {"bhdc login [--yes] [--json] [--dry-run]"},
         {},
         CommonOptions(true, true),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"uid", "string", "账号标识，已脱敏"},
          {"teamId", "string", "默认团队标识"}},
         true,
         true},
        {"logout",
         "删除本机凭据与材料",
         {"bhdc logout [--yes] [--json] [--dry-run]"},
         {},
         CommonOptions(true, true),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"removed", "array", "被删除的路径"}},
         true,
         true},
        {"device udid",
         "读取当前设备的设备标识",
         {"bhdc device udid [--target <连接键>] [--json] [--dry-run]"},
         {},
         CommonOptions(true, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"udid", "string", "设备标识前八位加省略号"},
          {"udidLength", "number", "设备标识长度"}},
         true,
         false},
        {"device list",
         "同时列出本机连接设备与账号下已登记设备",
         {"bhdc device list [--target <连接键>] [--json] [--dry-run]"},
         {},
         CommonOptions(true, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"targets", "array", "本机设备数组"},
          {"teams", "array", "团队数组，元素含 teamId、teamName、devices"}},
         true,
         false},
        {"device register",
         "把当前设备登记到账号",
         {"bhdc device register [--target <连接键>] [--team <团队ID>] [--json] [--dry-run]"},
         {},
         CommonOptions(true, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"teamId", "string", "团队标识"},
          {"registered", "boolean", "本次是否新登记"}},
         true,
         false},
        {"cert apply",
         "申请调试证书与绑定包名的 Profile，已有可用证书时复用",
         {"bhdc cert apply --bundle <包名> [--force] [--team <团队ID>] [--target <连接键>] [--json] [--dry-run]"},
         {},
         CommonOptions(true, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"certificateNotAfter", "string", "证书到期时间"},
          {"profileNotAfter", "string", "Profile 到期时间"},
          {"reused", "boolean", "是否复用了本机已有证书"}},
         true,
         false},
        {"cert list",
         "列出本机材料、账号证书名额与每个团队的名额占用",
         {"bhdc cert list [--team <团队ID>] [--json] [--dry-run]"},
         {},
         CommonOptions(true, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"certificates", "array", "本机证书数组"},
          {"profiles", "array", "本机 Profile 数组"},
          {"teams", "array", "团队数组，元素含 certLimit、used、remaining、certificates"}},
         true,
         false},
        {"cert delete",
         "删除账号上的一张调试证书",
         {"bhdc cert delete <证书ID> [--team <团队ID>] [--yes] [--json] [--dry-run]"},
         {{"证书ID", "要删除的调试证书标识，由 cert list 给出", true}},
         CommonOptions(true, true),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"certId", "string", "被删除的证书标识"},
          {"certName", "string", "被删除的证书名称"},
          {"teamId", "string", "团队标识"}},
         true,
         true},
        {"sign",
         "签名并验签一个 HAP",
         {"bhdc sign <hap> [--out <路径>] [--bundle <包名>] [--target <连接键>] [--json] [--dry-run]"},
         {{"hap", "待签名的安装包路径", true}},
         CommonOptions(true, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"output", "string", "签名产物路径"},
          {"verified", "boolean", "验签是否通过"}},
         true,
         false},
        {"install --auto-sign",
         "申请材料、签名、验签并安装一个或多个 HAP",
         {"bhdc install --auto-sign <hap> [hap ...] [--bundle <包名>] [--target <连接键>] [--json] [--dry-run]"},
         {{"hap", "安装包路径，多个包按主包在前、共享包在后", true}},
         CommonOptions(true, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"},
          {"installed", "array", "已安装的包名"},
          {"output", "string", "最后一个签名产物路径"}},
         true,
         false},
        {"doctor",
         "逐项体检登录态、名额、设备、签名工具与安装包",
         {"bhdc doctor [<hap>] [--target <连接键>] [--json]"},
         {{"hap", "可选，检查安装包的包名、版本与最低 API", false}},
         CommonOptions(false, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "全部检查通过才为真"},
          {"checks", "array", "检查项数组，元素含 name、status、detail、fix"}},
         false,
         false},
        {"shell",
         "在设备上执行命令",
         {"bhdc shell <命令> [--target <连接键>]"},
         {{"命令", "要在设备上执行的命令与参数", true}},
         CommonOptions(false, false),
         {},
         false,
         false},
        {"file send",
         "上传文件到设备",
         {"bhdc file send <本地路径> <设备路径> [--target <连接键>]"},
         {{"本地路径", "本机文件路径", true}, {"设备路径", "设备上的目标路径", true}},
         CommonOptions(false, false),
         {},
         false,
         false},
        {"file recv",
         "从设备下载文件",
         {"bhdc file recv <设备路径> <本地路径> [--target <连接键>]"},
         {{"设备路径", "设备上的文件路径", true}, {"本地路径", "本机目标路径", true}},
         CommonOptions(false, false),
         {},
         false,
         false},
        {"uninstall",
         "卸载设备上的应用",
         {"bhdc uninstall <包名> [--target <连接键>] [--json]"},
         {{"包名", "要卸载的应用包名", true}},
         CommonOptions(false, false),
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"ok", "boolean", "是否成功"}},
         false,
         false},
        {"help",
         "打印命令清单，--json 输出机器可读的完整规范",
         {"bhdc help", "bhdc help --json", "bhdc <命令> --help"},
         {},
         {{"--json", "", "输出结构化清单", "人读文本", false}},
         {{"schema", "number", "固定为 1"},
          {"version", "string", "bhdc 版本号"},
          {"commands", "array", "命令数组，元素含 name、summary、usage、arguments、options、jsonFields、exitCodes"},
          {"errors", "array", "错误码数组，元素含 code、exitCode、meaning、fix"}},
         false,
         false},
    };
    return table;
}

const std::vector<SpecError> &ErrorTable()
{
    static const std::vector<SpecError> table = BuildErrorTable();
    return table;
}

const SpecCommand *FindCommand(const std::string &name)
{
    for (const auto &command : CommandTable()) {
        if (command.name == name) {
            return &command;
        }
    }
    return nullptr;
}

namespace {

void AppendOptionLine(std::ostringstream &stream, const SpecOption &option)
{
    stream << "  " << option.name;
    if (!option.argument.empty()) {
        stream << " " << option.argument;
    }
    stream << "\n      " << option.description;
    if (!option.fallback.empty()) {
        stream << "（默认：" << option.fallback << "）";
    }
    stream << "\n";
}

}  // namespace

std::string RenderCommandHelp(const SpecCommand &command)
{
    std::ostringstream stream;
    stream << command.summary << "\n\n用法：\n";
    for (const auto &usage : command.usage) {
        stream << "  " << usage << "\n";
    }
    if (!command.arguments.empty()) {
        stream << "\n参数：\n";
        for (const auto &argument : command.arguments) {
            stream << "  " << argument.name << (argument.required ? "（必填）" : "（可选）") << "\n      "
                   << argument.description << "\n";
        }
    }
    stream << "\n选项：\n";
    for (const auto &option : command.options) {
        AppendOptionLine(stream, option);
    }
    if (!command.jsonFields.empty()) {
        stream << "\n--json 字段：\n";
        for (const auto &field : command.jsonFields) {
            stream << "  " << field.name << " <" << field.type << ">\n      " << field.description << "\n";
        }
    }
    stream << "\n退出码：\n  0 成功\n  1 业务失败，JSON 的 errors 里给出稳定错误码\n  2 命令或参数不合法\n";
    return stream.str();
}

std::string RenderCommandList()
{
    std::ostringstream stream;
    stream << "用法：bhdc <命令> [参数] [选项]\n\n命令：\n";
    for (const auto &command : CommandTable()) {
        stream << "  " << command.name << "\n      " << command.summary << "\n";
    }
    stream << "\n查看单个命令的完整说明：bhdc <命令> --help\n";
    stream << "机器可读的完整规范：bhdc help --json\n";
    return stream.str();
}

namespace {

JsonValue OptionsToJson(const std::vector<SpecOption> &options)
{
    JsonValue array = JsonValue::Array();
    for (const auto &option : options) {
        JsonValue item = JsonValue::Object();
        item["name"] = JsonValue(option.name);
        item["argument"] = JsonValue(option.argument);
        item["description"] = JsonValue(option.description);
        item["default"] = JsonValue(option.fallback);
        item["required"] = JsonValue(option.required);
        array.MutableArray().push_back(item);
    }
    return array;
}

JsonValue ErrorsToJson()
{
    JsonValue array = JsonValue::Array();
    for (const auto &error : ErrorTable()) {
        JsonValue item = JsonValue::Object();
        item["code"] = JsonValue(error.code);
        item["exitCode"] = JsonValue(error.exitCode);
        item["meaning"] = JsonValue(error.meaning);
        item["fix"] = JsonValue(error.fix);
        array.MutableArray().push_back(item);
    }
    return array;
}

}  // namespace

JsonValue RenderSchema()
{
    JsonValue root = JsonValue::Object();
    root["schema"] = JsonValue(1.0);
    root["version"] = JsonValue(std::string(BHDC_VERSION));
    JsonValue commands = JsonValue::Array();
    for (const auto &command : CommandTable()) {
        JsonValue item = JsonValue::Object();
        item["name"] = JsonValue(command.name);
        item["summary"] = JsonValue(command.summary);
        JsonValue usage = JsonValue::Array();
        for (const auto &line : command.usage) {
            usage.MutableArray().push_back(JsonValue(line));
        }
        item["usage"] = usage;
        JsonValue arguments = JsonValue::Array();
        for (const auto &argument : command.arguments) {
            JsonValue entry = JsonValue::Object();
            entry["name"] = JsonValue(argument.name);
            entry["description"] = JsonValue(argument.description);
            entry["required"] = JsonValue(argument.required);
            arguments.MutableArray().push_back(entry);
        }
        item["arguments"] = arguments;
        item["options"] = OptionsToJson(command.options);
        JsonValue fields = JsonValue::Array();
        for (const auto &field : command.jsonFields) {
            JsonValue entry = JsonValue::Object();
            entry["name"] = JsonValue(field.name);
            entry["type"] = JsonValue(field.type);
            entry["description"] = JsonValue(field.description);
            fields.MutableArray().push_back(entry);
        }
        item["jsonFields"] = fields;
        item["dryRun"] = JsonValue(command.dryRun);
        item["confirmation"] = JsonValue(command.confirmation);
        JsonValue exitCodes = JsonValue::Array();
        exitCodes.MutableArray().push_back(JsonValue("0"));
        exitCodes.MutableArray().push_back(JsonValue("1"));
        exitCodes.MutableArray().push_back(JsonValue("2"));
        item["exitCodes"] = exitCodes;
        commands.MutableArray().push_back(item);
    }
    root["commands"] = commands;
    root["errors"] = ErrorsToJson();
    return root;
}

}  // namespace Better
}  // namespace Hdc
