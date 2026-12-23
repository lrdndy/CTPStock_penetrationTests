# 股票期权 API 连接与基础功能测试

本项目用于附件六股票期权接入测试：在 Windows 64 位实体机上验证交易前置连接、客户端认证、账户登录、资金查询，以及行情前置连接和登录；还提供受显式开关保护的单次限价报单测试，可选择撤单或等待成交，并可按报备表配置每日和每秒最大报单量风控。源码版本为 `0.5.0`，新增一次登录内的小批量真实报单，用于验证每秒限额的实际拦截。绑定个股期权 SDK `v3.7.5_CP_20251125`。公开仓库包含源码、头文件、LIB 和错误码文件；两只原厂运行时 DLL 需从用户持有的 SDK 压缩包复制到本地，再在 Windows 上编译生成 EXE。

默认 `connectivity` 测试不报单。`basic` 测试按命令行给出的合约、方向、开平和限价生成一笔报单数量为 1 的 GFD 限价委托；默认仅演练请求构造，只有同时给出 `--send-order --confirm SEND_ONE_ORDER` 才向柜台发送。默认 `--order-goal cancel` 在收到排队状态后自动撤单；`--order-goal fill` 等待成交，等待超时后最多申请一次撤单。它不订阅行情、不自动选价、不追价、不重试，也不在成交后自动反向平仓。每日和每秒限额在同一个真实 `ReqOrderInsert` 入口联合检查；异常价格检查尚未实现。附件六后续范围见 [REPORT_ROADMAP.md](docs/REPORT_ROADMAP.md)。

当前交付不是已通过的正式测试报告。实际柜台登录结果、Windows 编译与运行结果，以你的实体机执行结果为准；没有预先生成或冒充成功的截图和录屏。代码说明见 [CODE_GUIDE.md](docs/CODE_GUIDE.md)，离线验证范围见 [VALIDATION.md](docs/VALIDATION.md)。

## 最快运行方式

1. 将工程解压到例如 `D:\projects\CTPStockConnectivity`。建议初次使用短的英文路径。
2. 在 Windows 实体机安装带“使用 C++ 的桌面开发”和 Windows SDK 的 Visual Studio 或 Build Tools。使用 x64 工具链。
3. 从 `traderAPI_3.7.5_CP_20251125(1).zip` 的下列目录复制两只 DLL：

```text
3.7.5_CP_api_20251125_win\20251125_traderapi64_windows_se\
```

