#define SDL_MAIN_USE_CALLBACKS 1
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_wgpu.h>
#include <webgpu/webgpu.h>

#include <cstdint>

#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_wgpu.h"

struct AppState
{
    SDL_Window *window = nullptr;
    WGPUInstance instance = nullptr;
    WGPUSurface surface = nullptr;
    WGPUAdapter adapter = nullptr;
    WGPUDevice device = nullptr;
    WGPUQueue queue = nullptr;
    WGPUTextureFormat surface_format = WGPUTextureFormat_Undefined;

    uint32_t width = 0;
    uint32_t height = 0;
    bool surface_configured = false;
    bool ready = false;
    bool failed = false;

    bool imgui_context_created = false;
    bool imgui_sdl3_initialized = false;
    bool imgui_wgpu_initialized = false;

    bool show_demo_window = true;
    ImVec4 clear_color = ImVec4(0.20f, 0.30f, 0.35f, 1.00f);
    int click_counter = 0;
};

static void configure_surface(AppState *state, uint32_t width, uint32_t height)
{
    if (!state || !state->device || !state->surface ||
        state->surface_format == WGPUTextureFormat_Undefined ||
        width == 0 || height == 0)
    {
        return;
    }

    WGPUSurfaceConfiguration config {};
    config.device = state->device;
    config.format = state->surface_format;
    config.usage = WGPUTextureUsage_RenderAttachment;
    config.width = width;
    config.height = height;
    config.presentMode = WGPUPresentMode_Fifo;
    config.alphaMode = WGPUCompositeAlphaMode_Auto;

    wgpuSurfaceConfigure(state->surface, &config);
    state->width = width;
    state->height = height;
    state->surface_configured = true;
}

static bool init_imgui(AppState *state)
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    state->imgui_context_created = true;

    ImGuiIO &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.IniFilename = nullptr; // Avoid writing imgui.ini in the browser

    // Apply High-DPI display scale
    float scale = SDL_GetDisplayContentScale(SDL_GetDisplayForWindow(state->window));
    if (scale > 1.0f)
    {
        ImGui::GetStyle().ScaleAllSizes(scale);
        io.FontGlobalScale = scale;
    }

    ImGui::StyleColorsDark();

    if (!ImGui_ImplSDL3_InitForOther(state->window))
    {
        SDL_Log("Failed to initialize ImGui SDL3 backend");
        return false;
    }
    state->imgui_sdl3_initialized = true;

    ImGui_ImplWGPU_InitInfo init_info {};
    init_info.Device = state->device;
    init_info.NumFramesInFlight = 3;
    init_info.RenderTargetFormat = state->surface_format;
    init_info.DepthStencilFormat = WGPUTextureFormat_Undefined;

    if (!ImGui_ImplWGPU_Init(&init_info))
    {
        SDL_Log("Failed to initialize ImGui WebGPU backend");
        return false;
    }
    state->imgui_wgpu_initialized = true;

    return true;
}

static void on_uncaptured_error(WGPUDevice const * /*device*/,
                                WGPUErrorType type,
                                WGPUStringView message,
                                void * /*userdata1*/,
                                void * /*userdata2*/)
{
    SDL_Log("WebGPU uncaptured error (%d): %.*s",
            static_cast<int>(type),
            static_cast<int>(message.length),
            message.data ? message.data : "");
}

static void on_device_lost(WGPUDevice const * /*device*/,
                           WGPUDeviceLostReason reason,
                           WGPUStringView message,
                           void * /*userdata1*/,
                           void * /*userdata2*/)
{
    SDL_Log("WebGPU device lost (%d): %.*s",
            static_cast<int>(reason),
            static_cast<int>(message.length),
            message.data ? message.data : "");
}

