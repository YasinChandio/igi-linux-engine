#include <SDL2/SDL.h>
#include <GL/gl.h>
#include <GL/glu.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };
struct Tri  { uint16_t a = 0, b = 0, c = 0, mat = 0; };

struct AABB {
    float min_x = 1e30f, min_y = 1e30f, min_z = 1e30f;
    float max_x = -1e30f, max_y = -1e30f, max_z = -1e30f;
    void expand(float x, float y, float z) {
        if (x < min_x) { min_x = x; }
        if (y < min_y) { min_y = y; }
        if (z < min_z) { min_z = z; }
        if (x > max_x) { max_x = x; }
        if (y > max_y) { max_y = y; }
        if (z > max_z) { max_z = z; }
    }
};

struct MeshAsset {
    std::string name;
    std::vector<Vec3> verts;
    std::vector<Tri> tris;
    Vec3 world_offset{};
    AABB world_box;
    bool active = true;
    uint8_t r = 130, g = 165, b = 145;
    GLuint tex_id = 0;
};

struct EnemyGuard {
    Vec3 pos{};
    Vec3 home{};
    float yaw = 0.0f;
    int hp = 100;
    bool alive = true;
    float fire_cd = 1.5f;
    float patrol_phase = 0.0f;
};

struct TerrainPatch {
    uint32_t side = 0;
    float origin_x = 0.0f;
    float origin_z = 0.0f;
    float cell_size = 64.0f;
    float height_scale = 2.5f;
    std::vector<uint8_t> heights;
};

struct AudioEngine {
    SDL_AudioDeviceID dev = 0;
    bool ready = false;
    std::vector<uint8_t> hit_pcm;
    std::vector<uint8_t> amb_pcm;

    static std::vector<uint8_t> load_ilsf_pcm(const std::string& path) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) { return {}; }
        size_t sz = static_cast<size_t>(in.tellg());
        in.seekg(0);
        std::vector<uint8_t> buf(sz);
        if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
            return {};
        }
        if (sz <= 16u || std::memcmp(buf.data(), "ILSF", 4) != 0) { return {}; }
        return std::vector<uint8_t>(buf.begin() + 16, buf.end());
    }

    void init(const std::string& base_dir, int lvl) {
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) { return; }
        SDL_AudioSpec want{}, have{};
        want.freq = 22050;
        want.format = AUDIO_S16LSB;
        want.channels = 1;
        want.samples = 1024;
        dev = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
        if (dev > 0) {
            ready = true;
            SDL_PauseAudioDevice(dev, 0);
        }
        load_level_audio(base_dir, lvl);
    }

    void load_level_audio(const std::string& base_dir, int lvl) {
        std::string lvl_dir = base_dir + "/MISSIONS/location0/LEVEL" + std::to_string(lvl) + "/SOUNDS";
        amb_pcm = load_ilsf_pcm(lvl_dir + "/m" + std::to_string(lvl) + "_ambience.wav");
        if (amb_pcm.empty()) {
            amb_pcm = load_ilsf_pcm(lvl_dir + "/m" + std::to_string(lvl) + "_baseamb.wav");
        }
        std::string pre = (lvl < 10) ? ("0" + std::to_string(lvl)) : std::to_string(lvl);
        hit_pcm = load_ilsf_pcm(lvl_dir + "/_out" + pre + "_01.wav");
    }

    void play_hit() {
        if (!ready || dev == 0 || hit_pcm.empty()) { return; }
        size_t cap = std::min<size_t>(hit_pcm.size(), 22050u * 2u);
        SDL_QueueAudio(dev, hit_pcm.data(), static_cast<uint32_t>(cap));
    }

    void tick_ambience() {
        if (!ready || dev == 0 || amb_pcm.empty()) { return; }
        if (SDL_GetQueuedAudioSize(dev) < 44100u) {
            size_t cap = std::min<size_t>(amb_pcm.size(), 44100u * 2u);
            SDL_QueueAudio(dev, amb_pcm.data(), static_cast<uint32_t>(cap));
        }
    }

    void shutdown() {
        if (dev > 0) {
            SDL_CloseAudioDevice(dev);
            dev = 0;
        }
        ready = false;
    }
};

struct PlayerState {
    Vec3 pos{-260.0f, 140.0f, -260.0f};
    Vec3 vel{0.0f, 0.0f, 0.0f};
    Vec3 extract_pos{1800.0f, 0.0f, 1800.0f};
    float yaw = 45.0f;
    float pitch = -15.0f;
    float stand_eye = 24.0f;
    float crouch_eye = 12.0f;
    float eye_height = 24.0f;
    float radius = 14.0f;
    bool grounded = false;
    bool crouching = false;
    bool mouse_look = false;
    bool extracted = false;
    int hp = 100;
    int ammo = 30;
    int mag_size = 30;
    int score = 0;
    int shots = 0;
    int hits = 0;
    int wave = 1;
    float hit_flash = 0.0f;
    float recoil = 0.0f;
};

inline uint32_t rd_u32(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}

inline int32_t rd_i32(const uint8_t* p) {
    int32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}

inline uint16_t rd_u16(const uint8_t* p) {
    uint16_t v = 0;
    std::memcpy(&v, p, 2);
    return v;
}

inline int16_t rd_i16(const uint8_t* p) {
    int16_t v = 0;
    std::memcpy(&v, p, 2);
    return v;
}

inline float rd_f32(const uint8_t* p) {
    float v = 0.0f;
    std::memcpy(&v, p, 4);
    return v;
}

inline size_t align4(size_t n) {
    return (n + 3u) & ~static_cast<size_t>(3u);
}