将以下两个文件放到工程的 `sdk\win64\` 目录（不要使用 32 位目录，也不要使用 3.7.0 DLL）：

```text
soptthosttraderapi_se.dll
soptthostmduserapi_se.dll
```

最终位置应为：

```text
D:\projects\CTPStockConnectivity\sdk\win64\soptthosttraderapi_se.dll
D:\projects\CTPStockConnectivity\sdk\win64\soptthostmduserapi_se.dll
```

4. 以管理员身份打开 PowerShell，进入工程根目录后执行：

```powershell
cd D:\projects\CTPStockConnectivity
.\build_windows.bat
Copy-Item config\secrets.example.ini config\client_<name>.local.ini
notepad config\client_<name>.local.ini
```

在记事本中填入该账号的 `[network]`(broker_id / user_id / 前置)、`[auth]`(app_id / password / auth_code)和 `[risk]`(每日/每秒报备量)，保存后关闭。每账号一份 `client_<name>.local.ini`，用 `--secrets` 切换。随后执行：

```powershell
# 连通性(认证→登录→资金查询→行情登录，只读)
.\run_windows.bat --test connect --secrets config\client_<name>.local.ini
```

`build_windows.bat` 使用 CMake(自动经 vswhere 定位)分层编译，产出 `build\bin\ctp_stock_connect.exe` 与 `build\bin\ctp_long_vol.exe`，并把两只 DLL 复制到该目录。

## 命令体系(统一入口)

统一入口 `ctp_stock_connect.exe --test NAME --secrets config\client_<name>.local.ini`：

| `--test` | 类别 | 说明 |
|---|---|---|
| `offline` | 离线 | 风控/校验 fixture，不连柜台 |
| `preflight` | 离线 | 配置+凭据检查 |
| `connect` | 只读 | 交易认证/登录/资金 + 行情登录(默认) |
| `instruments` | 只读 | 合约查询，导出 instruments.csv |
| `today-orders` | 只读 | 当日委托/成交查询 |
| `basic` | 实发 | 单次限价，`--order-goal cancel/fill` |
| `manual-order` | 实发 | 对手价自动下单(买=卖一/卖=买一)，`--price` 可选 |
| `risk` | 离线 | `--risk-action settings/trigger/trigger-second` 弹窗证据 |
| `rate-live` | 实发 | 每秒限额 burst(每秒 1..10) |
| `long-vol` | 实发 | 买入跨式(`ctp_long_vol.exe` 同源入口) |
| `change-password` | 维护 | 改密 |

实发命令要求 `--live` 且该账号 `[safety] enable_orders=true`。对手价下单无需 `--price`；显式 `--price` 则跳过行情带校验。退出码 `0=PASS / 1=FAIL·BLOCKED / 2=SKIP`。

填好本地配置后，程序自动读取交易密码和 AuthCode，每次运行不再要求输入。认证码使用邮件中箭头右侧的值，不包含箭头或 APPID。只有必需凭据既未配置、也未通过环境变量提供时，程序才会隐藏输入提示；输入时不显示字符属于正常现象。日志保留完整账号以便登录截图核验，所以向他人发送日志前仍需检查内容。

如果找不到编译器，用 Visual Studio 的 **x64 Native Tools Command Prompt** 再执行 `build_windows.bat`。若报缺 Windows SDK 或 C++ 工具，则在 Visual Studio Installer 中补齐组件。

## 配置与模式

`config/connection.ini` 已填入本次提供的公开连接参数与账号标识：

| 配置项 | 当前值 | 用途 |
| --- | --- | --- |
| broker_id | 1000 | 柜台经纪公司代码 |
| user_id | 887120202987 | 交易与行情登录账号 |
| investor_id | 887120202987 | 资金查询投资者代码，暂按与登录账号一致配置 |
| app_id | client_shunjingsf_v1.0.0 | 邮件中的 APPID 原文 |
| trader_front | tcp://101.226.254.157:32205 | 交易评测前置 |
| md_front | tcp://101.226.254.157:32213 | 行情评测前置 |
| daily_max_order_count | 空（必须本地填写） | 报备表的每日最大报单量 |
| per_second_max_order_count | 空（必须本地填写） | 报备表的每秒最大报单量，按最近 1000 毫秒滚动窗口判断 |

AppID 中的 `v1.0.0` 是已申请的标识组成部分，不能因为样例源码版本是 `0.5.0` 就随意修改。投资者代码若与登录账号不同，应按中信提供的值修改 `investor_id`。程序只允许上述评测前置和 BrokerID，不支持将配置直接切到生产环境。

`config/connection.local.ini` 用来保存本机凭据，内容如下（将占位文字换成真实值）：

```ini
[credentials]
password=填写交易密码
auth_code=填写认证码

[risk]
daily_max_order_count=填写报备表每日整数
per_second_max_order_count=填写报备表每秒整数
```

这个仓库为公开仓库，只提交空凭据模板；真实本地文件已被 `.gitignore` 的 `*.local.ini` 规则排除。文件内容以明文保存在你的电脑，不会由本程序打印到日志。请用 UTF-8 保存，不要给值加引号或在值后面追加注释：`#`、`;`、`=` 在值中按原字符读取，值两端的空白会被去掉。

程序先读取选中的配置文件（默认 `config/connection.ini`），再自动叠加同目录的 `connection.local.ini`，不需要额外传命令行参数。使用 `--config config\other.ini` 时，自动查找的是 `config/other.local.ini`；若直接指定一个 `*.local.ini` 文件，就只读取该文件，不再继续查找另一层本地配置。

