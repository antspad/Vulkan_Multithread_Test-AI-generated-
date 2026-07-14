#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <iostream>
#include <chrono>
#include <thread>
#include "VulkanContext.h"
#include "MultiThreadRenderer.h"
#include "Utils.h"

// 全局变量
const int WINDOW_WIDTH = 800;
const int WINDOW_HEIGHT = 600;
const char* WINDOW_TITLE = "Vulkan Multi-Thread Command Buffer Sample";

// === 压力测试配置 ===
const int WORKER_THREAD_COUNT = 8;      // 工作线程数量（4, 8, 16等）
const int DRAW_CALLS_PER_THREAD = 100;  // 每个线程的绘制调用数量
const bool ENABLE_CPU_WORKLOAD = true;  // 是否启用CPU密集计算

bool g_running = true;
VulkanContext* g_vulkanContext = nullptr;
MultiThreadRenderer* g_renderer = nullptr;
HWND g_hwnd = nullptr;  // 全局窗口句柄，用于更新标题

// Windows消息处理回调
LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam) {
    switch (uMsg) {
    case WM_DESTROY:
        g_running = false;
        PostQuitMessage(0);
        return 0;

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            g_running = false;
            PostQuitMessage(0);
        }
        return 0;

    case WM_SIZE:
        // 窗口大小改变
        // 注意：在生产代码中应该重建swapchain
        return 0;

    default:
        return DefWindowProc(hwnd, uMsg, wParam, lParam);
    }
}

// 创建Win32窗口
HWND CreateAppWindow(HINSTANCE hInstance) {
    // 注册窗口类
    WNDCLASSEX wc = {};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"VulkanMultiThreadWindow";

    if (!RegisterClassEx(&wc)) {
        LOG_ERROR("Failed to register window class!");
        return NULL;
    }

    // 计算窗口大小（包含边框）
    RECT windowRect = { 0, 0, WINDOW_WIDTH, WINDOW_HEIGHT };
    AdjustWindowRect(&windowRect, WS_OVERLAPPEDWINDOW, FALSE);

    int windowWidth = windowRect.right - windowRect.left;
    int windowHeight = windowRect.bottom - windowRect.top;

    // 创建窗口
    HWND hwnd = CreateWindowEx(
        0,
        wc.lpszClassName,
        L"Vulkan Multi-Thread Command Buffer Sample",
        WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        windowWidth, windowHeight,
        NULL,
        NULL,
        hInstance,
        NULL
    );

    if (!hwnd) {
        LOG_ERROR("Failed to create window!");
        return NULL;
    }

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    LOG_INFO("Window created: " << WINDOW_WIDTH << "x" << WINDOW_HEIGHT);

    return hwnd;
}

// 主消息循环
void MessageLoop() {
    MSG msg = {};

    LOG_INFO("Entering main loop (Press ESC to exit)...");
    LOG_INFO("");
    LOG_INFO("============ Multi-Thread Stress Test Demo ============");
    LOG_INFO("Configuration:");
    LOG_INFO("  - Worker Threads: " << WORKER_THREAD_COUNT);
    LOG_INFO("  - Draw Calls per Thread: " << DRAW_CALLS_PER_THREAD);
    LOG_INFO("  - Total Draw Calls per Frame: " << (WORKER_THREAD_COUNT * DRAW_CALLS_PER_THREAD));
    LOG_INFO("  - CPU Workload Simulation: " << (ENABLE_CPU_WORKLOAD ? "Enabled" : "Disabled"));
    LOG_INFO("");
    LOG_INFO("Visual Effect:");
    LOG_INFO("  - Screen divided into " << WORKER_THREAD_COUNT << " regions");
    LOG_INFO("  - Each region contains " << DRAW_CALLS_PER_THREAD << " sub-tiles");
    LOG_INFO("  - Each thread independently records commands in parallel");
    LOG_INFO("  - Dynamic color cycling shows real-time parallel work");
    LOG_INFO("");
    LOG_INFO("Performance stats will be printed every 100 frames.");
    LOG_INFO("=======================================================");
    LOG_INFO("");

    auto lastTime = std::chrono::high_resolution_clock::now();
    int frameCounter = 0;
    int totalFrames = 0;

    while (g_running) {
        // 处理Windows消息
        while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                g_running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }

        if (!g_running) break;

        // 渲染一帧
        if (g_renderer) {
            g_renderer->RenderFrame();
            frameCounter++;
            totalFrames++;

            // 每秒更新窗口标题显示FPS和帧数
            auto currentTime = std::chrono::high_resolution_clock::now();
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                currentTime - lastTime).count();

            if (elapsed >= 1000) {
                float fps = frameCounter * 1000.0f / elapsed;

                // 更新窗口标题
                if (g_hwnd) {
                    wchar_t title[256];
                    swprintf_s(title, L"Vulkan Multi-Thread Sample | FPS: %.1f | Frame: %d", fps, totalFrames);
                    SetWindowTextW(g_hwnd, title);
                }

                frameCounter = 0;
                lastTime = currentTime;
            }
        }

        // 限制帧率避免CPU占用过高
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    LOG_INFO("Exiting main loop...");
}