inline std::string stem_of(const std::string& raw) {
    size_t sl = raw.find_last_of("/\\");
    std::string b = (sl == std::string::npos) ? raw : raw.substr(sl + 1);
    size_t dt = b.find_last_of('.');
    return (dt == std::string::npos) ? b : b.substr(0, dt);
}

inline Vec3 sub_v(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 cross_v(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float dot_v(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

std::vector<GLuint> load_loop_textures(const std::string& base_dir) {
    std::vector<GLuint> tex_ids;
    std::vector<std::string> candidates = {
        base_dir + "/COMMON/TEXTURES/FLARE00.TEX",
        base_dir + "/COMMON/TEXTURES/FLARE01.TEX",
        base_dir + "/COMMON/TEXTURES/FLARE02.TEX",
        base_dir + "/COMMON/TEXTURES/FLARE03.TEX",
        base_dir + "/COMMON/TEXTURES/FLARE04.TEX"
    };

    for (const auto& path : candidates) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) { continue; }
        size_t sz = static_cast<size_t>(in.tellg());
        in.seekg(0);
        std::vector<uint8_t> buf(sz);
        if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
            continue;
        }
        if (sz < 24u || std::memcmp(buf.data(), "LOOP", 4) != 0) { continue; }
        int32_t ver = rd_i32(buf.data() + 4u);
        if (ver != 2) { continue; }
        int32_t mode = rd_i32(buf.data() + 8u);
        int16_t lw = rd_i16(buf.data() + 16u);
        int16_t w = rd_i16(buf.data() + 18u);
        int16_t h = rd_i16(buf.data() + 20u);
        if (w <= 0 || h <= 0 || w > 1024 || h > 1024 || lw <= 0) { continue; }
        size_t pix_off = 24u;
        size_t row_bytes = static_cast<size_t>(lw);
        if (pix_off + row_bytes * static_cast<size_t>(h) > sz) { continue; }

        std::vector<uint8_t> rgba(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255u);
        for (int y = 0; y < h; ++y) {
            int gl_y = (h - 1) - y;
            const uint8_t* row = buf.data() + pix_off + static_cast<size_t>(y) * row_bytes;
            for (int x = 0; x < w; ++x) {
                uint8_t r = 200u, g = 200u, b = 200u, a = 255u;
                if (mode == 2 && static_cast<size_t>(x) * 2u + 1u < row_bytes) {
                    uint16_t px = rd_u16(row + static_cast<size_t>(x) * 2u);
                    b = static_cast<uint8_t>(((px & 0x1Fu) * 255u) / 31u);
                    g = static_cast<uint8_t>((((px >> 5) & 0x1Fu) * 255u) / 31u);
                    r = static_cast<uint8_t>((((px >> 10) & 0x1Fu) * 255u) / 31u);
                } else if ((mode == 3 || mode == 67) && static_cast<size_t>(x) * 4u + 3u < row_bytes) {
                    b = row[static_cast<size_t>(x) * 4u + 0u];
                    g = row[static_cast<size_t>(x) * 4u + 1u];
                    r = row[static_cast<size_t>(x) * 4u + 2u];
                    a = row[static_cast<size_t>(x) * 4u + 3u];
                }
                size_t di = (static_cast<size_t>(gl_y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4u;
                rgba[di + 0u] = r;
                rgba[di + 1u] = g;
                rgba[di + 2u] = b;
                rgba[di + 3u] = a;
            }
        }

        GLuint tid = 0;
        glGenTextures(1, &tid);
        glBindTexture(GL_TEXTURE_2D, tid);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
        if (tid != 0) {
            tex_ids.push_back(tid);
        }
    }
    return tex_ids;
}

void parse_mef_geom(const uint8_t* blob, size_t len, MeshAsset& out) {
    const uint8_t* v_ptr = nullptr;
    uint32_t v_sz = 0;
    const uint8_t* f_ptr = nullptr;
    uint32_t f_sz = 0;

    for (size_t off = 0; off + 16u <= len; off += 4u) {
        const char* t = reinterpret_cast<const char*>(blob + off);
        uint32_t sz = rd_u32(blob + off + 4u);
        uint32_t ver = rd_u32(blob + off + 8u);
        if (ver != 4u || sz == 0u || off + 16u + static_cast<size_t>(sz) > len) {
            continue;
        }
        if (std::memcmp(t, "XTVC", 4) == 0 && sz >= 16u) {
            v_ptr = blob + off + 16u;
            v_sz = sz;
        } else if (std::memcmp(t, "ECFC", 4) == 0 && sz >= 8u) {
            f_ptr = blob + off + 16u;
            f_sz = sz;
        }
    }
    if (!v_ptr || !f_ptr) { return; }

    size_t nv = v_sz / 16u;
    size_t nf = f_sz / 8u;
    out.verts.reserve(nv);
    for (size_t i = 0; i < nv; ++i) {
        const uint8_t* p = v_ptr + i * 16u;
        out.verts.push_back({rd_f32(p), rd_f32(p + 4u), rd_f32(p + 8u)});
    }
    out.tris.reserve(nf);
    for (size_t j = 0; j < nf; ++j) {
        const uint8_t* p = f_ptr + j * 8u;
        uint16_t a = rd_u16(p), b = rd_u16(p + 2u), c = rd_u16(p + 4u), m = rd_u16(p + 6u);
        if (a < nv && b < nv && c < nv && a != b && b != c && a != c) {
            out.tris.push_back({a, b, c, m});
        }
    }
}

std::unordered_map<std::string, size_t> load_dat_ranks(const std::string& dat_path) {
    std::unordered_map<std::string, size_t> ranks;
    std::ifstream in(dat_path);
    std::string tok;
    size_t r = 0;
    while (in >> tok) {
        if (tok.find('_') != std::string::npos && tok.size() >= 5 && ranks.find(tok) == ranks.end()) {
            ranks[tok] = r++;
        }
    }
    return ranks;
}

std::vector<TerrainPatch> load_terrain_hmp(const std::string& hmp_path) {
    std::vector<TerrainPatch> patches;
    std::ifstream in(hmp_path, std::ios::binary | std::ios::ate);
    if (!in) { return patches; }
    size_t sz = static_cast<size_t>(in.tellg());
    in.seekg(0);
    std::vector<uint8_t> buf(sz);
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
        return patches;
    }

    size_t pos = 0;
    int active_idx = 0;
    for (int i = 0; i < 256; ++i) {
        if (pos + 12u > sz) { break; }
        uint32_t side = rd_u32(buf.data() + pos + 8u);
        pos += 12u;
        if (side > 0u && side <= 256u) {
            size_t n = static_cast<size_t>(side + 1u) * static_cast<size_t>(side + 1u);
            if (pos + n > sz) { break; }
            TerrainPatch tp;
            tp.side = side;
            tp.origin_x = static_cast<float>(active_idx % 8) * 1024.0f - 512.0f;
            tp.origin_z = static_cast<float>(active_idx / 8) * 1024.0f - 512.0f;
            tp.heights.assign(buf.begin() + static_cast<std::ptrdiff_t>(pos),
                               buf.begin() + static_cast<std::ptrdiff_t>(pos + n));
            patches.push_back(std::move(tp));
            pos += n;
            ++active_idx;
        }
    }
    return patches;
}

float sample_terrain_y(const std::vector<TerrainPatch>& terrain, float wx, float wz) {
    for (const auto& tp : terrain) {
        float span = static_cast<float>(tp.side) * tp.cell_size;
        if (span <= 0.0f || tp.heights.empty()) { continue; }
        if (wx >= tp.origin_x && wx <= tp.origin_x + span &&
            wz >= tp.origin_z && wz <= tp.origin_z + span) {
            uint32_t gx = static_cast<uint32_t>(std::clamp(
                (wx - tp.origin_x) / tp.cell_size, 0.0f, static_cast<float>(tp.side)));
            uint32_t gz = static_cast<uint32_t>(std::clamp(
                (wz - tp.origin_z) / tp.cell_size, 0.0f, static_cast<float>(tp.side)));
            size_t idx = static_cast<size_t>(gz) * static_cast<size_t>(tp.side + 1u) + gx;
            if (idx < tp.heights.size()) {
                return static_cast<float>(tp.heights[idx]) * tp.height_scale;
            }
        }
    }
    return 0.0f;
}

std::vector<EnemyGuard> spawn_enemies(const std::vector<TerrainPatch>& terrain, int wave) {
    std::vector<EnemyGuard> guards;
    int count = 4 + std::min(wave * 2, 8);
    for (int i = 0; i < count; ++i) {
        float x = 220.0f + static_cast<float>(i % 4) * 380.0f;
        float z = 180.0f + static_cast<float>(i / 4) * 420.0f;
        float y = sample_terrain_y(terrain, x, z);
        EnemyGuard g;
        g.home = {x, y, z};
        g.pos = g.home;
        g.hp = 100;
        g.alive = true;
        g.fire_cd = 1.2f + static_cast<float>(i) * 0.25f;
        g.patrol_phase = static_cast<float>(i) * 1.1f;
        guards.push_back(g);
    }
    return guards;
}

bool load_level_assets(const std::string& base_dir, int lvl,
                       const std::vector<GLuint>& tex_ids,
                       std::vector<MeshAsset>& out_meshes,
                       std::vector<TerrainPatch>& out_terrain,
                       AABB& out_bounds) {
    std::string lvl_str = "LEVEL" + std::to_string(lvl);
    std::string res_path = base_dir + "/MISSIONS/location0/" + lvl_str + "/MODELS/" + lvl_str + ".RES";
    std::string dat_path = base_dir + "/MISSIONS/location0/" + lvl_str + "/" + lvl_str + ".DAT";
    std::string hmp_path = base_dir + "/MISSIONS/location0/" + lvl_str + "/TERRAIN/TERRAIN.HMP";

    std::ifstream in(res_path, std::ios::binary | std::ios::ate);
    if (!in) { return false; }
    size_t sz = static_cast<size_t>(in.tellg());
    in.seekg(0);
    std::vector<uint8_t> buf(sz);
    if (!in.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(sz))) {
        return false;
    }

    std::vector<MeshAsset> raw;
    std::string cur_name;
    size_t pos = 16u;
    while (pos + 16u <= sz) {
        const char* tag = reinterpret_cast<const char*>(buf.data() + pos);
        uint32_t u1 = rd_u32(buf.data() + pos + 4u);
        uint32_t u2 = rd_u32(buf.data() + pos + 8u);
        if (u2 == 4u && pos + 16u + static_cast<size_t>(u1) <= sz) {
            if (std::memcmp(tag, "NAME", 4) == 0) {
                const char* s = reinterpret_cast<const char*>(buf.data() + pos + 16u);
                cur_name.assign(s, strnlen(s, u1));
            } else if (std::memcmp(tag, "BODY", 4) == 0) {
                MeshAsset m;
                m.name = stem_of(cur_name);
                parse_mef_geom(buf.data() + pos + 16u, u1, m);
                if (!m.verts.empty() && !m.tris.empty()) {
                    raw.push_back(std::move(m));
                }
            }
            pos = align4(pos + 16u + static_cast<size_t>(u1));
        } else {
            pos += 4u;
        }
    }

    auto ranks = load_dat_ranks(dat_path);
    std::stable_sort(raw.begin(), raw.end(), [&](const MeshAsset& a, const MeshAsset& b) {
        auto ia = ranks.find(a.name);
        auto ib = ranks.find(b.name);
        size_t ra = (ia == ranks.end()) ? static_cast<size_t>(-1) : ia->second;
        size_t rb = (ib == ranks.end()) ? static_cast<size_t>(-1) : ib->second;
        return ra < rb;
    });

    out_terrain = load_terrain_hmp(hmp_path);
    out_meshes.clear();
    out_bounds = AABB{};
    const size_t cols = 16u;
    const float spacing = 320.0f;
    for (size_t i = 0; i < raw.size(); ++i) {
        float wx_off = static_cast<float>(i % cols) * spacing;
        float wz_off = static_cast<float>(i / cols) * spacing;
        float wy_off = sample_terrain_y(out_terrain, wx_off, wz_off);
        raw[i].world_offset = {wx_off, wy_off, wz_off};
        raw[i].r = static_cast<uint8_t>(85u + ((i * 53u) % 150u));
        raw[i].g = static_cast<uint8_t>(115u + ((i * 89u) % 125u));
        raw[i].b = static_cast<uint8_t>(105u + ((i * 127u) % 135u));
        if (!tex_ids.empty()) {
            raw[i].tex_id = tex_ids[i % tex_ids.size()];
        }
        for (const auto& v : raw[i].verts) {
            float wx = v.x + raw[i].world_offset.x;
            float wy = v.y + raw[i].world_offset.y;
            float wz = v.z + raw[i].world_offset.z;
            raw[i].world_box.expand(wx, wy, wz);
            out_bounds.expand(wx, wy, wz);
        }
        out_meshes.push_back(std::move(raw[i]));
    }

    return !out_meshes.empty();
}