`password` 和 `auth_code` 也可以直接写在选中的主 INI 中，既支持 `[credentials]` 小节，也支持不写小节的平铺格式。对于每一项凭据，按以下顺序取第一个非空值：**同名本地配置 → 选中的主 INI → `CTP_PASSWORD` / `CTP_AUTH_CODE` 环境变量 → 隐藏输入**。空值不覆盖已有值。`--mode md` 只需要密码，不需要 AuthCode。

```powershell
# 分别排查交易与行情
.\run_windows.bat --mode trader
.\run_windows.bat --mode md

# 仅测试交易认证与登录，暂时跳过资金查询
.\run_windows.bat --mode trader --skip-query

# 单个步骤最长等待 60 秒
.\run_windows.bat --mode all --timeout 60

# 查看帮助与本机实际加载的 API 版本，不发起登录
.\run_windows.bat --help
.\run_windows.bat --version
```

默认每一步等待 30 秒，整个程序可能经历多个步骤，因此总用时不等于 30 秒。程序不会在失败后自动重试认证或登录。`all` 顺序运行交易和行情链路，具体执行与返回状态以日志为准。

## 每日、每秒最大报单量风控与截图

先在 `config\connection.local.ini` 的 `[risk]` 中把 `daily_max_order_count` 和 `per_second_max_order_count` 分别填为报备表上的正式整数，范围均为 `1..999999999`。程序不内置或猜测阈值；基础实发、`rate-live` 计划/实发以及风控设置/触发自测要求两个值齐全。基础实发缺少任一阈值时，会在读取凭据和连接前拒绝启动；普通连接测试和基础 dry-run 不要求填入阈值。升级用户需要在原本的每日配置旁补上每秒配置。修改 INI 后不需重新编译。

设置窗口同时显示两个阈值；每日和每秒触发自测分别运行：

```powershell
# 风控设置截图：弹窗同时显示每日、每秒阈值及计数口径
.\run_risk_windows.bat settings

# 每日触发截图：把离线自测计数设为每日阈值
.\run_risk_windows.bat trigger

# 每秒触发截图：把最近 1000 毫秒的离线自测计数设为每秒阈值
.\run_risk_windows.bat trigger-second
```

弹窗会一直保留到点击“确定”，可连同 PowerShell 窗口一起截图。`trigger` 和 `trigger-second` 都是离线自测：不读写真实计数文件、不索取凭据、不连网、不调用报单 API；弹窗和日志明确标注自测及未发单，日志记录 `api_call=NOT_SENT`。它们证明实际使用的风控判断与提示能触发，不应写成“已实际发送 N 笔报单”或实际压测峰值。正式截图必须使用报备表阈值，并如实说明自测方式。

实发时，每次 `ReqOrderInsert` 尝试同时计入每日和每秒额度，包括 SDK 立即返回失败或柜台后续拒单的尝试；撤单不计入，也不受每秒报单限额阻止。每秒窗口是最近 `1000` 毫秒的滚动窗口，不是到自然秒边界清零；日志记录 `window_ms=1000`、`submitted_before`、`submitted_after` 和 `peak_per_second`。任意一项已经达到限额时，程序在 SDK 调用前拦截并弹出中文提示，被拦截的尝试不占用任意一项额度。

每日计数、最近报单的系统运行时间戳及已观察到的每秒峰值共同保存在 `state\daily_order_count_<BrokerID>_<UserID>.ini`，在同一机器、同一项目目录和账号下跨重启、跨进程共享。v0.3.0 的旧两字段文件会保留每日计数并升级。登录返回的交易日变化时，每日计数和记录峰值归零，仍位于最近 1000 毫秒内的时间戳继续参与每秒判断。Windows 命名互斥锁覆盖联合检查、持久化与 SDK 实际调用；若上一次进程在提交期间异常退出而留下未完成标记，或状态文件损坏、无法加锁、无法写入，程序拒绝继续报单并要求核查状态。

该计数范围是“本机器、本项目目录内、当前 BrokerID 与 UserID”，不会聚合其他机器、其他软件或其他项目副本发出的报单。正式报备口径若要求这些来源合并计数，必须先调整实现。`basic` 每次只发一笔，连续手动启动通常无法触发每秒限额。真实发单测试使用下面的专用入口；不要并发启动 PowerShell 报单循环或清空计数绕过风控。

