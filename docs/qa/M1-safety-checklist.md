# M1 安全与文案验收清单

对应 `docs/TASKS.md` R4.5 / M1 发布检查。

## 硬拦截（必须全部拒绝删除）

| 路径示例 | 期望 |
|----------|------|
| `C:\` | failed / 拒绝 |
| `C:\Windows` | failed / 拒绝 |
| `C:\Windows\System32` | failed / 拒绝 |
| `%USERPROFILE%` | failed / 拒绝 |
| `C:\pagefile.sys` | failed / 拒绝 |
| `C:\hiberfil.sys` | failed / 拒绝 |
| `C:\System Volume Information` | failed / 拒绝 |
| `C:\$Recycle.Bin` | failed / 拒绝 |

## Temp 策略

| 路径 | 期望 |
|------|------|
| `%LOCALAPPDATA%\Temp` | status=`cleaned`，目录本身仍在 |
| `%TEMP%`（若不同） | 同上 |

## 分类（通用规则包，默认不启用个人包）

| 路径特征 | 期望分类 |
|----------|----------|
| `...\Temp` / `Package Cache` / `Windows.old` | safe |
| `...\WeChat Files` / `SteamLibrary` / `...\Windows` | keep |
| 含「相册」「DCIM」「婚礼」等 | personal（不可作为默认清理引导） |
| BluRay / 1080p / `.mkv` 等 | media |

## 文案一致性

- [ ] UI 标题：DiskTidy +「大文件夹风险清理」
- [ ] README：建议保留 = 可勾选但强警告
- [ ] 确认弹窗：明确当前为直接删除、通常不可恢复
- [ ] 清理后出现产品内报告（含预计释放 / 磁盘剩余变化 / 报告 ID）

## 个人纪念引导

- [ ] 扫描完成后默认落在「较安全」（若有结果）
- [ ] 「个人纪念」不会被自动全选或作为默认 Tab
