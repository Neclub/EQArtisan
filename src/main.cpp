// EQ Artisan's Prize Tracker - standalone desktop planner for EverQuest
// tradeskills. Reads the files written by /outputfile recipes and
// /outputfile inventory; it never touches the game client.

#include <cstdio>
#include <filesystem>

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

std::filesystem::path ExecutableDir() {
#ifdef _WIN32
    wchar_t buffer[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        return std::filesystem::path(buffer).parent_path();
    }
#endif
    return std::filesystem::current_path();
}

void GlfwError(int code, const char* description) {
    std::fprintf(stderr, "GLFW error %d: %s\n", code, description);
}

} // namespace

int main() {
    glfwSetErrorCallback(GlfwError);
    if (!glfwInit()) {
        return 1;
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    GLFWwindow* window = glfwCreateWindow(1600, 960, "EQ Artisan's Prize Tracker", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_DockingEnable |
                      ImGuiConfigFlags_ViewportsEnable;

    ImGui::StyleColorsDark();
    eq::ui::ApplyTheme();
    eq::ui::LoadFonts(17.0f);
    const float scale = ImGui_ImplGlfw_GetContentScaleForMonitor(glfwGetPrimaryMonitor());
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(scale);
    style.FontScaleDpi = scale;

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 130");

    eq::MainWindow app(ExecutableDir());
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

    app.Shutdown();
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
