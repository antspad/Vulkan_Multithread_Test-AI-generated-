# Vulkan 多线程 Command Buffer 录制示例

这是一个演示 Vulkan 多线程并行录制 Command Buffer 的最小化示例程序。

## 功能特点

- ✅ 使用 Win32 API 创建窗口（不依赖 GLFW）
- ✅ 4个工作线程并行录制 Secondary Command Buffers
- ✅ 每个线程拥有独立的 VkCommandPool（线程安全）
- ✅ Primary Command Buffer 执行所有 Secondary Command Buffers
- ✅ 启用 Validation Layer 进行调试
- ✅ 完整的同步机制（Fence、Semaphore）

## 项目结构

```
MutiThread_simple_sample/
├── main.cpp                    # 主入口，Win32窗口创建和消息循环
├── VulkanContext.h/cpp         # Vulkan核心对象封装
├── MultiThreadRenderer.h/cpp   # 多线程录制逻辑（核心）
└── Utils.h                     # 辅助函数和宏
```

## 核心架构

### 线程模型

```
主线程：
├── 窗口消息循环
├── 获取 Swapchain Image
├── 唤醒工作线程
├── 等待工作线程完成
├── 录制 Primary Command Buffer
└── 提交到队列并 Present

工作线程池（4个线程）：
├── 每个线程有独立的 VkCommandPool
├── 等待主线程信号
├── 录制 Secondary Command Buffer
└── 通知主线程完成
```

### 关键设计点

1. **Per-Thread Command Pool**
   - 每个工作线程创建独立的 `VkCommandPool`
   - 设置 `VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT` 标志
   - 避免跨线程共享 Command Pool（Vulkan 线程安全要求）

2. **Secondary Command Buffer 录制**
   - 工作线程录制时设置 `VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT`
   - 使用 `VkCommandBufferInheritanceInfo` 继承 RenderPass 和 Framebuffer
   - 每个线程负责不同的 Viewport 区域

3. **同步机制**
   - CPU 层面：使用 `std::condition_variable` 和 `std::atomic` 协调线程
   - GPU 层面：使用 Fence 等待帧完成，Semaphore 协调队列提交

4. **双缓冲机制**
   - `MAX_FRAMES_IN_FLIGHT = 2` 允许 CPU 提前准备下一帧
   - 使用 Fence 确保不会覆盖正在使用的资源

## 编译要求

### 必需条件

1. **Visual Studio 2022** (或 2019)
2. **Vulkan SDK**
   - 下载地址：https://vulkan.lunarg.com/
   - 安装后会自动设置 `VULKAN_SDK` 环境变量

3. **Windows 10/11**

### 编译步骤

1. 确保已安装 Vulkan SDK 并设置了 `VULKAN_SDK` 环境变量
2. 在 Visual Studio 中打开 `MutiThread_simple_sample.sln`
3. 选择 **x64** 平台和 **Debug** 或 **Release** 配置
4. 按 `F7` 编译或 `F5` 运行

### 配置说明

项目已配置：
- C++ 标准：C++17
- Include 路径：`$(VULKAN_SDK)\Include`
- Library 路径：`$(VULKAN_SDK)\Lib`
- 链接库：`vulkan-1.lib`
- 入口点：`WinMainCRTStartup`（Windows 应用程序）

## 运行说明

### 启动程序

运行程序后会看到：
1. 控制台窗口（显示日志信息）
2. 渲染窗口（800x600，显示渐变的清屏颜色）

### 控制

- **ESC 键**：退出程序
- **关闭窗口**：退出程序

### 日志输出

程序会输出以下信息：
```
========================================
Vulkan Multi-Thread Command Buffer Demo
========================================

[INFO] Window created: 800x600
[INFO] Vulkan instance created
[INFO] Debug messenger setup complete
[INFO] Win32 surface created
[INFO] Selected GPU: NVIDIA GeForce RTX 3080
[INFO] Logical device created
[INFO] Swapchain created with 3 images
[INFO] Image views created
[INFO] Render pass created
[INFO] Framebuffers created
[INFO] VulkanContext initialized successfully
[INFO] Command pools created
[INFO] Command buffers allocated
[INFO] Sync objects created
[INFO] Worker threads started
[INFO] MultiThreadRenderer initialized with 4 worker threads

=== Multi-Thread Command Buffer Recording Demo ===
This demo uses 4 worker threads to record secondary command buffers
Each thread records commands for a different viewport region
The primary command buffer executes all secondary buffers
===================================================

[INFO] Thread 0 recorded in 45 us
[INFO] Thread 1 recorded in 42 us
[INFO] Thread 2 recorded in 43 us
[INFO] Thread 3 recorded in 41 us
[INFO] Frame 100 rendered
FPS: 60
```

