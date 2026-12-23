/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#include "canvas3D.h"
#include "canvas_export_frame.h"
#include "debug_headless.h"
#include "kme.h"
#include "imgui_impl_dx11.h"

#include <windows.h>
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <fstream>
#include <iostream>

namespace {

using Microsoft::WRL::ComPtr;

std::optional<std::uint64_t> inspect_png(IWICImagingFactory& factory,
                                        const CanvasImageRequest& request,
                                        bool compare_scene_content = false) {
    ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(factory.CreateDecoderFromFilename(request.output_path.c_str(), nullptr, GENERIC_READ,
                                                 WICDecodeMetadataCacheOnLoad, decoder.GetAddressOf()))) {
        return std::nullopt;
    }
    GUID container{};
    if (FAILED(decoder->GetContainerFormat(&container)) || !IsEqualGUID(container, GUID_ContainerFormatPng)) {
        return std::nullopt;
    }
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.GetAddressOf()))) return std::nullopt;
    UINT width = 0;
    UINT height = 0;
    if (FAILED(frame->GetSize(&width, &height)) || width != static_cast<UINT>(request.size.width) ||
        height != static_cast<UINT>(request.size.height)) return std::nullopt;

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory.CreateFormatConverter(converter.GetAddressOf())) ||
        FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                                     nullptr, 0.0, WICBitmapPaletteTypeCustom))) return std::nullopt;
    std::vector<BYTE> pixels(static_cast<size_t>(width) * height * 4);
    if (FAILED(converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data()))) {
        return std::nullopt;
    }
    std::uint64_t signature = 14695981039346656037ULL;
    bool varied = false;
    for (size_t i = 0; i < pixels.size(); i += 4) {
        if (pixels[i + 3] != 255) return std::nullopt;
        // The window includes a live FPS value in the bottom-right stats label.
        const size_t pixel = i / 4;
        if (compare_scene_content && pixel / width + 32 >= height && pixel % width >= width / 2) continue;
        for (size_t channel = 0; channel < 3; ++channel) {
            varied = varied || pixels[i + channel] != pixels[channel];
            signature = (signature ^ pixels[i + channel]) * 1099511628211ULL;
        }
    }
    if (!varied) return std::nullopt;
    return signature;
}

} // namespace

