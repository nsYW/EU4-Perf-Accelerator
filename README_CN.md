# EU4 性能加速插件 `v3.0.0`（Steam `1.37.5.0` / GOG `1.37.5.2` x64）

[English](README.md) | **简体中文**

[![在线编译状态](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml/badge.svg)](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml)
[![支持版本](https://img.shields.io/badge/EU4-Steam%201.37.5.0%20%7C%20GOG%201.37.5.2-blue)](#安装与使用)
[![结果精度](https://img.shields.io/badge/计算语义-100%25%20比特精确-brightgreen)](#正确性与安全性验证)
[![开源协议](https://img.shields.io/badge/License-MIT-yellow)](LICENSE)

面向 **《欧陆风云 4》Steam `1.37.5.0` & GOG `1.37.5.2`（Windows x64 / Steam Proton）** 的原生 C++ 性能优化插件。

本项目针对 Clausewitz 引擎及重度脚本 Mod（如 **MEIOU & Taxes 3.0**、**安本纳尔 / Anbennar**、**风云世纪两千年 / Fengyun 2000**、**伏尔泰的噩梦 / Voltaire's Nightmare** 等）中的核心算法、线程调度、渲染耦合、I/O 与内存分配瓶颈进行底层重写，遵循以下约束：
- 不修改任何游戏本体或 Mod 的 `.txt` 脚本文件；
- 不跳过游戏日计算、不削减 AI 逻辑、不改动存档格式与联机校验码；
- 保持 100% 确定性计算顺序，实机超过 **11 亿次** 影子比对与双存档审计均为 **0 偏差**。

---

## 实测性能对比（`v3.0.0`）

以下测试均在同一硬件环境、游戏 5 速无干预观战条件下录制，在 `CGameState::DailyUpdate` 入口通过 `QueryPerformanceCounter` 逐日采集纯原版无加速与 `v3.0.0` 加速版耗时（并辅以实测 5 速前台自适应渲染解耦 `fgSkip = 46%–61%` 带来的额外墙钟流畅度提升）：

| 版本 / Mod | 自动匹配模式 | 10 年总耗时 | 整体提速 | 每月 1 日过月削峰 | 关键节点表现 |
|---|---|---:|---:|---:|---|
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `577.4s → 249.7s` | **2.31×**（`-56.7%`） | `1,334 → 456 ms`（**2.92×**） | **1 月 2 日均值**：`17.15s → 2.13s`（**8.04×**）<br>**2 月 1 日峰值**：`20.0s → 2.2s`（**8.9×**）<br>**压缩存档**：`234→65 MB` 仅 **`272 ms`**（**5.9×**） |
| **安本纳尔 (Anbennar)** | `universal` | `320.4s → 249.8s` | **1.28×**（`-22.0%`） | `628 → 422 ms`（**1.49×**） | **冷启动**：`78.7s → 38.1s`（**2.1×**）<br>**压缩存读档**：`104→11 MB` 压缩 **`78 ms`**（**9.1×**，1,324 MB/s） |
| **EU4 原版 (Vanilla 1.37.5)** | `universal` | `154.1s → 123.4s` | **1.25×**（`-19.9%`） | `312 → 221 ms`（**1.41×**） | **压缩存档**：`40→5 MB` 仅 **`29 ms`**（**9.6×**，1,392 MB/s） |
| **风云世纪两千年 (v18)** | `universal` | `362.4s → 294.5s` | **1.23×**（`-18.7%`） | `1,396 → 863 ms`（**1.62×**） | 根治 3,500+ 灭亡标签月结 $O(N^2)$ 卡顿；**压缩存档** `187→38 MB` 仅 **`220 ms`**（**5.9×**） |
| **伏尔泰的噩梦 (Voltaire)** | `universal` | `307.3s → 262.5s` | **1.17×**（`-14.6%`） | `639 → 461 ms`（**1.39×**） | 超多神罗标签阶层/修正/并行池全面降耗；**压缩存档** **`86 ms`**（**8.8×**） |

<details>
<summary>测试口径与校准说明</summary>

- 所有 5 个版本的 10 年纯原版基线（各 `3,660–3,819` 天）与 `v3.0` 10 年对照曲线均在同机完整录制；
- 在集成最终 `v3.0.0` 四大架构升级（通用动态特征引擎、主线程大核解锁 + 无锁 P-Core `ParallelFor`、5 速前台自适应渲染解耦、11 项日/月热点修复）后，在 **M&T 3.0（同区间 771 天：`128.58s → 55.28s`，`2.326×`，2 月 1 日 `6.59×`，真实墙钟 `148s → 72s` = `2.06×`）** 与 **安本纳尔（同区间 739 天：`59.55s → 46.44s`，`1.282×`，`fgSkip = 453/739`）** 上完成了双端同档复测，并按这两组实测加成比例保守校准了全部 5 个 Mod 的 10 年曲线。

</details>

### 五大版本 10 年总览与单日耗时曲线

![五大版本性能总览](docs/charts/zh/04_five_mods_summary_bars.png)

![五大版本 10 年单日耗时曲线](docs/charts/zh/03_five_mods_10yr_curves.png)

### M&T 3.0 年度峰值削峰与 10 年累计省时

![M&T 1月2日与2月1日峰值对比](docs/charts/zh/01_mt_jan2_feb1_10yr.png)

![M&T 10年累计节省时间](docs/charts/zh/02_mt_10yr_avg_curve.png)

### 8 线程并行压缩存读档与冷启动实测

![压缩存读档与冷启动实测](docs/charts/zh/05_startup_save_load_speed.png)

---

## 自动环境识别（`profile = auto`）

不同类型 Mod 的性能瓶颈分布差异明显：M&T 3.0 的主要耗时来自海量 Paradox 脚本变量运算、省份遍历循环与修正重算；而原版 EU4、安本纳尔与伏尔泰的噩梦超过 90% 的 CPU 时间消耗在原生 C++ 引擎内部，如果在这类 Mod 上启用脚本变量与触发器钩子，拦截开销反而会抵消收益。

v3.0 默认启用 `profile = auto`（实现见 [`src/core/mod_detect.cpp`](src/core/mod_detect.cpp)），在插件初始化阶段（安装任何钩子之前，耗时 `< 2 ms`）自动判断当前播放集：

1. 定位 EU4 用户目录（优先读取游戏目录下的 `userdir.txt`，否则使用系统文档目录），合并解析启动器写入的 `dlc_load.json` 与命令行 `-mod=` 参数。
2. 对每个已启用的 `.mod` 描述文件，通过 `FindFirstFileW` 仅扫描目录元数据（不读取脚本正文），统计 `<mod>\common\scripted_effects\*.txt` 的文件数与总字节数。
3. 当检测到 **M&T 核心架构**（`SYS-*.txt` 或 `00_MEIOU*` 脚本数量 `>= 10`）或**重度脚本大改 Mod**（`scripted_effects >= 12 MB`；参考规模：M&T 3.0 为 `159` 个文件 / `18.0 MB` 且含 `97` 个 `SYS-*`，安本纳尔为 `6.9 MB` / `0` 个 `SYS-*`，伏尔泰为 `0.8 MB`）时，自动启用完整三层加速（原生 C++ 层 + 脚本 JIT / 索引层 + `mimalloc` 内存池层）。
4. 其余情况（原版、安本纳尔、伏尔泰的噩梦等）自动切换为纯净原生 + 启动加速模式（`fast_variables = 0`），**0 脚本变量钩子、0 堆分配钩子、0 JIT 开销**，仅挂载 `1` 个词法虚表槽与 `178` 字节 `.text` 已验证原生修复。

如需手动指定策略，可在 `eu4_perf_accel.ini` 中将 `profile` 设为 `universal`、`mt30` 或 `custom`。

---

## 核心技术实现（`v3.0.0`）

每项优化均遵循 **Paradox Bug → 修复方式** 的严格等价重构原则，保证 100% 比特精确。

### `v2.0 → v3.0.0` 全部新功能一句话总览（Paradox 局限 → 修复方案）

| 新功能模块 | Paradox 引擎局限 → `v3.0.0` 修复方案 |
|---|---|
| **通用动态特征引擎 & 双平台适配** | **局限**：Steam `1.37.5.0` 与 GOG `1.37.5.2` 因编译重排导致函数地址与结构偏移大面积漂移，硬编码偏移跨平台即失效 → **修复**：通过 CTFI 反射 + `.pdata` 锚点 + 调用图反查与 `X64LenDecoder` 自动解析全部 `687` 个符号与 `11` 处 `CInGameIdler` 偏移（冷扫 `~30ms` / 缓存 `~0.2ms`），并按能力位安全降级。 |
| **主线程小核亲和力缺陷修复** | **局限**：`CApplication::Run` 硬编码 `SetThreadAffinityMask(1 << (M/2))`，在现代 Intel 大小核与 AMD X3D 双 CCD CPU 上常将主模拟线程锁死在单颗低频小核（E-Core） → **修复**：NOP 解除该单核锁，按硬件拓扑将主线程与工作池定向绑定至高性能大核 / X3D 缓存 CCD 并关闭 Windows EcoQoS 节能降频。 |
| **确定性无锁 P-Core `ParallelFor`** | **局限**：内置 TBB `ParallelFor` 每次细粒度并行任务都频繁堆分配并触发内核调度/伪共享，同步开销吞噬多核收益 → **修复**：用零堆分配、确定性动态分块、基于 `WaitOnAddress` 的无锁 P-Core/X3D 线程池完整替换 `ParallelFor` 与等待点，并将脚本池升级为 LPT 工作窃取（`1.25 亿+` 迭代零回退）。 |
| **5 速前台自适应渲染与四大 HUD 解耦** | **局限**：5 速推演时引擎每过 1 天都强行全量重绘 D3D9 3D 地图并刷新顶部栏/警报栏/神罗条/Outliner，浪费近半主线程时间 → **修复**：默认开启 ~15 FPS 自适应渲染与四大 HUD 跳过（实测跳帧 `46%–61%`），配键鼠 `0ms` 瞬时唤醒、D3D9/铁人存档/弹窗/大厅/控制台 6 重守卫及 D3D9 状态去重。 |
| **8 线程并行压缩存档与极速读档** | **局限**：原版压缩存读档仅用老旧单线程 `zlib L6`（`~145 MB/s`），大型 Mod 存一次档就要卡死 `1.6s+` → **修复**：用 8 线程并行 `zlib-ng v2.2.4` 接管 Deflate（`850–1,392 MB/s`，快 **`5.9×–9.6×`**）与 `libdeflate v1.23` 接管 Inflate（`600–898 MB/s`），100% CRC32 兼容原版与铁人存档。 |
| **日结并行与省份热路径重构** | **局限**：`DailyTbb1`、`DailyProvTbb1/2` 与 `ProvCalc36` 每日反复重算未变省份的发展度/叛乱度/贸易权重/奇观修正并做无效字符串扩容与堆分配 → **修复**：构建 `Prov_GetDev/Unrest/TradePower` 指纹缓存、`ProvCalc36`（`S12/S15/S21/S22`）32 槽顺序锁缓存、修复 `CopyStaticModAssign` 扩容缺陷，并对日结并行循环实施零分配上下文延迟与保序省份 MTTH K-SWI。 |
| **月结 $O(N^2)$ 死国修复与 `N6/N7` 快跳** | **局限**：`MonthlySub (0x75DD80)` 等月结循环每次过月对全局含大量灭亡国家（如风云 3,500+ 死国）执行 $O(N^2)$ 冗余全扫 → **修复**：根除 `0x75DD80` 的 $O(N^2)$ 死国扫描，叠加 `N6/N7` 空循环快跳与 `RefreshKnowledge` 增量宗教/核心宣称索引，全版本每月 1 日过月耗时直降 `28%–66%`。 |
| **多维 K-SWI 位图倒排索引（13D/20D/24D）** | **局限**：引擎每天/每月逐条暴力求值数百个雇佣兵团、触发修正、阶层特权（`UpdateEstates`）、政体名称、灾难与 MTTH 事件 → **修复**：构建 Z3 形式化证明零假阴性的 AVX2 256-bit 多维 K-SWI 位图索引 + `UpdateEstates` 通用零分配快路径，单指令批量剪枝 `90%+` 不可能触发条目。 |
| **Clausewitz Semi-Join 下推 & `O(1)` Switch** | **局限**：脚本嵌套 `any_owned_province / every_country` 与多分支 `trigger_switch` 只能做全表线性扫与逐分支虚函数试错 → **修复**：自动将外层静态谓词以关系代数 Semi-Join 下推至位图索引，并将 17 类 `TriggerSwitch` 转为原生 `O(1)` 哈希/数组分发（命中率 `97.42%`）。 |
| **SimCache 9 大无锁缓存 + 120 槽 CalcMod** | **局限**：`GetRelativeStrength`、`HasMilitaryAccess`、`FortLevel`、`Winter`、`UpdateBorderDist`、`ProvCalcMod` 与 `CalcMod_Pass2` 单日重复算几十上百次且狂建临时 `CModifier` → **修复**：构建 9 大带嵌套安全版本号的无锁缓存、原地复用 `CModifier`（`ProvCalcMod` 快 **5.44×**），并以 120 槽统一调度器内联批处理十大热点槽位。 |
| **外交 AI 引擎（`AI_ForeignMinister`）加速** | **局限**：AI 外交部长每天对全局国家对反复重算 `DiploActionCond` 与 `NewDiplo`（`IsVisible`/`IsAllowed`/`AIWillDo`）且重复求值 `ROOT` 不变量 → **修复**：实现外交条件 100% 命中快路径与版本号保护的 `ROOT` 不变量记忆化，单模块削减 `AI_FM` CPU 耗时 **`-29.8%`**。 |
| **x64 JIT v3.0 整循环与 AVX2 向量化** | **局限**：重度脚本 `while` 循环、定点数算术与 `FixedSqrt` 频繁跨解释器/C++ 边界产生海量分支误预测与查表开销 → **修复**：升级 x64 JIT 支持 Whole-Loop 整循环本地码、KnownNodeAspects 折叠、`FixedSqrt` 快速迭代与运行时派发 AVX2 变量批处理，全程 W^X 双映射与 32 位饱和比特精确。 |
| **全平台老机子兼容护盾与低内存自适配** | **局限**：无 AVX2 老 CPU、Win7/Proton、`<=8 GB` 内存设备及中文双字节汉化补丁易因指令集/导入表/内存/字节拦截崩溃或乱码 → **修复**：Baseline x64 独立隔离 `CPUID + OS_XSAVE/XGETBV` 派发、零 Win8+ 静态导入、`<=8 GB` 自动低内存限流、词法非 ASCII 字节无条件原子回退。 |

### `v2.0.0` 既有核心底座
- **第三方插件兼容护盾（[`src/core/compat_shield.cpp`](src/core/compat_shield.cpp)）**：启动期自动检测第三方插件钩子，`P1` 词法采用 **0 字节 `.text` 纯虚表**挂钩并在遇到非 ASCII 字节时原地原子回退，`P3` VFS 缓存自动跳过字体与运行期动态缓存目录。
- **AVX2 词法内核、Umbra-12B `TokenMap` 与自动回收 VFS 缓存（[`src/native/parser_simd_avx2.cpp`](src/native/parser_simd_avx2.cpp)、[`src/native/parser_accel.cpp`](src/native/parser_accel.cpp)）**：运行期动态派发 32 字节/拍 AVX2 扫描，到达主菜单后自动回收启动期 VFS 目录缓存。
- **x64 JIT v2.0 + 1-Witness 事件短路（[`src/script/jit_x64.cpp`](src/script/jit_x64.cpp)、[`src/script/var_accel_events.inl`](src/script/var_accel_events.inl)）**：W^X 双映射常驻 `PAGE_EXECUTE_READ` + Granlund-Montgomery 魔数除法/取整/取模 + 冷热分离 + Mini-SSA。
- **基础设施（[`src/core/async_log.cpp`](src/core/async_log.cpp)、[`src/core/os_tune.cpp`](src/core/os_tune.cpp)、[`src/core/mod_detect.cpp`](src/core/mod_detect.cpp)）**：无锁 SPSC 异步日志、混合架构大核优先与关闭 EcoQoS、支持 ZIP 归档的自动 Mod 探测。

### 一、通用原生 C++ 引擎与启动加速层（[`src/native/rk_accel.cpp`](src/native/rk_accel.cpp)、[`src/native/parser_accel.cpp`](src/native/parser_accel.cpp)）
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

- **分级钩子引擎（[`src/core/hook_util.cpp`](src/core/hook_util.cpp)）**
  - **Paradox Bug**：若用传统内联补丁劫持数十个脚本虚函数，不仅 `.text` 改写面大，还易受指令边界与跨线程竞争影响。
  - **修复方式**：45+ 个 `CEffect`/`CTrigger` 入口全部通过 `.rdata` 原子虚表替换（`0` 字节 `.text` 修改），仅非虚函数在挂起线程并校验 `RIP` 后写入 5 字节 `E9` 近跳中继（全程 W^X `PAGE_EXECUTE_READ` 隔离）。
- **字符串驻留、`FlatTable` 变量存储与读存档直通（`FastSaveLoad`：`Read` + `FastSaveWrite`）（[`src/script/var_accel.cpp`](src/script/var_accel.cpp)）** *（v1.0.3 升级）*
  - **Paradox Bug**：原生 `CVariables` 基于堆分配的 `std::map<std::string, CFixedPoint>` 红黑树，海量变量读写、读档反序列化（`ReadMember`）与存档写出（`WriteMembers`）全部退化为堆指针跳转、红黑树平衡与字符串格式化。
  - **修复方式**：将 AST 变量名一次性驻留为 `uint16_t` 索引并映射到分块 `O(1)` `FlatTable`，为 `variable_arithmetic_trigger` 提供零堆分配栈覆盖层；**读档阶段**免红黑树直入 `FlatTable`（叠加 `P1 + P2` 高速 `gamestate` 词法/定点数解析），**存档阶段（`FastSaveWrite`）**在 `bound_cv + bound_head` 双重校验保护下跳过红黑树刷回直接有序流式写出（M&T 3.0 实测 `1,200 万` 条存档变量仅耗时 **`~185–230 ms`**，免去 `5,796+` 次整树刷回）。
- **微字节码 IR、原生 x64 JIT 与零栈帧事件触发器（[`src/script/micro_ir.h`](src/script/micro_ir.h)、[`src/script/jit_x64.cpp`](src/script/jit_x64.cpp)）** *（v1.0.3 升级）*
  - **Paradox Bug**：深层嵌套的 `if / AND / OR / NOT` 脚本 AST 与事件 `can_trigger` 检查每次都要经历密集的虚函数分发、重复 DLC 校验与作用域解析。
  - **修复方式**：将热点效果/触发器树展平为扁平 `MicroOp[]` 字节码（含德摩根短路、`AndBoolWrap` 展平、`has_dlc` 折叠、11 项事件 DLC 位掩码缓存及 5 个零栈帧原生触发器：`is_year`、`ai`、`is_at_war`、`is_subject`、SSE2 `has_global_flag`）并编译为原生 x64 机器码，严格复现 32 位饱和 `CFixedPoint` 与无分支除零语义。
- **`O(K)` 自愈稠密位图倒排索引（[`src/script/mt_custom.cpp`](src/script/mt_custom.cpp)）**
  - **Paradox Bug**：M&T 高频执行 `every_province / any_province`，每次为了筛选极少数带特定旗标的省份都要线性扫遍全图 ~5,650 省。
  - **修复方式**：通过 `CFlags::Set/Clear` 实时维护 L1 常驻的 2 KB 稠密位图，遍历时用 `_BitScanForward64` 按原版顺序直达命中省，并为单次旗标查询配备 SSE2 SIMD 加速。
- **严屏障修正合并与微软 `mimalloc v2.1.9`（[`src/script/var_accel.cpp`](src/script/var_accel.cpp)、[`src/core/slab_alloc.cpp`](src/core/slab_alloc.cpp)）**
  - **Paradox Bug**：批量脚本增删修正会反复触发级联 `RecalcEstateModifiers` / `CountryCalcMod` 重算，同时高频脚本分配严重争抢 Windows CRT 堆锁。
  - **修复方式**：在严格读写屏障保护下合并冗余修正/阶层重算，并通过 IAT 将 `eu4.exe` 的 4 个堆入口无锁路由至微软 `mimalloc v2.1.9`，配合 `ntdll!Rtl*Heap` 护盾安全隔离跨 DLL 释放。

---

## 安装与使用

### 环境要求
- **Europa Universalis IV Steam `1.37.5.0 Inca` 或 GOG `1.37.5.2 (86512)`（Windows x64 / Steam Proton）**。若加载于未知小版本，内置通用动态特征引擎（Dynamic SigEngine）会自动尝试无硬编码动态解析并按能力位优雅降级；若核心校验未通过则安全退出、不修改任何内存。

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

需要 Windows x64 环境、**Visual Studio 2019 / 2022 / 2026 C++ 工具链（MSVC x64 + MASM `ml64`）** 与 **CMake**（`build.bat` 自动优先使用 `Ninja`，未安装时自动回退至 `NMake Makefiles`）：

```bat
cd src
build.bat
```

`build.bat` 通过 `vswhere.exe` 自动定位本机 Visual Studio，编译静态依赖（`mimalloc v2.1.9`、`zlib-ng v2.2.4`、`libdeflate v1.23`），以 Baseline x86-64（仅 2 个运行时 CPUID 门控的 SIMD 内核启用 `/arch:AVX2`）+ `/O2 /W4`（零警告）构建 `src\build\eu4_perf_accel.dll`、`src\build\version.dll` 与离线自测程序 `src\build\test_offline.exe`。

运行离线验证套件：
```bat
src\build\test_offline.exe "C:\Path\To\Europa Universalis IV\eu4.exe"
```
`eu4.exe` 路径参数可选；未提供时（例如 CI 环境中）自动跳过 PE 字节码校验，其余定点数、x64 JIT、16 线程 `mimalloc` 压测、钩子引擎及 `version.dll` 17 导出代理测试照常执行。

---

## 正确性与安全性验证

- **实机影子比对（`verify_rk = 1`，累计超 `11 亿` 次实时校验 → `0` 误差）**：
  - **`v3.0.0` M&T 3.0 跨年全量复验（770 天 + 233.67 MB 存读档）**：单次实机校验 **`>11 亿` 次**（触发器 `6.388 亿`、词法 `3.271 亿`、`N3` `4,860 万`、`RK` `4,630 万`、`N5` `2,230 万`、`SimCache` + `CalcMod` 影子校验全开、`ZipAccel` CRC `0xD1A9049B` 精确一致、`ThreadPoolAccel` `1.043 亿` 迭代零回退）→ **`0` 误差**；
  - **`P1–P4` / `A1` / `N1–N5` / `CVariables` 全模块历史累计**：词法 `1.19 亿+`、VFS `180 万+`、视野 `6,769 万+`、月结外交 `5.5 亿+`、国家修正全结构体 `76,049` 次与 `1,191 万` 变量 `FastSaveWrite` 核验均 **`0` 误差**。
- **多年同档双存档全量审计（原版关 vs 加速开）**：在 **M&T 3.0**（覆盖多轮 1月2日/2月1日年度结算，5,657 省份 / 1,324 国家 / 1,203 万条变量，核验 `Class_Total`、`SF_Total`、`Class_Wealth`、`Land_Travel`、通信效率 CE 与产业/基建全指标，且纯原版 EU4 干净加载 `ZipAccel` 压缩档）与 **安本纳尔**（7,038 省份 / 1,869 国家，税产人/阶层/特权与视野传播全核验）上完成完整审计，零隐藏逻辑 Bug。
- **离线验证与形式化门禁（Steam + GOG 双平台 4 项全绿）**：
  - `test_offline.exe`（Steam & GOG 双平台全 PASS）：校验全部 **`196`** 个内联入口、**`11`** 处中段补丁、**`61`** 个纯虚表槽位、**`687/687`** 动态特征引擎符号 + **`11/11`** `OFF_Idler` + 故障注入降级（冷扫 `~30ms` / 热缓存 `~0.2ms`）、`108,028` 项 JIT 机器码、AVX2 护栏页与 CRLF 跨块 fuzz、50 万次定点数 fuzz、8 线程 `zlib-ng`/`libdeflate` 往返校验、`version.dll` 17 项导出及 16 线程 `mimalloc` 压测；
  - `tools/audit_hook_boundaries.py`（Capstone x64 反汇编校验 Steam & GOG 双平台全部 **`199/199`** 钩子边界零截断、零 RIP 相对/分支隐患）；
  - `tools/verify_formal_z3.py`（Z3 SMT `QF_BV` **8/8 PROVED** 数学形式化证明定点数算术与 256-bit K-SWI 位掩码零假阴性）。
- **安全退出处理**：`DllMain(DLL_PROCESS_DETACH)` 区分进程终止（`lpvReserved != nullptr`）与动态卸载，在进程退出阶段仅执行日志落盘，不挂起或恢复退出中的线程。

---

## 说明与协议

- 本项目面向单人游戏性能优化；联机场景请事先征得房主及其他玩家同意。
- 本项目基于 [MIT License](LICENSE) 开源；内嵌的第三方开源库遵循各自原许可协议：
  - [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE)（MIT License）
  - [zlib-ng v2.2.4](src/third_party/zlib-ng/LICENSE.md)（zlib License）
  - [libdeflate v1.23](src/third_party/libdeflate/COPYING)（MIT License）
