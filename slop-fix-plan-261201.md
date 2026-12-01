# komapedit Slop Fix 执行计划

## 复核基线与范围

复核日期为 2026-12-01。当前 `dev` 为 `e614731`，相对审计对应的源码版本 `3588db2` 只改动了 `TODO.md` 和 `docs/devplan.md`。本计划以当前源码和调用契约裁定审计项。A、B、C 编号沿用汇总报告，分区编号用于定位补充发现。[审计汇总](local_docs/slop-audit-A/slopA-261201.md) · [34 份分区报告](local_docs/slop-audit-A/slop-audit-A-subagents/)

以 Git 跟踪清单和 CMake 的 EXE、DLL、静态库及 Debug 目标为范围。对全文件做防御分支、异常退路、近重复代码、符号引用、数据下标、资源生命周期和重复工作的静态扫描，按模块复核命中和审计证据，沿调用链区分外部输入、内部不变量及真实可达性。生产行数以物理行计，包含内嵌着色器和 Debug 专用实现。分区报告所列 3D 文件数 30、总数 132 和 `wc -l` 口径在此以当前清单重新计算。

| 范围 | 文件 / 行 | 按当前源码复核的边界 |
| --- | ---: | --- |
| `include/` | 12 / 5,223 | 两个 DLL 的 ABI、内部链接和数值契约、计时、资源 ID 和六语字典 |
| `src/maploader/` | 17 / 19,690 | C ABI、词法、表达式、Include/列表/Scenario、语义和几何、快照、身份、校验、事务保存 |
| `src/main_window/` | 43 / 48,602 | 启动、版本、加载、后台编辑、Inspector/向导、草稿、持久化、对话框、Debug 命令及基准 |
| `src/canvas2d/` | 14 / 6,923 | 平面与断面、背景、对齐编辑、命中、绘制、视图和标记缓存 |
| `src/canvas3d/` | 29 / 13,510 | 模型和场景、资源、工作线程、相机、场景控件、标记、拾取、采样和着色器 |
| `src/table/` | 10 / 6,535 | 表格渲染、缓存、查找、编辑入口、导航和基准 |
| `src/shared/` | 3 / 821 | 几何积分、过渡链接、距离事件游标 |
| `src/model_loader/` | 1 / 343 | Assimp 导入、输出和错误所有权 |
| **C++ 生产合计** | **129 / 101,647** | 后续生产行数对比采用同一范围 |
| C++ 测试 | 7 / 16,753 | 既有契约、回归入口及测试夹具 |
| 构建、资源和工具 | 11 / 1,022 | 根 CMake、Git 版本生成、批处理、图标生成和 `komapedit.rc`。另核对 243 处 RCDATA 引用 |

## 批次 0 建立可比较的基线

1. 在实施前记录提交、生产文件数和行数、Debug 工具链及测试输入。当前 ABI 为 maploader v15、model_loader v2。按下文的格式矩阵与各批次技能，先跑原树的严格 Debug、七项 CTest 和受影响的同路线基准，留存原始输出。
2. 审计留存的严格构建日志到达 EXE 和 DLL 链接，现有 CTest 历史日志显示七项通过，Scenario 加载、编辑往返和生命周期输出均为 PASS。标准构建日志另有 `CMAKE_TOOLCHAIN_FILE` 未使用的 CMake 配置提示。上述均为已有记录，本轮以源码和日志静态复核为证据。
3. 依次实施批次 1 至 6。每批先锁定表中的断言，再沿正常入口验证新实现。成套复制、分裂的边界和双重语法扫描采用局部替换，独立的死分支直接删除。批次 1 改善测试判定和所有权，先于依赖这些判定的后续批次。

## 批次 1 修复验证误报与句柄所有权

| 项目 | 当前证据和影响 | 实施步骤与通过条件 |
| --- | --- | --- |
| **A-2、mw2-p2 A-2** | `debug_headless.cpp:6790–6803、7097–7110` 把所有异常及所有阻塞结果当作旧哈希已阻止。另有候选探测吞掉 dry-run 异常。 | 在 Include 的 Delete/Replace 两个模式中读取正常返回的报告，要求出现 `maploader_edits.cpp:7140` 的预期哈希冲突，并核对源文件身份。用同一目标的正确哈希证明可进入验证。基础设施故障走 runner 的失败路径。候选探测改用具体的验证结果判定跳过条件。 |
| **C-36** | `kme.h:2234–2269` 的 `LoadResult` 携带裸指针。见 `headless_pretrain.cpp:70–81`、`headless_entrypoints.cpp` 的元数据移交和异常清理。正式加载、丢弃迟到结果及 Debug 同步消费都经过这一类型。 | 将 `LoadResult::handle` 交给现有 `kv_free` 的独占句柄类型，移动结果时一并移交。让 `apply_load_result` 和 `apply_edit_metadata_result` 在接收点释放到 App 持有的句柄，失败、重载和丢弃由局部所有者回收。核对元数据合并拒绝、同文件重载、切换文档及排队关闭后的释放次数。 |
| **补查 Save 句柄移交** | `map_edit_queue.cpp:451–462` 在 `make_shared` 实际分配前通过实参 `std::exchange` 取走 App 句柄，后续 promise 的分配也在 worker 启动的错误边界外。此时分配失败会使仍打开的文档失去句柄。 | 先创建任务所有者和 future，再把句柄移动到任务。沿现有任务启动失败路径还原 active 状态、队列和句柄，让当前工作副本可以再次保存。用可控启动失败验证句柄、待保存编辑及后续 Save。 |
| **C-1、C-3** | `headless_entrypoints.cpp`、`headless_pretrain.cpp`、`edit_benchmark.cpp` 与 `debug_headless.cpp` 多处重复建立 ImGui/ImPlot、注入 App、移交句柄和收尾。后者在 6698、6958、7279、10423 附近重复读取快照、字符串、文件和哈希。 | **直接替换成套样板。** 共享一个 Debug 上下文和 App 引导流程，沿用生产的结果接收路径。复用 `distance_batch_headless` 的快照读取和现有文件读取，合并 `check`、距离请求收敛、临时目录、源保护及 `FailingBuffer` 中合同相同的实现。各 runner 保留场景、帧边界和断言。检查上下文销毁顺序、INI 写入关闭、所有阶段输出、错误返回码及文本 BOM/二进制选项。 |
| **C-2、C-4** | `debug_headless.cpp:321–1043、8924 起、9374 起` 的选项解析和键重命名流程各有整段复制。两种键规范化不同，Other-track 需保留数字和字符串的区分。 | **直接替换重复流程。** 提取装载、分组、构造批次、保护源码、验证与结果输出的共同顺序，保留 Repeater 生命周期冲突和 Other-track 全引用的专用规则。共享 `parse_integer_option`、`take_option_value` 和公共选项消费，保留路径、范围、默认值和各模式的 `--commit` 授权。参数解析覆盖缺值、负值、越界、未知选项及实有别名。 |
| **mw1-p1 F3/F5、mw1-p2 C-4/C-5、mw2-p1 C-4、mw2-p2 C-3/C-5** | Map/Scenario 装载统计、两个 `MapHandle`、快照比对及基准统计重复。部分运行失败仅有退出码，百分位取样口径各异。 | 合并同义统计与快照对照，共用一种独占句柄。对照现有输出契约补齐失败状态。前后基准使用相同的样本数、排序和分位算法，旧预算沿用原统计口径直到同口径基线重新建立。合并前后比较 PASS/FAIL、目标计数、哈希、输出编码和日志阶段。 |