int App::run_debug_headless_canvas_export(const std::string& path, const std::string& output_dir,
                                           const std::string& output_path) {
    std::ofstream log;
    auto* out = open_headless_output(log, output_path, HeadlessOutputMode::TextWithBom);
    if (!out) return EXIT_FAILURE;
    const auto directory = std::filesystem::u8path(output_dir);
    if (!std::filesystem::is_directory(directory)) {
        *out << "Canvas export requires an existing output directory\n";
        return EXIT_FAILURE;
    }
    ScopedComApartment apartment;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    const char* driver = nullptr;
    std::string device_error;
    if (!apartment.ready()) {
        *out << "Cannot initialize COM\n";
        return EXIT_FAILURE;
    }
    if (!create_headless_d3d_device(*device.GetAddressOf(), *context.GetAddressOf(), driver, device_error)) {
        *out << device_error << '\n';
        return EXIT_FAILURE;
    }
    CanvasImageContext frames(device.Get());
    if (!frames.error().empty()) {
        *out << frames.error() << '\n';
        return EXIT_FAILURE;
    }
    UserSettings settings;
    settings.language = Language::Zh;
    settings.edit_mode_enabled = false;
    settings.view_2d.show_station_names = true;
    settings.view_2d.show_station_mileage = true;
    App app(device.Get(), settings, 1.0f, false, false);
    auto load = load_map_worker(path, 25.0, false, 0.0, 0.0, 25.0);
    if (!load.ok || load.model.own.empty() || load.model.stations.empty()) {
        *out << "Cannot hydrate the map and its station data " << load.error << '\n';
        return EXIT_FAILURE;
    }
    app.apply_load_result(std::move(load));
    app.model_preview_show_reference_grid_ = true;
    app.model_preview_canvas_->set_background_color(ImVec4(0.09f, 0.13f, 0.2f, 1.0f));

    ComPtr<IWICImagingFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(factory.GetAddressOf())))) {
        *out << "Cannot start the WIC PNG decoder\n";
        return EXIT_FAILURE;
    }
    const auto& models = app.model_.structure_models;
    const auto model = std::find_if(models.begin(), models.end(), [](const TableRow& row) {
        const auto model_path = std::filesystem::u8path(table_cell(row, "resolvedFilePath"));
        return ascii_lower(model_path.extension().u8string()) == ".x" &&
               std::filesystem::is_regular_file(model_path);
    });
    if (model == models.end()) {
        *out << "The map has no available X model in its structure list\n";
        return EXIT_FAILURE;
    }
    const auto model_path = std::filesystem::u8path(table_cell(*model, "resolvedFilePath"));
    const std::string model_key = table_cell(*model, "structureKey");
    const double center = app.model_.stations.front().distance;
    const CanvasImageSize size{1024, 640};
    *out << "driver=" << driver << " center=" << center << " model_key=" << model_key
         << " model_path=" << model_path.u8string() << '\n';
    out->flush();

    bool passed = true;
    std::string error;
    const auto render = [&](const char* label, const CanvasImageRequest& request, bool scene_content = false) {
        const bool exported = app.export_canvas_image(request, error);
        const auto image = exported ? inspect_png(*factory.Get(), request, scene_content) : std::nullopt;
        *out << label << " size=" << request.size.width << 'x' << request.size.height
             << " result=" << (image ? "PASS" : "FAIL");
        if (image) *out << " signature=" << *image;
        if (!error.empty()) *out << " error=" << error;
        *out << '\n';
        out->flush();
        passed = passed && image.has_value();
        return image;
    };
    const CanvasImageRequest plan{directory / L"平面.png", size, PlanImageView{center, 1.25}};
    const auto plan_signature = render("plan", plan);
    render("profile", {directory / L"纵断面.png", size, ChartImageView{CanvasImageChart::Profile, center, 700.0}});
    render("radius", {directory / L"曲线半径.png", size, ChartImageView{CanvasImageChart::Radius, center, 900.0}});
    const auto scene = render("scene", {directory / L"场景.png", size, SceneImageView{center, 42.0}});
    const auto scene_wide = render("scene-wide", {directory / L"场景广角.png", size, SceneImageView{center, 58.0}});
    const auto scene_stats = app.scene_preview_canvas_->scene_stats();
    const auto by_key = render("model-key", {directory / L"模型资源键.png", size,
                                            ModelImageView{model_key, 35.0, -12.0, 3.4}});
    const auto by_path = render("model-path", {directory / L"模型路径.png", size,
                                              ModelImageView{model_path, 35.0, -12.0, 3.4}});
    const bool composition = scene && scene_wide && scene != scene_wide && by_key && by_key == by_path &&
        !scene_stats.loading && scene_stats.model_ready_count > 0;
    *out << "composition result=" << (composition ? "PASS" : "FAIL")
         << " scene_models_ready=" << scene_stats.model_ready_count
         << " scene_models_failed=" << scene_stats.model_failed_count << '\n';
    passed = passed && composition;

    const auto compare_gui = [&](const char* label, CanvasImageView view, CanvasImageRequest request, auto draw) {
        request.output_path = directory / (std::string("parameter-") + label + ".png");
        const bool scene_content = view == CanvasImageView::Scene;
        const auto parameterized = render(label, request, scene_content);
        request.output_path = directory / (std::string("gui-") + label + ".png");
        const ImVec2 area(static_cast<float>(request.size.width), static_cast<float>(request.size.height));
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = area;
        io.DeltaTime = 1.0f / 60.0f;
        ImGui_ImplDX11_NewFrame();
        ImGui::NewFrame();
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(area);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
        ImGui::Begin("##GuiCanvasReference", nullptr, ImGuiWindowFlags_NoDecoration |
                     ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings);
        app.canvas_image_view_ = view;
        draw(area);
        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::Render();
        app.canvas_image_view_.reset();
        error.clear();
        const auto frame = std::exchange(app.canvas_image_frame_, {});
        const bool written = write_canvas_image(*device.Get(), frame, request.output_path, request.overwrite, error);
        const auto gui = written ? inspect_png(*factory.Get(), request, scene_content) : std::nullopt;
        const bool match = parameterized && gui && parameterized == gui;
        *out << "gui-" << label << " result=" << (match ? "PASS" : "FAIL");
        if (scene_content) *out << " comparison=scene-content-outside-live-stats";
        if (gui) *out << " signature=" << *gui;
        if (!error.empty()) *out << " error=" << error;
        *out << '\n';
        passed = passed && match;
    };

    compare_gui("plan", CanvasImageView::Plan, plan, [&](ImVec2 area) {
        app.render_plan_canvas(area);
    });
    compare_gui("profile", CanvasImageView::Profile,
        {directory, size, ChartImageView{CanvasImageChart::Profile, center, 700.0}}, [&](ImVec2 area) {
            app.focus_profile_next_ = true;
            app.focus_profile_distance_ = center;
            app.profile_x_span_ = 700.0;
            app.render_profile_plot(app.current_profile_data(), area);
        });
    compare_gui("radius", CanvasImageView::Radius,
        {directory, size, ChartImageView{CanvasImageChart::Radius, center, 900.0}}, [&](ImVec2 area) {
            app.focus_radius_next_ = true;
            app.focus_radius_distance_ = center;
            app.radius_x_span_ = 900.0;
            app.render_radius_plot(app.current_profile_data(), area);
        });
    compare_gui("scene", CanvasImageView::Scene, {directory, size, SceneImageView{center, 35.0}}, [&](ImVec2 area) {
        const int start = app.begin_canvas_image_capture(CanvasImageView::Scene);
        app.scene_preview_canvas_->render_scene_preview(area, app.scene_preview_ui_text(), {});
        app.end_canvas_image_capture(start, ImVec2(0, 0), area);
    });
    compare_gui("model", CanvasImageView::Model,
        {directory, size, ModelImageView{model_path, 0.0, 0.0, 2.8}}, [&](ImVec2 area) {
            const int start = app.begin_canvas_image_capture(CanvasImageView::Model);
            app.model_preview_canvas_->render(area, app.model_preview_show_reference_grid_);
            app.end_canvas_image_capture(start, ImVec2(0, 0), area);
        });

    const auto rejected = [&](const char* label, const CanvasImageRequest& request) {
        const bool failed_with_error = !app.export_canvas_image(request, error) && !error.empty();
        *out << label << " result=" << (failed_with_error ? "PASS" : "FAIL") << " error=" << error << '\n';
        passed = passed && failed_with_error;
    };
    rejected("invalid-size", {directory / L"无效.png", {0, size.height}, PlanImageView{center, 1.25}});
    rejected("missing-model", {directory / L"无效.png", size,
                               ModelImageView{plan.output_path / L"missing.x", 0.0, 0.0, 2.8}});
    rejected("write-failure", {plan.output_path / L"invalid.png", size, PlanImageView{center, 1.25}});
    if (plan_signature) {
        rejected("overwrite-denied", plan);
        const bool preserved = inspect_png(*factory.Get(), plan) == plan_signature;
        *out << "existing-image-preserved result=" << (preserved ? "PASS" : "FAIL") << '\n';
        passed = passed && preserved;
    }
    *out << "result=" << (passed ? "PASS" : "FAIL") << '\n';
    return passed ? EXIT_SUCCESS : EXIT_FAILURE;
}
