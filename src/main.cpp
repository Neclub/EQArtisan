// EQ Artisan - standalone desktop planner for EverQuest
// tradeskills. Reads the files written by /outputfile recipes and
// /outputfile inventory; it never touches the game client.

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <string>

#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#include <imgui_internal.h>

#include "ui/MainWindow.hpp"
#include "ui/Theme.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

std::string gLastGlfwError;

std::filesystem::path ExecutableDir() {
#ifdef _WIN32
    std::wstring buffer(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
        if (length == 0) {
            break;
        }
        if (length < buffer.size()) {
            buffer.resize(length);
            return std::filesystem::path(buffer).parent_path();
        }
        if (buffer.size() >= 32768) {
            break;
        }
        buffer.resize(buffer.size() * 2);
    }
#endif
    return std::filesystem::current_path();
}

void GlfwError(int code, const char* description) {
    gLastGlfwError = "GLFW error " + std::to_string(code);
    if (description && *description) {
        gLastGlfwError += ": ";
        gLastGlfwError += description;
    }
    std::fprintf(stderr, "%s\n", gLastGlfwError.c_str());
}

void ApplyDpiScale(float scale) {
    const float safe = scale > 0.0f ? scale : 1.0f;
    eq::ui::ApplyTheme();
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(safe);
    style.FontScaleDpi = safe;
}

void OnWindowContentScale(GLFWwindow*, float xscale, float) {
    ApplyDpiScale(xscale);
    glfwPostEmptyEvent();
}

void ShowStartupError(const char* fallback) {
#ifdef _WIN32
    std::string text = gLastGlfwError.empty() ? fallback : gLastGlfwError;
    text += "\n\nEQ Artisan needs Windows with working OpenGL 3.0 graphics drivers.";
    MessageBoxA(nullptr, text.c_str(), "EQ Artisan", MB_OK | MB_ICONERROR);
#else
    std::fprintf(stderr, "%s\n", gLastGlfwError.empty() ? fallback : gLastGlfwError.c_str());
#endif
}

} // namespace

int main() {
    glfwSetErrorCallback(GlfwError);
    if (!glfwInit()) {
        ShowStartupError("Could not start the graphics system.");
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    eq::MainWindow app(ExecutableDir());
    eq::AppConfig startup;
    eq::LoadConfigWithRecovery(startup, app.ConfigPath());
    const int windowWidth = std::max(800, startup.windowWidth);
    const int windowHeight = std::max(600, startup.windowHeight);
    GLFWwindow* window = glfwCreateWindow(windowWidth, windowHeight, "EQ Artisan", nullptr, nullptr);
    if (!window) {
        ShowStartupError("Could not create the EQ Artisan window.");
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);
    if (startup.windowMaximized) {
        glfwMaximizeWindow(window);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable |
                      ImGuiConfigFlags_ViewportsEnable;
    io.ConfigDpiScaleFonts = true;
    io.ConfigDpiScaleViewports = true;

    ImGui::StyleColorsDark();
    eq::ui::LoadFonts(17.0f);
    const float scale = ImGui_ImplGlfw_GetContentScaleForMonitor(glfwGetPrimaryMonitor());
    ApplyDpiScale(scale);
    glfwSetWindowContentScaleCallback(window, OnWindowContentScale);

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    io.IniFilename = app.IniPath().c_str();
    app.Initialize();

    ImU32 lastEventId = 0;
    int lastGeneration = app.DataGeneration();
    int fastFrames = 6;
    double keepAwakeUntil = glfwGetTime() + 0.5;
    // Covers Dear ImGui's stationary hover-tooltip delay (~0.30s) at any monitor refresh rate.
    constexpr double kPostInputAwakeSeconds = 0.35;

    while (!glfwWindowShouldClose(window)) {
        // Sleep without spinning while minimized unless another OS window (e.g. Crafting Guide) is open.
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0 && ImGui::GetPlatformIO().Viewports.Size <= 1) {
            glfwWaitEvents();
            fastFrames = 4;
            continue;
        }

        const double waitStart = glfwGetTime();
        const double idleWait = app.IdleWaitSeconds();
        if (fastFrames > 0 || waitStart < keepAwakeUntil || idleWait <= 0.0) {
            glfwPollEvents();
            if (fastFrames > 0) {
                --fastFrames;
            }
        } else {
            glfwWaitEventsTimeout(idleWait);
            if (glfwGetTime() - waitStart < idleWait * 0.9) {
                fastFrames = 4;
                keepAwakeUntil = glfwGetTime() + kPostInputAwakeSeconds;
            }
        }

        // Catch GLFW input across all ImGui viewports (main window, Crafting Guide, Shopping List)
        // before ImGui_ImplGlfw_NewFrame() polls cursor coordinates outside our windows.
        ImGuiContext& g = *ImGui::GetCurrentContext();
        if (g.InputEventsQueue.Size > 0 || g.InputEventsNextEventId != lastEventId) {
            fastFrames = 4;
            keepAwakeUntil = glfwGetTime() + kPostInputAwakeSeconds;
        }

        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0 && ImGui::GetPlatformIO().Viewports.Size <= 1) {
            lastEventId = g.InputEventsNextEventId;
            continue;
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        lastEventId = g.InputEventsNextEventId;
        ImGui::NewFrame();

        app.Draw();
        if (app.DataGeneration() != lastGeneration) {
            lastGeneration = app.DataGeneration();
            fastFrames = 2; // Let table/scrollbar layout settle after a reload or log update.
        }
        if (ImGui::IsAnyItemActive() || ImGui::IsAnyMouseDown()) {
            fastFrames = 4;
            keepAwakeUntil = glfwGetTime() + kPostInputAwakeSeconds;
        }
        if (app.WantsQuit()) {
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        }

        ImGui::Render();
        int width = 0;
        int height = 0;
        glfwGetFramebufferSize(window, &width, &height);
        glViewport(0, 0, width, height);
        glClearColor(0.051f, 0.059f, 0.075f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        // Windows that live outside the main window, such as the crafting guide.
        ImGui::UpdatePlatformWindows();
        ImGui::RenderPlatformWindowsDefault();
        glfwMakeContextCurrent(window);

        glfwSwapBuffers(window);
    }

    int width = 0;
    int height = 0;
    glfwGetWindowSize(window, &width, &height);
    app.RememberWindowPlacement(width, height, glfwGetWindowAttrib(window, GLFW_MAXIMIZED) != 0);
    app.Shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
