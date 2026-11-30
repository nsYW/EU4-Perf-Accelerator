# EU4 性能加速插件（`1.37.5.0 Inca` x64）

[English](README.md) | **简体中文**

[![在线编译状态](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml/badge.svg)](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml)
[![支持版本](https://img.shields.io/badge/EU4-1.37.5.0%20Inca%20x64-blue)](#安装与使用)
[![结果精度](https://img.shields.io/badge/计算语义-100%25%20比特精确-brightgreen)](#正确性与安全性验证)
[![开源协议](https://img.shields.io/badge/License-MIT-yellow)](LICENSE)

面向 **《欧陆风云 4》1.37.5.0（Steam Windows x64）** 的原生 C++ 性能优化插件。

本项目针对 Clausewitz 引擎及重度脚本 Mod（如 **MEIOU & Taxes 3.0**、**安本纳尔 / Anbennar**、**伏尔泰的噩梦 / Voltaire's Nightmare** 等）中的核心算法与内存分配瓶颈进行底层重写，遵循以下约束：
- 不修改任何游戏本体或 Mod 的 `.txt` 脚本文件；
- 不跳过游戏日计算、不削减 AI 逻辑、不改动存档格式与联机校验码；
- 保持原有单线程确定性顺序，所有热路径替换均与原版计算结果逐比特一致。

---

## 实测性能对比

以下测试均在同一硬件环境、游戏 5 速条件下录制，在 `CGameState::DailyUpdate` 入口通过 `QueryPerformanceCounter` 逐日采集原版无加速与 v1.0 加速版耗时：

| 版本 / Mod | 自动匹配模式 | 10 年总耗时 | 整体提速 | 每月 2 日耗时 | 关键节点表现 |
|---|---|---:|---:|---:|---|
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `578.6s → 330.2s` | **1.75×**（`-42.9%`） | **1.76×**（`-43.1%`） | **1 月 2 日**：`17.1s → 5.0s`（**3.41×**）<br>**2 月 1 日峰值**：`20.0s → 2.2s`（**9.04×**）<br>**启动 / 读存档** *（v1.0.3）*：启动 `63.0s → 54.4s`（`mimalloc` 基础上再提速 **1.16×**）；存档直写 `1,200 万` 变量仅 **`~185–230ms`** + 读档词法/定点数/FlatTable 全链路加速 |
| **安本纳尔 (Anbennar)** | `universal` | `321.6s → 286.9s` | **1.12×**（`-10.8%`） | **1.39×**（`-28.3%`） | **启动 / 读档** *（v1.0.3）*：启动 `78.7s → 35.4s`（**2.22×**，`-55.1%`）+ 读档 `gamestate` 词法与定点数全速解析<br>**月结 `MonthlySub`** *（v1.0.3 N5）*：再降 **`-17.3%`**；每月 2 日 `1.37× → 1.45×` |
| **伏尔泰的噩梦 (Voltaire)** | `universal` | `307.8s → 275.7s` | **1.12×**（`-10.4%`） | **1.39×**（`-28.2%`） | 平常日、月度结算、游戏启动与读档解析耗时均稳定降低 |
| **EU4 原版 (Vanilla 1.37.5)** | `universal` | `154.3s → 137.9s` | **1.12×**（`-10.6%`） | **1.39×**（`-28.2%`） | 纯原生 C++ 引擎修复 + 启动/读档 VFS 与解析器加速 |

<details>
<summary>测试口径与数据说明</summary>

- **M&T 3.0**：完整 10 年（`3,710` 天）原版与加速版实机对照。仅启用脚本引擎 / JIT / `mimalloc` 层实测为 `578.6s → 359.4s`（`1.61×`），叠加 v1.0 原生 C++ 引擎层后综合耗时为 `330.2s`（`1.75×`）。
- **安本纳尔**：完整 5.17 年（`1,887` 天，`1444-11-12` 至 `1450-01-12`）v1.0 实机对照实测（`159.36s → 142.11s`，**1.121×**，减少 `17.25s`；每月 2 日 `465.1ms → 333.9ms` = **1.393×**；平常日 `52.3ms → 47.4ms` = **1.104×**）。10 年曲线前 5.17 年为直接实测值，后 5 年按三类日期（月初 / 每月 2 日 / 平常日）实测比例映射到 10 年原版基线（`3,712` 天）。
- **伏尔泰的噩梦与原版 EU4**：10 年原版基线均为实机完整录制（各 `3,700+` 天），加速曲线按 v1.0 原生层实测的同类日期比例映射。

</details>

### 四大版本对比总览与 10 年单日耗时走势

![四大版本性能总览](docs/charts/zh/04_four_mods_summary_bars.png)

![四大版本 10 年单日耗时曲线](docs/charts/zh/03_four_mods_10yr_curves.png)

### M&T 3.0 年度峰值对比与 10 年累计节省时间（实测）

![M&T 1月2日与2月1日峰值对比](docs/charts/zh/01_mt_jan2_feb1_10yr.png)

![M&T 10年累计节省时间](docs/charts/zh/02_mt_10yr_avg_curve.png)

---

## 自动环境识别（`profile = auto`）

不同类型 Mod 的性能瓶颈分布差异明显：M&T 3.0 的主要耗时来自海量 Paradox 脚本变量运算、省份遍历循环与修正重算；而原版 EU4、安本纳尔与伏尔泰的噩梦超过 90% 的 CPU 时间消耗在原生 C++ 引擎内部，如果在这类 Mod 上启用脚本变量与触发器钩子，拦截开销反而会抵消收益。

v1.0 默认启用 `profile = auto`（实现见 [`src/mod_detect.cpp`](src/mod_detect.cpp)），在插件初始化阶段（安装任何钩子之前，耗时 `< 2 ms`）自动判断当前播放集：

1. 定位 EU4 用户目录（优先读取游戏目录下的 `userdir.txt`，否则使用系统文档目录），合并解析启动器写入的 `dlc_load.json` 与命令行 `-mod=` 参数。
2. 对每个已启用的 `.mod` 描述文件，通过 `FindFirstFileW` 仅扫描目录元数据（不读取脚本正文），统计 `<mod>\common\scripted_effects\*.txt` 的文件数与总字节数。
3. 当检测到 **M&T 核心架构**（`SYS-*.txt` 或 `00_MEIOU*` 脚本数量 `>= 10`）或**重度脚本大改 Mod**（`scripted_effects >= 12 MB`；参考规模：M&T 3.0 为 `159` 个文件 / `18.0 MB` 且含 `97` 个 `SYS-*`，安本纳尔为 `6.9 MB` / `0` 个 `SYS-*`，伏尔泰为 `0.8 MB`）时，自动启用完整三层加速（原生 C++ 层 + 脚本 JIT / 索引层 + `mimalloc` 内存池层）。
4. 其余情况（原版、安本纳尔、伏尔泰的噩梦等）自动切换为纯净原生 + 启动加速模式（`fast_variables = 0`），**0 脚本变量钩子、0 堆分配钩子、0 JIT 开销**，仅挂载 `1` 个词法虚表槽与 `178` 字节 `.text` 已验证原生修复。

如需手动指定策略，可在 `eu4_perf_accel.ini` 中将 `profile` 设为 `universal`、`mt30` 或 `custom`。

---

## 核心技术实现（`v2.0.0`）

每项优化均遵循 **Paradox Bug → 修复方式** 的严格等价重构原则，保证 100% 比特精确。

### `v2.0.0` 架构升级亮点
- **第三方插件兼容护盾（[`src/compat_shield.cpp`](src/compat_shield.cpp) + `P1/P3 v2.0`）**：启动期自动检测第三方插件钩子，`P1` 词法采用 **0 字节 `.text` 纯虚表**挂钩并在遇到非 ASCII 字节时原地原子回退，`P3` VFS 缓存自动跳过字体与运行期动态缓存目录，确保与其他插件平稳共存。
- **AVX2 词法内核、Umbra-12B `TokenMap` 与零分配 VFS 缓存（[`src/parser_simd_avx2.cpp`](src/parser_simd_avx2.cpp)、[`src/parser_accel.cpp`](src/parser_accel.cpp)）**：运行期 CPUID 动态派发 AVX2/BMI1（2-nibble `VPSHUFB` 32 字节/拍扫描），`TokenMap` 升级为 12 字节内联前缀哈希表，到达主菜单后自动回收启动期 VFS 目录缓存内存。
- **x64 JIT v2.0 + 1-Witness 自适应事件短路 + 宗教误报根除（[`src/jit_x64.cpp`](src/jit_x64.cpp)、[`src/var_accel_events.inl`](src/var_accel_events.inl)、[`src/rk_accel.cpp`](src/rk_accel.cpp)）**：JIT 升级为 **W^X 双映射（常驻 `PAGE_EXECUTE_READ`）+ Granlund-Montgomery 魔数除法/取整/取模 + 冷热代码分离 + Mini-SSA**；事件系统新增 **K-SWI Tier-0 + 1-Witness 纯叶子自适应短路**（M&T 3.0 776 天额外跳过 `175 万+` 事件）；移除 `0x9FBCE0`/`0xA0C6D0` 两处宗教误报钩子使 `RefreshKnowledge` 宗教重建暴降 **99.4%**，并在 `UNIVERSAL_NATIVE` 补齐 `ChangeTags` 缓存失效联动。
- **基础设施升级（[`src/async_log.cpp`](src/async_log.cpp)、[`src/os_tune.cpp`](src/os_tune.cpp)、[`src/mod_detect.cpp`](src/mod_detect.cpp)）**：无锁 SPSC 异步日志（每次启动覆盖写，永久 ≤ 8 KB 零磁盘累积）、混合架构 CPU 大核优先调度与关闭 EcoQoS、支持 ZIP 归档（EOCD）与含 `]` 字符 Mod 名的自动探测，以及 `var_accel` 六模块 `.inl` 拆分重构。

### 一、通用原生 C++ 引擎与启动加速层（[`src/rk_accel.cpp`](src/rk_accel.cpp)、[`src/parser_accel.cpp`](src/parser_accel.cpp)）
对 **EU4 原版及所有 Mod** 生效（`profile = auto` / `universal` / `mt30`）：

- **`P1–P4` — 通用启动加载、读档解析、VFS 缓存与宏展开引擎（`0x1A061D0`、`0x170E700`、`0x170F620`、`0xDB1410`、`0xDB1800`）** *（v1.0.3 新增）*
  - **Paradox Bug**：启动时 PhysFS 在持全局互斥锁（`0x1A05E60`）与 `virtualfile.cpp` 1 字节自旋锁（`0x1581820`）期间，对 Mod/用户目录/本体搜索路径连发近 **200 万次** `GetFileAttributesExW` 内核系统调用，导致所有加载线程在锁外严重拥堵（安本纳尔累计约 `94` 线程秒）；同时无论**游戏启动**还是**读取存档**，`CTextLexer` 每读 1 字节都要发 3 次虚函数/CRT 调用并触发 CRT 区域锁，`ReadFixedPoint` 双次 `sscanf("%i")`，`metascript.cpp` 宏展开每处理 1 个参数竟做 **5 次整段字符串堆拷贝**（`O(M · L)` 平方复杂度）。
  - **修复方式**：
    - **`P3` 启动期只读 VFS 目录缓存（`0x1A061D0`）**：对每个游戏本体/Mod/用户只读资源目录仅发 1 次 `FindFirstFileExW(FIND_FIRST_EX_LARGE_FETCH)`（`~598` 次扫描替代 `180 万+` 次系统调用），兼容自定义 `userdir.txt` 与大小写敏感卷（NTFS/Proton），严格屏蔽首次生成缓存（如 `flagfiles`）与可写目录，到达主菜单自动原子卸载；
    - **`P4` 线性 `O(L)` `metascript.cpp` 宏展开（`0xDB1410`、`0xDB1800`）**：用线程局部复用缓冲单趟线性拼装替代 5 次整串拷贝（安本纳尔单点直省 `~10.4s`）；
    - **`P1 + P2` 高速 `CTextLexer` + 512K 槽 `O(1)` `TokenMap` + 内联 `ReadFixedPoint`**：**同时加速游戏启动脚本加载与大存档（`gamestate`）读取解析**——直扫 `CMemoryStream` 连续内存，无锁 `O(1)` 哈希查词（兼容 M&T 3.0 `28.7 万+` 动态关键字，带双读撕裂防护与非破坏性重置回退）并内联定点数解析；
    - **实测启动提速**：安本纳尔 **`78.65s → 35.35s`（`2.22×`，`-55.1%`）**；M&T 3.0 **`63.01s → 54.38s`（`mimalloc` 基础上再提速 `1.16×`，`-13.7%`）**。
- **`A1` — `CCountry::RefreshKnowledge`（`0x93FE30`，每月 2 日卡顿主因）**
  - **Paradox Bug**：对每对国家重复扫描对方全部省份（`O(N² · P)`），并在外层对约 5,000 万次/年毫无往来的国家对逐一线性遍历 12 张外交列表与 TLS 日期除法。
  - **修复方式**：用静态反向邻接 CSR 图、宗教位图和直接源自省份真值表（`+0x490/+0x4C0`，免疫 P 社国家反向宣称表失步）的核心/宣称 CSR 索引以 `O(P_own)` 一次性预计算 4 个标志位，再以 Bit-7 外层快路径直接跳过 `97%+` 无关国家对。
- **`N1` — `CAIStrategy::CalcProvinceValue`（`0x187AD0 → 0x187C00`）**
  - **Paradox Bug**：每次都通过 TBB 并行对全图约 7,000 个省份（含海洋、荒地、自持、未探索省，其中 `99.91%` 返回 0）调用 `8.8 KB` 的打分函数，和谐宗教分支还会嵌套全图扫描（`O(P²)`）。
  - **修复方式**：开局缓存陆地省份，先做国家级全零早退与实时归属/探索/殖民前置过滤（削减 `94.8%` 调用，候选 `< 128` 时单线程直跑免 TBB 调度），并将和谐宗教计数替换为 `O(1)` 查表。
- **`A2 + N2 + Est71E` — 高频无栈帧叶子快路径（`0xA675B0`、`0xA758C0`、`0xA6BCF0`、`0x35A470`、`0x71E000`）** *（v1.0.3 新增 `Est71E`）*
  - **Paradox Bug**：5 个年调用超 `1.5 亿`次的外交与阶层辅助函数（含 `CEstate::UpdatePrivileges @ 0x71E000`）先建立栈帧、查 TLS、算哈希或走链表，最后才发现目标为空或未激活。
  - **修复方式**：部署 15~74 字节无栈帧纯叶子快路径，入口直接判定空/非活跃条件并立刻返回，完整保留所有非易失寄存器。
- **`N3 + N5` — `Monthly_2F36C0` 月度外交一/二轮空转快跳（`0x2F3F58`、`0x2F40E0`）** *（v1.0.3 新增 `N5`）*
  - **Paradox Bug**：月度国家结算两次遍历全局 `N × N` 外交关系矩阵，即便国家已灭亡或两国互相未探索且三项全为空操作，仍反复调用底层函数（年省约 `3 亿+`次空调用）。
  - **修复方式**：在第一轮（`0x2F3F58`，令安本纳尔 `MonthlySub` 再降 **`-17.3%`**）与第二轮（`0x2F40E0`）嵌入紧凑汇编扫描桩，数学上确认为空操作的关系直接跳过。
- **`N4` — `CountryCalcMod` + `Pass2` 国家修正冗余重建跳过（`0x327F7F`、`0x93D146`）**
  - **Paradox Bug**：每次重算国家修正时引擎先析构+重建 28 KB 的 `CCountryModifiers`，仅 50 条指令后 `Pass2 (0x93D130)` 又对同一干净对象白白再析构+重建一遍，且灭亡国家每月也在反复重建空对象。
  - **修复方式**：在两处入口执行 3 字段精准守卫（`m_eState == 0`、`m_pCountry` 匹配且 `CModifier._Myfirst == nullptr`），直接跳过重复重建，同时完整保留开局 `CCountry::Reset` 的旧堆释放语义。

### 二、M&T 3.0 重脚本引擎、x64 JIT、位图索引与内存池层（`mt30` 模式）
仅在检测到 **M&T 3.0 / 重度脚本大改 Mod** 时自动启用：

- **分级钩子引擎（[`src/hook_util.cpp`](src/hook_util.cpp)）**
  - **Paradox Bug**：若用传统内联补丁劫持数十个脚本虚函数，不仅 `.text` 改写面大，还易受指令边界与跨线程竞争影响。
  - **修复方式**：45 个 `CEffect`/`CTrigger` 入口全部通过 `.rdata` 原子虚表替换（`0` 字节 `.text` 修改），仅非虚函数在挂起线程并校验 `RIP` 后写入 5 字节 `E9` 近跳中继。
- **字符串驻留、`FlatTable` 变量存储与读存档直通（`FastSaveLoad`：`Read` + `FastSaveWrite`）（[`src/var_accel.cpp`](src/var_accel.cpp)）** *（v1.0.3 升级）*
  - **Paradox Bug**：原生 `CVariables` 基于堆分配的 `std::map<std::string, CFixedPoint>` 红黑树，海量变量读写、读档反序列化（`ReadMember`）与存档写出（`WriteMembers`）全部退化为堆指针跳转、红黑树平衡与字符串格式化。
  - **修复方式**：将 AST 变量名一次性驻留为 `uint16_t` 索引并映射到分块 `O(1)` `FlatTable`，为 `variable_arithmetic_trigger` 提供零堆分配栈覆盖层；**读档阶段**免红黑树直入 `FlatTable`（叠加 `P1 + P2` 高速 `gamestate` 词法/定点数解析），**存档阶段（`FastSaveWrite`）**在 `bound_cv + bound_head` 双重校验保护下跳过红黑树刷回直接有序流式写出（M&T 3.0 实测 `1,200 万` 条存档变量仅耗时 **`~185–230 ms`**，免去 `5,796+` 次整树刷回）。
- **微字节码 IR、原生 x64 JIT 与零栈帧事件触发器（[`src/micro_ir.h`](src/micro_ir.h)、[`src/jit_x64.cpp`](src/jit_x64.cpp)）** *（v1.0.3 升级）*
  - **Paradox Bug**：深层嵌套的 `if / AND / OR / NOT` 脚本 AST 与事件 `can_trigger` 检查每次都要经历密集的虚函数分发、重复 DLC 校验与作用域解析。
  - **修复方式**：将热点效果/触发器树展平为扁平 `MicroOp[]` 字节码（含德摩根短路、`AndBoolWrap` 展平、`has_dlc` 折叠、11 项事件 DLC 位掩码缓存及 5 个零栈帧原生触发器：`is_year`、`ai`、`is_at_war`、`is_subject`、SSE2 `has_global_flag`）并编译为原生 x64 机器码，严格复现 32 位饱和 `CFixedPoint` 与无分支除零语义。
- **`O(K)` 自愈稠密位图倒排索引（[`src/mt_custom.cpp`](src/mt_custom.cpp)）**
  - **Paradox Bug**：M&T 高频执行 `every_province / any_province`，每次为了筛选极少数带特定旗标的省份都要线性扫遍全图 ~5,650 省。
  - **修复方式**：通过 `CFlags::Set/Clear` 实时维护 L1 常驻的 2 KB 稠密位图，遍历时用 `_BitScanForward64` 按原版顺序直达命中省，并为单次旗标查询配备 SSE2 SIMD 加速。
- **严屏障修正合并与微软 `mimalloc v2.1.9`（[`src/var_accel.cpp`](src/var_accel.cpp)、[`src/slab_alloc.cpp`](src/slab_alloc.cpp)）**
  - **Paradox Bug**：批量脚本增删修正会反复触发级联 `RecalcEstateModifiers` / `CountryCalcMod` 重算，同时高频脚本分配严重争抢 Windows CRT 堆锁。
  - **修复方式**：在严格读写屏障保护下合并冗余修正/阶层重算，并通过 IAT 将 `eu4.exe` 的 4 个堆入口无锁路由至微软 `mimalloc v2.1.9`，配合 `ntdll!Rtl*Heap` 护盾安全隔离跨 DLL 释放。

---

## 安装与使用

### 环境要求
- **Europa Universalis IV `1.37.5.0 Inca`（Steam Windows x64）**。若加载于其他版本，启动时的指令头 / 虚表 / IAT 校验将自动中止并安全退出，不修改任何内存。

### 部署步骤
1. 从最新 [GitHub Releases](https://github.com/nsYW/EU4-Perf-Accelerator/releases) 下载 `EU4-Perf-Accelerator-win64.zip`（或从 [`release/`](release/) 获取文件）。
2. 按你的游戏环境二选一解压至 `<EU4 游戏根目录>`（含 `eu4.exe` 的目录）：
   - **未装过插件引导器（纯英文原版 / 根目录无 `version.dll`）**：将压缩包内的 `version.dll` 与 `plugins\` 文件夹一起解压到 `<EU4 游戏根目录>`。内置的 `version.dll` 为极简开源透明代理加载器（源码见 [`src/loader/`](src/loader/)），仅将系统 `System32\version.dll` 的 17 个接口无损转发，且仅在宿主为 `eu4.exe` 时加载 `plugins\*.dll`，开箱即用。
   - **已装双字节汉化补丁或第三方插件引导器（根目录已有 `version.dll`）**：**保留原有 `version.dll` 不要覆盖**，仅将 `plugins\eu4_perf_accel.dll` 和 `plugins\eu4_perf_accel.ini` 复制进 `<EU4 游戏根目录>\plugins\` 即可。

   最终目录结构如下：
   ```text
   <EU4 游戏根目录>/
   ├── eu4.exe
   ├── version.dll                 （本包内置开源加载器，或你原有的汉化补丁 version.dll）
   └── plugins/
       ├── eu4_perf_accel.dll
       └── eu4_perf_accel.ini
   ```
3. 正常启动游戏。默认 `profile = auto` 会在每次启动时根据当前播放集自动匹配 `universal` 或 `mt30` 模式；运行日志输出在 `plugins\eu4_perf_accel.log`，如需记录每日耗时，将 `eu4_perf_accel.ini` 中的 `log_bench` 改为 `1` 即可。

### Linux / Steam Deck（通过 Steam Proton 运行）
目前暂无开发原生 Linux `.so` 版本的计划（原生 Linux ELF 二进制采用 System V ABI、libstdc++ 容器内存布局，全部 ~80 个函数/结构偏移、x64 JIT 与中段汇编钩子均需完整重逆向与重写）。推荐 Linux / Steam Deck 玩家直接通过 **Steam Proton** 运行 Windows 版 EU4 使用现有发布包：

1. 在 Steam 中打开 EU4 **属性 → 兼容性**，强制启用 **Proton**（运行 Windows x64 版 `eu4.exe`），按上述 Windows 步骤将 `version.dll` 与 `plugins/` 放入游戏根目录。
2. 在 **属性 → 通用 → 启动选项** 中添加：
   ```bash
   WINEDLLOVERRIDES="version=n,b" %command%
   ```
3. 启动游戏后查看 `plugins/eu4_perf_accel.log` 确认插件已正常挂载。
4. **若在 Wine/Proton 下启动闪退**：请将 `plugins/eu4_perf_accel.ini` 中的 `fast_slab_alloc` 设为 `0`（关闭 Windows 专属的 `ntdll` `mimalloc` 堆劫持层），其余脚本 JIT、变量缓存、位图索引与原生算法加速仍会正常生效。如遇 Proton 专属兼容问题，欢迎附带 `eu4_perf_accel.log` 提 Issue 反馈。

---

## 从源码编译

需要 Windows x64 环境与 **Visual Studio 2019 / 2022 / 2026 C++ 工具链（MSVC x64 + MASM `ml64`）**：

```bat
cd src
build.bat
```

`build.bat` 通过 `vswhere.exe` 自动定位本机 Visual Studio（或复用当前 x64 Native Tools 命令行），编译 `mimalloc v2.1.9`，以 `/O2 /W4`（零警告）构建 `src\build\eu4_perf_accel.dll`、`src\build\version.dll` 与离线自测程序 `src\build\test_offline.exe`。

运行离线验证套件：
```bat
src\build\test_offline.exe "C:\Path\To\Europa Universalis IV\eu4.exe"
```
`eu4.exe` 路径参数可选；未提供时（例如 CI 环境中）自动跳过 PE 字节码校验，其余定点数、x64 JIT、16 线程 `mimalloc` 压测、钩子引擎及 `version.dll` 17 导出代理测试照常执行。

---

## 正确性与安全性验证

- **实机影子比对（`verify_rk = 1`）**：
  - `P1–P4`（启动 VFS 目录缓存、`CTextLexer` + `TokenMap`、`ReadFixedPoint`、`metascript.cpp`）：实机逐字节校验 **`119,248,896`** 个词法 token + **`1,373,440`** 次定点数 + **`1,801,728`** 次 VFS stat + **`286,464`** 次宏展开 → **`0` 误差**；
  - `A1`（`RefreshKnowledge` + 真值核心/宣称 CSR 索引）：安本纳尔及重度亚洲大改 Mod 实机逐位校验 **`67,690,751`** 对国家 → **`0` 误差**；
  - `N3 + N5`（`Monthly_2F36C0` 外交一/二轮快跳）：累计校验 **`516,271,215`** 次二轮 + **`35,790,000+`** 次一轮关系 → **`0` 误差**；
  - `N4`（`CountryCalcMod` + `Pass2` 冗余重建跳过）：全量 28,152 字节结构体 + 5,176 字节主数组 + 32 个字符串逐位校验 **`76,049`** 次 → **`0` 误差**；
  - `N1`（`AI CalcProvinceValue`）：累计校验 **`4,885,519`** 次过滤省份 → **`0` 误差**；
  - `CVariables`、触发器与 x64 JIT：实机触发器/事件影子校验 **`394,214,945`** 次 + `1,191 万` 变量 `FastSaveWrite` 实机存档核验 + 200+ 组溢出/饱和/除零单测 → **`0` 误差**。
- **多年同档双存档全量审计（原版关 vs 加速开）**：在 **M&T 3.0**（`1356 → 1359.2.15`，覆盖多轮 1月2日/2月1日年度结算，5,657 省份 / 1,324 国家 / 1,203 万条变量，核验 `Class_Total`、`SF_Total`、`Class_Wealth`、`Land_Travel`、通信效率 CE 与产业/基建全指标）与 **安本纳尔**（`1444.11.11 → 1446.11.25`，7,038 省份 / 1,869 国家，税产人/阶层/特权与视野传播全核验）上完成完整双档比对，零隐藏逻辑 Bug。
- **离线验证套件（`test_offline.exe`，15/15 全过）**：覆盖全部 `48` 个内联入口字节、`8` 处中段补丁点、`51` 个虚表槽位、`108,028` 项 JIT v2.0 机器码校验、3,000 组 AVX2 护栏页防越界 fuzz、50 万次定点数 fuzz、`ntdll` 保护层指令解码、`version.dll` 全部 17 项导出及 `GetFileVersionInfoSizeW` 实时转发验证、8 线程无锁日志压测、ModDetect v2 JSON/ZIP 单测以及 16 线程 80 万次 `mimalloc` 并发压力测试。
- **安全退出处理**：`DllMain(DLL_PROCESS_DETACH)` 区分进程终止（`lpvReserved != nullptr`）与动态卸载，在进程退出阶段仅执行日志落盘，不挂起或恢复退出中的线程。

---

## 说明与协议

- 本项目面向单人游戏性能优化；联机场景请事先征得房主及其他玩家同意。
- 本项目基于 [MIT License](LICENSE) 开源；内嵌的 [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) 同样遵循 MIT 协议。
