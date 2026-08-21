#include "ProtocolParse.h"
#include "CanBridge.h"
#include <iostream>
#include <fcntl.h>
#include <unistd.h>
#include <chrono>
#include <atomic>
#include <thread>
#include <cstring>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <net/if.h>
#include <sys/ioctl.h>

// ==================== 压测配置 ====================
struct Options {
    uint64_t totalFrames = 100000;   // 总发送帧数
    int      ratePerSec  = 1000;     // 目标速率（帧/秒，三通道合计）
    std::string serialPort = "/tmp/ttyV1";   // 串口通道（none 禁用）
    std::string tcpTarget  = "127.0.0.1:8888"; // TCP 通道（none 禁用）
    std::string canIface   = "vcan0";          // CAN 通道（none 禁用）
    int      tcpClients   = 1;       // TCP 并发连接数
};

// ==================== 统计计数器 ====================
static std::atomic<uint64_t> g_serialSent(0), g_serialFail(0);
static std::atomic<uint64_t> g_canSent(0),   g_canFail(0);
static std::atomic<uint64_t> g_tcpSent(0),   g_tcpFail(0);
static std::atomic<bool> g_running(true);

// ==================== 随机帧生成 ====================
std::vector<uint8_t> buildRandomFrame(uint8_t deviceId) {
    static std::random_device rd;
    static std::mt19937 gen(rd());
    static std::uniform_int_distribution<int> typeDist(0, 2);
    static std::uniform_int_distribution<uint8_t> byteDist(0, 255);

    int type = typeDist(gen);
    if (type == 0) {
        uint8_t dataType = 0x10;
        int len = 2 + (byteDist(gen) % 3);
        std::vector<uint8_t> data;
        for (int i = 0; i < len; i++) data.push_back(byteDist(gen));
        return ProtocolParse::buildFrame(deviceId, dataType, data);
    } else if (type == 1) {
        CanFrame cf;
        cf.can_id = 0x123;
        cf.dlc = 4;
        cf.data[0] = byteDist(gen);
        cf.data[1] = 0x00; cf.data[2] = 0x00; cf.data[3] = 0x00;
        return CanBridge::encodeCanFrame(cf);
    } else {
        CanFrame cf;
        cf.can_id = 0x100;
        cf.dlc = 4;
        cf.data[0] = byteDist(gen);
        cf.data[1] = byteDist(gen);
        cf.data[2] = byteDist(gen);
        cf.data[3] = byteDist(gen);
        return CanBridge::encodeCanFrame(cf);
    }
}

