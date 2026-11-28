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
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `578.6s → 330.2s` | **1.75×**（`-42.9%`） | **1.76×**（`-43.1%`） | **1 月 2 日**：`17.1s → 5.0s`（**3.41×**）<br>**2 月 1 日峰值**：`20.0s → 2.2s`（**9.04×**） |
| **安本纳尔 (Anbennar)** | `universal` | `321.6s → 286.9s` | **1.12×**（`-10.8%`） | **1.39×**（`-28.3%`） | 平常日 **1.10×**；每月 2 日提速在 5 年内由 `1.37×` 升至 `1.45×` |
| **伏尔泰的噩梦 (Voltaire)** | `universal` | `307.8s → 275.7s` | **1.12×**（`-10.4%`） | **1.39×**（`-28.2%`） | 平常日与月度结算耗时均稳定降低 |
| **EU4 原版 (Vanilla 1.37.5)** | `universal` | `154.3s → 137.9s` | **1.12×**（`-10.6%`） | **1.39×**（`-28.2%`） | 仅补丁 `91` 字节 `.text`，稳定提速 |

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
4. 其余情况（原版、安本纳尔、伏尔泰的噩梦等）自动切换为纯净原生加速模式（`fast_variables = 0`），不挂载脚本钩子、不分配额外变量缓存，全进程仅修补 `91` 字节 `.text`。

如需手动指定策略，可在 `eu4_perf_accel.ini` 中将 `profile` 设为 `universal`、`mt30` 或 `custom`。

---

## 核心技术实现

### 一、通用原生 C++ 引擎加速层（[`src/rk_accel.cpp`](src/rk_accel.cpp)）

对所有 Mod 及原版 EU4 生效，针对经 RDTSC 低开销采样定位出的三类原生算法瓶颈进行重构：

#### 1. `CCountry::RefreshKnowledge`（`0x93FE30`）：$O(N^2 \cdot P) \to O(P_{\text{own}})$ 与外层快路径
每月 2 日的周期性卡顿主要由该函数引发。它对每个活跃国家 `this` 遍历全部其他活跃国家 `other`，更新外交状态及 4 个基于省份计算的标志位（`rel[+0x45]` 的第 2、3、4、6 位：宣称、核心、同宗教组及 `BordersCountryOrSubject` 接壤关系）。

- **内层省份遍历（`0x941DC7..0x941FD7`）**：原版针对每一对 `(this, other)` 遍历 `other` 名下全部省份，形成 $O(N^2 \cdot P_{\text{other}})$ 的离散指针访问（每个 `CProvince` 约 `11.5 KB`），造成严重的 L3 缓存未命中。
  - **实现方案**：开局构建一次静态 CSR 反向邻接图（安本纳尔共 `39,072` 条非荒地有向边）及殖民区映射桶；维护每国 64 位宗教组位图，仅在省份易主或宗教变更时通过 3 个 16 字节、ABI 不变的尾跳脏标桩（`0xA00270` / `0xA23D70` / `0xA15C60`）置脏。进入 `RefreshKnowledge(this)` 时，顺着本国核心链表（`+0x1378`）、宣称链表（`+0x1390`）及 `{本国} ∪ 符合条件直属附庸` 的反向邻接省，以 $O(P_{\text{own}})$ 一次性预计算全部目标国的 4 个标志位，并在 `0x941DC7` 通过 5 字节近跳桩查表解包后跳转至 `0x941FD7`。
