# ADR-004: SQLite Schema Migration（SQLite 版本迁移机制）

Status: Proposed（2026-12-01；采纳推荐决策，平台层统一维护 schema 版本基线）

日期：2026-12-01
关联审查：`docs/review/ARCHITECTURE-AUDIT.md`（A-3：Schema 迁移策略缺失，`docs/12` 要求版本化迁移）

## 1. 背景

`docs/12-PERSISTENCE.md` 要求“定义 schema version 和迁移策略”；当前各 store（EventStore、
TaskStore、QuestionStore、ObjectStore）仅用 `CREATE TABLE IF NOT EXISTS` 与 `ensure_column`
（事件字段），缺少版本化迁移机制，旧库结构升级缺乏可控路径（审查问题 A-3）。
本阶段建立正式、可验证的 SQLite 版本迁移机制，兼容全部运行状态存储。

## 2. 决策

建立统一的 SQLite Schema 迁移机制（平台持久化基础设施），对所有存储模块统一应用：

1. **正式 Schema Version**：每个数据库使用正式 `schema_version`（数据库级版本号，与各表 schema 版本对齐）；
   迁移由版本驱动，不依赖“逐表猜测”。
2. **增量迁移**：按版本顺序增量执行迁移脚本；每次迁移只增加能力、尽量不破坏旧数据（新增列用默认值、不删列、不改变语义）。
3. **事务**：每次迁移在单个 SQLite 事务内执行（`BEGIN ... COMMIT`；失败 `ROLLBACK`），保证迁移与数据一致性。
4. **失败回滚**：迁移前保留旧数据库备份（备份文件），迁移失败时回滚事务并恢复备份；回滚后 schema 版本回到迁移前状态。
5. **兼容全部存储**：迁移机制为平台层基础设施，按存储模块提供迁移函数，兼容
   EventStore、TaskStore、QuestionStore、ObjectStore 的 schema；各 store 只声明/提供自己的迁移。
6. **迁移测试**：提供迁移测试，覆盖：迁移后版本正确、旧数据完整保留、重复迁移幂等、失败回滚后数据与版本恢复、各存储模块迁移兼容性。
7. **运行状态持久化边界**：迁移只管理 SQLite 运行状态 schema（不迁移 Git 定义文件、大文件，遵循 `docs/12`）。

## 3. 接口设计（新增）

``` text
struct SchemaVersionInfo {
  int64_t current_version;   // 当前 schema 版本
  bool has_migrations();
};

// 迁移记录（持久化，版本化）
// schema_migrations(migration_id TEXT PRIMARY KEY, version INTEGER, applied_at_ms INTEGER, note TEXT)

class SchemaMigration {
  // 检查当前版本；返回是否需要迁移
  MigrationPlan plan(current_version);  // 计划待执行迁移（按版本顺序）
  // 执行一次迁移：事务内应用、记录版本与时间、保留回滚备份；失败回滚
  bool apply(MigrationPlan plan);
  // 从备份恢复（用于失败回滚）
  bool restore_backup(const std::string& backup_path);
  bool current_version() const;
};

// 实现形态（当前落地）：为便于任意 store 直接调用，平台层将迁移引擎暴露为
// 命名空间内自由函数，而不是仅作为 SchemaMigration 类成员：
// - ensure_schema_migrated(store_name, db)：启动版本守卫，幂等迁移到当前版本。
// - register_store(store_name, store)：注册存储。
// - register_migrations(store_name, defs)：注册存储的迁移定义。
// - ensure_column(db, table, column, definition)：能力增量列保证。

// 各存储模块迁移（平台层提供引擎，存储层提供迁移定义）
struct MigrationDefinition {
  const char* store_name;   // EventStore/TaskStore/...
  int64_t target_version;   // 迁移目标版本
  const char* description;
  // 迁移实现（事务内）
  bool migrate(SchemaStore& store);   // 旧版本 -> target_version
};

class SchemaStore {                  // 存储抽象（平台层）
  int64_t schema_version();
  bool migrate(MigrationDefinition def);
  bool restore_backup(const std::string& backup_path);
};
```

事件相关迁移（如 `observed_at_ms`/`correlation_id`/`causation_id` 列、事件关联字段）纳入 EventStore 的迁移定义。

## 4. 实施步骤

1. 新增平台层 `schema_migration`（`src/loom-platform/src/schema_migration.cc` + 头文件）：
   实现 `SchemaVersionInfo`、`MigrationPlan`、`SchemaMigration`（版本检查、事务迁移、回滚备份、恢复）、`MigrationDefinition`。
2. 定义迁移记录表 `schema_migrations`（`CREATE TABLE IF NOT EXISTS`，与各 store schema 一起创建）。
3. 为 EventStore/TaskStore/QuestionStore/ObjectStore 各提供迁移定义（迁移函数），
   覆盖现有 ensure_column 场景与新增能力（如 TaskStore 检查点表、事件关联字段、问题 deadline 等）；
   迁移函数只做“能力增量”，不破坏旧数据。
4. 各 store 在 `open()` 时调用平台迁移自由函数（当前实现）：`register_store`、`register_migrations`、`ensure_schema_migrated`（版本守卫），保证启动时自动完成到当前版本的迁移。
5. 编写迁移测试（版本检查、增量迁移、幂等、失败回滚、备份恢复、四类存储兼容性）。

## 5. 依赖关系

- 迁移机制依赖：`loom-platform`（SQLite）、各 store 的迁移定义（同平台持久化层内定义）。
- 各 store 依赖平台迁移接口（不引入新外部依赖）；迁移机制不依赖上层领域模块。
- 不改变各 store 现有数据结构与语义（迁移只增加能力）。

## 6. 测试方案

- 平台层测试：`schema_migration` 版本检查、计划生成、事务迁移、幂等（重复 apply 不重复迁移）、失败回滚（模拟迁移错误后恢复版本与数据）、备份恢复。
- 存储层测试：EventStore/TaskStore/QuestionStore/ObjectStore 各提供迁移定义，验证旧版本 DB 可迁移到目标版本、旧数据完整、重复迁移安全。
- 验收条件：任意 store 旧版本数据库启动后自动迁移到当前版本且数据不丢；迁移失败可回滚并恢复旧状态；迁移机制具备版本化、事务化、幂等与备份能力。

## 7. 回滚方案

- 迁移机制对旧数据只做能力增量；回滚路径：迁移失败时事务回滚，并恢复迁移前备份（`restore_backup`）；
  若整体不采纳，回滚即移除平台层迁移机制与各 store 迁移定义，恢复“`CREATE TABLE IF NOT EXISTS` + `ensure_column`”现状。
- 备份机制保证可在迁移失败后恢复到迁移前状态。

## 8. 非目标

- 不迁移 Git 管理定义文件、大文件、非 SQLite 持久化数据（遵循 `docs/12`）。
- 不改变迁移前后的现有数据语义与业务逻辑。

## 9. 风险与需要用户确认

- 风险：迁移若非幂等或破坏旧数据，会导致恢复不一致；需以“事务 + 备份 + 幂等测试”约束。
- 需用户确认：迁移版本基线（当前 schema 版本号起点与各 store 迁移定义的版本映射）由平台层统一维护，还是各 store 自行维护版本。