生产 GUI 在 `win32_dx11_bootstrap.cpp:487–490` 构造 App 后显式开启 `live_map_edits_`。报告 mw4-p2 F4 的“正式 GUI 始终关闭”不成立。默认关闭供部分 Debug 工作流驱动同步步骤，后续契约覆盖正式 GUI 使用的队列路径和现有同步验证入口。S12 的统一 CLI 按开发计划独立实施。

## 批次 2 收敛水合与生命周期边界

| 项目 | 当前证据和影响 | 实施步骤与通过条件 |
| --- | --- | --- |
| **A-3、A-4、C-25** | `map_snapshot_hydration.cpp:77–84、597–604、1041–1071` 对坏字符串分别静默返回空值或抛错，Sound/Sound3D 的 `offset + 2` 读取缺 span 校验，Section 写入未校验的 `valueCount`。后者在 `datatable.cpp:818–829` 进入分配和循环。正常 DLL 构建器生成匹配的 span，问题在损坏视图的处理边界。 | **替换这一段水合读取逻辑。** 复用一个字符串读取和一个 span 校验，在实际消费处执行一次，沿用既有加载/编辑边界上报失败。空字符串、空数组和 Preview 无编辑元数据按契约读取。Section 只发布成功构造的计数，Sound 分组只读取合法的第三个值。验证坏 offset、count、空存储与合法零长度，覆盖 Section 的 `null` 和动态列、Sound 行的缺省/显式 bufferCount。同时核对 `copy_buffer` 的无符号维度乘积、非零数组指针及矩阵列数约定，集中在视图边界。 |
| **A-5、A-7、A-8** | `maploader_snapshot.cpp:210–239` 对 `othertrack_order` 的键重复 find。轨道键由 `ensure_othertrack` 同步产生，轨道缓冲和范围另有 Preview/生成阶段语义。`maploader_edits.cpp:2514–2525` 和 `maploader_identity.cpp:58–76` 对身份引用混用了空返回和重复检查。 | 按类型和阶段用一次查找得到已登记轨道，空缓冲与缺引用按其正式语义处理。编辑目标验证过之后直接取得物理源记录和基线 hash。身份入口只处理一次合法的“无可编辑引用”状态，已进入注册表的元素复用已验证的语句。契约对照 Preview/EditMetadata、配对元素、重复 Include 中的 ID，以及多次 Apply 前后的两种 hash。 |
| **A-9、A-16、A-17** | Canvas3D 成员在 `gui_kme.cpp:95–98` 无条件创建，`scene_preview_lifecycle.cpp` 同时使用重复空判和直接访问。`edit_ledger.cpp:102–124` 将计时及日志异常全部折叠。`runtime_paths.cpp:38–45` 创建配置目录后丢弃错误。 | 移除 App Canvas 所有权已保证的空判，保留开关、模型和 D3D 资源可用性判断。把计时收尾和可能分配的诊断发布分开，在诊断边界处理失败。配置路径只负责定位，目录创建错误由既有写入/确认结果报告，首次启动仍可读取缺省配置，更新失败可重试。检验两种预览开/关与文档切换、路径冲突和保存重试。 |
| **A-10、A-11、A-15** | 背景图的解码、上传和 App 操作各有捕获。外层还覆盖路径赋值和状态更新，单删会改变失败行为。Include 的任务异常可由 `future.get()` 重新抛出。`maploader_internal.h:74–90` 把槽满和启动异常都变成 deferred。 | 背景图让解码/上传报告明确的失败原因，合并一次操作级日志和资源清理，覆盖替换、亮度重传和失败重试。Include 保留任务汇合边界，槽满继续有界执行，线程启动错误释放槽位并通过现有解析/任务边界报告。在启动失败和下一次可用时证明无槽位泄漏，验证失败 Include 诊断与并行加载顺序。 |