- **外层关系遍历（`0x94152D..0x941FD7`）**：内层优化后，外层约 5,000 万次迭代仍每年耗时约 `5.5s`——即便两国无任何外交联系，原版仍线性扫描 `this` 的 12 张外交列表（`+0x1560`、`+0x1578`、`+0x1590`、`+0x15B8`、`+0x1608`、`+0x1668`、`+0x1720`、`+0x1738`、`+0x17A0` 及 `m_pData` 的 `+0x128/+0x1A0/+0x1B8`）、调用 9 个辅助函数并访问 TLS 与日期除法。
  - **实现方案**：由于这 12 张列表通常合计仅包含 3~15 个国家，`PrepareRkBits` 顺带为其中涉及的国家标记 Bit 7（`0x80`），并将两项循环不变量（`0x2C6370(this)` 与 `this->0x1948->vfunc_40()`）提到循环外计算一次。`0x94152D` 处的汇编快路径检测到 Bit 7 为 0 且单条关系处于默认状态（好感 `< 100`、无特殊标志、无停战等）时，仅执行实际产生状态变更的两条写指令（`mov word [r13+0x1C], 0` 与 `and byte [r13+0x45], 0x5F`）并写入 4 个预计算位后直接跳至 `0x941FD7`；其余国家对保持回落至原版分支。实测 `97.7%` 的国家对可安全走快路径。

#### 2. `CAIStrategy::CalcProvinceValue`（`0x187AD0 → 0x187C00`）：94.8% 前置过滤与和谐宗教 $O(1)$ 查表
该函数在安本纳尔 426 天采样中占总耗时约 `10%`（`4.79s`）。

- **瓶颈分析**：`0x187AD0` 每次通过 TBB `parallel_for`（`0x191F30`）对全局 `m_AllProvinces`（约 7,000 个省份，包含海域、湖泊、荒地、未殖民地及未探索省份）逐一调用 `8.8 KB` 的 `0x187C00`。安本纳尔 5 年内累计调用 `109,674,659` 次，其中仅 `95,307` 次（`0.087%`）返回正值。此外，和谐宗教分支（`0x188C80`）在评估单个省份时内部再次遍历全球所有省份统计外国同宗教省数，形成 $O(P^2)$ 复杂度。
- **实现方案**：
  1. 开局缓存静态陆地省份表（`prov->continent != 0`）；
  2. 在进入省份循环前先执行国家级全零早退判定（`0x187CC4..0x187D4B`）；
  3. 过滤自持省、未探索省（`prov + 0x5E0` 位图）及未殖民/荒地省（实时检查 `map_data[+0x228] & 0x08`，确保殖民完成后立即可见），将 `0x187C00` 调用量由 `1.097 亿` 降至 `568 万`（`-94.8%`）；
  4. 过滤后候选省数量 `< 128` 时按升序直接单线程执行，省去 TBB 调度与排序开销；`>= 128` 时仅将紧凑候选列表交由原版 `0x191F30` 并行评估并映射回原索引；
  5. 在 `0x188C3B` 替换和谐宗教的 $O(P)$ 统计循环为 $O(1)$ 查表（全球同宗教省数减去本国拥有数）。

#### 3. 高频无副作用函数的叶子快路径（年省 1.24 亿次调用）
针对 4 个高频空转的关系函数，采用 15~74 字节、无栈帧建立、不破坏非易失寄存器的纯叶子快路径：
- **`CRelation::UpdateTruce`（`0xA675B0`）**：40 字节桩，在无停战标志且停战日期未激活/未到期时直接返回。
- **`0xA758C0`**（5,000 万+ 次）：原版先查询 TLS `gs:[0x58]`、解引用全局管理器并遍历链表，末尾才检测 `[rdi+0x25] == 0` 返回 `false`；15 字节桩在入口直接判断 `[rcx+0x25] == 0` 返回 `0`。
- **`CRelation::UndiscoveredMonthlyUpdate`（`0xA6BCF0`）**（2,690 万次）：28 字节桩先检查哈希表 `_Mysize (+0x340) == 0`，为空时跳过 FNV-1a 哈希与桶链访存。
- **`0x35A470`**（4,740 万次，位于 `RefreshKnowledge` 尾部）：对非自身、无附庸且对方无宗主国的常规国家对，74 字节桩直接返回 `false`。

---

