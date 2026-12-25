---
name: Pull Request
about: 提交代码变更 / Submit a code change
---

- [ ] Bug fix 修复
- [ ] New feature 新功能
- [ ] Packaging 打包
- [ ] Docs 文档
- [ ] CI / workflow 变更

## 变更说明 / Description

<!-- 简述改动及原因 / What changed and why? -->

## 版本检查 / Version check

- [ ] 本次变更不需要改版本号 / No version bump needed
- [ ] 已更新 debian/changelog / Changelog updated

## 测试 / Testing

- [ ] ARM64 构建通过 / Build passes: `dpkg-buildpackage -us -uc -b`
- [ ] 已检查安装 / Installation checked: `ego-cli version --json`
- 测试环境与结果 / Environment and results:

> ⚠️ **禁止使用 AI 生成 PR 描述。AI 生成的 PR 将被直接关闭。**
> **Do not use AI to generate PR descriptions. AI-generated PRs will be closed immediately.**
