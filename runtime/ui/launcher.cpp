#include "ui/launcher.h"
#include "ui/paper_theme.h"

extern "C" {
#include "compat/settings.h"
#include "compat/window_size.h"
#include "services/audio.h"
#include "gamelib.h"
#include "platform.h"
#include "build_progress.h"
}

#include "imgui.h"
#include "fsr3.h"
#include "dlss.h"
#include "imgui_impl_vulkan.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <sys/stat.h>
#ifndef _WIN32
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

extern "C" {
#include "save_editor.h"
}

namespace {

struct GpuInfo {
    std::string name;
    VkPhysicalDeviceType type = VK_PHYSICAL_DEVICE_TYPE_OTHER;
    uint32_t index = 0;
};

struct LauncherVk {
    VkInstance instance = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    uint32_t queue_family = 0;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    VkDescriptorPool desc_pool = VK_NULL_HANDLE;
    VkCommandPool cmd_pool = VK_NULL_HANDLE;
    VkRenderPass render_pass = VK_NULL_HANDLE;

    std::vector<GpuInfo> gpus;

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D extent = {1080, 720};
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    std::vector<VkFramebuffer> framebuffers;

    static constexpr int MAX_FRAMES = 2;
    VkCommandBuffer cmds[MAX_FRAMES] = {};
    VkSemaphore img_avail[MAX_FRAMES] = {};
    VkSemaphore render_done[MAX_FRAMES] = {};
    VkFence in_flight[MAX_FRAMES] = {};
    int frame_idx = 0;
    bool need_rebuild = false;
};

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool dir_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void destroy_swapchain(LauncherVk &vk) {
    for (auto fb : vk.framebuffers) {
        if (fb != VK_NULL_HANDLE) vkDestroyFramebuffer(vk.device, fb, nullptr);
    }
    vk.framebuffers.clear();
    for (auto v : vk.views) {
        if (v != VK_NULL_HANDLE) vkDestroyImageView(vk.device, v, nullptr);
    }
    vk.views.clear();
    vk.images.clear();
    if (vk.swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(vk.device, vk.swapchain, nullptr);
        vk.swapchain = VK_NULL_HANDLE;
    }
}

static bool create_swapchain(LauncherVk &vk, SDL_Window *win) {
    VkSurfaceCapabilitiesKHR caps{};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(vk.phys, vk.surface, &caps) != VK_SUCCESS)
        return false;

    uint32_t fmt_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, vk.surface, &fmt_count, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmt_count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, vk.surface, &fmt_count, fmts.data());

    VkSurfaceFormatKHR chosen = fmts[0];
    for (const auto &f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    vk.format = chosen.format;

    int pw = 980, ph = 640;
    SDL_GetWindowSizeInPixels(win, &pw, &ph);
    if (caps.currentExtent.width != UINT32_MAX) {
        vk.extent = caps.currentExtent;
    } else {
        vk.extent.width = (uint32_t)pw;
        vk.extent.height = (uint32_t)ph;
        if (vk.extent.width < caps.minImageExtent.width) vk.extent.width = caps.minImageExtent.width;
        if (vk.extent.width > caps.maxImageExtent.width) vk.extent.width = caps.maxImageExtent.width;
        if (vk.extent.height < caps.minImageExtent.height) vk.extent.height = caps.minImageExtent.height;
        if (vk.extent.height > caps.maxImageExtent.height) vk.extent.height = caps.maxImageExtent.height;
    }
    if (vk.extent.width == 0 || vk.extent.height == 0) return false;

    uint32_t img_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) img_count = caps.maxImageCount;

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = vk.surface;
    sci.minImageCount = img_count;
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = vk.extent;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(vk.device, &sci, nullptr, &vk.swapchain) != VK_SUCCESS)
        return false;

    uint32_t count = 0;
    vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &count, nullptr);
    vk.images.resize(count);
    vkGetSwapchainImagesKHR(vk.device, vk.swapchain, &count, vk.images.data());

    vk.views.resize(count);
    vk.framebuffers.resize(count);
    for (uint32_t i = 0; i < count; i++) {
        VkImageViewCreateInfo ivci{};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = vk.images[i];
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = vk.format;
        ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivci.subresourceRange.levelCount = 1;
        ivci.subresourceRange.layerCount = 1;
        if (vkCreateImageView(vk.device, &ivci, nullptr, &vk.views[i]) != VK_SUCCESS)
            return false;

        VkFramebufferCreateInfo fbci{};
        fbci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbci.renderPass = vk.render_pass;
        fbci.attachmentCount = 1;
        fbci.pAttachments = &vk.views[i];
        fbci.width = vk.extent.width;
        fbci.height = vk.extent.height;
        fbci.layers = 1;
        if (vkCreateFramebuffer(vk.device, &fbci, nullptr, &vk.framebuffers[i]) != VK_SUCCESS)
            return false;
    }
    return true;
}

static bool init_vk(LauncherVk &vk, SDL_Window *win) {
    uint32_t ext_count = 0;
    const char *const *sdl_exts = SDL_Vulkan_GetInstanceExtensions(&ext_count);
    if (!sdl_exts) return false;

    VkApplicationInfo app{};
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "PaperCut Launcher";
    app.apiVersion = VK_API_VERSION_1_1;

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = ext_count;
    ici.ppEnabledExtensionNames = sdl_exts;
    if (vkCreateInstance(&ici, nullptr, &vk.instance) != VK_SUCCESS) return false;

    if (!SDL_Vulkan_CreateSurface(win, vk.instance, nullptr, &vk.surface)) return false;

    uint32_t gpu_count = 0;
    vkEnumeratePhysicalDevices(vk.instance, &gpu_count, nullptr);
    if (gpu_count == 0) return false;
    std::vector<VkPhysicalDevice> gpus(gpu_count);
    vkEnumeratePhysicalDevices(vk.instance, &gpu_count, gpus.data());

    vk.gpus.clear();
    for (uint32_t gi = 0; gi < gpu_count; gi++) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(gpus[gi], &props);
        GpuInfo info;
        info.name = props.deviceName;
        info.type = props.deviceType;
        info.index = gi;
        vk.gpus.push_back(info);
    }

    for (auto gpu : gpus) {
        uint32_t qcount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qcount, nullptr);
        std::vector<VkQueueFamilyProperties> qprops(qcount);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &qcount, qprops.data());
        for (uint32_t i = 0; i < qcount; i++) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, vk.surface, &present);
            if ((qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                vk.phys = gpu;
                vk.queue_family = i;
                break;
            }
        }
        if (vk.phys != VK_NULL_HANDLE) break;
    }
    if (vk.phys == VK_NULL_HANDLE) return false;

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = vk.queue_family;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    const char *dev_exts[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dev_exts;
    if (vkCreateDevice(vk.phys, &dci, nullptr, &vk.device) != VK_SUCCESS) return false;

    vkGetDeviceQueue(vk.device, vk.queue_family, 0, &vk.queue);

    VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 64 }
    };
    VkDescriptorPoolCreateInfo dpci{};
    dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpci.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    dpci.maxSets = 64;
    dpci.poolSizeCount = 1;
    dpci.pPoolSizes = pool_sizes;
    if (vkCreateDescriptorPool(vk.device, &dpci, nullptr, &vk.desc_pool) != VK_SUCCESS) return false;

    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = vk.queue_family;
    if (vkCreateCommandPool(vk.device, &cpci, nullptr, &vk.cmd_pool) != VK_SUCCESS) return false;

    // Pick surface format before render pass
    uint32_t fmt_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, vk.surface, &fmt_count, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmt_count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(vk.phys, vk.surface, &fmt_count, fmts.data());
    vk.format = fmts[0].format;
    for (const auto &f : fmts) {
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            vk.format = f.format;
            break;
        }
    }

    VkAttachmentDescription att{};
    att.format = vk.format;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;

    VkSubpassDependency dep{};
    dep.srcSubpass = VK_SUBPASS_EXTERNAL;
    dep.dstSubpass = 0;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo rpci{};
    rpci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpci.attachmentCount = 1;
    rpci.pAttachments = &att;
    rpci.subpassCount = 1;
    rpci.pSubpasses = &sub;
    rpci.dependencyCount = 1;
    rpci.pDependencies = &dep;
    if (vkCreateRenderPass(vk.device, &rpci, nullptr, &vk.render_pass) != VK_SUCCESS) return false;

    if (!create_swapchain(vk, win)) return false;

    VkCommandBufferAllocateInfo cbai{};
    cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbai.commandPool = vk.cmd_pool;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = LauncherVk::MAX_FRAMES;
    if (vkAllocateCommandBuffers(vk.device, &cbai, vk.cmds) != VK_SUCCESS) return false;

    VkSemaphoreCreateInfo sci{};
    sci.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (int i = 0; i < LauncherVk::MAX_FRAMES; i++) {
        if (vkCreateSemaphore(vk.device, &sci, nullptr, &vk.img_avail[i]) != VK_SUCCESS) return false;
        if (vkCreateSemaphore(vk.device, &sci, nullptr, &vk.render_done[i]) != VK_SUCCESS) return false;
        if (vkCreateFence(vk.device, &fci, nullptr, &vk.in_flight[i]) != VK_SUCCESS) return false;
    }
    return true;
}