static void on_device_request_ended(WGPURequestDeviceStatus status,
                                    WGPUDevice device,
                                    WGPUStringView message,
                                    void *userdata1,
                                    void * /*userdata2*/)
{
    auto *state = static_cast<AppState *>(userdata1);
    if (status != WGPURequestDeviceStatus_Success || !device)
    {
        SDL_Log("Failed to acquire WebGPU device (%d): %.*s",
                static_cast<int>(status),
                static_cast<int>(message.length),
                message.data ? message.data : "");
        state->failed = true;
        return;
    }

    state->device = device;
    state->queue = wgpuDeviceGetQueue(state->device);

    WGPUSurfaceCapabilities caps {};
    WGPUStatus caps_status = wgpuSurfaceGetCapabilities(state->surface, state->adapter, &caps);
    if (caps_status != WGPUStatus_Success || caps.formatCount == 0)
    {
        SDL_Log("Failed to query WebGPU surface capabilities");
        if (caps_status == WGPUStatus_Success)
        {
            wgpuSurfaceCapabilitiesFreeMembers(caps);
        }
        state->failed = true;
        return;
    }

    state->surface_format = caps.formats[0];
    wgpuSurfaceCapabilitiesFreeMembers(caps);

    int display_w = 0;
    int display_h = 0;
    SDL_GetWindowSizeInPixels(state->window, &display_w, &display_h);
    if (display_w > 0 && display_h > 0)
    {
        configure_surface(state,
                          static_cast<uint32_t>(display_w),
                          static_cast<uint32_t>(display_h));
    }

    if (!init_imgui(state))
    {
        state->failed = true;
        return;
    }

    state->ready = true;
}

static void on_adapter_request_ended(WGPURequestAdapterStatus status,
                                     WGPUAdapter adapter,
                                     WGPUStringView message,
                                     void *userdata1,
                                     void * /*userdata2*/)
{
    auto *state = static_cast<AppState *>(userdata1);
    if (status != WGPURequestAdapterStatus_Success || !adapter)
    {
        SDL_Log("Failed to acquire WebGPU adapter (%d): %.*s",
                static_cast<int>(status),
                static_cast<int>(message.length),
                message.data ? message.data : "");
        state->failed = true;
        return;
    }

    state->adapter = adapter;

    WGPUDeviceDescriptor device_desc {};
    device_desc.label = {"ImGui Device", WGPU_STRLEN};
    device_desc.uncapturedErrorCallbackInfo.callback = on_uncaptured_error;
    device_desc.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
    device_desc.deviceLostCallbackInfo.callback = on_device_lost;

    WGPURequestDeviceCallbackInfo device_cb_info {};
    device_cb_info.mode = WGPUCallbackMode_AllowSpontaneous;
    device_cb_info.callback = on_device_request_ended;
    device_cb_info.userdata1 = state;

    wgpuAdapterRequestDevice(state->adapter, &device_desc, device_cb_info);
}

