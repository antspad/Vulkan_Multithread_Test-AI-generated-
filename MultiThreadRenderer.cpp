#include "MultiThreadRenderer.h"
#include "VulkanContext.h"
#include "Utils.h"
#include <chrono>
#include <thread>
#include <cmath>

MultiThreadRenderer::MultiThreadRenderer(VulkanContext* context, int workerThreadCount)
    : context_(context), workerThreadCount_(workerThreadCount) {
}

MultiThreadRenderer::~MultiThreadRenderer() {
    Cleanup();
}

void MultiThreadRenderer::Initialize() {
    CreateCommandPools();
    CreateCommandBuffers();
    CreateSyncObjects();
    StartWorkerThreads();

    LOG_INFO("MultiThreadRenderer initialized with " << workerThreadCount_ << " worker threads");
}

void MultiThreadRenderer::Cleanup() {
    StopWorkerThreads();

    VkDevice device = context_->GetDevice();
    if (device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device);

        // 清理同步对象
        for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
            if (renderFinishedSemaphores_[i] != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, renderFinishedSemaphores_[i], nullptr);
            }
            if (imageAvailableSemaphores_[i] != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, imageAvailableSemaphores_[i], nullptr);
            }
            if (inFlightFences_[i] != VK_NULL_HANDLE) {
                vkDestroyFence(device, inFlightFences_[i], nullptr);
            }
        }

        // 清理主线程Command Pool
        if (primaryCommandPool_ != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, primaryCommandPool_, nullptr);
        }

        // 清理工作线程Command Pools
        for (auto& worker : workers_) {
            if (worker.commandPool != VK_NULL_HANDLE) {
                vkDestroyCommandPool(device, worker.commandPool, nullptr);
            }
        }
    }
}

void MultiThreadRenderer::CreateCommandPools() {
    VkDevice device = context_->GetDevice();
    QueueFamilyIndices queueFamilyIndices = context_->GetQueueFamilyIndices();

    // 创建主线程的Command Pool
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = queueFamilyIndices.graphicsFamily.value();
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

    VK_CHECK(vkCreateCommandPool(device, &poolInfo, nullptr, &primaryCommandPool_));

    // 为每个工作线程创建独立的Command Pool（关键：线程安全）
    workers_.resize(workerThreadCount_);
    for (int i = 0; i < workerThreadCount_; i++) {
        workers_[i].threadIndex = i;

        VkCommandPoolCreateInfo workerPoolInfo{};
        workerPoolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        workerPoolInfo.queueFamilyIndex = queueFamilyIndices.graphicsFamily.value();
        workerPoolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;

        VK_CHECK(vkCreateCommandPool(device, &workerPoolInfo, nullptr, &workers_[i].commandPool));
    }

    LOG_INFO("Command pools created");
}

void MultiThreadRenderer::CreateCommandBuffers() {
    VkDevice device = context_->GetDevice();

    // 为主线程创建Primary Command Buffers
    primaryCommandBuffers_.resize(MAX_FRAMES_IN_FLIGHT);

    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = primaryCommandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(primaryCommandBuffers_.size());

    VK_CHECK(vkAllocateCommandBuffers(device, &allocInfo, primaryCommandBuffers_.data()));

    // 为每个工作线程创建Secondary Command Buffer（每个frame in flight一个）
    for (auto& worker : workers_) {
        worker.secondaryCommandBuffers.resize(MAX_FRAMES_IN_FLIGHT);

        VkCommandBufferAllocateInfo secondaryAllocInfo{};
        secondaryAllocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        secondaryAllocInfo.commandPool = worker.commandPool;
        secondaryAllocInfo.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
        secondaryAllocInfo.commandBufferCount = MAX_FRAMES_IN_FLIGHT;

        VK_CHECK(vkAllocateCommandBuffers(device, &secondaryAllocInfo, worker.secondaryCommandBuffers.data()));
    }

    LOG_INFO("Command buffers allocated");
}

