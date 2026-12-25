# RoboParty EGO — APT 软件源发布与仓库 Owner 配置说明

本文档面向仓库管理员（Owner）与 CI/运维负责人，说明如何打通「Git Tag 自动签发 APT 源 → 目标主机一条命令 `apt install roboparty-ego`」的最后一公里。

---

## 1. 仓库与分支保护

- 仓库：`https://github.com/Roboparty/roboparty_ego`（`private`）
- 建议开启 `main` 分支保护：仅接受 PR 合并，并勾选 CI 门禁 `lint`、`input-check`、`build`、`package`、`install-smoke`、`device-test`。
- **禁止**在脚本、Dockerfile 或镜像中写入个人账号/密码/Token（`RL-14`），CI 与产线主机仅使用仓库级 Deploy Key 或只读 Token。

## 2. 一次性生成并配置 GPG 签名密钥（`RL-29`）

在安全的运维/管理员机器上运行：

```bash
./scripts/init_apt_gpg_key.sh ./roboparty-apt-keys
```

将产出内容配置到 GitHub 仓库 `Settings → Secrets and variables → Actions`：

| 类型 | 名称 | 说明 |
| :---: | --- | --- |
| Secret | `ROBOPARTY_APT_GPG_KEY_ID` | 生成的 40 位 GPG 指纹 |
| Secret | `ROBOPARTY_APT_GPG_PRIVATE_KEY` | `PRIVATE_DO_NOT_COMMIT.asc` 全部内容（录入后移入公司密钥库并删本地副本） |
| Variable | `APT_PUBLISH_SUITE` | `testing`（默认）或 `stable` |
| Variable | `ALLOW_PUBLIC_SDK_REDIST` | 默认 `false`（`RL-15`）；仅获法务/奥比书面授权并配置 `EGO_SW_04_APPROVAL_REF` 后可设为 `true` |
| Variable | `EGO_SW_04_APPROVAL_REF` | `ALLOW_PUBLIC_SDK_REDIST=true` 时的书面授权单号 |
| Variable | `EGO_OTA_DRYRUN_IMAGE` | 硬件 Runner 本机官方固件路径（推荐 `Ego_v1.2.4_update.bin`） |

> 密钥轮换（DOC-EGO-SR 6.4）：新旧公钥合并写入 `roboparty-ego.gpg` 并保留旧钥至少 **90 天**。

## 3. 配置 APT 源远程同步（`APT_SYNC_BACKEND`）

CI 第 7 阶段（`publish`，仅在打 `vX.Y.Z` tag 时触发）支持双发行版（`ubuntu-22.04`、`ubuntu-20.04`）增量合并 `pool/` 并签名上传，通过仓库 Variable `APT_SYNC_BACKEND` 切换：

| `APT_SYNC_BACKEND` | 适用场景 | 需配置的 Secrets / Variables |
| --- | --- | --- |
| `artifact-only`（默认） | 尚未建源站，先验证全流程签名 | 无额外配置，产物上传为 GitHub Actions Artifact |
| `oss`（推荐 · 国内最快） | 阿里云 OSS + CDN（私有或公网桶） | Secrets: `OSS_ACCESS_KEY_ID`, `OSS_ACCESS_KEY_SECRET`；Variables: `OSS_ENDPOINT`, `APT_PUBLIC_REMOTE_URI`（如 `oss://bucket/ego-public`）, `APT_INTERNAL_REMOTE_URI`（如 `oss://bucket/ego-internal`） |
| `s3` | AWS S3 / MinIO / 兼容 S3 对象存储 | Secrets: `AWS_ACCESS_KEY_ID`, `AWS_SECRET_ACCESS_KEY`；Variables: `AWS_REGION`, `AWS_ENDPOINT_URL`（可选）, `APT_PUBLIC_REMOTE_URI`, `APT_INTERNAL_REMOTE_URI` |
| `rsync` | 公司内网 Nginx / 静态文件服务器 | Secret: `APT_RSYNC_SSH_KEY`（专用 deploy key）, `APT_RSYNC_KNOWN_HOSTS`；Variables: `APT_PUBLIC_REMOTE_URI`（如 `aptdeploy@host:/var/www/apt/ego-public`）, `APT_INTERNAL_REMOTE_URI` |

## 4. 注册 ARM64 与真机 Self-hosted Runner

1. **ARM64 构建/冒烟 Runner**：任意 ARM64 Linux 主机（带 Docker），注册标签 `self-hosted, linux, arm64`（供 `build` / `package` / `install-smoke` 使用）。
2. **真机硬件 Runner**：连接 1 台双目 EGO 的 RDK X5（或 Orin NX），注册标签 `self-hosted, linux, arm64, ego-hw`，在机上放置 `Ego_v1.2.4_update.bin` 并将路径填入仓库 Variable `EGO_OTA_DRYRUN_IMAGE`。

## 5. 目标主机 / 产线基础镜像预置（一条命令安装）

在制作 RDK X5 / Orin NX 基础系统镜像时（或在存量主机上一次性执行）：

```bash
sudo ./packaging/apt/install_apt_source.sh \
  --url https://<your-apt-host>/ego-internal \
  --keyring ./roboparty-ego.gpg \
  --suite stable
```

- 如为带只读 Token 鉴权的私密源，追加 `--auth-token-file /path/to/ro-token`（自动写入 `0600` 的 `/etc/apt/auth.conf.d/roboparty-ego.conf`）。
- 镜像构建 `chroot` 场景可追加 `--root /path/to/rootfs --distro ubuntu-22.04`（或 `ubuntu-20.04`）。

完成预置后，任意新机开机即可直接一条命令装好：

```bash
sudo apt-get update && sudo apt-get install -y roboparty-ego
```
