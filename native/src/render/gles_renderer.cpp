#include "we/render/gles_renderer.h"

#ifdef __ANDROID__

// clang-format off
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
// clang-format on
#include <android/log.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace we {

namespace {

constexpr const char* kLogTag = "WE_GLES3";

constexpr const char* kQuadVertexShader = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;

uniform vec4 u_rect;      // x, y, w, h in virtual 1920x1080 space
uniform vec2 u_origin;    // ox, oy pivot
uniform vec2 u_scale;     // sx, sy
uniform float u_rot_rad;  // rotation in radians
uniform vec4 u_uv_rect;   // u0, v0, u1, v1
uniform vec2 u_virtual;   // 1920.0, 1080.0

out vec2 v_uv;

void main() {
    vec2 local = a_pos * u_rect.zw - u_origin;
    local *= u_scale;
    float c = cos(u_rot_rad);
    float s = sin(u_rot_rad);
    vec2 rotated = vec2(local.x * c - local.y * s, local.x * s + local.y * c);
    vec2 world = u_rect.xy + u_origin + rotated;
    vec2 ndc = vec2(world.x / u_virtual.x * 2.0 - 1.0, 1.0 - world.y / u_virtual.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    v_uv = mix(u_uv_rect.xy, u_uv_rect.zw, a_uv);
}
)";

// Shader 1: Sprite / UI / Tile with RGB modulation (0..2.0x) and alpha
constexpr const char* kSpriteFragmentShader = R"(#version 300 es
precision mediump float;
in vec2 v_uv;
uniform sampler2D u_tex;
uniform vec4 u_color;  // tint_r, tint_g, tint_b, alpha
out vec4 frag_color;

void main() {
    vec4 texel = texture(u_tex, v_uv);
    vec3 rgb = clamp(texel.rgb * u_color.rgb, 0.0, 1.0);
    frag_color = vec4(rgb, texel.a * u_color.a);
}
)";

// Shader 1b: Single-pass unified Body + Parts expression composite (with premultiplied prev->curr
// PartsMotion crossfade) at internal alpha = 1.0 BEFORE applying primitive alpha once!
constexpr const char* kSpritePartsFragmentShader = R"(#version 300 es
precision mediump float;
in vec2 v_uv;
uniform sampler2D u_body_tex;
uniform sampler2D u_parts_tex;
uniform sampler2D u_prev_parts_tex;
uniform vec4 u_parts_rect;       // (ox/bw, oy/bh, pw/bw, ph/bh)
uniform vec4 u_prev_parts_rect;  // (pox/bw, poy/bh, ppw/bw, pph/bh)
uniform vec4 u_body_color;       // (tint_r, tint_g, tint_b, prim_alpha)
uniform vec4 u_parts_color;      // (tint_r, tint_g, tint_b, parts_blend)
uniform int u_has_prev;
out vec4 frag_color;

vec4 sample_subrect(sampler2D tex, vec2 body_uv, vec4 rect) {
    if (rect.z <= 0.0 || rect.w <= 0.0) {
        return vec4(0.0);
    }
    vec2 puv = (body_uv - rect.xy) / rect.zw;
    if (puv.x < 0.0 || puv.x > 1.0 || puv.y < 0.0 || puv.y > 1.0) {
        return vec4(0.0);
    }
    return texture(tex, puv);
}

void main() {
    vec4 body = texture(u_body_tex, v_uv);
    body.rgb = clamp(body.rgb * u_body_color.rgb, 0.0, 1.0);

    vec4 curr = sample_subrect(u_parts_tex, v_uv, u_parts_rect);
    curr.rgb = clamp(curr.rgb * u_parts_color.rgb, 0.0, 1.0);

    vec4 expr;
    if (u_has_prev != 0) {
        vec4 prev = sample_subrect(u_prev_parts_tex, v_uv, u_prev_parts_rect);
        prev.rgb = clamp(prev.rgb * u_parts_color.rgb, 0.0, 1.0);
        float t = clamp(u_parts_color.a, 0.0, 1.0);
        vec4 prev_pm = vec4(prev.rgb * prev.a, prev.a);
        vec4 curr_pm = vec4(curr.rgb * curr.a, curr.a);
        vec4 mix_pm = mix(prev_pm, curr_pm, t);
        expr = (mix_pm.a > 1e-4) ? vec4(mix_pm.rgb / mix_pm.a, mix_pm.a) : vec4(0.0);
    } else {
        expr = curr;
    }

    float out_a = expr.a + body.a * (1.0 - expr.a);
    vec3 out_rgb = (out_a > 1e-4)
        ? (expr.rgb * expr.a + body.rgb * body.a * (1.0 - expr.a)) / out_a
        : vec3(0.0);
    frag_color = vec4(out_rgb, out_a * u_body_color.a);
}
)";

// Shader 2: Dissolve transition (crossfade or type=3 L8 rule mask with soft edge feather)
constexpr const char* kDissolveFragmentShader = R"(#version 300 es
precision mediump float;
in vec2 v_uv;
uniform sampler2D u_prev_tex;
uniform sampler2D u_curr_tex;
uniform sampler2D u_mask_tex;
uniform int u_has_mask;
uniform float u_progress;
uniform float u_feather;
out vec4 frag_color;