// ==================== 串口发送线程 ====================
void serialSender(const std::string& port, uint64_t totalFrames, int intervalUs) {
    int fd = open(port.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (fd < 0) {
        std::cerr << "[串口] 打开 " << port << " 失败，通道禁用" << std::endl;
        g_serialFail += totalFrames;
        return;
    }
    for (uint64_t i = 0; i < totalFrames && g_running; i++) {
        auto frame = buildRandomFrame(1);  // 设备ID=1
        if (write(fd, frame.data(), frame.size()) > 0) g_serialSent++;
        else g_serialFail++;
        std::this_thread::sleep_for(std::chrono::microseconds(intervalUs));
    }
    close(fd);
}

// ==================== CAN 发送线程 ====================
void canSender(const std::string& ifname, uint64_t totalFrames, int intervalUs) {
    int s = socket(PF_CAN, SOCK_RAW, CAN_RAW);
    if (s < 0) {
        std::cerr << "[CAN] socket 创建失败，通道禁用" << std::endl;
        g_canFail += totalFrames;
        return;
    }
    struct ifreq ifr;
    strcpy(ifr.ifr_name, ifname.c_str());
    if (ioctl(s, SIOCGIFINDEX, &ifr) < 0) {
        std::cerr << "[CAN] 接口 " << ifname << " 不存在，通道禁用" << std::endl;
        close(s);
        g_canFail += totalFrames;
        return;
    }
    struct sockaddr_can addr;
    addr.can_family = AF_CAN;
    addr.can_ifindex = ifr.ifr_ifindex;
    if (bind(s, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[CAN] bind 失败，通道禁用" << std::endl;
        close(s);
        g_canFail += totalFrames;
        return;
    }

    struct can_frame frame;
    frame.can_id = 0x123;
    frame.can_dlc = 4;
    frame.data[0] = 0xFA;
    frame.data[1] = 0x00; frame.data[2] = 0x00; frame.data[3] = 0x00;

    for (uint64_t i = 0; i < totalFrames && g_running; i++) {
        if (write(s, &frame, sizeof(frame)) > 0) g_canSent++;
        else g_canFail++;
        std::this_thread::sleep_for(std::chrono::microseconds(intervalUs));
    }
    close(s);
}

// ==================== TCP 发送线程（单连接） ====================
void tcpSender(const std::string& serverIp, int port, uint64_t totalFrames, int intervalUs) {
    int sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0) { g_tcpFail += totalFrames; return; }
    struct sockaddr_in addr;
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, serverIp.c_str(), &addr.sin_addr) <= 0) {
        std::cerr << "[TCP] 无效IP: " << serverIp << std::endl;
        close(sock);
        g_tcpFail += totalFrames;
        return;
    }
    if (connect(sock, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        std::cerr << "[TCP] 连接 " << serverIp << ":" << port << " 失败，通道禁用" << std::endl;
        close(sock);
        g_tcpFail += totalFrames;
        return;
    }

    for (uint64_t i = 0; i < totalFrames && g_running; i++) {
        auto frame = buildRandomFrame(2);  // 设备ID=2
        if (write(sock, frame.data(), frame.size()) > 0) g_tcpSent++;
        else g_tcpFail++;
        std::this_thread::sleep_for(std::chrono::microseconds(intervalUs));
    }
    close(sock);
}

// ==================== 用法 ====================
void printUsage(const char* prog) {
    std::cout << "用法: " << prog << " [选项]\n"
              << "  --frames N        总发送帧数            (默认 100000)\n"
              << "  --rate N          目标速率 帧/秒         (默认 1000，三通道合计)\n"
              << "  --serial PATH     串口通道              (默认 /tmp/ttyV1，none 禁用)\n"
              << "  --tcp IP:PORT     TCP 通道              (默认 127.0.0.1:8888，none 禁用)\n"
              << "  --can IFACE       CAN 通道              (默认 vcan0，none 禁用)\n"
              << "  --tcp-clients N   TCP 并发连接数        (默认 1)\n"
              << "  --help            显示帮助\n"
              << "示例: " << prog << " --frames 50000 --rate 2000 --tcp-clients 50\n";
}