Vec3 get_fwd(const PlayerState& p) {
    constexpr float deg2rad = 3.14159265358979323846f / 180.0f;
    float y = p.yaw * deg2rad;
    float pt = p.pitch * deg2rad;
    float cp = std::cos(pt);
    Vec3 d{std::sin(y) * cp, std::sin(pt), std::cos(y) * cp};
    float len = std::sqrt(dot_v(d, d));
    return (len > 1e-6f) ? Vec3{d.x / len, d.y / len, d.z / len} : Vec3{0.0f, 0.0f, 1.0f};
}

bool overlaps_xz_box(float x, float z, float rad, const AABB& b) {
    return (x + rad > b.min_x && x - rad < b.max_x &&
            z + rad > b.min_z && z - rad < b.max_z &&
            b.max_y - b.min_y > 12.0f);
}

bool ray_aabb_prepass(Vec3 orig, Vec3 dir, const AABB& b, float max_t) {
    float tmin = 0.05f;
    float tmax = max_t;
    const float o[3] = {orig.x, orig.y, orig.z};
    const float d[3] = {dir.x, dir.y, dir.z};
    const float bmin[3] = {b.min_x, b.min_y, b.min_z};
    const float bmax[3] = {b.max_x, b.max_y, b.max_z};
    for (int axis = 0; axis < 3; ++axis) {
        if (std::fabs(d[axis]) < 1e-7f) {
            if (o[axis] < bmin[axis] || o[axis] > bmax[axis]) { return false; }
        } else {
            float inv = 1.0f / d[axis];
            float t1 = (bmin[axis] - o[axis]) * inv;
            float t2 = (bmax[axis] - o[axis]) * inv;
            if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; }
            if (t1 > tmin) { tmin = t1; }
            if (t2 < tmax) { tmax = t2; }
            if (tmin > tmax) { return false; }
        }
    }
    return true;
}

