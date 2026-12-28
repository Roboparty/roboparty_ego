[中文版](README_cn.md) | [English](README.md)

# Roboparty/roboparty_ego

`roboparty-ego` ARM64 软件包提供 RPE1-2（RP1.3 EGO 数据采集头）主机端完整交付内容，包含安装于 `/usr/lib/ego` 的 SDK 运行时与头文件、`ego-cli` 命令行工具、`pkg-config` 元数据、`/etc/ego/ego.xml` 配置以及 `/etc/udev/rules.d/90-ego.rules` USB 权限规则，替代旧版拆分包（`sdk`、`tools`、`udev`）。`build-deb.yml` 直接在自托管 Ubuntu 24.04 ARM64 runner 上原生构建。在 `amd64` 开发机上，`ego-cli` 使用 mock 后端运行。

- **持久化状态目录**：`/var/lib/ego/` 保存 `last_sn.json`、`ota.log` 及回滚记录，升级/重装时保留。

## 开发机编译（Developer Host）

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

## ARM64 Debian 打包与部署

- 在 `thirdparty/ego-sdk/` 中保留锁定的 V1.0 厂商 SDK 归档并校验 `thirdparty/ego-sdk/SHA256SUMS`（入库方式参照 `Roboparty/rp1_deploy_wbc` `dexhand:src/capture_recorder/vendor/ego-sdk`）。
- 在 `arm64` 主机上执行 `./scripts/build_deb.sh`。
- 默认输出目录为 `ci-debs/`，在仓库根目录安装验证：

```bash
version=$(dpkg-parsechangelog -S Version)
sudo apt-get install "./ci-debs/roboparty-ego_${version}_arm64.deb"
ego-cli version --json
```

当推送与 `debian/changelog` 一致的 `v<version>` 标签时，CI 会校验版本一致性、执行安全与合规检查、构建 Ubuntu Noble `arm64` `.deb` 包、上传构建产物，并通过标准 GitHub Release 流程发布。

## 开源协议与第三方声明

- 本仓库采用 **GNU General Public License v3.0** 协议开源（详见 [LICENSE](LICENSE)）。
- [thirdparty/ego-sdk/](thirdparty/ego-sdk/README.md) 下的随仓原始厂商 SDK 归档来源于 [OrbbecSDK_v2](https://github.com/orbbec/OrbbecSDK_v2)（Copyright (c) Orbbec Inc.，MIT License）。厂商 SDK 的授权以归档内附带的条款为准，项目自身 GPL-3.0 许可证不替代 SDK 条款。