// ==================== 主函数 ====================
int main(int argc, char* argv[]) {
    Options opt;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 < argc) return argv[++i];
            std::cerr << "缺少参数值: " << a << std::endl;
            exit(1);
        };
        if (a == "--frames")      opt.totalFrames = std::stoull(next());
        else if (a == "--rate")   opt.ratePerSec = std::stoi(next());
        else if (a == "--serial") { opt.serialPort = next(); }
        else if (a == "--tcp")    { opt.tcpTarget  = next(); }
        else if (a == "--can")    { opt.canIface   = next(); }
        else if (a == "--tcp-clients") opt.tcpClients = std::stoi(next());
        else if (a == "--help")   { printUsage(argv[0]); return 0; }
        else { std::cerr << "未知参数: " << a << std::endl; printUsage(argv[0]); return 1; }
    }

    bool serialOn = (opt.serialPort != "none");
    bool tcpOn    = (opt.tcpTarget  != "none");
    bool canOn    = (opt.canIface   != "none");
    int  active   = (int)serialOn + (int)tcpOn + (int)canOn;
    if (active == 0) { std::cerr << "至少保留一个通道" << std::endl; return 1; }

    // 拆解 TCP 地址
    std::string tcpIp = "127.0.0.1";
    int tcpPort = 8888;
    if (tcpOn) {
        auto pos = opt.tcpTarget.rfind(':');
        if (pos != std::string::npos) {
            tcpIp = opt.tcpTarget.substr(0, pos);
            tcpPort = std::stoi(opt.tcpTarget.substr(pos + 1));
        } else {
            tcpIp = opt.tcpTarget;
        }
    }

    uint64_t framesPerChannel = opt.totalFrames / active;
    uint64_t tcpFrames = framesPerChannel + (opt.totalFrames - framesPerChannel * active);
    int intervalUs = (1000000 / opt.ratePerSec) * active;
    if (intervalUs < 10) intervalUs = 10;  // 最小间隔，防止忙等失控

    std::cout << "========== MultiLink 三通道压力测试 ==========" << std::endl;
    std::cout << "串口: " << (serialOn ? opt.serialPort : "禁用") << " (设备ID=1)"
              << "  " << framesPerChannel << " 帧" << std::endl;
    std::cout << "CAN : " << (canOn ? opt.canIface : "禁用") << " (固定车速帧)"
              << "  " << framesPerChannel << " 帧" << std::endl;
    std::cout << "TCP : " << (tcpOn ? opt.tcpTarget : "禁用") << " (设备ID=2)"
              << "  " << tcpFrames << " 帧, 并发连接 " << opt.tcpClients << std::endl;
    std::cout << "目标: " << opt.totalFrames << " 帧 @ " << opt.ratePerSec
              << " 帧/秒 (每通道间隔 " << intervalUs << "us)" << std::endl;
    std::cout << "=================================================" << std::endl;

    auto t0 = std::chrono::steady_clock::now();

    std::vector<std::thread> threads;
    if (serialOn) threads.emplace_back(serialSender, opt.serialPort, framesPerChannel, intervalUs);
    if (canOn)    threads.emplace_back(canSender,    opt.canIface,   framesPerChannel, intervalUs);
    if (tcpOn) {
        uint64_t perClient = tcpFrames / opt.tcpClients;
        uint64_t rem = tcpFrames - perClient * opt.tcpClients;
        for (int c = 0; c < opt.tcpClients; c++) {
            uint64_t n = perClient + (c == 0 ? rem : 0);
            threads.emplace_back(tcpSender, tcpIp, tcpPort, n, intervalUs * opt.tcpClients);
        }
    }
    for (auto& t : threads) t.join();
    g_running = false;

    auto t1 = std::chrono::steady_clock::now();
    double elapsedSec = std::chrono::duration<double>(t1 - t0).count();

    uint64_t totalSent = g_serialSent + g_canSent + g_tcpSent;
    uint64_t totalFail = g_serialFail + g_canFail + g_tcpFail;
    double qps = elapsedSec > 0 ? totalSent / elapsedSec : 0;
    double achieve = opt.ratePerSec > 0 ? (qps / opt.ratePerSec) * 100.0 : 0;

    std::cout << "\n========== 压测结果 ==========" << std::endl;
    std::cout << "串口发送: " << g_serialSent << " 帧, 失败 " << g_serialFail << std::endl;
    std::cout << "CAN发送:  " << g_canSent    << " 帧, 失败 " << g_canFail    << std::endl;
    std::cout << "TCP发送:  " << g_tcpSent    << " 帧, 失败 " << g_tcpFail    << " (" << opt.tcpClients << " 个并发连接)" << std::endl;
    std::cout << "总发送:   " << totalSent << " 帧, 失败 " << totalFail << std::endl;
    std::cout << "总耗时:   " << elapsedSec << " 秒" << std::endl;
    std::cout << "实测吞吐: " << qps << " 帧/秒 (有效通道 " << active << "/" << 3
              << ", 目标 " << opt.ratePerSec << " 帧/秒, 达成 " << achieve << "%)" << std::endl;
    std::cout << "丢帧率:   对比主程序日志(scripts/run_stress.sh 自动统计)" << std::endl;
    std::cout << "===============================" << std::endl;
    return 0;
}