void step_physics_and_moments(PlayerState& p, const std::vector<MeshAsset>& meshes,
                              const std::vector<TerrainPatch>& terrain,
                              std::vector<EnemyGuard>& guards, float dt) {
    dt = std::clamp(dt, 0.001f, 0.05f);
    if (p.hit_flash > 0.0f) {
        p.hit_flash = std::max(0.0f, p.hit_flash - dt * 3.0f);
    }
    if (p.recoil > 0.0f) {
        p.recoil = std::max(0.0f, p.recoil - dt * 8.0f);
    }

    float target_eye = p.crouching ? p.crouch_eye : p.stand_eye;
    p.eye_height += (target_eye - p.eye_height) * std::min(1.0f, dt * 14.0f);

    float ground_y = sample_terrain_y(terrain, p.pos.x, p.pos.z);
    constexpr float gravity = 440.0f;
    p.vel.y -= gravity * dt;
    p.pos.y += p.vel.y * dt;
    if (p.pos.y <= ground_y) {
        p.pos.y = ground_y;
        p.vel.y = 0.0f;
        p.grounded = true;
    } else {
        p.grounded = false;
    }

    float next_x = p.pos.x + p.vel.x * dt;
    bool blocked_x = false;
    for (const auto& m : meshes) {
        if (m.active && overlaps_xz_box(next_x, p.pos.z, p.radius, m.world_box)) {
            blocked_x = true;
            break;
        }
    }
    if (!blocked_x) { p.pos.x = next_x; }

    float next_z = p.pos.z + p.vel.z * dt;
    bool blocked_z = false;
    for (const auto& m : meshes) {
        if (m.active && overlaps_xz_box(p.pos.x, next_z, p.radius, m.world_box)) {
            blocked_z = true;
            break;
        }
    }
    if (!blocked_z) { p.pos.z = next_z; }

    float damp = std::exp(-10.0f * dt);
    p.vel.x *= damp;
    p.vel.z *= damp;

    for (auto& g : guards) {
        if (!g.alive) { continue; }
        g.patrol_phase += dt * 1.1f;
        g.pos.x = g.home.x + std::cos(g.patrol_phase) * 90.0f;
        g.pos.z = g.home.z + std::sin(g.patrol_phase) * 90.0f;
        g.pos.y = sample_terrain_y(terrain, g.pos.x, g.pos.z);
        g.fire_cd -= dt;
        float dx = p.pos.x - g.pos.x;
        float dz = p.pos.z - g.pos.z;
        float dist_sq = dx * dx + dz * dz;
        if (dist_sq < (900.0f * 900.0f) && g.fire_cd <= 0.0f && p.hp > 0) {
            g.fire_cd = 1.6f;
            p.hp = std::max(0, p.hp - 4);
            p.hit_flash = 0.65f;
        }
    }

    float ex = p.pos.x - p.extract_pos.x;
    float ez = p.pos.z - p.extract_pos.z;
    if (!p.extracted && (ex * ex + ez * ez) < (260.0f * 260.0f)) {
        p.extracted = true;
        p.score += 500;
        std::cout << "[MOMENT] Extraction zone reached! +500 bonus (score=" << p.score << ")\n";
    }
}