### 二、M&T 3.0 脚本引擎、x64 JIT、位图索引与内存池层（`mt30` 模式）

M&T 3.0 借助 EU4 脚本系统构建了完整的人口、阶级与经济模拟，每年 1 月 2 日与 2 月 1 日的耗时集中于红黑树变量表、全图省份循环、修正级联重算与 Windows 堆锁竞争。

#### 1. 分级钩子机制（[`src/hook_util.cpp`](src/hook_util.cpp)）
- **原子虚表替换（`0` 字节 `.text` 修改）**：45 个 `CEffect::Execute` 与 `CTrigger::Evaluate` 热点入口全部通过 `InterlockedExchangePointer` 原子替换 `.rdata` 虚表槽位。
- **5 字节近跳中继**：仅对非虚函数与直接调用函数在 `±1.75 GB` 邻近地址池分配中继并写入 `E9 rel32` 跳转，安装前挂起工作线程并校验各线程 `RIP` 不落在补丁区间内。

#### 2. 字符串驻留与 `FlatTable` 变量存储（[`src/var_accel.cpp`](src/var_accel.cpp)）
- 原版 `CVariables` 底层为 `std::map<std::string, CFixedPoint>` 红黑树，每次读写变量均需遍历堆节点并进行字符串比较。
- 本层将脚本 AST 中的变量名一次性驻留为 `uint16_t` 索引，为省份/国家维护按需导入的分块 `FlatTable`（每块 512 个 `int32_t` 及存在/脏标记位图），读写降为 $O(1)$ 数组访问；在存档、本地化取值（单变量按需同步 `[This.<var>.GetValue]`）及原生 C++ 写入口边界按脏位刷回原生表。
- `variable_arithmetic_trigger` 改用栈上零堆分配的局部变量覆盖层，避免频繁创建和销毁临时 `CVariables`。

#### 3. 微字节码 IR 与原生 x64 JIT（[`src/micro_ir.h`](src/micro_ir.h)、[`src/jit_x64.cpp`](src/jit_x64.cpp)）
- 热点 `CCompoundEffect` 与 `CIfEffect`（`if / else_if / else`）先降级为扁平 `MicroOp[]` 字节码，达到执行阈值后由内置 x64 汇编器编译为原生机器码。
- JIT 维护 `VarChunk*` 寄存器缓存（`r10`/`r11`），将同一作用域下的连续变量运算折叠为 1~3 条机器指令，并严格复现 EU4 `CFixedPoint`（`int32_t * 1000`）的 32 位饱和溢出及无分支除零语义（`rhs == 0 → rhs = 1`）。
- 嵌套 `AND / OR / NOT` 触发器树（含 `CScopeSwitchTrigger` 与 `has_dlc` 会话常量折叠）经德摩根律短路展平后编译为原生 x64 触发器函数。

#### 4. $O(K)$ 自愈稠密位图倒排索引（[`src/mt_custom.cpp`](src/mt_custom.cpp)）
- 针对 M&T 中高频出现的 `every_province = { limit = { has_province_flag = ... } ... }` 与 `any_province`，为热点 `flag_id` 懒构建按 `all_provs` 索引的 **2 KB（L1 缓存常驻）**稠密位图，并挂钩 `CFlags::SetFlag`（`0x7371F0`）与 `CFlags::ClearFlag`（`0x7372F0`）实时维护。
- 遍历时通过 `_BitScanForward64` 仅访问置位省份，严格保持原版遍历顺序，支持循环体内标志位自修改、定时标志过期自愈，并实时校验 `(info[0x228] & 8)` 以覆盖动态殖民省份。
- 普通 `has_province_flag` / `has_country_flag` 同步配备 SSE2 单周期 8 标志扫描与热点位图提升。

