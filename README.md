# MultiLink

多链路数据采集网关（C++14，Linux）：串口 / SocketCAN / TCP 数据统一经环形队列 + 线程池 + 协议解析，业务数据落 SQLite 并上报北向。

## 依赖

- g++（C++14）、cmake、make
- libsqlite3-dev
- socat（模拟虚拟串口，可选但推荐）
- nlohmann/json（已随仓库自带：`include/nlohmann/json.hpp`，无需安装）

## 构建

```bash
cmake -S . -B build
cmake --build build -j
```

产物：`build/multilink`（主程序）、`build/stress_test`、`build/tcp_client_test`。

## 运行

```bash
# 1. 准备环境（虚拟串口 + vcan0）
bash scripts/setup_env.sh

# 2. 启动网关（必须在项目根目录运行，config.json 里的相对路径依赖它）
./build/multilink
```

程序启动后会自测：向 `/tmp/ttyV1`、`/tmp/ttyV3` 发送模拟业务帧和 CAN 帧，
可在日志中看到 设备状态 / CAN ID / DBC 信号（Longitude、AccelX 等）。
Ctrl+C 退出。

清理环境：

```bash
bash scripts/stop_env.sh
```

## 压力测试

一键端到端压测：启动主程序 → 三通道（串口 + CAN + TCP 并发）灌入数据 → 自动对比主程序接收计数，统计丢帧率并生成 `stress_report.txt`。

```bash
# 用法: bash scripts/run_stress.sh [帧数] [速率帧/秒] [TCP并发连接数]
bash scripts/run_stress.sh 30000 2000 50
```

单独跑压测工具（不启动主程序）：

```bash
./build/stress_test --help
./build/stress_test --frames 50000 --rate 2000 --tcp-clients 50 --serial /tmp/ttyV1 --tcp 127.0.0.1:8888 --can vcan0
```

报告指标：每通道发送/失败帧数、实测吞吐（帧/秒）、端到端丢帧率。
主程序在压测模式下自动关闭自测发送（`MULTILINK_NO_SELFTEST=1`）、开启静默日志
（`MULTILINK_QUIET=1`），保证统计精确、排除日志开销干扰。

参考数据（三通道实测，优化后）：3 万帧 @ 2000 帧/秒、50 个 TCP 并发连接、
串口 + SocketCAN + TCP 全开 → 发送 30000 帧 / 接收 30000 帧，**丢帧率 0.00%**，
实测吞吐 1800 帧/秒（达成率 90%）；加压至 4000 帧/秒目标时实测 3112 帧/秒，仍为 0% 丢帧。

### 性能优化记录（高负载丢帧问题排查）

初版在 3 万帧 @ 2000 帧/秒时端到端丢帧率达 **44.25%**，定位到三个瓶颈并修复：

| 瓶颈 | 修复 |
|---|---|
| 北向逐帧同步 SQLite INSERT（autocommit=每次 fsync）+ 每条帧 2 次 COUNT 查询 | 改为内存队列 + 落库线程批量事务写入（200ms 一批，一次事务一次 fsync） |
| 每条帧 3~5 次 `std::cout`（多线程抢 iostream 全局锁） | 新增 `MULTILINK_QUIET=1` 静默模式，关闭逐帧调试日志 |
| 环形队列仅 1024 容量，扛不住突发 | 默认提升到 65536，支持 `MULTILINK_RING_SIZE` 环境变量调整 |
| 其他 | 每条帧 `localtime`+`stringstream` 时间格式化 → 每秒缓存一次；主循环每事件重建 TCP 连接列表 → `isActiveConnection()` O(1) 查询 |

优化后同负载丢帧率 **0%**，实测吞吐提升到 3112 帧/秒（4000 帧/秒目标）。

## 配置

`config.json`：

| 字段 | 说明 |
|---|---|
| serial_ports | 串口设备路径（默认 /tmp/ttyV0、ttyV2、ttyV4） |
| can_interface | CAN 接口（默认 vcan0，可用 `ip link add vcan0 type vcan` 创建） |
| tcp_port / max_connections | TCP 服务端口与最大连接 |
| northbound_ip / northbound_port | 北向上报地址 |
| dbc_file | DBC 信号定义文件（config/vehicle.dbc） |

## VSCode

- `Ctrl+Shift+B`：CMake 构建（tasks.json）
- `F5`：gdb 调试运行 multilink（launch.json，需 C/C++ 扩展，已装）
- IntelliSense 已配置 include 路径（c_cpp_properties.json）