bool ray_tri_hit(Vec3 orig, Vec3 dir, Vec3 v0, Vec3 v1, Vec3 v2, float& t_out) {
    constexpr float eps = 1e-6f;
    Vec3 e1 = sub_v(v1, v0);
    Vec3 e2 = sub_v(v2, v0);
    Vec3 h = cross_v(dir, e2);
    float a = dot_v(e1, h);
    if (std::fabs(a) < eps) { return false; }
    float f = 1.0f / a;
    Vec3 s = sub_v(orig, v0);
    float u = f * dot_v(s, h);
    if (u < 0.0f || u > 1.0f) { return false; }
    Vec3 q = cross_v(s, e1);
    float v = f * dot_v(dir, q);
    if (v < 0.0f || u + v > 1.0f) { return false; }
    float t = f * dot_v(e2, q);
    if (t > 0.05f) {
        t_out = t;
        return true;
    }
    return false;
}

bool ray_guard_hit(Vec3 orig, Vec3 dir, const EnemyGuard& g, float& t_out) {
    AABB box;
    box.expand(g.pos.x - 18.0f, g.pos.y, g.pos.z - 18.0f);
    box.expand(g.pos.x + 18.0f, g.pos.y + 62.0f, g.pos.z + 18.0f);
    if (!ray_aabb_prepass(orig, dir, box, 4000.0f)) { return false; }
    float cx = (box.min_x + box.max_x) * 0.5f;
    float cy = (box.min_y + box.max_y) * 0.5f;
    float cz = (box.min_z + box.max_z) * 0.5f;
    float dx = cx - orig.x;
    float dy = cy - orig.y;
    float dz = cz - orig.z;
    t_out = std::sqrt(dx * dx + dy * dy + dz * dz);
    return t_out > 0.1f;
}

void fire_weapon(PlayerState& p, std::vector<MeshAsset>& meshes,
                 std::vector<EnemyGuard>& guards, AudioEngine& audio) {
    if (p.ammo <= 0) {
        p.ammo = p.mag_size;
        std::cout << "[RELOAD] Magazine reloaded (" << p.ammo << "/" << p.mag_size << ")\n";
        return;
    }
    --p.ammo;
    ++p.shots;
    p.recoil = 1.0f;

    Vec3 eye{p.pos.x, p.pos.y + p.eye_height, p.pos.z};
    Vec3 dir = get_fwd(p);
    float best_t = 1e30f;
    int best_m = -1;
    int best_g = -1;

    for (size_t gi = 0; gi < guards.size(); ++gi) {
        if (!guards[gi].alive) { continue; }
        float gt = 0.0f;
        if (ray_guard_hit(eye, dir, guards[gi], gt) && gt < best_t) {
            best_t = gt;
            best_g = static_cast<int>(gi);
            best_m = -1;
        }
    }

    for (size_t i = 0; i < meshes.size(); ++i) {
        if (!meshes[i].active) { continue; }
        if (!ray_aabb_prepass(eye, dir, meshes[i].world_box, best_t)) { continue; }
        for (const auto& t : meshes[i].tris) {
            Vec3 v0{meshes[i].verts[t.a].x + meshes[i].world_offset.x,
                    meshes[i].verts[t.a].y + meshes[i].world_offset.y,
                    meshes[i].verts[t.a].z + meshes[i].world_offset.z};
            Vec3 v1{meshes[i].verts[t.b].x + meshes[i].world_offset.x,
                    meshes[i].verts[t.b].y + meshes[i].world_offset.y,
                    meshes[i].verts[t.b].z + meshes[i].world_offset.z};
            Vec3 v2{meshes[i].verts[t.c].x + meshes[i].world_offset.x,
                    meshes[i].verts[t.c].y + meshes[i].world_offset.y,
                    meshes[i].verts[t.c].z + meshes[i].world_offset.z};
            float ht = 0.0f;
            if (ray_tri_hit(eye, dir, v0, v1, v2, ht) && ht < best_t) {
                best_t = ht;
                best_m = static_cast<int>(i);
                best_g = -1;
            }
        }
    }

    if (best_g >= 0) {
        EnemyGuard& g = guards[static_cast<size_t>(best_g)];
        g.hp -= 50;
        p.score += 150;
        ++p.hits;
        p.hit_flash = 1.0f;
        audio.play_hit();
        if (g.hp <= 0) {
            g.alive = false;
            p.score += 200;
        }
        std::cout << "[GL GUARD HIT] guard#" << best_g << " dist=" << best_t << " score=" << p.score << "\n";
    } else if (best_m >= 0) {
        MeshAsset& hit_mesh = meshes[static_cast<size_t>(best_m)];
        hit_mesh.active = false;
        p.score += 100;
        ++p.hits;
        p.hit_flash = 1.0f;
        audio.play_hit();
        std::cout << "[GL HIT] " << hit_mesh.name
                  << " dist=" << best_t << " score=" << p.score << "\n";
    }
}