A-6 只在当前 x64 构建的同宽转换上为恒假。CMake 入口约束为 Windows，公开 ABI 的 `uint64_t` 视图仍需有明确定长的入口转换。实施时删除已受同一契约覆盖的内部重复检查，将公共输入的合法性集中到一次转换。D3D/WIC/Win32/HRESULT、并行任务、文件事务和公开 C ABI 继续在各自边界报告错误。

## 批次 3 替换重复的源编辑规划

| 项目 | 当前证据和影响 | 实施步骤与通过条件 |
| --- | --- | --- |
| **A-1、A-18、C-6** | `maploader_edits.cpp:7292、7324、7376、7578` 的内部 catch 与 7664 外层使用同一 change 产生同样错误，外层循环随后也处理下一项。结构化插入验证和生成各判断一遍部分 method。36–58、2391–2408、2577 起同时维护专用指针分发和泛型构建器。 | 删除四个内部 catch。**替换双分发区域。** 在行族注册时绑定更新生成器，在选择目标时取得对应行及生成器。需要 Repeater、Signal Glare 或 own-track 联动的调用仍在专用验证阶段消费其具体类型。插入只做一次 method/字段/arity 的选择与验证，生成器消费已验证形态。Signal Aspect 继续走现有构造入口，保留 Put/PutBetween 区别、原始替换文本优先级及结构化限制。typed edit 对各受影响行族对照正文、编辑 ID、错误、配对和非目标语义。 |
| **C-7** | `maploader.cpp:668–689` 在初次空 replay 时为 candidate 和报告所有者分别完整解析。已有 baseline 的空 replay 只有一次解析。 | 将 replay 报告的存储和 revision 放入 `KvEditReplay`，让现有报告构建器写入对应所有者。空 batch 只解析一次得到独立 candidate，保持外部改动检查、复位和报告生命周期。验证首个空批、后续非空批、空批恢复、候选释放后读报告以及外部磁盘改动。 |
| **C-8、C-9** | `maploader_edits.cpp:4506、6721、7726` 重算距离边界。4113–4214 及 6457 附近对语句与多个 Include 站点重复拆调用链。 | 批次内按源上下文和稳定 section 位置共用不可变边界结果，组就位后计算一次公共表达式。将被删/替换的物理调用点设为集合，按驻留 invocation ID 计算一次祖先命中，再按语句索引填掩码。保留层叠 Include、重复调用、源 byte span、冲突及 Creator Message 的引用语义。对比多组距离、多处删除、共享子图，多目标混合 Apply/Undo/Redo/Save 的结果与耗时。 |
| **C-10、C-11、C-16、C-17** | `maploader_semantic.cpp:1547–1574` 镜像 row kind 到 semantic 容器的关系。`maploader_internal.h:1405–1584` 有近似十进制循环。落盘路径重复初始化基线和 reparse 参数，Other-track 改名两遍解析同一字段。 | 由同一行族注册信息提供容器标识。索引解析共用十进制转换，保留各字段原有前缀、符号、范围和拒绝条件。复用相同的 reparse 配置与磁盘基线更新。Other-track 在第一遍缓存类型化提议，第二遍按验证后的组检查齐全性和冲突。验收字段边界、未占用键、数字/文本键、两次 Apply 后 Save、回滚与新加载。 |
| **C-18、C-34** | `statement_insertion_text()` 只在正文前加换行，`find(insertion_body)` 在 7977/8236 的“命中前文 `100;`”例子不成立。事务 4876–4902 的验证有不同的时点与作用。 | 让插入构造器直接返回正文偏移，删除搜索与构造上不可达的失败分支。覆盖文件尾、无末尾换行、混合缩进、同距离和并列插入的身份定位。保存保留全批预检、逐文件替换前的并发检查、替换后新文件和备份的校验。仅合并同一时点对同一字节缓冲的重复读取，验证外部改动和中途失败的回滚。 |

同批处理分区中的等价小项。内联唯一转发的 `parse_edit_number`、`repeater_has_field_change`、`register_source_file`，删除不可达的 Signal Aspect 更新分支。聚合直接源插入行族表，复用缩进、生成身份范围及 entry 路径解析。`put_other` 直接写入 `ensure_othertrack` 返回的容器，省去同键查找。`first_position/last_position` 的范围由索引构造器确定后直接消费。距离建议针对“需要手工表达式”产生显式结果，分配、读源或解析基础设施错误进入外层报告。保留空组业务状态、标准数值范围和 Include 来源区分。

## 批次 4 统一读取与写回的共同规则

