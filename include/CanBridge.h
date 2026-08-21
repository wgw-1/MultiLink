#ifndef CANBRIDGE_H
#define CANBRIDGE_H

#include "CanFrame.h"
#include "DbcParser.h"      // 复用 DBC 解析器（正则解析 + Intel/Motorola 双字节序 + 有符号）
#include <functional>
#include <vector>
#include <cstdint>
#include <atomic>
#include <string>

// ==================== CAN-UART 桥接模块 ====================
// 职责：
//   1. 把 CanFrame 打包成 MultiLink 协议帧 / 从协议帧还原 CanFrame（编解码）
//   2. 收到 CAN 帧后，用 DbcParser 解析出物理信号（比旧版只支持 Intel 小端更完整）
class CanBridge {
public:
    // CAN 帧到达回调（原始帧）
    using CanFrameCallback = std::function<void(const CanFrame&)>;
    // 信号解析回调（解析后的物理值）
    using SignalCallback = std::function<void(uint32_t canId, const std::string& name, double value, const std::string& unit)>;

    CanBridge();
    ~CanBridge();

    // 设置 CAN 帧接收回调（原始帧）
    void setCanFrameCallback(CanFrameCallback cb);
    // 设置信号解析回调（物理值）
    void setSignalCallback(SignalCallback cb);
    // 注入 DBC 解析器（由外部加载 .dbc 文件后传入）
    void setDbcParser(DbcParser* dbc) { dbc_ = dbc; }

    // 把 CanFrame 打包成 MultiLink 协议帧（供发送用）
    static std::vector<uint8_t> encodeCanFrame(const CanFrame& frame);

    // 从 MultiLink 协议帧数据域解析出 CanFrame
    static bool decodeCanFrame(const std::vector<uint8_t>& data, CanFrame& frame);

    // 收到一帧 MultiLink 协议数据后调用（由 onFrameReceived 分发）
    void onProtocolFrame(uint8_t dataType, const std::vector<uint8_t>& data);

    // 统计
    uint64_t getRecvCount() const { return recvCount_.load(); }
    uint64_t getErrCount()  const { return errCount_.load(); }

    // 常量
    static const uint8_t CAN_DEVICE_ID   = 0xFE;
    static const uint8_t CAN_DATA_TYPE   = 0xCA;
    static const uint8_t CAN_PAYLOAD_LEN = 13; // 4+1+8

private:
    CanFrameCallback callback_;
    SignalCallback signalCallback_;
    DbcParser* dbc_;                    // 复用 DBC 解析器（不再硬编码注册信号）
    std::atomic<uint64_t> recvCount_;
    std::atomic<uint64_t> errCount_;
};

#endif // CANBRIDGE_H