void main() {
    vec4 prev_c = texture(u_prev_tex, v_uv);
    vec4 curr_c = texture(u_curr_tex, v_uv);
    float mix_f = u_progress;
    if (u_has_mask != 0) {
        float mask = texture(u_mask_tex, vec2(v_uv.x, 1.0 - v_uv.y)).r;
        float f = max(u_feather, 0.01);
        mix_f = clamp((u_progress * (1.0 + f) - mask) / f, 0.0, 1.0);
    }
    frag_color = mix(prev_c, curr_c, mix_f);
}
)";

// Shader 3: Text buffer surface (RGBA8 pre-composited outline + shadow + LXGW WenKai fill)
constexpr const char* kTextFragmentShader = R"(#version 300 es
precision mediump float;
in vec2 v_uv;
uniform sampler2D u_tex;
uniform vec4 u_color;
out vec4 frag_color;

void main() {
    vec4 texel = texture(u_tex, v_uv);
    frag_color = vec4(texel.rgb * u_color.rgb, texel.a * u_color.a);
}
)";

// Shader 4: Instanced Snow particle layer (1 draw call for all flakes, horizontal strip UV slice)
constexpr const char* kSnowVertexShader = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in vec4 a_inst;  // x, y, size, alpha

uniform vec2 u_virtual;
uniform float u_layer_alpha;
uniform float u_num_frames;
out vec2 v_uv;
out float v_alpha;

void main() {
    vec2 world = a_inst.xy + (a_pos - 0.5) * a_inst.z;
    vec2 ndc = vec2(world.x / u_virtual.x * 2.0 - 1.0, 1.0 - world.y / u_virtual.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    float frames = max(u_num_frames, 1.0);
    float variant = mod(float(gl_InstanceID), frames);
    v_uv = vec2((variant + a_uv.x) / frames, a_uv.y);
    v_alpha = a_inst.w * u_layer_alpha;
}
)";

constexpr const char* kSnowFragmentShader = R"(#version 300 es
precision mediump float;
in vec2 v_uv;
in float v_alpha;
uniform sampler2D u_tex;
out vec4 frag_color;

void main() {
    vec4 texel = texture(u_tex, v_uv);
    frag_color = vec4(texel.rgb, texel.a * v_alpha);
}
)";

// Shader 5: External OES Hardware Video (SurfaceTexture -> sprite slot -2 / prim #292 opaque)
constexpr const char* kVideoOesVertexShader = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;

uniform vec4 u_rect;
uniform vec2 u_origin;
uniform vec2 u_scale;
uniform float u_rot_rad;
uniform vec2 u_virtual;
uniform mat4 u_st_matrix;

out vec2 v_uv;

void main() {
    vec2 local = a_pos * u_rect.zw - u_origin;
    local *= u_scale;
    float c = cos(u_rot_rad);
    float s = sin(u_rot_rad);
    vec2 rotated = vec2(local.x * c - local.y * s, local.x * s + local.y * c);
    vec2 world = u_rect.xy + u_origin + rotated;
    vec2 ndc = vec2(world.x / u_virtual.x * 2.0 - 1.0, 1.0 - world.y / u_virtual.y * 2.0);
    gl_Position = vec4(ndc, 0.0, 1.0);
    // SurfaceTexture ST matrix expects bottom-left origin UV
    vec4 transformed = u_st_matrix * vec4(a_uv.x, 1.0 - a_uv.y, 0.0, 1.0);
    v_uv = transformed.xy;
}
)";

constexpr const char* kVideoOesFragmentShader = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
in vec2 v_uv;
uniform samplerExternalOES u_video_tex;
uniform float u_alpha;
out vec4 frag_color;

void main() {
    vec4 texel = texture(u_video_tex, v_uv);
    frag_color = vec4(texel.rgb, u_alpha);
}
)";

GLuint CompileShader(GLenum type, const char* src) {
    GLuint sh = glCreateShader(type);
    glShaderSource(sh, 1, &src, nullptr);
    glCompileShader(sh);
    GLint ok = 0;
    glGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (ok == 0) {
        char log_buf[512];
        glGetShaderInfoLog(sh, sizeof(log_buf), nullptr, log_buf);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Shader compile error: %s", log_buf);
        glDeleteShader(sh);
        return 0;
    }
    return sh;
}