| 项目 | 当前证据和影响 | 实施步骤与通过条件 |
| --- | --- | --- |
| **C-13、C-15** | `scenario_route.cpp:181–203、245–277、433–478` 的读取与保存各扫描一次键和值，读取识别 NBSP/全角空格，保存用窄字节 `std::isspace`。单一全角空格 `Route` 可读但保存称字段缺失。带全角空格的可选键可能被追加重复项。INI 裁剪又在 `maploader_core.cpp` 有同一套引号状态。 | **替换两套 Scenario 扫描器。** 直接产生键、值和注释的 UTF-8 字节范围，读取和保存消费同一行记录。复用一个引号感知的注释终点，Other-train 保留现有分段语义。覆盖所有字段、空值、重复键最后生效、单/多 Route 与 Vehicle、显式与默认权重、引号、NBSP/全角空格、注释、末行、BOM、CP932 和 UTF-16。保存只修改目标范围，通过上述例子的完整重解析和源字节检查。 |
| **C-12、C-14** | `maploader_parser.cpp:161–179、280–319` 的消费与无副作用前视使用不同空白集。`apply_op` 对带字符串的 `+` 走拼接，报告举例的“`'3abc'+1` 得 4”不成立。表达式和编辑字段的转换承担不同契约。 | 共用 Map 跳过空白/注释的识别逻辑，只有实际消费时登记 Creator Message。覆盖 ASCII、既有兼容空白、变量前视、带键与不带键语句及 Include 解析顺序。保留表达式强制转换和编辑字段完整有限数值的区别，文档分别说明。 |
| **A-12** | `text_decoder.cpp:66–77` 的 UTF-8 路径从严格转换退到替换字符。`text_preview.cpp:60–82` 把任意异常解释为应改按 CP932 解码。两者与已声明编码的严格读取用途不同。 | UTF-8 路径把无效输入作为转换失败交给操作边界，复用同一转换并核对 Win32 打开、DLL 调用和预览入口。Text Preview 的无声明编码识别对具体“非法 UTF-8”结果选 CP932，保留有效 UTF-8、BOM、项目现有无声明兼容解码和已有的编码诊断。验证 UTF-8、CP932、UTF-16 的读写和非 ASCII 文件名。 |
| **A-13、C-28** | `own_track_geometry.cpp:269–283` 遇 NaN 可生成无效坐标，且 `std::max` 可先遮掉 NaN。226–233、343–346 在满表 miss 同一锁内清除 262,144 项，成本集中在触发淘汰的调用，随后才再次填满。 | 在几何输入校验点识别无效数值，保留半径 0/内部无限半径的直线语义和 Fresnel 极限处理。将两段满表重建直接替换为一个有界缓存实现，用原键、原容量和逐项 FIFO 淘汰，miss 在锁外计算、插入前查一次并发命中。测量淘汰延迟、路线命中率与 median/p95，比较样本和曲线过渡坐标。 |
| **C-37** | `canvas2d_marker_cache.cpp:357–485、705–713、874–890` 把显式键和 own 别名放进同一查找，真实他轨没有对应里程时可能回落本线。3D 的 `PlacementTrackLookup::find` 已优先查实际他轨，报告所说两幅画布普遍把 `main`/`own` 当本线范围过宽。 | 2D 按显式本线标识、真实他轨键、既有别名回退的顺序决策，回退只用于未匹配真实他轨的兼容别名。沿 2D 站标/停车点/Repeater 与 3D 场景绑定校验实际差异。覆盖 `main`、`own`、数字键和空键的既有语义，检查目标超出他轨范围时的渲染和导航。 |

### BVE 契约与回归范围

采用 `komapedit-bve-format-compliance` 的本地官方页基线。本轮读到缓存日期 2026-11-13，至复核日 18 天。下列修改共用扫描、验证和数据路径。具体构造随批次按官方页的原签名验收，区分既有正式、官方旧式和项目兼容写法。[官方基线与来源索引](.agents/skills/komapedit-bve-format-compliance/references/official-bve-format-baseline.md)

| 范围与官方条目 | 文件语法与参数契约 | 当前路径及必验结果 |
| --- | --- | --- |
| `map.html`，Map 2.02 | 语句以分号终止，`#` 和 `//` 为行注释，元素/函数名不区分大小写。正式词间空白以空格、制表符等文档形态为准。NBSP 和全角空格是此处保留的项目兼容读法。Include 路径相对语句的物理文件。 | 读取、快照、创建、修改、完整重解析逐层对照距离表达式、变量末值和顺序。重复 Include、同批多个距离组及跨文件引用各有一个反例。 |
| `map.html`，键与结构化编辑 | 保持 `Track[key].X/Y.Interpolate` 的 0/1/2 项、`Track[key].Position` 的 2/3/4 项、`Curve.Begin` 的 1/2 项、坡度/曲线过渡和官方旧式命令。保持 `Put`/`Put0`、`PutBetween`、Repeater Begin/Begin0/End、Signal Put 的短/长形态，Section 的变长值和 `null`，Fog、CabIlluminance、Adhesion 的原有形态。 | 读取和写回分别验证类型、顺序、单位、取值、缺省及链接。覆盖源表达式保留、少参/错参、Signal Glare、Repeater 配对和非零坐标的显式转换确认。对正在使用的 row kind 记录官方表项及有效 arity，创建沿用现有覆盖范围。 |
| `scenario.html`，Scenario 2.00 | 八个键 `Title Route RouteTitle Vehicle VehicleTitle Author Image Comment`，`key = value`，`#`/`;` 注释。Route/Vehicle 的路径相对 Scenario，候选以竖线分隔，`* weight`，省略时为 1。重复键、宽空白及引号扫描属当前项目契约。 | 读取、编辑、直接保存以相同键范围重解析。既有候选能修改和按当前规则验证，候选增删采用现有语义。跨文件候选、编码、BOM、CRLF/LF、注释及非目标字节需匹配。 |
| `station.html`、`structure.html`、`signal.html`、`sound.html`，对应 List 2.00 | CSV `#` 行注释。Station 13 列保留站名、时刻、停车与 Sound 引用。Structure 为键/相对模型路径。Signal 变长结构键，空首格 Glare 跟随上一行。Sound/3D 为键、相对 WAV 路径和可省略的 bufferCount，缺省 1。各文件保留现有兼容 Header 范围。 | 预览和编辑元数据区分，创建新文件用当前正式 Header，写回保持空列、相邻 Glare、相对路径、原始编码和稳定行顺序。测试载入、第一行、带注释编辑和完整往返。 |
| `train.html`，Train 1.01 | `Structure` 与 `Sound3d` 的段和键值，`#`/`;` 注释。Structure/Sound 键分别引用其列表，声音 Function 保持官方取值及单个加速/减速规则。 | 共用注释终点扫描，按原段和原路径解析。对照多段读取、键引用、引用前后次序与源字段。 |

所有受影响格式沿用本格式头部的可选 `:编码` 和 UTF-8 默认值。核对原有编码、BOM、换行与可表示性检查。[BVE 格式核对流程](.agents/skills/komapedit-bve-format-compliance/SKILL.md) · [源编辑流程](.agents/skills/komapedit-source-backed-editing/SKILL.md)

