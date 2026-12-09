# komapedit slop-fix 复核与实施计划

2026-12-08 · 基线提交 c2db6a9ea10685b0a3e41cba2edf33827616d923 · dev

## 结论与施工范围

复核确认了一处原报告低估的严重问题。Map 解析器把对象键计入参数数量，有些无键方法通过校验后却只用圆括号内的参数。少一个实参的输入可以进入 Beacon、Lighting 和 Irregularity 等固定参数处理器，触发越界读取。先替换校验与分派之间的参数契约，再删依赖旧契约的防御分支。

另有三条应优先处理。资源列表草稿可能在 Save 后继续使用旧磁盘哈希。3D 模型导出用错误字符串判定成功，参考网格投影也无法表示渲染结果。单条他轨路径的构建绕过了场景构建共用的矩阵形状校验。触发条件和验收列在下文。

计划对照[审计总报告](local_docs/slop-audit-A/slopA-261208.md)及[两轮分报告](local_docs/slop-audit-A/slop-audit-A-subagents)。总报告 §4 实际列出 A-1 至 A-12、C-1 至 C-31 共 **43 项**，§5 列出 B-1 至 B-18 共 **18 项**。两处引用同一问题时共用一个修复。§6 的 22 个轻微主题另有处置表。

本轮交付为本计划。实施保持 C++17、三个运行组件、现有 DLL ABI、六语言 UI、设置文件契约和编辑队列。生成的 BVE 语句遵循官方格式，现有兼容形式按合规矩阵分别处理。行为差异需要决策的范围列于「兼容性决策」。

## 覆盖核对

以 `git ls-files` 为清单，与 `CMakeLists.txt` 的源文件表和两个分报告轮次的覆盖表交叉核对。全文件扫描以连续 160 行为单位，覆盖异常、分支、边界转换、所有权、并发、缓存、I/O 和循环热点。另在 C++ 实现和头文件中比对重复代码块，按具体调用者、构造者和失效路径复核候选。大文件中的解析、校验、写回、基准和测试入口全部进入扫描，证据表引用了展开检查的当前源码。分报告用于定位候选和原覆盖范围。

| 清单范围 | 文件 | 物理行 | 复核重点 |
| --- | ---: | ---: | --- |
| `src/maploader` | 19 | 19,503 | DLL 边界、解析和 Include、语义与快照、编辑事务、Scenario 和解码 |
| `src/main_window` | 62 | 51,085 | 入口和运行时、加载与水合、工作副本、交互、设置、Debug 诊断和导出 |
| `src/canvas2d` | 14 | 7,104 | 平面和剖面、重投影、抽稀、命中、背景和缓存 |
| `src/canvas3d` | 29 | 13,669 | 场景数据、渲染及内嵌 HLSL、模型和纹理、工作线程、相机与编辑 |
| `src/table` | 10 | 6,576 | 行缓存、查找、编辑草稿、联动和 Debug 基准 |
| `src/shared` 和 `src/model_loader` | 6 | 1,376 | 自轨与他轨采样、游标和 checkpoint、Assimp 边界与分配释放 |
| `include` 和 `komapedit.rc` | 13 | 5,508 | 公共 ABI、链接规则、数字边界、本地化、资源与计时 |
| **自有 C++/RC 源码** | **153** | **104,821** | 96 个 C++ 实现、56 个头文件、1 个资源脚本。含随 Debug EXE 编译的诊断代码 |
| 测试源文件 | 8 | 17,506 | `src/**/tests` 的 7 个 C++ 文件及 `tests/cli_contract.ps1`，单列 |
| 构建、发行和维护源码 | 10 | 911 | 根目录脚本和 `CMakeLists.txt`、`cmake/`、`icons/` 工具，单列 |
| **合计** | **171** | **123,238** | 866 段。第三方、生成文件、数据夹具和图像资源不计入源码清单 |

按文件单列 Debug 命令和诊断实现时，CMake 门控的 12 个实现文件及 `debug_headless.h` 为 13 个文件、22,887 行，其余核心源码基线为 140 个文件、81,934 行。施工前后沿用这一统计口径。

两轮分报告均漏列了 [map_load_pipeline.cpp](src/main_window/map_load_pipeline.cpp) 的完整覆盖，以及根目录构建和发行批处理、依赖安装、图标生成工具、Pi 启动脚本与 `tests/cli_contract.ps1`。本轮补查了加载状态机、Scenario 重读、Preview→Edit 合并以及这些脚本的成功和失败路径。`scene_shader_source.h` 已在分报告覆盖表内，同时纳入本次扫描。所有 103 个跟踪的 `.cpp` 都能在 CMake 找到。模块按功能拆分、现有设置格式约束、精确版本的 DLL 符号绑定和 C ABI 输入校验继续作为基线。

### 现有构建与运行证据

| 检查 | 本轮证据 |
| --- | --- |
| 工作区 | 审计起点为干净的 `dev`。`local_docs/` 是现有本地输入。 |
| 编译器静态检查 | 从 Ninja 编译数据库取自有 TU 的编译参数，用 TDM-GCC 10.3.0 执行 `-fsyntax-only` 并打开重复条件/分支、逻辑运算、类型范围、缩进和恒定比较警告。Debug 108 个编译项、`NDEBUG` 89 个编译项均通过，共 103 个不同的 C++ 文件。`NDEBUG` 这组是语法检查。 |
| Debug 加载 | 现有 `build\kme-cli.exe debug load-scenario` 加载指定 Scenario 的第 0 个 Route，得到 `scenario_preview=loaded`、`result=PASS` 和退出码 0。检查了 Scenario 与入口 Map 的前后 SHA-256，均一致。 |
| 启动器参数 | 用本机 `CommandLineToArgvW` 对照 `command_line_tail()` 转发前后。四组覆盖真实场景路径、引号、带空格的尾随反斜杠路径、空参数和报告示例，子进程参数与原始解析结果逐组一致。 |
| CTest 与构建 | 本轮 `ctest --test-dir build -C Debug -N` 确认登记 7 项。原审计记录普通 Debug 增量编译、CTest 7/7 和 CLI 契约通过。本轮只读运行用现成 Debug，缓存为 `BUILD_TESTING=ON`、`KOMAPEDIT_STRICT_WARNINGS=OFF`。 |
| GUI | 本轮无自动点击测试。 |

## A 类复核：冗余防御与错误处理

