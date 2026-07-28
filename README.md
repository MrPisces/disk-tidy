# DiskTidy（大文件夹风险清理）

帮 Windows 用户找出很少使用、占空间大的文件夹，按删除风险分级，确认后再清理。

## 推荐使用（C++ 主交付）

1. 进入 `cpp/`
2. 首次：`build.bat`
3. 运行：`run.bat`
4. 浏览器打开 http://127.0.0.1:3790

或使用 `pack/` 产出的便携包 / 安装包（见打包说明）。

### 主流程

选择紧张磁盘 → 开始扫描 → 优先查看「较安全」→ 勾选核对 → 二次确认清理 → 查看清理报告与空间变化。

### 「建议保留」说明

可以勾选，但会弹出强警告；全选当前分类若包含建议保留项，同样需要确认。

---

## Node.js 版（开发/参考，功能冻结）

`start.bat` 仅供对照与开发调试。**新功能只进入 C++ 版**，Node 不再对等演进。

详见历史实现：`server/`、`web/`。

---

## 文档

- 产品需求：[`docs/PRD.md`](docs/PRD.md)
- 研发任务：[`docs/TASKS.md`](docs/TASKS.md)
- 安全用例：[`docs/qa/M1-safety-checklist.md`](docs/qa/M1-safety-checklist.md)

## 说明

- 仅 Windows 10/11
- 默认规则包：`cpp/rules/ruleset-v1.json`（通用）；个人扩展包默认关闭（`DISKTIDY_PERSONAL_RULES=1` 启用）
- Temp 只清空内容，保留目录
- 系统关键路径硬拦截
- 删除后一般不进回收站；清理报告在产品内展示，并写入 `cpp/reports/`

## License

MIT License. See [LICENSE](LICENSE).

仓库：https://github.com/MrPisces/disk-tidy
