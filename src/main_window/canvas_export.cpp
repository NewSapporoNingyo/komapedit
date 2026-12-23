/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "kme.h"
#include "app_settings.h"
#include "canvas3D.h"
#include "canvas_export_frame.h"
#include "maploader.h"
#include "offscreen_device.h"
#include "../canvas3d/canvas3d_scene_geometry.h"

#include "imgui_impl_dx11.h"
#include "imgui_internal.h"
#include "implot.h"

#include <windows.h>
#include <d3d10.h>
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <ScreenGrab.h>

#include <sstream>
#include <tuple>

ScopedComApartment::ScopedComApartment()
    : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}

ScopedComApartment::~ScopedComApartment() {
    if (SUCCEEDED(result_)) CoUninitialize();
}

bool ScopedComApartment::ready() const {
    return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE;
}

namespace {

std::string graphics_error(const char* operation, HRESULT hr) {
    std::ostringstream message;
    message << operation << " (HRESULT 0x" << std::hex << static_cast<std::uint32_t>(hr) << ")";
    return message.str();
}

} // namespace

bool create_headless_d3d_device(ID3D11Device*& device, ID3D11DeviceContext*& context,
                                const char*& driver, std::string& error) {
    device = nullptr;
    context = nullptr;
    driver = "hardware";
    D3D_FEATURE_LEVEL feature_level = D3D_FEATURE_LEVEL_11_0;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    const HRESULT hardware = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                              levels, 2, D3D11_SDK_VERSION, &device,
                                              &feature_level, &context);
    if (SUCCEEDED(hardware)) return true;
    driver = "warp";
    const HRESULT warp = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
                                          levels, 2, D3D11_SDK_VERSION, &device,
                                          &feature_level, &context);
    if (SUCCEEDED(warp)) return true;
    error = graphics_error("D3D11CreateDevice failed for hardware", hardware) + ". " +
        graphics_error("D3D11CreateDevice failed for WARP", warp);
    return false;
}

