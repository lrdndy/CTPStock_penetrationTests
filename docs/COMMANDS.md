# 命令清单(CTPStockConnectivity v0.5.0)

统一入口 `build\bin\ctp_stock_connect.exe --test <命令>`,账号用 `--secrets` 切换,无需再为每个账号建脚本。
做多波动率走同源入口 `build\bin\ctp_long_vol.exe`(argv[0] 自动识别为 `long-vol`)。

## 账号(真实 secrets 文件)

| 账号 | BrokerID | AppID | secrets 文件 |
|---|---|---|---|
| 887120202987 | 1000 | client_shunjingsf_v1.0.0 | `config\client_shunjingsf.local.ini` |
| 887120202987 | 1000 | client_plusOption_V1.0.0 | `config\client_plusoption.local.ini` |
| 887120202987 | 1000 | client_weiOption_v1.0.0 | `config\client_weioption.local.ini` |
| 88892201 | 1000 | client_GoodOption_v1.0.0 | `config\client_goodoption.local.ini` |
| 6641016424 | 8888 | client_LYS_1.0 | `config\client_lys.local.ini` |

> 实发命令要求:① 命令行带 `--live`;② 该账号 secrets 里 `[safety] enable_orders=true`;③ `[risk]` 两个限额已填。
> 对手价下单(`manual-order` / `long-vol` 不指定价格)无需 `--price`。

## 构建

```powershell
.\build_windows.bat            # 产出 ctp_stock_connect.exe + ctp_long_vol.exe + 两只 DLL
```

## 离线(不连柜台、不发单)

```powershell
build\bin\ctp_stock_connect.exe --test offline

build\bin\ctp_stock_connect.exe --test preflight --secrets config\client_shunjingsf.local.ini

build\bin\ctp_stock_connect.exe --test risk --risk-action settings --secrets config\client_shunjingsf.local.ini
build\bin\ctp_stock_connect.exe --test risk --risk-action trigger --secrets config\client_shunjingsf.local.ini
build\bin\ctp_stock_connect.exe --test risk --risk-action trigger-second --secrets config\client_shunjingsf.local.ini
```

## 只读(不报单)

```powershell
# 连接:认证→登录→资金查询→行情登录
build\bin\ctp_stock_connect.exe --test connect --secrets config\client_shunjingsf.local.ini
build\bin\ctp_stock_connect.exe --test connect --secrets config\client_plusoption.local.ini
build\bin\ctp_stock_connect.exe --test connect --secrets config\client_weioption.local.ini
build\bin\ctp_stock_connect.exe --test connect --secrets config\client_goodoption.local.ini
build\bin\ctp_stock_connect.exe --test connect --secrets config\client_lys.local.ini

# 合约查询(全量;导出 instruments.csv)
build\bin\ctp_stock_connect.exe --test instruments --secrets config\client_shunjingsf.local.ini

# 按合约精确查询
build\bin\ctp_stock_connect.exe --test instruments --instrument 20021193 --secrets config\client_shunjingsf.local.ini

# 当日委托/成交查询
build\bin\ctp_stock_connect.exe --test today-orders --secrets config\client_shunjingsf.local.ini
```

## 实发(单次限价 `basic`)

```powershell
# 演练(dry-run,不发单)
build\bin\ctp_stock_connect.exe --test basic --instrument 20021193 --exchange SSE --direction buy --offset open --price 0.1000 --secrets config\client_shunjingsf.local.ini

# 实发:排队即撤单
build\bin\ctp_stock_connect.exe --test basic --instrument 20021193 --exchange SSE --direction buy --offset open --price 0.1000 --order-goal cancel --secrets config\client_shunjingsf.local.ini --live

# 实发:等成交
build\bin\ctp_stock_connect.exe --test basic --instrument 20021193 --exchange SSE --direction buy --offset open --price 0.1000 --order-goal fill --fill-wait 10 --secrets config\client_shunjingsf.local.ini --live
```

## 实发(对手价自动下单 `manual-order`)

```powershell
# 演练
build\bin\ctp_stock_connect.exe --test manual-order --instrument 20021193 --exchange SSE --direction buy --offset open --secrets config\client_shunjingsf.local.ini

# 实发:买=卖一价(不给 --price 自动取对手价)
build\bin\ctp_stock_connect.exe --test manual-order --instrument 20021193 --exchange SSE --direction buy --offset open --secrets config\client_shunjingsf.local.ini --live
```

## 实发(每秒限额 `rate-live`)

> 要求 `[risk] per_second_max_order_count` 为 1..10,且 `--max-orders` 等于它。

```powershell
# 演练(计划)
build\bin\ctp_stock_connect.exe --test rate-live --instrument 20021193 --exchange SSE --direction buy --offset open --price 0.1000 --max-orders 6 --secrets config\client_shunjingsf.local.ini

# 实发
build\bin\ctp_stock_connect.exe --test rate-live --instrument 20021193 --exchange SSE --direction buy --offset open --price 0.1000 --max-orders 6 --secrets config\client_shunjingsf.local.ini --live
```

## 维护(改密)

```powershell
build\bin\ctp_stock_connect.exe --test change-password --secrets config\client_lys.local.ini
```

## 做多波动率(买入跨式 `long-vol`)

```powershell
# 演练:查询合约+配对+自动取两腿卖一价
build\bin\ctp_long_vol.exe --call 20021193 --put 20021194 --exchange SSE --secrets config\client_shunjingsf.local.ini

# 实发
build\bin\ctp_long_vol.exe --call 20021193 --put 20021194 --exchange SSE --secrets config\client_shunjingsf.local.ini --live
```

## 通用参数

| 参数 | 作用 |
|---|---|
| `--test NAME` | 选择命令(默认 `connect`) |
| `--secrets FILE` | 每账号 secrets |
| `--config FILE` | 公共配置(默认 `config\ctp_config.ini`) |
| `--output DIR` | 输出根目录(默认 `output`) |
| `--live` / `--send-order` | 实发开关(旧名兼容) |
| `--instrument` / `--exchange SSE\|SZSE` | 合约 / 交易所 |
| `--direction buy\|sell` / `--offset open\|close` | 方向 / 开平 |
| `--price N` | 显式限价(不给则对手价) |
| `--order-goal cancel\|fill` / `--fill-wait N` | basic 撤单/成交目标 |
| `--max-orders N` | rate-live(1..10) |
| `--call` / `--put` / `--call-price` / `--put-price` | long-vol 专用 |
| `--risk-action settings\|trigger\|trigger-second` | risk 专用 |
| `--timeout N` | 覆盖 `[runtime] timeout_seconds` |
| `--skip-query` | 跳过资金查询 |
| `--preflight` / `--list` / `--version` / `--help` | 信息类 |

退出码:`0` PASS / `1` FAIL·BLOCKED / `2` SKIP·参数错误。

> 注意:上表实发示例中的合约 `20021193`(SSE,标的 601318,到期 20261223)和价格 `0.1000` 仅作格式示例,
> 实际运行前请用 `--test instruments` 查询当日可交易合约、并确认当日有效价格。
