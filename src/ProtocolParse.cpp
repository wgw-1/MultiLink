#include "ProtocolParse.h"
#include <iostream>

ProtocolParse::ProtocolParse()
    : state_(STATE_WAIT_HEADER1),
      expectedLen_(0),
      currentChecksum_(0) {
    currentFrame_.clear();
}

ProtocolParse::~ProtocolParse() {}

void ProtocolParse::setFrameCallback(std::function<void(const FrameData&)> callback) {
    callback_ = callback;
}

// ========== 健壮的 ParseToFrame（带长度检查） ==========
FrameData ProtocolParse::ParseToFrame(const std::vector<uint8_t>& frame) {
    FrameData result;
    // 最小帧长度：AA 55 + ID + TYPE + LEN + 校验和 + 帧尾 = 7
    if (frame.size() < 7) {
        std::cerr << "[ParseToFrame] frame size " << frame.size() << " < 7, return empty" << std::endl;
        // 返回默认值，所有字段为0
        result.deviceId = 0;
        result.dataType = 0;
        result.length = 0;
        result.checksum = 0;
        return result;
    }
    result.deviceId = frame[2];
    result.dataType = frame[3];
    result.length = frame[4];
    result.data.clear();
    // 防止越界
    for (size_t i = 0; i < result.length && (5 + i) < frame.size(); i++) {
        result.data.push_back(frame[5 + i]);
    }
    result.checksum = frame[frame.size() - 2];
    result.tsUs = arrivalTsUs_;   // 带上到达时间戳（多传感器时间对齐用）
    return result;
}

// ========== 完全重写的 parseData，修复所有状态转换问题 ==========
int ProtocolParse::parseData(const uint8_t* data, size_t len) {
    int frameCount = 0;
    for (size_t i = 0; i < len; i++) {
        uint8_t byte = data[i];

        switch (state_) {
            case STATE_WAIT_HEADER1:
                if (byte == 0xAA) {
                    currentFrame_.clear();
                    currentFrame_.push_back(byte);
                    currentChecksum_ = byte;
                    state_ = STATE_WAIT_HEADER2;
                }
                break;

            case STATE_WAIT_HEADER2:
                if (byte == 0x55) {
                    currentFrame_.push_back(byte);
                    currentChecksum_ ^= byte;
                    state_ = STATE_WAIT_DEVICE;
                } else if (byte == 0xAA) {
                    // 重新同步：重新开始
                    currentFrame_.clear();
                    currentFrame_.push_back(byte);
                    currentChecksum_ = byte;
                    state_ = STATE_WAIT_HEADER2;  // 仍为 HEADER2
                } else {
                    // 非法字节，回到初始
                    state_ = STATE_WAIT_HEADER1;
                    currentFrame_.clear();
                    currentChecksum_ = 0;
                }
                break;

            case STATE_WAIT_DEVICE:
                currentFrame_.push_back(byte);
                currentChecksum_ ^= byte;
                state_ = STATE_WAIT_TYPE;
                break;

            case STATE_WAIT_TYPE:
                currentFrame_.push_back(byte);
                currentChecksum_ ^= byte;
                state_ = STATE_WAIT_LEN;
                break;

            case STATE_WAIT_LEN:
                currentFrame_.push_back(byte);
                currentChecksum_ ^= byte;
                expectedLen_ = byte;
                if (expectedLen_ == 0) {
                    state_ = STATE_WAIT_CHECKSUM;
                } else {
                    state_ = STATE_WAIT_DATA;
                }
                break;

            case STATE_WAIT_DATA:
                currentFrame_.push_back(byte);
                currentChecksum_ ^= byte;
                expectedLen_--;
                if (expectedLen_ == 0) {
                    state_ = STATE_WAIT_CHECKSUM;
                }
                break;

            case STATE_WAIT_CHECKSUM:
                currentFrame_.push_back(byte);
                if (currentChecksum_ == byte) {
                    state_ = STATE_WAIT_FOOTER;
                } else {
                    // 校验失败，丢弃当前帧，重新同步
                    state_ = STATE_WAIT_HEADER1;
                    currentFrame_.clear();
                    currentChecksum_ = 0;
                }
                break;

            case STATE_WAIT_FOOTER:
                if (byte == 0x0D) {
                    currentFrame_.push_back(byte);
                    // 解析前再次检查长度
                    if (currentFrame_.size() >= 7) {
                        FrameData frame = ParseToFrame(currentFrame_);
                        if (callback_) {
                            callback_(frame);
                        }
                        frameCount++;
                    } else {
                        std::cerr << "[ProtocolParse] footer received but frame too short, size=" << currentFrame_.size() << std::endl;
                    }
                }
                // 无论是否成功，都重置状态机
                state_ = STATE_WAIT_HEADER1;
                currentFrame_.clear();
                currentChecksum_ = 0;
                break;

            default:
                state_ = STATE_WAIT_HEADER1;
                currentFrame_.clear();
                currentChecksum_ = 0;
                break;
        }
    }
    return frameCount;
}

// ========== 校验和（未使用，但保留） ==========
bool ProtocolParse::verifyChecksum(const std::vector<uint8_t>& frame) {
    if (frame.size() < 7) return false;
    uint8_t calc = 0;
    for (size_t i = 0; i < frame.size() - 2; i++) {
        calc ^= frame[i];
    }
    return calc == frame[frame.size() - 2];
}

// ========== 构建帧（未修改） ==========
std::vector<uint8_t> ProtocolParse::buildFrame(
    uint8_t deviceId,
    uint8_t dataType,
    const std::vector<uint8_t>& data) {
    std::vector<uint8_t> frame;

    frame.push_back(0xAA);
    frame.push_back(0x55);
    frame.push_back(deviceId);
    frame.push_back(dataType);
    uint8_t len = static_cast<uint8_t>(data.size());
    frame.push_back(len);
    for (uint8_t byte : data) {
        frame.push_back(byte);
    }
    uint8_t checksum = 0;
    for (size_t i = 0; i < frame.size(); i++) {
        checksum ^= frame[i];
    }
    frame.push_back(checksum);
    frame.push_back(0x0D);
    return frame;
}