GLuint LinkProgram(const char* vs_src, const char* fs_src) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fs_src);
    if (vs == 0 || fs == 0) {
        if (vs != 0) glDeleteShader(vs);
        if (fs != 0) glDeleteShader(fs);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint ok = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (ok == 0) {
        char log_buf[512];
        glGetProgramInfoLog(prog, sizeof(log_buf), nullptr, log_buf);
        __android_log_print(ANDROID_LOG_ERROR, kLogTag, "Program link error: %s", log_buf);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

bool CreateRgbaFbo(int32_t w, int32_t h, uint32_t& out_fbo, uint32_t& out_tex) {
    glGenTextures(1, &out_tex);
    glBindTexture(GL_TEXTURE_2D, out_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    glGenFramebuffers(1, &out_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, out_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, out_tex, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return status == GL_FRAMEBUFFER_COMPLETE;
}

}  // namespace

GlesRenderer::GlesRenderer(size_t max_vram_bytes) : max_vram_bytes_(max_vram_bytes) {}

GlesRenderer::~GlesRenderer() {
    DestroyResources();
}

bool GlesRenderer::CompileAllShaders() {
    prog_sprite_ = LinkProgram(kQuadVertexShader, kSpriteFragmentShader);
    prog_sprite_parts_ = LinkProgram(kQuadVertexShader, kSpritePartsFragmentShader);
    prog_dissolve_ = LinkProgram(kQuadVertexShader, kDissolveFragmentShader);
    prog_text_ = LinkProgram(kQuadVertexShader, kTextFragmentShader);
    prog_snow_ = LinkProgram(kSnowVertexShader, kSnowFragmentShader);
    prog_video_oes_ = LinkProgram(kVideoOesVertexShader, kVideoOesFragmentShader);
    return prog_sprite_ != 0 && prog_sprite_parts_ != 0 && prog_dissolve_ != 0 && prog_text_ != 0 &&
           prog_snow_ != 0 && prog_video_oes_ != 0;
}

bool GlesRenderer::CreateFramebuffers() {
    return CreateRgbaFbo(kVirtualWidth, kVirtualHeight, scene_fbo_, scene_tex_) &&
           CreateRgbaFbo(kVirtualWidth, kVirtualHeight, prev_fbo_, prev_tex_) &&
           CreateRgbaFbo(kVirtualWidth, kVirtualHeight, dissolve_fbo_, dissolve_tex_);
}

bool GlesRenderer::OnSurfaceCreated() {
    DestroyResources();
    if (!CompileAllShaders() || !CreateFramebuffers()) {
        DestroyResources();
        return false;
    }

    // Unit quad VAO/VBO (pos.xy, uv.xy)
    const float quad_verts[] = {
        0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 1.0F, 0.0F,
        0.0F, 1.0F, 0.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F,
    };
    glGenVertexArrays(1, &quad_vao_);
    glGenBuffers(1, &quad_vbo_);
    glGenBuffers(1, &snow_instance_vbo_);

    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad_verts), quad_verts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                          reinterpret_cast<const void*>(2 * sizeof(float)));
    glBindVertexArray(0);

    // 1x1 solid white fallback texture (for PrimSetTile & fallback snowflakes)
    const uint8_t white_px[4] = {255, 255, 255, 255};
    glGenTextures(1, &white_tex_);
    glBindTexture(GL_TEXTURE_2D, white_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white_px);

    // 1x1 transparent fallback texture (for standalone Parts crossfade without a body sprite)
    const uint8_t transparent_px[4] = {0, 0, 0, 0};
    glGenTextures(1, &transparent_tex_);
    glBindTexture(GL_TEXTURE_2D, transparent_tex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, transparent_px);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);

    initialized_ = true;
    return true;
}

void GlesRenderer::OnSurfaceChanged(int32_t surface_w, int32_t surface_h) {
    surface_w_ = surface_w;
    surface_h_ = surface_h;
    viewport_ = ComputeAspectFitViewport(surface_w, surface_h, kVirtualWidth, kVirtualHeight);
}

void GlesRenderer::OnSurfaceDestroyed() {
    DestroyResources();
}

void GlesRenderer::DestroyResources() {
    if (initialized_) {
        for (const auto& entry : tex_lru_) {
            if (entry.tex_id != 0) {
                glDeleteTextures(1, &entry.tex_id);
            }
        }
        for (auto& tt : text_textures_) {
            if (tt.tex_id != 0) {
                glDeleteTextures(1, &tt.tex_id);
            }
            tt = TextGpuTex{};
        }
        if (white_tex_ != 0) glDeleteTextures(1, &white_tex_);
        if (transparent_tex_ != 0) glDeleteTextures(1, &transparent_tex_);
        if (scene_tex_ != 0) glDeleteTextures(1, &scene_tex_);
        if (prev_tex_ != 0) glDeleteTextures(1, &prev_tex_);
        if (dissolve_tex_ != 0) glDeleteTextures(1, &dissolve_tex_);
        if (scene_fbo_ != 0) glDeleteFramebuffers(1, &scene_fbo_);
        if (prev_fbo_ != 0) glDeleteFramebuffers(1, &prev_fbo_);
        if (dissolve_fbo_ != 0) glDeleteFramebuffers(1, &dissolve_fbo_);
        if (snow_instance_vbo_ != 0) glDeleteBuffers(1, &snow_instance_vbo_);
        if (quad_vbo_ != 0) glDeleteBuffers(1, &quad_vbo_);
        if (quad_vao_ != 0) glDeleteVertexArrays(1, &quad_vao_);
        if (prog_sprite_ != 0) glDeleteProgram(prog_sprite_);
        if (prog_sprite_parts_ != 0) glDeleteProgram(prog_sprite_parts_);
        if (prog_dissolve_ != 0) glDeleteProgram(prog_dissolve_);
        if (prog_text_ != 0) glDeleteProgram(prog_text_);
        if (prog_snow_ != 0) glDeleteProgram(prog_snow_);
        if (prog_video_oes_ != 0) glDeleteProgram(prog_video_oes_);
    }

    tex_map_.clear();
    tex_lru_.clear();
    current_vram_bytes_ = 0;
    prog_sprite_ = prog_sprite_parts_ = prog_dissolve_ = prog_text_ = prog_snow_ = prog_video_oes_ =
        0;
    quad_vao_ = quad_vbo_ = snow_instance_vbo_ = white_tex_ = transparent_tex_ = 0;
    scene_fbo_ = scene_tex_ = prev_fbo_ = prev_tex_ = dissolve_fbo_ = dissolve_tex_ = 0;
    last_present_fbo_ = 0;
    has_presented_frame_ = false;
    initialized_ = false;
}