void MultiThreadRenderer::CreateSyncObjects() {
    VkDevice device = context_->GetDevice();

    imageAvailableSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
    renderFinishedSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
    inFlightFences_.resize(MAX_FRAMES_IN_FLIGHT);

    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; i++) {
        VK_CHECK(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &imageAvailableSemaphores_[i]));
        VK_CHECK(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &renderFinishedSemaphores_[i]));
        VK_CHECK(vkCreateFence(device, &fenceInfo, nullptr, &inFlightFences_[i]));
    }

    LOG_INFO("Sync objects created");
}

void MultiThreadRenderer::StartWorkerThreads() {
    for (auto& worker : workers_) {
        worker.shouldExit = false;
        worker.thread = std::thread(&MultiThreadRenderer::WorkerThreadFunction, this, worker.threadIndex);
    }

    LOG_INFO("Worker threads started");
}

void MultiThreadRenderer::StopWorkerThreads() {
    // 通知所有线程退出
    for (auto& worker : workers_) {
        worker.shouldExit = true;
    }

    // 唤醒所有等待的线程
    {
        std::lock_guard<std::mutex> lock(startMutex_);
        shouldStartRecording_ = true;
    }
    startCondition_.notify_all();

    // 等待所有线程结束
    for (auto& worker : workers_) {
        if (worker.thread.joinable()) {
            worker.thread.join();
        }
    }

    LOG_INFO("Worker threads stopped");
}

void MultiThreadRenderer::WorkerThreadFunction(int threadIndex) {
    LOG_INFO("Worker thread " << threadIndex << " started");

    while (true) {
        // 等待主线程发出录制信号
        {
            std::unique_lock<std::mutex> lock(startMutex_);
            startCondition_.wait(lock, [this] { return shouldStartRecording_.load(); });
        }

        // 检查是否需要退出
        if (workers_[threadIndex].shouldExit) {
            break;
        }

        // 检查帧ID，确保只处理一次（防止重复执行导致活锁）
        uint64_t currentFrameID = currentFrameID_.load();
        if (workers_[threadIndex].lastProcessedFrameID >= currentFrameID) {
            // 这一帧已经处理过，回到等待状态
            continue;
        }

        // 录制Secondary Command Buffer（使用当前帧对应的buffer）
        uint32_t imageIndex = currentImageIndex_.load();
        VkCommandBuffer cmdBuffer = workers_[threadIndex].secondaryCommandBuffers[currentFrame_.load()];

        RecordSecondaryCommandBuffer(cmdBuffer, threadIndex, imageIndex);

        // 更新已处理的帧ID
        workers_[threadIndex].lastProcessedFrameID = currentFrameID;

        // 增加完成计数
        recordingCompleteCount_.fetch_add(1);
    }

    LOG_INFO("Worker thread " << threadIndex << " exited");
}

void MultiThreadRenderer::SimulateCPUWork(int threadIndex) {
    // 模拟实际渲染中的CPU密集型任务
    // 例如：视锥剔除、LOD计算、动画更新等

    const int iterations = 1000;
    volatile double result = 0.0;

    for (int i = 0; i < iterations; i++) {
        // 模拟一些数学计算
        double x = static_cast<double>(threadIndex * frameCount_ + i);
        result += sqrt(x) * sin(x * 0.01) * cos(x * 0.02);
        result += log(x + 1.0) * tan(x * 0.001);

        // 模拟矩阵运算
        for (int j = 0; j < 10; j++) {
            result += x * j * 0.001;
        }
    }
}