#### 5. 严屏障修正合并与微软 `mimalloc v2.1.9`（[`src/var_accel.cpp`](src/var_accel.cpp)、[`src/slab_alloc.cpp`](src/slab_alloc.cpp)）
- **修正重算合并**：在脚本批量增删省份/国家修正或连续触发 `RecalcEstateModifiers`（`0x720620`）时延迟合并重复重算，遇到任何可能读取修正状态的屏障效果或触发器时立即刷出，维持严格的写后读一致性。
- **IAT 替换 `mimalloc` 与 `ntdll` 跨模块释放保护**：在逐一校验导入表目标属于 `KERNEL32`/`ntdll` 后，仅替换 `eu4.exe` IAT 中的 4 个堆函数槽位接入 **Microsoft mimalloc v2.1.9**（不修改 `eu4.exe` `.text`）；同时在 `ntdll!RtlFreeHeap/RtlReAllocateHeap/RtlSizeHeap` 部署带指令解码校验的释放拦截层，通过无锁 `mi_is_in_heap_region()`（~2 ns）正确路由跨 DLL 及 Steam 覆盖层的内存释放，避免 `0xC0000374` 堆异常。

---

## 安装与使用

### 环境要求
- **Europa Universalis IV `1.37.5.0 Inca`（Steam Windows x64）**。若加载于其他版本，启动时的指令头 / 虚表 / IAT 校验将自动中止并安全退出，不修改任何内存。

### 部署步骤
1. 从最新 [GitHub Releases](https://github.com/nsYW/EU4-Perf-Accelerator/releases) 下载 `EU4-Perf-Accelerator-win64.zip`（或从 [`release/`](release/) 获取文件）。
2. 按你的游戏环境二选一解压至 `<EU4 游戏根目录>`（含 `eu4.exe` 的目录）：
   - **未装过插件引导器（纯英文原版 / 根目录无 `version.dll`）**：将压缩包内的 `version.dll` 与 `plugins\` 文件夹一起解压到 `<EU4 游戏根目录>`。内置的 `version.dll` 为极简开源透明代理加载器（源码见 [`src/loader/`](src/loader/)），仅将系统 `System32\version.dll` 的 17 个接口无损转发，且仅在宿主为 `eu4.exe` 时加载 `plugins\*.dll`，开箱即用。
   - **已装双字节汉化补丁（根目录已有 `version.dll`）**：**保留原有 `version.dll` 不要覆盖**，仅将 `plugins\eu4_perf_accel.dll` 和 `plugins\eu4_perf_accel.ini` 复制进 `<EU4 游戏根目录>\plugins\` 即可。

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

- **实机影子比对**：
  - `RefreshKnowledge`：安本纳尔实机逐位校验 **`46,708,565`** 对国家，误差数 **`0`**；
  - `AI CalcProvinceValue`：安本纳尔实机校验 **`3,638,253`** 次过滤省份（据此定位到动态殖民标志 `map_data[+0x228] & 0x08` 并改为实时读取）；
  - `CVariables` 与 x64 JIT：通过 200+ 组溢出、饱和及除零边界单测，并在实机双轨 `mode = verify` 验证中保持 **`0`** 误差。
- **离线验证套件（`test_offline.exe`）**：覆盖全部 `35` 个内联入口字节、`4` 处中段补丁点、`45` 个虚表槽位、`ntdll` 保护层指令解码、`version.dll` 全部 17 项导出及 `GetFileVersionInfoSizeW` 实时转发验证，以及 16 线程 80 万次 `mimalloc` 并发压力测试。
- **安全退出处理**：`DllMain(DLL_PROCESS_DETACH)` 区分进程终止（`lpvReserved != nullptr`）与动态卸载，在进程退出阶段仅执行日志落盘，不挂起或恢复退出中的线程。

---

## 说明与协议

- 本项目面向单人游戏性能优化；联机场景请事先征得房主及其他玩家同意。
- 本项目基于 [MIT License](LICENSE) 开源；内嵌的 [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) 同样遵循 MIT 协议。
