#ifndef RINGBUFFER_H
#define RINGBUFFER_H
#include <vector>
#include <atomic>
#include <cstdint>
#include <cstddef>

struct QueueItem
{
    int fd;
    std::vector<uint8_t> data;
    uint64_t timestampUs = 0;   // 到达时间戳（CLOCK_MONOTONIC，微秒）：
                                // 多传感器数据按统一时间对齐（智驾融合/回放的前提）
};
class RingBuffer
{
private:
    inline size_t mask(size_t pos) const{
        return pos & (capacity_ - 1);
    }
    std::vector<QueueItem> buffer_;
    size_t capacity_;
    std::atomic<size_t> write_pos_;
    std::atomic<size_t> read_pos_;
public:
    explicit RingBuffer(size_t size);
    ~RingBuffer();
    bool push(const QueueItem& item);
    bool pop(QueueItem& item);
    bool isEmpty() const;
    bool isFull() const;
    size_t capacity() const {return capacity_;}

};




#endif