按实际触及的形态扩充构造测试。以下是容易因共用生成器而丢失的边界。

- `Structure.Put`/`Put0` 为 9/3 项，`PutBetween` 为 2/3 项。`Repeater.Begin`/`Begin0` 分别从 11/5 项起，各自尾部至少有一个 Structure 键，`End` 为 0 项。`Signal.Put` 的短/长形式为 4/10 项。坐标和跨距按米、旋转按度，保留各自轨道、倾斜和 Section 引用规则。结构与信号键按所属列表解析。
- `Curve.Interpolate` 和 Track X/Y 插值保留 0/1/2 项；`Gradient.Interpolate` 和 Track Cant 插值保留 0/1 项。`Section.Begin` 和 `Section.SetSpeedLimit` 的变长数组按索引顺序保留，测试 `null` 的既有解释和限速单位。`Fog.Interpolate` 的 0/1/4 项、`CabIlluminance.Interpolate` 的 0/1 项与 `Adhesion.Change` 的 1/3 项分别验证。命令大小写、旧式别名、源表达式与省略值各自保留。

## 批次 5 收敛表格、画布和视图状态

| 项目 | 当前证据和影响 | 实施步骤与通过条件 |
| --- | --- | --- |
| **C-5、C-21** | `map_snapshot_hydration.cpp` 和 `edit_ledger.cpp:784–830` 分别整理 Station 顺序、行号、站名和采样。Inspector `element_inspector_data.cpp:2136–2152` 与 `new_element_wizard.cpp:1449–1471` 分别推导 Fog/Adhesion 所需字段。 | 在站点水合后复用 `normalize_station_preview_rows` 的同一实现，先对照两条路径的来源顺序、同距次序、显示行号、无定义名称和边界插值。共用 Fog/Adhesion 已选 method 对应的字段规则，保留选择表单、恢复原始字段和实际送交的值分别由各入口负责。覆盖初次预览、进入编辑、字段缺失、重复 Apply、Undo 和换行格式。 |
| **C-22、C-23** | `kme.h` 和 `ui_elements.cpp` 的窗口/视图成员、设置结构及三组映射重复维护。`new_element_wizard.cpp:759–830` 每帧重排同一 usage 文本。 | 直接读写一份当前窗口及视图状态，保存值由同一类型/字段表映射到现有 INI 键。保留启动参数、当前状态与已保存基线各自的职责。usage 排版缓存键包括原文本、宽度、字体与字体大小，语言切换、更换模板和 DPI 变化后重算。用设置 round trip、窗口显隐、实际字体和测量次数验证。 |
| **C-24、C-27** | `edit_ledger.cpp:736–743` 在多数单一编辑后失效整个 `TableUiCache`，只有纯限速路径局部更新。`datatable_cache.cpp:630–641` 与 `table_navigation.cpp:62–66` 的命中、滚动、标记清理范围不同。 | 用队列的 `MapEditRefresh` 与既有 revision 定出可直接证明的局部行族。优先做独立值修改，涉及行次序、几何/引用关系和多视图标记时保留已有全量路径。把局部与全量刷新共同使用的查找、滚动和选中态更新集中到一个入口。对照全重建的表行/表头、查找和视图身份，比较 `--ui-frames` 的刷新耗时。 |
| **C-26、tbl-p1 F1/F4–F6、tbl-p2 F3/F4/F6/F7** | `datatable.cpp:447–453` 把右键精确键塞进 `char[256]`，可截断实际存在的长键。`datatable_benchmark.cpp:565–608` 还会主动排除超长键并断言 SKIP。表头可见性、单元格右键、双击编辑和行范围守卫在多个实现重复。`wrap_table_cell_text` 用 `ImWchar` 测量 UTF-8 码点。 | 把查找查询改为一个 `std::string` 所有者，复用已链接的 ImGui 字符串输入。将长键 SKIP 断言换成完整键可查，保留空表 SKIP。增补平面字形按当前字体的回退宽度测量。共享现有单元格菜单/导航入口和行索引范围，保留各表权限、延迟动作和列标题。测试 255/256 字节及带非 ASCII 长键、归一化、换行、无匹配、可见性和跨表定位。 |
| **C-29、C-30、B-29** | `canvas2d_interaction.cpp:27–48、348–364` 和 `canvas2D.cpp:1181–1197` 有三处屏幕距离判断。`nearest_own_index` 及 `matrix_lower_bound_distance` 共同实现距离列的 lower-bound 过程。 | 共用坐标到屏幕、边距过滤和距离平方计算，保留 hover、菜单候选、触摸各自的半径、排序及同距取舍。共用现有矩阵距离二分，最近点仍按前后样本距离决定。验收端点、同距、不可见他轨、拖拽后命中和标记导航。 |
| **A-19、A-20、C-31** | `canvas3d_scene_edit.cpp:435–443`、`canvas3d_scene_markers.cpp:785–789、1034、1162–1167` 在构造、可见索引及上传多次处理相同上限。`canvas3d_scene_gizmo.cpp:575、608、621` 的索引转换依赖调用方已选择轴。标记渲染和拾取交换相机块排序的算法重复。 | 在块和标记索引生成时确定可表示的容量，GPU/HRESULT 边界保留真实错误。拖拽从选中句柄一次取得种类和有效轴索引，替换并行的选择/开始/更新分派。统一相机块顺序遍历，绘制和拾取仍用各自过滤与目标。验收空/满块、相机块边界、同屏标记、平移/旋转手柄、点选遮挡和非零偏移确认。 |
| **C-32、C-33、C-35** | `canvas3d_scene_ui.cpp:141–158` 和 `scene_route_overlay.cpp:108–126` 各选一次过渡显示端点。Scene 和 Model Preview 的 `MlMeshPart` 转换重复。`map_load_pipeline.cpp:205–211、330–336` 在同一打开链两次清日志。 | 共用过渡显示端点和零值阈值，保留取样位置与格式化负责人。复用 CPU mesh part 转换，预览和场景按各自规则绑定纹理及 GPU 资源。打开流程只在开始新日志会话时清一次，直接打开、Scenario 候选、历史和 Reload 的关键日志完整且按序。 |
| **C-19、C-20** | `kme.h:141–148`、`debug_headless.cpp:1234` 的字节哈希种子为 `1469598103934665603ULL`，另一些本地签名以及 maploader 的稳定哈希用 `14695981039346656037ULL`。`edit_ledger.cpp:1419–1440` 从英文诊断反解 GUI 状态，v15 报告只有字符串错误列表。 | 统一相同用途的本地签名实现及 FNV-1a 种子，核对所有生产者和消费者。既有 maploader 磁盘哈希、稳定 ID 和并发令牌作为独立数据契约校验。把 GUI 需要识别的诊断前缀集中为生成端和读取端共用的常量，配套验证原有文字、冲突状态和六语显示。保留 v15 布局，结构化 ABI 错误码如另行需要再独立评审。 |

