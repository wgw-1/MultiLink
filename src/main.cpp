#include "SerialPort.h"
#include "EpollManager.h"
#include "ProtocolParse.h"
#include "RingBuffer.h"
#include "ThreadPool.h"
#include "DeviceManager.h"
#include "CanBridge.h"
#include "TcpServer.h"        // 新增
#include <iostream>
#include <thread>
#include <chrono>
#include <cstring>
#include <unistd.h>
#include <fcntl.h>
#include <atomic>
#include <signal.h>
#include <algorithm>          // 新增，用于 std::find
#include "NorthboundManager.h"
#include "DbcParser.h"        // 新增：复用 DBC 解析器
#include "SomeIp.h"           // 新增：极简 SOME/IP 发布订阅（智驾车载通信）
#include <nlohmann/json.hpp>  // 新增：JSON 序列化（替代手拼字符串）
#include <fstream>            // 新增：读配置文件
#include <cstdlib>            // getenv：压力测试模式下关闭自测发送
#include <cmath>              // std::sin：SOME/IP 持续发布演示

// ==================== SocketCAN 新增头文件 ====================
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>

// ==================== 全局变量 ====================
SerialPort* g_ports[3];
ProtocolParse* g_parser;
RingBuffer* g_ringBuffer;
ThreadPool* g_threadPool;
DeviceManager* g_deviceManager;
CanBridge* g_canBridge;
NorthboundManager* g_northbound;
TcpServer* g_tcpServer;       // 新增
std::atomic<bool> g_running(true);

// ==================== 静默模式 ====================
// MULTILINK_QUIET=1 时关闭逐帧/逐包调试日志（压力测试等高性能场景使用），
// 避免多线程抢 std::cout 的全局锁成为吞吐瓶颈；错误日志和周期统计不受影响。
static inline bool verboseLog() {
    static const bool v = (getenv("MULTILINK_QUIET") == nullptr);
    return v;
}

// 到达时间戳（CLOCK_MONOTONIC，微秒）：单调时钟，不受系统时间修改影响，
// 是智驾多传感器时间对齐的标准做法（对比 wall-clock 会被 NTP 跳变干扰）
static inline uint64_t nowUs() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}


// ==================== bug ====================
void buggy(int *arr,int n){
    for (int i = 0; i <= n; i++)
    {
        arr[i] = i*2;
    }
    
}


// ==================== 信号处理 ====================
void signalHandler(int sig) {
    std::cout << "\n收到信号 " << sig << "，正在退出..." << std::endl;
    g_running = false;
}

// ==================== 辅助函数 ====================
SerialPort* findPortByFd(int fd) {
    for (int i = 0; i < 3; i++) {
        if (g_ports[i] && g_ports[i]->getFd() == fd) {
            return g_ports[i];
        }
    }
    return nullptr;
}



// ==================== SocketCAN 辅助函数（新增） ====================
static int createCanSocket(const std::string& ifname) {
    int s = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (s < 0) {
        std::cerr << "[CAN] socket() 失败: " << strerror(errno) << std::endl;
        return -1;
    }

    // 设置为非阻塞
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0 || fcntl(s, F_SETFL, flags | O_NONBLOCK) < 0) {
        std::cerr << "[CAN] fcntl 设置非阻塞失败: " << strerror(errno) << std::endl;
        close(s);
        return -1;
    }

    struct sockaddr_can addr;
    struct ifreq ifr;
    // 清零整个结构体！否则未初始化的填充字节会被 bind() 读到
    // （valgrind 报 "bind points to uninitialised byte(s)" 的真实 bug）
    memset(&addr, 0, sizeof(addr));
    memset(&ifr, 0, sizeof(ifr));

    strcpy(ifr.ifr_name, ifname.c_str());
    if (ioctl(s, SIOCGIFINDEX, &ifr) < 0) {
        std::cerr << "[CAN] ioctl SIOCGIFINDEX 失败: " << strerror(errno) << std::endl;
        close(s);
        return -1;
    }

    addr.can_family = AF_CAN;
    addr.can_ifindex = ifr.ifr_ifindex;

    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[CAN] bind 失败: " << strerror(errno) << std::endl;
        close(s);
        return -1;
    }

    std::cout << "[CAN] 创建套接字成功，接口 " << ifname << "，fd=" << s << std::endl;
    return s;
}



