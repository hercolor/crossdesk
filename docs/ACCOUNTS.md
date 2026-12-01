# 账号登录与服务器自动配置（桌面端）

桌面客户端不再让用户填写服务器地址。构建时写入一个"配置服务器"地址，客户端启动后从它获取信令服务器地址，并在需要时登录账号。服务端部分见 crossdesk-server 的 `docs/ACCOUNTS.md`。

## 构建

```bash
# 默认已是 https://uuyc.macshop.cc:9099；换服务器时传入新地址
xmake f -m release --CROSSDESK_PROVISION_URL=https://desk.example.com:9099 -y
xmake b crossdesk
```

- 地址必须是 `https://主机[:端口]`，不带路径，证书需被系统信任（使用正规域名证书）。
- 开发调试时可用同名环境变量临时覆盖：`CROSSDESK_PROVISION_URL=https://... ./crossdesk`。
- 未配置地址的构建不会连接任何服务器，日志会提示 `This build has no provisioning server`。

## 运行时行为

| 场景 | 行为 |
| --- | --- |
| 启动 | 请求 `GET /api/client/config`，失败时按 2→60 秒退避重试。拿到的信令地址保存到配置，下次启动先用已保存的地址，同时后台刷新；地址变化时自动重连 |
| 被控（本桌面） | 不需要登录，设备 ID 与密码照常显示 |
| 控制他人 | 服务端要求账号时，"远程桌面"卡片显示登录表单；近期连接、桌面墙在登录后才显示 |
| 登录状态 | 令牌保存在配置目录的 `account_session.json`（仅当前用户可读）；启动时后台校验，失效则提示"登录已失效" |
| 账号被禁用 / 令牌失效 | 服务端拒绝控制端信令登录（`ACCOUNT_REQUIRED`），客户端自动退出登录并断开所有控制会话 |
| 退出登录 | ☰ 菜单 → 退出登录；断开所有控制会话并关闭桌面墙，被控不受影响 |
| 注册 | 登录表单右上角"注册账号"，提交后等待管理员在后台审核 |
| 更新检查 | 只访问服务端下发的 `update.manifest_url`，未下发时不检查 |

IP 直连和"自托管配置"设置项已移除，所有连接都经由配置下发的服务器。

## 测试

```bash
# 界面离屏渲染（可设 CROSSDESK_RENDER_DUMP_DIR 导出画面）
xmake b slint_account_render_test && xmake r slint_account_render_test

# 客户端接口对真实服务端的端到端测试（服务端需配置 ADMIN_USERNAME/ADMIN_PASSWORD）
xmake b account_api_test
CROSSDESK_TEST_SERVER=https://localhost:19447 CROSSDESK_TEST_ADMIN=root:密码 \
SSL_CERT_FILE=/path/to/cert.pem xmake r account_api_test
```
