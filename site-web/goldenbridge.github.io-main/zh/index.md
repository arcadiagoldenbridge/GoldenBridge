---
layout: home
lang: zh-CN
title: GoldenBridge
hero:
  name: GoldenBridge
  tagline: 为不受支持的 Intel Mac 修补 macOS
  image:
    src: /homepage.png
    alt: GoldenBridge
  actions:
    - theme: brand
      text: 项目状态 →
      link: /START
    - theme: alt
      text: 源代码与构建说明
      link: https://github.com/organisation-arcadia/GoldenBridge
features:
  - title: Golden Gate 27 仍处于实验阶段
    details: "混合支持尚未完成。GoldenBridge 目前无法生成可启动或可刷写的 Golden Gate 安装器，安装后的系统修补也尚未就绪。请勿为此模式抹掉磁盘。"
    link: https://github.com/organisation-arcadia/GoldenBridge/blob/main/HANDOFF_GOLDENGATE.md
    linkText: 查看当前工程状态
  - title: 现有 macOS 修补功能
    details: "GoldenBridge 还包含适用于受支持系统版本的 EFI 生成和系统修补流程。硬件兼容性取决于 Mac 机型和 macOS 版本。"
    link: /MODELS
  - title: 应用支持六种界面语言
    details: "应用提供英语、法语、简体中文、德语、西班牙语和意大利语。前往 设置 → App → 语言，选择后重启应用。"
  - title: 修改系统前请备份
    details: "启动和系统修补可能影响启动流程和系统安全。请保留最新备份，并先阅读对应机型的文档。"
footer: "由 Gabriel VIENNE 和 Arcadia Contributors 开发并维护。This product includes software developed by Dortania and OpenCore Legacy Patcher contributors."
---

<HomeAnnouncements />
