# P4 Object and Resource Model Report

Date: 2026-11-30
Phase: P4-OBJECT-RESOURCE
Branch: feature/p0-validation

## 交付内容

- 对象身份与类型系统（`object`）：稳定 ID（dev+inode 派生），类型枚举
  （文件/目录/符号链接/应用/设备/任务/文档/模型/数据集）；扫描错误可见、
  符号链接不跟随、挂载边界与网络文件系统处理（stats/statfs）。
- 文件发现 `scanner`：只读递归扫描，递归扫描、权限错误记录、隐藏文件跳过、
  条目上限保护。
- 对象存储 `object_store`（SQLite 单写）：objects/tags/boxes/box_members/scan_notes
  表；apply_objects 按身份去重，重命名更新同一 ID（路径变化），Box 成员添加
  不复制/移动/改写源文件；标签与搜索（路径/tag 子串，规则匹配用 fnmatch）。
- Box：手动集合 + 规则集合（`field=value` 规则：type/tag/path glob，
  `;`/`|` 多规则）。
- CLI `loom-objects`：scan/list/create-box/add-member/remove-member/boxes/tags/search/notes。

## 验证结果（P4 验收）

| 验收项 | 结果 |
|--------|------|
| 同一文件可加入多个 Box，不复制或移动 | PASS — ctest test_object 验证源文件存在、无复制；CLI 单 Box 成员生效 |
| 文件重命名后可保持对象关联 | PASS — ctest test_object 重命名后同一 ID、path 更新、rename 事件记录 |
| 权限拒绝和扫描错误可见 | PASS — scan 输出记录 `perm (open failed: Permission denied)` |
| 不自动改写源文件 | PASS — ctest test_object 校验 b.sh 内容在扫描/重命名后不变 |

ctest 7/7 passed（新增 object 测试：discovery+errors、multi-box、rename identity、
tags+search、no source rewrite、rule-based box）。
原始日志：docs/validation/logs/p4-object-model.log

## 已知限制

- 规则集合匹配为 C++ 实现的 glob（* 任意序列、? 单字符）语义，覆盖常见需求；
  复杂正则匹配未实现。
- 网络文件系统（NFS/CIFS/FUSE）在本环境无挂载，跳过逻辑已实现但未实测。
- Box 成员基于 objects 索引；外部文件变化需要重新 scan 后 apply 才会更新关联。