void render_gl_scene(int w, int h, const PlayerState& p,
                     const std::vector<MeshAsset>& meshes,
                     const std::vector<TerrainPatch>& terrain,
                     const std::vector<EnemyGuard>& guards) {
    glViewport(0, 0, w, h);
    glClearColor(0.11f, 0.16f, 0.25f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(72.0, static_cast<double>(w) / static_cast<double>(h > 0 ? h : 1), 1.0, 14000.0);

    Vec3 eye{p.pos.x, p.pos.y + p.eye_height, p.pos.z};
    Vec3 fwd = get_fwd(p);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    gluLookAt(eye.x, eye.y, eye.z,
              eye.x + fwd.x, eye.y + fwd.y, eye.z + fwd.z,
              0.0, 1.0, 0.0);

    glBegin(GL_TRIANGLES);
    for (const auto& tp : terrain) {
        uint32_t stride = tp.side + 1u;
        for (uint32_t z = 0; z < tp.side; z += 2u) {
            for (uint32_t x = 0; x < tp.side; x += 2u) {
                uint32_t x1 = std::min(x + 2u, tp.side);
                uint32_t z1 = std::min(z + 2u, tp.side);
                float h00 = tp.heights[z * stride + x] * tp.height_scale;
                float h10 = tp.heights[z * stride + x1] * tp.height_scale;
                float h11 = tp.heights[z1 * stride + x1] * tp.height_scale;
                float h01 = tp.heights[z1 * stride + x] * tp.height_scale;

                float wx0 = tp.origin_x + static_cast<float>(x) * tp.cell_size;
                float wx1 = tp.origin_x + static_cast<float>(x1) * tp.cell_size;
                float wz0 = tp.origin_z + static_cast<float>(z) * tp.cell_size;
                float wz1 = tp.origin_z + static_cast<float>(z1) * tp.cell_size;

                float shade = std::clamp(0.28f + (h00 / 420.0f), 0.28f, 0.90f);
                glColor3f(0.24f * shade, 0.39f * shade, 0.25f * shade);
                glVertex3f(wx0, h00, wz0);
                glVertex3f(wx1, h10, wz0);
                glVertex3f(wx1, h11, wz1);

                glVertex3f(wx0, h00, wz0);
                glVertex3f(wx1, h11, wz1);
                glVertex3f(wx0, h01, wz1);
            }
        }
    }
    glEnd();

    for (const auto& m : meshes) {
        if (!m.active) { continue; }
        if (m.tex_id != 0) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, m.tex_id);
        } else {
            glDisable(GL_TEXTURE_2D);
        }
        float br = m.r / 255.0f;
        float bg = m.g / 255.0f;
        float bb = m.b / 255.0f;
        glBegin(GL_TRIANGLES);
        for (size_t ti = 0; ti < m.tris.size(); ++ti) {
            const auto& t = m.tris[ti];
            float lum = 0.68f + 0.32f * static_cast<float>(ti % 3u) * 0.5f;
            glColor3f(br * lum, bg * lum, bb * lum);
            glTexCoord2f(0.0f, 0.0f);
            glVertex3f(m.verts[t.a].x + m.world_offset.x,
                       m.verts[t.a].y + m.world_offset.y,
                       m.verts[t.a].z + m.world_offset.z);
            glTexCoord2f(1.0f, 0.0f);
            glVertex3f(m.verts[t.b].x + m.world_offset.x,
                       m.verts[t.b].y + m.world_offset.y,
                       m.verts[t.b].z + m.world_offset.z);
            glTexCoord2f(0.5f, 1.0f);
            glVertex3f(m.verts[t.c].x + m.world_offset.x,
                       m.verts[t.c].y + m.world_offset.y,
                       m.verts[t.c].z + m.world_offset.z);
        }
        glEnd();
    }
    glDisable(GL_TEXTURE_2D);

    glBegin(GL_TRIANGLES);
    for (const auto& g : guards) {
        if (!g.alive) { continue; }
        glColor3f(0.92f, 0.24f, 0.20f);
        float x0 = g.pos.x - 16.0f, x1 = g.pos.x + 16.0f;
        float z0 = g.pos.z - 16.0f, z1 = g.pos.z + 16.0f;
        float y0 = g.pos.y, y1 = g.pos.y + 58.0f;
        glVertex3f(x0, y0, g.pos.z);
        glVertex3f(x1, y0, g.pos.z);
        glVertex3f(g.pos.x, y1, g.pos.z);

        glColor3f(0.78f, 0.18f, 0.16f);
        glVertex3f(g.pos.x, y0, z0);
        glVertex3f(g.pos.x, y0, z1);
        glVertex3f(g.pos.x, y1, g.pos.z);
    }
    glEnd();

    glDisable(GL_DEPTH_TEST);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, static_cast<double>(w), static_cast<double>(h), 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    // Bottom HUD bars: HP (green/red) & Ammo (amber)
    float hp_w = std::clamp(static_cast<float>(p.hp), 0.0f, 100.0f) * 1.8f;
    glColor3f(0.10f, 0.12f, 0.15f);
    glBegin(GL_QUADS);
    glVertex2f(18.0f, static_cast<float>(h) - 38.0f);
    glVertex2f(202.0f, static_cast<float>(h) - 38.0f);
    glVertex2f(202.0f, static_cast<float>(h) - 18.0f);
    glVertex2f(18.0f, static_cast<float>(h) - 18.0f);
    glEnd();

    glColor3f(p.hp > 35 ? 0.18f : 0.90f, p.hp > 35 ? 0.82f : 0.20f, 0.25f);
    glBegin(GL_QUADS);
    glVertex2f(20.0f, static_cast<float>(h) - 36.0f);
    glVertex2f(20.0f + hp_w, static_cast<float>(h) - 36.0f);
    glVertex2f(20.0f + hp_w, static_cast<float>(h) - 20.0f);
    glVertex2f(20.0f, static_cast<float>(h) - 20.0f);
    glEnd();

    float ammo_w = (static_cast<float>(p.ammo) / static_cast<float>(std::max(1, p.mag_size))) * 140.0f;
    glColor3f(0.95f, 0.72f, 0.18f);
    glBegin(GL_QUADS);
    glVertex2f(220.0f, static_cast<float>(h) - 34.0f);
    glVertex2f(220.0f + ammo_w, static_cast<float>(h) - 34.0f);
    glVertex2f(220.0f + ammo_w, static_cast<float>(h) - 22.0f);
    glVertex2f(220.0f, static_cast<float>(h) - 22.0f);
    glEnd();

    if (p.hit_flash > 0.05f) {
        glColor3f(0.25f, 1.0f, 0.35f);
    } else {
        glColor3f(1.0f, 0.32f, 0.32f);
    }
    float cx = static_cast<float>(w) * 0.5f;
    float cy = static_cast<float>(h) * 0.5f;
    float spread = 10.0f + p.recoil * 12.0f;
    glLineWidth(2.0f);
    glBegin(GL_LINES);
    glVertex2f(cx - spread, cy);
    glVertex2f(cx + spread, cy);
    glVertex2f(cx, cy - spread);
    glVertex2f(cx, cy + spread);
    glEnd();
}

} // namespace

