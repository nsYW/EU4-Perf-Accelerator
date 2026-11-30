# EU4 1.37.5.0 原版引擎已知 Bug 逆向档案（备选修复清单）

> 本文档记录在实机测试与存档排障中，通过反汇编 `eu4.exe`（v1.37.5.0 Inca）与全图存档校验**100% 实锤为 Paradox 原版引擎自身缺陷**的问题，便于后续以**显式可选开关（默认关闭，保持原版一致性）**在加速器中提供 Bugfix 补丁。

---

## BUG-001：`ChangeTags`（变身建国）后，在建间谍网丢失 `is_building_spy_network` 标志并持续倒退衰减

- **发现日期**：2026-11-30
- **复现存档**：`罗马帝国1366_05_02.eu4`（M&T 3.0，玩家由 `TRE` 变身为 `BYZ`，AI 由 `MKO` 变身为 `SER`）
- **影响范围**：全版本/全 Mod 通用（原版 EU4 1.37.5.0 固有缺陷，与加速 DLL 无关）

### 1. 现象与存档实证

对复现存档中全世界全部 **810 个**处于 `action_token=spy_network` 状态的 `diplomacy_construction` 进行交叉比对：
- **806 个**正常带有 `is_building_spy_network=yes`；
- **全图仅 4 个**丢失了 `is_building_spy_network=yes`，全部发生在 `change_tag` 之前派出、变身时仍在岗的间谍外交官：

| 派驻双方 | 外交官派出日期 | `change_tag` 日期 | 存档中状态（`1366.5.2`） |
| :--- | :--- | :--- | :--- |
| `BYZ -> GRN`（玩家） | `1364.2.2` | `1365.6.15`（`TRE -> BYZ`） | `is_building_spy_network` 丢失，`spy_network` 倒退衰减至 `17.36` |
| `BYZ -> KAR`（玩家） | `1364.2.2` | `1365.6.15`（`TRE -> BYZ`） | `is_building_spy_network` 丢失，`spy_network` 倒退衰减至 `15.56` |
| `BYZ -> SER`（玩家） | `1365.4.16` | `1365.6.15`（`TRE -> BYZ`） | `is_building_spy_network` 丢失，衰减归 `0` 并从 `our_spy_network` 消失，4 号外交官滞留空转 |
| `SER -> BUL`（AI） | `1357.1.4` | `1359.11.10`（`MKO -> SER`） | `is_building_spy_network` 丢失，归 `0` 且 AI 0 号外交官卡死 6.5 年 |

同期对照组：同存档中另外两个变身国家 `AVA`（`1358.4.20` 变身，`1364.9.18` 派间谍）与 `KHA`（`1362.12.10` 变身，`1363.3.10` 派间谍）均在变身**之后**派出间谍，100% 正常；其余 14 个仅迁都未变身的国家亦 100% 正常。

### 2. `eu4.exe`（1.37.5.0）逆向根因

#### 关键 RVA 与结构偏移

| 符号 / 含义 | RVA / Offset | 说明 |
| :--- | :--- | :--- |
| `ChangeTags` | `0x763B70`..`0x767039` | 变身建国主函数（已由 `kHookChangeTags` 挂钩） |
| `CRelation::MonthlyUpdate` | `0xA6BEE0`..`0xA6F415` | 每月初由 `CCountry::MonthlyUpdate`（`0x2F408E`）调用 |
| `CRelation::Decay` | `0xA67550`..`0xA67590` | 间谍网月度衰减函数 |
| `CRelation + 0x08` | `uint64_t m_OwnerTag` | 关系拥有国 Tag（高 32 位为 `cid`） |
| `CRelation + 0x10` | `uint64_t m_TargetTag` | 关系目标国 Tag（高 32 位为 `cid`） |
| `CRelation + 0x18` | `int16_t m_SpyNetwork` | 间谍网数值（`0..10000`，即 `0.00..100.00`） |
| `CRelation + 0x46` bit 3 (`0x08`) | `is_building_spy_network` | 是否正在建设间谍网（为 `0` 时 `Decay` 扣减间谍网） |
| `CCountry + 0x14B0` | `CProvince* m_pCapital` | 国家首都省份指针 |
| `CProvince + 0x4F0` | `CList<CDiplomaticAction*>` | 目标首都省份挂载的活跃外交动作链表（`node+0x00=val, +0x10=next`） |
| `CDiplomaticAction::vtable + 0x70` | `GetActionToken()` | 返回 `0x3378` 表示 `spy_network` |
| `CDiplomaticAction + 0x18` | `uint64_t m_ActorTag` | 发起国 Tag（高 32 位为 `cid`） |
| `CDiplomaticAction + 0x20` | `uint64_t m_RecipientTag` | 目标国 Tag（高 32 位为 `cid`） |