按同一批次处理已证实的局部重复工作。具体改法与边界如下。

| 范围 | 分区证据 | 实施与检查 |
| --- | --- | --- |
| 2D 与 shared | `canvas2d_marker_cache.cpp` 的站点排序比较器重复查单元格。`canvas2d_interaction.cpp:765–771` 每显示一次详情就扫描语句。`profile_plots.cpp:613` 重做固定站名。 | 构建缓存时读出排序字段、站名和相符的源语句身份。以缓存现有 revision 更新，保持 ruler、标记排序、悬停和事件距离。`AlignmentEditor` 的空 optional 是公开方法契约的脆弱点，若构造入口已给出有效范围便直接消费，若同一入口允许变换后越界就在入口停止该动作。 |
| 3D | c3a-p1 A-3/A-4、C-2/C-6 和 c3b-p1 C-3/C-5/C-6。轨道查找及 key 归一化重复，Repeater 边界 epsilon 和菜单条目重复。 | 内联可见的纯转发，移动等价转换到同一现有采样/缓存入口。一次刷新使用同一 `PlacementTrackLookup`，保持首个匹配项、PutBetween 两轨顺序、glare 和可见块。删除同一 `rotation_input` 条件里的重复字项。单纯 namespace/注释外形、两类点选遮挡语义和已有缓存索引的不同用途按合法设计处理。 |
| App 与草稿 | `editable_list_drafts.cpp` 的重复已校验行号和无递归写的临时队列，`scene_preview_lifecycle.cpp` 同判定双循环，`map_marker_visuals.cpp` 的相同轮廓点列，Inspector 与向导中的哑字段和重复前置步骤。`creator_messages.cpp:114–124` 查找时整表复制以覆盖待编辑内容。 | 从实际延迟请求和回调取出一个批次，删除假想重入的复制。共用行号和变化 ID 的既有入口，一次遍历归集相同条件的值，轮廓点列复用数据并保持阴影/主线绘制顺序。Creator Message 查找按行读取“草稿优先”的值，保留删除过滤、来源行号和搜索结果。 |
| 线程和耗时 | `map_edit_queue.cpp:403–418` 每次验证创建/回收一个线程，当前同时仍只处理一笔。`new_element_wizard.cpp`、`datatable_cache.cpp`、3D 资源各有不同的热路径。 | 先以批次 0 和本批的提交到发布数据剥离线程启动、解析与 GUI 更新时间。若线程成本成立，将现有单任务 worker 替换为一个受控串行 worker，继续由同一队列调度，明确关闭、未发布结果和 Save/Reload 顺序。先消除能证明重复的帧内工作，再按同一统计口径判断线程方案。 |

## 批次 6 清理死状态和同步项目文档

| 项目 | 源码核查 | 实施与通过条件 |
| --- | --- | --- |
| **A-14、B-30、C-38** | `app_dialogs.cpp:1320–1323` 直接使用 `{version}` 的位置，当前六种译文都有该占位符。现有 `multilanguage_contract` 以英文表为基准。Repeater 缓存文本 `datatable_cache.cpp:128–142、452` 使用固定英文。审计所列 18 个翻译键目前仅有字典定义。 | 让既有契约断言六种 About 各有一个 `{version}`，覆盖六语同时遗失的情形。Repeater 里程区间、序号和缺 End 补齐六语占位文本，使用已有 language 失效键，验收缓存重建。按分区清单核对动态键生成后移除 18 个死键，更新词条数和六语同键断言。保留应用专名 `komapedit`。 |
| **C-39、C-40** | `operation_timing.h` 的 `ListFinish`、`BackendReset`、`PreviewBackend`、`PreviewRollback` 无调用。`Icon::Apply` 只有声明和资源注册，九个 PNG 打包，另有源 SVG。 | 同步删除计时枚举和名字条目。若计时索引须稳定，正式对照输出以名字为准。按图标技能移除 Apply 槽、RC 段、基资源 ID 及九张派生产物，复核源 SVG 的引用后移除，保持其他绑定与数字 ID。验证资源全部可加载和 Release 资源打包。 |
| **其余死代码与已验证的小项** | `Parser::file_path_`、`string_ref(const char*)`、EXE 的 `kv_api_version()` 转发、`scene_chunk_m`、重复 pitch、全量加载 `clear_pending_edit_state` 后的重复赋值、未用 include/extern。 | 每项重跑全仓引用。`kv_api_version` 的 DLL 导出与运行时版本校验继续使用。清理其余唯一转发、已保证的 `train.add` 参数检查与未用 include，补上真正使用的直接依赖。顺带收敛设置解析中非必要的宽捕获，仅将可预期的数值解析错误交给该键的无效值处理。 |
| **构建与资源范围补查** | `clear_build_release_dist.bat:39–69` 执行 mkdir、copy、del、rmdir 后无失败传播却输出成功。`build_dev.bat` 和 `build_release.bat` 的 notice 拷贝也丢弃错误。`icons/make_ico.bat` 与 `createico.py` 依赖调用方工作目录。 | 检查实际写入和删除命令的返回值，失败报告对应路径并返回非零。图标生成路径从脚本自身确定。用独立临时目录验证文件锁、缺源及脚本从根目录启动的结果。CMake 的三组件、版本生成、可选构建通知和初装脚本入口沿用现有职责。 |

