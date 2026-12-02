# Build 目录说明

## 发版纪律（强制）

已经推送到远端的 Tag 绝不允许删除或重写。如遇包缺文件、契约缺失或配置错误，必须升级 versionCode 并发新的 patch 版本（如从 0.3.0 升到 0.3.1），历史 Tag 冻结。

- 禁止 `git tag -f` 改指向；
- 禁止删除远端已发布 tag 后重打；
- 修复走新版本号与新的 annotated tag；
- 本地标签与远端不一致时，只能删除本地错误 ref 后从远端 fetch，不能反向覆盖远端。

## versionCode 规则

从 v0.3.3 起：`versionCode = 3_000_000 + MAJOR*1_000_000 + MINOR*10_000 + PATCH*100 + BUILD`。v0.3.3 = 3030300；当前值必须大于历史 Tag 的最大 versionCode，`check-release.py` 会拦截倒退。
