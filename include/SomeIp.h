#ifndef SOMEIP_H
#define SOMEIP_H

#include <cstdint>
#include <vector>
#include <string>

// ============================================================
// 极简 SOME/IP（面向服务的车载通信，对标 AUTOSAR Adaptive）
// ------------------------------------------------------------
// 概念：
//   SOME/IP 是车载以太网上的"面向服务"通信协议，Adaptive AUTOSAR
//   的通信核心（ara::com 底层）。核心两点：
//   ① 服务（Service）：一个可被调用的能力，用 Service ID 标识
//   ② 事件发布/订阅（Publish/Subscribe）：生产者发事件，消费者
//      订阅同一 Service ID 的事件，双方不直接认识（解耦）
// 消息格式（简化）：
//   ┌────────────┬────────────┬──────────────┬──────────────┐
//   │ ServiceID  │  EventID   │   Length(4B) │   Payload    │
//   │   (2B)     │   (2B)     │   大端       │              │
//   └────────────┴────────────┴──────────────┴──────────────┘
//   头 8 字节 + 负载；ID 和长度按网络字节序（大端）
// 简化说明（面试可讲）：真实 SOME/IP 还有 Message Type/Return Code、
//   多播服务发现(SD)、请求/响应等方法调用，本实现聚焦发布/订阅
//   核心路径，服务用静态注册（不做多播发现）。
// ============================================================

// SOME/IP 消息头大小：2+2+4 = 8 字节
static constexpr size_t SOMEIP_HEADER_LEN = 8;

// 编码：serviceId/eventId/负载 → 完整 SOME/IP 消息字节流
std::vector<uint8_t> someipEncode(uint16_t serviceId,
                                  uint16_t eventId,
                                  const std::vector<uint8_t>& payload);

// 解码：字节流 → serviceId/eventId/负载；返回 false 表示格式非法
bool someipDecode(const uint8_t* data, size_t len,
                  uint16_t& serviceId, uint16_t& eventId,
                  std::vector<uint8_t>& payload);

// SOME/IP 发布者（Publisher）：把事件发到指定 UDP 端口
// 类比（广播站）：电台(Publisher)把节目(Event)播到固定频率(端口)，
//                 订阅者(Subscriber)调到这个频率就能听
class SomeIpPublisher {
public:
    SomeIpPublisher() = default;
    ~SomeIpPublisher();

    // 初始化：创建 UDP 套接字并指定目标端口
    bool init(uint16_t port);

    // 发布一个事件（serviceId 类比"频道号"，eventId 类比"节目号"）
    bool publish(uint16_t serviceId, uint16_t eventId,
                 const std::vector<uint8_t>& payload);

private:
    int sockFd_ = -1;        // UDP 套接字（发事件用）
    int port_ = 0;           // 目标端口（订阅端监听这个端口）
};

#endif // SOMEIP_H