void GlesRenderer::TrimVram(size_t target_bytes) {
    while (current_vram_bytes_ > target_bytes && !tex_lru_.empty()) {
        const auto& back = tex_lru_.back();
        if (back.tex_id != 0) {
            glDeleteTextures(1, &back.tex_id);
        }
        current_vram_bytes_ -= back.bytes;
        tex_map_.erase(back.key);
        tex_lru_.pop_back();
    }
}

uint32_t GlesRenderer::GetOrUploadImage(const std::string& cache_key, const DecodedImage& img) {
    if (img.Empty()) {
        return 0;
    }
    if (auto it = tex_map_.find(cache_key); it != tex_map_.end()) {
        tex_lru_.splice(tex_lru_.begin(), tex_lru_, it->second);
        return it->second->tex_id;
    }

    const size_t vram_bytes = img.ByteSize();
    if (max_vram_bytes_ > 0 && current_vram_bytes_ + vram_bytes > max_vram_bytes_) {
        TrimVram(vram_bytes < max_vram_bytes_ ? (max_vram_bytes_ - vram_bytes) : 0);
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    if (img.format == PixelFormat::kR8) {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, static_cast<GLsizei>(img.width),
                     static_cast<GLsizei>(img.height), 0, GL_RED, GL_UNSIGNED_BYTE,
                     img.pixels.data());
    } else {
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(img.width),
                     static_cast<GLsizei>(img.height), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     img.pixels.data());
    }

    tex_lru_.push_front(GpuTexEntry{cache_key, tex, img.width, img.height, vram_bytes});
    tex_map_.emplace(tex_lru_.front().key, tex_lru_.begin());
    current_vram_bytes_ += vram_bytes;
    return tex;
}

uint32_t GlesRenderer::GetOrUploadTextBuffer(int32_t slot, const TextBuffer& buf) {
    if (slot < 0 || static_cast<uint32_t>(slot) >= kMaxTextBuffers || buf.width <= 0 ||
        buf.height <= 0 || buf.rgba_surface.empty()) {
        return 0;
    }
    auto& tt = text_textures_[static_cast<size_t>(slot)];
    if (tt.tex_id == 0) {
        glGenTextures(1, &tt.tex_id);
        glBindTexture(GL_TEXTURE_2D, tt.tex_id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    if (tt.revision != buf.surface_revision || tt.width != static_cast<uint32_t>(buf.width) ||
        tt.height != static_cast<uint32_t>(buf.height)) {
        glBindTexture(GL_TEXTURE_2D, tt.tex_id);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, buf.width, buf.height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, buf.rgba_surface.data());
        tt.width = static_cast<uint32_t>(buf.width);
        tt.height = static_cast<uint32_t>(buf.height);
        tt.revision = buf.surface_revision;
    }
    return tt.tex_id;
}

void GlesRenderer::DrawTexturedQuad(uint32_t prog, uint32_t tex_id, bool is_external_oes, float x,
                                    float y, float w, float h, float u0, float v0, float u1,
                                    float v1, float ox, float oy, float rot_deg, float sx, float sy,
                                    float r, float g, float b, float a, BlendMode blend,
                                    const float* st_matrix) {
    if (blend == BlendMode::kAdditive) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    } else {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }

    glUseProgram(prog);
    glBindVertexArray(quad_vao_);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(is_external_oes ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D, tex_id);

    if (is_external_oes) {
        static constexpr float kIdentity[16] = {
            1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1,
        };
        glUniform4f(glGetUniformLocation(prog, "u_rect"), x, y, w, h);
        glUniform2f(glGetUniformLocation(prog, "u_origin"), ox, oy);
        glUniform2f(glGetUniformLocation(prog, "u_scale"), sx, sy);
        glUniform1f(glGetUniformLocation(prog, "u_rot_rad"),
                    rot_deg * (std::numbers::pi_v<float> / 180.0F));
        glUniform2f(glGetUniformLocation(prog, "u_virtual"), static_cast<float>(kVirtualWidth),
                    static_cast<float>(kVirtualHeight));
        glUniformMatrix4fv(glGetUniformLocation(prog, "u_st_matrix"), 1, GL_FALSE,
                           st_matrix != nullptr ? st_matrix : kIdentity);
        glUniform1i(glGetUniformLocation(prog, "u_video_tex"), 0);
        glUniform1f(glGetUniformLocation(prog, "u_alpha"), a);
    } else {
        glUniform4f(glGetUniformLocation(prog, "u_rect"), x, y, w, h);
        glUniform2f(glGetUniformLocation(prog, "u_origin"), ox, oy);
        glUniform2f(glGetUniformLocation(prog, "u_scale"), sx, sy);
        glUniform1f(glGetUniformLocation(prog, "u_rot_rad"),
                    rot_deg * (std::numbers::pi_v<float> / 180.0F));
        glUniform4f(glGetUniformLocation(prog, "u_uv_rect"), u0, v0, u1, v1);
        glUniform2f(glGetUniformLocation(prog, "u_virtual"), static_cast<float>(kVirtualWidth),
                    static_cast<float>(kVirtualHeight));
        glUniform1i(glGetUniformLocation(prog, "u_tex"), 0);
        glUniform4f(glGetUniformLocation(prog, "u_color"), r, g, b, a);
    }

    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);
}

