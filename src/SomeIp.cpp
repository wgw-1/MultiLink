#include "SomeIp.h"

#include <cstring>
#include <iostream>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

// ==================== 编码（内存布局） ====================
// 大端：高字节在前
static void putU16(std::vector<uint8_t>& v, uint16_t x) {
    v.push_back((x >> 8) & 0xFF);
    v.push_back(x & 0xFF);
}
static void putU32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back((x >> 24) & 0xFF);
    v.push_back((x >> 16) & 0xFF);
    v.push_back((x >>  8) & 0xFF);
    v.push_back(x & 0xFF);
}

std::vector<uint8_t> someipEncode(uint16_t serviceId,
                                  uint16_t eventId,
                                  const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> msg;
    msg.reserve(SOMEIP_HEADER_LEN + payload.size());
    putU16(msg, serviceId);                 // 服务ID（频道号）
    putU16(msg, eventId);                   // 事件ID（节目号）
    putU32(msg, (uint32_t)payload.size());  // 负载长度（大端）
    msg.insert(msg.end(), payload.begin(), payload.end());
    return msg;
}

bool someipDecode(const uint8_t* data, size_t len,
                  uint16_t& serviceId, uint16_t& eventId,
                  std::vector<uint8_t>& payload) {
    if (len < SOMEIP_HEADER_LEN) return false;          // 头都不够，非法
    serviceId = (uint16_t)((data[0] << 8) | data[1]);
    eventId   = (uint16_t)((data[2] << 8) | data[3]);
    uint32_t plen = ((uint32_t)data[4] << 24) | ((uint32_t)data[5] << 16)
                  | ((uint32_t)data[6] << 8) | data[7];
    if (SOMEIP_HEADER_LEN + plen > len) return false;   // 长度对不上，非法
    payload.assign(data + SOMEIP_HEADER_LEN, data + SOMEIP_HEADER_LEN + plen);
    return true;
}

// ==================== 发布者 ====================
SomeIpPublisher::~SomeIpPublisher() {
    if (sockFd_ >= 0) {
        close(sockFd_);
        sockFd_ = -1;
    }
}

bool SomeIpPublisher::init(uint16_t port) {
    port_ = port;
    sockFd_ = socket(AF_INET, SOCK_DGRAM, 0);   // UDP 套接字
    if (sockFd_ < 0) {
        std::cerr << "[SOME/IP] socket 创建失败" << std::endl;
        return false;
    }
    std::cout << "[SOME/IP] 发布者初始化：目标端口 " << port << std::endl;
    return true;
}

bool SomeIpPublisher::publish(uint16_t serviceId, uint16_t eventId,
                              const std::vector<uint8_t>& payload) {
    if (sockFd_ < 0) return false;

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port_);                    // 目标端口
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // 本机回环（演示用）

    std::vector<uint8_t> msg = someipEncode(serviceId, eventId, payload);
    ssize_t n = sendto(sockFd_, msg.data(), msg.size(), 0,
                       (struct sockaddr*)&addr, sizeof(addr));
    if (n < 0) {
        std::cerr << "[SOME/IP] 发布失败 serviceId=0x"
                  << std::hex << serviceId << std::dec << std::endl;
        return false;
    }
    return true;
}
