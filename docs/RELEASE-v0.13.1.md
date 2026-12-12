# FBW-X Director v0.13.1 发布记录

发布日期：2026-12-12
Release：<https://github.com/inkcool1017-lab/fbw-x-director/releases/tag/v0.13.1>

## 资产

| 资产 | 大小（字节） | SHA-256 |
|---|---|---|
| `FBW-X-Director-0.13.1-Setup.exe`（完整安装包） | 257,619,636 | `23437f7df892329c5dc1bf4e381573ed8332c03f918e87dfc46a73224038a113` |
| `FBW-X-Director-0.13.1-Online-Update.exe`（在线更新包） | 31,021,922 | `3328a6c921635fa45af0c5cd3192009155ef71be5ddc71ce35d1111f02508f14` |

远端校验：GitHub Release 资产 digest 与上表 SHA-256 一致（API `digest` 字段，`sha256:` 前缀），size 与本地一致。

## 测试基线

- 原生自测：632 项通过，0 失败
- 更新器测试：55 项通过，0 失败

## 更新通道

- 0.13.x：`https://frivolous.top/updates/v2/windows-x64.json`（`fbwx-update/2`，无签名，SHA-256 校验）
- 0.12.x 旧登录版：`https://frivolous.top/api/desktop/updates/windows-x64`（ECDSA 签名信封，payload 0.12.21）
- 两条通道独立，互不覆盖；旧版资产与服务端全部保留。

## 0.13.1 变更摘要

- 项目删除：清理项目、历史、媒体、任务、画布与媒体文件；项目下拉菜单加入"删除当前项目"，带确认。
- 补充删除项目的本地测试。
- 原生自测 632 项通过，更新器 55 项通过。