void GlesRenderer::DrawSpriteWithParts(uint32_t body_tex, uint32_t parts_tex,
                                       uint32_t prev_parts_tex, bool has_prev, float x, float y,
                                       float w, float h, float u0, float v0, float u1, float v1,
                                       float ox, float oy, float rot_deg, float sx, float sy,
                                       float body_r, float body_g, float body_b, float prim_alpha,
                                       float parts_r, float parts_g, float parts_b,
                                       float parts_blend, const float parts_rect[4],
                                       const float prev_parts_rect[4], BlendMode blend) {
    if (blend == BlendMode::kAdditive) {
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    } else {
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }

    glUseProgram(prog_sprite_parts_);
    glBindVertexArray(quad_vao_);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, body_tex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, parts_tex);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D,
                  (has_prev && prev_parts_tex != 0) ? prev_parts_tex : transparent_tex_);

    glUniform4f(glGetUniformLocation(prog_sprite_parts_, "u_rect"), x, y, w, h);
    glUniform2f(glGetUniformLocation(prog_sprite_parts_, "u_origin"), ox, oy);
    glUniform2f(glGetUniformLocation(prog_sprite_parts_, "u_scale"), sx, sy);
    glUniform1f(glGetUniformLocation(prog_sprite_parts_, "u_rot_rad"),
                rot_deg * (std::numbers::pi_v<float> / 180.0F));
    glUniform4f(glGetUniformLocation(prog_sprite_parts_, "u_uv_rect"), u0, v0, u1, v1);
    glUniform2f(glGetUniformLocation(prog_sprite_parts_, "u_virtual"),
                static_cast<float>(kVirtualWidth), static_cast<float>(kVirtualHeight));

    glUniform1i(glGetUniformLocation(prog_sprite_parts_, "u_body_tex"), 0);
    glUniform1i(glGetUniformLocation(prog_sprite_parts_, "u_parts_tex"), 1);
    glUniform1i(glGetUniformLocation(prog_sprite_parts_, "u_prev_parts_tex"), 2);
    glUniform4fv(glGetUniformLocation(prog_sprite_parts_, "u_parts_rect"), 1, parts_rect);
    glUniform4fv(glGetUniformLocation(prog_sprite_parts_, "u_prev_parts_rect"), 1, prev_parts_rect);
    glUniform4f(glGetUniformLocation(prog_sprite_parts_, "u_body_color"), body_r, body_g, body_b,
                prim_alpha);
    glUniform4f(glGetUniformLocation(prog_sprite_parts_, "u_parts_color"), parts_r, parts_g,
                parts_b, parts_blend);
    glUniform1i(glGetUniformLocation(prog_sprite_parts_, "u_has_prev"), has_prev ? 1 : 0);

    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);
}

void GlesRenderer::DrawSnowLayer(const SnowLayerState& layer, uint32_t flake_tex, uint32_t flake_w,
                                 uint32_t flake_h) {
    if (!layer.active || layer.particles.empty() || layer.layer_alpha <= 0.001F) {
        return;
    }
    const int32_t num_frames =
        (layer.params.p6 > 1)
            ? layer.params.p6
            : std::max<int32_t>(1, static_cast<int32_t>(flake_w) /
                                       std::max<int32_t>(1, static_cast<int32_t>(flake_h)));
    std::vector<float> inst_data;
    inst_data.reserve(layer.particles.size() * 4U);
    for (const auto& pt : layer.particles) {
        inst_data.push_back(pt.x);
        inst_data.push_back(pt.y);
        inst_data.push_back(pt.size);
        inst_data.push_back(pt.alpha);
    }

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(prog_snow_);
    glBindVertexArray(quad_vao_);
    glBindBuffer(GL_ARRAY_BUFFER, snow_instance_vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(inst_data.size() * sizeof(float)),
                 inst_data.data(), GL_STREAM_DRAW);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glVertexAttribDivisor(2, 1);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, flake_tex != 0 ? flake_tex : white_tex_);
    glUniform2f(glGetUniformLocation(prog_snow_, "u_virtual"), static_cast<float>(kVirtualWidth),
                static_cast<float>(kVirtualHeight));
    glUniform1f(glGetUniformLocation(prog_snow_, "u_layer_alpha"), layer.layer_alpha);
    glUniform1f(glGetUniformLocation(prog_snow_, "u_num_frames"), static_cast<float>(num_frames));
    glUniform1i(glGetUniformLocation(prog_snow_, "u_tex"), 0);

    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(layer.particles.size()));
    glVertexAttribDivisor(2, 0);
    glDisableVertexAttribArray(2);
    glBindVertexArray(0);
}

