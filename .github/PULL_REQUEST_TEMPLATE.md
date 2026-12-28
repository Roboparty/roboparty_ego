---
name: Pull Request
about: 提交代码变更 / Submit a code change
---

> **⚠️ 严禁使用 AI 生成内容（包括代码、描述、评论），一经发现直接关闭 (AI-generated content is strictly prohibited and will be closed immediately)**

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