// ==================== 应用配置（配置驱动，替代硬编码） ====================
struct AppConfig {
    std::vector<std::string> serialPorts;   // 串口设备路径列表
    std::string canInterface;               // CAN 接口名
    int tcpPort;                            // TCP 监听端口
    int maxConnections;                     // TCP 最大连接数
    std::string northboundIp;               // 北向云端 IP
    int northboundPort;                     // 北向云端端口
    std::string dbcFile;                    // DBC 信号定义文件路径
};

// 读取 config.json；文件缺失或解析失败时回退到默认值（保证程序仍能启动）
AppConfig loadConfig(const std::string& path) {
    AppConfig cfg;
    // 默认值（配置文件缺失时也能跑）
    cfg.serialPorts    = {"/tmp/ttyV0", "/tmp/ttyV2", "/tmp/ttyV4"};
    cfg.canInterface   = "vcan0";
    cfg.tcpPort        = 8888;
    cfg.maxConnections = 100;
    cfg.northboundIp   = "127.0.0.1";
    cfg.northboundPort = 9999;
    cfg.dbcFile        = "config/vehicle.dbc";

    std::ifstream f(path);
    if (!f.is_open()) {
        std::cerr << "[Config] 未找到 " << path << "，使用默认配置" << std::endl;
        return cfg;
    }
    try {
        nlohmann::json j;
        f >> j;
        if (j.contains("serial_ports"))    cfg.serialPorts    = j["serial_ports"].get<std::vector<std::string>>();
        if (j.contains("can_interface"))   cfg.canInterface   = j["can_interface"];
        if (j.contains("tcp_port"))        cfg.tcpPort        = j["tcp_port"];
        if (j.contains("max_connections")) cfg.maxConnections = j["max_connections"];
        if (j.contains("northbound_ip"))   cfg.northboundIp   = j["northbound_ip"];
        if (j.contains("northbound_port")) cfg.northboundPort = j["northbound_port"];
        if (j.contains("dbc_file"))        cfg.dbcFile        = j["dbc_file"];
        std::cout << "[Config] 配置加载成功: " << path << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "[Config] 解析失败: " << e.what() << "，使用默认配置" << std::endl;
    }
    return cfg;
}

// ==================== 协议解析回调 ====================
void onFrameReceived(const FrameData& frame) {
    if (!g_deviceManager) return;

    // ---- CAN 帧分支 ----
    if (frame.dataType == CanBridge::CAN_DATA_TYPE && g_canBridge) {
        g_canBridge->onProtocolFrame(frame.dataType, frame.data);
        return;
    }

    // ---- 普通业务帧分支 ----
    DeviceState state = g_deviceManager->updateActivity(frame.deviceId);
    // 用 nlohmann/json 构造 JSON 并上报（替代手拼字符串，避免格式错误）
    if (g_northbound) {
        nlohmann::json j;
        j["dev"]  = frame.deviceId;
        j["type"] = frame.dataType;
        j["len"]  = frame.data.size();
        j["ts"]   = frame.tsUs;   // 到达时间戳：多传感器数据时间对齐（智驾融合基础）
        std::string s = j.dump() + "\n";
        std::vector<uint8_t> reportData(s.begin(), s.end());
        g_northbound->reportData(reportData);
    }

    if (verboseLog()) {
        const char* stateStr = "";
        switch (state) {
            case DeviceState::OFFLINE: stateStr = "离线";   break;
            case DeviceState::ONLINE:  stateStr = "在线";   break;
            case DeviceState::WORKING: stateStr = "工作中"; break;
            case DeviceState::ALARM:   stateStr = "告警";   break;
        }
        std::cout << "[业务] 设备" << (int)frame.deviceId << " 状态=" << stateStr;
        if (frame.dataType == 0x10 && frame.data.size() >= 1) {
            std::cout << " 温度=" << (int)frame.data[0] << "℃";
        }
        std::cout << std::endl;
    }

    // 告警判定是业务逻辑，静默模式下也必须执行（与日志无关）
    if (frame.dataType == 0x10 && frame.data.size() >= 1 && frame.data[0] > 70) {
        g_deviceManager->recordAlarm(frame.deviceId, "温度过高: " + std::to_string(frame.data[0]) + "℃");
    }
}