void GlesRenderer::DrawSceneCommands(SceneState& scene, uint32_t external_video_tex_id,
                                     const float* video_st_matrix) {
    glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo_);
    glViewport(0, 0, kVirtualWidth, kVirtualHeight);
    glClearColor(0.0F, 0.0F, 0.0F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);

    const auto cmds = scene.BuildDrawList();
    for (const auto& cmd : cmds) {
        if (cmd.kind == PrimKind::kSprite && cmd.is_movie_slot) {
            if (external_video_tex_id != 0) {
                DrawTexturedQuad(prog_video_oes_, external_video_tex_id, true, cmd.x, cmd.y, cmd.w,
                                 cmd.h, 0.0F, 0.0F, 1.0F, 1.0F, cmd.ox, cmd.oy, cmd.rot_deg,
                                 cmd.scale_x, cmd.scale_y, 1.0F, 1.0F, 1.0F, cmd.alpha, cmd.blend,
                                 video_st_matrix);
            }
            continue;
        }
        if (cmd.kind == PrimKind::kSprite && cmd.image) {
            const uint32_t tex = GetOrUploadImage(
                cmd.asset_key + "#" + std::to_string(cmd.image->frame_index), *cmd.image);
            const float iw = static_cast<float>(cmd.image->width);
            const float ih = static_cast<float>(cmd.image->height);
            const float u0 = cmd.u / iw;
            const float v0 = cmd.v / ih;
            const float u1 = std::min(1.0F, (cmd.u + cmd.w) / iw);
            const float v1 = std::min(1.0F, (cmd.v + cmd.h) / ih);
            if (!cmd.parts_overlays.empty() && cmd.parts_overlays[0].image) {
                const auto& ov = cmd.parts_overlays[0];
                const uint32_t ptex = GetOrUploadImage(
                    ov.asset_key + "#" + std::to_string(ov.frame_index), *ov.image);
                uint32_t prev_ptex = 0;
                const bool has_prev =
                    ov.prev_image && ov.prev_frame_index >= 0 && ov.parts_blend < 1.0F;
                if (has_prev) {
                    prev_ptex = GetOrUploadImage(
                        ov.asset_key + "#" + std::to_string(ov.prev_frame_index), *ov.prev_image);
                }
                const float parts_rect[4] = {ov.offset_x / iw, ov.offset_y / ih, ov.width / iw,
                                             ov.height / ih};
                const float prev_parts_rect[4] = {
                    has_prev ? (ov.prev_offset_x / iw) : 0.0F,
                    has_prev ? (ov.prev_offset_y / ih) : 0.0F,
                    has_prev ? (ov.prev_width / iw) : 0.0F,
                    has_prev ? (ov.prev_height / ih) : 0.0F,
                };
                DrawSpriteWithParts(tex, ptex, prev_ptex, has_prev, cmd.x, cmd.y, cmd.w, cmd.h, u0,
                                    v0, u1, v1, cmd.ox, cmd.oy, cmd.rot_deg, cmd.scale_x,
                                    cmd.scale_y, cmd.tint_r, cmd.tint_g, cmd.tint_b, cmd.alpha,
                                    ov.tint_r, ov.tint_g, ov.tint_b, ov.parts_blend, parts_rect,
                                    prev_parts_rect, cmd.blend);
            } else {
                DrawTexturedQuad(prog_sprite_, tex, false, cmd.x, cmd.y, cmd.w, cmd.h, u0, v0, u1,
                                 v1, cmd.ox, cmd.oy, cmd.rot_deg, cmd.scale_x, cmd.scale_y,
                                 cmd.tint_r, cmd.tint_g, cmd.tint_b, cmd.alpha, cmd.blend);
            }
            continue;
        }
        if (cmd.kind == PrimKind::kParts && cmd.image) {
            const uint32_t tex =
                GetOrUploadImage(cmd.asset_key + "#" + std::to_string(cmd.frame_index), *cmd.image);
            const bool has_prev =
                cmd.prev_image && cmd.prev_frame_index >= 0 && cmd.parts_blend < 1.0F;
            if (has_prev) {
                const uint32_t ptex = GetOrUploadImage(
                    cmd.asset_key + "#" + std::to_string(cmd.prev_frame_index), *cmd.prev_image);
                static constexpr float kFullRect[4] = {0.0F, 0.0F, 1.0F, 1.0F};
                DrawSpriteWithParts(transparent_tex_, tex, ptex, true, cmd.x, cmd.y, cmd.w, cmd.h,
                                    0.0F, 0.0F, 1.0F, 1.0F, cmd.ox, cmd.oy, cmd.rot_deg,
                                    cmd.scale_x, cmd.scale_y, 1.0F, 1.0F, 1.0F, cmd.alpha,
                                    cmd.tint_r, cmd.tint_g, cmd.tint_b, cmd.parts_blend, kFullRect,
                                    kFullRect, cmd.blend);
            } else {
                DrawTexturedQuad(prog_sprite_, tex, false, cmd.x, cmd.y, cmd.w, cmd.h, 0.0F, 0.0F,
                                 1.0F, 1.0F, cmd.ox, cmd.oy, cmd.rot_deg, cmd.scale_x, cmd.scale_y,
                                 cmd.tint_r, cmd.tint_g, cmd.tint_b, cmd.alpha, cmd.blend);
            }
            continue;
        }
        if (cmd.kind == PrimKind::kTile) {
            DrawTexturedQuad(prog_sprite_, white_tex_, false, cmd.x, cmd.y, cmd.w, cmd.h, 0.0F,
                             0.0F, 1.0F, 1.0F, cmd.ox, cmd.oy, cmd.rot_deg, cmd.scale_x,
                             cmd.scale_y, static_cast<float>(cmd.tile_color.r) / 255.0F,
                             static_cast<float>(cmd.tile_color.g) / 255.0F,
                             static_cast<float>(cmd.tile_color.b) / 255.0F,
                             cmd.alpha * (static_cast<float>(cmd.tile_color.a) / 255.0F),
                             cmd.blend);
            continue;
        }
        if (cmd.kind == PrimKind::kText) {
            if (const TextBuffer* tb = scene.Text().PrepareSurface(cmd.slot_id)) {
                const uint32_t ttex = GetOrUploadTextBuffer(cmd.slot_id, *tb);
                if (ttex != 0) {
                    DrawTexturedQuad(prog_text_, ttex, false, cmd.x, cmd.y, cmd.w, cmd.h, 0.0F,
                                     0.0F, 1.0F, 1.0F, cmd.ox, cmd.oy, cmd.rot_deg, cmd.scale_x,
                                     cmd.scale_y, 1.0F, 1.0F, 1.0F, cmd.alpha, cmd.blend);
                }
            }
            continue;
        }
        if (cmd.kind == PrimKind::kSnow) {
            const uint32_t sidx =
                (cmd.slot_id >= 0 && static_cast<uint32_t>(cmd.slot_id) < kMaxSnowLayers)
                    ? static_cast<uint32_t>(cmd.slot_id)
                    : 0U;
            const auto& layer = scene.SnowLayer(sidx);
            uint32_t flake_tex = white_tex_;
            uint32_t flake_w = 1;
            uint32_t flake_h = 1;
            const int32_t gslot = (layer.params.p3 > 0) ? layer.params.p3 : layer.params.graph_slot;
            if (const GraphSlot* gs = scene.GetGraphSlot(gslot)) {
                if (gs->image) {
                    flake_tex = GetOrUploadImage(gs->canonical_key + "#0", *gs->image);
                    flake_w = gs->image->width;
                    flake_h = gs->image->height;
                }
            }
            DrawSnowLayer(layer, flake_tex, flake_w, flake_h);
        }
    }
}