### 用真实报单验证每秒限额

`run_rate_windows.bat` 选择 `--mode trader --test rate-live`。一次登录后，最多连续发送 N 笔相同参数的限价单，**每笔固定 1 张，合计最多 N 张，可能真实成交**。随后用同一个风控入口检查第 N+1 笔资格，预期由每秒限额拦截。该额外检查始终不发送委托；即使 1000 毫秒窗口已经过去，也不会补发第 N+1 笔。

前提条件：

- 两个阈值仍须等于报备表正式数值；显式参数 `--max-orders N` 必须等于 `per_second_max_order_count`，且 N 为 `1..10`。此实发测试暂只支持该范围；报备阈值大于 10 时保留正式配置，使用离线入口留证，不能降低阈值冒充正式实测。
- 本交易日剩余报单额度至少为 N+1。每日检查优先，若只剩 N 笔，最后一次资格检查会先被每日限额拦截，不能证明每秒限额。程序会在首笔发送前检查剩余额度，不足时停止；不会提高阈值或清空计数。
- 开始发送时，最近 1000 毫秒内没有本作用域其他报单。运行期间不要同时启动其他报单进程。程序不会自动等待重跑或重置窗口；检查不通过时，本次不发送。
- 选择券商允许的当前测试合约、方向、开平及有效限价；平仓时需有足够可用持仓覆盖 N 张。

先读取参数并演练计划。下列输入必须根据本次测试填写，不能沿用历史截图盘口：

```powershell
$rateInstrument = Read-Host '本次测试合约代码'
$rateExchange = Read-Host '交易所 SSE 或 SZSE'
$rateDirection = Read-Host '方向 buy 或 sell'
$rateOffset = Read-Host '开平 open 或 close'
$ratePrice = Read-Host '当前有效测试限价'
$rateCount = Read-Host '报备表每秒阈值 N（本实发入口支持 1..10）'
.\run_rate_windows.bat --instrument $rateInstrument --exchange $rateExchange --direction $rateDirection --offset $rateOffset --price $ratePrice --max-orders $rateCount --timeout 60
```

不带 `--send-order` 的 `rate-live` 只离线显示计划，在索取凭据、创建 API 和联网前结束。确认计划及上述前提后，实际发送使用独立确认令牌：

```powershell
.\run_rate_windows.bat --instrument $rateInstrument --exchange $rateExchange --direction $rateDirection --offset $rateOffset --price $ratePrice --max-orders $rateCount --timeout 60 --send-order --confirm SEND_RATE_TEST_ORDERS
```

程序只有在同一滚动窗口内完成 N 笔 SDK 提交、额外资格检查确实由每秒规则阻止，并确认各笔委托已撤销或成交等最终状态后，才可能判定本项通过。SDK 立即失败、柜台拒单、发送过慢、限额竞争或状态不明确都会使测试失败；不会自动重试或追价。日志保留实际 SDK 调用数量、观察峰值 `peak_per_second`、每笔回报与成交、第 N+1 次检查的 `api_call=NOT_SENT`。`ReqOrderInsert` 返回 0 只表示 SDK 接受提交，不能作为柜台接受或成交证明。

发送阶段结束后，程序先对未结束的委托分别最多申请一次撤单，再以共同截止时间等待清理结果；**风控弹窗在清理结束后显示**，避免等人截图时留下活动委托。若日志显示剩余订单状态未知，必须到交易终端核对活动委托、成交与持仓。成交不会自动反向平仓。截图需保留本次真实计数与清理结果，并与 `trigger-second` 的离线注入截图明确区分。

## 1.1 基础功能测试

基础功能测试包含两项真实软件能力：

