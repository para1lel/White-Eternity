#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <string>
#include <unordered_map>

#include "we/render/scene_state.h"
#include "we/types.h"

namespace we {

// Aspect-preserving virtual 1920x1080 -> physical screen viewport mapping.
struct ViewportFit {
    int32_t x = 0;
    int32_t y = 0;
    int32_t width = 0;
    int32_t height = 0;
};

[[nodiscard]] ViewportFit ComputeAspectFitViewport(int32_t surface_w, int32_t surface_h,
                                                   int32_t virtual_w = kVirtualWidth,
                                                   int32_t virtual_h = kVirtualHeight) noexcept;

#ifdef __ANDROID__

// OpenGL ES 3.0 backend for White Eternity:
// - Offscreen 1920x1080 RGBA8 FBO + Dissolve snapshot FBO + thumbnail readback
// - 5 GLSL ES 3.00 shaders: sprite, dissolve, text, instanced snow, external OES video
// - Bounded GPU texture LRU cache (default <= 256 MiB) with clean EGL context loss recovery
class GlesRenderer {
   public:
    explicit GlesRenderer(size_t max_vram_bytes = 256ULL * 1024 * 1024);
    ~GlesRenderer();

    GlesRenderer(const GlesRenderer&) = delete;
    GlesRenderer& operator=(const GlesRenderer&) = delete;

    [[nodiscard]] bool OnSurfaceCreated();
    void OnSurfaceChanged(int32_t surface_w, int32_t surface_h);
    void OnSurfaceDestroyed();

    // Renders the current SceneState into the virtual 1920x1080 FBO and blits to screen.
    // external_video_tex_id: GL_TEXTURE_EXTERNAL_OES bound to SurfaceTexture (0 if inactive).
    // video_st_matrix: optional 4x4 column-major transform matrix from SurfaceTexture.
    void RenderFrame(SceneState& scene, uint32_t external_video_tex_id = 0,
                     const float* video_st_matrix = nullptr);

    // Captures a downsampled RGBA thumbnail from the current virtual FBO.
    [[nodiscard]] SaveThumbnail CaptureThumbnail(uint32_t out_w, uint32_t out_h);

    void TrimVram(size_t target_bytes);
    [[nodiscard]] ViewportFit CurrentViewport() const noexcept { return viewport_; }
    [[nodiscard]] bool IsReady() const noexcept { return initialized_; }

   private:
    struct GpuTexEntry {
        std::string key;
        uint32_t tex_id = 0;
        uint32_t width = 0;
        uint32_t height = 0;
        size_t bytes = 0;
    };

    struct TextGpuTex {
        uint32_t tex_id = 0;
        uint32_t width = 0;
        uint32_t height = 0;
        uint64_t revision = 0;
    };

    bool initialized_ = false;
    int32_t surface_w_ = 0;
    int32_t surface_h_ = 0;
    ViewportFit viewport_{};

    size_t max_vram_bytes_ = 256ULL * 1024 * 1024;
    size_t current_vram_bytes_ = 0;

    // 6 shader programs + solid white 1x1 texture + quad VAO/VBO
    uint32_t prog_sprite_ = 0;
    uint32_t prog_sprite_parts_ = 0;
    uint32_t prog_dissolve_ = 0;
    uint32_t prog_text_ = 0;
    uint32_t prog_snow_ = 0;
    uint32_t prog_video_oes_ = 0;
    uint32_t quad_vao_ = 0;
    uint32_t quad_vbo_ = 0;
    uint32_t snow_instance_vbo_ = 0;
    uint32_t white_tex_ = 0;
    uint32_t transparent_tex_ = 0;

    // Virtual 1920x1080 scene FBO + previous-scene snapshot FBO for Dissolve
    uint32_t scene_fbo_ = 0;
    uint32_t scene_tex_ = 0;
    uint32_t prev_fbo_ = 0;
    uint32_t prev_tex_ = 0;
    uint32_t dissolve_fbo_ = 0;
    uint32_t dissolve_tex_ = 0;
    uint32_t last_present_fbo_ = 0;
    bool has_presented_frame_ = false;

    std::list<GpuTexEntry> tex_lru_;
    std::unordered_map<std::string, std::list<GpuTexEntry>::iterator> tex_map_;
    std::array<TextGpuTex, kMaxTextBuffers> text_textures_{};

    bool CompileAllShaders();
    bool CreateFramebuffers();
    void DestroyResources();

    uint32_t GetOrUploadImage(const std::string& cache_key, const DecodedImage& img);
    uint32_t GetOrUploadTextBuffer(int32_t slot, const TextBuffer& buf);

    void DrawSceneCommands(SceneState& scene, uint32_t external_video_tex_id,
                           const float* video_st_matrix);
    void DrawTexturedQuad(uint32_t prog, uint32_t tex_id, bool is_external_oes, float x, float y,
                          float w, float h, float u0, float v0, float u1, float v1, float ox,
                          float oy, float rot_deg, float sx, float sy, float r, float g, float b,
                          float a, BlendMode blend, const float* st_matrix = nullptr);
    void DrawSpriteWithParts(uint32_t body_tex, uint32_t parts_tex, uint32_t prev_parts_tex,
                             bool has_prev, float x, float y, float w, float h, float u0, float v0,
                             float u1, float v1, float ox, float oy, float rot_deg, float sx,
                             float sy, float body_r, float body_g, float body_b, float prim_alpha,
                             float parts_r, float parts_g, float parts_b, float parts_blend,
                             const float parts_rect[4], const float prev_parts_rect[4],
                             BlendMode blend);
    void DrawSnowLayer(const SnowLayerState& layer, uint32_t flake_tex, uint32_t flake_w,
                       uint32_t flake_h);
    void BlitTextureToScreen(uint32_t tex_id);
};

#endif  // __ANDROID__

}  // namespace we