文档以维护者和使用者各自入口为准。开发指南共五份，README 共五份，程序字符串共六份。对实际承载该段的所有版本同步同义表达。实施后对照命令、签名、语言目录和实际代码位置。

| 审计编号 | 适用文件与改动 |
| --- | --- |
| **B-1、B-4、B-5、B-15、B-16** | `docs/dev*.md` 与 `docs/devplan.md` 的源码地图改为按真实归属说明。`Checkpoint`、`TrackPointer`、数学函数和事件游标在 `src/shared`，`generate_geometry` 负责常规几何并作废场景缓存，场景控制点由 `generate_scene_geometry` 构建。他轨位置记 `put_track_position`，2D 采样记 `sample_matrix_track_point`。 |
| **B-2、B-3、B-7、B-11–B-14** | 对照 `maploader_runtime.cpp`、`runtime_paths.cpp`、`app_settings.cpp`、`maploader.cpp`、`maploader_edits.cpp` 和 `text_decoder.*`。用 `MaploaderRuntime::available`、`imgui_layout_save_pending`、`service_pending_persistence`，写明识别的 load flag 位与实际 view/操作校验。写明 Windows 代码页转换的实际规则、文件打开失败枚举、`LOAD_WITH_ALTERED_SEARCH_PATH`。`flags=0` 的公开契约按当前头文件表述，内部行为按当前实现说明。 |
| **B-6、B-8–B-10、B-22、B-23、B-25** | 在 Debug 共用工具段说明现有能力和临时夹具归属，删除“未给路径时使用开发者路线”的描述。把 Station List、Repeater、`--debug-headless-insert-edit` 的实际验证任务写到相应入口，将 unknown-field 覆盖记到 typed edit 契约。记录 table bench 所需路径、两个 key-edit 命名空间、`--headless-load` 实有别名、Replay 两阶段和正式 GUI 启用编辑队列。 |
| **B-17–B-21、B-28、B-29** | 文档将路线信息四行格式化归给 `canvas3d_scene_ui.cpp`。补正触摸滚动/长按阈值及生产输入职责，文件结构图从上下文操作打开 Text Preview。Station.Put 表归 resource-lists，Inspector render 同时做可选插入字段归一化，marker 可见性尺寸归 `table_navigation`。 |
| **B-24、B-26、B-27** | `model_loader.cpp` 保证失败时输出为空、成功输出由 `ml_free_model` 释放，材质读取第一张 diffuse 贴图。README 的 Include 行区分可跳过的缺文件/无效头、可恢复的单语句警告，以及会阻止装载的致命错误。语言列表显式列出香港繁体，与英语、简体、台湾繁体、日语和韩语合为六种。 |
| **补充勘误** | 将 `devplan.md` 的版本示例写为 `Version <version>(git <commit>/<branch>)`，避免示例随代码版本过期。开发指南记录既有 WARP 设备路径、`SetErrorMode` 在整个 Debug 进程生效、headless 持久化的用途。按现有 2D 能力补全 README 的里程拖动及坡度滚轮入口。 |

### 有现象但无需修代码的审计项

- `KvCreatorMessageRow.line` 在 Preview 无编辑元数据时仍让 Creator Message 能定位来源。按 v15 保留。`model_loader.cpp` 的 `MeshCleanupGuard`、每请求 `Assimp::Importer` 及两个 DLL 的独立字符串分配与回收形成明确边界。
- D3D 硬件/WARP 分支、日志失败路径、缺失资源的预览状态，以及事务的保存前后验证都有当前消费者或验收。保留已有功能，清除包在同一契约内部的重复处理。穷尽枚举的编译器所需末尾返回和 `-0.0` 位级规范化也属于原契约。
- `C:\fixtures\...` 在 `debug_headless.cpp:2261、2501、2517` 是合成表格输入和 tooltip 期望值，相关路径无磁盘读取。测试夹具目录依赖以 `typed_snapshot_tests.cpp` 的当前 `diagnostics` 模式为准。
- 单文件行数、同名常量的作用域样式、不同用途的采样入口和缓存形状不足以独立立项。不同失败类型、可达数值范围、阶段依赖和重复工作各有上表的处理项。已有公开 ABI 布局、版本和 DLL 分配者与释放者配对保持一致。

## 实施验收

### 构建与契约

已配置的 `build/` 重用其工具链。全新目录先用 `build_dev.bat` 建立 Ninja/Debug 配置。下列命令在项目根运行，脚本的交互暂停用标准输入结束。每批运行对应契约，最后运行全部七项。

```powershell
cmake -S . -B build -DKOMAPEDIT_STRICT_WARNINGS=ON -DBUILD_TESTING=ON
cmd.exe /d /c 'build_dev.bat <NUL'
ctest --test-dir build -C Debug --output-on-failure
```