namespace {

using Microsoft::WRL::ComPtr;

bool valid_image_size(ID3D11Device& device, CanvasImageSize size) {
    const int maximum = device.GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0
        ? D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION : D3D10_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    return size.width > 0 && size.width <= maximum && size.height > 0 && size.height <= maximum;
}

ComPtr<ID3D11Texture2D> compose_canvas_image(ID3D11Device& device,
                                            const CanvasImageFrame& frame,
                                            std::string& error) {
    if (!frame.draw || frame.first_index >= frame.end_index) {
        error = "Canvas did not produce a drawable frame";
        return {};
    }

    const ImDrawData& viewport = *frame.viewport->DrawData;
    const ImVec2 scale = viewport.FramebufferScale;
    const ImVec2 pos = viewport.DisplayPos;
    const auto x0 = std::lround((frame.min.x - pos.x) * scale.x);
    const auto y0 = std::lround((frame.min.y - pos.y) * scale.y);
    const auto x1 = std::lround((frame.max.x - pos.x) * scale.x);
    const auto y1 = std::lround((frame.max.y - pos.y) * scale.y);
    const CanvasImageSize size{static_cast<int>(x1 - x0), static_cast<int>(y1 - y0)};
    if (!valid_image_size(device, size)) {
        error = "Canvas size is outside the DirectX 11 texture limits";
        return {};
    }

    ImDrawList draw(ImGui::GetDrawListSharedData());
    draw.VtxBuffer = frame.draw->VtxBuffer;
    draw.IdxBuffer.resize(frame.end_index - frame.first_index);
    std::copy(frame.draw->IdxBuffer.Data + frame.first_index,
              frame.draw->IdxBuffer.Data + frame.end_index, draw.IdxBuffer.Data);
    for (ImDrawCmd cmd : frame.draw->CmdBuffer) {
        if (cmd.UserCallback) continue;
        const auto first = std::max(cmd.IdxOffset, static_cast<unsigned>(frame.first_index));
        const auto end = std::min(cmd.IdxOffset + cmd.ElemCount, static_cast<unsigned>(frame.end_index));
        if (first >= end) continue;
        cmd.IdxOffset = first - static_cast<unsigned>(frame.first_index);
        cmd.ElemCount = end - first;
        draw.CmdBuffer.push_back(cmd);
    }
    ImDrawData data;
    data.Valid = true;
    data.CmdLists.push_back(&draw);
    data.CmdListsCount = 1;
    data.TotalVtxCount = draw.VtxBuffer.Size;
    data.TotalIdxCount = draw.IdxBuffer.Size;
    data.DisplayPos = ImVec2(pos.x + static_cast<float>(x0) / scale.x,
                            pos.y + static_cast<float>(y0) / scale.y);
    data.DisplaySize = ImVec2(static_cast<float>(size.width) / scale.x,
                             static_cast<float>(size.height) / scale.y);
    data.FramebufferScale = scale;
    data.Textures = viewport.Textures;

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(size.width);
    desc.Height = static_cast<UINT>(size.height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> texture;
    HRESULT hr = device.CreateTexture2D(&desc, nullptr, texture.GetAddressOf());
    if (FAILED(hr)) {
        error = graphics_error("Creating the canvas image texture failed", hr);
        return {};
    }
    ComPtr<ID3D11RenderTargetView> target;
    hr = device.CreateRenderTargetView(texture.Get(), nullptr, target.GetAddressOf());
    if (FAILED(hr)) {
        error = graphics_error("Creating the canvas image render target failed", hr);
        return {};
    }

    ComPtr<ID3D11DeviceContext> context;
    device.GetImmediateContext(context.GetAddressOf());
    ComPtr<ID3D11RenderTargetView> previous_target;
    ComPtr<ID3D11DepthStencilView> previous_depth;
    context->OMGetRenderTargets(1, previous_target.GetAddressOf(), previous_depth.GetAddressOf());
    const float background[4] = {0.06f, 0.07f, 0.08f, 1.0f};
    context->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
    context->ClearRenderTargetView(target.Get(), background);
    ImGui_ImplDX11_RenderDrawData(&data);
    context->OMSetRenderTargets(1, previous_target.GetAddressOf(), previous_depth.Get());
    hr = device.GetDeviceRemovedReason();
    if (FAILED(hr)) {
        error = graphics_error("Drawing the canvas image failed", hr);
        return {};
    }
    return texture;
}

bool save_canvas_png(ID3D11Device& device, ID3D11Texture2D& texture,
                     const std::filesystem::path& path, bool overwrite, std::string& error) {
    std::error_code path_error;
    const auto output = std::filesystem::absolute(path, path_error);
    if (path_error || output.filename().empty()) {
        error = "Invalid PNG output path";
        return false;
    }
    GUID id{};
    HRESULT hr = CoCreateGuid(&id);
    if (FAILED(hr)) {
        error = graphics_error("Creating the temporary PNG name failed", hr);
        return false;
    }
    wchar_t name[39]{};
    StringFromGUID2(id, name, static_cast<int>(std::size(name)));
    const auto temporary = output.parent_path() / (std::wstring(name) + L".png.tmp");

    ComPtr<ID3D11DeviceContext> context;
    device.GetImmediateContext(context.GetAddressOf());
    hr = DirectX::SaveWICTextureToFile(context.Get(), &texture, GUID_ContainerFormatPng,
                                      temporary.c_str(), nullptr, nullptr, true);
    if (FAILED(hr)) {
        error = graphics_error("Encoding the canvas PNG failed", hr);
        DeleteFileW(temporary.c_str());
        return false;
    }
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (overwrite ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(temporary.c_str(), output.c_str(), flags)) {
        const DWORD move_error = GetLastError();
        error = "Publishing the canvas PNG failed (Windows error " + std::to_string(move_error) + ")";
        DeleteFileW(temporary.c_str());
        return false;
    }
    return true;
}

bool canvas_window_available(const std::string& title, bool visible) {
    if (!visible) return false;
    const ImGuiWindow* window = ImGui::FindWindowByName(title.c_str());
    return !window || !window->Collapsed;
}

} // namespace

bool write_canvas_image(ID3D11Device& device, const CanvasImageFrame& frame,
                        const std::filesystem::path& path, bool overwrite, std::string& error) {
    auto texture = compose_canvas_image(device, frame, error);
    return texture && save_canvas_png(device, *texture.Get(), path, overwrite, error);
}

CanvasImageContext::CanvasImageContext(ID3D11Device* device)
    : previous_gui_(ImGui::GetCurrentContext()), previous_plot_(ImPlot::GetCurrentContext()),
      gui_(ImGui::CreateContext()), plot_(ImPlot::CreateContext()) {
    ImGui::SetCurrentContext(gui_);
    ImPlot::SetCurrentContext(plot_);
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    if (!load_application_fonts(*io.Fonts, 1.0f)) {
        error_ = "Unable to load the Windows Malgun Gothic font (malgun.ttf)";
        return;
    }
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(context.GetAddressOf());
    backend_ready_ = ImGui_ImplDX11_Init(device, context.Get());
    if (!backend_ready_) error_ = "Unable to initialize the offscreen ImGui DX11 renderer";
}

CanvasImageContext::~CanvasImageContext() {
    if (backend_ready_) ImGui_ImplDX11_Shutdown();
    ImPlot::DestroyContext(plot_);
    ImGui::DestroyContext(gui_);
    ImPlot::SetCurrentContext(previous_plot_);
    ImGui::SetCurrentContext(previous_gui_);
}

struct CanvasImageRenderer::State {
    ScopedComApartment apartment;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    std::unique_ptr<CanvasImageContext> frames;
    std::unique_ptr<App> app;
    std::optional<std::tuple<std::uint64_t, std::uint64_t, std::uint64_t>> document;

