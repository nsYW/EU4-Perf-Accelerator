- 修复两处原版 EU4 外交系统悬垂指针崩溃：`CTradeLeague::ChangeTag`（#7）与 `CDiplomacyManager::Clear` 迭代器失效（#9）
- 修复在 Wine/Proton 下加载含非 ASCII 文件名的 Mod 时崩溃的问题（#11，感谢 @molkemon）
- 新增自定义文本哈希索引（`DefinedTextIndex`），将线性查找优化为 O(1) 哈希查询并通过 0-RVA 签名解析（#10，感谢 @molkemon）
- 同步四大核心 SDK（`sig_engine` / `algo_core` / `engine_core` / `clausewitz_kit`），加固脚本/缓存并发安全与 mimalloc 记账校验；实机契约校验 `241/241` 零休眠，M&T 3.0 连续三年运行通过

- Guarded two vanilla EU4 diplomacy use-after-free crashes: `CTradeLeague::ChangeTag` (#7) and `CDiplomacyManager::Clear` iterator invalidation (#9)
- Fixed a crash when loading mods with non-ASCII file names under Wine/Proton (#11, thanks @molkemon)
- Accelerated defined-text lookups with a hash index (`DefinedTextIndex`) using 0-RVA signature resolution (#10, thanks @molkemon)
- Synced all 4 core SDKs (`sig_engine`, `algo_core`, `engine_core`, `clausewitz_kit`), hardened script/cache concurrency and mimalloc accounting; verified `241/241` contracts with none asleep across a 3-year live M&T 3.0 run
