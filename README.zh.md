<div align="center">

[🇬🇧 English](README.en.md) · [🇫🇷 Français](README.fr.md) · [🇨🇳 简体中文](README.zh.md) · [🇩🇪 Deutsch](README.de.md) · [🇪🇸 Español](README.es.md) · [🇮🇹 Italiano](README.it.md)

# GoldenBridge

**由 Gabriel VIENNE 和 Arcadia Contributors 开发并维护**

面向不受支持的 Intel Mac（包括 T1 和 T2 机型）的实验性 macOS 修补项目。

</div>

## Golden Gate 状态

Golden Gate 27 混合支持仍处于实验阶段，尚未完成。目前项目无法生成可启动或可刷写的 Golden Gate 安装器，安装后的系统修补也尚未就绪。请勿将实验性载荷当作安装器使用，也不要为此模式抹掉磁盘。工程状态和待办事项见 [HANDOFF_GOLDENGATE.md](HANDOFF_GOLDENGATE.md)。

macOS 27 Golden Gate 当前状态：
- 混合内核 Darwin 27.2.0 + T2 (`j214kap`) + APFS (`is_arv_enabled=0`) + dyld 缓存 (`x86_64h`/`arm64e`)：启动时功能正常。
- 用户空间模拟 `hao-runtime` (`arm64e` -> `x86_64`)：**3/9 个关键守护进程已验证至 `main()`**（`launchd`、`xpcproxy`、`syslogd`），6 个守护进程正在解决（`opendirectoryd`、`securityd`、`cfprefsd`、`distnoted`、`WindowServer`、`loginwindow` — `libobjc` 类列表遍历循环）。
- 状态：**实验性**（请勿在生产卷上使用）。

GoldenBridge 对现有受支持 macOS 版本提供的修补和 EFI 生成功能，与尚未完成的 Golden Gate 工作相互独立。硬件支持取决于 Mac 机型。修改系统或启动配置前请备份数据。

## 安装 GoldenBridge

仅使用由项目维护者发布的正式安装包，并根据 [CHECKSUMS.md](CHECKSUMS.md) 验证校验和。此源代码副本不包含经过验证的 Golden Gate 安装器。

## 语言

应用界面提供英语、法语、简体中文、德语、西班牙语和意大利语。前往 **设置 → App → 语言**，然后重启 GoldenBridge 以应用选择。此 README 可通过上方链接切换这六种语言。

## 从源代码构建

请参阅 [SOURCE.md](SOURCE.md) 和 [BUILD-FROM-SOURCE-STEP-BY-STEP.md](BUILD-FROM-SOURCE-STEP-BY-STEP.md)。

## 许可证

请参阅 [LICENSE.txt](LICENSE.txt) 和 [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt)。