static void shutdown_vk(LauncherVk &vk) {
    if (vk.device != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(vk.device);
        for (int i = 0; i < LauncherVk::MAX_FRAMES; i++) {
            if (vk.img_avail[i]) vkDestroySemaphore(vk.device, vk.img_avail[i], nullptr);
            if (vk.render_done[i]) vkDestroySemaphore(vk.device, vk.render_done[i], nullptr);
            if (vk.in_flight[i]) vkDestroyFence(vk.device, vk.in_flight[i], nullptr);
        }
        destroy_swapchain(vk);
        if (vk.render_pass) vkDestroyRenderPass(vk.device, vk.render_pass, nullptr);
        if (vk.cmd_pool) vkDestroyCommandPool(vk.device, vk.cmd_pool, nullptr);
        if (vk.desc_pool) vkDestroyDescriptorPool(vk.device, vk.desc_pool, nullptr);
        vkDestroyDevice(vk.device, nullptr);
    }
    if (vk.surface) vkDestroySurfaceKHR(vk.instance, vk.surface, nullptr);
    if (vk.instance) vkDestroyInstance(vk.instance, nullptr);
}

static ImGuiKey sdl_key_to_imgui(SDL_Keycode key) {
    switch (key) {
    case SDLK_TAB: return ImGuiKey_Tab;
    case SDLK_LEFT: return ImGuiKey_LeftArrow;
    case SDLK_RIGHT: return ImGuiKey_RightArrow;
    case SDLK_UP: return ImGuiKey_UpArrow;
    case SDLK_DOWN: return ImGuiKey_DownArrow;
    case SDLK_PAGEUP: return ImGuiKey_PageUp;
    case SDLK_PAGEDOWN: return ImGuiKey_PageDown;
    case SDLK_HOME: return ImGuiKey_Home;
    case SDLK_END: return ImGuiKey_End;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return ImGuiKey_Enter;
    case SDLK_ESCAPE: return ImGuiKey_Escape;
    case SDLK_SPACE: return ImGuiKey_Space;
    case SDLK_BACKSPACE: return ImGuiKey_Backspace;
    default: return ImGuiKey_None;
    }
}

struct FolderPickerState {
    std::string chosen;
    bool updated = false;
};

struct BuildSnapshot {
    PcBuildProgress progress{};
    bool running = false;
    bool finished = false;
    int exit_code = 0;
};

struct BuildState {
    std::mutex mtx;
    bool running = false;
    bool cancel_requested = false;
    bool finished = false;
    int exit_code = 0;
    PcBuildProgress progress{};
    std::vector<std::string> lines;
    std::thread worker;

    BuildSnapshot snapshot() {
        std::lock_guard<std::mutex> lk(mtx);
        BuildSnapshot s;
        s.progress = progress;
        s.running = running;
        s.finished = finished;
        s.exit_code = exit_code;
        return s;
    }

    void set_progress(PcBuildPhase phase, float fraction, const std::string &detail) {
        std::lock_guard<std::mutex> lk(mtx);
        pc_build_progress_set(&progress, phase, fraction, detail.c_str());
    }

    void set_progress_counts(PcBuildPhase phase, unsigned done, unsigned total, const std::string &detail) {
        std::lock_guard<std::mutex> lk(mtx);
        pc_build_progress_set_counts(&progress, phase, done, total, detail.c_str());
    }

    void report_compile_progress(unsigned done, unsigned total, const std::string &detail) {
        std::lock_guard<std::mutex> lk(mtx);
        if (progress.phase == PC_BUILD_COMPILING && done < progress.done) return;
        pc_build_progress_set_counts(&progress, PC_BUILD_COMPILING, done, total, detail.c_str());
    }

    bool is_cancelled() {
        std::lock_guard<std::mutex> lk(mtx);
        return cancel_requested;
    }

    void finish_build(PcBuildPhase phase, const char *detail) {
        std::lock_guard<std::mutex> lk(mtx);
        pc_build_progress_set(&progress, phase, 1.0f, detail);
        exit_code = (phase == PC_BUILD_DONE) ? 0 : 1;
        running = false;
        finished = true;
    }

    void append_line(const std::string &line) {
        std::lock_guard<std::mutex> lk(mtx);
        if (pc_build_progress_parse_line(&progress, line.c_str())) {
            return;
        }
        if (lines.size() >= 500) {
            lines.erase(lines.begin());
        }
        lines.push_back(line);
    }

    static bool run_cmd_capture(const std::string &cmd, std::vector<std::string> &lines_out,
                                std::mutex &mtx_out, bool &cancel_out,
                                const std::function<void(const std::string &)> &append_fn) {
        (void)lines_out;
#ifdef _WIN32
        FILE *fp = _popen(cmd.c_str(), "r");
        if (!fp) {
            append_fn("ERROR: failed to start: " + cmd);
            return false;
        }
        char buf[512];
        while (fgets(buf, sizeof(buf), fp)) {
            size_t len = strlen(buf);
            while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
            append_fn(buf);
            std::lock_guard<std::mutex> lk(mtx_out);
            if (cancel_out) {
                append_fn("--- Build cancelled by user ---");
                break;
            }
        }
        int rc = _pclose(fp);
        return rc == 0;
#else
        int pipefd[2];
        if (pipe(pipefd) != 0) {
            append_fn("ERROR: pipe() failed for: " + cmd);
            return false;
        }
        pid_t pid = fork();
        if (pid < 0) {
            close(pipefd[0]);
            close(pipefd[1]);
            append_fn("ERROR: fork() failed for: " + cmd);
            return false;
        }
        if (pid == 0) {
            setpgid(0, 0);
            close(pipefd[0]);
            dup2(pipefd[1], STDOUT_FILENO);
            dup2(pipefd[1], STDERR_FILENO);
            close(pipefd[1]);
            execl("/bin/sh", "sh", "-c", cmd.c_str(), (char *)nullptr);
            _exit(127);
        }
        close(pipefd[1]);

        std::string pending;
        char buf[1024];
        bool eof = false;
        while (!eof) {
            {
                std::lock_guard<std::mutex> lk(mtx_out);
                if (cancel_out) {
                    kill(-pid, SIGTERM);
                    int status = 0;
                    for (int i = 0; i < 10; i++) {
                        if (waitpid(pid, &status, WNOHANG) != 0) {
                            pid = -1;
                            break;
                        }
                        usleep(50000);
                    }
                    if (pid > 0) {
                        kill(-pid, SIGKILL);
                        waitpid(pid, &status, 0);
                    }
                    close(pipefd[0]);
                    append_fn("--- Build cancelled by user ---");
                    return false;
                }
            }
            struct pollfd pfd{pipefd[0], POLLIN, 0};
            int pr = poll(&pfd, 1, 100);
            if (pr < 0) {
                if (errno == EINTR) continue;
                break;
            }
            if (pr == 0) continue;
            if (pfd.revents & (POLLIN | POLLHUP)) {
                ssize_t n = read(pipefd[0], buf, sizeof(buf));
                if (n <= 0) {
                    eof = true;
                } else {
                    pending.append(buf, (size_t)n);
                    size_t pos = 0;
                    for (;;) {
                        size_t nl = pending.find('\n', pos);
                        if (nl == std::string::npos) break;
                        size_t end = nl;
                        if (end > pos && pending[end - 1] == '\r') end--;
                        append_fn(pending.substr(pos, end - pos));
                        pos = nl + 1;
                    }
                    pending.erase(0, pos);
                }
            }
        }
        if (!pending.empty()) {
            if (pending.back() == '\r') pending.pop_back();
            append_fn(pending);
        }
        close(pipefd[0]);
        int status = 0;
        waitpid(pid, &status, 0);
        return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
    }

    static std::string get_exe_dir_str() {
        char exe[1024];
        if (!plat_exe_path(exe, sizeof exe)) return "";
        std::string s(exe);
        size_t pos = s.find_last_of("/\\");
        return pos == std::string::npos ? "" : s.substr(0, pos);
    }

    static std::string get_packaged_res_dir() {
        std::string exe_dir = get_exe_dir_str();
        if (exe_dir.empty()) return "";
        namespace fs = std::filesystem;
#ifdef _WIN32
        const char *pcgen_rel = "pcgen/pcgen.exe";
#else
        const char *pcgen_rel = "pcgen/pcgen";
#endif
        if (fs::exists(fs::path(exe_dir) / pcgen_rel)) return exe_dir;
#ifdef __APPLE__
        fs::path mac_res = fs::path(exe_dir) / "../Resources";
        if (fs::exists(mac_res / pcgen_rel)) return mac_res.lexically_normal().string();
#endif
        return "";
    }

    static std::string get_packaged_data_dir() {
#ifdef _WIN32
        const char *local = getenv("LOCALAPPDATA");
        if (local && *local) return std::string(local) + "\\PaperCut";
        return get_exe_dir_str() + "\\data";
#elif defined(__APPLE__)
        const char *home = getenv("HOME");
        if (home && *home) return std::string(home) + "/Library/Application Support/PaperCut";
        return "/tmp/PaperCut";
#else
        const char *xdg = getenv("XDG_DATA_HOME");
        if (xdg && *xdg) return std::string(xdg) + "/PaperCut";
        const char *home = getenv("HOME");
        if (home && *home) return std::string(home) + "/.local/share/PaperCut";
        return "/tmp/PaperCut";
#endif
    }

    static std::string output_dir() {
        if (!get_packaged_res_dir().empty()) return get_packaged_data_dir();
        return "build";
    }

    static std::string generated_dir() {
        if (!get_packaged_res_dir().empty()) {
            return (std::filesystem::path(output_dir()) / "generated").string();
        }
        return "generated";
    }