// ==================== 模拟数据发送 ====================
void sendTestFrame(const std::string& devicePath, uint8_t deviceId,
                   uint8_t dataType, const std::vector<uint8_t>& data) {
    int fd = open(devicePath.c_str(), O_RDWR);
    if (fd < 0) {
        std::cerr << "无法打开 " << devicePath << std::endl;
        return;
    }
    std::vector<uint8_t> frame = ProtocolParse::buildFrame(deviceId, dataType, data);
    write(fd, frame.data(), frame.size());
    std::cout << "[测试] 向 " << devicePath << " 发送了 " << frame.size() << " 字节" << std::endl;
    close(fd);
}

// ==================== 模拟发送 CAN 帧 ====================
void sendTestCanFrame(const std::string& devicePath, uint32_t canId,
                      uint8_t dlc, const uint8_t* data) {
    int fd = open(devicePath.c_str(), O_RDWR);
    if (fd < 0) {
        std::cerr << "无法打开 " << devicePath << std::endl;
        return;
    }

    CanFrame cf;
    cf.can_id = canId;
    cf.dlc    = dlc;
    memset(cf.data, 0, sizeof(cf.data));
    memcpy(cf.data, data, dlc);

    std::vector<uint8_t> frame = CanBridge::encodeCanFrame(cf);
    write(fd, frame.data(), frame.size());
    std::cout << "[测试] 向 " << devicePath
              << " 发送 CAN 帧 ID=0x" << std::hex << canId << std::dec
              << " DLC=" << (int)dlc << std::endl;
    close(fd);
}