#### 触发链路

1. **原版 `CRelation::MonthlyUpdate`（`0xA6BFF0`..`0xA6C041`）**：
   ```asm
   ; r13 = CRelation*, rdi = [r13+0x08] (owner tag), r15 = target CCountry*
   0xA6BFF0: mov rbx, [r15 + 0x14B0]     ; target->m_pCapital
   0xA6BFF7: mov rbx, [rbx + 0x4F0]      ; target capital's CDiplomaticAction* list
   0xA6C003: mov rsi, [rbx]              ; node->data (CDiplomaticAction*)
   0xA6C006: mov rbx, [rbx + 0x10]       ; node->next
   0xA6C010: call [rax + 0x70]           ; GetActionToken()
   0xA6C013: cmp eax, 0x3378             ; == spy_network?
   0xA6C018: jne loop
   0xA6C01A: mov rax, [rsi + 0x18]       ; action->m_ActorTag
   0xA6C01E: shr rax, 32
   0xA6C022: mov rcx, rdi                ; owner tag
   0xA6C025: shr rcx, 32
   0xA6C029: cmp ax, cx                  ; actor_cid == owner_cid?
   0xA6C02C: jne loop
   ...
   0xA6C035: and byte ptr [r13 + 0x46], 0xF7  ; 清空 is_building_spy_network
   0xA6C03A: neg rsi
   0xA6C03D: sbb al, al
   0xA6C03F: and al, 0x08
   0xA6C041: or  byte ptr [r13 + 0x46], al    ; 按是否找到匹配项写回 bit 3
   ```
2. **原版 `ChangeTags`（`0x763B70`）**：
   - 更新了外交官与 `diplomacy_construction` 的国家字段（因此存档文本中 `actor="BYZ"`、`country="BYZ"` 正常）；
   - **但整个 `0x763B70` 函数对 `CProvince+0x4F0` 零引用**，未同步迁移/改写目标国首都 `[+0x4F0]` 链表中该国活跃 `CDiplomaticAction` 的 `m_ActorTag (+0x18)`（也未同步改写对方派来建在旧国首都的 `m_RecipientTag (+0x20)`，需修复时一并核查）。
3. **后果**：
   - 变身后的每个月初，`0xA6BEE0` 用新 `cid` 去比对 `[+0x4F0]` 里残留的旧 `cid`，匹配失败 → 强行将 `is_building_spy_network` 置 `0`；
   - `CRelation::Decay`（`0xA67550`）首条指令 `test byte ptr [rcx+0x46], 0x08; jnz ret` 不再跳过，开始每月扣减间谍网直至归 `0`；
   - 与此同时外交官对象仍在对方首都挂着，玩家/AI 外交官永久空转，直到手动撤回重派或存读档。

### 3. 游戏内临时规避方案
- 变身建国（`change_tag`）后，手动**撤回并重派**所有在建间谍网的外交官；
- 或在变身当月**立刻保存并重新读档**（读档会依据 `diplomacy_construction` 重建 `[CProvince+0x4F0]`）。

### 4. 后续 DLL 修复设计方案（待定，须默认关闭）

