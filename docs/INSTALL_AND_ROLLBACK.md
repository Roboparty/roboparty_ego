# RoboParty EGO 数采头（RPE1-2 / RP1.3）主机侧安装、版本锁定与回滚手册

> 面向产线与现场非开发人员的操作手册。适用平台：**Ubuntu 20.04 / 22.04（arm64）**（RDK X5 / Jetson Orin NX / RK3588）。严禁在 x86（amd64）主机尝试通过 APT 安装发布包。

---

## 1. 一条命令安装（已预置 RoboParty 镜像源的产线/标准镜像）

全新系统镜像已预置 RoboParty APT 签名公钥及 `stable` 源配置（产线仅允许使用 `stable` 套件）。直接执行：

```bash
sudo apt-get update && sudo apt-get install -y roboparty-ego
```

安装完成后，将同时装齐 3 个同版本子包：
- `roboparty-ego-sdk`：SDK 运行库、头文件、示例与配置（`/opt/roboparty/ego/sdk`）
- `roboparty-ego-udev`：设备权限规则（`/lib/udev/rules.d/90-roboparty-ego.rules`，非 root 免 `sudo`）
- `roboparty-ego-tools`：`/usr/bin/ego-cli`、环境变量配置（登录 shell 与 `systemd` 同时生效）与 `pkg-config`

新开终端（或重新登录）即可直接以**普通非 root 用户**插入 EGO 设备进行枚举与采集。

---

## 2. 首次配置 APT 源与签名公钥（仅未预置镜像需要）

> **说明**：公网 APT 源域名与分发合规模式待 `EGO-SW-03` / `EGO-SW-04` 正式下发。如 `EGO-SW-04` 限制 SDK 公网再分发，公网源提供 `roboparty-ego-tools` 与 `roboparty-ego-udev`，内部源提供 `roboparty-ego-sdk` 与元包 `roboparty-ego`。

```bash
# 1. 导入 RoboParty APT 签名公钥（密钥轮换期保留旧公钥 >= 90 天）
sudo install -d -m 0755 /etc/apt/keyrings
curl -fsSL https://<APT_DOMAIN>/keys/roboparty-archive-keyring.gpg \
  | sudo tee /etc/apt/keyrings/roboparty-archive-keyring.gpg >/dev/null
sudo chmod 0644 /etc/apt/keyrings/roboparty-archive-keyring.gpg

# 2. 添加产线稳定源（stable，仅 arm64）
echo "deb [arch=arm64 signed-by=/etc/apt/keyrings/roboparty-archive-keyring.gpg] https://<APT_DOMAIN>/apt stable main" \
  | sudo tee /etc/apt/sources.list.d/roboparty-ego.list >/dev/null

# 3. 更新索引并安装
sudo apt-get update && sudo apt-get install -y roboparty-ego
```

---

## 3. Jetson Orin NX 特别提示（USB Host 模式）

在 Jetson Orin NX 上，如通过 Type-C 接口接 USB Hub 或 EGO 设备，必须确认该 Type-C 端口已切换为 **USB Host** 角色（非 Device 角色），否则主机无法识别 Hub 与相机。

---

## 4. 安装后快速验证（普通非 root 用户，无需 sudo）

1. **无设备亦可验证 SDK 与 CLI 版本**：
   ```bash
   ego-cli version
   ego-cli version --json
   ```
   未插设备时应输出 SDK 版本与 CLI 版本，`firmware` 显示 `unavailable`，退出码为 `0`。

2. **插入 EGO 数采头后验证 SN 与全链路诊断**：
   ```bash
   ego-cli sn
   ego-cli sn --json
   ego-cli diag
   ```
   - 多台 EGO 同时接入同一主机时，使用 `ego-cli sn --all` 查看全部设备，或通过 `--device <usb拓扑路径>` 精准指定单台设备。
   - `ego-cli diag` 可直接定位四类常见故障：设备未枚举（退出码 `3`）、权限不足（退出码 `4`）、SDK 版本不匹配（退出码 `5`）、TF 卡不合规（退出码 `1`）。

---

## 5. 指定版本锁定、升级与回滚（数据零丢失）

DEB 版本格式为 `<上游SDK版本>-<打包修订号>`（例如 `2.9.0-1`）。

### 5.1 查看可用版本

```bash
apt-cache policy roboparty-ego
```

### 5.2 安装或锁定指定版本

```bash
TARGET_VER="2.9.0-1"
sudo apt-get install -y \
  roboparty-ego="${TARGET_VER}" \
  roboparty-ego-sdk="${TARGET_VER}" \
  roboparty-ego-udev="${TARGET_VER}" \
  roboparty-ego-tools="${TARGET_VER}"

# 锁定当前版本，防止意外升级
sudo apt-mark hold roboparty-ego roboparty-ego-sdk roboparty-ego-udev roboparty-ego-tools
```

### 5.3 回滚到上一个稳定版本

回滚及卸载过程**严格保留** `/var/lib/roboparty/ego/` 内的所有持久化记录（SN 台账 `last_sn.json`、OTA 升级日志 `ota.log`、回滚记录）：

```bash
# 1. 记录回滚前 /var/lib/roboparty/ego 校验和（可选核对）
sha256sum /var/lib/roboparty/ego/*

# 2. 解除版本锁定并回滚到目标版本
ROLLBACK_VER="2.9.0-1"
sudo apt-mark unhold roboparty-ego roboparty-ego-sdk roboparty-ego-udev roboparty-ego-tools
sudo apt-get install -y --allow-downgrades \
  roboparty-ego="${ROLLBACK_VER}" \
  roboparty-ego-sdk="${ROLLBACK_VER}" \
  roboparty-ego-udev="${ROLLBACK_VER}" \
  roboparty-ego-tools="${ROLLBACK_VER}"

# 3. 验证版本与持久化数据未丢失
ego-cli version
sha256sum /var/lib/roboparty/ego/*
```

---

## 6. 设备固件 OTA 升级与黄灯恢复模式处理

> 注意：EGO 仅使用 `.bin` 固件包，UMI 使用 `.img`，严禁交叉刷写；升级前请先停止采集程序。

```bash
# 1. 安全预检（dry-run，不擦写设备 Flash）
ego-cli ota --image /path/to/ego_firmware.bin --dry-run

# 2. 正式升级（默认禁止降级）
ego-cli ota --image /path/to/ego_firmware.bin

# 3. 仅在明确授权且型号匹配时允许降级
ego-cli ota --image /path/to/ego_older.bin --allow-downgrade
```

若升级过程中断电/拔线导致设备进入**恢复模式（黄灯常亮）**：
1. 保持 USB-C 连接，切勿强行热拔插 TF 卡。
2. 直接重新执行上述 `ego-cli ota --image /path/to/ego_firmware.bin`，`ego-cli` 会自动识别恢复模式设备并进入重刷流程。
3. 升级记录保存在 `/var/lib/roboparty/ego/ota.log`（自动轮转保留最近 10 次）。
