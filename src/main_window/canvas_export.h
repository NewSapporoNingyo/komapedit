/*
 * Copyright (c) 2026 Sapporo_ningyo
 *
 * Licensed under Apache License 2.0; see LICENSE and NOTICE.
 */

#pragma once

#include "imgui.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <variant>

struct ID3D11Device;
struct ImPlotContext;

enum class CanvasImageView { Plan, Profile, Radius, Scene, Model };

struct CanvasImageSize {
    int width;
    int height;
};

struct PlanImageView {
    double mileage_m;
    double pixels_per_m;
};

enum class CanvasImageChart { Profile, Radius };

struct ChartImageView {
    CanvasImageChart chart;
    double mileage_m;
    double span_m;
};

struct SceneImageView {
    double mileage_m;
    double vertical_fov_degrees;
};

struct ModelImageView {
    // A UTF-8 structure key resolves in the current map's structure list.
    std::variant<std::filesystem::path, std::string> model;
    double yaw_degrees;
    double pitch_degrees;
    double distance_factor;
};

struct CanvasImageRequest {
    std::filesystem::path output_path;
    CanvasImageSize size;
    std::variant<PlanImageView, ChartImageView, SceneImageView, ModelImageView> view;
    bool overwrite = false;
};

// The draw list and viewport belong to the current ImGui frame.
struct CanvasImageFrame {
    const ImDrawList* draw = nullptr;
    const ImGuiViewport* viewport = nullptr;
    ImVec2 min;
    ImVec2 max;
    int first_index = 0;
    int end_index = 0;
};

// Owns the input-free frame and DX11 backend for an offscreen App session.
class CanvasImageContext {
public:
    explicit CanvasImageContext(ID3D11Device* device);
    ~CanvasImageContext();

    CanvasImageContext(const CanvasImageContext&) = delete;
    CanvasImageContext& operator=(const CanvasImageContext&) = delete;
    const std::string& error() const { return error_; }

private:
    ImGuiContext* previous_gui_;
    ImPlotContext* previous_plot_;
    ImGuiContext* gui_;
    ImPlotContext* plot_;
    bool backend_ready_ = false;
    std::string error_;
};

class CanvasImageRenderer {
public:
    CanvasImageRenderer();
    ~CanvasImageRenderer();

    void export_image(const CanvasImageRequest& request, void* map_handle,
                      const std::string& map_path, const std::string& entry_path,
                      double unit_distance, std::uint64_t document_generation);

private:
    struct State;
    std::unique_ptr<State> state_;
};