> **设计原则**：修复原版逻辑 Bug 会改变原版游戏状态（且联机时必须全员同开关），因此若实装，应置于独立配置节（如 `[bugfix] fix_changetag_spynetwork = 0`），**默认关闭**。

1. **Hook 点**：直接复用已有 `DetourChangeTags`（`0x763B70`），先读入旧/新 `CTag` 参数（需先反汇编确认 `0x763B70` 的 `(rcx, rdx, r8, r9)` 参数签名，通常是 `(CGameState*, old_tag_ptr/cid, new_tag_ptr/cid, ...)`）。
2. **迁移步骤**（在原版 `g_orig_change_tags(...)` 返回后执行）：
   - 遍历 `GameState` 的活跃国家列表（`gs + 0x1D08 / 0x1D14`），取每个目标国的首都 `CProvince* cap = *(CProvince**)(ctry + 0x14B0)`；
   - 遍历 `cap + 0x4F0` 链表中的每个 `CDiplomaticAction* act`：
     - 若 `(act->m_ActorTag >> 32) == old_cid`，将其更新为 `new_tag`，并同步把新国对该目标国的 `CRelation + 0x46` bit `0x08`（若 `GetActionToken() == 0x3378`）置 `1`；
     - 同时检查若 `(act->m_RecipientTag >> 32) == old_cid`，确认原版是否已更新 `m_RecipientTag`（反汇编 `0x5863B0` / `0x763B70` 复核后再决定是否一并迁移）。
3. **验证方式**：
   - 加载 `TRE` 变身 `BYZ` 前的存档，保持对 `GRN`/`KAR`/`SER` 造间谍网，执行变身决议后快进 3 个月，核查 `is_building_spy_network` 保持为 `yes` 且间谍网持续正增长。

---

## 静态挖掘追加发现（2026-11-30 初步全二进制扫描）

1. **`BUG-001` 影响面扩大（一源三杀）**：
   - `ChangeTags`（`0x763B70`）仅通过 `0x3041B0`（迁都）迁移了**本国自己首都**的 `[+0x4F0]`，对派驻在**他国首都** `[target_capital + 0x4F0]` 中的本国外交动作完全未迁移，且对 `CCountry+0x1A18/+0x1A30/+0x1A48`（`our_spy_network`/`their_spy_network` 等向量）主路径零引用。
   - 静态扫描确认**除 `CRelation::MonthlyUpdate`（`0xA6BEE0`）外，另有两处高频消费者直接受害**：
     - **`0x5858E0`**（`@ 0x58595E / 0x5859CD / 0x585AE3`）：外交行动/界面查询，因 `[act+0x18]` 仍为旧 `cid` 而误判未在建设间谍网；
     - **`0x5978F0`**（`@ 0x5989A4 / 0x598A0D`，由 `0x12B403` 调用）：AI 间谍规划器，导致变身后的 AI（如存档中的 `SER -> BUL`）外交官永久滞留空转。
   - 另见 `Daily_9F52E0_ProvDay`（`@ 0x9F65A0..0x9F65E0`），原版在省份每日更新中也会比对 `[country+0x1A18..0x1A20]` 与 `0x3378 (spy_network)` 状态。
2. **`CountryReset`（`0x2E1A30`）vs 序列化字段差集（待二次筛选）**：
   - `CCountry::WriteMembers`（`0x2DC6B0`）与 `CCountry::ReadMember`（`0x2D2FC0`）共同覆盖 `357` 个偏移，其中 `74` 个未在 `CountryReset`（`0x2E1A30`）及其直接子函数中出现（后续可排除 `memset` 区间进一步精筛跨档残留污染字段）。
3. **32 位定点数未扩宽乘法热点面**：
   - 在 `0x2B0000..0xDF0000` 核心模拟区中，共扫出 `2,187` 处 32 位 `imul r32, 1000`（相对 `1,067` 处已扩宽 64 位版本），属于后期大帝国 / M&T 3.0 数值突破 `±2,147,483` 时发生 32 位符号回绕的潜在风险点。