    void start(const std::string &game_root) {
        {
            std::lock_guard<std::mutex> lk(mtx);
            if (running) return;
        }
        if (worker.joinable()) worker.join();
        {
            std::lock_guard<std::mutex> lk(mtx);
            lines.clear();
            cancel_requested = false;
            finished = false;
            exit_code = 0;
            running = true;
            pc_build_progress_reset(&progress);
            pc_build_progress_set(&progress, PC_BUILD_PREPARING, 0.0f, "Preparing build...");
        }
        unsigned jobs = std::thread::hardware_concurrency();
        if (jobs == 0) jobs = 1;

        std::string res_dir = get_packaged_res_dir();
        if (!res_dir.empty()) {
            worker = std::thread([this, game_root, res_dir, jobs]() {
                namespace fs = std::filesystem;
                std::string data_dir = get_packaged_data_dir();
                fs::path gen_dir = fs::path(data_dir) / "generated";
                fs::path obj_dir = fs::path(data_dir) / "obj";
                fs::path zig_cache = fs::path(data_dir) / "zig-cache";
                std::error_code ec;
                fs::create_directories(gen_dir, ec);
                fs::create_directories(obj_dir, ec);
                fs::create_directories(zig_cache, ec);

#ifdef _WIN32
                fs::path pcgen_bin = fs::path(res_dir) / "pcgen" / "pcgen.exe";
                fs::path zig_bin = fs::path(res_dir) / "zig" / "zig.exe";
                const char *pic_flag = "";
#else
                fs::path pcgen_bin = fs::path(res_dir) / "pcgen" / "pcgen";
                fs::path zig_bin = fs::path(res_dir) / "zig" / "zig";
                const char *pic_flag = "-fPIC ";
#endif
#if defined(__x86_64__) || defined(_M_X64)
                const char *arch_flag = "-mcpu=x86_64_v2 ";
#else
                const char *arch_flag = "";
#endif
#ifdef _WIN32
                _putenv_s("ZIG_GLOBAL_CACHE_DIR", zig_cache.string().c_str());
                _putenv_s("ZIG_LOCAL_CACHE_DIR", zig_cache.string().c_str());
#else
                setenv("ZIG_GLOBAL_CACHE_DIR", zig_cache.string().c_str(), 1);
                setenv("ZIG_LOCAL_CACHE_DIR", zig_cache.string().c_str(), 1);
#endif
                auto append_fn = [this](const std::string &l) { append_line(l); };

                std::string gen_cmd = "\"" + pcgen_bin.string() + "\" all \"" + game_root +
                                      "/exefs\" \"" + gen_dir.string() + "\" --no-sites --simd c 2>&1";
                set_progress(PC_BUILD_GENERATING, 0.0f, "Scanning game modules...");
                append_line("$ " + gen_cmd);
                if (!run_cmd_capture(gen_cmd, lines, mtx, cancel_requested, append_fn)) {
                    if (is_cancelled()) finish_build(PC_BUILD_CANCELLED, "Build cancelled by user");
                    else finish_build(PC_BUILD_FAILED, "C generation failed - see log.");
                    return;
                }
                if (is_cancelled()) {
                    finish_build(PC_BUILD_CANCELLED, "Build cancelled by user");
                    return;
                }

                std::vector<fs::path> srcs;
                for (auto &entry : fs::recursive_directory_iterator(gen_dir, ec)) {
                    if (entry.is_regular_file() && entry.path().extension() == ".c") {
                        srcs.push_back(entry.path());
                    }
                }
                std::sort(srcs.begin(), srcs.end());
                fs::path gamelib_src = fs::path(res_dir) / "gamelib-src";
                srcs.push_back(gamelib_src / "gamelib_entry.c");

                fs::file_time_type newest_hdr = fs::file_time_type::min();
                auto scan_hdrs = [&](const fs::path &dir) {
                    for (auto &entry : fs::recursive_directory_iterator(dir, ec)) {
                        if (entry.is_regular_file() && entry.path().extension() == ".h") {
                            auto t = fs::last_write_time(entry.path(), ec);
                            if (!ec && t > newest_hdr) newest_hdr = t;
                        }
                    }
                };
                scan_hdrs(gamelib_src);
                scan_hdrs(gen_dir);

                std::string flags_stamp = std::string("-std=c11 -D_GNU_SOURCE ") + arch_flag + pic_flag +
                                          "-fno-strict-aliasing -fwrapv o0_4000 abi=" + std::to_string(PCGAME_ABI);
                fs::path stamp_path = obj_dir / "build_flags.stamp";
                bool incremental_ok = false;
                {
                    std::ifstream ifs(stamp_path);
                    std::string prev_stamp;
                    if (ifs && std::getline(ifs, prev_stamp) && prev_stamp == flags_stamp) {
                        incremental_ok = true;
                    }
                }
                if (!incremental_ok) {
                    std::ofstream ofs(stamp_path, std::ios::trunc);
                    ofs << flags_stamp << "\n";
                }

                set_progress_counts(PC_BUILD_COMPILING, 0, (unsigned)srcs.size(),
                                    "Compiling " + std::to_string(srcs.size()) + " generated C units with zig cc...");
                append_line("Compiling " + std::to_string(srcs.size()) + " generated C units with zig cc...");
                std::atomic<size_t> next_idx{0};
                std::atomic<unsigned> compiled{0};
                std::atomic<unsigned> recompiled{0};
                std::atomic<int> fail_flag{0};
                std::vector<fs::path> objs(srcs.size());
                unsigned nworkers = std::min<unsigned>(jobs, (unsigned)srcs.size());
                if (nworkers == 0) nworkers = 1;
                std::vector<std::thread> pool;
                for (unsigned w = 0; w < nworkers; w++) {
                    pool.emplace_back([&]() {
                        for (;;) {
                            {
                                std::lock_guard<std::mutex> lk(mtx);
                                if (cancel_requested) return;
                            }
                            if (fail_flag.load()) return;
                            size_t idx = next_idx.fetch_add(1);
                            if (idx >= srcs.size()) return;

                            std::string obj_name;
                            if (idx + 1 == srcs.size()) {
                                obj_name = "gamelib_entry.o";
                            } else {
                                fs::path rel = fs::relative(srcs[idx], gen_dir, ec);
                                obj_name = ec ? ("u_" + std::to_string(idx) + ".o")
                                              : rel.replace_extension(".o").string();
                                for (char &ch : obj_name) {
                                    if (ch == '/' || ch == '\\') ch = '_';
                                }
                            }
                            fs::path obj = obj_dir / obj_name;
                            objs[idx] = obj;

                            bool up_to_date = false;
                            if (incremental_ok && fs::exists(obj, ec) && fs::file_size(obj, ec) > 0) {
                                auto obj_t = fs::last_write_time(obj, ec);
                                auto src_t = fs::last_write_time(srcs[idx], ec);
                                if (!ec && obj_t >= src_t && obj_t >= newest_hdr) {
                                    up_to_date = true;
                                }
                            }

                            if (!up_to_date) {
                                size_t peak_lines = 0;
                                bool use_o0 = pc_build_unit_needs_o0(srcs[idx].string().c_str(), 4000, &peak_lines);
                                const char *opt_flag = use_o0 ? "-O0 " : "-O2 ";
                                if (use_o0) {
                                    append_fn("Compiling " + srcs[idx].filename().string() +
                                              " with -O0 (large function: " + std::to_string(peak_lines) + " lines)");
                                }
                                fs::path obj_tmp = obj_dir / (obj_name + ".tmp");
                                std::string ccmd = "\"" + zig_bin.string() + "\" cc -std=c11 -D_GNU_SOURCE " + opt_flag +
                                                   arch_flag + pic_flag + "-fno-strict-aliasing -fwrapv -I\"" +
                                                   gamelib_src.string() + "\" -I\"" + gen_dir.string() +
                                                   "\" -c \"" + srcs[idx].string() + "\" -o \"" + obj_tmp.string() + "\" 2>&1";
                                if (!run_cmd_capture(ccmd, lines, mtx, cancel_requested, append_fn)) {
                                    fs::remove(obj_tmp, ec);
                                    fail_flag.store(1);
                                    return;
                                }
                                fs::rename(obj_tmp, obj, ec);
                                if (ec) {
                                    fs::remove(obj_tmp, ec);
                                    fail_flag.store(1);
                                    return;
                                }
                                recompiled.fetch_add(1);
                            }
                            unsigned done = compiled.fetch_add(1) + 1;
                            report_compile_progress(done, (unsigned)srcs.size(),
                                                    srcs[idx].filename().string());
                        }
                    });
                }
                for (auto &t : pool) t.join();
                if (is_cancelled()) {
                    finish_build(PC_BUILD_CANCELLED, "Build cancelled by user");
                    return;
                }
                if (fail_flag.load()) {
                    finish_build(PC_BUILD_FAILED, "Compilation failed - see log.");
                    return;
                }

                fs::path out_lib = fs::path(data_dir) / PCGAME_NAME;
                bool need_link = (recompiled.load() > 0) || !fs::exists(out_lib, ec) ||
                                 !gamelib_abi_current(out_lib.string().c_str());
                if (!need_link) {
                    finish_build(PC_BUILD_DONE, "Build up to date - ready to play.");
                    return;
                }

                fs::path rsp = obj_dir / "objs.rsp";
                {
                    std::ofstream ofs(rsp);
                    for (const auto &o : objs) {
                        std::string p = o.string();
                        for (char &ch : p) if (ch == '\\') ch = '/';
                        ofs << "\"" << p << "\"\n";
                    }
                }
                fs::path out_tmp = fs::path(data_dir) / (std::string(PCGAME_NAME) + ".tmp");
                std::string link_cmd = "\"" + zig_bin.string() + "\" cc -shared -o \"" + out_tmp.string() +
                                       "\" @\"" + rsp.string() + "\" -lm 2>&1";
                set_progress(PC_BUILD_LINKING, 0.0f, "Linking " + std::string(PCGAME_NAME) + "...");
                append_line("$ " + link_cmd);
                bool ok = run_cmd_capture(link_cmd, lines, mtx, cancel_requested, append_fn);
                if (is_cancelled()) {
                    fs::remove(out_tmp, ec);
                    finish_build(PC_BUILD_CANCELLED, "Build cancelled by user");
                } else if (ok) {
                    fs::rename(out_tmp, out_lib, ec);
                    if (ec) {
                        fs::remove(out_tmp, ec);
                        finish_build(PC_BUILD_FAILED, "Failed to install " PCGAME_NAME);
                    } else {
                        std::ofstream abi_ofs(fs::path(data_dir) / "pcgame.abi", std::ios::trunc);
                        abi_ofs << PCGAME_ABI << "\n";
                        finish_build(PC_BUILD_DONE, "Build complete - ready to play.");
                    }
                } else {
                    fs::remove(out_tmp, ec);
                    finish_build(PC_BUILD_FAILED, "Link failed - see log.");
                }
            });
            return;
        }

#ifdef _WIN32
        const char *py = "python";
#else
        const char *py = file_exists("tools/venv/bin/python") ? "tools/venv/bin/python" : "python3";
#endif
        std::string gen_cmd = std::string(py) + " tools/gen.py all \"" + game_root +
                              "/exefs\" generated --no-sites --simd c 2>&1";
        std::string make_cmd = "make -j" + std::to_string(jobs) + " pcgame 2>&1";
        worker = std::thread([this, gen_cmd, make_cmd]() {
            auto append_fn = [this](const std::string &l) { append_line(l); };
            set_progress(PC_BUILD_GENERATING, 0.0f, "Scanning game modules...");
            append_line("$ " + gen_cmd);
            if (!run_cmd_capture(gen_cmd, lines, mtx, cancel_requested, append_fn)) {
                if (is_cancelled()) finish_build(PC_BUILD_CANCELLED, "Build cancelled by user");
                else finish_build(PC_BUILD_FAILED, "C generation failed - see log.");
                return;
            }
            if (is_cancelled()) {
                finish_build(PC_BUILD_CANCELLED, "Build cancelled by user");
                return;
            }

            unsigned total_c = 0;
            std::error_code ec;
            for (auto &entry : std::filesystem::recursive_directory_iterator("generated", ec)) {
                if (entry.is_regular_file() && entry.path().extension() == ".c") {
                    total_c++;
                }
            }
            set_progress_counts(PC_BUILD_COMPILING, 0, total_c,
                                "Compiling " + std::to_string(total_c) + " generated C units...");

            std::atomic<unsigned> compiled{0};
            auto make_append = [this, &compiled, total_c](const std::string &l) {
                append_line(l);
                size_t cpos = l.find(" -c ");
                if (cpos != std::string::npos) {
                    std::string rest = l.substr(cpos + 4);
                    size_t sp = rest.find(' ');
                    std::string src = (sp == std::string::npos) ? rest : rest.substr(0, sp);
                    size_t slash = src.find_last_of("/\\");
                    std::string name = (slash == std::string::npos) ? src : src.substr(slash + 1);
                    unsigned done = compiled.fetch_add(1) + 1;
                    report_compile_progress(done, total_c, "Compiling " + name);
                } else if (l.find(" -shared ") != std::string::npos) {
                    set_progress(PC_BUILD_LINKING, 0.0f, "Linking " + std::string(PCGAME_NAME) + "...");
                }
            };
            append_line("$ " + make_cmd);
            bool ok = run_cmd_capture(make_cmd, lines, mtx, cancel_requested, make_append);
            if (is_cancelled()) finish_build(PC_BUILD_CANCELLED, "Build cancelled by user");
            else if (ok) finish_build(PC_BUILD_DONE, "Build complete - ready to play.");
            else finish_build(PC_BUILD_FAILED, "Build failed - see log.");
        });
    }

