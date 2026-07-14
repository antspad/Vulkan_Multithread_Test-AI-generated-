#pragma once

#include <vulkan/vulkan.h>
#include <thread>
#include <vector>
#include <mutex>
#include <condition_variable>
#include <atomic>

class VulkanContext;

// 每个工作线程的数据
struct WorkerThreadData {
    std::thread thread;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> secondaryCommandBuffers;  // 每个frame in flight一个
    int threadIndex = 0;
    bool shouldExit = false;
    uint64_t lastProcessedFrameID = 0;  // 记录上次处理的帧ID，防止重复执行
};

class MultiThreadRenderer {
public:
    MultiThreadRenderer(VulkanContext* context, int workerThreadCount = 4);
    ~MultiThreadRenderer();

    void Initialize();
    void Cleanup();

    // 渲染一帧
    void RenderFrame();

    // 等待所有操作完成
    void WaitIdle();

    // 设置压力测试参数
    void SetDrawCallsPerThread(int count) { drawCallsPerThread_ = count; }
    void SetEnableCPUWorkload(bool enable) { enableCPUWorkload_ = enable; }

private:
    // 创建Command Pools和Buffers
    void CreateCommandPools();
    void CreateCommandBuffers();

    // 创建同步对象
    void CreateSyncObjects();

    // 启动工作线程
    void StartWorkerThreads();

    // 停止工作线程
    void StopWorkerThreads();

    // 工作线程主循环
    void WorkerThreadFunction(int threadIndex);

    // 录制Secondary Command Buffer（由工作线程调用）
    void RecordSecondaryCommandBuffer(VkCommandBuffer commandBuffer, int threadIndex, uint32_t imageIndex);

    // 模拟CPU密集型工作负载
    void SimulateCPUWork(int threadIndex);

    // 录制Primary Command Buffer（主线程）
    void RecordPrimaryCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex);

    // Vulkan上下文
    VulkanContext* context_;

    // 工作线程数量
    int workerThreadCount_;

    // 工作线程数据
    std::vector<WorkerThreadData> workers_;

    // 主线程Command Pool
    VkCommandPool primaryCommandPool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> primaryCommandBuffers_;

    // 同步对象
    std::vector<VkSemaphore> imageAvailableSemaphores_;
    std::vector<VkSemaphore> renderFinishedSemaphores_;
    std::vector<VkFence> inFlightFences_;

    // 当前帧索引
    std::atomic<size_t> currentFrame_{0};  // 改为atomic，防止数据竞争
    static const int MAX_FRAMES_IN_FLIGHT = 2;

    // 多线程同步
    std::mutex startMutex_;
    std::condition_variable startCondition_;
    std::atomic<bool> shouldStartRecording_{false};
    std::atomic<int> recordingCompleteCount_{0};
    std::atomic<uint32_t> currentImageIndex_{0};
    std::atomic<uint64_t> currentFrameID_{0};  // 帧ID，用于确保每个线程每帧只执行一次

    // 帧计数器
    uint64_t frameCount_ = 0;

    // === 压力测试参数 ===
    int drawCallsPerThread_ = 100;  // 每个线程的绘制调用数量
    bool enableCPUWorkload_ = true;  // 是否启用CPU模拟工作负载

    // 性能统计
    struct PerformanceStats {
        std::atomic<uint64_t> totalRecordingTime{0};  // 微秒
        std::atomic<uint64_t> totalCPUWorkTime{0};    // 微秒
        std::atomic<uint64_t> minRecordingTime{UINT64_MAX};
        std::atomic<uint64_t> maxRecordingTime{0};
    } perfStats_;
};