// ==================== 主函数 ====================
int main() {

    // int data[5]={0};
    // buggy(data,5);
    // printf("data[4]=%d\n",data[4]);
    // // bug over

    // int* p = nullptr;
    // *p = 42;   // ← 空指针解引用，必崩溃！


    //内存泄漏	分配了忘记释放
    // int* leak=new int[100];
    // delete[] leak;

    // 数组内存initial
    // int arr[5]={0};
    // arr[10]=45;
    // std::cout<<arr[10]<<std::endl;




    
    std::cout << "========== MultiLink 启动 ==========" << std::endl;

    signal(SIGINT, signalHandler);
    signal(SIGPIPE, SIG_IGN);

    // ---- 加载配置（配置驱动，替代硬编码） ----
    AppConfig cfg = loadConfig("config.json");

    // ---- 初始化各模块 ----
    ProtocolParse parser;
    parser.setFrameCallback(onFrameReceived);
    g_parser = &parser;

    // 环形队列容量：默认 65536，可用 MULTILINK_RING_SIZE 调整（自动向上取 2 的幂）
    size_t ringSize = 65536;
    if (const char* rs = getenv("MULTILINK_RING_SIZE")) {
        unsigned long v = strtoul(rs, nullptr, 10);
        if (v >= 16) ringSize = v;
    }
    size_t ringPow2 = 1;
    while (ringPow2 < ringSize) ringPow2 <<= 1;
    RingBuffer ringBuffer(ringPow2);
    g_ringBuffer = &ringBuffer;

    ThreadPool threadPool(4);
    g_threadPool = &threadPool;

    DeviceManager deviceManager;
    g_deviceManager = &deviceManager;
    deviceManager.addDevice(1);
    deviceManager.addDevice(2);
    deviceManager.addDevice(3);

    // NorthboundManager初始化
    NorthboundManager northbound;
    g_northbound = &northbound;
    northbound.init(cfg.northboundIp, cfg.northboundPort);  // 云端地址来自配置
    northbound.start();


    // ---- 初始化 CAN 桥接 ----
    CanBridge canBridge;

    // ---- SOME/IP 发布者：DBC 信号以"服务事件"形式发布 ----
    // 对标 AUTOSAR Adaptive 的面向服务通信：每个 CAN 报文 = 一个服务
    // （serviceId = CAN ID），每个信号 = 一个事件（eventId = 信号序号）。
    // 智驾语境：传感器/ECU 数据通过 SOME/IP 事件供上层应用订阅，
    // 本模块是这条链路的"发布端"最小实现。端口可用 SOMEIP_PORT 环境变量覆盖。
    SomeIpPublisher someIpPub;
    uint16_t someipPort = 7777;
    if (const char* sp = getenv("SOMEIP_PORT")) {
        someipPort = (uint16_t)atoi(sp);
    }
    someIpPub.init(someipPort);

    canBridge.setSignalCallback([&someIpPub](uint32_t canId, const std::string& name, double value, const std::string& unit) {
        // 打印（原来 DBC 解析打印也可以移到这里）
        std::cout << "[DBC] " << name << " = " << value << " " << unit << std::endl;

        // 用 nlohmann/json 构造 JSON 并上报
        if (g_northbound) {
            nlohmann::json j;
            j["id"]   = canId;
            j["sig"]  = name;
            j["val"]  = value;
            j["unit"] = unit;
            std::string s = j.dump() + "\n";
            std::vector<uint8_t> reportData(s.begin(), s.end());
            g_northbound->reportData(reportData);
        }

        // SOME/IP 事件发布：serviceId=CAN ID，payload=JSON（信号名+物理值）
        nlohmann::json ev;
        ev["sig"]  = name;
        ev["val"]  = value;
        ev["unit"] = unit;
        std::string evStr = ev.dump();
        std::vector<uint8_t> evData(evStr.begin(), evStr.end());
        someIpPub.publish((uint16_t)canId, 1, evData);
    });

    // ---- SOME/IP 持续发布演示线程（MULTILINK_SOMEIP_DEMO=1 开启）----
    // 问题：网关自测只在启动时发几帧事件，订阅端手动 subscribe 会错过。
    // 开启后每 500ms 周期发布一轮 DBC 信号事件，演示发布/订阅闭环更直观。
    std::thread someipDemoThread;
    if (getenv("MULTILINK_SOMEIP_DEMO") != nullptr) {
        someipDemoThread = std::thread([&someIpPub]() {
            double t = 0;
            while (g_running) {
                t += 0.5;
                auto publish = [&](uint16_t svc, const std::string& name,
                                   double val, const std::string& unit) {
                    nlohmann::json ev;
                    ev["sig"] = name; ev["val"] = val; ev["unit"] = unit;
                    std::string s = ev.dump();
                    std::vector<uint8_t> d(s.begin(), s.end());
                    someIpPub.publish(svc, 1, d);
                };
                // 模拟整车多传感器信号（8 个信号，跨 4 个服务）：
                //   0x123=动力域(车速/转速) 0x100=定位(GPS) 0x200=IMU 0x300=车身域
                publish(0x123, "VehicleSpeed", 10.0 + 30.0 * (1 + std::sin(t)), "km/h");
                publish(0x123, "RPM",           800 + 2000 * (1 + std::sin(t * 0.7)), "rpm");
                publish(0x300, "EngineTemp",    80 + 10 * std::sin(t * 0.3), "degC");
                publish(0x300, "SteeringAngle", 20 * std::sin(t * 0.5), "deg");
                publish(0x100, "Longitude",     108.9 + t * 0.001, "deg");
                publish(0x100, "Latitude",       34.2 + t * 0.001, "deg");
                publish(0x100, "Altitude",      100 + 2 * std::sin(t), "m");
                publish(0x200, "AccelX",         1.0 + std::sin(t), "m/s2");
                publish(0x200, "GyroY",          0.5 * std::cos(t * 1.3), "deg/s");
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
            }
        });
        std::cout << "[SOME/IP] 持续发布演示已开启（每500ms一轮，MULTILINK_SOMEIP_DEMO=1）" << std::endl;
    }

    // ====== 加载 DBC 信号定义（配置驱动，替代硬编码注册） ======
    DbcParser dbcParser;
    if (dbcParser.load(cfg.dbcFile)) {
        canBridge.setDbcParser(&dbcParser);   // 注入 DBC 解析器，CAN 帧按 DBC 定义解析
    } else {
        std::cerr << "[警告] DBC 文件加载失败: " << cfg.dbcFile
                  << "，CAN 信号解析功能不可用" << std::endl;
    }



    canBridge.setCanFrameCallback([](const CanFrame& frame) {
        if (frame.can_id == 0x100) {  // GPS ID
            std::cout << "[GPS ] 经度字节=" << (int)frame.data[0]
                      << " 纬度字节=" << (int)frame.data[1] << std::endl;
        } else if (frame.can_id == 0x200) {  // IMU ID
            std::cout << "[IMU ] 加速度=" << (int)frame.data[0] << std::endl;
        }
    });
    g_canBridge = &canBridge;
    EpollManager epollMgr;
    // ---- 初始化 TCP 服务器（新增）----
    TcpServer tcpServer;
    g_tcpServer = &tcpServer;
    // 设置 TCP 数据回调（与串口数据走同一套处理流程）
    tcpServer.setDataCallback([&](int fd, const std::vector<uint8_t>& data) {
        if (verboseLog()) {
            std::cout << "[TCP] fd=" << fd << " 收到 " << data.size() << " 字节" << std::endl;
        }
        
        // 放入环形队列，与串口数据统一处理
        QueueItem item;
        item.fd = fd;
        item.data = data;
        item.timestampUs = nowUs();   // 到达时间戳（TCP 链路）

        if (!ringBuffer.push(item)) {
            std::cerr << "[TCP] 环形队列满了，数据丢弃！" << std::endl;
        }
    });

    // 设置 TCP 新连接回调
    tcpServer.setConnectionCallback([&](int fd, const std::string& ip, uint16_t port) {
        std::cout << "[TCP] 新连接 fd=" << fd << " " << ip << ":" << port << std::endl;
        epollMgr.addFd(fd);   // ← 加入 epoll
    });

    // 设置 TCP 断开连接回调
    tcpServer.setDisconnectCallback([&](int fd) {
        std::cout << "[TCP] 连接断开 fd=" << fd << std::endl;
        epollMgr.removeFd(fd); // ← 从 epoll 移除
    });

    // 启动 TCP 服务器（端口来自配置）
    if (!tcpServer.start(cfg.tcpPort, cfg.maxConnections)) {
        std::cerr << "[TCP] 服务器启动失败" << std::endl;
    }



    std::mutex parserMutex; 
    // ---- 分发线程 ----
    std::thread dispatcher([&]() {
        std::cout << "[分发线程] 已启动" << std::endl;
        while (g_running) {
            QueueItem item;
            if (ringBuffer.pop(item)) {
                g_threadPool->addTask([item, &parser, &parserMutex]() {
                    std::lock_guard<std::mutex> lock(parserMutex);
                    parser.setArrivalTs(item.timestampUs);  // 注入到达时间戳
                    parser.parseData(item.data.data(), item.data.size());
                });
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        std::cout << "[分发线程] 已退出" << std::endl;
    });

    // ---- 打开串口（路径来自配置） ----
    int portCount = std::min(3, (int)cfg.serialPorts.size());
    for (int i = 0; i < portCount; i++) {
        g_ports[i] = new SerialPort(cfg.serialPorts[i]);
        if (!g_ports[i]->open(115200)) {
            std::cerr << "打开 " << cfg.serialPorts[i] << " 失败" << std::endl;
            // 非致命错误，继续
        } else {
            std::cout << "打开 " << cfg.serialPorts[i] << " 成功，fd=" << g_ports[i]->getFd() << std::endl;
            epollMgr.addFd(g_ports[i]->getFd());
        }
    }

    // ---- 添加 TCP 监听 socket 到 epoll（新增）----
    if (tcpServer.isRunning()) {
        epollMgr.addFd(tcpServer.getListenFd());
        std::cout << "[TCP] 监听 socket fd=" << tcpServer.getListenFd() << " 已加入 epoll" << std::endl;
    }

    // ==================== 新增：创建并添加 CAN socket ====================
    int canFd = createCanSocket(cfg.canInterface);
    if (canFd >= 0) {
        if (!epollMgr.addFd(canFd)) {
            std::cerr << "[CAN] 加入 epoll 失败" << std::endl;
            close(canFd);
            canFd = -1;
        } else {
            std::cout << "[CAN] " << cfg.canInterface << " 已加入 epoll，fd=" << canFd << std::endl;
        }
    }


    // ---- 发送线程（模拟普通帧 + CAN 帧）----
    // 压力测试模式下（MULTILINK_NO_SELFTEST=1）关闭自测发送，
    // 避免自测帧干扰压测的端到端丢帧率统计。
    std::thread senderThread;
    bool selfTestEnabled = (getenv("MULTILINK_NO_SELFTEST") == nullptr);
    if (selfTestEnabled) {
        senderThread = std::thread([&]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            std::cout << "\n[发送线程] 开始发送测试数据..." << std::endl;

            sendTestFrame("/tmp/ttyV1", 1, 0x10, {25, 30});
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            sendTestFrame("/tmp/ttyV3", 2, 0x11, {60});
            std::this_thread::sleep_for(std::chrono::milliseconds(300));

            uint8_t gpsData[8] = {0x12, 0x34, 0x56, 0x78, 0x00, 0x00, 0x00, 0x00};
            sendTestCanFrame("/tmp/ttyV1", 0x100, 4, gpsData);
            std::this_thread::sleep_for(std::chrono::milliseconds(300));

            uint8_t imuData[8] = {0x05, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
            sendTestCanFrame("/tmp/ttyV3", 0x200, 1, imuData);

            std::cout << "[发送线程] 发送完成" << std::endl;
        });
    }

    // ---- 心跳检测线程 ----
    std::thread heartbeatThread([&]() {
        while (g_running) {
            std::this_thread::sleep_for(std::chrono::seconds(5));
            deviceManager.checkHeartbeat(10);
            deviceManager.printStats();
            std::cout << "[CAN统计] 收帧=" << canBridge.getRecvCount()
                    << " 错误=" << canBridge.getErrCount() << std::endl;

            // ====== 新增：计算总收帧数 ======
            uint64_t totalFrames = canBridge.getRecvCount();
            auto ids = deviceManager.getAllDeviceIds();
            for (int id : ids) {
                DeviceInfo info;
                if (deviceManager.getDeviceInfo(id, info)) {
                    totalFrames += info.dataCount;
                }
            }
            std::cout << "[总计] 总收帧=" << totalFrames << std::endl;
        }
        std::cout << "[心跳线程] 已退出" << std::endl;
    });

    // // ====== 新增：死锁触发线程 ======
    // std::thread deadlockThread([&]() {
    //     std::this_thread::sleep_for(std::chrono::seconds(1));  // 等程序启动完
    //     std::cout << "\n[死锁测试] 开始触发死锁..." << std::endl;
        
    //     // 多次调用 updateActivity，触发死锁
    //     for (int i = 0; i < 10; i++) {
    //         std::cout << "[死锁测试] 调用 updateActivity(4) 第 " << i+1 << " 次" << std::endl;
    //         deviceManager.updateActivity(4);  // ← 新设备 ID=4，会触发 addDevice
    //         std::this_thread::sleep_for(std::chrono::milliseconds(100));
    //     }
    // });
    // // ====== 新增结束 ======


    // ---- 主事件循环 ----
    std::cout << "\n进入主事件循环，等待数据..." << std::endl;
    int emptyLoopCount = 0;

    while (g_running) {
        std::vector<EventInfo> events;
        int n = epollMgr.wait(1000, events);

        
        // if (n == -1) break;

        if (n == -1) {
            std::cerr << "[ERROR] epoll_wait failed: " << strerror(errno) << std::endl;
            // 不要 break，而是尝试继续，或者重置 epoll
            // 简单的处理：sleep 一下继续
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            continue;
        }

        if (n == 0) {
            // emptyLoopCount++;
            // if (emptyLoopCount > 10) {
            //     std::cout << "主循环空闲，退出程序" << std::endl;
            //     // break;//注释掉 break，让程序一直运行
            // }
            continue;
        }

        emptyLoopCount = 0;

        for (const auto& event : events) {
            int fd = event.fd;
            
            // 判断是否为 TCP 监听 socket
            if (tcpServer.isRunning() && fd == tcpServer.getListenFd()) {
                tcpServer.acceptNewConnection();
                continue;
            }
            
            // 判断是否为 TCP 客户端连接（O(1) 查询，替代每次事件重建连接列表）
            if (tcpServer.isActiveConnection(fd)) {
                tcpServer.handleReadable(fd);
                continue;
            }


            // ==================== 新增：处理 CAN socket 事件 ====================
            if (canFd >= 0 && fd == canFd) {
                struct can_frame frame;
                while (true) {
                    ssize_t n = read(fd, &frame, sizeof(frame));
                    if (n < 0) {
                        if (errno == EAGAIN || errno == EWOULDBLOCK) {
                            break; // 数据读完了
                        } else {
                            std::cerr << "[CAN] read 错误: " << strerror(errno) << std::endl;
                            break;
                        }
                    } else if (n == sizeof(frame)) {
                        // 成功读取一帧
                        CanFrame cf;
                        cf.can_id = frame.can_id;
                        cf.dlc = frame.can_dlc;   // 注意：新内核使用 can_dlc，旧版可能用 dlc
                        memcpy(cf.data, frame.data, 8);

                        // 利用 CanBridge 编码成 MultiLink 帧
                        std::vector<uint8_t> multiLinkFrame = CanBridge::encodeCanFrame(cf);

                        // 放入环形队列
                        QueueItem item;
                        item.fd = fd;   // 标记来源为 CAN
                        item.data = std::move(multiLinkFrame);
                        item.timestampUs = nowUs();   // 到达时间戳（CAN 链路）
                        if (!ringBuffer.push(item)) {
                            std::cerr << "[CAN] 环形队列已满，丢弃一帧" << std::endl;
                        } else if (verboseLog()) {
                            std::cout << "[CAN] 收到帧 ID=0x" << std::hex << cf.can_id << std::dec
                                      << " DLC=" << (int)cf.dlc << "，已入队" << std::endl;
                        }
                    } else {
                        std::cerr << "[CAN] 读取不完整帧，n=" << n << std::endl;
                        break;
                    }
                }
                continue; // 处理完 CAN 事件后继续下一个 event
            }
            // ================================================================


            // 原有串口处理逻辑
            SerialPort* port = findPortByFd(fd);
            if (port) {
                // ET 模式必须循环读到 EAGAIN
                while (true) {
                    uint8_t buffer[256];
                    ssize_t bytesRead = port->read(buffer, sizeof(buffer));
                    if (bytesRead <= 0) break;

                    if (verboseLog()) {
                        std::cout << "[epoll] fd=" << fd << " 读到 " << bytesRead << " 字节" << std::endl;
                        std::cout << "[RAW] ";
                        for(int j = 0; j < bytesRead; j++) printf("%02X ", buffer[j]);
                        printf("\n");
                    }


                    QueueItem item;
                    item.fd = fd;
                    item.data.assign(buffer, buffer + bytesRead);
                    item.timestampUs = nowUs();   // 到达时间戳（串口链路）

                    if (!ringBuffer.push(item)) {
                        std::cerr << "环形队列满了，丢弃数据！" << std::endl;
                    }
                }
            }
        }
    }

    // ---- 清理资源 ----
    std::cout << "\n正在清理资源..." << std::endl;
    g_running = false;

    if (tcpServer.isRunning()) {
        tcpServer.stop();
    }

    if (senderThread.joinable()) {
        senderThread.join();
    }
    if (someipDemoThread.joinable()) {
        someipDemoThread.join();
    }
    heartbeatThread.join();
    dispatcher.join();
    threadPool.stop();

    for (int i = 0; i < 3; i++) {
        if (g_ports[i]) {
            g_ports[i]->close();
            delete g_ports[i];
        }
    }

    std::cout << "========== MultiLink 退出 ==========" << std::endl;
    return 0;
}