SDL_AppResult SDL_AppInit(void **appstate, int /*argc*/, char * /*argv*/[])
{
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        SDL_Log("Failed to initialize SDL: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    auto *state = new AppState {};
    *appstate = state;

    SDL_WindowFlags window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    state->window = SDL_CreateWindow("Dear ImGui SDL3 WebGPU (Wasm)", 1280, 720, window_flags);
    if (!state->window)
    {
        SDL_Log("Failed to create SDL window: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    WGPUInstanceDescriptor instance_desc {};
    state->instance = wgpuCreateInstance(&instance_desc);
    if (!state->instance)
    {
        SDL_Log("Failed to create WebGPU instance");
        return SDL_APP_FAILURE;
    }

    if (!SDL_WGPU_CreateSurface(state->window, state->instance, &state->surface))
    {
        SDL_Log("Failed to create WebGPU surface: %s", SDL_GetError());
        return SDL_APP_FAILURE;
    }

    WGPURequestAdapterOptions adapter_opts {};
    adapter_opts.compatibleSurface = state->surface;

    WGPURequestAdapterCallbackInfo adapter_cb_info {};
    adapter_cb_info.mode = WGPUCallbackMode_AllowSpontaneous;
    adapter_cb_info.callback = on_adapter_request_ended;
    adapter_cb_info.userdata1 = state;

    wgpuInstanceRequestAdapter(state->instance, &adapter_opts, adapter_cb_info);

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppEvent(void *appstate, SDL_Event *event)
{
    auto *state = static_cast<AppState *>(appstate);

    if (state && state->imgui_sdl3_initialized)
    {
        ImGui_ImplSDL3_ProcessEvent(event);
    }

    if (event->type == SDL_EVENT_QUIT)
    {
        return SDL_APP_SUCCESS;
    }

    if (event->type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
    {
        int new_w = event->window.data1;
        int new_h = event->window.data2;
        if (state && state->ready && new_w > 0 && new_h > 0)
        {
            configure_surface(state,
                              static_cast<uint32_t>(new_w),
                              static_cast<uint32_t>(new_h));
        }
    }

    return SDL_APP_CONTINUE;
}

SDL_AppResult SDL_AppIterate(void *appstate)
{
    auto *state = static_cast<AppState *>(appstate);
    if (!state)
    {
        return SDL_APP_FAILURE;
    }

    if (state->instance)
    {
        wgpuInstanceProcessEvents(state->instance);
    }

    if (state->failed)
    {
        return SDL_APP_FAILURE;
    }

    if (!state->ready || !state->surface_configured)
    {
        return SDL_APP_CONTINUE;
    }

    ImGuiIO &io = ImGui::GetIO();

    ImGui_ImplWGPU_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();

    if (state->show_demo_window)
    {
        ImGui::ShowDemoWindow(&state->show_demo_window);
    }

    ImGui::Begin("Dear ImGui with SDL3 & WebGPU");
    ImGui::Text("Average: %.3f ms/frame (%.1f FPS)",
                io.Framerate > 0.0f ? (1000.0f / io.Framerate) : 0.0f,
                io.Framerate);
    ImGui::Separator();

    ImGui::Checkbox("Show ImGui Demo Window", &state->show_demo_window);

    if (ImGui::Button("Click Me!", ImVec2(140.0f, 36.0f)))
    {
        state->click_counter++;
    }
    ImGui::SameLine();
    ImGui::Text("Clicks: %d", state->click_counter);

    ImGui::Separator();
    ImGui::ColorEdit3("Background Color", &state->clear_color.x);
    ImGui::End();

    ImGui::Render();

    WGPUSurfaceTexture surface_texture {};
    wgpuSurfaceGetCurrentTexture(state->surface, &surface_texture);
    if (surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
        surface_texture.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal)
    {
        if (surface_texture.texture)
        {
            wgpuTextureRelease(surface_texture.texture);
        }
        if (surface_texture.status == WGPUSurfaceGetCurrentTextureStatus_Outdated ||
            surface_texture.status == WGPUSurfaceGetCurrentTextureStatus_Lost)
        {
            configure_surface(state, state->width, state->height);
        }
        return SDL_APP_CONTINUE;
    }

    if (!surface_texture.texture)
    {
        return SDL_APP_CONTINUE;
    }

    WGPUTextureView target_view = wgpuTextureCreateView(surface_texture.texture, nullptr);
    if (!target_view)
    {
        wgpuTextureRelease(surface_texture.texture);
        return SDL_APP_CONTINUE;
    }

    WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(state->device, nullptr);

    WGPURenderPassColorAttachment color_attachment {};
    color_attachment.view = target_view;
    color_attachment.depthSlice = WGPU_DEPTH_SLICE_UNDEFINED;
    color_attachment.loadOp = WGPULoadOp_Clear;
    color_attachment.storeOp = WGPUStoreOp_Store;
    color_attachment.clearValue = {
        state->clear_color.x * state->clear_color.w,
        state->clear_color.y * state->clear_color.w,
        state->clear_color.z * state->clear_color.w,
        state->clear_color.w};

    WGPURenderPassDescriptor pass_desc {};
    pass_desc.colorAttachmentCount = 1;
    pass_desc.colorAttachments = &color_attachment;

    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &pass_desc);
    ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), pass);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);

    WGPUCommandBuffer command = wgpuCommandEncoderFinish(encoder, nullptr);
    wgpuQueueSubmit(state->queue, 1, &command);

    wgpuCommandBufferRelease(command);
    wgpuCommandEncoderRelease(encoder);
    wgpuTextureViewRelease(target_view);
    wgpuTextureRelease(surface_texture.texture);

#ifndef __EMSCRIPTEN__
    wgpuSurfacePresent(state->surface);
#endif

    return SDL_APP_CONTINUE;
}

void SDL_AppQuit(void *appstate, SDL_AppResult /*result*/)
{
    auto *state = static_cast<AppState *>(appstate);
    if (!state)
    {
        return;
    }

    if (state->imgui_wgpu_initialized)
    {
        ImGui_ImplWGPU_Shutdown();
    }
    if (state->imgui_sdl3_initialized)
    {
        ImGui_ImplSDL3_Shutdown();
    }
    if (state->imgui_context_created)
    {
        ImGui::DestroyContext();
    }
    if (state->queue)
    {
        wgpuQueueRelease(state->queue);
    }
    if (state->device)
    {
        wgpuDeviceRelease(state->device);
    }
    if (state->adapter)
    {
        wgpuAdapterRelease(state->adapter);
    }
    if (state->surface)
    {
        SDL_WGPU_DestroySurface(state->surface);
    }
    if (state->instance)
    {
        wgpuInstanceRelease(state->instance);
    }
    if (state->window)
    {
        SDL_DestroyWindow(state->window);
    }

    delete state;
}
