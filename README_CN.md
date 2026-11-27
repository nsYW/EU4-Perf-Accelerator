# EU4 性能加速插件 (`1.37.5.0 Inca` x64)

[English](README.md) | **简体中文**

[![在线编译状态](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml/badge.svg)](https://github.com/nsYW/EU4-Perf-Accelerator/actions/workflows/build.yml)
[![支持版本](https://img.shields.io/badge/EU4-1.37.5.0%20Inca%20x64-blue)](#安装与使用)
[![结果精度](https://img.shields.io/badge/计算精度-100%25%20比特精确-brightgreen)](#正确性与安全性验证)
[![开源协议](https://img.shields.io/badge/License-MIT-yellow)](LICENSE)

如果你玩过 **M&T 3.0（MEIOU & Taxes）**，一定体会过每年 1 月 2 日和 2 月 1 日屏幕直接冻住十几二十秒的绝望；就算玩 **安本纳尔（Anbennar）**、**伏尔泰的噩梦** 或 **原版 EU4**，到了中后期每月 2 号那一下明显的卡顿也很难忽视。

这个项目是给 **《欧陆风云 4》1.37.5.0（Steam Windows x64）** 写的一个原生 C++ DLL 性能插件。核心原则就一条：**不改任何 Mod 的 `.txt` 脚本、不跳天、不削弱 AI、不破坏存档和联机校验码**，纯靠逆向找到 Clausewitz 引擎和脚本解释器里实打实的算法瓶颈，在保持 100% 比特精确的前提下把无用功干掉。

---

## 实测性能对比

以下数据全部在同一台机器、5 速下录制，在 `CGameState::DailyUpdate` 入口用高精度计时器（`QueryPerformanceCounter`）逐天记录原版无加速 vs v11.0 加速版耗时：

| 版本 / Mod | 推荐预设 | 10 年总耗时 | 整体提速 | 每月 2 日卡顿 | 重点改善项 |
|---|---|---:|---:|---:|---|
| **M&T 3.0 (MEIOU & Taxes)** | `mt30` | `578.6s → 330.2s` | **1.75×**（`-42.9%`） | **1.76×**（`-43.1%`） | **1月2日**：`17.1s → 5.0s`（**3.41×**）<br>**2月1日峰值**：`20.0s → 2.2s`（**9.04×**） |
| **安本纳尔 (Anbennar)** | `universal` | `321.6s → 286.9s` | **1.12×**（`-10.8%`） | **1.39×**（`-28.3%`） | 平常日 **1.10×**；每月 2 日提速 5 年内从 `1.37×` 涨到 `1.45×` |
| **伏尔泰的噩梦 (Voltaire)** | `universal` | `307.8s → 275.7s` | **1.12×**（`-10.4%`） | **1.39×**（`-28.2%`） | 每日与月度卡顿均稳定下降 |
| **EU4 原版 (Vanilla 1.37.5)** | `universal` | `154.3s → 137.9s` | **1.12×**（`-10.6%`） | **1.39×**（`-28.2%`） | 仅补丁 91 字节 `.text`，零副作用稳定提速 |

<details>
<summary>测试口径与数据说明</summary>

- **M&T 3.0**：完整 10 年（`3,710` 天）原版与加速版实机对照（仅脚本/JIT/mimalloc 层实测 `578.6s → 359.4s` / `1.61×`，叠加 v11.0 原生 C++ 层后达 `330.2s` / `1.75×`）。
- **安本纳尔**：完整 5.17 年（`1,887` 天，`1444-11-12` 至 `1450-01-12`）v11.0 实机对照直接测得（`159.36s → 142.11s`，**1.121×**，直省 `17.25s`；每月 2 日 `465.1ms → 333.9ms` = **1.393×**；平常日 `52.3ms → 47.4ms` = **1.104×**）。10 年曲线前 5.17 年为直接实测值，后 5 年按三类日期（月初/2日/平常日）的实测比例映射到 10 年原版基线（`3,712` 天）。
- **伏尔泰的噩梦 & 原版 EU4**：10 年原版基线均为实机完整录制（各 `3,700+` 天），加速曲线按 v11.0 原生层实测的同类日期加速比映射。

</details>

### 四大版本对比总览与 10 年走势

![四大版本性能总览](docs/charts/zh/04_four_mods_summary_bars.png)

![四大版本 10 年单日耗时曲线](docs/charts/zh/03_four_mods_10yr_curves.png)

### M&T 3.0 年度卡顿削峰与 10 年累计节省（实测）

![M&T 1月2日与2月1日峰值削峰](docs/charts/zh/01_mt_jan2_feb1_10yr.png)

![M&T 10年累计节省时间](docs/charts/zh/02_mt_10yr_avg_curve.png)

---

## 全自动智能感知（`profile = auto`，装完即忘）

最早我们把 M&T 的整套脚本 JIT 和内存池直接往安本纳尔和原版上套，结果踩了个很真实的坑：**对于不是靠海量脚本变量驱动的 Mod，拦截 `CVariables` 和触发器带来的额外钩子开销，反而会吃掉那点微小的脚本收益。**

用低开销 RDTSC 探针给安本纳尔做了三轮深度剖析后，真相一目了然——原版和安本纳尔 90% 以上的 CPU 时间都耗在 **EU4 原生 C++ 引擎**里（外交关系刷新、AI 省份价值评估、月度未探索关系更新），而不是脚本运算。

但让玩家每次切 Mod 都手动改 `.ini` 显然太蠢了。所以 **v11.0 默认采用 `profile = auto` 智能感知模式**（[`src/mod_detect.cpp`](src/mod_detect.cpp)），在游戏启动瞬间（耗时 `< 2 ms`，打任何钩子之前）自动完成判定：
1. 自动定位 EU4 用户目录（优先读取游戏目录下的 `userdir.txt`，否则自动获取 Windows 文档目录），解析 Paradox 启动器写入的 `dlc_load.json` 以及命令行 `-mod=` 参数；
2. 对当前启用的每个 `.mod` 描述文件，用纯元数据扫描（`FindFirstFileW`，完全不读文件内容）统计 `<mod>\common\scripted_effects\*.txt` 的文件数与总大小；
3. 一旦检测到 **M&T 核心架构**（`SYS-*.txt` / `00_MEIOU*` 核心脚本 `>= 10` 个）或**任意超重度脚本大改 Mod**（`scripted_effects >= 12 MB`；对比参考：M&T 3.0 为 `159` 文件 / `18.0 MB` + `97` 个 `SYS-*`，安本纳尔为 `6.9 MB` / `0` 个 `SYS-*`，伏尔泰仅 `0.8 MB`），自动开启**三层满血加速**；
4. 否则（原版、安本纳尔、伏尔泰的噩梦、战前等）自动切换为**纯净原生加速模式**（`fast_variables = 0`）——零脚本钩子过路费、零冗余缓存内存，整个 `eu4.exe` 只动 **91 字节 `.text`**。

进阶用户也随时可以在 `eu4_perf_accel.ini` 里把 `profile` 手动锁定为 `universal`、`mt30` 或 `custom`。

---

## 核心技术细节

### 一、通用原生 C++ 引擎加速层（[`src/rk_accel.cpp`](src/rk_accel.cpp)）

这部分对**所有 Mod 和原版 EU4 全部有效**，解决的都是 Paradox 引擎底层写出来的真实复杂度问题：

#### 1. `CCountry::RefreshKnowledge`（`0x93FE30`）——从 $O(N^2 \cdot P)$ 降到 $O(P_{\text{own}})$ + 外层陌生国家快跳
每月 2 日那一下固定卡顿，头号元凶就是这个函数。它会对每个活跃国家 `this`（安本纳尔约 800 个）遍历所有其他国家 `other`（也是 ~800 个），刷新彼此的外交状态以及 4 个和省份相关的标志位（`rel[+0x45]` 的第 2、3、4、6 位：宣称、核心、同宗教组、`BordersCountryOrSubject` 接壤）。

- **内层循环的 $O(N^2 \cdot P)$ 问题（`0x941DC7..0x941FD7`）**：原版对每一对 `(this, other)` 都要把 `other` 名下所有省份扫一遍，导致每刷一轮都要在每个占 11.5 KB 的 `CProvince` 对象之间疯狂跳指针、把 L3 缓存彻底打穿。
  - **我们的做法**：开局建一次静态 CSR **反向邻接图**（安本纳尔共 `39,072` 条非荒地有向边）和托尔德西里亚斯殖民区桶；维护一份每国 64 位**宗教组位图**，仅在省份换主人或换宗教时通过 3 个 16 字节、零寄存器/栈破坏的尾跳脏标桩（`0xA00270` / `0xA23D70` / `0xA15C60`）置脏。进入 `RefreshKnowledge(this)` 时，顺着本国自己的核心链表（`+0x1378`）、宣称链表（`+0x1390`）以及 `{本国} ∪ 符合条件直属附庸` 的反向邻接省，只花 $O(P_{\text{own}})$ 就算出全部国家的 4 个标志位。在 `0x941DC7` 打一个 5 字节近跳桩，查表拆位后直接跳到 `0x941FD7`。
- **外层 800×800 循环的“白跑”问题（`0x94152D..0x941FD7`）**：砍完内层之后，剖析发现外层 5,000 万次迭代居然还吃着每年 ~5.5 秒——因为就算两个国家隔着半个地球毫无瓜葛，原版也要逐一线性扫描本国 **12 张外交小表**（`+0x1560`、`+0x1578`、`+0x1590`、`+0x15B8`、`+0x1608`、`+0x1668`、`+0x1720`、`+0x1738`、`+0x17A0` 及 `m_pData` 的 `+0x128/+0x1A0/+0x1B8`）、调 9 个函数、读 TLS（`gs:[0x58]`）、做 `CDate::GetYear` 除法。
  - **我们的做法**：那 12 张小表加起来通常只有 3~15 个国家，我们在 `PrepareRkBits` 里顺手给这些国家打上 Bit 7（`0x80`），并把两个循环不变量（`0x2C6370(this)` 和 `this->0x1948->vfunc_40()`）提到循环外只算一次。在 `0x94152D` 放一段纯汇编内联快跳桩：只要 Bit 7 为 0 且关系本身无特殊状态（好感 `< 100`、无标志位、无停战、无 `rel[0x25]` 等），**97.7%** 的国家对只执行真正有副作用的那 2 条写指令（`mov word [r13+0x1C], 0` 和 `and byte [r13+0x45], 0x5F`），填好 4 个位直接跳到 `0x941FD7`；只要有任何真实外交关系就无缝回落走原版代码。

#### 2. `CAIStrategy::CalcProvinceValue`（`0x187AD0 → 0x187C00`）——砍掉 94.8% 废算 + 和谐宗教 $O(1)$
这是第三轮 CT 扫描挖出的最大单点黑洞：仅安本纳尔 426 天就吃掉 **4.79 秒（占整局 ~10%）**。

- **原版有多离谱**：每次 AI 评估想打/想占哪些省，`0x187AD0` 都用 TBB `parallel_for`（`0x191F30`）对**全球全部 ~7,000 个省份**（包括海洋、湖泊、荒地、未殖民地和黑雾未探索省）调用一遍 8.8 KB 的 `0x187C00`。安本纳尔 5 年一共调了 **109,674,659 次**，真正返回值 `> 0` 的只有 **95,307 次（`0.087%`）**，**`99.91%` 算完直接扔掉**！更离谱的是，儒教/和谐类宗教国家在 `0x188C80` 里，每评估 1 个省还要顺带重扫一遍全球 7,000 个省统计外国同宗教省数（$O(P^2)$ 灾难）。
- **我们的做法**：
  1. 开局缓存静态陆地省表（`prov->continent != 0`）；
  2. 先做国家级全零早退（`0x187CC4..0x187D4B`）；
  3. 前置过滤掉自持省、未探索省（`prov + 0x5E0` 位图）以及未殖民/荒地省（**实时**检查 `map_data[+0x228] & 0x08`——影子校验抓出这个位会在殖民落地时动态翻转，绝不静态缓存），直接把调用量从 **1.097 亿砍到 568 万（`-94.8%`）**；
  4. 剩余候选省 `< 128` 时直接按升序单线程跑完（天然有序，连 TBB 调度和排序开销一起省掉）；`>= 128` 时只把过滤后的小数组交给原版 `0x191F30` 并重映射下标；
  5. 在 `0x188C3B` 补丁一段短桩，把和谐宗教的 $O(P)$ 全图扫描变成 $O(1)$ 查表（全球宗教省数减本国拥有数）。

#### 3. 1.24 亿次调用的纯叶子无栈快路径
针对 4 个高频空转的关系函数，手写 15~74 字节、不建栈帧、不保存非易失寄存器的纯叶子快路径：
- **`CRelation::UpdateTruce`（`0xA675B0`）**：40B 桩，无停战标志且停战日期未到期/未激活直接 `ret`。
- **`0xA758C0`**（5,000 万+次）：原版先查 TLS `gs:[0x58]`、读全局指针、遍历链表，**最后才判断 `[rdi+0x25] == 0` 返回 false**；15B 桩在入口直接测 `[rcx+0x25] == 0` 秒返 0。
- **`CRelation::UndiscoveredMonthlyUpdate`（`0xA6BCF0`）**（2,690 万次）：28B 桩先测哈希表 `_Mysize (+0x340) == 0` 直接返回，省掉 FNV-1a 哈希与桶链访存。
- **`0x35A470`**（4,740 万次，位于 `RefreshKnowledge` 尾部）：对非自身、无附庸、无宗主国的普通国家对，74B 桩直接返回 `false`。

---

### 二、M&T 3.0 重脚本 / x64 JIT / 位图索引 / 内存池层（`mt30` 预设）

M&T 3.0 相当于用 EU4 的脚本语言写了一套完整的人口、阶级与宏观经济模拟器。1 月 2 日和 2 月 1 日的十几秒卡死，90% 都来自脚本变量红黑树、全图省份循环、修正级联重算和 Windows 堆锁竞争。

#### 1. 极简无感钩子引擎（[`src/hook_util.cpp`](src/hook_util.cpp)）
- 优先使用 **Pure Atomic VTable 钩子**（通过 `InterlockedExchangePointer` 原子替换 `.rdata` 虚表槽位，`.text` 代码段修改为 **0 字节**），覆盖 45 个 `CEffect::Execute` / `CTrigger::Evaluate` 热点入口；
- 非虚函数/直接调用函数则从 `±1.75 GB` 邻近内存池分配中继，仅打 **5 字节 `E9 rel32` 近跳**，并在打补丁瞬间挂起其他线程并检查 `RIP` 不落在补丁区间内。

#### 2. 字符串驻留 + `FlatTable` 变量平铺表（[`src/var_accel.cpp`](src/var_accel.cpp)）
- 原版 `CVariables` 底层是 `std::map<std::string, CFixedPoint>` 红黑树，每次读写变量都要沿着堆节点做字符串比较。
- 我们把脚本 AST 里的变量名字符串一次性驻留成 `uint16_t` 编号，每个省份/国家背后挂一张按需导入的分块 `FlatTable`（每块 512 个 `int32_t` + 存在/脏标记位图），读写从红黑树指针追踪降为 $O(1)$ 数组索引；仅在存档、UI 本地化取值（单变量精准同步 `[This.<var>.GetValue]`）和原生 C++ 写入边界按脏位刷回原生表。
- `variable_arithmetic_trigger` 改用零堆分配的栈上局部变量覆盖层，不再频繁 `new/delete` 临时变量表。

#### 3. 微字节码 IR + 分层原生 x64 Effect & Trigger JIT（[`src/micro_ir.h`](src/micro_ir.h)、[`src/jit_x64.cpp`](src/jit_x64.cpp)）
- 热点 `CCompoundEffect`、`CIfEffect`（`if / else_if / else` 链）先降级为扁平 `MicroOp[]` 字节码，达到热度阈值后由内置 x64 汇编器直接编译成原生机器码。
- JIT 内置 **`VarChunk*` 寄存器缓存**（`r10`/`r11`），同一省份连续多条变量运算直接折叠成 1~3 条机器指令，并 100% 还原 EU4 `CFixedPoint`（`int32_t * 1000`）的饱和溢出与无分支除零（`rhs == 0 → rhs = 1`）语义。
- 嵌套 `AND / OR / NOT` 触发器（含 `CScopeSwitchTrigger` 与 `has_dlc` 常量折叠）通过德摩根律短路展平并直接编译成原生 x64 触发器函数。

#### 4. $O(K)$ 自愈稠密位图倒排索引（[`src/mt_custom.cpp`](src/mt_custom.cpp)）
- M&T 大量使用 `every_province = { limit = { has_province_flag = ... } ... }` 和 `any_province`，原版每次都要扫遍 4,000+ 个省份只为了找几十个带标记的省。
- 我们为热点 `flag_id` 懒构建一张仅 **2 KB（常驻 L1 缓存）**的稠密位图，挂钩 `CFlags::SetFlag`（`0x7371F0`）和 `CFlags::ClearFlag`（`0x7372F0`）实时维护，循环时用 `_BitScanForward64` 只访问置位省份，严格保持原版遍历顺序，支持循环体内实时自修改和定时标志过期自愈，并实时校验 `(info[0x228] & 8)` 防止漏掉新殖民省份。
- 普通 `has_province_flag` / `has_country_flag` 也配有 SSE2 单周期 8 标志 SIMD 扫描与热点位图提升。

#### 5. 严屏障阶层/修正批处理合并 + 微软 `mimalloc v2.1.9`（[`src/var_accel.cpp`](src/var_accel.cpp)、[`src/slab_alloc.cpp`](src/slab_alloc.cpp)）
- **修正重算合并**：M&T 脚本块里常常连续加减几十个省份/国家修正或反复触发 `RecalcEstateModifiers`（`0x720620`）。我们在批次作用域内合并重复重算，一旦遇到任何可能读取修正值的屏障效果/触发器立即刷出，保证写后读 100% 一致。
- **零 `.text` `mimalloc` + 全局 `ntdll` 释放保护盾**：仅替换 `eu4.exe` IAT 中的 4 个 `KERNEL32` 堆函数槽位（替换前逐一验签，不改 `eu4.exe` 代码段任何字节）接入微软官方 **mimalloc v2.1.9**；同时在 `ntdll!RtlFreeHeap/RtlReAllocateHeap/RtlSizeHeap` 安装带指令解码校验的释放保护盾，用无锁 `mi_is_in_heap_region()`（~2ns）拦住所有跨 DLL / Steam 覆盖层释放，彻底根治 `0xC0000374` 堆崩溃。

---

## 安装与使用

**环境要求**：
- 仅支持 **Steam Windows x64 `EU4 1.37.5.0 Inca`**。如果在其他游戏版本加载，启动时的函数头字节 / 虚表 / IAT 验签会自动中止，不会改动任何内存。
- 需要一个常规 EU4 插件加载器（例如把 `<EU4根目录>\plugins\*.dll` 加载进游戏的 `dinput8.dll` / `version.dll` 引导器）。

**安装步骤**：
1. 从 [`release/`](release/)（或最新的 [GitHub Releases](https://github.com/nsYW/EU4-Perf-Accelerator/releases) / [Actions](https://github.com/nsYW/EU4-Perf-Accelerator/actions) 压缩包）下载 `eu4_perf_accel.dll` 和 `eu4_perf_accel.ini`；
2. 直接把这两个文件丢进 `<EU4 游戏根目录>\plugins\` 就完事了！默认的 `profile = auto` 会在你从启动器切换 Mod 播放集时**自动识别**：开 M&T 自动上三层满血模式，开原版/安本纳尔/伏尔泰自动切纯净原生模式，全程零手动干预；
3. 正常进游戏即可。想确认自动识别结果可以看同目录生成的 `eu4_perf_accel.log`；想看每日耗时统计把 `log_bench = 0` 改成 `1` 即可。（[`presets/`](presets/) 目录也保留了手动强制预设。）

---

## 从源码编译

需要 Windows x64 环境与 **Visual Studio 2019 / 2022 / 2026 C++ 编译工具链（MSVC x64）**：

```bat
cd src
build.bat
```

`build.bat` 会自动用 `vswhere.exe` 查找任意盘符的 Visual Studio（或直接使用已打开的 x64 Native Tools 命令行），编译 `mimalloc v2.1.9`，以 `/O2 /W4` 零警告生成 `src\build\eu4_perf_accel.dll` 与离线测试程序 `src\build\test_offline.exe`。

运行离线验证：
```bat
src\build\test_offline.exe "你的Steam目录\Europa Universalis IV\eu4.exe"
```
不传 `eu4.exe` 路径也可以跑（比如 GitHub Actions 里会自动跳过二进制字节校验，照常跑完定点数、x64 JIT、16 线程 `mimalloc` 压测和实时钩子单测）。

---

## 正确性与安全性验证

- **实机千万级影子比对**：
  - `RefreshKnowledge`：安本纳尔实机逐位校验 **`46,708,565`** 对国家 → **`0 误差`**；
  - `AI CalcProvinceValue`：安本纳尔实机抽检 **`3,638,253`** 次跳过省份（顺手抓出了动态殖民位 `map_data[+0x228] & 0x08` 并改为实时检查）；
  - `CVariables` 与 x64 JIT：通过 200+ 组极端溢出/除零单测 + 实机双轨 `mode = verify` 校验（`0 误差`）。
- **离线全套单测（`test_offline.exe`）**：校验全部 `35` 个内联入口字节、`4` 处中段补丁点、`45` 个虚表槽、`ntdll` 保护盾指令，以及 16 线程 80 万次 `mimalloc` 并发压力测试。
- **进程安全退出**：`DllMain(DLL_PROCESS_DETACH)` 严格区分进程终止（`lpvReserved != nullptr`）与动态 `FreeLibrary`，退出游戏时只刷盘报告，不再挂起即将销毁的线程。

---

## 说明与协议

- 本插件面向单人游戏性能优化；联机游玩请务必先征得房主与队友同意。
- 项目采用 [MIT License](LICENSE) 开源；内嵌的 [Microsoft mimalloc v2.1.9](src/third_party/mimalloc/LICENSE) 同样遵循 MIT 协议。
