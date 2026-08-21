#include "CanBridge.h"
#include "ProtocolParse.h"
#include <iostream>
#include <cstring>

// ==================== 构造/析构 ====================
CanBridge::CanBridge()
    : dbc_(nullptr), recvCount_(0), errCount_(0) {
}

CanBridge::~CanBridge() {
}

// ==================== 设置回调 ====================
void CanBridge::setCanFrameCallback(CanFrameCallback cb) {
    callback_ = cb;
}

void CanBridge::setSignalCallback(SignalCallback cb) {
    signalCallback_ = cb;
}

// ==================== 编码：CanFrame → 串口字节流 ====================
std::vector<uint8_t> CanBridge::encodeCanFrame(const CanFrame& frame) {
    std::vector<uint8_t> payload;
    payload.reserve(CAN_PAYLOAD_LEN);

    // CAN_ID 大端序
    payload.push_back((frame.can_id >> 24) & 0xFF);
    payload.push_back((frame.can_id >> 16) & 0xFF);
    payload.push_back((frame.can_id >>  8) & 0xFF);
    payload.push_back((frame.can_id >>  0) & 0xFF);

    payload.push_back(frame.dlc);

    for (int i = 0; i < 8; i++) {
        payload.push_back(i < frame.dlc ? frame.data[i] : 0x00);
    }

    return ProtocolParse::buildFrame(CAN_DEVICE_ID, CAN_DATA_TYPE, payload);
}

// ==================== 解码：数据域 → CanFrame ====================
bool CanBridge::decodeCanFrame(const std::vector<uint8_t>& data, CanFrame& frame) {
    if (data.size() < CAN_PAYLOAD_LEN) {
        std::cerr << "CanBridge: payload too short, size=" << data.size() << std::endl;
        return false;
    }

    frame.can_id  = (uint32_t)data[0] << 24;
    frame.can_id |= (uint32_t)data[1] << 16;
    frame.can_id |= (uint32_t)data[2] <<  8;
    frame.can_id |= (uint32_t)data[3];

    frame.dlc = data[4];
    if (frame.dlc > 8) {
        std::cerr << "CanBridge: invalid DLC=" << (int)frame.dlc << std::endl;
        return false;
    }

    memset(frame.data, 0, sizeof(frame.data));
    for (int i = 0; i < 8; i++) {
        frame.data[i] = data[5 + i];
    }

    return true;
}

// ==================== 收到 MultiLink 协议帧时调用 ====================
void CanBridge::onProtocolFrame(uint8_t dataType, const std::vector<uint8_t>& data) {
    if (dataType != CAN_DATA_TYPE) {
        return;
    }

    CanFrame frame;
    if (!decodeCanFrame(data, frame)) {
        errCount_++;
        return;
    }

    recvCount_++;

    std::cout << "[CAN] ID=0x" << std::hex << frame.can_id << std::dec
              << " DLC=" << (int)frame.dlc << " DATA=[ ";
    for (int i = 0; i < frame.dlc; i++) {
        std::cout << "0x" << std::hex << (int)frame.data[i] << std::dec << " ";
    }
    std::cout << "]" << std::endl;

    // ====== 复用 DbcParser 解析信号（Intel + Motorola 双字节序 + 有符号） ======
    if (dbc_) {
        const std::vector<CanSignal>* sigs = dbc_->getSignals(frame.can_id);
        if (sigs) {
            for (const auto& sig : *sigs) {
                uint64_t raw = CanUtils::extractRawValue(
                    frame.data, sig.startBit, sig.length, sig.isBigEndian);

                // 符号扩展（有符号数）
                if (sig.isSigned) {
                    uint64_t signMask = 1ULL << (sig.length - 1);
                    if (raw & signMask) {
                        raw |= (~0ULL << sig.length);
                    }
                }

                // 计算物理值
                double phys;
                if (sig.isSigned) {
                    int64_t signedVal = static_cast<int64_t>(raw);
                    phys = static_cast<double>(signedVal) * sig.factor + sig.offset;
                } else {
                    phys = static_cast<double>(raw) * sig.factor + sig.offset;
                }

                std::cout << "[DBC] " << sig.name << " = " << phys << " " << sig.unit << std::endl;

                // 如果设置了信号回调，则通知外部
                if (signalCallback_) {
                    signalCallback_(frame.can_id, sig.name, phys, sig.unit);
                }
            }
        }
    }

    if (callback_) {
        callback_(frame);
    }
}