1. **程序化交易下单**：构造一笔 `VolumeTotalOriginal=1` 的 GFD 限价委托，通过 `ReqOrderInsert` 发送，并记录 `OnRspOrderInsert`、`OnErrRtnOrderInsert`、`OnRtnOrder` 和 `OnRtnTrade` 原始结果。
2. **交易策略**：执行可重复审计的 `single-shot-limit` 单次策略。参数通过命令行输入，策略只生成一次委托；默认在排队后自动撤单，也可指定等待成交目标，超时后撤销剩余数量。它不根据行情作投资判断，不重试、不追价，也不会循环报单。

先向券商取得当日可测试的真实合约、交易所、方向、开平和有效限价。下面的 `合约代码` 与 `价格` 是占位符，不能原样照抄：

```powershell
# 安全演练：完成交易登录、资金查询和策略/报单字段检查，但绝不发送委托
.\run_basic_windows.bat --instrument 合约代码 --exchange SSE --direction buy --offset open --price 价格
```

演练结果出现以下内容，只能证明策略和请求字段构造通过，不能写成柜台报单成功：

```text
BASIC RESULT status=PASS strategy=PASS order_fields=PASS transmission=NOT_REQUESTED cancel=NOT_RUN
```

确认使用评测账号、有效测试合约、正确价格、测试时段，且已配置与报备表一致的每日和每秒阈值后，才运行实发模式：

```powershell
.\run_basic_windows.bat --instrument 合约代码 --exchange SSE --direction buy --offset open --price 价格 --send-order --confirm SEND_ONE_ORDER --timeout 60
```

要测试成交，增加 `--order-goal fill --fill-wait 10`。例如，使用你已核对的有效合约和限价，测试买开一张：

```powershell
.\run_basic_windows.bat --instrument 合约代码 --exchange SSE --direction buy --offset open --price 价格 --order-goal fill --fill-wait 10 --timeout 60 --send-order --confirm SEND_ONE_ORDER
```

这里的合约和价格仍为占位符，必须按当时评测盘口自行填入。成交模式会等待指定秒数，不在首次进入排队时立即撤单；完整成交记为 `PASS`。等待超时仍未完整成交时，程序最多申请一次撤单；确认撤单后测试仍为 `FAIL`，日志显示 `fill=NOT_FILLED cancel=PASS`。若无法确认剩余委托的最终状态，会记录 `residual_order=UNKNOWN`，必须在交易终端核对活动委托、成交与持仓。该模式不会保证成交或自动修改限价。

实发必须处于券商确认的期权可交易时段；收盘后即使 `ReqOrderInsert` 立即返回 0，柜台仍会在后续回报中拒绝委托，这表示请求链路已到达柜台，不表示交易功能通过。

参数约束如下：

| 参数 | 可用值 | 含义 |
| --- | --- | --- |
| `--exchange` | `SSE` / `SZSE` | 上交所 / 深交所 |
| `--direction` | `buy` / `sell` | 买 / 卖 |
| `--offset` | `open` / `close` | 开仓 / 平仓；平仓必须已有对应持仓 |
| `--price` | 正有限数字 | 委托限价，必须符合合约价位和涨跌停范围 |
| `--order-goal` | `cancel` / `fill` | 默认 `cancel` 验证撤单；`fill` 等待完整成交 |
| `--fill-wait` | `1..300` 秒，默认 `10` | 成交目标的等待时间，超时后最多申请一次撤单 |
| 数量 | 固定为 1 | 源码硬限制，不提供放大数量参数 |

`--send-order` 可能真实成交，即使撤单目标下程序立即申请撤单，委托也可能先成交。撤单目标下完整成交会把撤单验证记为失败，但仍如实记录成交；成交目标下完整成交则记为通过。只有日志最终出现 `BASIC RESULT status=PASS ... order=PASS cancel=PASS` 才能证明撤单测试成功；成交证据应核对 `OnRtnTrade`、完整成交订单状态和终端成交记录。两种目标都不会自动再发第二笔平仓单。

上交所和深交所应分别使用各自真实可用合约执行并保存证据。登录或交易成功后，按券商要求在当天提供准确时间段供后台核验。

