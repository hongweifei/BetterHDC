# 贡献指南

## 构建

依赖从系统包管理器安装，见 `README.md` 的构建章节。构建入口只有一个：

```bash
bash scripts/build.sh linux
bash scripts/build.sh windows
bash scripts/build.sh macos
```

选择编译器时追加第二个参数：

```bash
bash scripts/build.sh linux clang
bash scripts/build.sh windows clang
```

Windows 在 MSYS2 的 UCRT64 终端（GCC）或 CLANG64 终端（Clang）里执行，依赖用 `pacman` 安装，包名带对应子系统的前缀：UCRT64 用 `mingw-w64-ucrt-x86_64-*`，CLANG64 用 `mingw-w64-clang-x86_64-*`。

## 追上游

```bash
git fetch upstream
git merge upstream/master
```

切换到发布标签：

```bash
git fetch upstream --tags
git checkout -B master OpenHarmony-v6.0-Release
```

## 提交规则

- 一个提交只解决一个主题。
- 提交信息格式为 `前缀: 中文祈使句`，只写一行主题，不加句号，不写正文列表与过程记录。
- 前缀取值为 `feat`、`fix`、`docs`、`build`、`chore`、`refactor`、`test`。
- 示例：`feat: 增加 targets 的 JSON 输出`。
- 不使用内部过程用语。
- 不提交构建产物、签名材料与账号凭据。
- 保留 Apache-2.0 许可证、`NOTICE` 与所有上游版权头。
- 修改命令行为时同时更新 `README.md` 的命令说明。

## 冲突重点

- `BUILD.gn` 与 `bundle.json`：上游构建描述与依赖。
- `src/host/main.cpp`：命令注册与参数切分。
- `src/host/translate.cpp`：命令到协议命令的映射。
- `src/host/server_for_client.cpp`：本地命令与设备命令的分流。
- `src/host/host_app.cpp`：安装结果与退出码。