    ~BuildState() {
        {
            std::lock_guard<std::mutex> lk(mtx);
            cancel_requested = true;
        }
        if (worker.joinable()) worker.join();
    }
};

struct SaveEditorUiState {
    bool loaded = false;
    bool dirty = false;
    bool file_present = false;
    int selected_world_pos = 0;
    std::string dir;
    std::string toast_msg;
    double toast_until = 0.0;
    SnipperSaveData data{};

    void load_from_disk() {
        char buf[512];
        save_editor_resolve_dir(buf, sizeof(buf));
        dir = buf;
        file_present = save_editor_load(dir.c_str(), &data);
        if (!file_present) {
            save_editor_init_default(&data);
        }
        loaded = true;
        dirty = false;
    }
};

static void SDLCALL on_folder_picked(void *userdata, const char *const *filelist, int filter) {
    (void)filter;
    auto *st = static_cast<FolderPickerState *>(userdata);
    if (filelist && filelist[0] && filelist[0][0]) {
        st->chosen = filelist[0];
        st->updated = true;
    }
}

static void draw_cutout_card_frame(ImDrawList *dl, ImVec2 p0, ImVec2 p1, ImU32 accent_col) {
    dl->AddRectFilled(p0, p1, ImGui::GetColorU32(PaperColors::CardSurface), 12.0f);
    paper_draw_dashed_line(dl, ImVec2(p0.x + 8, p0.y), ImVec2(p1.x - 8, p0.y), accent_col, 1.5f);
    paper_draw_dashed_line(dl, ImVec2(p0.x + 8, p1.y), ImVec2(p1.x - 8, p1.y), accent_col, 1.5f);
    dl->AddRect(p0, p1, ImGui::GetColorU32(PaperColors::KraftBorder), 12.0f, 0, 1.5f);
}

static void draw_corner_motifs(ImDrawList *dl, ImVec2 p0, ImVec2 p1) {
    // Snip-coral top-left cutout triangle
    dl->AddTriangleFilled(
        p0,
        ImVec2(p0.x + 36.0f, p0.y),
        ImVec2(p0.x, p0.y + 36.0f),
        ImGui::GetColorU32(PaperColors::SnipCoral));
    // Clip-gold bottom-right cutout triangle
    dl->AddTriangleFilled(
        p1,
        ImVec2(p1.x - 36.0f, p1.y),
        ImVec2(p1.x, p1.y - 36.0f),
        ImGui::GetColorU32(PaperColors::ClipGold));
}

static void strip_trailing_slashes(std::string &s) {
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) {
        if (s.size() == 3 && s[1] == ':' && (s[2] == '/' || s[2] == '\\')) break;
        s.pop_back();
    }
}

} // namespace