    State() {
        const char* driver = nullptr;
        std::string error;
        if (!apartment.ready()) throw std::runtime_error("Cannot initialize COM for PNG export");
        if (!create_headless_d3d_device(*device.GetAddressOf(), *context.GetAddressOf(), driver, error)) {
            throw std::runtime_error(error);
        }
        frames = std::make_unique<CanvasImageContext>(device.Get());
        if (!frames->error().empty()) throw std::runtime_error(frames->error());
        auto settings = load_user_settings();
        settings.edit_mode_enabled = false;
        app = std::make_unique<App>(device.Get(), std::move(settings), 1.0f, false, false);
    }
};

CanvasImageRenderer::CanvasImageRenderer() : state_(std::make_unique<State>()) {}
CanvasImageRenderer::~CanvasImageRenderer() = default;

void CanvasImageRenderer::export_image(const CanvasImageRequest& request, void* handle,
        const std::string& map_path, const std::string& entry_path,
        double unit_distance, std::uint64_t document_generation) {
    App& app = *state_->app;
    struct MapBorrow {
        void*& slot;
        ~MapBorrow() { slot = nullptr; }
    } borrow{app.handle_};
    app.handle_ = handle;

    KvMapSnapshot snapshot{};
    if (handle && !kv_get_map_snapshot(handle, KV_MAP_SNAPSHOT_VERSION, &snapshot, sizeof(snapshot))) {
        throw std::runtime_error(kv_get_last_error());
    }
    const auto stamp = std::make_tuple(document_generation, snapshot.content_revision, snapshot.geometry_revision);
    if (state_->document != stamp) {
        const bool new_map = !state_->document || std::get<0>(*state_->document) != document_generation;
        app.model_ = handle ? hydrate_map_snapshot(snapshot, map_path, 0.0) : MapModel{};
        app.has_model_ = handle != nullptr;
        app.file_path_ = map_path;
        app.unit_distance_ = unit_distance;
        app.dmin_ = app.model_.default_min;
        app.dmax_ = app.model_.default_max;
        app.rebuild_marker_overlay_cache();
        app.reset_plot_axes();
        app.scene_preview_dirty_ = true;
        app.scene_preview_preserve_models_on_rebuild_ = !new_map && app.scene_preview_started_;
        if (new_map) {
            app.reset_marker_visibility();
            app.scene_preview_started_ = false;
            app.scene_preview_canvas_->clear_scene();
            const auto opened = normalized_path_key(entry_path);
            const auto history = std::find_if(app.recent_maps_.begin(), app.recent_maps_.end(),
                [&](const RecentMapEntry& entry) {
                    return normalized_path_key(entry.path) == opened;
                });
            if (history != app.recent_maps_.end()) app.apply_background_history(history->background);
            else app.clear_background_image();
        }
        state_->document = stamp;
    }
    std::string error;
    if (!app.export_canvas_image(request, error)) throw std::runtime_error(error);
}

void App::render_canvas_image_menu() {
    if (!ImGui::BeginMenu(tr("menu.export_image").c_str())) return;
    const bool map_ready = has_model_ && !model_.own.empty() && !load_state_.running;
    const bool plots = map_ready &&
        canvas_window_available(tr("frame.plots") + "###Plots", window_visibility_.show_plots_window);
    const bool scene_window = map_ready && scene_preview_started_ && !scene_preview_dirty_ &&
        canvas_window_available(tr("frame.scene_preview") + "###ScenePreview3D",
                                window_visibility_.show_scene_preview_window);
    const bool scene = scene_window && scene_preview_canvas_->has_scene() &&
        !scene_preview_canvas_->scene_stats().loading;
    const bool model = model_preview_canvas_->has_model() &&
        canvas_window_available(tr("frame.model_preview") + "###ModelPreview3D",
                                window_visibility_.show_model_preview_window);
    const auto item = [&](const char* label, CanvasImageView view, bool enabled, bool& focus) {
        if (ImGui::MenuItem(tr(label).c_str(), nullptr, false, enabled && !canvas_image_view_)) {
            canvas_image_view_ = view;
            canvas_image_waiting_for_dock_ = true;
            focus = true;
        }
    };
    item("canvas.plan", CanvasImageView::Plan, plots, focus_plots_next_);
    item("plot.profile", CanvasImageView::Profile, plots && view_2d_.show_profile_graph, focus_plots_next_);
    item("plot.radius", CanvasImageView::Radius, plots && view_2d_.show_radius_graph, focus_plots_next_);
    item("frame.scene_preview", CanvasImageView::Scene, scene, focus_scene_preview_next_);
    item("frame.model_preview", CanvasImageView::Model, model, focus_model_preview_next_);
    ImGui::EndMenu();
}

int App::begin_canvas_image_capture(CanvasImageView view) const {
    if (canvas_image_view_ != view) return -1;
    const ImGuiWindow* window = ImGui::GetCurrentWindowRead();
    const ImGuiWindow* root = window->RootWindow;
    if (root->DockIsActive && !root->DockTabIsVisible) return -1;
    return window->DrawList->IdxBuffer.Size;
}

void App::end_canvas_image_capture(int first_index, ImVec2 min, ImVec2 max) {
    if (first_index < 0) return;
    const auto* draw = ImGui::GetWindowDrawList();
    canvas_image_frame_ = {draw, ImGui::GetWindowViewport(), min, max, first_index, draw->IdxBuffer.Size};
}

void App::complete_canvas_image_export() {
    if (!canvas_image_view_) return;
    if (!canvas_image_frame_.draw && std::exchange(canvas_image_waiting_for_dock_, false)) {
        wake_main_window();
        return;
    }
    canvas_image_view_.reset();
    std::string error;
    auto texture = compose_canvas_image(*device_, std::exchange(canvas_image_frame_, {}), error);
    if (texture) {
        const auto path = choose_canvas_image_path(error);
        if (!path.empty() && save_canvas_png(*device_, *texture.Get(), path, true, error)) {
            set_program_status("status.canvas_image_saved");
        }
    }
    if (!error.empty()) {
        set_program_status("status.canvas_image_failed");
        KME_ADD_LOG(LogSeverity::Error, "Canvas image export: " + error);
    }
}

bool App::export_canvas_image(const CanvasImageRequest& request, std::string& error) {
    error.clear();
    canvas_image_frame_ = {};
    if (request.output_path.empty() || !valid_image_size(*device_, request.size)) {
        error = "A PNG path and positive dimensions within the DirectX 11 texture limits are required";
        return false;
    }
    const auto* model = std::get_if<ModelImageView>(&request.view);
    if (!model && (!has_model_ || model_.own.empty())) {
        error = "Canvas image export requires a loaded map with own-track geometry";
        return false;
    }

    const ImVec2 size(static_cast<float>(request.size.width), static_cast<float>(request.size.height));
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = size;
    io.DisplayFramebufferScale = ImVec2(1, 1);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1, 1));
    ImGui::Begin("##CanvasImage", nullptr, ImGuiWindowFlags_NoDecoration |
                 ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
    constexpr double radians_per_degree = 0.01745329251994329577;

    if (const auto* plan = std::get_if<PlanImageView>(&request.view)) {
        if (std::isfinite(plan->mileage_m) && plan->pixels_per_m >= 0.001 && plan->pixels_per_m <= 10000.0) {
            plan_view_.rotation = 0.0;
            plan_view_.scale = plan->pixels_per_m;
            center_plan_at_distance(plan->mileage_m);
            canvas_image_view_ = CanvasImageView::Plan;
            render_plan_canvas(size, true);
        } else {
            error = "Plan export requires a finite mileage and a scale from 0.001 to 10000 px/m";
        }
    } else if (const auto* chart = std::get_if<ChartImageView>(&request.view)) {
        const double left = chart->mileage_m - chart->span_m * 0.5;
        const double right = chart->mileage_m + chart->span_m * 0.5;
        if (std::isfinite(left) && std::isfinite(right) && left < right) {
            const ProfileData& profile = current_profile_data();
            if (chart->chart == CanvasImageChart::Profile) {
                canvas_image_view_ = CanvasImageView::Profile;
                render_profile_plot(profile, size, chart);
            } else {
                canvas_image_view_ = CanvasImageView::Radius;
                render_radius_plot(profile, size, chart);
            }
        } else {
            error = "Chart export requires a finite mileage and a positive visible span";
        }
    } else if (const auto* scene = std::get_if<SceneImageView>(&request.view)) {
        if (std::isfinite(scene->mileage_m) &&
            scene->vertical_fov_degrees > 0.0 && scene->vertical_fov_degrees < 180.0) {
            scene_preview_started_ = true;
            if (scene_preview_dirty_) {
                rebuild_scene_preview(scene_preview_preserve_models_on_rebuild_, false);
            }
            if (scene_preview_dirty_) {
                error = "Preparing the 3D scene for export failed";
            } else {
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(120);
                while (scene_preview_canvas_->scene_stats().loading &&
                       std::chrono::steady_clock::now() < deadline) {
                    scene_preview_canvas_->process_scene_loading();
                    std::this_thread::sleep_for(std::chrono::milliseconds(5));
                }
                if (scene_preview_canvas_->scene_stats().loading) {
                    error = "Timed out waiting for the 3D scene models";
                } else if (!scene_preview_canvas_->jump_scene_camera_to_distance(scene->mileage_m)) {
                    error = "Positioning the 3D scene camera failed";
                } else {
                    const int first = ImGui::GetWindowDrawList()->IdxBuffer.Size;
                    const float fov = static_cast<float>(scene->vertical_fov_degrees * radians_per_degree);
                    if (scene_preview_canvas_->render_scene_image(size, fov, scene_preview_ui_text(), error)) {
                        end_canvas_image_capture(first, ImVec2(0, 0), size);
                    }
                }
            }
        } else {
            error = "Scene export requires a finite mileage and a vertical field of view between 0 and 180 degrees";
        }
    } else {
        const auto* path = std::get_if<std::filesystem::path>(&model->model);
        std::string resolved;
        if (path) {
            resolved = path->u8string();
        } else {
            const auto key = canvas3d_detail::scene_model_key(std::get<std::string>(model->model));
            const auto row = std::find_if(model_.structure_models.rbegin(), model_.structure_models.rend(),
                                          [&](const TableRow& item) {
                return canvas3d_detail::scene_model_key(table_cell(item, "structureKey")) == key;
            });
            if (row != model_.structure_models.rend()) resolved = table_cell(*row, "resolvedFilePath");
        }
        if (resolved.empty()) {
            error = "Model export requires a model path or a resolvable structure key";
        } else if (!std::isfinite(model->yaw_degrees) ||
                   !(model->pitch_degrees >= -89.0 && model->pitch_degrees <= 89.0) ||
                   !(model->distance_factor >= 0.25 && model->distance_factor <= 40.0)) {
            error = "Model export requires a finite yaw, pitch from -89 to 89 degrees and distance factor from 0.25 to 40";
        } else if (resolved == model_preview_canvas_->model_path() ||
                   model_preview_canvas_->load_model(resolved, error)) {
            for (std::string& warning : model_preview_canvas_->drain_model_load_warnings()) {
                add_forwarded_log(std::move(warning));
            }
            const int first = ImGui::GetWindowDrawList()->IdxBuffer.Size;
            const float yaw = static_cast<float>(std::remainder(model->yaw_degrees, 360.0) * radians_per_degree);
            const float pitch = static_cast<float>(model->pitch_degrees * radians_per_degree);
            if (model_preview_canvas_->render_model_image(size, yaw, pitch, static_cast<float>(model->distance_factor),
                                                          model_preview_show_reference_grid_, error)) {
                end_canvas_image_capture(first, ImVec2(0, 0), size);
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::Render();
    canvas_image_view_.reset();
    if (!error.empty()) {
        canvas_image_frame_ = {};
        return false;
    }
    return write_canvas_image(*device_, std::exchange(canvas_image_frame_, {}),
                              request.output_path, request.overwrite, error);
}