| 条目 | 现场判断 | 实施动作与验收 |
| --- | --- | --- |
| A-1 | **成立。** `maploader_edits.cpp:568–601` 用异常把可预期的“需手写里程表达式”折叠成空串，连同其它标准异常一并吞掉。 | **直接替换。** 选定并清洗源表达式一次，显式识别预定义 `distance`，只有该语义分支需要手工输入。其余正常计算原有安全加减项或追加差值。用 `distance-edit-batch` 验收手填、自动建议、负差值和原表达式保真。 |
| A-2 | **部分成立。** `maploader_semantic.cpp:92–163,604,681,747,761,1099` 的 span 和字符串来自同一 DLL 的 builder 及插入假快照，确有层层复检。`SemanticWriter::value` 的 `default` 会抛错，`KV_INDEX_NONE` 也有实际含义。 | 在正常和插入快照各自的构造点建立相同的 arena、span 和空引用契约。语义 writer 直接读构造完成的内部视图。保留 C ABI 入口校验、合法的来源哨兵以及外部字段校验。比较已提交、候选和非目标语义指纹。 |
| A-3 | **部分成立。** `EditSourceRef::valid()` 只判断哨兵。`maploader_identity.cpp:60,68` 和 `maploader_snapshot.cpp:122,694` 又检查同一个索引。 | 检查语句追加、Include 合并位移和重解析后的身份回填。将无来源只在解析该引用的入口处理一次，已解析的 `ParsedStatement&` 传给身份和水合代码。覆盖旧来源哨兵、同一文件多次 Include 和保存后的稳定 ID。 |
| A-4 | **成立。** `new_element_wizard.cpp:1585–1593` 的序号仅来自 App 自建消息账本。`editable_list_drafts.cpp:865–879` 已给出 `offset >= 1` 且 `count <= values.size()-offset`。 | 删除两处内部极限分支。验收插入序次超过 9 后的回放、已有草稿重放、Signal 主行和眩光行 Append。保留合法的列可见数和字段边界。 |
| A-5 | **成立。** `background_image.cpp:702–729` 在 WIC 解码处理之外，对一次路径拷贝单独捕获 `bad_alloc`，此前旧图状态已经释放。 | 直接赋值并去除局部异常吞并。让解码/上传的已有错误结果负责诊断。核对有效图片、替换失败、历史图恢复和亮度调整的现有状态转换。 |
| A-6 | **成立。** `app_dialogs.cpp:313–341` 把 COM 失败和取消都变成空路径，`choose_windows_file` 的错误检测也仅 PNG 调用使用。 | 与 C-13 合并。在对话框边界区分已选择、用户取消与平台失败。失败携带操作和 HRESULT/扩展错误码交给现有日志与状态路径，取消为正常空结果。 |
| A-7 | **成立。** `canvas3d_put_between.cpp:517–588` 的第二段宽 catch 包着基础模型、预览缓冲和实例的修改。 | **直接替换 UI 发布段。** 先校验序列和 generation，解析目标位置并准备提交时所需的资源。更新与活动实例共用的 GPU 缓冲前完成可能失败的 CPU 步骤，成功后一次发布实例、`completed` 和预览键。正常帧继续复用可写缓冲，保留前一有效预览与 worker 异常转译。以已有故障注入验收失败、重复预览、取消和重试。 |
| A-8 | **部分成立。** `canvas3d_scene_edit.cpp:603–617` 的饱和/整场重数在热路径。`scene_repeater_instance_count()` 的限制是**每段**，总数由生命周期建立。 | 使用同一计数所有者维护精确的 `total-old+new`，保持单段更新 O(1)。批量替换仍由 `count_scene_instances()` 建立总数。对扩张、缩短、撤销和完整重建验证增量与全量相同。 |
| A-9 | **成立。** `map_snapshot_hydration.cpp:413` 与 Inspector 通过 `set_repeater_structure_keys` 成对生成键。`datatable.cpp:766–795` 把序列编码进字符串列又读回来，缺键时静默给出空序列。 | 让有类型的顺序键集合成为水合、预览和 Inspector 的共同数据，表格从同一集合格式化。沿现有 `TableRow` 布局时，只在水合点一次确定整数和索引契约，调用点直接访问。验收带空格、含逗号、多键缩短、`End`、链续接和撤销。 |
| A-10 | **成立。** `maploader_runtime.cpp:145–162,296–315` 中非空句柄和字符串只能来自已绑定 DLL，成功绑定后其生命周期到进程退出。 | 四处释放按 `kv_edit_replay_free` 的方式直接调用匹配的 free，保留空对象入口和加载时的必需符号、版本检查。CLI 分配/释放及缺 DLL 错误契约通过。 |
| A-11 | **成立。** `touch_input.cpp:288–325` 将 `WM_POINTER` 消息已经是屏幕坐标的 `lParam` 再做 `ClientToScreen`。 | DOWN/UPDATE/UP 以消息屏幕坐标处理位置。CAPTURECHANGED 直接取消对应触点，按已登记指针和实际类型管理生命周期。人工验证偏移窗口、负坐标显示器、DPI 变化、抬起/捕获丢失。 |
| A-12 | **成立。** `ui_elements.cpp:98–154`、`gui_common_utils.cpp:152` 同时用严重度枚举、消息前缀和源文件启发式，重复解析本地日志。 | App 本地调用传枚举和纯消息，源位置由宏提供。DLL 现有字符串回调仅在转发边界解析一次。保留控制台输出格式、日志筛选、计数、次序及诊断快照修订。 |