void GlesRenderer::BlitTextureToScreen(uint32_t tex_id) {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, surface_w_, surface_h_);
    glClearColor(0.0F, 0.0F, 0.0F, 1.0F);
    glClear(GL_COLOR_BUFFER_BIT);

    glViewport(viewport_.x, viewport_.y, viewport_.width, viewport_.height);
    // Flip V when sampling FBO texture so top-down virtual space presents right-side up.
    DrawTexturedQuad(prog_sprite_, tex_id, false, 0.0F, 0.0F, static_cast<float>(kVirtualWidth),
                     static_cast<float>(kVirtualHeight), 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F,
                     1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, BlendMode::kNormal);
}

void GlesRenderer::RenderFrame(SceneState& scene, uint32_t external_video_tex_id,
                               const float* video_st_matrix) {
    if (!initialized_ || surface_w_ <= 0 || surface_h_ <= 0) {
        return;
    }

    // Ensure any visible resources deferred during fast-forward skip are decoded before GL upload.
    scene.MaterializeDeferredResources();

    auto& diss = scene.MutableDissolve();
    if (diss.mode >= 4 && diss.snapshot_pending) {
        // Snapshot the last actually presented frame BEFORE drawing the new scene's prims so
        // mask-wipe/crossfade dissolves never flash black or pop new UI early.
        const uint32_t src_fbo =
            (has_presented_frame_ && last_present_fbo_ != 0) ? last_present_fbo_ : scene_fbo_;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, prev_fbo_);
        glBlitFramebuffer(0, 0, kVirtualWidth, kVirtualHeight, 0, 0, kVirtualWidth, kVirtualHeight,
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
        diss.snapshot_pending = false;
    }

    DrawSceneCommands(scene, external_video_tex_id, video_st_matrix);

    uint32_t present_tex = scene_tex_;
    uint32_t present_fbo = scene_fbo_;

    if (diss.mode == 1 || diss.mode == 2 || diss.mode == 3) {
        // Solid-color curtain modes (Exe 0x436fc0):
        //   mode 1 = held solid curtain (alpha 1.0)
        //   mode 3 = fade-to-color (0.0 -> 1.0)
        //   mode 2 = fade-out from curtain (1.0 -> 0.0)
        float curtain_alpha = 1.0F;
        if (diss.mode == 3) {
            curtain_alpha = std::clamp(diss.progress, 0.0F, 1.0F);
        } else if (diss.mode == 2) {
            curtain_alpha = std::clamp(1.0F - diss.progress, 0.0F, 1.0F);
        }
        if (curtain_alpha > 0.001F) {
            glBindFramebuffer(GL_FRAMEBUFFER, scene_fbo_);
            glViewport(0, 0, kVirtualWidth, kVirtualHeight);
            DrawTexturedQuad(prog_sprite_, white_tex_, false, 0.0F, 0.0F,
                             static_cast<float>(kVirtualWidth), static_cast<float>(kVirtualHeight),
                             0.0F, 0.0F, 1.0F, 1.0F, 0.0F, 0.0F, 0.0F, 1.0F, 1.0F,
                             static_cast<float>(diss.curtain_color.r) / 255.0F,
                             static_cast<float>(diss.curtain_color.g) / 255.0F,
                             static_cast<float>(diss.curtain_color.b) / 255.0F, curtain_alpha,
                             BlendMode::kNormal);
        }
    } else if (diss.mode >= 4) {
        glBindFramebuffer(GL_FRAMEBUFFER, dissolve_fbo_);
        glViewport(0, 0, kVirtualWidth, kVirtualHeight);
        glUseProgram(prog_dissolve_);
        glBindVertexArray(quad_vao_);
        glDisable(GL_BLEND);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, prev_tex_);
        glUniform1i(glGetUniformLocation(prog_dissolve_, "u_prev_tex"), 0);

        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, scene_tex_);
        glUniform1i(glGetUniformLocation(prog_dissolve_, "u_curr_tex"), 1);

        int has_mask = 0;
        if ((diss.mode == 4 || diss.mode == 5) && diss.mask_image) {
            const uint32_t mtex =
                GetOrUploadImage("mask:" + diss.params.mask_path_cp932, *diss.mask_image);
            if (mtex != 0) {
                glActiveTexture(GL_TEXTURE2);
                glBindTexture(GL_TEXTURE_2D, mtex);
                glUniform1i(glGetUniformLocation(prog_dissolve_, "u_mask_tex"), 2);
                has_mask = 1;
            }
        }
        glUniform1i(glGetUniformLocation(prog_dissolve_, "u_has_mask"), has_mask);
        glUniform1f(glGetUniformLocation(prog_dissolve_, "u_progress"), diss.progress);
        glUniform1f(glGetUniformLocation(prog_dissolve_, "u_feather"), diss.feather);
        glUniform4f(glGetUniformLocation(prog_dissolve_, "u_rect"), 0.0F, 0.0F,
                    static_cast<float>(kVirtualWidth), static_cast<float>(kVirtualHeight));
        glUniform2f(glGetUniformLocation(prog_dissolve_, "u_origin"), 0.0F, 0.0F);
        glUniform2f(glGetUniformLocation(prog_dissolve_, "u_scale"), 1.0F, 1.0F);
        glUniform1f(glGetUniformLocation(prog_dissolve_, "u_rot_rad"), 0.0F);
        glUniform4f(glGetUniformLocation(prog_dissolve_, "u_uv_rect"), 0.0F, 1.0F, 1.0F, 0.0F);
        glUniform2f(glGetUniformLocation(prog_dissolve_, "u_virtual"),
                    static_cast<float>(kVirtualWidth), static_cast<float>(kVirtualHeight));

        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glEnable(GL_BLEND);
        glBindVertexArray(0);
        present_tex = dissolve_tex_;
        present_fbo = dissolve_fbo_;
    }

    last_present_fbo_ = present_fbo;
    has_presented_frame_ = true;
    BlitTextureToScreen(present_tex);
    scene.ClearRedrawFlag();
}