int main(int argc, char** argv) {
    const std::string base_dir = (argc > 1)
        ? argv[1]
        : "/mnt/f44efd64-411a-44cd-8a40-5b8b566002d3/ipcgames.com_IGI_1";
    int level_num = (argc > 2) ? std::stoi(argv[2]) : 1;

    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        std::cerr << "[igi_sdl_engine] SDL_Init error: " << SDL_GetError() << "\n";
        return 1;
    }

    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);

    int win_w = 1280, win_h = 720;
    SDL_Window* win = SDL_CreateWindow(
        "IGI-Linux OpenGL Engine",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, win_w, win_h,
        SDL_WINDOW_SHOWN | SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    SDL_GLContext gl_ctx = SDL_GL_CreateContext(win);
    if (!gl_ctx) {
        std::cerr << "[igi_sdl_engine] SDL_GL_CreateContext error: " << SDL_GetError() << "\n";
        SDL_DestroyWindow(win);
        SDL_Quit();
        return 1;
    }
    SDL_GL_SetSwapInterval(1);

    std::vector<GLuint> tex_ids = load_loop_textures(base_dir);
    std::vector<MeshAsset> meshes;
    std::vector<TerrainPatch> terrain;
    AABB bounds;
    if (!load_level_assets(base_dir, level_num, tex_ids, meshes, terrain, bounds)) {
        std::cerr << "[igi_sdl_engine] Failed loading LEVEL" << level_num << "\n";
        return 1;
    }

    AudioEngine audio;
    audio.init(base_dir, level_num);

    PlayerState player;
    std::vector<EnemyGuard> guards = spawn_enemies(terrain, player.wave);

    constexpr double target_frame_ms = 1000.0 / 60.0;
    auto prev_t = std::chrono::steady_clock::now();
    auto fps_t = prev_t;
    int frames = 0;
    bool running = true;

    while (running) {
        SDL_GetWindowSize(win, &win_w, &win_h);
        auto frame_start = std::chrono::steady_clock::now();
        float dt = std::chrono::duration<float>(frame_start - prev_t).count();
        prev_t = frame_start;

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) {
                running = false;
            } else if (ev.type == SDL_MOUSEMOTION && player.mouse_look) {
                player.yaw += static_cast<float>(ev.motion.xrel) * 0.18f;
                player.pitch = std::clamp(player.pitch - static_cast<float>(ev.motion.yrel) * 0.18f, -80.0f, 80.0f);
            } else if (ev.type == SDL_KEYDOWN) {
                SDL_Keycode k = ev.key.keysym.sym;
                if (k == SDLK_ESCAPE) {
                    running = false;
                } else if (k == SDLK_m) {
                    player.mouse_look = !player.mouse_look;
                    SDL_SetRelativeMouseMode(player.mouse_look ? SDL_TRUE : SDL_FALSE);
                } else if (k == SDLK_SPACE && player.grounded) {
                    player.vel.y = 185.0f;
                    player.grounded = false;
                } else if (k == SDLK_c) {
                    player.crouching = !player.crouching;
                } else if (k == SDLK_h) {
                    player.pos = {-260.0f, sample_terrain_y(terrain, -260.0f, -260.0f) + 20.0f, -260.0f};
                    player.vel = {0.0f, 0.0f, 0.0f};
                    player.yaw = 45.0f;
                    player.pitch = -15.0f;
                } else if (k == SDLK_r) {
                    for (auto& m : meshes) { m.active = true; }
                    player.pos = {-260.0f, sample_terrain_y(terrain, -260.0f, -260.0f) + 20.0f, -260.0f};
                    player.vel = {0.0f, 0.0f, 0.0f};
                    player.extracted = false;
                    player.hp = 100;
                    player.ammo = player.mag_size;
                    player.score = 0; player.shots = 0; player.hits = 0; ++player.wave;
                    guards = spawn_enemies(terrain, player.wave);
                } else if (k == SDLK_f) {
                    fire_weapon(player, meshes, guards, audio);
                } else if (k >= SDLK_1 && k <= SDLK_9) {
                    int nl = static_cast<int>(k - SDLK_0);
                    std::vector<MeshAsset> next_m;
                    std::vector<TerrainPatch> next_t;
                    AABB next_b;
                    if (load_level_assets(base_dir, nl, tex_ids, next_m, next_t, next_b)) {
                        meshes = std::move(next_m);
                        terrain = std::move(next_t);
                        bounds = next_b;
                        level_num = nl;
                        audio.load_level_audio(base_dir, level_num);
                        player.pos = {-260.0f, sample_terrain_y(terrain, -260.0f, -260.0f) + 20.0f, -260.0f};
                        player.vel = {0.0f, 0.0f, 0.0f};
                        player.extracted = false;
                        guards = spawn_enemies(terrain, player.wave);
                    }
                }
            } else if (ev.type == SDL_MOUSEBUTTONDOWN && ev.button.button == SDL_BUTTON_LEFT) {
                fire_weapon(player, meshes, guards, audio);
            }
        }

        const Uint8* keys = SDL_GetKeyboardState(nullptr);
        float turn_spd = 115.0f * dt;
        if (keys[SDL_SCANCODE_LEFT])  { player.yaw -= turn_spd; }
        if (keys[SDL_SCANCODE_RIGHT]) { player.yaw += turn_spd; }
        if (keys[SDL_SCANCODE_UP])    { player.pitch = std::clamp(player.pitch + turn_spd * 0.75f, -80.0f, 80.0f); }
        if (keys[SDL_SCANCODE_DOWN])  { player.pitch = std::clamp(player.pitch - turn_spd * 0.75f, -80.0f, 80.0f); }

        Vec3 fwd = get_fwd(player);
        Vec3 flat_fwd{fwd.x, 0.0f, fwd.z};
        float flen = std::sqrt(dot_v(flat_fwd, flat_fwd));
        if (flen > 1e-6f) { flat_fwd = {flat_fwd.x / flen, 0.0f, flat_fwd.z / flen}; }
        Vec3 right{flat_fwd.z, 0.0f, -flat_fwd.x};

        float move_accel = keys[SDL_SCANCODE_LSHIFT] ? 2400.0f : (player.crouching ? 950.0f : 1500.0f);
        if (keys[SDL_SCANCODE_W]) { player.vel.x += flat_fwd.x * move_accel * dt; player.vel.z += flat_fwd.z * move_accel * dt; }
        if (keys[SDL_SCANCODE_S]) { player.vel.x -= flat_fwd.x * move_accel * dt; player.vel.z -= flat_fwd.z * move_accel * dt; }
        if (keys[SDL_SCANCODE_D]) { player.vel.x += right.x * move_accel * dt;    player.vel.z += right.z * move_accel * dt; }
        if (keys[SDL_SCANCODE_A]) { player.vel.x -= right.x * move_accel * dt;    player.vel.z -= right.z * move_accel * dt; }

        step_physics_and_moments(player, meshes, terrain, guards, dt);
        audio.tick_ambience();
        render_gl_scene(win_w, win_h, player, meshes, terrain, guards);
        SDL_GL_SwapWindow(win);

        ++frames;
        auto now_fps = std::chrono::steady_clock::now();
        double elapsed_fps = std::chrono::duration<double, std::milli>(now_fps - fps_t).count();
        if (elapsed_fps >= 500.0) {
            double fps = (frames * 1000.0) / elapsed_fps;
            int alive_guards = 0;
            for (const auto& g : guards) { if (g.alive) { ++alive_guards; } }
            std::string title = "IGI-Linux GL L" + std::to_string(level_num) +
                " | FPS: " + std::to_string(static_cast<int>(std::round(fps))) +
                " | HP: " + std::to_string(player.hp) +
                " | Ammo: " + std::to_string(player.ammo) +
                " | Guards: " + std::to_string(alive_guards) +
                " | Score: " + std::to_string(player.score) +
                (player.extracted ? " | EXTRACTED" : " | ACTIVE");
            SDL_SetWindowTitle(win, title.c_str());
            frames = 0;
            fps_t = now_fps;
        }

        double frame_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frame_start).count();
        if (frame_ms < target_frame_ms) {
            std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(target_frame_ms - frame_ms));
        }
    }

    if (!tex_ids.empty()) {
        glDeleteTextures(static_cast<GLsizei>(tex_ids.size()), tex_ids.data());
    }
    audio.shutdown();
    SDL_SetRelativeMouseMode(SDL_FALSE);
    SDL_GL_DeleteContext(gl_ctx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
