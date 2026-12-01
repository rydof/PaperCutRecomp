#include "ui/launcher.h"
#include "ui/paper_theme.h"

extern "C" {
#include "compat/settings.h"
#include "compat/window_size.h"
#include "services/audio.h"
}

#include "imgui.h"
#include "imgui_impl_vulkan.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>

namespace {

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

    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_B8G8R8A8_UNORM;
    VkExtent2D extent = {980, 640};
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

} // namespace

LauncherAction launcher_run(const char *root_dir) {
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        return LAUNCHER_PLAY;
    }

    SDL_Window *win = SDL_CreateWindow(
        "PaperCut Launcher",
        980, 640,
        SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    if (!win) {
        SDL_Quit();
        return LAUNCHER_PLAY;
    }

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
    FolderPickerState picker;
    int active_tab = 0;
    const char *tab_names[4] = { "Play", "Display & Audio", "Co-op & Controls", "Game Files" };

    LauncherAction result = LAUNCHER_QUIT;
    bool running = true;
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
                if (down && !io.WantTextInput) {
                    if (ev.key.key == SDLK_ESCAPE) {
                        result = LAUNCHER_QUIT;
                        running = false;
                    } else if (ev.key.key == SDLK_LEFT && (ev.key.mod & SDL_KMOD_CTRL)) {
                        active_tab = (active_tab + 3) % 4;
                    } else if (ev.key.key == SDLK_RIGHT && (ev.key.mod & SDL_KMOD_CTRL)) {
                        active_tab = (active_tab + 1) % 4;
                    } else if (ev.key.key == SDLK_RETURN && active_tab == 0 && !ImGui::IsAnyItemActive()) {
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

        if (picker.updated) {
            game_root = picker.chosen;
            picker.updated = false;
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

        // Top Notebook Tab Strip
        ImGui::SetCursorPos(ImVec2(24, 16));
        ImGui::BeginGroup();
        for (int i = 0; i < 4; i++) {
            if (i > 0) ImGui::SameLine(0, 10);
            bool sel = (active_tab == i);
            ImGui::PushStyleColor(ImGuiCol_Button, sel ? PaperColors::SnipCoral : PaperColors::CardSurface);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, sel ? PaperColors::SnipCoral : PaperColors::HoverCream);
            ImGui::PushStyleColor(ImGuiCol_Text, sel ? ImVec4(1, 1, 1, 1) : PaperColors::InkText);
            if (ImGui::Button(tab_names[i], ImVec2(148, 36))) {
                active_tab = i;
            }
            ImGui::PopStyleColor(3);
        }
        ImGui::SameLine(0, 24);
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
        bool has_pcgame = file_exists("build/pcgame.so");
        bool files_ok = has_exefs && has_romfs && has_pcgame;

        int gp_count = 0;
        SDL_JoystickID *gps = SDL_GetGamepads(&gp_count);

        if (active_tab == 0) {
            // PLAY TAB
            ImVec2 cp0 = ImGui::GetCursorScreenPos();
            ImVec2 cp1 = ImVec2(cp0.x + ImGui::GetContentRegionAvail().x, cp0.y + 150);
            draw_cutout_card_frame(ImGui::GetWindowDrawList(), cp0, cp1, ImGui::GetColorU32(PaperColors::SnipCoral));

            paper_draw_cutout_chars(ImGui::GetWindowDrawList(), ImVec2(cp0.x + 88, cp0.y + 75), 42.0f);

            ImGui::SetCursorPos(ImVec2(180, 24));
            ImGui::BeginGroup();
            ImGui::PushStyleColor(ImGuiCol_Text, PaperColors::InkText);
            ImGui::Text("PaperCut Launcher");
            ImGui::PopStyleColor();
            ImGui::PushStyleColor(ImGuiCol_Text, PaperColors::MutedInk);
            ImGui::Text("Snipperclips - Cut it out, together! (Recompiled)");
            ImGui::PopStyleColor();
            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Button, PaperColors::SnipCoral);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.95f, 0.43f, 0.39f, 1.0f));
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            if (ImGui::Button("Cut & Play!", ImVec2(210, 48))) {
                result = LAUNCHER_PLAY;
                running = false;
            }
            ImGui::PopStyleColor(3);
            ImGui::EndGroup();

            ImGui::SetCursorPos(ImVec2(0, 168));
            float col_w = (ImGui::GetContentRegionAvail().x - 16) * 0.5f;

            // Summary Card 1: Game Files & Players
            ImGui::BeginChild("##HomeLeft", ImVec2(col_w, 220), true);
            ImGui::Text("Game Files: %s", files_ok ? "Ready" : "Missing items");
            ImGui::TextColored(PaperColors::MutedInk, "Root: %s", game_root.c_str());
            ImGui::Separator();
            ImGui::Text("Connected Players (P1-P4):");
            for (int p = 0; p < 4; p++) {
                if (p == 0 && gp_count == 0) {
                    ImGui::Text("  P1: Keyboard");
                } else if (p < gp_count) {
                    const char *name = SDL_GetGamepadNameForID(gps[p]);
                    ImGui::Text("  P%d: %s", p + 1, name ? name : "Controller");
                } else {
                    ImGui::TextColored(PaperColors::MutedInk, "  P%d: Not connected", p + 1);
                }
            }
            ImGui::EndChild();

            ImGui::SameLine(0, 16);

            // Summary Card 2: Quick Display & Audio Switcher
            ImGui::BeginChild("##HomeRight", ImVec2(col_w, 220), true);
            ImGui::Text("Quick Display & Audio");
            ImGui::Separator();
            int disp_mode = !g_settings.fullscreen ? 0 : (g_settings.fullscreen_mode == FSMODE_EXCLUSIVE ? 2 : 1);
            const char *disp_modes[] = { "Windowed", "Windowed Borderless", "Exclusive Fullscreen" };
            if (ImGui::Combo("Display Mode", &disp_mode, disp_modes, 3)) {
                if (disp_mode == 0) {
                    g_settings.fullscreen = false;
                } else {
                    g_settings.fullscreen = true;
                    g_settings.fullscreen_mode = (disp_mode == 2) ? FSMODE_EXCLUSIVE : FSMODE_BORDERLESS;
                }
                settings_save();
            }

            char audio_names[16][128];
            int acount = audio_devices_list(audio_names, 16);
            const char *cur_audio = audio_device_get();
            const char *preview = (cur_audio && cur_audio[0]) ? cur_audio : "System Default";
            if (ImGui::BeginCombo("Audio Device", preview)) {
                if (ImGui::Selectable("System Default", !cur_audio || !cur_audio[0])) {
                    audio_device_set("");
                    g_settings.audio_device[0] = '\0';
                    settings_save();
                }
                for (int i = 0; i < acount; i++) {
                    bool is_sel = cur_audio && strcmp(cur_audio, audio_names[i]) == 0;
                    if (ImGui::Selectable(audio_names[i], is_sel)) {
                        audio_device_set(audio_names[i]);
                        snprintf(g_settings.audio_device, sizeof(g_settings.audio_device), "%s", audio_names[i]);
                        settings_save();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::TextColored(PaperColors::MutedInk, "Resolution: %dx%d",
                               g_settings.window_w > 0 ? g_settings.window_w : 1280,
                               g_settings.window_h > 0 ? g_settings.window_h : 720);
            ImGui::EndChild();
        } else if (active_tab == 1) {
            // DISPLAY & AUDIO TAB
            ImGui::BeginChild("##DispAudioCard", ImVec2(0, 0), true);
            ImGui::Text("Display Settings");
            ImGui::Separator();

            int disp_mode = !g_settings.fullscreen ? 0 : (g_settings.fullscreen_mode == FSMODE_EXCLUSIVE ? 2 : 1);
            const char *disp_modes[] = { "Windowed", "Windowed Borderless", "Exclusive Fullscreen" };
            if (ImGui::Combo("Display Mode", &disp_mode, disp_modes, 3)) {
                if (disp_mode == 0) g_settings.fullscreen = false;
                else {
                    g_settings.fullscreen = true;
                    g_settings.fullscreen_mode = (disp_mode == 2) ? FSMODE_EXCLUSIVE : FSMODE_BORDERLESS;
                }
                settings_save();
            }

            WinSize sizes[WINSIZE_MAX];
            int scount = winsize_list(sizes, g_settings.fullscreen);
            WinSize eff = winsize_effective(g_settings.fullscreen);
            char res_buf[64];
            winsize_name(eff, nullptr, res_buf, sizeof(res_buf));
            if (ImGui::BeginCombo("Resolution", res_buf)) {
                for (int i = 0; i < scount; i++) {
                    char item[64];
                    winsize_name(sizes[i], nullptr, item, sizeof(item));
                    bool sel = (sizes[i].w == eff.w && sizes[i].h == eff.h);
                    if (ImGui::Selectable(item, sel)) {
                        g_settings.window_w = sizes[i].w;
                        g_settings.window_h = sizes[i].h;
                        settings_save();
                    }
                }
                ImGui::EndCombo();
            }

            WinDisplay disps[WINDISPLAY_MAX];
            int dcount = windisplay_list(disps);
            int dtarget = windisplay_target();
            char dpreview[96] = "Automatic";
            if (dtarget > 0 && dtarget <= dcount) {
                windisplay_name(&disps[dtarget - 1], dtarget, "primary", dpreview, sizeof(dpreview));
            }
            if (ImGui::BeginCombo("Output Monitor", dpreview)) {
                if (ImGui::Selectable("Automatic", dtarget == 0)) {
                    windisplay_set(0);
                    settings_save();
                }
                for (int i = 0; i < dcount; i++) {
                    char dname[96];
                    windisplay_name(&disps[i], i + 1, "primary", dname, sizeof(dname));
                    if (ImGui::Selectable(dname, dtarget == i + 1)) {
                        windisplay_set(i + 1);
                        settings_save();
                    }
                }
                ImGui::EndCombo();
            }

            const char *vsync_names[] = { "On", "Fast", "Adaptive", "Off" };
            int vs = g_settings.vsync;
            if (vs < 0 || vs >= VSYNC_COUNT) vs = VSYNC_DEFAULT;
            if (ImGui::Combo("VSync", &vs, vsync_names, VSYNC_COUNT)) {
                g_settings.vsync = vs;
                settings_save();
            }

            if (ImGui::Checkbox("Async Shaders", &g_settings.async_shaders)) {
                settings_save();
            }

            ImGui::Spacing();
            ImGui::Text("Audio Settings");
            ImGui::Separator();

            char audio_names[16][128];
            int acount = audio_devices_list(audio_names, 16);
            const char *cur_audio = audio_device_get();
            const char *apreview = (cur_audio && cur_audio[0]) ? cur_audio : "System Default";
            if (ImGui::BeginCombo("Audio Output Device", apreview)) {
                if (ImGui::Selectable("System Default", !cur_audio || !cur_audio[0])) {
                    audio_device_set("");
                    g_settings.audio_device[0] = '\0';
                    settings_save();
                }
                for (int i = 0; i < acount; i++) {
                    bool is_sel = cur_audio && strcmp(cur_audio, audio_names[i]) == 0;
                    if (ImGui::Selectable(audio_names[i], is_sel)) {
                        audio_device_set(audio_names[i]);
                        snprintf(g_settings.audio_device, sizeof(g_settings.audio_device), "%s", audio_names[i]);
                        settings_save();
                    }
                }
                ImGui::EndCombo();
            }

            float vol = audio_volume_get();
            if (ImGui::SliderFloat("Master Volume", &vol, 0.0f, 1.0f, "%.2f")) {
                audio_volume_set(vol);
                g_settings.volume = vol;
                settings_save();
            }
            if (ImGui::Button("Test Sound")) {
                audio_play_test_chime();
            }
            ImGui::EndChild();
        } else if (active_tab == 2) {
            // CO-OP & CONTROLS TAB
            ImGui::BeginChild("##CoopCard", ImVec2(0, 0), true);
            ImGui::Text("1-4 Player Co-op Readiness");
            ImGui::Separator();

            ImVec4 badge_cols[4] = {
                PaperColors::SnipCoral,
                PaperColors::ClipGold,
                PaperColors::PaperTeal,
                ImVec4(0.55f, 0.45f, 0.85f, 1.0f)
            };
            for (int p = 0; p < 4; p++) {
                ImGui::PushStyleColor(ImGuiCol_Button, badge_cols[p]);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                char label[16];
                snprintf(label, sizeof(label), "P%d", p + 1);
                ImGui::Button(label, ImVec2(48, 32));
                ImGui::PopStyleColor(2);
                ImGui::SameLine();
                if (p == 0 && gp_count == 0) {
                    ImGui::Text("Keyboard (Default)");
                } else if (p < gp_count) {
                    const char *name = SDL_GetGamepadNameForID(gps[p]);
                    ImGui::Text("%s", name ? name : "Connected Controller");
                } else {
                    ImGui::TextColored(PaperColors::MutedInk, "Waiting for controller...");
                }
            }

            ImGui::Spacing();
            ImGui::Text("Control Guide");
            ImGui::Separator();
            ImGui::BulletText("Move: Left Stick / WASD / Arrow Keys");
            ImGui::BulletText("Rotate Left / Right: L / R (Q / E)");
            ImGui::BulletText("Snip / Cut: A Button (Space / J)");
            ImGui::BulletText("Reset Shape: Y Button (R)");
            ImGui::BulletText("Crouch / Tiptoe: B / X (Shift / C)");
            ImGui::EndChild();
        } else if (active_tab == 3) {
            // GAME FILES TAB
            ImGui::BeginChild("##FilesCard", ImVec2(0, 0), true);
            ImGui::Text("Game Files & Paths");
            ImGui::Separator();
            ImGui::Text("Extracted Root: %s", game_root.c_str());
            if (ImGui::Button("Change Extracted Folder...")) {
                SDL_ShowOpenFolderDialog(on_folder_picked, &picker, win, game_root.c_str(), false);
            }
            ImGui::Spacing();
            ImGui::Text("  [%s] %s", has_exefs ? "OK" : "MISSING", exefs_main.c_str());
            ImGui::Text("  [%s] %s/", has_romfs ? "OK" : "MISSING", romfs_dir.c_str());
            ImGui::Text("  [%s] build/pcgame.so", has_pcgame ? "OK" : "MISSING");
            if (!files_ok) {
                ImGui::Spacing();
                ImGui::TextColored(PaperColors::SnipCoral,
                    "Some required files are missing. Run `make pcgame` or select your extracted game folder.");
            }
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

    return result;
}