## 代码解读

### 1. Utils.h
辅助工具，包含：
- `VK_CHECK` 宏：检查 Vulkan 调用返回值
- `LOG_INFO/ERROR/WARN` 宏：日志输出
- Validation Layer 检查函数
- Debug Callback 函数

### 2. VulkanContext
封装 Vulkan 基础对象：
- Instance、Device、Queue
- Surface（Win32）
- Swapchain、ImageViews
- RenderPass、Framebuffers

### 3. MultiThreadRenderer（核心）

**初始化流程：**
```cpp
CreateCommandPools();      // 创建主线程和工作线程的 Command Pools
CreateCommandBuffers();    // 分配 Primary 和 Secondary Command Buffers
CreateSyncObjects();       // 创建 Fence 和 Semaphore
StartWorkerThreads();      // 启动4个工作线程
```

**渲染循环：**
```cpp
vkAcquireNextImageKHR();          // 获取 swapchain image
// 唤醒工作线程录制 Secondary Command Buffers
startCondition_.notify_all();
// 等待所有线程完成
while (recordingCompleteCount_ < workerThreadCount_);
RecordPrimaryCommandBuffer();     // 录制 Primary，执行所有 Secondary
vkQueueSubmit();                  // 提交到队列
vkQueuePresentKHR();              // Present
```

**工作线程函数：**
```cpp
void WorkerThreadFunction(int threadIndex) {
    while (true) {
        // 等待主线程信号
        startCondition_.wait();

        if (shouldExit) break;

        // 录制 Secondary Command Buffer
        RecordSecondaryCommandBuffer();

        // 通知主线程完成
        recordingCompleteCount_++;
    }
}
```

### 4. main.cpp

Win32 窗口创建和主循环：
```cpp
WinMain() {
    CreateAppWindow();              // 创建 Win32 窗口
    VulkanContext->Initialize();    // 初始化 Vulkan
    Renderer->Initialize();         // 初始化渲染器
    MessageLoop();                  // 主消息循环
    Cleanup();                      // 清理资源
}
```

## 性能特点

### 多线程优势

在实际应用中，多线程录制可以：
- 分散 CPU 负载到多个核心
- 提高复杂场景的录制效率
- 减少帧间 CPU 时间

### 示例性能

本示例使用简单的清屏操作，不涉及实际几何体渲染，因此：
- 录制时间：每个线程 40-50 微秒
- 帧率：受限于 V-Sync，通常 60 FPS
- CPU 占用：多核分布

## 扩展建议

如果要扩展此示例，可以：

1. **添加实际渲染内容**
   - 创建 Graphics Pipeline
   - 加载顶点数据
   - 每个线程渲染不同的物体

2. **动态场景划分**
   - 空间分割（Frustum Culling）
   - 每个线程处理不同的空间区域

3. **性能分析**
   - 集成 RenderDoc 进行帧分析
   - 对比单线程 vs 多线程性能

4. **窗口大小调整**
   - 实现 Swapchain 重建逻辑
   - 处理 `VK_ERROR_OUT_OF_DATE_KHR`

## 常见问题

### Q: 编译错误："无法找到 vulkan/vulkan.h"
A: 检查 Vulkan SDK 是否正确安装，环境变量 `VULKAN_SDK` 是否设置。

### Q: 运行时错误："Failed to create instance"
A: 确保显卡驱动支持 Vulkan 1.2 或更高版本。

### Q: Validation Layer 错误
A: 查看控制台输出的详细错误信息，通常是资源使用不当或同步问题。

### Q: 为什么看不到实际的渲染内容？
A: 本示例专注于演示多线程录制结构，没有包含完整的图形管线和顶点数据。窗口会显示渐变的清屏颜色。

## 参考资料

- [Vulkan Specification](https://www.khronos.org/registry/vulkan/)
- [Vulkan Tutorial](https://vulkan-tutorial.com/)
- [Vulkan Guide - Threading](https://github.com/KhronosGroup/Vulkan-Guide/blob/master/chapters/threading.md)

## 许可证

本示例代码仅用于学习和教学目的。

## 作者

Vulkan 多线程 Command Buffer 录制示例