void MultiThreadRenderer::RecordSecondaryCommandBuffer(VkCommandBuffer commandBuffer,
                                                        int threadIndex,
                                                        uint32_t imageIndex) {
    auto totalStartTime = std::chrono::high_resolution_clock::now();

    // === 模拟CPU工作负载 ===
    auto cpuWorkStart = std::chrono::high_resolution_clock::now();
    if (enableCPUWorkload_) {
        SimulateCPUWork(threadIndex);
    }
    auto cpuWorkEnd = std::chrono::high_resolution_clock::now();
    auto cpuWorkDuration = std::chrono::duration_cast<std::chrono::microseconds>(cpuWorkEnd - cpuWorkStart).count();

    // 重置Command Buffer
    vkResetCommandBuffer(commandBuffer, 0);

    // 继承信息（Secondary Command Buffer必须）
    VkCommandBufferInheritanceInfo inheritanceInfo{};
    inheritanceInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
    inheritanceInfo.renderPass = context_->GetRenderPass();
    inheritanceInfo.subpass = 0;
    inheritanceInfo.framebuffer = context_->GetFramebuffers()[imageIndex];

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    beginInfo.pInheritanceInfo = &inheritanceInfo;

    VK_CHECK(vkBeginCommandBuffer(commandBuffer, &beginInfo));

    // === 多线程并行渲染演示 ===
    VkExtent2D extent = context_->GetSwapchainExtent();

    // 根据线程数量动态计算布局
    int cols = (workerThreadCount_ <= 4) ? 2 : (workerThreadCount_ <= 9) ? 3 : 4;
    int rows = (workerThreadCount_ + cols - 1) / cols;

    float regionWidth = extent.width / static_cast<float>(cols);
    float regionHeight = extent.height / static_cast<float>(rows);

    int row = threadIndex / cols;
    int col = threadIndex % cols;

    VkViewport viewport{};
    viewport.x = col * regionWidth;
    viewport.y = row * regionHeight;
    viewport.width = regionWidth;
    viewport.height = regionHeight;
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(commandBuffer, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.offset = {static_cast<int32_t>(viewport.x), static_cast<int32_t>(viewport.y)};
    scissor.extent = {static_cast<uint32_t>(regionWidth), static_cast<uint32_t>(regionHeight)};
    vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

    // === 压力测试：录制大量绘制调用 ===
    float time = frameCount_ * 0.016f;

    for (int drawCall = 0; drawCall < drawCallsPerThread_; drawCall++) {
        // 每个绘制调用使用略微不同的颜色，产生渐变效果
        float offset = static_cast<float>(drawCall) / drawCallsPerThread_;
        float colorPhase = threadIndex * 1.5f + time * (threadIndex + 1);

        float r, g, b;
        // 根据线程索引生成不同的基础色
        float hue = (threadIndex * 360.0f / workerThreadCount_) + time * 20.0f;
        hue = fmod(hue, 360.0f);

        // 简化的HSV到RGB转换
        float h = hue / 60.0f;
        float x = 1.0f - fabs(fmod(h, 2.0f) - 1.0f);

        if (h < 1.0f) { r = 1.0f; g = x; b = 0.0f; }
        else if (h < 2.0f) { r = x; g = 1.0f; b = 0.0f; }
        else if (h < 3.0f) { r = 0.0f; g = 1.0f; b = x; }
        else if (h < 4.0f) { r = 0.0f; g = x; b = 1.0f; }
        else if (h < 5.0f) { r = x; g = 0.0f; b = 1.0f; }
        else { r = 1.0f; g = 0.0f; b = x; }

        // 添加脉动效果
        float brightness = 0.5f + 0.3f * sinf(colorPhase + offset * 3.14159f);
        r *= brightness;
        g *= brightness;
        b *= brightness;

        // 计算这个绘制调用的区域（在线程区域内细分）
        int subCols = static_cast<int>(sqrt(drawCallsPerThread_));
        int subRows = (drawCallsPerThread_ + subCols - 1) / subCols;

        float subWidth = regionWidth / subCols;
        float subHeight = regionHeight / subRows;

        int subRow = drawCall / subCols;
        int subCol = drawCall % subCols;

        VkClearAttachment clearAttachment{};
        clearAttachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        clearAttachment.colorAttachment = 0;
        clearAttachment.clearValue.color = {{r, g, b, 1.0f}};

        VkClearRect clearRect{};
        clearRect.rect.offset.x = static_cast<int32_t>(viewport.x + subCol * subWidth);
        clearRect.rect.offset.y = static_cast<int32_t>(viewport.y + subRow * subHeight);
        clearRect.rect.extent.width = static_cast<uint32_t>(subWidth);
        clearRect.rect.extent.height = static_cast<uint32_t>(subHeight);
        clearRect.baseArrayLayer = 0;
        clearRect.layerCount = 1;

        vkCmdClearAttachments(commandBuffer, 1, &clearAttachment, 1, &clearRect);
    }

    VK_CHECK(vkEndCommandBuffer(commandBuffer));

    auto totalEndTime = std::chrono::high_resolution_clock::now();
    auto totalDuration = std::chrono::duration_cast<std::chrono::microseconds>(totalEndTime - totalStartTime).count();

    // 更新性能统计
    perfStats_.totalRecordingTime.fetch_add(totalDuration);
    perfStats_.totalCPUWorkTime.fetch_add(cpuWorkDuration);

    // 更新最小/最大值
    uint64_t currentMin = perfStats_.minRecordingTime.load();
    while (totalDuration < currentMin &&
           !perfStats_.minRecordingTime.compare_exchange_weak(currentMin, totalDuration));

    uint64_t currentMax = perfStats_.maxRecordingTime.load();
    while (totalDuration > currentMax &&
           !perfStats_.maxRecordingTime.compare_exchange_weak(currentMax, totalDuration));

    // 前几帧输出详细日志
    if (frameCount_ < 3) {
        LOG_INFO("Thread " << threadIndex
                 << " | Total: " << totalDuration << "us"
                 << " | CPU Work: " << cpuWorkDuration << "us"
                 << " | Recording: " << (totalDuration - cpuWorkDuration) << "us"
                 << " | Draw Calls: " << drawCallsPerThread_);
    }
}

void MultiThreadRenderer::RecordPrimaryCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex) {
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = 0;
    beginInfo.pInheritanceInfo = nullptr;

    VK_CHECK(vkBeginCommandBuffer(commandBuffer, &beginInfo));

    // 开始RenderPass
    VkRenderPassBeginInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    renderPassInfo.renderPass = context_->GetRenderPass();
    renderPassInfo.framebuffer = context_->GetFramebuffers()[imageIndex];
    renderPassInfo.renderArea.offset = {0, 0};
    renderPassInfo.renderArea.extent = context_->GetSwapchainExtent();

    // 使用黑色背景，让4个线程绘制的区域更清晰
    VkClearValue clearColor = {{{0.0f, 0.0f, 0.0f, 1.0f}}};
    renderPassInfo.clearValueCount = 1;
    renderPassInfo.pClearValues = &clearColor;

    vkCmdBeginRenderPass(commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS);

    // 执行所有Secondary Command Buffers（多线程录制的结果，使用当前帧对应的buffer）
    std::vector<VkCommandBuffer> secondaryBuffers;
    for (const auto& worker : workers_) {
        secondaryBuffers.push_back(worker.secondaryCommandBuffers[currentFrame_.load()]);
    }

    vkCmdExecuteCommands(commandBuffer, static_cast<uint32_t>(secondaryBuffers.size()),
                         secondaryBuffers.data());

    vkCmdEndRenderPass(commandBuffer);

    VK_CHECK(vkEndCommandBuffer(commandBuffer));
}