窗口指针与对话框错误依据平台契约。[WM_POINTERUPDATE](https://learn.microsoft.com/en-us/windows/win32/inputmsg/wm-pointerupdate) · [WM_POINTERUP](https://learn.microsoft.com/en-us/windows/win32/inputmsg/wm-pointerup) · [CommDlgExtendedError](https://learn.microsoft.com/en-us/windows/win32/api/commdlg/nf-commdlg-commdlgextendederror)

## C 类复核：正确性、重复与成本

| 条目 | 现场判断 | 实施动作与验收 |
| --- | --- | --- |
| C-1 | **成立，存在行为决策。** `canvas_export.cpp:40–55` 对所有硬件失败尝试 WARP，`win32_dx11_bootstrap.cpp:127–134` 仅对 `DXGI_ERROR_UNSUPPORTED` 尝试。 | 使离屏入口保留创建阶段和 HRESULT，失败能定位硬件或 WARP。先按 B-17 记录当前触发条件。按「兼容性决策」确认是否统一触发条件，分别覆盖硬件成功、不支持、其它失败和 WARP 失败。 |
| C-2 | **成立，报告修法需替换。** `canvas3D.cpp:52–61` 以 `error.empty()` 判断成功，`canvas3d_d3d_resources.cpp:682–684` 有无错误文本的失败出口。`canvas3d_scene_render.cpp:997–1039` 的 `nullopt` 同时表示成功渲染且无参考网格投影。 | **直接替换模型 render→capture 契约。** 一次调用明确给出成功状态和可选网格投影，实际失败给出原因。GUI 允许空模型预览，CLI 模型导出要求有效模型和成功渲染。测试网格开/关、非法尺寸或目标创建失败、正常 PNG 和失败无新 PNG。 |
| C-3 | **成立。** `canvas3d_scene_render.cpp:194–207,759–767,859–917` 丢弃多种上传/绘制失败，`drawn_instance_count` 按 Ready 状态加，可能计入未绘制实例。交互模型预览也丢弃 `render_error`。 | 与 C-2 一起明确可选内容、核心渲染和交互反馈的结果。核心导出失败返回带阶段的错误，交互用场景日志按资源和操作去重，实际绘制后累加计数。缺失普通资产依现有模型诊断显示，避免逐帧刷日志或重试。 |
| C-4 | **成立，触发链有静态证据。** `editable_list_drafts.cpp:402–403,595` 缓存初始化哈希，`edit_ledger.cpp:1893–1929` 发布 Save 时清账本且留干净草稿，`maploader_edits.cpp:7071,8720–8724` 用新磁盘基线对比。未改值的活跃编辑器允许 Save。 | **替换草稿中的哈希所有权。** 已落盘行在提交候选账本时按当前 typed target 取基线。尚在账本的条目保留原守卫，新的资源行插入使用 DLL 当前基线。对照 `creator_messages.cpp:182–188`，覆盖更新、删除、重排和 Signal 附属行。复现 Apply→打开干净编辑器→Save→修改→再次 Apply，以及外部改动仍被拒绝。 |
| C-5 | **排除报告的参数损坏。** `cli_launcher.cpp:24–33,57–60` 仅找到 EXE token 结束点，原始命令行后缀原样拼接。子进程按 `CommandLineToArgvW` 解析参数。原报告的引号样例在单独解析时已经改变参数边界。 | 保留原样转发。将本轮 Windows 解析器对照作为验收证据。后续启动器发生改动时复用同一检查。 |
| C-6 | **成立。** `cli_map.cpp:398–421` 启动后台线程后立即等待，且在线程中复制同线程的 DLL 错误。 | 在 CLI 会话线程顺序调用 dry run、memory Apply 和 Save。DLL 失败立即读取本线程错误。验证分组变更、报告视图生命期、退出码和重定向，GUI 的后台队列保持独立。 |
| C-7 | **成立。** `maploader_parser.cpp:441–468` 每个 Include seed 拷贝包含整份源文本的 `source_overrides`。读侧贯穿子文档和列表，写入发生在规划/提交阶段。 | 由解析根持有一份不可变的覆盖集合，任务借用同一只读视图，等待生命周期延伸至所有任务结束。把应用候选和 Save 的基线更新留在拥有者。合并同一 child 的重复规范化，验证 Include 顺序、变量、rand 重放、覆盖可见性与诊断位置。 |
| C-8 | **成立，范围扩大到严重问题 N-1。** `maploader_parser.cpp:1086–1087,1136–1147,1194–1241,2002–2006` 中键计数后，`Train.Add` 的三实参带键形态可过校验，分派不生成定义。足四实参再带键会从现有参数数量检查退出。Section 的输入校验也混用了两种计数。 | 在同一方法规则中明确键策略与实际参数消费。`Train.Add` 的无意义带键分支改由入口给出诊断。Section 和现有兼容形式按 N-1 与合规矩阵处理。 |
| C-9 | **成立。** `maploader_semantic.cpp:871,1434,1640` 三套分派。`maploader_edits.cpp:2456,6072,8535` 另维护重复行族，`maploader_internal.h:1280` 已有类型化行族 visitor。 | 先用现有 visitor 统一候选和已提交行遍历，保留原分组、顺序和 station/glare 特例。每个行族保留一个描述用于既有字段校验与 update/insert 语义操作，显式表达各自支持的操作。字段表复用既有定义，完整运行 typed 编辑契约。 |
| C-10 | **成立，分派策略与告警需分开。** `maploader_parser.cpp:2431–2472` 与 `own_track_transition_linkage.h:47–89` 处理同一 pending/consume 语义，编辑路径另记录 orphan。解析器当前仅对缺少前置的消费语句告警。 | 用同一个配对状态及方法分类，解析器维持现有告警集合，编辑/预览继续消费配对和 orphan。校验同里程源码顺序、Include、顶替、结尾未配对和单参数 Curve.Begin。扩大告警范围按「兼容性决策」处理。 |
| C-11 | **部分成立。** `own_track_geometry.cpp:535–544` 的数值直接赋值符合官方 `Curve.SetGauge(value)`、旧名 `Curve.Gauge(value)`、`Curve.SetCenter(x)`。无键零实参已被 arity 拒绝，数值槽接受 `null`，且非法对象键可代替实参。 | 合并到 N-1 的源边界。合法 Gauge/Center 保持按当前里程生效。定案后处理现有显式空值兼容，采样器维持数值模型。 |
| C-12 | **成立。** `track_event_cursor.h:47–55` 对每个 Continue 回扫，连续 m 条的总扫描是 O(m²)。半径、坡度和 Cant 均使用。 | **直接替换回扫实现。** 对单调游标只维护最近显式值位置。checkpoint 恢复时种下索引，一次初始化即可。保持同里程顺序、没有显式先导值时的默认值和半径过渡锚点。用长 Continue 序列核对访问次数线性、投影和重用前缀逐点相等。 |
| C-13 | **固定缓冲与静默报错成立。** `app_dialogs.cpp:89–133` 绑定 `MAX_PATH`，对话框缓冲不足返回 `FNERR_BUFFERTOOSMALL`。端到端长路径另受 Win32 平台配置和下游接口约束。 | 与 A-6 共用平台错误结果，移除固定 260 字符输出缓冲的限制。验收同一过滤、初始目录、默认扩展名、保存覆盖确认、取消和超过 260 码元的选择。可选择与可加载/保存分别验收。 |
| C-14 | **成立。** `canvas2D.cpp:195–220,1464` 和 `canvas2d_primitives.cpp:176–217` 三处 0.45 px 里程抽稀。Pan 先预抽再绘制抽稀，缩放时两者可在一帧内读到不同 scale。 | 一个抽稀算法，缓存持有其实际 scale，绘图阶段明确消费抽稀结果或全点输入。保留数据查询用的精确矩阵、端点和原有裁剪。比较平移、缩放、适配和导出的线段/像素。 |
| C-15 | **成立，两个模式的呈现语义有差别。** `canvas2D.cpp:131–172` 与 `canvas2d_alignment.cpp:173–207` 的区段、Continue 继承、`i/bt` 和标签决策分叉。 | 先用同一源顺序的半径事件得到可验证的区段和所有者。显示/编辑分别选择现有标签精度和草稿可编辑规则。先以端点、半径、选中 ID 和视图结果做对照，统一显示范围需得到兼容性决策。 |
| C-16 | **成立，等距语义有差别。** `canvas2D.cpp:1066–1071`、`canvas2d_alignment.cpp:817–822`、`profile_plots.cpp:347–393` 都优先选中，但 `<` 和 `<=` 分别保留先到和后到。 | 共用距离和选中排序规则，调用处保留现有等距顺序、热点半径和可见性条件。测试同点重叠、等距离交叉、选中比普通更远、平面/纵断面一致导航。 |
| C-17 | **成立，C++ API 边界缺陷。** `canvas3d_scene_data.cpp:54–72,75–87,997–1008` 的单条路径方法绕过 view 校验，取第 0、1、2 列。列数小于 3 或缓冲短会读越界。 | 用同一个经校验的矩阵视图和路径构造，先查乘积和底层缓冲，再要求至少三列。无有效点时返回带原键的空路径。覆盖空矩阵、列不足、缓冲短和正常的 XY/高程/轨距输出。合法输入无二重校验。 |
| C-18 | **成立。** 若干 Debug 入口手动复制 App 编辑加载状态。`map_load_pipeline.cpp:435–451` 已有 `adopt_headless_map()`，`edit_registry_loaded_` 取 `LoadResult.full_edit_registry`。 | 直接复用现有入口。逐个核对手写块用的 edit profile、里程范围、采样间隔和 replay 标志，混合裸 handle 的路径先封装已有 `LoadResult`。对比装配后标志和报告。 |
| C-19 | **成立。** `headless_entrypoints.cpp:2276–2630` 同构的 Curve/Gradient 配对断言重复展开。 | 用参数表驱动测试的准备和断言，保留每个用例原有名称、编辑方向、期望配对和不同的字段断言。生产链接规则不进入生成预期值的测试路径。 |
| C-20 | **成立。** `debug_headless.cpp:5596–6077` 的 Include 目标、磁盘对照、stale/dry/apply/reset/commit 流程部分重复，import-create 共享部分准备工作。 | 复用 typed 目标收集和中间状态检查，命令各自保留删除、替换和导入的预期、输出键、退出码及 commit 范围。 |
| C-21 | **成立。** `debug_headless.cpp:285–343,775–847` 重复汇总同一批几何矩阵和他轨哈希。 | 共用摘要计算，保留两种命令既有输出字段、采样阶段和时间边界。对比同一路线、同 profile 的行数、finite 位和 hash。 |
| C-22 | **成立。** `debug_headless.cpp:392,516,2459,4545,10222` 多套 arena 引用读法的失败语义不同。 | 用已有 `snapshot_text` 一类检查入口读取同一 ABI 视图，区分合法空值和坏引用。预期失败契约明确捕获失败；正常路径给出字段位置。 |
| C-23 | **成立。** `headless_entrypoints.cpp:117–123` 将 DLL 失败视作空文本，分散的读字节函数也有类似语义。 | 复用 `read_headless_file_bytes` 和严格的源码读取，使用现有 UTF-8 路径转换。显式区分读不到与读到空文件。合并重复的 `source_hash_for_path` 查询。比较写回检查前后的原始字节。 |
| C-24 | **成立。** `distance_resolution_workflow.cpp:13–74` 复制大量 GUI 头和一个该 TU 不用的 Win32 backend extern。 | 删除经使用点和两种构建验证的依赖。每个使用 std/Win32 声明的 TU 直接包含其拥有头。 |
| C-25 | **成立，报告数量需以编译验证为准。** main_window 的 linkage 和全量 GUI include 块、table 的 `<windows.h>`/`<system_error>` 存在复制。 | 按 TU 清理无使用的头，保留宏、模板和直接依赖。Debug 和 Release 构建通过，避免给 `kme.h` 扩大隐式依赖。 |
| C-26 | **部分成立。** `kme.h:158–194` 中 `std::isspace` 与显式四字符修剪的集合不同，逐字节 ASCII 小写实现可以复用。 | 合并等价的小写和同语法修剪，保持各入口原有空白、编码、高位字节与路由键规则。测试制表、换页、带高位字节和空值。 |
| C-27 | **部分成立。** `app_settings.cpp:297–343` 校验十进制语法，`gui_common_utils.cpp:223–236,448–462` 和 Inspector 的数值文本来自不同入口。 | 提取真正相同的有限数转换，保持 INI 的十进制、范围、异常与失败语义，以及 GUI/CLI 已支持的文本。仅在文法/locale 的不变量可证时删异常分支。覆盖指数、范围、尾随字符、负零、十六进制语法边界。 |
| C-28 | **成立。** `maploader_edits.cpp` 生成 `resource-list-header-mismatch:`，`edit_ledger.cpp:1422–1425` 独立硬编码，报告把前者目录写错了。 | 共享错误前缀及 kind 到语言 key 的映射，复用 `edit_diagnostics.h`。保持公共 ABI 和英文诊断文字、六语言状态。 |
| C-29 | **成立。** `edit_ledger.cpp:393–396,546–549,770–814`、`map_edit_queue.cpp:283–286` 和 Preview→Edit 发布处多份重置/全场景作废。 | 由状态拥有者收敛真的相同的失效动作。Undo/Redo/Save/Revert 触发点按当前契约调用，保留相机/模型和触发重建的不同条件。 |
| C-30 | **成立，属于契约文档。** `own_track_geometry.cpp:474–492` 用同下标复用投影，`own_track_geometry.h:59–72` 没写事件前缀的逐索引对齐。 | 补全同序、同里程和 checkpoint 前相同事件前缀的要求。把 C-12 前缀恢复的边界验收放在同一批。 |
| C-31 | **成立，依据阶段契约。** `maploader_edits.cpp:5732–6649,7054–8330` 中候选语义、差异比较、补丁定位和写回前全量验证状态相互跨越。`headless_entrypoints.cpp:933–2915` 将许多独立断言放在单入口。 | 在 C-9 统一行族后拆开既有阶段，优先把物理目标确定、补丁构建和候选语义验证的输入与产物一次表达。按测试主题拆分 new-element 巨型入口，保留时间阶段、失败优先级、ABI 报告与命令输出。 |

参数首 token 与后续参数的语义依据平台文档。[Windows 参数解析](https://learn.microsoft.com/en-us/cpp/c-language/parsing-c-command-line-arguments?view=msvc-170) · [CommandLineToArgvW](https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-commandlinetoargvw)

长路径的进程与系统条件见 [Win32 最大路径长度](https://learn.microsoft.com/en-us/windows/win32/fileio/maximum-file-path-limitation)。

## B 类复核：文档与当前实现

开发者指南受影响的内容在 `docs/dev.md`、`docs/dev_zhcn.md`、`docs/dev_zhtr.md`、`docs/dev_jp.md`、`docs/dev_ko.md` 同批同步。用户可见的 BOM 说明在两份 README 同步。实施后再根据最终函数和状态更新源地图。

| 条目 | 现场判断与应改文字 |
| --- | --- |
| B-1 | **成立。** `docs/dev.md:294` 把平移归给 `relocate()`。`maploader_geometry.cpp:190–201` 负责排序和维护他轨范围，坐标采样和投影交给 shared 几何。 |
| B-2 | **成立。** `docs/dev.md:315` 改为实际使用的 `editable_row_semantic_container()`。若 C-9 已合并此函数，引用合并后的 owner。 |
| B-3 | **成立。** `docs/dev.md:325` 引用的 `validate_insert_method()` 应为 `validated_insert_method()`，默认方法由 `insert_method_or_default()` 决定。 |
| B-4 | **成立。** `docs/dev.md:319` 写出 `KvEditChange.flags` 的环境不匹配和 Repeater change-point 两个确认位。 |
| B-5 | **表述需精确。** `maploader_edits.cpp:4616–4625,4884–4892` 同一消息含主错误及可用的回滚错误文本，另有回滚完成状态。 |
| B-6 | **缺少上层编排。** `docs/dev.md:329` 先写 `plan_staged_edit_batch()` 的列表 Load 阶段和剩余变更重放，再写 `build_edit_report()` 与 Save 的职责。 |
| B-7 | **成立。** `include/maploader_snapshot.h:671,789–801` 中控制点属于 `KvMapSnapshot`。Scene geometry 快照拥有轨道几何及独立的失效生命周期。 |
| B-8 | **成立。** `maploader_runtime.cpp:49–105` 区分 LoadLibraryExW 的 Win32 文本、缺失符号和 API 版本不匹配。文档写出三种诊断。 |
| B-9 | **成立。** `sample_matrix_track_point()` 实现在 `canvas2d_marker_cache.cpp:195–198`，从 `canvas2D.cpp` 源码地图条目移到实际 owner。 |
| B-10 | **成立。** `profile_plots.cpp` 的 `render_profile_plot()` 绘制纵断面、高程、站点和坡度标注/可编辑标记。更新 `docs/dev.md:481`，去掉英文及翻译中未实现的限速和填充。 |
| B-11 | **源码地图漏项。** 给 `datatable.cpp` 加共享单元格菜单、文字换行和 `TableFindState` 普通搜索，未用键专用搜索仍归 `datatable_find.cpp`。 |
| B-12 | **归属表述需精确。** `table_navigation.cpp` 主持查找、定位和高亮，Repeater End/change-point 匹配来自 linkage 和缓存，删除菜单由 `datatable_route_tables.cpp:640–660` 提供。 |
| B-13 | **清单遗漏。** `typed_snapshot_tests.cpp` 的 `slop` 入口另有 `repeater_section_field_rejection_contract()`。在构建测试段列齐五组。 |
| B-14 | **部分成立。** `debug_headless.cpp:245–347` 检查快照调用结果并报告矩阵 finite/hash/shape 摘要。camera-transfer 在一次构建后比较起点与跳转位姿（`12120–12180`）。按实际断言改说明。 |
| B-15 | **成立。** `typed_edit_headless::Field/Change/Report` 是普通数据结构，`Batch` 持有调用期视图所需的字符串。描述数据持有者和报告复制点。 |
| B-16 | **成立。** source-anchor 和 edit-roundtrip 核查位置、目标和重读，Include stack 的明确核查出现在其它模式。顺带把未知字段断言的归属指向 typed edit 契约。 |
| B-17 | **成立。** `docs/dev.md:766` 按 C-1 区分 GUI 与离屏 WARP 的现有触发条件。若已统一行为，文档写实施后的条件。 |
| B-18 | **说明缺前提。** `maploader_core.cpp:278–315` 和 `scenario_route.cpp:59–85` 只在 BOM 分支识别实际 UTF-16 文件。无 BOM 的 UTF-8/CP932 分支保持既有读法。README 补上项目 UTF-16LE/BE 读取需要 BOM。UTF-8 的 121M 场景属于正向加载验证。 |

## 补查发现

### N-1 · 严重 · Map 校验参数数与分派使用数不一致

`maploader_parser.cpp:991–1008,1136–1147,1194–1241` 默认接受对象键，并把它计入校验数。`dispatch()` 对部分族却交给处理器原始实参数组。`dispatch_beacon` 直接访问 3 项，`dispatch_irregularity` 访问 6 项，`dispatch_light` 按 2 项或 3 项读取。键占掉一个所需位置时，校验成功后访问末项即越界。`parse_map_args()` 只为完全空的括号保留一个内部 null 哨兵，对上述少一个实参的多参数情形无修正作用。该结论来自调用链与数组长度，真实场景只做正常加载。

**直接替换规则与分派接缝。** 将每个规则的键来源和消费的参数形状作为一份契约。官方无键方法按显式实参数判断，官方有键方法要求相应对象键并按其余实参数判断。需要兼容的首实参键形式由指定族显式接受。现有 `tests/simplemap.txt` 的 `Station.Put('a')`、`Structure.Put('pole', …)` 是兼容样本。校验后交付同一份通过校验的参数视图，消除“一套数组校验、另一套数组派发”。保留 parse order、距离、BOM/编码、来源记录、已有空值/重载语义及编辑器生成的官方形式。

优先用 typed snapshot/Edit 契约分别覆盖固定参数族的官方正例、缺参数、带键且少实参、既有的有键族以及保留的首实参键兼容。非法输入应产生带源位置的诊断并跳过无效语义行，后续合法语句继续解析。扩大对旧输入的诊断与拒绝范围前，按下文的兼容性决策处理。通过后再移除分派器里确由同一入口保证的补判。

### N-2 · 新建文件的失败原子性

`app_dialogs.cpp:273–305` 先用 `CREATE_NEW` 发布最终文件名，再写内容。写失败或短写会留下已创建的目标。若写成功而 `CloseHandle` 失败，错误分支还会使用之前记录的 `ERROR_SUCCESS`。`element_inspector_data.cpp:443–467` 的下次重试会看到已有文件。

用同目录暂存、写完整、关闭后以 Windows 同卷**无覆盖**发布直接替换该段。失败只清理当前操作创建的暂存文件，诊断保留实际失败阶段和 Win32 错误。新建的文件全部落地后再进入既有打开或引用流程。针对短写、关闭/发布失败和目标被并发创建验证无残留、已有文件未改写、成功文件与预期编码和行尾逐字节一致。

### N-3 · Scenario 打开重复读取和候选所有权

`map_load_pipeline.cpp:241–303` 先探测文件头，再加载 Scenario 快照，再调用 `kv_resolve_scenario_routes`。`maploader.cpp:390–441` 两条后续入口都解析全文。打开一次形成两份对同一文件的观察，候选数组从分配到手动释放之间还有可抛异常的拷贝。快速类型探测只读文件头，重复的是随后两次全文解析。

打开时取一次已水合的 Scenario，将其现有 Route 行按顺序映射为候选。复用已有路径转换和词法解析语义，仍验证全部候选为常规文件，保持无 Route、失效 Route、单候选和多候选的现有交互。CLI/Debug 候选 API 的外部 ABI 保持原样。对比同一场景的路径、候选次序、history 与 Preview→Edit；场景文件在操作中变化时，预览和候选基于同一快照。

### N-4 · 构建脚本的重复职责

`build_dev.bat:5–53,65–93` 与 `build_release.bat:5–53,61–89` 复制输出布局、工具链、DLL 检查、许可复制和通知。保留两个用户入口，将这些实际共有的步骤收进一个批处理。Debug 测试和 Release 的分发检查由其对应 profile 执行。用各自的原命令跑通成功退出、构建失败退出和运行目录验证，保留现有依赖设置和成功提示。发行清理工具只在隔离的打包输出测试。

## 轻微条目处置

此表对应总报告 §6 各主题，纳入批次验收。标为保留的分支有边界证据、属于现有支持契约或只有排版差异。体量与严重度只决定先后。

| §6 | 已核事实与实施动作 |
| --- | --- |
| 1 | 一次清理目标平台恒假的 `uint64_t → size_t` 宽度比较、来源正常时的非负计数钳制、Scenario 已重读仍检查空 hash、场景统计字段自赋值及 long-press 弃用坐标。Creator 序号/Signal Append 归 A-4。ID 回绕保护的 sentinel 生产者和消费方一致时删除。`text_preview.cpp` 的默认参数全调用点显式 `true` 后可去掉布尔入口，保留文件读失败。 |
| 2 | 复用 2D 旋转、距离平方和 π 常量，验证现有精度。合并同义的源码哈希查询和相同所有权的空值视图。六个命中转发重载可由范围/类型推导调用取代。扫描器按语法区分引号、注释、分隔符及表达式边界，再复用相同扫描过程。 |
| 3 | Include 同一子路径规范化一次，`put_other` 保留一次查找，Variable.Assign 复用同次求值/修剪结果。逐段追踪 edit raw 字段，找到已规范化的入口后删除二次 trim。route overlay 为单一缓冲/尺寸边界，内部格式化按该契约使用输出。 |
| 4 | 随 A-12 统一日志严重度和来源。Canvas3D 两个来源不再借用别的文件名作为消息前缀。 |
| 5 | 单常量 namespace、独立缩进调整、ID 数字空洞属于排版/外部编号差异。保持已有稳定资源编号。涉及修改块时复位错置的 `EditableListDraftRow` 注释，Debug 大范围缩进随实际流程拆分整理。 |
| 6 | 移除 CMake 已门控的 Debug-only TU 内可证明多余的 `#ifndef NDEBUG`。保留 Debug 专有实现的真实条件与 Release 入口。 |
| 7 | CLI 等待线程归 C-6。核对 `pair_segments` 的消费者，仅要 segments 的调用一次计算所需结果；两类结果都用的调用保留完整的 linkage。 |
| 8 | 源文件显式包含使用的 `<thread>/<chrono>/<cmath>/<array>`，归入 C-24/25。路径文本转换使用同一 Win32 UTF-8 所有者，避免字节和宽字来回转。 |
| 9 | Debug Scenario/CSV 手写规则用于独立预期时，使用小型固定用例和已知输出。生产格式读取复用 typed API。保留测试对权值、列数和编码的独立判断能力。 |
| 10 | 2D 命中和绘制共用当前有效的屏幕坐标结果；按视口和样本范围筛候选再构造右键标签。网格每帧固定一次旋转 sin/cos，测量标签按距离/单位输入变化刷新。复用现有失效键，验收滚轮和平移后的命中以及静止帧成本。 |
| 11 | `refresh_creator_message_table_cache` 仅更新有效缓存或等待下一次构建。`OpenBenchSample` 只存一份相等的时间值，既有报表兼容字段可从该值输出。 |
| 12 | 清理同一帧构造并消费的 pick 引用、draw pipeline、成功 Map 后的 `pData`、内部纹理输出槽及已定宽表格的重复守卫。外部 D3D、WIC、模型、枚举、真实异步状态和快照入口仍有各自边界。场景窗口 API 虽检查有限值，有限的大值相加仍能溢出；保留 `scene_far_z` 的数值边界。 |
| 13 | `wrap_table_cell_text` 只应接收水合后的 UTF-8，对仍可传入外部文本的入口使用既有 UTF-8 错误策略。`resource_kind` 的已验证值直接映射，外部错误在 CLI 解析边界报告。移除重复 `unknown error` 的前提是失败来源有明确诊断。 |
| 14 | roundtrip/new-element 依步骤和断言族拆分；列表编辑 615 行主循环保留渲染、热点和延迟请求，移出列表专用的分支块；统一可重用的 marker 缓存失效和 Signal 字段范围；用值/生命周期明确的 view 取代 `TableFindRowsView::cell` 临时缓冲指针。命令输出、选择语义、设置键顺序和新建模板保持现有契约。 |
| 15 | 新旧 Debug 入口签名只有在同一组选项穿透三层时收敛，外部命令签名保持。CLI FOV 校验放在参数边界，保留当前有效范围、失败退出码和用户错误。 |
| 16 | C-9/C-31 落地后合并确认重复的 Repeater insert 检查，以及 Station 行的值和 span 解析。Section/Repeater 列计数由水合后的类型化序列决定，施工时一起删重复转换。先证明两次完整语义检查依赖的是同一候选及同一阶段，再删重复。 |
| 17 | `hex64` 路径去 stream 临时分配前用同样的 ID 字节对照；数值格式化按 BVE canonical、显示和兼容用途核对位数、locale、Inf/NaN 和 `-0` 后只合并等价部分。明确移动不再用的 Structure/Irregularity 行，复核索引和顺序。 |
| 18 | 全调用点核对后删未用的内部 `as_number` fallback 形参、`chain_at_distance` 标志、`string_ref` 重载，缩小 `Chain::segment_indices` 访问面。保留跨调用约定有意义的精确里程比较接口。 |
| 19 | 他列车定义文件去重走既有 `normalized_source_key`，先证明大小写、相对路径和 Include 状态一致。定义表与停靠表显示的路径角色不同，继续保留各自显示和跳转行为。free 归 A-10，计数归 A-9。 |
| 20 | `new_file_name_is_safe` 接收 Windows 设备名，统一在新建入口校验保留设备名和有效文件名，含加扩展名仍是设备名的情形。`build_other_train_statement` 通过已解析的源码区间定位参数，替换无界找括号，覆盖跨行注释与原文本。 |
| 21 | 核对 `emit_log_at` 的 noexcept/C 回调边界，合并只做同一错误降级的内部 catch，保留跨边界异常处理。记录 `-0.0` 规范化用于相等值的 hash/缓存键。 |
| 22 | Scenario Route/Vehicle 用显式字段语义替换哨兵与魔法下标，保留顺序及 present 位。通用删除时的磁盘哈希查找归编辑账本 owner，保留列表专用的草稿状态处理。 |

分报告中的补充项一并处置。`edit_benchmark.cpp:141–145,261–262` 使用规范化的记录键和输入拼写的 `map_path`，统一使用已加载记录的路径索引。`model_loader_api()` 本身可能抛出，但现有两处 `ModelDataGuard` 都在加载成功后构造，报告的 destructor 触发首次绑定失败不成立。Debug 的旧 `--headless-*` 拒绝诊断属于现有入口契约，继续保留。

其他轨道在首个通道事件前采用该通道首值，`other_track_geometry.cpp:74–102` 与 kobushi-trackviewer 的轨道初值一致。该行为和里程信息面板的默认取值服务不同输入。保留几何结果，在通道初始化处说明这一约定。[kobushi-trackviewer 的 OtherTrackGenerator](https://github.com/konawasabi/kobushi-trackviewer/blob/master/kobushi/trackgenerator.py#L489-L523)

设备名规则从 Windows 文件名契约取得。[Naming Files, Paths, and Namespaces](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)

## BVE 合规矩阵

本轮使用项目内官方页面缓存，刷新日 **2026-11-13**，距 2026-12-08 为 25 天。施工时按 `komapedit-bve-format-compliance` 再检查日期。子系统实现同时用 `komapedit-develop` 或 `komapedit-fix` 与对应的源码编辑、资源列表、3D、表格、设置技能。核对的缓存页和命令索引见 [BVE 格式基线](.agents/skills/komapedit-bve-format-compliance/references/official-bve-format-baseline.md)。

官方文件头以对应格式名起首，可接无空格的 `:encoding`，省略编码声明表示 UTF-8。komapedit 另外识别有 BOM 的 UTF-16LE/BE，并保留现有 CP932/Shift_JIS 读法。Map 语句以分号结束，`#` 或 `//` 为行注释，元素和方法名按大小写不敏感识别。单引号为字符串，键、距离、变量求值、Include 相对路径与正式加载顺序继续按既有路径处理。列表是 CSV 并用 `#` 注释，Train 与 Scenario 是 `key = value` 文件，使用各自的 `#`/`;` 注释。各格式键、路径、空值和兼容拼写分别按对应页面核对。

| 官方缓存及范围 | 合同与当前差异 | 正反例与保真验收 |
| --- | --- | --- |
| `map.html:53–66,288–300,323–329,345–362,387–396`，`BveTs Map 2.02` · N-1/C-8 | `Beacon.Put(type, section, sendData)` 为三个实参，类型和数据为整数，section 为相对闭塞序号。`Irregularity.Change(x,y,r,lx,ly,lr)` 为六个实参，位移 m、滚动 rad、波长 m。`Light.Ambient/Diffuse(r,g,b)` 各有三个 0–1 值，`Light.Direction(pitch,yaw)` 两个方向量，保留已有一次性与里程 0 的规则。`Section.Begin(signal0,…,signalN)`、旧名 `Section.BeginNew` 使用索引列表，`Section.SetSpeedLimit(v0,…,vn)` 及旧名 `Signal.SpeedLimit` 使用 km/h，速度位允许 `null`。这些命令均无对象键。从正确形态读取、编辑和生成普通 BVE，现有校验缺陷见 N-1。 | 官方正例与旧名，缺实参和非法对象键，Section 非空列表与速度 `null`，重复光源、正常后续行。比较 Preview/Edit 的诊断列位置和后续有效行，保留改动前后的原路径、源码区间及非目标语义。 |
| `map.html:448–472` 和 `train.html`，`BveTs Train 1.01` · C-8/轻微 19、20 | `Train.Add(trainKey,filePath,trackKey,direction)` 四实参无对象键，`Train[trainKey].Load(filePath,trackKey,direction)` 三实参带他列车键。direction 为 −1 对向或 1 同向。两条定义连接他列车文件，文件内 Structure/Sound3d 对应已加载资源键。`Enable(time)` / `Enable(second)` 在当前里程与时刻条件下启用。`Stop(decelerate,stopTime,accelerate,speed)` 四参数，分别为 km/h/s、s、km/h/s、km/h。当前 Add/Load 读取和 Enable/Stop 读写分别已有 typed 路径，Train 定义文件完整编辑仍属 S16。 | 两种定义的相同键/路径解析、非法带键 Add、缺键 Load 和方向。Enable/Stop 测试时间重载、跨行、文件编码、稳定 ID 与修改单字段后重解析。 |
| `map.html:68–122` · C-10/C-11/C-12/C-15 | `Curve.SetGauge(value)` 与旧 `Curve.Gauge(value)` 为一个米数，`Curve.SetCenter(x)` 为一个米数，正值在内侧。Curve 与 Gradient 的 `BeginTransition()` 在当前里程开始。Curve.Begin 支持半径或半径/超高，旧 BeginCircular 是两参数。带超高的圆曲线需要前置 BeginTransition。Gradient.Begin/旧 BeginConst 接一个千分比坡度并结束纵曲线。各 End 为零参，Curve.End 起直线，Gradient.End 起零坡。Curve.Interpolate 为 0/1/2 实参，Gradient.Interpolate 为 0/1 实参，省略继承前次，保持对应插值。现有 parser 还对 Curve.End 检查前置，编辑和解析配对输出用途不同。 | 验证 Gauge/Center 的正向读写和无键零参诊断，单列显式 null 与带键短形式。Curve/Gradient 测试所有涉及的重载、旧名、同里程和 Include 顺序、顶替与未配对。比较 2D、3D 和 DLL 的采样及写回重载/原表达式。 |
| `map.html:123–191` · 他轨几何与 C-17 | `Track[trackKey].X/Y.Interpolate(position,radius)` 同时支持 1/0 实参，距离、偏移及半径用 m，省略由相应通道继承。`Position(x,y[,radiusH[,radiusV]])` 省略半径为 0。`Cant.SetGauge/SetCenter` 各一实参，Gauge 旧名保留。首个通道事件前的采样按当前与参考实现一致的约定。 | 核对首个通道错开、三种插值形态、独立 X/Y、高程与轨距、合法带键读取和后续 2D/3D 轨道身份。矩阵尺寸契约只在 C++ 视图入口证明。 |
| `map.html` 的距离/变量/Include、Structure/Repeater 与 `station.html`、`structure.html`、`signal.html`、`sound.html` · A-1/A-2/C-4/C-7/C-9 | 独立距离为非负实数，预定义 `distance` 取前一当前里程。Include 保有自己的 Map 文件头，保留实现现有环境和源顺序。列表格式头为 `BveTs Station List 2.00`、`BveTs Structure List 2.00`、`BveTs Signal Aspects List 2.00`、`BveTs Sound List 2.00`。Station 为固定 13 列并引用 Sound 键，Structure 两列连接模型路径，Signal 首列为现示键、后续为 Structure 键，空首列眩光行属于前一现示，Sound/Sound3D 为键、WAV 相对路径及可选的缓冲数（默认 1）。当前这些家族的 read/Apply/Save 经 typed 行和来源引用，保留现有旧表头兼容、列表 Load 物理顺序及零偏移语句重载。 | 取各类有效行、合法空列和非法字段数/范围，对 Apply、Save、Reload 检查字节、BOM、行尾、未编辑文本、物理锚与 ID。验证 Signal 主行/眩光行与对应 Structure 键、同路段多次 Include 及外部更改冲突。 |
| `scenario.html`，`BveTs Scenario 2.00` · B-18/N-2/N-3 | 八个键为 Title、Route、RouteTitle、Vehicle、VehicleTitle、Author、Image、Comment。Route/Vehicle 以 `\|` 分候选，`path * weight` 省略权值为 1，保持顺序，路径相对于当前 Scenario。当前有读取、草稿、直接 Save、新建与重开路径，新建向导写单候选。现在读和候选检查重复解析。 | 单/多候选、缺 Route、任一候选失效、权值与注释，Scenario-only 编辑和 Map 选择互不串改。检查 UTF-8/CP932、LE/BE BOM、源哈希与重载。 |

施工的共用保真检查包括官方重载及旧名、项目兼容样本、错误输入、快照语义、源区间、编辑再解析、磁盘原始字节与现有 GUI 水合。只有触及的行为需要增加针对性用例，优先扩展现有契约。

### 兼容性决策

下列局部改动需要用户选定行为后才能进入施工。其它批次可以按既有行为执行。

| 决策 | 当前计划的可执行部分 | 需要决策的改动 |
| --- | --- | --- |
| N-1 / C-8 / C-11 | 先封住固定参数处理器实际越界，保留可用的已知项目兼容形态。对原本无定义的带键 Train.Add 给出明确诊断。 | 是否对仍能生成合法语义的非官方键形式或显式空值统一告警/拒绝。Section 的废弃键和 Gauge/Center 的显式 `null` 逐族确认。 |
| C-10 / C-15 | 共用底层配对状态、事件和区段基础数据，保存既有的解析告警、标签呈现与选中行为。 | 是否扩大 orphan/Curve.End 告警，或使非编辑态和编辑态显示同样的曲率区段。 |
| C-1 / C-13 | 保留离屏当前可工作的 WARP 行为并提供错误来源。解决选择器固定缓冲及取消/错误混同。 | 将离屏只限 `DXGI_ERROR_UNSUPPORTED`，或声明新的端到端长路径支持时，先确认兼容范围、平台条件和文档。 |

## 实施顺序

1. **批次 0 · 锁定基线。** 用下节命令建立严格 Debug、7 个 CTest 和指定 Scenario 的证据。记录当前失败、命令输出键、主要视图指纹和代码行数。先保留现状的兼容正例，写入 N-1 的失败回归。
2. **批次 1 · Map 入口和磁盘一致性。** 按 N-1 直接替换规则与分派接缝，纳入 C-8/C-11。分别修复 C-4 的资源行基线、N-2 的新建写入和文件名边界、N-3 的 Scenario 打开。每处改动独立过 typed 编辑/加载或相应 App 合同，跟随保存、外部冲突和重开验证。
3. **批次 2 · 图形失败与输入边界。** 先合并 C-2/C-3 的渲染结果，再做 C-17 的轨道 view、A-7 的 PutBetween 发布、A-8 的增量计数。A-5、A-6/C-13、A-11 在各自 GUI 边界处理。C-1 记录 HRESULT，按兼容性决策收窄 WARP 时单独验收。运行图形契约、PNG、人工输入和窗口场景。
4. **批次 3 · 解析/编辑/几何成本。** 先做 A-1/A-2/A-3/C-7，覆盖 Include 重放和来源标识。用 C-9 统一行族后再做 C-31 的编辑事务拆分，范围为准备、补丁、候选重解析、全量语义验证和发布。C-10/C-12/C-30 收敛链接与继续值游标，记录源顺序和 checkpoint 指纹。此批合并重复的字段扫描和语义检查。
5. **批次 4 · UI 和 2D。** A-4/A-9/A-10/A-12、C-14～C-16、C-26～C-29 和轻微表中的对应项。保留编辑导航、缓存命中、标签精度、各视图的等距拾取顺序、六语言和原状态码。缓存、绘制和交互分别做基线对照。
6. **批次 5 · Debug、CLI 和构建工具。** C-6、C-18～C-25、C-31 的 Debug 部分及 N-4。先抽共享装配、读/写及报告摘要，再拆 `new-element` 和 roundtrip。逐项对比已有诊断输出键、阶段、退出码及失败上下文。移除 include 前导后再跑 Debug 和 Release 构建。发行清理工具只对隔离输出运行。
7. **批次 6 · 文档与收尾。** 同步五份开发者指南、头注释和两份 README。逐项标记验收记录、基线失败、待人工验证及尚待兼容性决策的条目。对照实际 diff，解释生产代码增量。保留版权、NOTICE、原包布局与项目入口。

每批先复核涉及的当前源码和已有测试，再编辑最小的拥有层。对严重缺陷替换问题段，在外层入口保留单一边界校验。正常行为拿可观察的前后结果验收，清理的代码量以同一清单核算。

## 实现后的验证

### 严格构建与 CTest

在仓库根目录保留开发机现有 Ninja/vcpkg 设置。严格选项由一次明确 configure 进入缓存，编译仍走项目批处理。

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DKOMAPEDIT_STRICT_WARNINGS=ON -DBUILD_TESTING=ON
.\build_dev.bat
ctest --test-dir build -C Debug --output-on-failure
```

检查七个 CTest 的实际退出结果。fixtures 与基线分开记录。涉及打包脚本、Release 专用分支和资源布局的批次，再运行 `.\build_release.bat` 验证发行输出。发行包检查包含两个 EXE、`bin` 下两个项目 DLL 及运行依赖、许可文件、规范设置目录和无测试二进制。

### 指定 Scenario 与真实 Map

```powershell
$scenario = 'E:\Railway\BveTsWorkspace\BVE-Gensokyo-Railway\GSR\Timetables\++ 1-Gensokyo Loop Line Clockwise ++\121M-ATSP+Ps_Ask.txt'
$map = [IO.Path]::GetFullPath((Join-Path (Split-Path -Parent $scenario) '..\..\Scenarios_GSR\map\Config_Map121M-ATSP+Ps_Ask.txt'))
$cli = (Resolve-Path -LiteralPath '.\build\kme-cli.exe').Path
& $cli debug load-scenario $scenario --scenario-index 0
& $cli debug load-map $map --load-profile preview --unit-distance 25
& $cli debug load-map $map --load-profile edit --unit-distance 25
```

逐条记录 `$LASTEXITCODE` 及各命令的成功标记。检查 Scenario 选中的 Route、Edit 的来源和元素能力、同采样下的轨道、列表、矩阵摘要。真实 CLI 用该 Scenario、其 Map 或保留依赖的隔离副本。Memory Apply/Reset 核对涉及源文件的物理字节。Save、直接写回和故障注入使用隔离副本，按契约核对成功后的字节和重载，以及失败后的原始字节。后续执行项目自带 `tests/cli_contract.ps1` 时单列其内部临时夹具结果，按该轮的试验范围运行。

| 批次 | 选择的契约与通过条件 |
| --- | --- |
| Map 入口、重放与草稿 | CTest 的 Snapshot/Gradient/Typed Edit/Diagnostics，真实线路上用 `source-anchors`、`distance-edit-batch`、`own-track-edit`、`station-list-edit`、`section-edit-batch` 和受影响家族的内存模式。优先确认固定参数方法失败后续行可读、C-4 双次 Apply、同家族旧 guard 与真实外部冲突。 |
| 3D 与 2D | `canvas3d_camera_contract`、`route_value_sampling_contract` 和现成的场景/模型测试。用 `debug canvas-export $map --output-dir <已建临时目录>` 检查五种图。需要模型 PNG 带网格开关的错误分支时复用 Debug 渲染注入，并核对真正绘制的实例与像素。 |
| 命令与重复收敛 | 同一输入比较输出字段、故障阶段、返回码和 Save 许可范围。调试夹具内部构造暂存文件时单独核对。需要弹出 picker 的 `resource-list-replace` 和实体触屏由人工验证。 |

### 性能门槛

同机、同适配器、同 Debug 配置、同场景/Map、同采样、同 profile 和同工作负载。批次前后各做三个顺序独立进程，保存每个进程的 median 与 p95，在编译及其它基准结束后采样。图形先验证实例、命中和渲染指纹。开启 `--profile-stages` 的结果用于定位阶段，关掉 profiling 的帧测量用于帧预算。保留项目现有默认阈值。

```powershell
& $cli debug plan-bench $map --unit-distance 25 --frames 300 --interaction pan
& $cli debug scene3d-bench $map --unit-distance 25 --frames 300 --interaction stationary --window-back-m 100 --window-forward-m 1200 --max-frame-ms 16.67
& $cli debug edit-bench $map --unit-distance 25 --repeat 5 --scene off
& $cli debug edit-bench $map --unit-distance 25 --repeat 5 --scene on
```

涉及 Include 覆盖时记录解析耗时和解析任务共享的覆盖集合数量。针对 C-12 的长 Continue 序列另用纯几何契约检查访问次数与精确输出，实路线样本用于识别启动、缓存和帧时回归。对场景状态影响较大的更改增加沿同样路径的 moving 运行，报告独立量值。若基线或实施后超过预算，记明输入、实际值和下一处需要修正的路径。

### 人工验收与最终复查

- 对照正常和失败的文件/目录对话框，确认取消、文件类型过滤、目录、默认扩展、超长路径选择与实际读写。检查触控点、两指、长按、抬起和拖出窗口。使用人工操作。
- 对照 2D/3D 的同时命中、导航、参考网格、背景载入、Repeater 调整、PutBetween 取消和恢复。检查保存后尚开着的资源行编辑器和外部磁盘冲突。
- 按相同 Git 源码清单统计前后行数。生产统计单列 Debug 诊断，排除纯测试用例、生成资产和第三方。报表兼容字段、六语言文案、ABI 版本与释放权逐项复核。用 `git diff --check` 检查空白差异，另核对五语指南、两份 README、链接、UTF-8 和工作树范围。

本次计划的建议提交信息为 `Docs: Add the December 8 slop-fix plan`。
