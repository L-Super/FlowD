# FlowD 下载器

中文 | [English](README.md)

`flowd-cli` 是命令行工具，`FlowD` 复用原来的 Qt Widgets 界面：新建下载、下载中／已完成列表、设置及帮助。两者共用下载核心，HTTP 断点可以互通。目前只实现了 HTTP(S)，磁力链接及其他未实现协议会在创建文件前被明确拒绝。

在 **设置 → 基本设置** 中，可将语言设为跟随系统、简体中文或 English，将外观设为跟随系统、浅色或深色。切换即刻生效，重启后仍会保留选择。

## 构建

需要 CMake 3.26+、支持 `std::expected` 的 C++23 工具链和 Qt 6.10 或更新版本。仅构建 CLI 时只需要 Qt Core 和 Network；GUI 还需要 Widgets、Sql、Svg 和 LinguistTools，运行时还需 QSQLITE 插件。测试需要 Python 3.9+。第三方依赖在配置阶段通过 `CPMAddPackage` 引入固定版本。离线构建可用 `FLOWD_CPM_FILE` 和 `CPM_<name>_SOURCE` 指向本地脚本和依赖源码。

```sh
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DBUILD_GUI=ON -DBUILD_TEST=ON
cmake --build build-release --config Release --parallel
ctest --test-dir build-release -C Release --output-on-failure
cmake --install build-release --config Release --prefix "$PWD/dist"
```

只构建 CLI 时省略 `-DBUILD_GUI=ON`。找不到 Qt 时传入 `-DCMAKE_PREFIX_PATH=<Qt 安装套件的根目录>`。若要直接从 `build-release/src`（Visual Studio 下为 `build-release/src/Release`）运行，请使用 Qt kit 环境；Windows 下需把该 kit 的 `bin` 加入 `PATH`。构建阶段不再复制 Qt DLL。

`cmake --install` 会用 Qt 的 CMake 部署 API，为本机 Windows、Linux 的目标以及 macOS 的 `FlowD.app` 打包共享 Qt 库和插件。Windows 和 Linux 的 Qt 插件安装到 `bin/plugins`。macOS 的 GUI 插件保留在 `FlowD.app/Contents/PlugIns`，CLI 则安装到 `bin`，不捆绑 Qt。分发时应保留整个安装目录，不要只复制可执行文件。Windows/MSVC 发布时建议从 Visual Studio 开发者终端执行安装，让 Qt 找到 Visual C++ 可再发行组件。

## 使用

```sh
flowd-cli -j 8 --block-size 16 -o video.mp4 https://example.com/video.mp4
flowd-cli --writer positional -o video.mp4 https://example.com/video.mp4
flowd-cli --restart -o video.mp4 https://example.com/video.mp4
flowd-cli --help
```

- 默认最多 8 个下载线程、`mmap` 写入。CLI 和 GUI 按文件大小和线程数自动选择 HTTP 分块，通常为 1–16 MiB；例如默认线程数下，5 MiB 文件会分成 5 个 1 MiB 块。`-j` 支持 1–32，实际线程数不超过总块数。CLI 可用 `--block-size`（1–256 MiB）覆盖新任务的自动选择；`-o` 不填时取 URL 的文件名。
- 每次进度更新都向标准错误输出一行，重定向到日志也会保留过程；`--quiet` 可关闭进度。传输中的测速采样至少间隔 500 毫秒。`speed` 用各线程在最近两个采样点之间收到的字节数除以实际间隔，不计算整次下载的平均速度。`checkpoint` 只统计已写入续传断点的完整块。
- Ctrl+C 停止后，用同一 URL 和同一输出路径重跑即可续传，或在 GUI 任务行点 **Pause**，再点 **Continue**；关闭后重开也可以从任务列表继续。CLI 和 GUI 可互相接续；续传使用断点中记录的分块大小，线程数和写入后端可以更改。
- 只有服务端实际支持 Range，且返回**强 ETag**，才开启并发和续传。否则回退到单流下载；中断后从头开始。发现远端文件变化或状态损坏时不会拼接旧数据，需明确使用 `--restart` 或换输出名。
- 下载时只写同目录下的 `*.flowd.part`，进度写入 `*.flowd.json`；同一输出使用 `*.flowd.lock` 防止重复写入。未写入断点的块可能重下。完成后才发布最终文件，并且绝不覆盖已有成品。若 URL 含签名或凭据，请勿分享断点文件。

## GUI 历史与协议扩展

打开新建下载窗口时，仅当剪贴板内容是一个格式有效、当前支持的下载链接（目前为 HTTP/HTTPS）才自动填入。此时不会联网验证文件是否存在。

- GUI 将任务源、协议、目标、文件列表、状态和时间记录在应用数据目录的 SQLite `flowd_data.db` 的 `flowd_tasks` 表中（可用 `FLOWD_DATA_DIR` 覆盖应用数据目录）。任务 ID 独立于 URL，同一个 URL 可以保存到不同目录。重开后会恢复已完成和未完成记录；此前运行中的任务按暂停显示。移除记录不会删除文件或断点。
- 实际续传由 HTTP 后端校验 `.flowd.json` 和 `.flowd.part`。历史和断点可能包含带签名的 URL，请妥善保管。
- 核心按 URI scheme 选择后端。路径使用 `QString`，内部使用 `std::expected` 传递带错误码的失败结果。目标可为文件或目录，完成结果可包含多文件；HTTP 分块、ETag 和断点格式不进入通用历史模型。当前 HTTP 后端仍依赖 Qt Network，并复用 Qt 的本地文件锁与原子提交能力。

## 写入方案

默认保留“预分配 + 分块 mmap”，用 `vimpunk/mio` 每块映射一次，不在每次接收时重新映射。`--writer positional` 可改用 1 MiB 缓冲的固定偏移写入（POSIX `pwrite` / Windows `WriteFile`）；文件系统不支持可靠的物理预分配时自动回退此后端。两者都直接写同一个目标临时文件，不需要下载完再合并。[写入设计与对照基准](docs/storage.md)

[MIT 许可](LICENSE)