配置文件中的凭据优先于进程环境变量。需要改密码、认证码或任一风控阈值时，编辑 `config/connection.local.ini` 并重新运行即可；修改配置本身不需要重新编译。升级到本版本的源码后仍需先重新编译一次。v0.1.3 的行情登录修复和 v0.2.2 的中文回报显示已由用户在 Windows 实机验证；2026-09-15 用户日志也记录了一次 SSE 合约报单接受、进入排队后成功撤单。v0.5.0 的 Windows 构建、弹窗、等待成交及真实每秒限额测试结果必须以你拉取后的本机执行与现场证据为准。

## 怎么判断结果

交易链路的顺序是：前置连接 → APPID 与 AuthCode 认证 → 账号与密码登录 → 资金查询。行情链路是：前置连接 → 行情登录；本包行情接口没有 `ReqAuthenticate`，不能照搬交易认证函数。

`Req...` 返回 0 只说明 API 接受了请求，不等于柜台已接受登录。应继续看 `OnRsp...` 响应中的 `ErrorID`、请求编号和最后一条响应标志。资金查询收到正常结束但没有记录，会注明空结果；它不等于“资金为零”。各阶段和最终结果会同时写入屏幕和 `logs` 下的独立日志。v0.2.2 起，Windows SDK 返回的 GBK/CP936 中文 `ErrorMsg` 和 `StatusMsg` 会先转换为 UTF-8，再写入控制台和日志；订单状态同时保留英文枚举名。API 内部流文件在 `flow` 下，交易与行情分开存放。

2026-09-14 实机对照发现：向当前股票期权行情前置提交 `ReqUserLogin(..., 1)` 后，成功的 `OnRspUserLogin` 回调把请求编号返回为 `0`。自 v0.1.3 起，程序仅在 MD 登录及其错误回调阶段兼容该值，并在日志中同时记录实际回调编号；Trader 认证、登录、资金查询及交易请求仍不套用此规则。

| 停在哪一步 | 优先检查 |
| --- | --- |
| EXE 尚未进入主程序 | EXE 与 DLL 是否完整、是否 x64、DLL 是否位于 EXE 同目录 |
| 前置连接超时 | 本机网络、评测服务开放时间、IP/端口、白名单与防火墙 |
| 前置连接后认证失败或超时 | APPID、AuthCode、BrokerID、账号绑定以及 API 与环境匹配；有错误码时保留原文 |
| 认证成功但登录失败 | 交易密码、账号状态、登录权限；不要把 AuthCode 当成交易密码 |
| 登录成功但资金查询失败 | investor_id 是否正确、查询权限、柜台状态；用 `--skip-query` 单独验证登录 |
| 连接中断 | 保留断开原因与时间，检查链路后手动重跑；SDK 底层重连不代表本程序会重复登录 |

必要时在该 Windows 电脑单独检查 TCP 端口：

```powershell
Test-NetConnection 101.226.254.157 -Port 32205
Test-NetConnection 101.226.254.157 -Port 32213
```

`TcpTestSucceeded=True` 仅说明 TCP 端口可达，不代表认证、登录或穿透式监管校验通过。

## 保存这次真实测试证据

运行前确认使用实体机并以管理员身份启动终端，按中信要求在评测 API 和评测环境中测试。管理员状态可以检查；实体机性质不能单凭程序打印的一行文字证明。

可在同一台机器执行以下只读脚本，记录本机当前时间、管理员状态、活动网卡 IPv4/MAC 和到评测地址的路由选择：

```powershell
.\scripts\collect_environment.ps1
```

若本机策略不允许运行脚本，可以直接用 `Get-NetIPConfiguration` 与 `Find-NetRoute -RemoteIPAddress 101.226.254.157` 查看，无需为此改变机器级策略。存在多块网卡时，以实际到前置的路由所选接口为准，不凭第一条网卡记录填写报表。本地采集结果用于人工核对，不能替代柜台对终端信息的核验。

登录成功后保存包含账号、APPID、API 版本、时间及登录成功结果的屏幕截图，并按用户提供的要求当天及时告知中信核验。连接模式不交易；基础实发在两所发生交易后也需当天通知。不要在通知中填写未实际发生的交易。

