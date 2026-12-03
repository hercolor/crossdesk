<div align="center">
  <img src="apps/desktop/resources/brand/ttremote_1024.png" width="128" alt="TT远程图标" />
  <h1>TT远程</h1>
  <p>面向团队内部使用的远程桌面：账号登录、管理员审核、服务器地址自动下发。</p>
</div>

TT远程基于开源项目 [CrossDesk](https://github.com/kunkundi/crossdesk)（GPL-3.0）开发，目前只维护 Windows、macOS、Linux 三个桌面端。

## 与上游的主要区别

- **账号登录**：控制其他设备前必须登录；新账号由管理员在后台审核。被控端不需要登录。
- **自动配置**：客户端启动时从服务器获取信令地址，用户不需要填写服务器或中继设置。
- **只走服务器连接**：去掉了 IP 直连和自托管设置。
- **自有更新通道**：安装包和更新清单放在自己的下载服务器上，清单由发布人签名。
- **品牌**：界面、安装包和数据目录改为 TT远程 / TT Remote / `TTRemote`。

## 文档

| 内容 | 位置 |
| --- | --- |
| 账号与自动配置（客户端） | [docs/ACCOUNTS.md](docs/ACCOUNTS.md) |
| 发布新版本、自动更新与签名私钥 | [docs/RELEASING.md](docs/RELEASING.md) |
| 服务端部署与审核后台 | [hercolor/crossdesk-server](https://github.com/hercolor/crossdesk-server) 的 `docs/ACCOUNTS.md` |
| 编译 | [docs/BUILD.md](docs/BUILD.md)（Linux 另需 `libxss-dev`） |
| 上游原始说明 | [README_ZH.md](README_ZH.md)、[README_EN.md](README_EN.md) |

## 编译桌面端

```bash
git clone --recurse-submodules git@github.com:hercolor/crossdesk.git
cd crossdesk
xmake f -m release -y          # 默认配置服务器 https://uuyc.macshop.cc:9099
xmake b crossdesk
```

更换服务器时加上 `--CROSSDESK_PROVISION_URL=https://域名:端口`，下载服务器用 `--CROSSDESK_DOWNLOAD_URL`（默认 `https://uuyc.macshop.cc:9098`）。Linux 安装包：`apps/desktop/scripts/linux/pkg_amd64.sh <版本号>`，生成 `ttremote-linux-amd64-<版本号>.deb`。

## 自动构建（GitHub Actions）

`.github/workflows/desktop.yml` 构建三端安装包（macOS 已签名并公证，Windows 暂未签名）：

| 触发 | 构建内容 |
| --- | --- |
| 推送到 `main` | Linux |
| 推送 `ci-*` 标签 / Actions 页面手动运行 | 三端（手动运行可选平台） |
| 推送 `ci-linux-*`、`ci-windows-*`、`ci-macos-*` 标签 | 单个平台；`ci-macos-arm64-*` / `ci-macos-x64-*` 只构建一个架构 |
| 推送 `v*` 标签（如 `v1.8.1`） | 三端，并创建 GitHub Release；之后用 `scripts/publish_release.py` 发布到下载服务器 |

| 平台 | 安装包 | 安装后 |
| --- | --- | --- |
| Linux | `ttremote-linux-amd64-<版本>.deb` | `/usr/bin/ttremote`，菜单名 TT远程 |
| Windows | `ttremote-win-x64-<版本>.exe`、便携版 `.zip` | `C:\Program Files\TTRemote\TTRemote.exe`，服务 `TTRemoteService` |
| macOS | `ttremote-macos-{x64,arm64}-<版本>.pkg` | `/Applications/TTRemote.app`（`cc.macshop.ttremote`） |

私有仓库的 macOS 构建按 10 倍分钟数计费，所以日常推送只构建 Linux。

## 许可证

GPL-3.0，见 [LICENSE](LICENSE)。向他人分发 TT远程时，需要按 GPL 一并提供对应版本的完整源代码。
