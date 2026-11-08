#pragma once

// 将 romfs 中预生成的 forwarder NSP 拆分出 NCA 并注册到 NCM，实现桌面图标安装。
// 仅 Switch 平台提供实现；其他平台请勿调用。

#include <cstdint>

namespace forwarder {

// 安装结果分类，调用方据此决定提示文案（见各语言 hints.install_*）。
enum class Error {
    Ok,
    MissingNsp,    // romfs 中没有 forwarder NSP（BUILTIN_NSP 关闭时构建）
    ParseFailed,   // NSP 头或条目损坏
    OpenStorage,   // 打开 NCM content storage 失败（如 SD 未挂载）
    WriteNca,      // 写入 NCA 失败（如存储空间不足）
    ReadCnmt,      // 读取 cnmt 元数据失败
    MetaDb,        // 提交 content meta 数据库失败
    AppRecord,     // 推送应用记录失败
    AmUnavailable, // 获取应用管理器接口失败
};

struct InstallResult {
    Error error = Error::Ok;
    uint64_t title_id = 0; // 仅 error == Ok 时有效
    int32_t sys = 0;       // 底层 libnx Result，仅用于日志排错
};

// 安装内置 forwarder 到指定 NCM 存储（NcmStorageId：0=NAND, 2=SD）。
InstallResult install(int storage_id);

}  // namespace forwarder