此阶段以代码和连接说明为主。正式图文手册、功能截图与录屏，需要实际运行并在对应功能实现后补充；不能拿离线验证或说明文字代替实测证据。

## 运行包与 MD5

Windows 编译成功后，可以制作此阶段运行包：

```powershell
.\scripts\package_release.ps1
```

脚本在 `dist` 下创建带时间的独立运行包和对应 MD5/SHA256 文本，不收录 `logs`、`flow`、环境变量或真实 `*.local.ini`。打包时从复制到运行包的主配置中去掉 `password` 和 `auth_code` 字段，原文件不变，并保留空的 `connection.local.ini.example` 模板。运行包保留 `build\bin` 布局；在另一台电脑解压后，先按上文复制模板、填写本地凭据一次，再从根目录执行 `run_windows.bat`。该脚本不负责病毒检测，也不证明其满足全部评测要求。

最终附件六的 MD5 必须针对最终提交的那一份 ZIP 或安装包。备份应保留同一文件；软件或包内容改变后须重新打包、重算 MD5，不能沿用本次源码包的值。建议同步保留 SHA256。

## 工程文件与后续扩展

| 文件 | 作用 |
| --- | --- |
| src/main.cpp | 核心连接程序与中文注释 |
| config/connection.ini | 账号标识、APPID 和评测地址 |
| config/connection.local.ini.example | 本机密码和 AuthCode 的空模板，首次复制后填写 |
| config/connection.local.ini | 本机填写的凭据，不提交到 Git，也不放入运行包 |
| sdk/win64 | Windows 64 位头文件、LIB 和错误码文件；两只 3.7.5 DLL 由用户从原包复制到本地且不提交 Git |
| sdk/include | 编译使用的 UTF-8 头文件副本，声明不变 |
| build_windows.bat | 自动查找 Visual Studio 并编译 |
| run_windows.bat | 设置工作目录与控制台编码后启动 |
| run_basic_windows.bat | 选择 `--mode trader --test basic` 的便捷入口；默认仍是 dry-run |
| run_risk_windows.bat | 显示每日及每秒阈值，或用 `trigger` / `trigger-second` 执行不发单的触发自测 |
| run_rate_windows.bat | 选择 `rate-live`；默认离线计划，显式确认后最多发送 N 笔 1 张委托以测试每秒限额 |
| state | 保存当前账号每日报单计数、最近 1000 毫秒时间戳和已观察峰值；本地生成且不提交 Git |
| CMakeLists.txt | 已安装 CMake 时可选的构建入口 |
| scripts/collect_environment.ps1 | 只读采集本机环境证据 |
| scripts/package_release.ps1 | 生成运行快照和哈希值 |
| docs/CODE_GUIDE.md | 按真实类与函数解释代码 |
| docs/REPORT_ROADMAP.md | 对照附件六安排后续范围 |
| docs/SDK_PROVENANCE.md | SDK 来源、版本差异与校验记录 |
| docs/VALIDATION.md | 本次已验证和未验证的边界 |

可选 CMake 构建应在 x64 开发者终端执行：

```powershell
cmake -S . -B build-cmake -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake
.\build-cmake\bin\ctp_stock_connect.exe --config config\connection.ini --mode all
```

当前基础功能覆盖单次限价报单、自动撤单和等待成交目标，并已实现可配置、持久计数和截图自测的每日及每秒最大报单量风控；每秒阈值为 `1..10` 时还可运行有明确总量上限的真实报单测试。有效合约行情订阅、委托/成交/持仓查询展示及异常价格检查仍需继续实现。两个正式数量阈值必须以报备表为准，不能自行填演示值作为正式验收值。

## 构建依据

自动发现 C++ 工具链采用微软公开的 [vswhere 查找 VC 方法](https://github.com/microsoft/vswhere/wiki/Find-VC)。源码和头文件副本统一使用 UTF-8，编译参数含 [/utf-8](https://learn.microsoft.com/en-us/cpp/build/reference/utf-8-set-source-and-executable-character-sets-to-utf-8?view=msvc-170)。业务接口依据本次用户提供的头文件，而非期货 CTP 6.x 示例。
