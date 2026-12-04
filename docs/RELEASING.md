# 发布与自动更新

TT远程 的安装包放在自己的下载服务器上，客户端从这里检查和安装更新：

| 地址 | 内容 |
| --- | --- |
| `https://uuyc.macshop.cc:9098/` | 下载页，列出各平台最新安装包 |
| `https://uuyc.macshop.cc:9098/version.json` | 更新清单，客户端通过 `/api/client/config` 的 `update.manifest_url` 获得 |
| `https://uuyc.macshop.cc:9098/ttremote-*` | 安装包 |

下载服务由服务端仓库 compose 里的 `downloads` 服务提供（nginx，与信令共用证书），文件位于服务器的 `/var/lib/crossdesk/downloads/`。

## 更新签名

清单中每个安装包都带有 Ed25519 签名，覆盖文件名、下载地址、大小和 SHA-256。客户端只安装签名有效、来自内置下载地址、版本号更高的安装包，所以即使下载服务器被篡改，也无法让客户端安装其他程序。

- **公钥**：`apps/desktop/xmake/options.lua` 的 `CROSSDESK_UPDATE_PUBLIC_KEY`，编译进每个客户端。
- **私钥**：只保存在发布人的电脑上，默认 `~/.config/ttremote/update-signing-key.pem`，不进仓库，也不放在 CI 或下载服务器上。

> **请把私钥离线备份**（例如密码管理器）。私钥丢失后，已安装的客户端无法再自动更新，只能让用户手动重装带新公钥的版本。

CI 构建时会检查每个程序都带有公钥和下载地址（`.github/scripts/check_update_settings.py`）。

## 发布新版本

1. **改版本号**：客户端按数字版本比较，只改日期不会触发更新，每次发布都要递增。

   ```bash
   python3 scripts/version.py set desktop 1.8.1
   ```

2. **写更新说明**：编辑 `apps/desktop/resources/release-notes.json`，12 种语言各一组，每条一项。安装后首次打开时展示，同时用于 GitHub Release 和更新清单（中文）。
3. **提交并打标签**：

   ```bash
   git commit -am "[release] 1.8.1"
   git tag v1.8.1 && git push origin main v1.8.1
   ```

   CI 构建三端安装包并创建 GitHub Release，安装包名为 `ttremote-<平台>-v1.8.1-<日期>.<扩展名>`。
4. **发布到下载服务器**：CI 全部成功后，在保存私钥的电脑上执行（需要 `gh` 已登录、能 SSH 到服务器）：

   ```bash
   scripts/publish_release.py --tag v1.8.1 --ssh root@<服务器> --ssh-port <SSH 端口>
   ```

   脚本会下载安装包、生成签名清单和下载页，先上传安装包，最后替换 `version.json`，所以客户端不会看到上传了一半的版本。
   - 只想预览：加 `--dry-run --output /tmp/site`。
   - 从某次 CI 构建发布（没有 Release 时）：用 `--run <运行 ID>` 代替 `--tag`。
   - 某个平台构建失败时：推 `ci-<平台>-<任意后缀>` 标签只重建该平台（版本号相同，同一天构建文件名也相同），用 `gh run download` 把两次运行的安装包下载到同一个目录，再用 `--artifacts <目录>` 发布。这种情况下 CI 不会自动创建 GitHub Release，可在网页上手动创建（下载服务器不依赖它）。
5. **验证**：打开下载页确认版本；可用测试程序核对清单签名：

   ```bash
   xmake b update_core_test
   curl -so /tmp/version.json https://uuyc.macshop.cc:9098/version.json
   ./build/linux/x86_64/release/update_core_test /tmp/version.json
   ```

已安装的客户端会在启动后和之后定期检查更新，在“关于”里提示安装。

## macOS 公证较慢时

CI 最多等苹果公证 20 分钟。超时后，CI 照常上传已签名的安装包，但没有装订（staple）公证票据，运行页面会出现警告。苹果处理完成后，在任意一台 Mac 上装订即可，不需要账号密码：

```bash
gh run download <运行 ID> -n ttremote-macos-arm64-<版本> -n ttremote-macos-x64-<版本> -D pkgs
apps/desktop/scripts/macos/staple_pkgs.sh pkgs/*.pkg   # 每 5 分钟重试一次，最多等 6 小时
```

装订后的安装包再用 `scripts/publish_release.py --artifacts` 发布。新团队的第一批提交可能要排队几个小时，之后通常几分钟就能完成。

## 撤回有问题的版本

客户端不接受降级。发现问题时，修复后发布一个更高的版本号。下载服务器上的旧安装包不会自动删除，需要时手动清理 `/var/lib/crossdesk/downloads/`（不要删除 `version.json` 正在引用的文件）。

## 代码签名（可选）

**当前状态（2026-12-05）**：苹果于 2026-12-04 23:09（北京时间）以 `certificateHold` 暂停了团队 `4DT8DL2RDT` 的两张 Developer ID 证书，公证记录中有“Team is not yet configured for notarization”的拒绝，需要账号持有人联系 Apple Developer Programs Support。期间 CI 的签名 Secrets 已移除，macOS 安装包恢复为未签名；下载服务器已回退到 1.8.0。客户端自动更新不依赖代码签名，靠上面的更新签名保证安全。

**macOS**：配置以下仓库 Secrets 后，构建时自动签名、公证并装订（staple）。用 `scripts/macos_signing_secrets.py` 从本机材料一键写入，`--remove` 删除。恢复签名前，先确认证书状态正常：`openssl ocsp -issuer DeveloperIDG2CA.pem -cert developer-id-application.pem -url http://ocsp.apple.com/ocsp03-devidg201 -noverify`（在 `~/.config/ttremote/apple/` 下执行，应为 `good`）。证书 2028 年 1 月到期，届时在 developer.apple.com 重新申请并更新 Secrets。私钥、.p12 和公证账号保存在发布人电脑的 `~/.config/ttremote/apple/`，请与更新签名私钥一起离线备份。

| Secret | 内容 |
| --- | --- |
| `MACOS_APP_CERTIFICATE_P12_BASE64` | “Developer ID Application” 证书和私钥导出的 .p12，base64 编码 |
| `MACOS_INSTALLER_CERTIFICATE_P12_BASE64` | “Developer ID Installer” 证书的 .p12，base64 编码 |
| `MACOS_P12_PASSWORD` | 两个 .p12 的导出密码（相同） |
| `APPLE_ID` / `APPLE_APP_SPECIFIC_PASSWORD` | 用于公证的 Apple ID 和 App 专用密码 |
| `APPLE_TEAM_ID` | 10 位团队 ID |

**Windows**：现在新签发的代码签名证书私钥必须放在硬件或云端签名服务里，无法以 .pfx 文件放进 CI。选定方案后再接入工作流，常见选择：Azure Trusted Signing（按月付费，适合有企业主体）、各 CA 的云签名服务（如 DigiCert KeyLocker、SSL.com eSigner）。

## 源代码

TT远程 基于 GPL-3.0 的 CrossDesk。向他人分发安装包时，需要同时提供对应版本的完整源代码（例如在下载页附上源码包）。仅在本单位内部使用时一般不构成分发；如需对外分发，请先确定源代码的提供方式。
