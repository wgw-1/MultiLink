#include "RingBuffer.h"
#include <stdexcept>
#include <iostream>

RingBuffer::RingBuffer(size_t size)
    :capacity_(size)
    ,write_pos_(0)
    ,read_pos_(0){
    if((size & (size - 1)) != 0){
        throw std::invalid_argument("RingBuffer size must be power of 2");
    }
    buffer_.resize(capacity_);
    }
RingBuffer::~RingBuffer(){}

// bool RingBuffer::push(const QueueItem& item) {
//     // 计算下一个写位置
    
//     size_t cur_write = write_pos_.load();
//     size_t next_write = mask(cur_write + 1);
//     // 检查是否满：下一个写位置 == 读位置
//     if (next_write == read_pos_.load()) {
//         // 队列满了，丢弃数据
//         std::cerr << "RingBuffer: full, dropping data" << std::endl;
//         return false;
//     }
//     buffer_[mask(cur_write)] = item;
    
//     // 更新写位置（原子操作，其他线程立即可见）
//     write_pos_.store(next_write);
    
//     return true;
// }


bool RingBuffer::push(const QueueItem& item){
    // SPSC：写线程只碰 write_pos_，读线程只碰 read_pos_，因此无需加锁。
    // 内存序说明：
    //  - 读 read_pos_ 用 acquire，确保能看到读线程最新 release 发布的 read_pos_
    //    （从而正确判断队列是否已满，不会覆盖还没被读走的数据）；
    //  - 写 write_pos_ 用 release，确保 buffer_[curwrite] 的写入先于 write_pos_ 的发布，
    //    读线程 acquire 到 write_pos_ 后一定能看到完整的数据（不会读到半成品）。
    size_t curwrite = write_pos_.load(std::memory_order_relaxed);
    size_t nextwrite = mask(curwrite+1);
    if(nextwrite == read_pos_.load(std::memory_order_acquire)){
        std::cerr<<"is fulled,failed to write"<<std::endl;
        return false;
    }
    buffer_[curwrite] = item;
    write_pos_.store(nextwrite, std::memory_order_release);
    return true;

}
// bool RingBuffer::pop(QueueItem& item) {
//     // 检查是否空：写位置 == 读位置
//     size_t cur_write = write_pos_.load();
//     size_t cur_read = read_pos_.load();
//     if (cur_write == cur_read) {
//         return false;  // 队列为空
//     }
    
//     // 从当前读位置取出数据
//     item = buffer_[cur_read];
    
//     // 更新读位置（原子操作）
//     read_pos_.store(mask(cur_read + 1));
    
//     return true;
// }

bool RingBuffer::pop(QueueItem &item){
    // 与 push 对称：
    //  - 读 write_pos_ 用 acquire，保证看到写线程 release 发布前的数据写入；
    //  - 写 read_pos_ 用 release，保证 item 被读走之后才推进 read_pos_。
    size_t cur_read = read_pos_.load(std::memory_order_relaxed);
    if(cur_read == write_pos_.load(std::memory_order_acquire)){
        return false;
    }
    item = buffer_[cur_read];
    read_pos_.store(mask(cur_read+1), std::memory_order_release);
    return true;
}
bool RingBuffer::isEmpty() const {
    return write_pos_.load() == read_pos_.load();
}

// ==================== 判断队列是否为满 ====================
bool RingBuffer::isFull() const {
    size_t next_write = mask(write_pos_.load() + 1);
    return next_write == read_pos_.load();
}