LauncherAction launcher_run(const char *root_dir, char *out_game_dir, size_t out_game_dir_cap) {
    if (!getenv("SDL_VIDEODRIVER") && getenv("DISPLAY"))
        SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "x11");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        return LAUNCHER_PLAY;
    }

    SDL_Window *win = SDL_CreateWindow(
        "PaperCut Launcher",
        1080, 720,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) {
        SDL_Quit();
        return LAUNCHER_PLAY;
    }
    SDL_SetWindowMinimumSize(win, 920, 620);

    LauncherVk vk;
    if (!init_vk(vk, win)) {
        shutdown_vk(vk);
        SDL_DestroyWindow(win);
        SDL_Quit();
        return LAUNCHER_PLAY;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;

    float scale = SDL_GetWindowDisplayScale(win);
    if (scale <= 0.0f) scale = 1.0f;
    paper_theme_apply(scale);

    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = VK_API_VERSION_1_1;
    ii.Instance = vk.instance;
    ii.PhysicalDevice = vk.phys;
    ii.Device = vk.device;
    ii.QueueFamily = vk.queue_family;
    ii.Queue = vk.queue;
    ii.DescriptorPool = vk.desc_pool;
    ii.MinImageCount = 2;
    ii.ImageCount = (uint32_t)vk.images.size();
    ii.RenderPass = vk.render_pass;
    ii.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ImGui_ImplVulkan_Init(&ii);

    std::string game_root = (root_dir && root_dir[0]) ? root_dir : "extracted";
    strip_trailing_slashes(game_root);
    FolderPickerState game_picker;
    FolderPickerState save_picker;
    BuildState build_state;
    SaveEditorUiState save_ui;
    int active_tab = 0;
    int rebinding_action = -1;
    const char *tab_names[5] = {
        "Play", "Display & Audio", "Save Editor", "Co-op & Controls", "Game Files"
    };
    const ImVec4 tab_accents[5] = {
        PaperColors::SnipCoral,
        PaperColors::PaperTeal,
        PaperColors::ClipGold,
        PaperColors::PaperTeal,
        PaperColors::SnipCoral
    };

    LauncherAction result = LAUNCHER_QUIT;
    bool running = true;
    bool last_can_play = false;
    uint64_t last_ticks = SDL_GetTicksNS();

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_EVENT_QUIT:
                result = LAUNCHER_QUIT;
                running = false;
                break;
            case SDL_EVENT_WINDOW_RESIZED:
            case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                vk.need_rebuild = true;
                break;
            case SDL_EVENT_MOUSE_MOTION:
                io.AddMousePosEvent(ev.motion.x, ev.motion.y);
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_UP: {
                int btn = -1;
                if (ev.button.button == SDL_BUTTON_LEFT) btn = 0;
                else if (ev.button.button == SDL_BUTTON_RIGHT) btn = 1;
                else if (ev.button.button == SDL_BUTTON_MIDDLE) btn = 2;
                if (btn >= 0) io.AddMouseButtonEvent(btn, ev.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
                break;
            }
            case SDL_EVENT_MOUSE_WHEEL:
                io.AddMouseWheelEvent(ev.wheel.x, ev.wheel.y);
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP: {
                bool down = (ev.type == SDL_EVENT_KEY_DOWN);
                ImGuiKey k = sdl_key_to_imgui(ev.key.key);
                if (k != ImGuiKey_None) io.AddKeyEvent(k, down);
                if (down && rebinding_action >= 0) {
                    if (ev.key.scancode == SDL_SCANCODE_ESCAPE) {
                        rebinding_action = -1;
                    } else if (ev.key.scancode != SDL_SCANCODE_UNKNOWN) {
                        for (int j = 0; j < KA_COUNT; j++) {
                            if (j != rebinding_action && g_settings.keybinds[j] == (int)ev.key.scancode) {
                                g_settings.keybinds[j] = g_settings.keybinds[rebinding_action];
                            }
                        }
                        g_settings.keybinds[rebinding_action] = (int)ev.key.scancode;
                        input_bump_glyph_gen();
                        settings_save();
                        rebinding_action = -1;
                    }
                    break;
                }
                if (down && !io.WantTextInput) {
                    if (ev.key.key == SDLK_ESCAPE) {
                        result = LAUNCHER_QUIT;
                        running = false;
                    } else if (ev.key.key == SDLK_LEFT && (ev.key.mod & SDL_KMOD_CTRL)) {
                        active_tab = (active_tab + 4) % 5;
                    } else if (ev.key.key == SDLK_RIGHT && (ev.key.mod & SDL_KMOD_CTRL)) {
                        active_tab = (active_tab + 1) % 5;
                    } else if (ev.key.key == SDLK_RETURN && active_tab == 0 &&
                               !ImGui::IsAnyItemActive() && last_can_play) {
                        result = LAUNCHER_PLAY;
                        running = false;
                    }
                }
                break;
            }
            case SDL_EVENT_TEXT_INPUT:
                io.AddInputCharactersUTF8(ev.text.text);
                break;
            default:
                break;
            }
        }
        if (!running) break;

        uint64_t now = SDL_GetTicksNS();
        io.DeltaTime = (float)(now - last_ticks) / 1e9f;
        if (io.DeltaTime <= 0.0f) io.DeltaTime = 1.0f / 60.0f;
        last_ticks = now;

        int ww = 980, wh = 640;
        int pw = 980, ph = 640;
        SDL_GetWindowSize(win, &ww, &wh);
        SDL_GetWindowSizeInPixels(win, &pw, &ph);
        io.DisplaySize = ImVec2((float)ww, (float)wh);
        if (ww > 0 && wh > 0) {
            io.DisplayFramebufferScale = ImVec2((float)pw / (float)ww, (float)ph / (float)wh);
        }

        if (vk.need_rebuild) {
            vkDeviceWaitIdle(vk.device);
            destroy_swapchain(vk);
            create_swapchain(vk, win);
            vk.need_rebuild = false;
        }
        if (vk.swapchain == VK_NULL_HANDLE) {
            SDL_Delay(16);
            continue;
        }

        if (game_picker.updated) {
            game_root = game_picker.chosen;
            strip_trailing_slashes(game_root);
            snprintf(g_settings.game_dir, sizeof(g_settings.game_dir), "%s", game_root.c_str());
            settings_save();
            game_picker.updated = false;
        }
        if (save_picker.updated) {
            snprintf(g_settings.save_dir, sizeof(g_settings.save_dir), "%s", save_picker.chosen.c_str());
            settings_save();
            save_ui.loaded = false;
            save_picker.updated = false;
        }

        ImGui_ImplVulkan_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
        ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
        ImGuiWindowFlags wflags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                  ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings;
        ImGui::Begin("##PaperCutLauncherRoot", nullptr, wflags);

        ImDrawList *bg_dl = ImGui::GetWindowDrawList();
        ImVec2 wp0 = ImGui::GetWindowPos();
        ImVec2 wp1 = ImVec2(wp0.x + io.DisplaySize.x, wp0.y + io.DisplaySize.y);
        paper_draw_graph_bg(bg_dl, wp0, wp1, 24.0f);
        draw_corner_motifs(bg_dl, wp0, wp1);

        // Top Notebook Pill Tab Strip (auto-sized, zero clipping)
        ImGui::SetCursorPos(ImVec2(24, 16));
        ImGui::BeginGroup();
        for (int i = 0; i < 5; i++) {
            if (i > 0) ImGui::SameLine(0, 10);
            if (paper_pill_tab(tab_names[i], active_tab == i, tab_accents[i])) {
                active_tab = i;
            }
        }
        ImGui::SameLine(0, 20);
        if (ImGui::Checkbox("Show launcher on startup", &g_settings.show_launcher)) {
            settings_save();
        }
        ImGui::EndGroup();

        ImGui::SetCursorPos(ImVec2(24, 68));
        ImGui::BeginChild("##LauncherBody", ImVec2(io.DisplaySize.x - 48, io.DisplaySize.y - 88), false);

        std::string exefs_main = game_root + "/exefs/main";
        std::string romfs_dir = game_root + "/romfs";
        bool has_exefs = file_exists(exefs_main.c_str());
        bool has_romfs = dir_exists(romfs_dir.c_str());
        bool has_pcgame = gamelib_present(NULL);
        bool pcgame_current = has_pcgame && gamelib_abi_current(NULL);
        BuildSnapshot build_snap = build_state.snapshot();
        bool build_running = build_snap.running;

        int gp_count = 0;
        SDL_JoystickID *gps = SDL_GetGamepads(&gp_count);

        const PaperFonts &fonts = paper_fonts();
        std::string generated_dir = BuildState::generated_dir();
        std::string layout_path = (std::filesystem::path(generated_dir) / "layout.c").string();
        bool has_layout = file_exists(layout_path.c_str());
        bool can_play = pc_build_ready(has_exefs, has_romfs, pcgame_current, build_running);
        last_can_play = can_play;
        bool show_build_progress = build_snap.progress.phase != PC_BUILD_IDLE || build_running;
        const char *progress_label = pc_build_progress_phase_label(build_snap.progress.phase);
        bool progress_active = pc_build_progress_active(build_snap.progress.phase);
        ImVec4 progress_accent = PaperColors::PaperTeal;
        if (build_snap.progress.phase == PC_BUILD_FAILED) progress_accent = PaperColors::SnipCoral;
        else if (build_snap.progress.phase == PC_BUILD_CANCELLED) progress_accent = PaperColors::MutedInk;

        std::string dedicated_gpu = "None detected";
        std::string integrated_gpu = "None detected";
        std::string primary_gpu = "Default Vulkan GPU";
        for (const auto &g : vk.gpus) {
            if (g.type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU && dedicated_gpu == "None detected") {
                dedicated_gpu = g.name;
            } else if (g.type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU && integrated_gpu == "None detected") {
                integrated_gpu = g.name;
            }
        }
        if (!vk.gpus.empty()) {
            primary_gpu = (dedicated_gpu != "None detected") ? dedicated_gpu : vk.gpus[0].name;
        }

        if (active_tab == 0) {
            // PLAY TAB
            ImVec2 cp0 = ImGui::GetCursorScreenPos();
            float hero_w = ImGui::GetContentRegionAvail().x;
            ImVec2 cp1 = ImVec2(cp0.x + hero_w, cp0.y + 158);
            paper_draw_card_shadow(ImGui::GetWindowDrawList(), cp0, cp1, 14.0f);
            draw_cutout_card_frame(ImGui::GetWindowDrawList(), cp0, cp1, ImGui::GetColorU32(PaperColors::SnipCoral));

            paper_draw_cutout_chars(ImGui::GetWindowDrawList(), ImVec2(cp0.x + 88, cp0.y + 79), 42.0f);

            ImGui::SetCursorPos(ImVec2(180, 20));
            ImGui::BeginGroup();
            if (fonts.title) ImGui::PushFont(fonts.title);
            ImGui::TextColored(PaperColors::InkText, "PaperCut Launcher");
            if (fonts.title) ImGui::PopFont();
            ImGui::TextColored(PaperColors::MutedInk, "Snipperclips - Cut it out, together! (Recompiled)");

            ImGui::Spacing();
            ImVec4 pill_col = can_play ? PaperColors::PaperTeal : PaperColors::ClipGold;
            char pill_buf[64];
            const char *pill_txt = "Build Required";
            if (build_running) {
                int pct = (int)(build_snap.progress.overall * 100.0f + 0.5f);
                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
                std::snprintf(pill_buf, sizeof(pill_buf), "Building... %d%%", pct);
                pill_txt = pill_buf;
            } else if (can_play) {
                pill_txt = "Ready to Play";
            } else if (has_pcgame && !pcgame_current) {
                pill_txt = "Rebuild Required";
            }
            ImGui::PushStyleColor(ImGuiCol_Button, pill_col);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, pill_col);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            paper_button_auto(pill_txt, 0.0f, 30.0f);
            ImGui::PopStyleColor(3);

            ImGui::SameLine(0, 14);
            if (!can_play) ImGui::BeginDisabled();
            ImGui::PushStyleColor(ImGuiCol_Button, PaperColors::SnipCoral);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.95f, 0.43f, 0.39f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            if (paper_button_auto("Cut & Play!", 180.0f, 44.0f)) {
                result = LAUNCHER_PLAY;
                running = false;
            }
            ImGui::PopStyleColor(3);
            if (!can_play) {
                ImGui::EndDisabled();
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                    const char *why = "Missing required game files. Open Game Files tab to configure & build.";
                    if (build_running) {
                        why = "Build in progress - Play unlocks automatically when it finishes.";
                    } else if (!has_exefs) {
                        why = "Missing <game_dir>/exefs/main. Open Game Files tab to select the extracted game.";
                    } else if (!has_romfs) {
                        why = "Missing <game_dir>/romfs. Open Game Files tab to select the extracted game.";
                    } else if (!has_pcgame) {
                        why = "Game code has not been built yet. Open Game Files and click Generate & Build.";
                    } else if (!pcgame_current) {
                        why = "Game code was built by an older release. Open Game Files and click Generate & Build Game Code.";
                    }
                    ImGui::SetTooltip("%s", why);
                }
            }
            ImGui::EndGroup();

            ImGui::SetCursorPos(ImVec2(0, 174.0f));
            float cards_top = 174.0f;
            if (show_build_progress) {
                paper_progress_panel(progress_label, build_snap.progress.detail,
                                     build_snap.progress.overall, progress_accent, progress_active);
                cards_top = ImGui::GetCursorPosY() + 6.0f;
                ImGui::SetCursorPos(ImVec2(0, cards_top));
            }
            float col_w = ImGui::GetContentRegionAvail().x * 0.5f - 8.0f;

            // Left Card: Quick Status
            ImGui::BeginChild("##HomeLeft", ImVec2(col_w, 0), true);
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("Quick Status");
            if (fonts.bold) ImGui::PopFont();
            ImGui::Separator();

            char save_dir_buf[512];
            save_editor_resolve_dir(save_dir_buf, sizeof(save_dir_buf));

            ImGui::TextColored(PaperColors::MutedInk, "Game Root:");
            ImGui::TextWrapped("%s", game_root.c_str());
            ImGui::Spacing();
            ImGui::TextColored(PaperColors::MutedInk, "Save Folder:");
            ImGui::TextWrapped("%s", save_dir_buf);
            ImGui::Spacing();
            ImGui::TextColored(PaperColors::MutedInk, "Detected GPU:");
            ImGui::TextWrapped("%s", primary_gpu.c_str());
            ImGui::Spacing();
            ImGui::TextColored(PaperColors::MutedInk, "Connected Controllers:");
            if (gp_count == 0) {
                ImGui::Text("  P1: Keyboard");
            } else {
                for (int p = 0; p < gp_count && p < 4; p++) {
                    const char *gname = SDL_GetGamepadNameForID(gps[p]);
                    ImGui::TextWrapped("  P%d: %s", p + 1, gname ? gname : "Controller");
                }
            }
            ImGui::EndChild();

            ImGui::SameLine(0, 16);

            // Right Card: Quick Settings
            ImGui::BeginChild("##HomeRight", ImVec2(col_w, 0), true);
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("Quick Settings");
            if (fonts.bold) ImGui::PopFont();
            ImGui::Separator();

            ImGui::Text("Display Mode");
            ImGui::SetNextItemWidth(-1);
            const char *disp_modes[] = { "Windowed", "Borderless Fullscreen", "Exclusive Fullscreen" };
            int disp_mode = !g_settings.fullscreen ? 0 : (g_settings.fullscreen_mode == FSMODE_EXCLUSIVE ? 2 : 1);
            if (ImGui::Combo("##QuickDispMode", &disp_mode, disp_modes, 3)) {
                if (disp_mode == 0) g_settings.fullscreen = false;
                else {
                    g_settings.fullscreen = true;
                    g_settings.fullscreen_mode = (disp_mode == 2) ? FSMODE_EXCLUSIVE : FSMODE_BORDERLESS;
                }
                settings_save();
            }

            ImGui::Spacing();
            ImGui::Text("GPU Mode");
            ImGui::SetNextItemWidth(-1);
            const char *gpu_modes[] = { "Auto (Prefer Dedicated)", "Dedicated GPU", "Integrated GPU" };
            int gpu_pref = g_settings.gpu_preference;
            if (gpu_pref < 0 || gpu_pref > 2) gpu_pref = 0;
            if (ImGui::Combo("##QuickGpuMode", &gpu_pref, gpu_modes, 3)) {
                g_settings.gpu_preference = gpu_pref;
                settings_save();
            }

            ImGui::Spacing();
            ImGui::Text("Performance Overlay");
            ImGui::SetNextItemWidth(-1);
            const char *perf_modes[] = { "Off", "FPS Only", "FPS + Stats (1% Low, CPU, RAM)" };
            int perf_ov = g_settings.perf_overlay;
            if (perf_ov < 0 || perf_ov > 2) perf_ov = 0;
            if (ImGui::Combo("##QuickPerfOv", &perf_ov, perf_modes, 3)) {
                g_settings.perf_overlay = perf_ov;
                settings_save();
            }

            ImGui::Spacing();
            ImGui::Text("Audio Device");
            ImGui::SetNextItemWidth(-1);
            char audio_names[16][128];
            int acount = audio_devices_list(audio_names, 16);
            const char *cur_audio = audio_device_get();
            const char *preview = (cur_audio && cur_audio[0]) ? cur_audio : "System Default";
            if (ImGui::BeginCombo("##QuickAudio", preview)) {
                if (ImGui::Selectable("System Default", !cur_audio || !cur_audio[0])) {
                    audio_device_set(nullptr);
                    g_settings.audio_device[0] = 0;
                    settings_save();
                }
                for (int i = 0; i < acount; i++) {
                    bool sel = cur_audio && strcmp(cur_audio, audio_names[i]) == 0;
                    if (ImGui::Selectable(audio_names[i], sel)) {
                        audio_device_set(audio_names[i]);
                        snprintf(g_settings.audio_device, sizeof(g_settings.audio_device), "%s", audio_names[i]);
                        settings_save();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::EndChild();

        } else if (active_tab == 1) {
            // DISPLAY & AUDIO TAB
            ImGui::BeginChild("##DisplayAudioCard", ImVec2(0, 0), true);
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("Display & Graphics");
            if (fonts.bold) ImGui::PopFont();
            ImGui::Separator();

            const char *disp_modes[] = { "Windowed", "Borderless Fullscreen", "Exclusive Fullscreen" };
            int disp_mode = !g_settings.fullscreen ? 0 : (g_settings.fullscreen_mode == FSMODE_EXCLUSIVE ? 2 : 1);
            ImGui::SetNextItemWidth(320);
            if (ImGui::Combo("Display Mode", &disp_mode, disp_modes, 3)) {
                if (disp_mode == 0) g_settings.fullscreen = false;
                else {
                    g_settings.fullscreen = true;
                    g_settings.fullscreen_mode = (disp_mode == 2) ? FSMODE_EXCLUSIVE : FSMODE_BORDERLESS;
                }
                settings_save();
            }

            WinDisplay mons[16];
            int mon_count = windisplay_list(mons);
            std::vector<std::string> mon_labels;
            mon_labels.push_back("Automatic");
            for (int m = 0; m < mon_count; m++) {
                char mbuf[128];
                windisplay_name(&mons[m], m + 1, "Primary", mbuf, sizeof(mbuf));
                mon_labels.push_back(mbuf);
            }
            std::vector<const char *> mon_ptrs;
            for (const auto &s : mon_labels) mon_ptrs.push_back(s.c_str());
            int cur_mon = windisplay_target();
            if (cur_mon < 0 || cur_mon > mon_count) cur_mon = 0;
            ImGui::SetNextItemWidth(320);
            if (ImGui::Combo("Output Monitor", &cur_mon, mon_ptrs.data(), (int)mon_ptrs.size())) {
                windisplay_set(cur_mon);
                settings_save();
            }

            WinSize sizes[32];
            int scount = winsize_list(sizes, g_settings.fullscreen);
            WinSize eff = winsize_effective(g_settings.fullscreen);
            std::vector<std::string> res_labels;
            int cur_res = 0;
            for (int i = 0; i < scount; i++) {
                res_labels.push_back(std::to_string(sizes[i].w) + " x " + std::to_string(sizes[i].h));
                if (sizes[i].w == eff.w && sizes[i].h == eff.h) cur_res = i;
            }
            if (res_labels.empty()) res_labels.push_back("1280 x 720");
            std::vector<const char *> res_ptrs;
            for (const auto &s : res_labels) res_ptrs.push_back(s.c_str());
            ImGui::SetNextItemWidth(320);
            if (ImGui::Combo("Resolution", &cur_res, res_ptrs.data(), (int)res_ptrs.size())) {
                if (cur_res < scount) {
                    g_settings.window_w = sizes[cur_res].w;
                    g_settings.window_h = sizes[cur_res].h;
                    settings_save();
                }
            }

            const char *vsync_modes[] = { "On (FIFO)", "Fast (Mailbox)", "Adaptive", "Off" };
            int vs = g_settings.vsync;
            if (vs < 0 || vs >= VSYNC_COUNT) vs = VSYNC_DEFAULT;
            ImGui::SetNextItemWidth(320);
            if (ImGui::Combo("VSync", &vs, vsync_modes, VSYNC_COUNT)) {
                g_settings.vsync = vs;
                settings_save();
            }

            {
                const char *up_labels[4];
                int up_vals[4];
                int up_count = 0;
                up_labels[up_count] = "Off";   up_vals[up_count++] = UPSCALE_OFF;
                up_labels[up_count] = "FSR 1"; up_vals[up_count++] = UPSCALE_FSR1;
                if (fsr3_available())    { up_labels[up_count] = "FSR 3"; up_vals[up_count++] = UPSCALE_FSR3; }
                if (vk_dlss_available()) { up_labels[up_count] = "DLSS";  up_vals[up_count++] = UPSCALE_DLSS; }
                int cur_up = 0;
                for (int i = 0; i < up_count; i++) {
                    if (g_settings.upscaler == up_vals[i]) { cur_up = i; break; }
                }
                ImGui::SetNextItemWidth(320);
                if (ImGui::Combo("Upscaler", &cur_up, up_labels, up_count)) {
                    g_settings.upscaler = up_vals[cur_up];
                    settings_save();
                }

                const char *upq_modes[] = { "Ultra Quality", "Quality", "Balanced", "Performance", "Ultra Performance", "Native", "Dynamic" };
                int upq = g_settings.upscale_quality;
                if (upq < 0 || upq >= UPQ_COUNT) upq = UPQ_QUALITY;
                ImGui::SetNextItemWidth(320);
                if (ImGui::Combo("Upscale Quality", &upq, upq_modes, UPQ_COUNT)) {
                    g_settings.upscale_quality = upq;
                    settings_save();
                }

                const char *rscale_modes[] = { "50%", "75%", "100%", "125%", "150%", "200%" };
                int rs = g_settings.render_scale;
                if (rs < 0 || rs >= RSCALE_COUNT) rs = RSCALE_100;
                ImGui::SetNextItemWidth(320);
                if (ImGui::Combo("Render Scale", &rs, rscale_modes, RSCALE_COUNT)) {
                    g_settings.render_scale = rs;
                    settings_save();
                }

                ImGui::SetNextItemWidth(320);
                if (ImGui::SliderInt("Sharpening", &g_settings.sharpening, 0, 10)) {
                    settings_save();
                }
            }

            if (ImGui::Checkbox("Async Shaders", &g_settings.async_shaders)) {
                settings_save();
            }

            std::string gpu_opt0 = "Auto (Prefer Dedicated)";
            std::string gpu_opt1 = "Dedicated GPU (" + dedicated_gpu + ")";
            std::string gpu_opt2 = "Integrated GPU (" + integrated_gpu + ")";
            const char *gpu_items[] = { gpu_opt0.c_str(), gpu_opt1.c_str(), gpu_opt2.c_str() };
            int gpu_pref = g_settings.gpu_preference;
            if (gpu_pref < 0 || gpu_pref > 2) gpu_pref = 0;
            ImGui::SetNextItemWidth(420);
            if (ImGui::Combo("GPU Preference", &gpu_pref, gpu_items, 3)) {
                g_settings.gpu_preference = gpu_pref;
                settings_save();
            }

            const char *perf_modes[] = { "Off", "FPS Only", "FPS + Stats (1% Low, CPU, RAM)" };
            int perf_ov = g_settings.perf_overlay;
            if (perf_ov < 0 || perf_ov > 2) perf_ov = 0;
            ImGui::SetNextItemWidth(320);
            if (ImGui::Combo("Performance Overlay", &perf_ov, perf_modes, 3)) {
                g_settings.perf_overlay = perf_ov;
                settings_save();
            }

            ImGui::Spacing();
            ImGui::Spacing();
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("Audio");
            if (fonts.bold) ImGui::PopFont();
            ImGui::Separator();

            char audio_names[16][128];
            int acount = audio_devices_list(audio_names, 16);
            const char *cur_audio = audio_device_get();
            const char *preview = (cur_audio && cur_audio[0]) ? cur_audio : "System Default";
            ImGui::SetNextItemWidth(320);
            if (ImGui::BeginCombo("Audio Output Device", preview)) {
                if (ImGui::Selectable("System Default", !cur_audio || !cur_audio[0])) {
                    audio_device_set(nullptr);
                    g_settings.audio_device[0] = 0;
                    settings_save();
                }
                for (int i = 0; i < acount; i++) {
                    bool sel = cur_audio && strcmp(cur_audio, audio_names[i]) == 0;
                    if (ImGui::Selectable(audio_names[i], sel)) {
                        audio_device_set(audio_names[i]);
                        snprintf(g_settings.audio_device, sizeof(g_settings.audio_device), "%s", audio_names[i]);
                        settings_save();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::SameLine(0, 12);
            if (paper_button_auto("Test Sound")) {
                audio_volume_set(g_settings.volume);
                audio_play_test_chime();
            }

            float vol_pct = g_settings.volume * 100.0f;
            ImGui::SetNextItemWidth(320);
            if (ImGui::SliderFloat("Master Volume", &vol_pct, 0.0f, 100.0f, "%.0f%%")) {
                g_settings.volume = vol_pct / 100.0f;
                audio_volume_set(g_settings.volume);
                settings_save();
            }
            ImGui::EndChild();

        } else if (active_tab == 2) {
            // SAVE EDITOR TAB
            if (!save_ui.loaded) {
                save_ui.load_from_disk();
            }
            ImGui::BeginChild("##SaveEditorCard", ImVec2(0, 0), true);

            ImGui::TextWrapped("Save Path: %s (%s)",
                               save_ui.dir.c_str(),
                               save_ui.file_present ? "Loaded" : "New / Default");
            if (save_ui.dirty) {
                ImGui::SameLine(0, 12);
                ImGui::TextColored(PaperColors::SnipCoral, "[Unsaved Changes]");
            }
            if (!save_ui.toast_msg.empty() && ImGui::GetTime() < save_ui.toast_until) {
                ImGui::SameLine(0, 12);
                ImGui::TextColored(PaperColors::PaperTeal, "%s", save_ui.toast_msg.c_str());
            }

            ImGui::Spacing();
            if (paper_button_auto("Unlock All Worlds")) {
                save_editor_unlock_all_worlds(&save_ui.data);
                save_ui.dirty = true;
            }
            ImGui::SameLine(0, 8);
            int cur_widx = save_editor_world_index_at(save_ui.selected_world_pos);
            if (paper_button_auto("Complete World")) {
                save_editor_set_world_complete(&save_ui.data, cur_widx, true, true);
                save_ui.dirty = true;
            }
            ImGui::SameLine(0, 8);
            if (paper_button_auto("Complete All")) {
                save_editor_set_all_complete(&save_ui.data, true, true);
                save_ui.dirty = true;
            }
            ImGui::SameLine(0, 8);
            if (paper_button_auto("Reset Save")) {
                save_editor_init_default(&save_ui.data);
                save_ui.dirty = true;
            }
            ImGui::SameLine(0, 8);
            if (paper_button_auto("Reload")) {
                save_ui.load_from_disk();
            }
            ImGui::SameLine(0, 12);
            ImGui::PushStyleColor(ImGuiCol_Button, PaperColors::SnipCoral);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.95f, 0.43f, 0.39f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            if (paper_button_auto("Save Changes")) {
                if (save_editor_save(save_ui.dir.c_str(), &save_ui.data)) {
                    save_ui.dirty = false;
                    save_ui.file_present = true;
                    save_ui.toast_msg = "Saved!";
                    save_ui.toast_until = ImGui::GetTime() + 3.0;
                } else {
                    save_ui.toast_msg = "Save failed!";
                    save_ui.toast_until = ImGui::GetTime() + 4.0;
                }
            }
            ImGui::PopStyleColor(3);

            ImGui::Spacing();
            if (ImGui::Checkbox("Played Tutorial", &save_ui.data.played_tutorial)) save_ui.dirty = true;
            ImGui::SameLine(0, 16);
            if (ImGui::Checkbox("Random Shape Mode", &save_ui.data.unlocked_random_shape)) save_ui.dirty = true;
            for (int w = 0; w < 5; w++) {
                ImGui::SameLine(0, 12);
                char wlbl[16];
                snprintf(wlbl, sizeof(wlbl), "W%d", w + 1);
                int widx = save_editor_world_index_at(w);
                if (widx >= 0 && ImGui::Checkbox(wlbl, &save_ui.data.world_unlocks[widx])) save_ui.dirty = true;
            }

            ImGui::Separator();

            float sidebar_w = 220.0f;
            ImGui::BeginChild("##SaveWorldList", ImVec2(sidebar_w, 0), true);
            int wcount = save_editor_world_count();
            for (int i = 0; i < wcount; i++) {
                int widx = save_editor_world_index_at(i);
                const char *wname = save_editor_world_name(widx);
                if (ImGui::Selectable(wname ? wname : "World", save_ui.selected_world_pos == i)) {
                    save_ui.selected_world_pos = i;
                }
            }
            ImGui::EndChild();

            ImGui::SameLine(0, 12);

            ImGui::BeginChild("##SaveLevelGrid", ImVec2(0, 0), false);
            int lcount = save_editor_level_count(cur_widx);
            float grid_w = ImGui::GetContentRegionAvail().x;
            float card_w = (grid_w - 24.0f) / 3.0f;
            if (card_w < 160.0f) card_w = 160.0f;

            for (int li = 0; li < lcount; li++) {
                const SaveLevelMeta *meta = save_editor_get_level(cur_widx, li);
                if (!meta) continue;
                if (li % 3 != 0) ImGui::SameLine(0, 12);

                ImGui::PushID(meta->slot_index);
                ImGui::BeginChild("##LvlCard", ImVec2(card_w, 108), true);
                if (fonts.bold) ImGui::PushFont(fonts.bold);
                ImGui::Text("Level %d", li + 1);
                if (fonts.bold) ImGui::PopFont();
                ImGui::TextWrapped("%s", meta->name ? meta->name : "Level");

                SaveLevelStatus &st = save_ui.data.levels[meta->slot_index];
                if (ImGui::Checkbox("Complete", &st.complete)) save_ui.dirty = true;
                ImGui::SameLine(0, 10);
                if (ImGui::Checkbox("Bonus", &st.bonus_complete)) save_ui.dirty = true;
                ImGui::EndChild();
                ImGui::PopID();
            }
            ImGui::EndChild();

            ImGui::EndChild();

        } else if (active_tab == 3) {
            // CO-OP & CONTROLS TAB
            ImGui::BeginChild("##ControlsCard", ImVec2(0, 0), true);
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("Co-op & Controls");
            if (fonts.bold) ImGui::PopFont();
            ImGui::Separator();

            for (int p = 0; p < 4; p++) {
                if (p > 0) ImGui::SameLine(0, 10);
                bool active_p = (p == 0 && gp_count == 0) || (p < gp_count);
                char pbuf[16];
                snprintf(pbuf, sizeof(pbuf), "P%d", p + 1);
                ImGui::PushStyleColor(ImGuiCol_Button, active_p ? PaperColors::PaperTeal : PaperColors::SoftCream);
                ImGui::PushStyleColor(ImGuiCol_Text, active_p ? ImVec4(1, 1, 1, 1) : PaperColors::MutedInk);
                paper_button_auto(pbuf, 54.0f, 34.0f);
                ImGui::PopStyleColor(2);
            }
            ImGui::Spacing();
            for (int p = 0; p < 4; p++) {
                if (p == 0 && gp_count == 0) {
                    ImGui::TextWrapped("P1: Keyboard (Default)");
                } else if (p < gp_count) {
                    const char *name = SDL_GetGamepadNameForID(gps[p]);
                    ImGui::TextWrapped("P%d: %s", p + 1, name ? name : "Gamepad");
                } else {
                    ImGui::TextColored(PaperColors::MutedInk, "P%d: Not connected", p + 1);
                }
            }

            ImGui::Spacing();
            ImGui::Separator();

            const char *detected_type = "Keyboard";
            if (gp_count > 0) {
                SDL_GamepadType gpt = SDL_GetGamepadTypeForID(gps[0]);
                switch (gpt) {
                    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
                        detected_type = "Switch Pro"; break;
                    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
                    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
                    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
                        detected_type = "Joy-Con"; break;
                    case SDL_GAMEPAD_TYPE_PS3:
                    case SDL_GAMEPAD_TYPE_PS4:
                    case SDL_GAMEPAD_TYPE_PS5:
                        detected_type = "PlayStation"; break;
                    default:
                        detected_type = "Xbox"; break;
                }
            }

            const char *prompt_items[] = { "Auto", "Keyboard", "Xbox", "PlayStation", "Joy-Con", "Switch Pro" };
            int prompt_idx = g_settings.button_icons;
            if (prompt_idx < 0 || prompt_idx >= 6) prompt_idx = 0;
            ImGui::SetNextItemWidth(220);
            if (ImGui::Combo("Controller Prompts", &prompt_idx, prompt_items, 6)) {
                g_settings.button_icons = prompt_idx;
                input_bump_glyph_gen();
                settings_save();
            }
            ImGui::SameLine(0, 12);
            ImGui::TextColored(PaperColors::PaperTeal, "Detected: %s", detected_type);

            const char *layout_items[] = { "Auto", "Nintendo", "Xbox" };
            int layout_vals[] = { BUTTON_LAYOUT_AUTO, BUTTON_LAYOUT_NINTENDO, BUTTON_LAYOUT_XBOX };
            int layout_idx = 0;
            for (int i = 0; i < 3; i++) {
                if (g_settings.button_layout == layout_vals[i]) { layout_idx = i; break; }
            }
            ImGui::SetNextItemWidth(220);
            if (ImGui::Combo("Gamepad Button Layout", &layout_idx, layout_items, 3)) {
                g_settings.button_layout = layout_vals[layout_idx];
                input_bump_glyph_gen();
                settings_save();
            }

            ImGui::Spacing();
            ImGui::Separator();
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("Keyboard Bindings");
            if (fonts.bold) ImGui::PopFont();
            ImGui::Spacing();

            if (ImGui::BeginTable("##KeyRemap", 2, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, -44.0f))) {
                ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthFixed, 220.0f);
                ImGui::TableHeadersRow();

                for (int a = 0; a < KA_COUNT; a++) {
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::AlignTextToFramePadding();
                    ImGui::Text("%s", settings_key_action_label(a));
                    ImGui::TableSetColumnIndex(1);
                    ImGui::PushID(a);
                    if (rebinding_action == a) {
                        ImGui::PushStyleColor(ImGuiCol_Button, PaperColors::PaperTeal);
                        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                        ImGui::Button("Press any key... (Esc to cancel)", ImVec2(-1, 0));
                        ImGui::PopStyleColor(2);
                    } else {
                        const char *kname = (g_settings.keybinds[a] > 0)
                            ? SDL_GetScancodeName((SDL_Scancode)g_settings.keybinds[a])
                            : "Unbound";
                        if (ImGui::Button((kname && kname[0]) ? kname : "Unbound", ImVec2(-1, 0))) {
                            rebinding_action = a;
                        }
                    }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
            ImGui::Spacing();
            if (paper_button_auto("Reset Defaults")) {
                settings_default_keybinds(g_settings.keybinds);
                input_bump_glyph_gen();
                settings_save();
                rebinding_action = -1;
            }
            ImGui::EndChild();

        } else if (active_tab == 4) {
            // GAME FILES TAB
            ImGui::BeginChild("##FilesCard", ImVec2(0, 0), true);
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("Game Files & Paths");
            if (fonts.bold) ImGui::PopFont();
            ImGui::Separator();

            ImGui::TextColored(PaperColors::MutedInk, "Extracted Folder:");
            ImGui::TextWrapped("%s", game_root.c_str());
            if (paper_button_auto("Select Extracted Folder...")) {
                SDL_ShowOpenFolderDialog(on_folder_picked, &game_picker, win, game_root.c_str(), false);
            }

            ImGui::Spacing();
            char save_dir_buf[512];
            save_editor_resolve_dir(save_dir_buf, sizeof(save_dir_buf));
            ImGui::TextColored(PaperColors::MutedInk, "Save Folder:");
            ImGui::TextWrapped("%s", save_dir_buf);
            if (paper_button_auto("Select Save Folder...")) {
                SDL_ShowOpenFolderDialog(on_folder_picked, &save_picker, win, save_dir_buf, false);
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::Text("  [%s] %s", has_exefs ? "OK" : "MISSING", exefs_main.c_str());
            ImGui::Text("  [%s] %s/", has_romfs ? "OK" : "MISSING", romfs_dir.c_str());
            ImGui::Text("  [%s] %s", has_layout ? "OK" : "MISSING", layout_path.c_str());
            ImGui::Text("  [%s] %s",
                        pcgame_current ? "OK" : (has_pcgame ? "OUTDATED - REBUILD REQUIRED" : "MISSING"),
                        PCGAME_NAME);

            ImGui::Spacing();
            ImGui::Separator();
            if (fonts.bold) ImGui::PushFont(fonts.bold);
            ImGui::Text("In-Launcher Code Generation & Build");
            if (fonts.bold) ImGui::PopFont();

            if (build_running) ImGui::BeginDisabled();
            if (paper_button_auto("Generate & Build Game Code")) {
                build_state.start(game_root);
            }
            if (build_running) ImGui::EndDisabled();

            if (build_running) {
                ImGui::SameLine(0, 10);
                if (paper_button_auto("Cancel Build")) {
                    std::lock_guard<std::mutex> lk(build_state.mtx);
                    build_state.cancel_requested = true;
                }
            }

            if (show_build_progress) {
                ImGui::Spacing();
                paper_progress_panel(progress_label, build_snap.progress.detail,
                                     build_snap.progress.overall, progress_accent, progress_active);
            }

            ImGui::Spacing();
            ImGui::BeginChild("##BuildLog", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
            if (fonts.mono) ImGui::PushFont(fonts.mono);
            {
                std::lock_guard<std::mutex> lk(build_state.mtx);
                for (const auto &line : build_state.lines) {
                    ImGui::TextUnformatted(line.c_str());
                }
                if (build_state.running) {
                    ImGui::SetScrollHereY(1.0f);
                }
            }
            if (fonts.mono) ImGui::PopFont();
            ImGui::EndChild();

            ImGui::EndChild();
        }

        if (gps) SDL_free(gps);

        ImGui::EndChild();
        ImGui::End();

        ImGui::Render();

        vkWaitForFences(vk.device, 1, &vk.in_flight[vk.frame_idx], VK_TRUE, UINT64_MAX);
        uint32_t img_idx = 0;
        VkResult acq = vkAcquireNextImageKHR(
            vk.device, vk.swapchain, UINT64_MAX,
            vk.img_avail[vk.frame_idx], VK_NULL_HANDLE, &img_idx);
        if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
            vk.need_rebuild = true;
            continue;
        }
        vkResetFences(vk.device, 1, &vk.in_flight[vk.frame_idx]);

        VkCommandBuffer cmd = vk.cmds[vk.frame_idx];
        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo cbbi{};
        cbbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        cbbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &cbbi);

        VkClearValue clear{};
        clear.color = {{0.980f, 0.965f, 0.925f, 1.0f}};
        VkRenderPassBeginInfo rpbi{};
        rpbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpbi.renderPass = vk.render_pass;
        rpbi.framebuffer = vk.framebuffers[img_idx];
        rpbi.renderArea.extent = vk.extent;
        rpbi.clearValueCount = 1;
        rpbi.pClearValues = &clear;
        vkCmdBeginRenderPass(cmd, &rpbi, VK_SUBPASS_CONTENTS_INLINE);

        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), cmd);

        vkCmdEndRenderPass(cmd);
        vkEndCommandBuffer(cmd);

        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &vk.img_avail[vk.frame_idx];
        si.pWaitDstStageMask = &wait_stage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &vk.render_done[vk.frame_idx];
        vkQueueSubmit(vk.queue, 1, &si, vk.in_flight[vk.frame_idx]);

        VkPresentInfoKHR pi{};
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &vk.render_done[vk.frame_idx];
        pi.swapchainCount = 1;
        pi.pSwapchains = &vk.swapchain;
        pi.pImageIndices = &img_idx;
        VkResult pres = vkQueuePresentKHR(vk.queue, &pi);
        if (pres == VK_ERROR_OUT_OF_DATE_KHR || pres == VK_SUBOPTIMAL_KHR) {
            vk.need_rebuild = true;
        }
        vk.frame_idx = (vk.frame_idx + 1) % LauncherVk::MAX_FRAMES;
    }

    vkDeviceWaitIdle(vk.device);
    ImGui_ImplVulkan_Shutdown();
    ImGui::DestroyContext();
    shutdown_vk(vk);
    SDL_DestroyWindow(win);
    SDL_Quit();

    if (out_game_dir && out_game_dir_cap > 0) {
        snprintf(out_game_dir, out_game_dir_cap, "%s", game_root.c_str());
    }
    return result;
}