SaveThumbnail GlesRenderer::CaptureThumbnail(uint32_t out_w, uint32_t out_h) {
    SaveThumbnail thumb{};
    if (!initialized_ || out_w == 0 || out_h == 0) {
        return thumb;
    }

    uint32_t thumb_fbo = 0;
    uint32_t thumb_tex = 0;
    if (!CreateRgbaFbo(static_cast<int32_t>(out_w), static_cast<int32_t>(out_h), thumb_fbo,
                       thumb_tex)) {
        if (thumb_fbo != 0) glDeleteFramebuffers(1, &thumb_fbo);
        if (thumb_tex != 0) glDeleteTextures(1, &thumb_tex);
        return thumb;
    }

    // Blit upright from the last presented 1920x1080 FBO and flip rows on CPU (immune to Adreno
    // inverted-blit quirks) so thumb.rgba is guaranteed top-down opaque RGBA8 matching sprites!
    const uint32_t src_fbo =
        (has_presented_frame_ && last_present_fbo_ != 0) ? last_present_fbo_ : scene_fbo_;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, thumb_fbo);
    glBlitFramebuffer(0, 0, kVirtualWidth, kVirtualHeight, 0, 0, static_cast<GLint>(out_w),
                      static_cast<GLint>(out_h), GL_COLOR_BUFFER_BIT, GL_LINEAR);

    thumb.width = out_w;
    thumb.height = out_h;
    const size_t row_bytes = static_cast<size_t>(out_w) * 4U;
    thumb.rgba.resize(row_bytes * static_cast<size_t>(out_h));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, thumb_fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, static_cast<GLsizei>(out_w), static_cast<GLsizei>(out_h), GL_RGBA,
                 GL_UNSIGNED_BYTE, thumb.rgba.data());

    // OpenGL FBO row 0 is bottom of scene -> flip vertically to top-down RGBA8 & ensure alpha=255.
    std::vector<uint8_t> tmp_row(row_bytes);
    for (uint32_t y = 0; y < out_h / 2U; ++y) {
        uint8_t* top_row = thumb.rgba.data() + static_cast<size_t>(y) * row_bytes;
        uint8_t* bot_row = thumb.rgba.data() + static_cast<size_t>(out_h - 1U - y) * row_bytes;
        std::copy(top_row, top_row + row_bytes, tmp_row.begin());
        std::copy(bot_row, bot_row + row_bytes, top_row);
        std::copy(tmp_row.begin(), tmp_row.end(), bot_row);
    }
    for (size_t i = 3; i < thumb.rgba.size(); i += 4U) {
        thumb.rgba[i] = 255;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &thumb_fbo);
    glDeleteTextures(1, &thumb_tex);
    return thumb;
}

}  // namespace we

#endif  // __ANDROID__