// 应用程序入口
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    // 分配控制台用于日志输出
    AllocConsole();
    FILE* consoleStream;
    freopen_s(&consoleStream, "CONOUT$", "w", stdout);
    freopen_s(&consoleStream, "CONOUT$", "w", stderr);

    LOG_INFO("========================================");
    LOG_INFO("Vulkan Multi-Thread Command Buffer Demo");
    LOG_INFO("========================================");
    LOG_INFO("");

    HWND hwnd = NULL;

    try {
        // 1. 创建窗口
        hwnd = CreateAppWindow(hInstance);
        if (!hwnd) {
            throw std::runtime_error("Failed to create window");
        }
        g_hwnd = hwnd;  // 保存全局窗口句柄

        // 2. 初始化Vulkan
        LOG_INFO("Initializing Vulkan...");
        g_vulkanContext = new VulkanContext();
        g_vulkanContext->Initialize(hwnd, hInstance);

        // 3. 初始化多线程渲染器（使用配置的线程数）
        LOG_INFO("Initializing multi-thread renderer...");
        g_renderer = new MultiThreadRenderer(g_vulkanContext, WORKER_THREAD_COUNT);
        g_renderer->SetDrawCallsPerThread(DRAW_CALLS_PER_THREAD);
        g_renderer->SetEnableCPUWorkload(ENABLE_CPU_WORKLOAD);
        g_renderer->Initialize();

        LOG_INFO("");
        LOG_INFO("Initialization complete!");
        LOG_INFO("");
        LOG_INFO("============ Stress Test Configuration ============");
        LOG_INFO("To modify stress test parameters, edit main.cpp:");
        LOG_INFO("  WORKER_THREAD_COUNT   = " << WORKER_THREAD_COUNT << " (try 4, 8, 16)");
        LOG_INFO("  DRAW_CALLS_PER_THREAD = " << DRAW_CALLS_PER_THREAD << " (try 50, 100, 500)");
        LOG_INFO("  ENABLE_CPU_WORKLOAD   = " << (ENABLE_CPU_WORKLOAD ? "true" : "false"));
        LOG_INFO("===================================================");
        LOG_INFO("");

        // 4. 进入主循环
        MessageLoop();

        // 5. 清理
        LOG_INFO("Cleaning up...");

        if (g_renderer) {
            g_renderer->WaitIdle();
            delete g_renderer;
            g_renderer = nullptr;
        }

        if (g_vulkanContext) {
            delete g_vulkanContext;
            g_vulkanContext = nullptr;
        }

        LOG_INFO("Cleanup complete");

    } catch (const std::exception& e) {
        LOG_ERROR("Exception caught: " << e.what());

        // 清理
        if (g_renderer) {
            delete g_renderer;
            g_renderer = nullptr;
        }

        if (g_vulkanContext) {
            delete g_vulkanContext;
            g_vulkanContext = nullptr;
        }

        MessageBoxW(hwnd, L"An error occurred. Check console for details.", L"Error", MB_OK | MB_ICONERROR);
        return EXIT_FAILURE;
    }

    // 关闭控制台
    if (consoleStream) {
        fclose(consoleStream);
    }
    FreeConsole();

    LOG_INFO("Application exited successfully");
    return EXIT_SUCCESS;
}