`multilanguage_contract` 证明语言键与占位符。`typed_snapshot_contract`、`maploader_gradient_projection_contract`、`typed_edit_contract` 与 `maploader_diagnostics_contract` 证明 ABI、语法、几何、身份与磁盘契约。`canvas3d_camera_contract` 和 `route_value_sampling_contract` 证明采样与导航。检查 `diagnostics` 夹具来源，缺夹具与回归分别记录。场景相关的 Debug-only 验证按适用入口调用。资源打包、优化敏感的生命周期变更和最终 ABI/DLL 布局另用 `build_release.bat` 验证。

### 真实路线验证

真实输入固定采用如下 Scenario 或其第一条 Map。校验原 Scenario、Map、Include 和可能涉及的资源列表源文件的大小与 SHA-256。先读和内存 Apply，Save 测试使用保持相对依赖的独占临时副本。保留失效与恢复断言。验证通过输出文件的阶段、目标计数、哈希、`result=PASS` 和进程退出码。自动化限于 headless 和 CTest。

```powershell
$slopScenario = 'E:\Railway\BveTsWorkspace\BVE-Gensokyo-Railway\GSR\Timetables\++ 1-Gensokyo Loop Line Clockwise ++\121M-ATSP+Ps_Ask.txt'
$slopMap = 'E:\Railway\BveTsWorkspace\BVE-Gensokyo-Railway\GSR\Scenarios_GSR\map\Config_Map121M-ATSP+Ps_Ask.txt'
$slopOutput = Join-Path (Resolve-Path 'build').Path 'slop-261201-scenario.txt'
$slopArguments = @('--headless-load-scenario', ('"{0}"' -f $slopScenario),
    '--scenario-edit-roundtrip', '--headless-output', ('"{0}"' -f $slopOutput))
$slopProcess = Start-Process -FilePath (Resolve-Path 'build/komapedit.exe').Path `
    -ArgumentList $slopArguments -Wait -WindowStyle Hidden -PassThru
if ($slopProcess.ExitCode -ne 0 -or
    !(Select-String -LiteralPath $slopOutput -Pattern '^result=PASS\s*$' -Quiet)) {
    throw "Scenario round trip failed, exit code $($slopProcess.ExitCode)"
}
```

| 受影响范围 | 同一进程启动方式所用模式 | 通过证据 |
| --- | --- | --- |
| 加载、元数据及 Scenario | `--headless-load-scenario`，`--debug-headless-scenario-lifecycle`，`--headless-load-map`，`--debug-headless-source-anchors` | `scenario_preview=loaded`、`scenario_edit_roundtrip=PASS`、直接打开与候选一致、迟到结果丢弃、源锚点及状态转换。Scenario 模式传 `$slopScenario`，Map 模式传 `$slopMap`。 |
| 编辑与 Include | `--debug-headless-edit-roundtrip`，`--debug-headless-include-delete`，`--debug-headless-include-replace`，`--debug-headless-distance-edit-batch`，`--debug-headless-insert-edit` | 正常批次完整 reparse、旧哈希冲突专门断言、源保持、撤销/重做/连续应用、非目标语义与磁盘基线。真实输入使用内存操作。 |
| 键、列表、Section | `--debug-headless-repeater-key-edit`，`--debug-headless-other-track-key-edit`，`--debug-headless-station-list-edit`，`--debug-headless-section-edit-batch`，`--debug-headless-signal-aspect-columns` | 正常与冲突批次、动态列、稳定 ID、Glare、缓存数据、原始源码保护。若真实地图缺某专用模式所需的元素，以既有 CTest 中的精确夹具证明该分支，并记录该模式的前置条件。 |
| 帧与可见性 | `--debug-headless-plan-bench`，`--debug-headless-scene3d-bench`，`--debug-headless-scene-camera-transfer`，`--debug-headless-table-cache-bench` | 非空几何/模型/缓存、2D/3D 选择及跨视图一致、表行与列指纹和同等负载性能。构建/运行时设备及视效验收保留人工观察项。 |

### 性能与交付判定

- 真实路线统一 `--unit-distance 25`。编辑基准每种 `--scene off` / `--scene on` 使用 `--debug-headless-edit-bench` 和 `--repeat 5` 各跑三个独立进程。检查 `hot_edit_queue_contract`。在 GUI 刷新批次加 `--ui-frames`，分别记 `ui_frame_cpu` 与 `submit_to_publication`。
- 打开路径使用 `--debug-headless-open-bench`。Plan/Scene 用 `--profile-stages` 定位阶段，保持同样的窗口、帧数、相机、交互模式和适配器。桌面场景的基线按当前 100 m / 1200 m 窗口、300 帧和 16.67 ms CPU 帧 p95 预算。表格基准使用原有冷/热阶段与帧负载。保留原预算，输出 median、p95 及对应的样本和工作量。
- 比较编辑边界规划、Include 访问次数、缓存淘汰、表行重建和场景帧的直接计时。性能结果要对应等价的有效工作，原有预算超限仍按失败记录。
- 最终核对生产行数、公开头及 ABI、DLL 打包、目录范围、六语、Markdown 链接、UTF-8/换行和 `git diff --check`。报告已证实问题、排除条目、实测结果、基线缺陷及需人工查看的六语、DPI、布局、拖动与拾取结果。各批次新增行数以可验证的正确性或成本改善说明。

采用 [Slop Fix](.agents/skills/komapedit-slop-fix/SKILL.md)、[Debug 与 headless 验证](.agents/skills/komapedit-debug-headless-validation/SKILL.md)、[文档编写](.agents/skills/komapedit-write-docs/SKILL.md) 和 [文档核对](.agents/skills/komapedit-doc-sync-validation/SKILL.md)。按改动模块结合项目的 [技能索引](AGENTS.md#project-skill-index)。

本轮文档提交说明建议为 `Docs: Plan verified slop fixes across komapedit`。