void MultiThreadRenderer::RenderFrame() {
    VkDevice device = context_->GetDevice();
    VkSwapchainKHR swapchain = context_->GetSwapchain();

    // 等待上一帧完成
    vkWaitForFences(device, 1, &inFlightFences_[currentFrame_], VK_TRUE, UINT64_MAX);

    // 获取下一个可用的swapchain image
    uint32_t imageIndex;
    VkResult result = vkAcquireNextImageKHR(device, swapchain, UINT64_MAX,
        imageAvailableSemaphores_[currentFrame_], VK_NULL_HANDLE, &imageIndex);

    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        // Swapchain需要重建（窗口大小改变等）
        LOG_WARN("Swapchain out of date");
        return;
    } else if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        LOG_ERROR("Failed to acquire swapchain image!");
        return;
    }

    vkResetFences(device, 1, &inFlightFences_[currentFrame_]);

    // 重置性能统计
    perfStats_.totalRecordingTime = 0;
    perfStats_.totalCPUWorkTime = 0;
    perfStats_.minRecordingTime = UINT64_MAX;
    perfStats_.maxRecordingTime = 0;

    // 重置计数器和状态
    recordingCompleteCount_ = 0;
    currentImageIndex_ = imageIndex;

    // 递增帧ID，确保每个线程每帧只执行一次
    uint64_t frameID = currentFrameID_.fetch_add(1) + 1;

    // 测量多线程录制时间
    auto mtStartTime = std::chrono::high_resolution_clock::now();

    // 唤醒所有工作线程开始录制Secondary Command Buffers
    {
        std::lock_guard<std::mutex> lock(startMutex_);
        shouldStartRecording_ = true;
    }
    startCondition_.notify_all();

    // 等待所有工作线程完成录制
    while (recordingCompleteCount_.load() < workerThreadCount_) {
        std::this_thread::yield();
    }

    auto mtEndTime = std::chrono::high_resolution_clock::now();
    auto mtDuration = std::chrono::duration_cast<std::chrono::microseconds>(mtEndTime - mtStartTime).count();

    // 在锁保护下重置状态，避免竞态条件
    {
        std::lock_guard<std::mutex> lock(startMutex_);
        shouldStartRecording_ = false;
    }

    // 主线程录制Primary Command Buffer
    vkResetCommandBuffer(primaryCommandBuffers_[currentFrame_], 0);
    RecordPrimaryCommandBuffer(primaryCommandBuffers_[currentFrame_], imageIndex);

    // 提交Command Buffer
    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

    VkSemaphore waitSemaphores[] = { imageAvailableSemaphores_[currentFrame_] };
    VkPipelineStageFlags waitStages[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = waitSemaphores;
    submitInfo.pWaitDstStageMask = waitStages;

    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &primaryCommandBuffers_[currentFrame_];

    VkSemaphore signalSemaphores[] = { renderFinishedSemaphores_[currentFrame_] };
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = signalSemaphores;

    VK_CHECK(vkQueueSubmit(context_->GetGraphicsQueue(), 1, &submitInfo, inFlightFences_[currentFrame_]));

    // Present
    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = signalSemaphores;

    VkSwapchainKHR swapchains[] = { swapchain };
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = swapchains;
    presentInfo.pImageIndices = &imageIndex;

    result = vkQueuePresentKHR(context_->GetPresentQueue(), &presentInfo);

    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
        LOG_WARN("Swapchain suboptimal or out of date");
    } else if (result != VK_SUCCESS) {
        LOG_ERROR("Failed to present swapchain image!");
    }

    // 每100帧输出一次性能统计
    if (frameCount_ > 0 && frameCount_ % 100 == 0) {
        uint64_t avgRecording = perfStats_.totalRecordingTime.load() / workerThreadCount_;
        uint64_t avgCPUWork = perfStats_.totalCPUWorkTime.load() / workerThreadCount_;
        uint64_t minRecording = perfStats_.minRecordingTime.load();
        uint64_t maxRecording = perfStats_.maxRecordingTime.load();

        LOG_INFO("=== Performance Stats (Frame " << frameCount_ << ") ===");
        LOG_INFO("Threads: " << workerThreadCount_
                 << " | Draw Calls/Thread: " << drawCallsPerThread_
                 << " | Total Draw Calls: " << (workerThreadCount_ * drawCallsPerThread_));
        LOG_INFO("Multi-thread wait time: " << mtDuration << " us");
        LOG_INFO("Per-thread avg: " << avgRecording << " us"
                 << " | Min: " << minRecording << " us"
                 << " | Max: " << maxRecording << " us");
        LOG_INFO("CPU work avg: " << avgCPUWork << " us"
                 << " | Recording avg: " << (avgRecording - avgCPUWork) << " us");
        LOG_INFO("Parallel efficiency: " << (avgRecording * workerThreadCount_ / (float)mtDuration) << "x");
        LOG_INFO("");
    }

    currentFrame_ = (currentFrame_ + 1) % MAX_FRAMES_IN_FLIGHT;
    frameCount_++;
}


void MultiThreadRenderer::WaitIdle() {
    vkDeviceWaitIdle(context_->GetDevice());
}
