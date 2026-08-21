#ifndef PROTOCOLPARSE_H
#define PROTOCOLPARSE_H

#include <vector>
#include <functional>
#include <cstdint>
#include <cstddef>

struct FrameData
{
    uint8_t deviceId;
    uint8_t dataType;
    uint8_t length;
    std::vector<uint8_t> data;
    uint8_t checksum;
    uint64_t tsUs = 0;      // 到达时间戳（从 QueueItem 透传，微秒）
};

class ProtocolParse
{
private:
    // enum ParseState{
    //     STATE_WAIT_HEADER1,
    //     STATE_WAIT_HEADER2,
    //     STATE_WAIT_DEVICE,
    //     STATE_WAIT_TYPE,
    //     STATE_WAIT_LEN,
    //     STATE_WAIT_DATA,
    //     STATE_WAIT_CHECKSUM,
    //     STATE_WAIT_FOOTER
    // };
    enum ParseState{
        STATE_WAIT_HEADER1,
        STATE_WAIT_HEADER2,
        STATE_WAIT_DEVICE,
        STATE_WAIT_TYPE,
        STATE_WAIT_LEN,
        STATE_WAIT_DATA,
        STATE_WAIT_CHECKSUM,
        STATE_WAIT_FOOTER

    };
    ParseState state_;
    uint8_t expectedLen_;
    std::vector<uint8_t> currentFrame_;
    uint8_t currentChecksum_;
    uint64_t arrivalTsUs_ = 0;   // 当前批次数据的到达时间戳（分发线程解析前设置）

    std::function<void(const FrameData&)> callback_;

    bool verifyChecksum(const std::vector<uint8_t>& frame);
    FrameData ParseToFrame(const std::vector<uint8_t>& frame);

    /* data */
public:


    ProtocolParse(/* args */);
    ~ProtocolParse();

    int parseData(const uint8_t* data,size_t len);
    void setFrameCallback(std::function<void(const FrameData&)> callback);
    // 解析前由分发线程注入时间戳（多线程下由 parserMutex 保护，安全）
    void setArrivalTs(uint64_t tsUs) { arrivalTsUs_ = tsUs; }
    static std::vector<uint8_t> buildFrame(
        uint8_t deviceId,
        uint8_t dataType,
        const std::vector<uint8_t>& data
    );

};















#endif