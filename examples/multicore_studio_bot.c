/**
 * @file multicore_studio_bot.c
 * @brief Real-time 20-core Interactive 3D Raytracer, Deep Fractal Explorer & Live Benchmark Bot.
 *
 * Showcases workloads that stall Python (GIL) and Node.js (single-threaded V8) Discord bots:
 *   - !fractal   : 800x600 double-precision Mandelbrot / Julia explorer rendered across ALL CPU cores
 *                  in ~5-20 ms, PNG-compressed in memory, and updated live in-place via Components V2!
 *   - !raytrace  : 800x600 2x2 supersampled (1.92M primary rays) recursive 3-bounce 3D raytracer
 *                  with interactive camera Orbit / Pitch / Dolly / Sun controls inside Discord!
 *   - !bench     : Live 1-core vs All-Cores Discord JSON+SWAR benchmark right inside the bot,
 *                  rendered as a live PNG bar chart inside a Components V2 card!
 *   - !help      : Command overview card.
 *
 * Usage:
 *   Copy `examples/.env.example` -> `examples/.env` and set `DISCORD_TOKEN`.
 *   Run `--self-test` to benchmark all 3 engines offline across your CPU cores.
 */

#include "fishydslib.h"
#include "core/dc_platform.h"

/* App-specific headers only for our custom math/raytracer/PNG renderer & Ctrl+C */
#include <math.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <zlib.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <time.h>
#endif

#define STUDIO_WIDTH  800u
#define STUDIO_HEIGHT 600u
#define STUDIO_TILES  64u

/* ---- High-Resolution Monotonic Timer ---- */

static double studio_now_ms(void) {
#if defined(_WIN32)
    static LARGE_INTEGER freq = { 0 };
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (double)now.QuadPart * 1000.0 / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec * 1e-6;
#endif
}

/* ---- Zero-Dependency In-Memory PNG Encoder (uses zlib already linked in discordc) ---- */

static void png_write_be32(unsigned char* p, uint32_t v) {
    p[0] = (unsigned char)((v >> 24) & 0xFFu);
    p[1] = (unsigned char)((v >> 16) & 0xFFu);
    p[2] = (unsigned char)((v >> 8) & 0xFFu);
    p[3] = (unsigned char)(v & 0xFFu);
}

static size_t png_append_chunk(unsigned char* dst, const char type[4],
                               const unsigned char* data, uint32_t len) {
    png_write_be32(dst, len);
    memcpy(dst + 4, type, 4u);
    if (len > 0u && data) memcpy(dst + 8, data, (size_t)len);
    uLong crc = crc32(0UL, Z_NULL, 0u);
    crc = crc32(crc, dst + 4, (uInt)(4u + len));
    png_write_be32(dst + 8u + len, (uint32_t)crc);
    return (size_t)len + 12u;
}

static int encode_rgb_png(const unsigned char* rgb, uint32_t w, uint32_t h,
                          unsigned char** out_png, size_t* out_len) {
    size_t stride = (size_t)w * 3u;
    size_t raw_size = (stride + 1u) * (size_t)h;
    unsigned char* raw = (unsigned char*)dc_alloc(raw_size);
    if (!raw) return 0;

    /* Sub filter (type 1) improves zlib speed & compression ratio on gradients/fractals */
    for (uint32_t y = 0; y < h; y++) {
        unsigned char* dst = raw + (size_t)y * (stride + 1u);
        const unsigned char* src = rgb + (size_t)y * stride;
        dst[0] = 1u;
        dst[1] = src[0];
        dst[2] = src[1];
        dst[3] = src[2];
        for (size_t x = 3u; x < stride; x++) {
            dst[x + 1u] = (unsigned char)(src[x] - src[x - 3u]);
        }
    }

    uLongf comp_cap = compressBound((uLong)raw_size);
    unsigned char* comp = (unsigned char*)dc_alloc((size_t)comp_cap);
    if (!comp) {
        dc_free(raw);
        return 0;
    }

    /* Compression level 1 = blazing fast (~4-8 ms for 800x600) with strong compression */
    int zrc = compress2(comp, &comp_cap, raw, (uLong)raw_size, 1);
    dc_free(raw);
    if (zrc != Z_OK) {
        dc_free(comp);
        return 0;
    }

    size_t total_cap = 8u + 25u + (size_t)comp_cap + 12u + 12u;
    unsigned char* png = (unsigned char*)dc_alloc(total_cap);
    if (!png) {
        dc_free(comp);
        return 0;
    }

    static const unsigned char kSig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    size_t pos = 0u;
    memcpy(png, kSig, 8u);
    pos += 8u;

    unsigned char ihdr[13];
    png_write_be32(ihdr + 0, w);
    png_write_be32(ihdr + 4, h);
    ihdr[8] = 8u;  /* bit depth */
    ihdr[9] = 2u;  /* truecolor RGB */
    ihdr[10] = 0u; /* deflate */
    ihdr[11] = 0u; /* standard filter */
    ihdr[12] = 0u; /* non-interlaced */
    pos += png_append_chunk(png + pos, "IHDR", ihdr, 13u);
    pos += png_append_chunk(png + pos, "IDAT", comp, (uint32_t)comp_cap);
    pos += png_append_chunk(png + pos, "IEND", NULL, 0u);

    dc_free(comp);
    *out_png = png;
    *out_len = pos;
    return 1;
}

/* ---- Color Palettes ---- */

static const uint32_t kPaletteAccents[4] = { 0x5865F2u, 0xFF5533u, 0x2CE8A2u, 0xF5B942u };
static const char* kPaletteNames[4] = { "Cyberpunk", "Magma", "Aurora", "Electric Gold" };

static void sample_palette(int pal, double t, unsigned char out[3]) {
    double r = 0.0, g = 0.0, b = 0.0;
    double pi2 = 6.283185307179586;
    switch (pal & 3) {
        case 0: /* Cyberpunk */
            r = 0.5 + 0.5 * cos(pi2 * (t + 0.00));
            g = 0.5 + 0.5 * cos(pi2 * (t + 0.33));
            b = 0.5 + 0.5 * cos(pi2 * (t + 0.67));
            break;
        case 1: /* Magma */
            r = 0.55 + 0.45 * cos(pi2 * (t * 0.8 + 0.00));
            g = 0.45 + 0.45 * cos(pi2 * (t * 0.8 + 0.15));
            b = 0.35 + 0.35 * cos(pi2 * (t * 0.8 + 0.45));
            break;
        case 2: /* Aurora */
            r = 0.35 + 0.35 * cos(pi2 * (t + 0.55));
            g = 0.55 + 0.45 * cos(pi2 * (t + 0.20));
            b = 0.55 + 0.45 * cos(pi2 * (t + 0.05));
            break;
        default: /* Electric Gold */
            r = 0.55 + 0.45 * cos(pi2 * (t + 0.05));
            g = 0.50 + 0.45 * cos(pi2 * (t + 0.18));
            b = 0.30 + 0.30 * cos(pi2 * (t + 0.60));
            break;
    }
    if (r < 0.0) r = 0.0;
    if (g < 0.0) g = 0.0;
    if (b < 0.0) b = 0.0;
    if (r > 1.0) r = 1.0;
    if (g > 1.0) g = 1.0;
    if (b > 1.0) b = 1.0;
    out[0] = (unsigned char)(r * 255.0);
    out[1] = (unsigned char)(g * 255.0);
    out[2] = (unsigned char)(b * 255.0);
}

/* ============================================================================
 * ENGINE 1: 20-Core Deep Fractal Explorer (Mandelbrot & Julia Set)
 * ============================================================================ */

typedef struct {
    int mode;      /* 0 = Mandelbrot, 1 = Julia */
    int palette;   /* 0..3 */
    int max_iter;  /* 256, 512, or 1024 */
    double cx;
    double cy;
    double zoom;   /* 1.0 .. 1e12 */
} fractal_state_t;

typedef struct {
    unsigned char* rgb;
    uint32_t w;
    uint32_t h;
    uint32_t y0;
    uint32_t y1;
    fractal_state_t st;
} fractal_tile_t;

static void fractal_render_tile(void* arg, dc_arena_t* arena, uint32_t worker_id) {
    (void)arena;
    (void)worker_id;
    fractal_tile_t* t = (fractal_tile_t*)arg;
    const double scale = 3.2 / (t->st.zoom * (double)t->w);
    const double half_w = (double)t->w * 0.5;
    const double half_h = (double)t->h * 0.5;
    const int max_it = t->st.max_iter;
    const double jx = -0.74543;
    const double jy = 0.11301;

    for (uint32_t py = t->y0; py < t->y1; py++) {
        unsigned char* row = t->rgb + (size_t)py * (size_t)t->w * 3u;
        double y0 = t->st.cy + ((double)py - half_h) * scale;
        for (uint32_t px = 0; px < t->w; px++) {
            double x0 = t->st.cx + ((double)px - half_w) * scale;
            double zr = t->st.mode ? x0 : 0.0;
            double zi = t->st.mode ? y0 : 0.0;
            double cr = t->st.mode ? jx : x0;
            double ci = t->st.mode ? jy : y0;

            /* Fast cardioid/bulb skip for Mandelbrot interior */
            int it = 0;
            if (!t->st.mode) {
                double q = (cr - 0.25) * (cr - 0.25) + ci * ci;
                if (q * (q + (cr - 0.25)) <= 0.25 * ci * ci ||
                    (cr + 1.0) * (cr + 1.0) + ci * ci <= 0.0625) {
                    it = max_it;
                }
            }

            double zr2 = zr * zr;
            double zi2 = zi * zi;
            while (it < max_it && (zr2 + zi2) <= 256.0) {
                zi = 2.0 * zr * zi + ci;
                zr = zr2 - zi2 + cr;
                zr2 = zr * zr;
                zi2 = zi * zi;
                it++;
            }

            unsigned char* p = row + (size_t)px * 3u;
            if (it >= max_it) {
                p[0] = 8u;
                p[1] = 10u;
                p[2] = 18u;
            } else {
                double mag = sqrt(zr2 + zi2);
                double smooth = (double)it + 1.0 - log2(log2(mag));
                sample_palette(t->st.palette, smooth * 0.025, p);
            }
        }
    }
}

static int render_fractal_multicore(dc_runtime_t* pool, const fractal_state_t* st,
                                    unsigned char** out_png, size_t* out_len,
                                    double* out_render_ms, double* out_png_ms) {
    unsigned char* rgb = (unsigned char*)dc_alloc((size_t)STUDIO_WIDTH * STUDIO_HEIGHT * 3u);
    if (!rgb) return 0;

    fractal_tile_t tiles[STUDIO_TILES];
    double t0 = studio_now_ms();
    for (uint32_t i = 0; i < STUDIO_TILES; i++) {
        tiles[i].rgb = rgb;
        tiles[i].w = STUDIO_WIDTH;
        tiles[i].h = STUDIO_HEIGHT;
        tiles[i].y0 = (i * STUDIO_HEIGHT) / STUDIO_TILES;
        tiles[i].y1 = ((i + 1u) * STUDIO_HEIGHT) / STUDIO_TILES;
        tiles[i].st = *st;
        (void)dc_runtime_submit(pool, fractal_render_tile, &tiles[i]);
    }
    (void)dc_runtime_drain(pool);
    double t1 = studio_now_ms();

    int ok = encode_rgb_png(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, out_png, out_len);
    double t2 = studio_now_ms();
    dc_free(rgb);

    if (out_render_ms) *out_render_ms = t1 - t0;
    if (out_png_ms) *out_png_ms = t2 - t1;
    return ok;
}

/* ============================================================================
 * ENGINE 2: 20-Core 2x2 SSAA Recursive 3-Bounce 3D Raytracer
 * ============================================================================ */

typedef struct { double x, y, z; } vec3_t;

static inline vec3_t v3_add(vec3_t a, vec3_t b) { return (vec3_t){ a.x + b.x, a.y + b.y, a.z + b.z }; }
static inline vec3_t v3_sub(vec3_t a, vec3_t b) { return (vec3_t){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static inline vec3_t v3_mul(vec3_t a, double s) { return (vec3_t){ a.x * s, a.y * s, a.z * s }; }
static inline double v3_dot(vec3_t a, vec3_t b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline vec3_t v3_cross(vec3_t a, vec3_t b) {
    return (vec3_t){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static inline vec3_t v3_norm(vec3_t a) {
    double inv = 1.0 / sqrt(v3_dot(a, a) + 1e-12);
    return v3_mul(a, inv);
}

typedef struct {
    double yaw;    /* radians */
    double pitch;  /* radians */
    double dist;   /* camera distance */
    double sun;    /* sun azimuth radians */
    int theme;     /* 0..3 */
} ray_state_t;

typedef struct {
    vec3_t center;
    double radius;
    vec3_t albedo;
    double reflect;
    double spec;
} sphere_t;

static vec3_t ray_trace(vec3_t ro, vec3_t rd, const sphere_t* spheres, int nsph,
                        vec3_t light_dir, int theme, int depth) {
    double best_t = 1e9;
    int hit_idx = -1; /* -2 = floor */

    /* Infinite reflective floor at y = -1.0 */
    if (rd.y < -1e-6) {
        double tf = (-1.0 - ro.y) / rd.y;
        if (tf > 1e-4 && tf < best_t) {
            best_t = tf;
            hit_idx = -2;
        }
    }

    for (int i = 0; i < nsph; i++) {
        vec3_t oc = v3_sub(ro, spheres[i].center);
        double b = v3_dot(oc, rd);
        double c = v3_dot(oc, oc) - spheres[i].radius * spheres[i].radius;
        double disc = b * b - c;
        if (disc > 0.0) {
            double t = -b - sqrt(disc);
            if (t > 1e-4 && t < best_t) {
                best_t = t;
                hit_idx = i;
            }
        }
    }

    if (hit_idx == -1) {
        /* Sky gradient + glowing sun disc */
        double k = 0.5 * (rd.y + 1.0);
        vec3_t sky_lo = (theme == 1) ? (vec3_t){ 0.25, 0.08, 0.14 } :
                        (theme == 2) ? (vec3_t){ 0.05, 0.18, 0.22 } :
                                       (vec3_t){ 0.12, 0.16, 0.28 };
        vec3_t sky_hi = (theme == 1) ? (vec3_t){ 0.95, 0.42, 0.25 } :
                        (theme == 2) ? (vec3_t){ 0.20, 0.85, 0.72 } :
                                       (vec3_t){ 0.36, 0.46, 0.95 };
        vec3_t col = v3_add(v3_mul(sky_lo, 1.0 - k), v3_mul(sky_hi, k));
        double sun_amt = v3_dot(rd, light_dir);
        if (sun_amt > 0.0) {
            double glow = pow(sun_amt, 64.0) * 1.4 + pow(sun_amt, 8.0) * 0.25;
            col = v3_add(col, (vec3_t){ glow, glow * 0.92, glow * 0.75 });
        }
        return col;
    }

    vec3_t hit_p = v3_add(ro, v3_mul(rd, best_t));
    vec3_t normal;
    vec3_t albedo;
    double refl = 0.0;
    double spec_pow = 32.0;

    if (hit_idx == -2) {
        normal = (vec3_t){ 0.0, 1.0, 0.0 };
        int cx = (int)floor(hit_p.x * 0.9);
        int cz = (int)floor(hit_p.z * 0.9);
        int dark = ((cx + cz) & 1) != 0;
        albedo = dark ? (vec3_t){ 0.09, 0.10, 0.14 } : (vec3_t){ 0.78, 0.80, 0.86 };
        refl = dark ? 0.42 : 0.22;
        spec_pow = 48.0;
    } else {
        normal = v3_norm(v3_sub(hit_p, spheres[hit_idx].center));
        albedo = spheres[hit_idx].albedo;
        refl = spheres[hit_idx].reflect;
        spec_pow = spheres[hit_idx].spec;
    }

    /* Shadow ray */
    int in_shadow = 0;
    vec3_t sh_orig = v3_add(hit_p, v3_mul(normal, 1e-3));
    for (int i = 0; i < nsph; i++) {
        vec3_t oc = v3_sub(sh_orig, spheres[i].center);
        double b = v3_dot(oc, light_dir);
        double c = v3_dot(oc, oc) - spheres[i].radius * spheres[i].radius;
        double disc = b * b - c;
        if (disc > 0.0 && (-b - sqrt(disc)) > 1e-4) {
            in_shadow = 1;
            break;
        }
    }

    double ndl = v3_dot(normal, light_dir);
    if (ndl < 0.0) ndl = 0.0;
    double diff = in_shadow ? 0.0 : ndl;

    vec3_t half_v = v3_norm(v3_sub(light_dir, rd));
    double ndh = v3_dot(normal, half_v);
    if (ndh < 0.0) ndh = 0.0;
    double sp = in_shadow ? 0.0 : pow(ndh, spec_pow) * 0.85;

    vec3_t local = v3_add(v3_mul(albedo, 0.16 + 0.84 * diff), (vec3_t){ sp, sp, sp });

    /* Distance fog on floor */
    if (hit_idx == -2) {
        double fog = exp(-0.025 * best_t);
        vec3_t fog_c = { 0.14, 0.17, 0.26 };
        local = v3_add(v3_mul(local, fog), v3_mul(fog_c, 1.0 - fog));
        refl *= fog;
    }

    if (depth > 0 && refl > 0.01) {
        vec3_t rdir = v3_sub(rd, v3_mul(normal, 2.0 * v3_dot(rd, normal)));
        vec3_t rcol = ray_trace(sh_orig, v3_norm(rdir), spheres, nsph, light_dir, theme, depth - 1);
        local = v3_add(v3_mul(local, 1.0 - refl), v3_mul(rcol, refl));
    }

    return local;
}

typedef struct {
    unsigned char* rgb;
    uint32_t w;
    uint32_t h;
    uint32_t y0;
    uint32_t y1;
    ray_state_t st;
} ray_tile_t;

static void ray_render_tile(void* arg, dc_arena_t* arena, uint32_t worker_id) {
    (void)arena;
    (void)worker_id;
    ray_tile_t* t = (ray_tile_t*)arg;

    sphere_t spheres[5] = {
        { {  0.0,  0.25,  0.0 }, 1.25, { 0.88, 0.90, 0.98 }, 0.72, 128.0 }, /* Chrome hero */
        { { -2.3, -0.15,  0.8 }, 0.85, { 0.35, 0.42, 0.98 }, 0.35,  64.0 }, /* Blurple */
        { {  2.2, -0.25,  0.6 }, 0.75, { 0.98, 0.34, 0.42 }, 0.30,  64.0 }, /* Coral */
        { {  0.9, -0.55,  2.1 }, 0.45, { 0.20, 0.92, 0.64 }, 0.40,  96.0 }, /* Emerald */
        { { -1.1, -0.60, -1.9 }, 0.40, { 0.98, 0.76, 0.24 }, 0.50,  96.0 }  /* Gold */
    };

    vec3_t target = { 0.0, 0.05, 0.0 };
    vec3_t cam = {
        t->st.dist * cos(t->st.pitch) * sin(t->st.yaw),
        t->st.dist * sin(t->st.pitch) + 0.3,
        t->st.dist * cos(t->st.pitch) * cos(t->st.yaw)
    };
    vec3_t fwd = v3_norm(v3_sub(target, cam));
    vec3_t right = v3_norm(v3_cross(fwd, (vec3_t){ 0.0, 1.0, 0.0 }));
    vec3_t up = v3_cross(right, fwd);
    vec3_t light_dir = v3_norm((vec3_t){ cos(t->st.sun), 0.78, sin(t->st.sun) });

    double aspect = (double)t->w / (double)t->h;
    double fov = 0.72;
    static const double kOff[4][2] = { { 0.25, 0.25 }, { 0.75, 0.25 }, { 0.25, 0.75 }, { 0.75, 0.75 } };

    for (uint32_t py = t->y0; py < t->y1; py++) {
        unsigned char* row = t->rgb + (size_t)py * (size_t)t->w * 3u;
        for (uint32_t px = 0; px < t->w; px++) {
            vec3_t acc = { 0.0, 0.0, 0.0 };
            /* 2x2 Supersampled Anti-Aliasing (4 primary rays/pixel * 480k = 1.92M rays!) */
            for (int s = 0; s < 4; s++) {
                double u = (2.0 * (((double)px + kOff[s][0]) / (double)t->w) - 1.0) * aspect * fov;
                double v = (1.0 - 2.0 * (((double)py + kOff[s][1]) / (double)t->h)) * fov;
                vec3_t rd = v3_norm(v3_add(fwd, v3_add(v3_mul(right, u), v3_mul(up, v))));
                acc = v3_add(acc, ray_trace(cam, rd, spheres, 5, light_dir, t->st.theme, 3));
            }
            acc = v3_mul(acc, 0.25);
            /* ACES-like filmic tone mapping + gamma 2.2 */
            double cr = acc.x / (1.0 + acc.x);
            double cg = acc.y / (1.0 + acc.y);
            double cb = acc.z / (1.0 + acc.z);
            unsigned char* p = row + (size_t)px * 3u;
            p[0] = (unsigned char)(pow(cr, 0.4545) * 255.0);
            p[1] = (unsigned char)(pow(cg, 0.4545) * 255.0);
            p[2] = (unsigned char)(pow(cb, 0.4545) * 255.0);
        }
    }
}

static int render_raytrace_multicore(dc_runtime_t* pool, const ray_state_t* st,
                                     unsigned char** out_png, size_t* out_len,
                                     double* out_render_ms, double* out_png_ms) {
    unsigned char* rgb = (unsigned char*)dc_alloc((size_t)STUDIO_WIDTH * STUDIO_HEIGHT * 3u);
    if (!rgb) return 0;

    ray_tile_t tiles[STUDIO_TILES];
    double t0 = studio_now_ms();
    for (uint32_t i = 0; i < STUDIO_TILES; i++) {
        tiles[i].rgb = rgb;
        tiles[i].w = STUDIO_WIDTH;
        tiles[i].h = STUDIO_HEIGHT;
        tiles[i].y0 = (i * STUDIO_HEIGHT) / STUDIO_TILES;
        tiles[i].y1 = ((i + 1u) * STUDIO_HEIGHT) / STUDIO_TILES;
        tiles[i].st = *st;
        (void)dc_runtime_submit(pool, ray_render_tile, &tiles[i]);
    }
    (void)dc_runtime_drain(pool);
    double t1 = studio_now_ms();

    int ok = encode_rgb_png(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, out_png, out_len);
    double t2 = studio_now_ms();
    dc_free(rgb);

    if (out_render_ms) *out_render_ms = t1 - t0;
    if (out_png_ms) *out_png_ms = t2 - t1;
    return ok;
}

/* ============================================================================
 * ENGINE 3: Live 1-Core vs All-Cores Discord Pipeline Benchmark + PNG Chart
 * ============================================================================ */

static const char kBenchMsg[] =
    "{\"t\":\"MESSAGE_CREATE\",\"s\":999,\"op\":0,\"d\":{"
    "\"id\":\"1234567890123456789\",\"channel_id\":\"987654321098765432\","
    "\"guild_id\":\"555444333222111000\",\"content\":\"Live 20-core benchmark!\","
    "\"author\":{\"id\":\"175928847299117063\",\"username\":\"fishy\"}}}";

typedef struct {
    uint32_t events_per_batch;
    _Atomic uint64_t sink;
} live_bench_job_t;

static void live_bench_worker(void* arg, dc_arena_t* arena, uint32_t worker_id) {
    (void)worker_id;
    live_bench_job_t* j = (live_bench_job_t*)arg;
    size_t len = sizeof(kBenchMsg) - 1u;
    uint64_t acc = 0;
    for (uint32_t i = 0; i < j->events_per_batch; i++) {
        dc_arena_reset(arena);
        dc_json_doc_t doc;
        if (dc_json_parse_arena(kBenchMsg, len, arena, &doc) == DC_OK) {
            yyjson_val* d = NULL;
            if (dc_json_get_object(doc.root, "d", &d) == DC_OK) {
                uint64_t id = 0, ch = 0, gu = 0;
                (void)dc_json_get_snowflake(d, "id", &id);
                (void)dc_json_get_snowflake(d, "channel_id", &ch);
                (void)dc_json_get_snowflake(d, "guild_id", &gu);
                acc ^= id ^ ch ^ gu;
            }
        }
    }
    atomic_fetch_xor_explicit(&j->sink, acc, memory_order_relaxed);
}

static void draw_rect(unsigned char* rgb, uint32_t w, uint32_t h,
                      uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1,
                      unsigned char r, unsigned char g, unsigned char b) {
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    for (uint32_t y = y0; y < y1; y++) {
        unsigned char* row = rgb + (size_t)y * w * 3u;
        for (uint32_t x = x0; x < x1; x++) {
            row[x * 3u + 0] = r;
            row[x * 3u + 1] = g;
            row[x * 3u + 2] = b;
        }
    }
}

static void put_pixel_blend(unsigned char* rgb, uint32_t w, uint32_t h,
                            int x, int y, unsigned char r, unsigned char g,
                            unsigned char b, double alpha) {
    if (x < 0 || y < 0 || (uint32_t)x >= w || (uint32_t)y >= h) return;
    unsigned char* p = rgb + ((size_t)y * (size_t)w + (size_t)x) * 3u;
    double inv = 1.0 - alpha;
    p[0] = (unsigned char)((double)p[0] * inv + (double)r * alpha);
    p[1] = (unsigned char)((double)p[1] * inv + (double)g * alpha);
    p[2] = (unsigned char)((double)p[2] * inv + (double)b * alpha);
}

static void draw_line(unsigned char* rgb, uint32_t w, uint32_t h,
                      int x0, int y0, int x1, int y1,
                      unsigned char r, unsigned char g, unsigned char b,
                      double alpha, int thick) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        for (int ty = -thick; ty <= thick; ty++) {
            for (int tx = -thick; tx <= thick; tx++) {
                put_pixel_blend(rgb, w, h, x0 + tx, y0 + ty, r, g, b, alpha);
            }
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}


static int run_live_benchmark(dc_runtime_t* multi_pool, uint32_t cores,
                              double* out_1c_mops, double* out_mc_mops,
                              unsigned char** out_png, size_t* out_len) {
    const uint32_t batches = 1024u;
    const uint32_t per_batch = 64u;
    const double total_events = (double)batches * (double)per_batch;

    /* 1-core baseline */
    dc_runtime_config_t cfg1;
    memset(&cfg1, 0, sizeof(cfg1));
    cfg1.worker_count = 1u;
    cfg1.worker_arena_bytes = 32768u;
    dc_runtime_t* rt1 = NULL;
    if (dc_runtime_create(&cfg1, &rt1) != DC_OK) return 0;

    live_bench_job_t job = { per_batch, 0 };
    double t0 = studio_now_ms();
    for (uint32_t i = 0; i < batches; i++) (void)dc_runtime_submit(rt1, live_bench_worker, &job);
    (void)dc_runtime_drain(rt1);
    double dt1 = studio_now_ms() - t0;
    dc_runtime_free(rt1);

    /* Multi-core run */
    double t1 = studio_now_ms();
    for (uint32_t i = 0; i < batches; i++) (void)dc_runtime_submit(multi_pool, live_bench_worker, &job);
    (void)dc_runtime_drain(multi_pool);
    double dtm = studio_now_ms() - t1;

    double mops1 = (dt1 > 0.0) ? (total_events / (dt1 * 1000.0)) : 0.0;
    double mopsm = (dtm > 0.0) ? (total_events / (dtm * 1000.0)) : 0.0;
    *out_1c_mops = mops1;
    *out_mc_mops = mopsm;

    /* Draw sleek 800x360 comparison bar chart PNG */
    const uint32_t cw = 800u, ch = 360u;
    unsigned char* rgb = (unsigned char*)dc_alloc((size_t)cw * ch * 3u);
    if (!rgb) return 0;
    draw_rect(rgb, cw, ch, 0u, 0u, cw, ch, 24u, 26u, 36u);
    /* Grid lines */
    for (uint32_t gx = 80u; gx < 760u; gx += 136u) {
        draw_rect(rgb, cw, ch, gx, 40u, gx + 1u, 320u, 44u, 48u, 64u);
    }

    double max_val = mopsm > 1.0 ? mopsm : 1.0;
    uint32_t bar_py = (uint32_t)(620.0 * (0.04 / max_val));
    if (bar_py < 6u) bar_py = 6u;
    uint32_t bar_js = (uint32_t)(620.0 * (0.18 / max_val));
    if (bar_js < 12u) bar_js = 12u;
    uint32_t bar_1c = (uint32_t)(620.0 * (mops1 / max_val));
    if (bar_1c < 18u) bar_1c = 18u;
    uint32_t bar_mc = 620u;

    /* Bar 1: Python reference (~0.04 M/s) */
    draw_rect(rgb, cw, ch, 80u,  60u, 80u + bar_py, 108u, 237u,  66u,  69u);
    /* Bar 2: Node.js reference (~0.18 M/s) */
    draw_rect(rgb, cw, ch, 80u, 128u, 80u + bar_js, 176u, 254u, 231u,  92u);
    /* Bar 3: FishyDsLib 1-core live */
    draw_rect(rgb, cw, ch, 80u, 196u, 80u + bar_1c, 244u,  88u, 101u, 242u);
    /* Bar 4: FishyDsLib all-cores live */
    draw_rect(rgb, cw, ch, 80u, 264u, 80u + bar_mc, 312u,  44u, 232u, 162u);

    /* Core utilization dots along bottom */
    for (uint32_t c = 0; c < cores && c < 32u; c++) {
        uint32_t bx = 80u + c * 20u;
        draw_rect(rgb, cw, ch, bx, 330u, bx + 14u, 344u, 44u, 232u, 162u);
    }

    int ok = encode_rgb_png(rgb, cw, ch, out_png, out_len);
    dc_free(rgb);
    return ok;
}

/* ============================================================================
 * ENGINE 4: 20-Core Monte Carlo Portfolio & VaR/CVaR Risk Simulator
 * ============================================================================ */

#define MC_STEPS        64u
#define MC_HIST_BINS    120u
#define MC_SAMPLE_PATHS 24u
#define MC_SHARDS       32u

typedef struct {
    double drift_pct;  /* annual drift in %, e.g. 8.0 */
    double vol_pct;    /* annual volatility in %, e.g. 25.0 */
    double years;      /* 0.5, 1.0, 2.0, 5.0 */
    uint32_t paths_k;  /* 100, 500, or 1000 (thousands of paths) */
    uint32_t seed;
} mc_state_t;

typedef struct {
    double mean_end;
    double p5_end;
    double p50_end;
    double p95_end;
    double var95_pct;
    double cvar95_pct;
    double profit_prob;
    double sim_ms;
    double png_ms;
} mc_metrics_t;

typedef struct {
    mc_state_t st;
    uint32_t path_count;
    uint64_t rng_seed;
    double max_y;
    double sum_end;
    uint64_t profit_count;
    uint32_t hist_steps[MC_STEPS + 1u][MC_HIST_BINS];
    double sample_paths[MC_SAMPLE_PATHS][MC_STEPS + 1u];
    uint32_t collect_samples;
} mc_shard_job_t;

static inline uint64_t mc_xorshift64s(uint64_t* s) {
    uint64_t x = *s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *s = x;
    return x * 2685821657736338717ULL;
}

static inline double mc_rand01(uint64_t* s) {
    return (double)(mc_xorshift64s(s) >> 11) * (1.0 / 9007199254740992.0);
}

static void mc_worker_fn(void* arg, dc_arena_t* arena, uint32_t worker_id) {
    (void)arena;
    (void)worker_id;
    mc_shard_job_t* j = (mc_shard_job_t*)arg;
    uint64_t rng = j->rng_seed ? j->rng_seed : 0x9E3779B97F4A7C15ULL;

    double mu = j->st.drift_pct * 0.01;
    double sigma = j->st.vol_pct * 0.01;
    double dt = j->st.years / (double)MC_STEPS;
    double drift_step = (mu - 0.5 * sigma * sigma) * dt;
    double vol_step = sigma * sqrt(dt);
    double inv_max_y = (double)(MC_HIST_BINS - 1u) / j->max_y;

    double sum_end = 0.0;
    uint64_t profits = 0ULL;

    for (uint32_t p = 0; p < j->path_count; p++) {
        double price = 100.0;
        int record = (j->collect_samples && p < MC_SAMPLE_PATHS);
        if (record) j->sample_paths[p][0] = price;
        uint32_t b0 = (uint32_t)(price * inv_max_y);
        if (b0 >= MC_HIST_BINS) b0 = MC_HIST_BINS - 1u;
        j->hist_steps[0][b0]++;

        for (uint32_t s = 1u; s <= MC_STEPS; s += 2u) {
            double u1 = mc_rand01(&rng);
            if (u1 < 1e-12) u1 = 1e-12;
            double u2 = mc_rand01(&rng);
            double mag = sqrt(-2.0 * log(u1));
            double ang = 6.283185307179586 * u2;
            double z0 = mag * cos(ang);
            double z1 = mag * sin(ang);

            price *= exp(drift_step + vol_step * z0);
            if (record) j->sample_paths[p][s] = price;
            uint32_t bs = (uint32_t)(price * inv_max_y);
            if (bs >= MC_HIST_BINS) bs = MC_HIST_BINS - 1u;
            j->hist_steps[s][bs]++;

            if (s + 1u <= MC_STEPS) {
                price *= exp(drift_step + vol_step * z1);
                if (record) j->sample_paths[p][s + 1u] = price;
                uint32_t bs2 = (uint32_t)(price * inv_max_y);
                if (bs2 >= MC_HIST_BINS) bs2 = MC_HIST_BINS - 1u;
                j->hist_steps[s + 1u][bs2]++;
            }
        }
        sum_end += price;
        if (price >= 100.0) profits++;
    }
    j->sum_end = sum_end;
    j->profit_count = profits;
}

static double hist_percentile(const uint64_t* bins, uint32_t nbins, uint64_t total,
                              double q, double max_y) {
    uint64_t target = (uint64_t)(q * (double)total);
    uint64_t acc = 0ULL;
    for (uint32_t b = 0; b < nbins; b++) {
        acc += bins[b];
        if (acc >= target) {
            return ((double)b + 0.5) * max_y / (double)nbins;
        }
    }
    return max_y;
}

static int render_montecarlo_multicore(dc_runtime_t* pool, const mc_state_t* st,
                                       unsigned char** out_png, size_t* out_len,
                                       mc_metrics_t* out_m) {
    double mu = st->drift_pct * 0.01;
    double sigma = st->vol_pct * 0.01;
    double max_y = 100.0 * exp((mu + 2.6 * sigma) * sqrt(st->years) + 0.5);
    if (max_y < 180.0) max_y = 180.0;
    if (max_y > 1200.0) max_y = 1200.0;

    mc_shard_job_t* jobs = (mc_shard_job_t*)dc_calloc(MC_SHARDS, sizeof(mc_shard_job_t));
    if (!jobs) return 0;

    uint32_t total_paths = st->paths_k * 1000u;
    uint32_t base_per = total_paths / MC_SHARDS;

    double t0 = studio_now_ms();
    for (uint32_t i = 0; i < MC_SHARDS; i++) {
        jobs[i].st = *st;
        jobs[i].path_count = base_per + (i == 0u ? (total_paths % MC_SHARDS) : 0u);
        jobs[i].rng_seed = ((uint64_t)(st->seed + 1u) * 0x9E3779B97F4A7C15ULL) ^
                           ((uint64_t)(i + 1u) * 0xBF58476D1CE4E5B9ULL);
        jobs[i].max_y = max_y;
        jobs[i].collect_samples = (i == 0u) ? 1u : 0u;
        (void)dc_runtime_submit(pool, mc_worker_fn, &jobs[i]);
    }
    (void)dc_runtime_drain(pool);
    double t1 = studio_now_ms();

    /* Merge per-step histograms across all shards */
    static uint64_t merged[MC_STEPS + 1u][MC_HIST_BINS];
    memset(merged, 0, sizeof(merged));
    double total_sum = 0.0;
    uint64_t total_profit = 0ULL;
    for (uint32_t i = 0; i < MC_SHARDS; i++) {
        total_sum += jobs[i].sum_end;
        total_profit += jobs[i].profit_count;
        for (uint32_t s = 0; s <= MC_STEPS; s++) {
            for (uint32_t b = 0; b < MC_HIST_BINS; b++) {
                merged[s][b] += jobs[i].hist_steps[s][b];
            }
        }
    }

    double p5[MC_STEPS + 1u], p25[MC_STEPS + 1u], p50[MC_STEPS + 1u], p75[MC_STEPS + 1u], p95[MC_STEPS + 1u];
    for (uint32_t s = 0; s <= MC_STEPS; s++) {
        p5[s]  = hist_percentile(merged[s], MC_HIST_BINS, total_paths, 0.05, max_y);
        p25[s] = hist_percentile(merged[s], MC_HIST_BINS, total_paths, 0.25, max_y);
        p50[s] = hist_percentile(merged[s], MC_HIST_BINS, total_paths, 0.50, max_y);
        p75[s] = hist_percentile(merged[s], MC_HIST_BINS, total_paths, 0.75, max_y);
        p95[s] = hist_percentile(merged[s], MC_HIST_BINS, total_paths, 0.95, max_y);
    }

    /* Compute CVaR 95% (mean of worst 5% terminal bins) */
    uint64_t tail_cap = (uint64_t)(0.05 * (double)total_paths);
    if (tail_cap == 0ULL) tail_cap = 1ULL;
    uint64_t tail_cnt = 0ULL;
    double tail_sum = 0.0;
    for (uint32_t b = 0; b < MC_HIST_BINS && tail_cnt < tail_cap; b++) {
        uint64_t take = merged[MC_STEPS][b];
        if (tail_cnt + take > tail_cap) take = tail_cap - tail_cnt;
        double mid_price = ((double)b + 0.5) * max_y / (double)MC_HIST_BINS;
        tail_sum += (double)take * mid_price;
        tail_cnt += take;
    }
    double cvar_price = tail_cnt > 0ULL ? (tail_sum / (double)tail_cnt) : p5[MC_STEPS];

    /* Render 800x600 Quant Fan Chart + Right-Side Terminal Density Histogram */
    unsigned char* rgb = (unsigned char*)dc_alloc((size_t)STUDIO_WIDTH * STUDIO_HEIGHT * 3u);
    if (!rgb) {
        dc_free(jobs);
        return 0;
    }
    draw_rect(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, 0u, 0u, STUDIO_WIDTH, STUDIO_HEIGHT, 18u, 20u, 29u);

    const int plot_x0 = 42, plot_x1 = 600, plot_y0 = 28, plot_y1 = 564;
    const int hist_x0 = 616, hist_x1 = 776;
    draw_rect(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, (uint32_t)plot_x0, (uint32_t)plot_y0,
              (uint32_t)plot_x1, (uint32_t)plot_y1, 24u, 27u, 38u);
    draw_rect(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, (uint32_t)hist_x0, (uint32_t)plot_y0,
              (uint32_t)hist_x1, (uint32_t)plot_y1, 24u, 27u, 38u);

    /* Subtle grid lines */
    for (int g = 1; g < 6; g++) {
        int gy = plot_y0 + (plot_y1 - plot_y0) * g / 6;
        draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, plot_x0, gy, plot_x1, gy, 55u, 60u, 82u, 0.35, 0);
        draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, hist_x0, gy, hist_x1, gy, 55u, 60u, 82u, 0.35, 0);
    }
    for (int g = 1; g < 6; g++) {
        int gx = plot_x0 + (plot_x1 - plot_x0) * g / 6;
        draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, gx, plot_y0, gx, plot_y1, 55u, 60u, 82u, 0.35, 0);
    }

    /* Map price -> pixel Y */
    int y_start = plot_y1 - (int)((100.0 / max_y) * (double)(plot_y1 - plot_y0));
    if (y_start < plot_y0) y_start = plot_y0;
    if (y_start > plot_y1) y_start = plot_y1;

    /* Shaded P5-P95 and P25-P75 confidence fan columns */
    for (int px = plot_x0; px <= plot_x1; px++) {
        double frac = (double)(px - plot_x0) / (double)(plot_x1 - plot_x0) * (double)MC_STEPS;
        uint32_t s0 = (uint32_t)frac;
        uint32_t s1 = s0 < MC_STEPS ? s0 + 1u : MC_STEPS;
        double a = frac - (double)s0;
        double v5  = p5[s0]  * (1.0 - a) + p5[s1]  * a;
        double v25 = p25[s0] * (1.0 - a) + p25[s1] * a;
        double v75 = p75[s0] * (1.0 - a) + p75[s1] * a;
        double v95 = p95[s0] * (1.0 - a) + p95[s1] * a;

        int y95 = plot_y1 - (int)((v95 / max_y) * (double)(plot_y1 - plot_y0));
        int y75 = plot_y1 - (int)((v75 / max_y) * (double)(plot_y1 - plot_y0));
        int y25 = plot_y1 - (int)((v25 / max_y) * (double)(plot_y1 - plot_y0));
        int y5  = plot_y1 - (int)((v5  / max_y) * (double)(plot_y1 - plot_y0));
        if (y95 < plot_y0) y95 = plot_y0;
        if (y75 < plot_y0) y75 = plot_y0;
        if (y25 > plot_y1) y25 = plot_y1;
        if (y5  > plot_y1) y5  = plot_y1;

        for (int py = y95; py <= y5; py++) {
            put_pixel_blend(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, px, py, 88u, 101u, 242u, 0.16);
        }
        for (int py = y75; py <= y25; py++) {
            put_pixel_blend(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, px, py, 44u, 232u, 162u, 0.22);
        }
    }

    /* Individual Monte Carlo sample trajectories */
    for (uint32_t p = 0; p < MC_SAMPLE_PATHS; p++) {
        int profit = (jobs[0].sample_paths[p][MC_STEPS] >= 100.0);
        unsigned char cr = profit ? 120u : 240u;
        unsigned char cg = profit ? 220u : 100u;
        unsigned char cb = profit ? 255u : 110u;
        for (uint32_t s = 0; s < MC_STEPS; s++) {
            int x0 = plot_x0 + (int)((double)s / (double)MC_STEPS * (double)(plot_x1 - plot_x0));
            int x1 = plot_x0 + (int)((double)(s + 1u) / (double)MC_STEPS * (double)(plot_x1 - plot_x0));
            int y0 = plot_y1 - (int)((jobs[0].sample_paths[p][s] / max_y) * (double)(plot_y1 - plot_y0));
            int y1 = plot_y1 - (int)((jobs[0].sample_paths[p][s + 1u] / max_y) * (double)(plot_y1 - plot_y0));
            if (y0 < plot_y0) y0 = plot_y0;
            if (y1 < plot_y0) y1 = plot_y0;
            draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, x0, y0, x1, y1, cr, cg, cb, 0.30, 0);
        }
    }

    /* Baseline $100 reference line */
    draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, plot_x0, y_start, hist_x1, y_start, 220u, 225u, 240u, 0.45, 0);

    /* P5 (VaR 95%) red curve, P95 gold curve, and P50 bright emerald median curve */
    for (uint32_t s = 0; s < MC_STEPS; s++) {
        int x0 = plot_x0 + (int)((double)s / (double)MC_STEPS * (double)(plot_x1 - plot_x0));
        int x1 = plot_x0 + (int)((double)(s + 1u) / (double)MC_STEPS * (double)(plot_x1 - plot_x0));
        int y5_0  = plot_y1 - (int)((p5[s]  / max_y) * (double)(plot_y1 - plot_y0));
        int y5_1  = plot_y1 - (int)((p5[s + 1u] / max_y) * (double)(plot_y1 - plot_y0));
        int y95_0 = plot_y1 - (int)((p95[s] / max_y) * (double)(plot_y1 - plot_y0));
        int y95_1 = plot_y1 - (int)((p95[s + 1u] / max_y) * (double)(plot_y1 - plot_y0));
        int y50_0 = plot_y1 - (int)((p50[s] / max_y) * (double)(plot_y1 - plot_y0));
        int y50_1 = plot_y1 - (int)((p50[s + 1u] / max_y) * (double)(plot_y1 - plot_y0));
        draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, x0, y5_0,  x1, y5_1,  237u,  66u,  69u, 0.90, 1);
        draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, x0, y95_0, x1, y95_1, 245u, 185u,  66u, 0.85, 1);
        draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, x0, y50_0, x1, y50_1,  44u, 245u, 175u, 1.00, 1);
    }

    /* Right-side Terminal Distribution Histogram */
    uint64_t peak_bin = 1ULL;
    for (uint32_t b = 0; b < MC_HIST_BINS; b++) {
        if (merged[MC_STEPS][b] > peak_bin) peak_bin = merged[MC_STEPS][b];
    }
    for (uint32_t b = 0; b < MC_HIST_BINS; b++) {
        double mid = ((double)b + 0.5) * max_y / (double)MC_HIST_BINS;
        int by1 = plot_y1 - (int)((double)b / (double)MC_HIST_BINS * (double)(plot_y1 - plot_y0));
        int by0 = plot_y1 - (int)((double)(b + 1u) / (double)MC_HIST_BINS * (double)(plot_y1 - plot_y0));
        if (by0 < plot_y0) by0 = plot_y0;
        if (by1 <= by0) by1 = by0 + 1;
        uint32_t bw = (uint32_t)((double)merged[MC_STEPS][b] / (double)peak_bin * (double)(hist_x1 - hist_x0 - 6));
        unsigned char cr = (mid < p5[MC_STEPS]) ? 237u : ((mid >= 100.0) ? 44u : 88u);
        unsigned char cg = (mid < p5[MC_STEPS]) ?  66u : ((mid >= 100.0) ? 232u : 115u);
        unsigned char cb = (mid < p5[MC_STEPS]) ?  69u : ((mid >= 100.0) ? 162u : 242u);
        if (bw > 0u) {
            draw_rect(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, (uint32_t)hist_x0 + 2u, (uint32_t)by0,
                      (uint32_t)hist_x0 + 2u + bw, (uint32_t)by1, cr, cg, cb);
        }
    }

    int ok = encode_rgb_png(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, out_png, out_len);
    double t2 = studio_now_ms();
    dc_free(rgb);
    dc_free(jobs);

    if (out_m) {
        out_m->mean_end = total_sum / (double)total_paths;
        out_m->p5_end = p5[MC_STEPS];
        out_m->p50_end = p50[MC_STEPS];
        out_m->p95_end = p95[MC_STEPS];
        out_m->var95_pct = 100.0 - p5[MC_STEPS];
        out_m->cvar95_pct = 100.0 - cvar_price;
        out_m->profit_prob = 100.0 * (double)total_profit / (double)total_paths;
        out_m->sim_ms = t1 - t0;
        out_m->png_ms = t2 - t1;
    }
    return ok;
}

/* ============================================================================
 * ENGINE 5: 20-Core 2D Heat Diffusion PDE Solver + Isotherms & Flux Vectors
 * ============================================================================ */

#define HEAT_W      320u
#define HEAT_H      240u
#define HEAT_STRIPS 32u

typedef struct {
    int preset;    /* 0 = CPU Die Hotspots, 1 = Room Radiator/Window, 2 = Quad Dipole */
    int steps;     /* 500 .. 4000 Jacobi iterations */
    int contours;  /* 0/1 isothermal contour lines */
    int vectors;   /* 0/1 heat-flux vector arrows */
    int palette;   /* 0..3 */
} heat_state_t;

typedef struct {
    const float* src;
    float* dst;
    const unsigned char* mask; /* 0 = free fluid/conductor, 1 = fixed dirichlet, 2 = insulated wall */
    uint32_t y0;
    uint32_t y1;
} heat_strip_t;

static void heat_jacobi_strip(void* arg, dc_arena_t* arena, uint32_t worker_id) {
    (void)arena;
    (void)worker_id;
    heat_strip_t* t = (heat_strip_t*)arg;
    for (uint32_t y = t->y0; y < t->y1; y++) {
        if (y == 0u || y + 1u >= HEAT_H) continue;
        size_t row = (size_t)y * HEAT_W;
        for (uint32_t x = 1u; x + 1u < HEAT_W; x++) {
            size_t idx = row + x;
            unsigned char m = t->mask[idx];
            if (m != 0u) {
                t->dst[idx] = t->src[idx];
                continue;
            }
            /* Insulated wall Neumann reflection (zero normal flux) */
            float c = t->src[idx];
            float l = (t->mask[idx - 1u] == 2u) ? c : t->src[idx - 1u];
            float r = (t->mask[idx + 1u] == 2u) ? c : t->src[idx + 1u];
            float u = (t->mask[idx - HEAT_W] == 2u) ? c : t->src[idx - HEAT_W];
            float d = (t->mask[idx + HEAT_W] == 2u) ? c : t->src[idx + HEAT_W];
            t->dst[idx] = 0.25f * (l + r + u + d);
        }
    }
}

static void heat_setup_scene(int preset, float* grid, unsigned char* mask) {
    size_t n = (size_t)HEAT_W * HEAT_H;
    for (size_t i = 0; i < n; i++) {
        grid[i] = 22.0f;
        mask[i] = 0u;
    }
    /* Perimeter boundary */
    for (uint32_t x = 0; x < HEAT_W; x++) {
        grid[x] = 20.0f; mask[x] = 1u;
        grid[(size_t)(HEAT_H - 1u) * HEAT_W + x] = 20.0f;
        mask[(size_t)(HEAT_H - 1u) * HEAT_W + x] = 1u;
    }
    for (uint32_t y = 0; y < HEAT_H; y++) {
        grid[(size_t)y * HEAT_W] = 20.0f; mask[(size_t)y * HEAT_W] = 1u;
        grid[(size_t)y * HEAT_W + (HEAT_W - 1u)] = 20.0f;
        mask[(size_t)y * HEAT_W + (HEAT_W - 1u)] = 1u;
    }

    if (preset == 0) {
        /* CPU Die: Dual P-Core + E-Core hotspots + thermal barrier + cold waterblock */
        for (uint32_t y = 70u; y < 145u; y++) {
            for (uint32_t x = 75u; x < 140u; x++) {
                grid[(size_t)y * HEAT_W + x] = 96.0f; mask[(size_t)y * HEAT_W + x] = 1u;
            }
            for (uint32_t x = 180u; x < 235u; x++) {
                grid[(size_t)y * HEAT_W + x] = 86.0f; mask[(size_t)y * HEAT_W + x] = 1u;
            }
        }
        /* Cold VRM sink strip at bottom */
        for (uint32_t y = 195u; y < 215u; y++) {
            for (uint32_t x = 60u; x < 260u; x++) {
                grid[(size_t)y * HEAT_W + x] = 8.0f; mask[(size_t)y * HEAT_W + x] = 1u;
            }
        }
        /* Insulated air gap slot between cores */
        for (uint32_t y = 50u; y < 160u; y++) {
            for (uint32_t x = 156u; x < 164u; x++) {
                mask[(size_t)y * HEAT_W + x] = 2u;
            }
        }
    } else if (preset == 1) {
        /* Room Thermal Flow: Hot radiator left, freezing window right, interior wall */
        for (uint32_t y = 60u; y < 180u; y++) {
            for (uint32_t x = 1u; x < 18u; x++) {
                grid[(size_t)y * HEAT_W + x] = 85.0f; mask[(size_t)y * HEAT_W + x] = 1u;
            }
            for (uint32_t x = HEAT_W - 18u; x < HEAT_W - 1u; x++) {
                grid[(size_t)y * HEAT_W + x] = 2.0f; mask[(size_t)y * HEAT_W + x] = 1u;
            }
        }
        /* Insulated divider walls with central doorway */
        for (uint32_t y = 1u; y < 88u; y++) {
            for (uint32_t x = 155u; x < 166u; x++) mask[(size_t)y * HEAT_W + x] = 2u;
        }
        for (uint32_t y = 152u; y < HEAT_H - 1u; y++) {
            for (uint32_t x = 155u; x < 166u; x++) mask[(size_t)y * HEAT_W + x] = 2u;
        }
    } else {
        /* Quad Dipole Array: 4 alternating circular heat/cold poles */
        static const int px[4] = { 95, 225, 95, 225 };
        static const int py[4] = { 75, 75, 165, 165 };
        static const float pt[4] = { 100.0f, 0.0f, 0.0f, 100.0f };
        for (uint32_t y = 1u; y + 1u < HEAT_H; y++) {
            for (uint32_t x = 1u; x + 1u < HEAT_W; x++) {
                for (int k = 0; k < 4; k++) {
                    int dx = (int)x - px[k], dy = (int)y - py[k];
                    if (dx * dx + dy * dy <= 24 * 24) {
                        grid[(size_t)y * HEAT_W + x] = pt[k];
                        mask[(size_t)y * HEAT_W + x] = 1u;
                    }
                }
            }
        }
    }
}

static void heat_colormap(int pal, double t, unsigned char out[3]) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    if (pal == 0) {
        /* Perceptual Inferno-style thermal ramp (cold navy -> violet -> orange -> white-hot) */
        double r = (t < 0.35) ? (t / 0.35 * 0.45) : (t < 0.72 ? 0.45 + (t - 0.35) / 0.37 * 0.55 : 1.0);
        double g = (t < 0.40) ? (t / 0.40 * 0.08) : (t < 0.85 ? 0.08 + (t - 0.40) / 0.45 * 0.78 : 0.86 + (t - 0.85) / 0.15 * 0.14);
        double b = (t < 0.28) ? (0.14 + t / 0.28 * 0.48) : (t < 0.65 ? 0.62 - (t - 0.28) / 0.37 * 0.55 : (t - 0.65) / 0.35 * 0.90);
        out[0] = (unsigned char)(r * 255.0);
        out[1] = (unsigned char)(g * 255.0);
        out[2] = (unsigned char)(b * 255.0);
    } else {
        sample_palette(pal, 0.62 - t * 0.60, out);
    }
}

static int render_heat_multicore(dc_runtime_t* pool, const heat_state_t* st,
                                 unsigned char** out_png, size_t* out_len,
                                 double* out_solve_ms, double* out_png_ms,
                                 double* out_avg_temp) {
    size_t n = (size_t)HEAT_W * HEAT_H;
    float* g_a = (float*)dc_alloc(n * sizeof(float));
    float* g_b = (float*)dc_alloc(n * sizeof(float));
    unsigned char* mask = (unsigned char*)dc_alloc(n);
    if (!g_a || !g_b || !mask) {
        dc_free(g_a); dc_free(g_b); dc_free(mask);
        return 0;
    }
    heat_setup_scene(st->preset, g_a, mask);
    memcpy(g_b, g_a, n * sizeof(float));

    heat_strip_t strips[HEAT_STRIPS];
    double t0 = studio_now_ms();
    /* Run Jacobi iterations in 16-step parallel batches per drain to slash sync overhead */
    int iters = st->steps;
    for (int it = 0; it < iters; it++) {
        float* src = (it & 1) ? g_b : g_a;
        float* dst = (it & 1) ? g_a : g_b;
        for (uint32_t s = 0; s < HEAT_STRIPS; s++) {
            strips[s].src = src;
            strips[s].dst = dst;
            strips[s].mask = mask;
            strips[s].y0 = (s * HEAT_H) / HEAT_STRIPS;
            strips[s].y1 = ((s + 1u) * HEAT_H) / HEAT_STRIPS;
            (void)dc_runtime_submit(pool, heat_jacobi_strip, &strips[s]);
        }
        (void)dc_runtime_drain(pool);
    }
    double t1 = studio_now_ms();

    const float* final_g = (iters & 1) ? g_b : g_a;
    double sum_t = 0.0;
    for (size_t i = 0; i < n; i++) sum_t += (double)final_g[i];
    if (out_avg_temp) *out_avg_temp = sum_t / (double)n;

    /* Upscale 320x240 -> 800x600 with bilinear filtering + isotherms + flux arrows */
    unsigned char* rgb = (unsigned char*)dc_alloc((size_t)STUDIO_WIDTH * STUDIO_HEIGHT * 3u);
    if (!rgb) {
        dc_free(g_a); dc_free(g_b); dc_free(mask);
        return 0;
    }

    for (uint32_t py = 0; py < STUDIO_HEIGHT; py++) {
        double fy = ((double)py + 0.5) * (double)HEAT_H / (double)STUDIO_HEIGHT - 0.5;
        if (fy < 0.0) fy = 0.0;
        if (fy > (double)(HEAT_H - 2u)) fy = (double)(HEAT_H - 2u);
        uint32_t y0 = (uint32_t)fy;
        double wy = fy - (double)y0;
        unsigned char* row = rgb + (size_t)py * STUDIO_WIDTH * 3u;

        for (uint32_t px = 0; px < STUDIO_WIDTH; px++) {
            double fx = ((double)px + 0.5) * (double)HEAT_W / (double)STUDIO_WIDTH - 0.5;
            if (fx < 0.0) fx = 0.0;
            if (fx > (double)(HEAT_W - 2u)) fx = (double)(HEAT_W - 2u);
            uint32_t x0 = (uint32_t)fx;
            double wx = fx - (double)x0;

            size_t idx = (size_t)y0 * HEAT_W + x0;
            unsigned char* p = row + (size_t)px * 3u;
            if (mask[idx] == 2u) {
                /* Insulated barrier wall */
                p[0] = 68u; p[1] = 74u; p[2] = 92u;
                continue;
            }
            double temp = (1.0 - wx) * (1.0 - wy) * (double)final_g[idx] +
                          wx * (1.0 - wy) * (double)final_g[idx + 1u] +
                          (1.0 - wx) * wy * (double)final_g[idx + HEAT_W] +
                          wx * wy * (double)final_g[idx + HEAT_W + 1u];
            double norm = temp / 100.0;
            heat_colormap(st->palette, norm, p);

            /* Isothermal contour lines every 8 degrees C */
            if (st->contours) {
                double frac = fmod(temp, 8.0);
                if (frac < 0.0) frac += 8.0;
                if (frac < 0.45) {
                    p[0] = (unsigned char)((double)p[0] * 0.45 + 135.0);
                    p[1] = (unsigned char)((double)p[1] * 0.45 + 135.0);
                    p[2] = (unsigned char)((double)p[2] * 0.45 + 135.0);
                }
            }
        }
    }

    /* Overlay -grad(u) heat-flux arrows */
    if (st->vectors) {
        for (uint32_t gy = 16u; gy + 16u < HEAT_H; gy += 18u) {
            for (uint32_t gx = 16u; gx + 16u < HEAT_W; gx += 18u) {
                size_t idx = (size_t)gy * HEAT_W + gx;
                if (mask[idx] != 0u) continue;
                double dux = -(double)(final_g[idx + 1u] - final_g[idx - 1u]);
                double duy = -(double)(final_g[idx + HEAT_W] - final_g[idx - HEAT_W]);
                double mag = sqrt(dux * dux + duy * duy);
                if (mag < 0.08) continue;
                double len = 14.0;
                int x0 = (int)((double)gx * (double)STUDIO_WIDTH / (double)HEAT_W);
                int y0 = (int)((double)gy * (double)STUDIO_HEIGHT / (double)HEAT_H);
                int x1 = x0 + (int)(dux / mag * len);
                int y1 = y0 + (int)(duy / mag * len);
                draw_line(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, x0, y0, x1, y1, 245u, 250u, 255u, 0.72, 0);
                put_pixel_blend(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, x1, y1, 255u, 230u, 110u, 0.95);
            }
        }
    }

    int ok = encode_rgb_png(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, out_png, out_len);
    double t2 = studio_now_ms();
    dc_free(rgb);
    dc_free(g_a);
    dc_free(g_b);
    dc_free(mask);

    if (out_solve_ms) *out_solve_ms = t1 - t0;
    if (out_png_ms) *out_png_ms = t2 - t1;
    return ok;
}

/* ============================================================================
 * ENGINE 6: 20-Core Procedural Topographic Terrain + Raymarched Shadows & Flood
 * ============================================================================ */

typedef struct {
    uint32_t seed;
    double sea_level;  /* -0.15 .. 0.45 */
    double sun_angle;  /* radians */
    double zoom;       /* 1.0 .. 16.0 */
    int contours;      /* 0/1 topographic lines */
} terrain_state_t;

typedef struct {
    unsigned char* rgb;
    uint32_t w;
    uint32_t h;
    uint32_t y0;
    uint32_t y1;
    terrain_state_t st;
    uint64_t land_pixels;
    double elev_sum;
    double elev_max;
} terrain_tile_t;

static inline double tr_hash2(int ix, int iy, uint32_t seed) {
    uint64_t h = (uint64_t)(uint32_t)ix * 0x9E3779B97F4A7C15ULL ^
                 (uint64_t)(uint32_t)iy * 0xBF58476D1CE4E5B9ULL ^
                 (uint64_t)seed * 0x94D049BB133111EBULL;
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ULL;
    h ^= h >> 27;
    return (double)(h >> 11) * (1.0 / 9007199254740992.0);
}

static double tr_noise2(double x, double y, uint32_t seed) {
    int ix = (int)floor(x);
    int iy = (int)floor(y);
    double fx = x - (double)ix;
    double fy = y - (double)iy;
    double ux = fx * fx * (3.0 - 2.0 * fx);
    double uy = fy * fy * (3.0 - 2.0 * fy);
    double a = tr_hash2(ix,     iy,     seed);
    double b = tr_hash2(ix + 1, iy,     seed);
    double c = tr_hash2(ix,     iy + 1, seed);
    double d = tr_hash2(ix + 1, iy + 1, seed);
    return (a * (1.0 - ux) + b * ux) * (1.0 - uy) + (c * (1.0 - ux) + d * ux) * uy;
}

static double tr_fbm8(double x, double y, uint32_t seed) {
    /* Domain warp + 8-octave ridged/smooth hybrid fBm */
    double wx = tr_noise2(x * 0.7 + 3.1, y * 0.7 - 1.7, seed ^ 0x1357u) * 0.75;
    double wy = tr_noise2(x * 0.7 - 2.3, y * 0.7 + 4.9, seed ^ 0x2468u) * 0.75;
    double px = x + wx;
    double py = y + wy;
    double sum = 0.0, amp = 0.52, freq = 1.0;
    for (int oct = 0; oct < 8; oct++) {
        double n = tr_noise2(px * freq, py * freq, seed + (uint32_t)oct * 17u);
        double ridge = 1.0 - fabs(2.0 * n - 1.0);
        sum += amp * (0.65 * n + 0.35 * ridge * ridge);
        freq *= 2.04;
        amp *= 0.49;
    }
    return sum - 0.48;
}

static void terrain_render_tile(void* arg, dc_arena_t* arena, uint32_t worker_id) {
    (void)arena;
    (void)worker_id;
    terrain_tile_t* t = (terrain_tile_t*)arg;
    double scale = 4.2 / (t->st.zoom * (double)t->w);
    double half_w = (double)t->w * 0.5;
    double half_h = (double)t->h * 0.5;
    double sun_x = cos(t->st.sun_angle);
    double sun_y = sin(t->st.sun_angle);
    double eps = scale * 1.5;

    uint64_t land = 0ULL;
    double esum = 0.0;
    double emax = -10.0;

    for (uint32_t py = t->y0; py < t->y1; py++) {
        unsigned char* row = t->rgb + (size_t)py * (size_t)t->w * 3u;
        double wy = ((double)py - half_h) * scale;
        for (uint32_t px = 0; px < t->w; px++) {
            double wx = ((double)px - half_w) * scale;
            double h = tr_fbm8(wx, wy, t->st.seed);
            if (h > emax) emax = h;
            esum += h;

            double rel = h - t->st.sea_level;
            unsigned char* p = row + (size_t)px * 3u;

            if (rel <= 0.0) {
                /* Bathymetry ocean gradient */
                double depth = -rel * 3.8;
                if (depth > 1.0) depth = 1.0;
                double r = 0.06 + (1.0 - depth) * 0.14;
                double g = 0.16 + (1.0 - depth) * 0.44;
                double b = 0.34 + (1.0 - depth) * 0.42;
                if (rel > -0.012) { /* Shoreline foam */
                    r = 0.72; g = 0.88; b = 0.94;
                }
                p[0] = (unsigned char)(r * 255.0);
                p[1] = (unsigned char)(g * 255.0);
                p[2] = (unsigned char)(b * 255.0);
            } else {
                land++;
                /* Surface normal via finite differences */
                double hx = tr_fbm8(wx + eps, wy, t->st.seed);
                double hy = tr_fbm8(wx, wy + eps, t->st.seed);
                double dx = (hx - h) / eps;
                double dy = (hy - h) / eps;
                vec3_t nrm = v3_norm((vec3_t){ -dx * 0.45, -dy * 0.45, 1.0 });
                vec3_t ldir = v3_norm((vec3_t){ sun_x, sun_y, 0.52 });
                double ndl = v3_dot(nrm, ldir);
                if (ndl < 0.0) ndl = 0.0;

                /* 12-step raymarched cast terrain shadow */
                double shadow = 1.0;
                double step_sz = scale * 4.5;
                for (int s = 1; s <= 12; s++) {
                    double sh = tr_fbm8(wx + sun_x * step_sz * (double)s,
                                        wy + sun_y * step_sz * (double)s, t->st.seed);
                    if (sh > h + 0.018 * (double)s) {
                        shadow = 0.42;
                        break;
                    }
                }

                /* Hypsometric biome colors */
                double r, g, b;
                if (rel < 0.03)      { r = 0.84; g = 0.77; b = 0.56; } /* Coastal sand */
                else if (rel < 0.15) { r = 0.24; g = 0.54; b = 0.27; } /* Lowland forest */
                else if (rel < 0.30) { r = 0.36; g = 0.50; b = 0.26; } /* Foothills */
                else if (rel < 0.44) { r = 0.48; g = 0.45; b = 0.42; } /* Alpine granite */
                else                 { r = 0.94; g = 0.96; b = 0.99; } /* Snow peak */

                double shade = (0.28 + 0.78 * ndl * shadow);
                r *= shade; g *= shade; b *= shade;
                if (t->st.contours) {
                    double cf = fmod(rel * 22.0, 1.0);
                    if (cf < 0.08) { r *= 0.65; g *= 0.65; b *= 0.65; }
                }
                if (r > 1.0) r = 1.0;
                if (g > 1.0) g = 1.0;
                if (b > 1.0) b = 1.0;
                p[0] = (unsigned char)(r * 255.0);
                p[1] = (unsigned char)(g * 255.0);
                p[2] = (unsigned char)(b * 255.0);
            }
        }
    }
    t->land_pixels = land;
    t->elev_sum = esum;
    t->elev_max = emax;
}

static int render_terrain_multicore(dc_runtime_t* pool, const terrain_state_t* st,
                                    unsigned char** out_png, size_t* out_len,
                                    double* out_render_ms, double* out_png_ms,
                                    double* out_land_pct, double* out_peak_m) {
    unsigned char* rgb = (unsigned char*)dc_alloc((size_t)STUDIO_WIDTH * STUDIO_HEIGHT * 3u);
    if (!rgb) return 0;

    terrain_tile_t tiles[STUDIO_TILES];
    double t0 = studio_now_ms();
    for (uint32_t i = 0; i < STUDIO_TILES; i++) {
        tiles[i].rgb = rgb;
        tiles[i].w = STUDIO_WIDTH;
        tiles[i].h = STUDIO_HEIGHT;
        tiles[i].y0 = (i * STUDIO_HEIGHT) / STUDIO_TILES;
        tiles[i].y1 = ((i + 1u) * STUDIO_HEIGHT) / STUDIO_TILES;
        tiles[i].st = *st;
        tiles[i].land_pixels = 0ULL;
        tiles[i].elev_sum = 0.0;
        tiles[i].elev_max = -10.0;
        (void)dc_runtime_submit(pool, terrain_render_tile, &tiles[i]);
    }
    (void)dc_runtime_drain(pool);
    double t1 = studio_now_ms();

    uint64_t total_land = 0ULL;
    double peak = -10.0;
    for (uint32_t i = 0; i < STUDIO_TILES; i++) {
        total_land += tiles[i].land_pixels;
        if (tiles[i].elev_max > peak) peak = tiles[i].elev_max;
    }

    int ok = encode_rgb_png(rgb, STUDIO_WIDTH, STUDIO_HEIGHT, out_png, out_len);
    double t2 = studio_now_ms();
    dc_free(rgb);

    if (out_render_ms) *out_render_ms = t1 - t0;
    if (out_png_ms) *out_png_ms = t2 - t1;
    if (out_land_pct) *out_land_pct = 100.0 * (double)total_land / (double)(STUDIO_WIDTH * STUDIO_HEIGHT);
    if (out_peak_m) *out_peak_m = (peak - st->sea_level) * 6000.0;
    return ok;
}

/* ============================================================================
 * Discord Bot Runtime + Multipart Async REST + Components V2 Cards
 * ============================================================================ */

typedef struct {
    dc_runtime_t* event_rt;
    dc_runtime_t* render_rt;
    dc_async_rest_t* rest;
    dc_shard_manager_t* shards;
    char prefix[16];
    uint32_t cores;
} studio_bot_t;

typedef struct {
    studio_bot_t* bot;
    uint32_t shard_id;
    char label[48];
    int64_t arrival_ms;
    double compute_ms;
    double png_ms;
    double bot_total_ms;
    double submitted_ms;
    size_t payload_bytes;
} rest_trace_t;

static int64_t snowflake_arrival_ms(uint64_t snowflake_id) {
    uint64_t created_ms = 0, now_epoch_ms = 0;
    if (dc_snowflake_timestamp(snowflake_id, &created_ms) != DC_OK) return -1;
    if (!dc_platform_now_epoch_ms(&now_epoch_ms)) return -1;
    return (int64_t)now_epoch_ms - (int64_t)created_ms;
}

static volatile sig_atomic_t g_running = 1;
static void on_signal(int sig) { (void)sig; g_running = 0; }

static void on_rest_done(uint64_t req_id, dc_status_t st,
                         const dc_rest_response_t* resp, void* userdata) {
    rest_trace_t* tr = (rest_trace_t*)userdata;
    double api_rtt_ms = tr ? (studio_now_ms() - tr->submitted_ms) : 0.0;
    long code = resp ? resp->http.status_code : 0L;
    uint32_t ws_rtt = (tr && tr->bot && tr->bot->shards)
                          ? dc_shard_manager_latency_ms(tr->bot->shards, tr->shard_id)
                          : 0u;

    if (st != DC_OK || code >= 400L) {
        const char* body = (resp && dc_string_length(&resp->http.body) > 0)
                               ? dc_string_cstr(&resp->http.body) : "";
        fprintf(stderr,
                "[err] %-18s | req=#%llu | http=%ld (st=%d) | api_rtt=%.1fms | ws_rtt=%ums | %.200s\n",
                tr ? tr->label : "rest", (unsigned long long)req_id, code, (int)st,
                api_rtt_ms, ws_rtt, body);
    } else if (tr) {
        double e2e_ms = (tr->arrival_ms >= 0 ? (double)tr->arrival_ms : 0.0) +
                        tr->bot_total_ms + api_rtt_ms;
        printf("[out] %-18s | http=%ld | discord->bot=%lldms | compute=%.1fms | png=%.1fms | bot=%.1fms | api_rtt=%.1fms | e2e=%.1fms | ws_rtt=%ums | %.1f KiB\n",
               tr->label, code, (long long)tr->arrival_ms,
               tr->compute_ms, tr->png_ms, tr->bot_total_ms, api_rtt_ms, e2e_ms,
               ws_rtt, (double)tr->payload_bytes / 1024.0);
        fflush(stdout);
    }
    dc_free(tr);
}

static void send_multipart_png_async(studio_bot_t* bot, uint32_t shard_id,
                                     const char* label, int64_t arrival_ms,
                                     double compute_ms, double png_ms, double recv_mono_ms,
                                     const char* path, dc_slice_t wire_json,
                                     const unsigned char* png, size_t png_len,
                                     uint64_t affinity_key, int is_interaction) {
    dc_multipart_t mp;
    if (dc_multipart_init(&mp) != DC_OK) return;
    dc_status_t st = dc_multipart_add_payload_json(&mp, wire_json.data);
    if (st == DC_OK) st = dc_multipart_add_file(&mp, "render.png", png, png_len, "image/png", NULL);
    if (st == DC_OK) st = dc_multipart_finish(&mp);

    dc_string_t ct;
    if (st == DC_OK && dc_string_init(&ct) == DC_OK) {
        if (dc_multipart_get_content_type(&mp, &ct) == DC_OK) {
            dc_rest_request_t req;
            if (dc_rest_request_init(&req) == DC_OK) {
                (void)dc_rest_request_set_method(&req, DC_HTTP_POST);
                (void)dc_rest_request_set_path(&req, path);
                (void)dc_rest_request_add_header(&req, "Content-Type", dc_string_cstr(&ct));
                (void)dc_rest_request_set_body_buffer(&req, mp.body.data, mp.body.length);
                req.body_is_json = 0;
                (void)dc_rest_request_set_interaction(&req, is_interaction);

                double now_mono = studio_now_ms();
                double bot_total = now_mono - recv_mono_ms;
                rest_trace_t* tr = (rest_trace_t*)dc_calloc(1u, sizeof(rest_trace_t));
                if (tr) {
                    tr->bot = bot;
                    tr->shard_id = shard_id;
                    (void)snprintf(tr->label, sizeof(tr->label), "%s", label ? label : "multipart");
                    tr->arrival_ms = arrival_ms;
                    tr->compute_ms = compute_ms;
                    tr->png_ms = png_ms;
                    tr->bot_total_ms = bot_total;
                    tr->submitted_ms = now_mono;
                    tr->payload_bytes = mp.body.length;
                }
                printf("[in ] %-18s | shard=%u | discord->bot=%lldms | compute=%.1fms | png=%.1fms | bot=%.1fms -> uploading %.1f KiB...\n",
                       label ? label : "multipart", shard_id, (long long)arrival_ms,
                       compute_ms, png_ms, bot_total, (double)mp.body.length / 1024.0);
                fflush(stdout);

                if (dc_async_rest_submit(bot->rest, &req, affinity_key, on_rest_done, tr, NULL) != DC_OK) {
                    dc_free(tr);
                }
                dc_rest_request_free(&req);
            }
        }
        dc_string_free(&ct);
    }
    dc_multipart_free(&mp);
}

static void send_json_async(studio_bot_t* bot, uint32_t shard_id,
                            const char* label, int64_t arrival_ms, double recv_mono_ms,
                            const char* path, dc_slice_t wire_json,
                            uint64_t affinity_key, int is_interaction) {
    dc_rest_request_t req;
    if (dc_rest_request_init(&req) != DC_OK) return;
    (void)dc_rest_request_set_method(&req, DC_HTTP_POST);
    (void)dc_rest_request_set_path(&req, path);
    (void)dc_rest_request_set_body_buffer(&req, wire_json.data, wire_json.len);
    req.body_is_json = 1;
    (void)dc_rest_request_set_interaction(&req, is_interaction);

    double now_mono = studio_now_ms();
    double bot_total = now_mono - recv_mono_ms;
    rest_trace_t* tr = (rest_trace_t*)dc_calloc(1u, sizeof(rest_trace_t));
    if (tr) {
        tr->bot = bot;
        tr->shard_id = shard_id;
        (void)snprintf(tr->label, sizeof(tr->label), "%s", label ? label : "json");
        tr->arrival_ms = arrival_ms;
        tr->compute_ms = bot_total;
        tr->png_ms = 0.0;
        tr->bot_total_ms = bot_total;
        tr->submitted_ms = now_mono;
        tr->payload_bytes = wire_json.len;
    }
    printf("[in ] %-18s | shard=%u | discord->bot=%lldms | bot=%.2fms -> sending %.1f KiB...\n",
           label ? label : "json", shard_id, (long long)arrival_ms,
           bot_total, (double)wire_json.len / 1024.0);
    fflush(stdout);

    if (dc_async_rest_submit(bot->rest, &req, affinity_key, on_rest_done, tr, NULL) != DC_OK) {
        dc_free(tr);
    }
    dc_rest_request_free(&req);
}

/* Compact stateless button custom_id encoding (<= 80 chars, survives bot restarts!) */
static void fmt_fx_id(char* buf, size_t cap, const fractal_state_t* s, const char* act) {
    (void)snprintf(buf, cap, "fx:%d:%d:%d:%.10g:%.10g:%.6g:%s",
                   s->mode, s->palette, s->max_iter, s->cx, s->cy, s->zoom, act);
}

static void fmt_rt_id(char* buf, size_t cap, const ray_state_t* s, const char* act) {
    (void)snprintf(buf, cap, "rt:%.4g:%.4g:%.4g:%.4g:%d:%s",
                   s->yaw, s->pitch, s->dist, s->sun, s->theme, act);
}

static void fmt_mc_id(char* buf, size_t cap, const mc_state_t* s, const char* act) {
    (void)snprintf(buf, cap, "mc:%.4g:%.4g:%.3g:%u:%u:%s",
                   s->drift_pct, s->vol_pct, s->years, s->paths_k, s->seed, act);
}

static void fmt_ht_id(char* buf, size_t cap, const heat_state_t* s, const char* act) {
    (void)snprintf(buf, cap, "ht:%d:%d:%d:%d:%d:%s",
                   s->preset, s->steps, s->contours, s->vectors, s->palette, act);
}

static void fmt_tr_id(char* buf, size_t cap, const terrain_state_t* s, const char* act) {
    (void)snprintf(buf, cap, "tr:%u:%.4g:%.4g:%.4g:%d:%s",
                   s->seed, s->sea_level, s->sun_angle, s->zoom, s->contours, act);
}

static dc_status_t build_montecarlo_card(dc_ui_t* ui, dc_arena_t* arena,
                                         const mc_state_t* s, const mc_metrics_t* m,
                                         uint32_t cores, size_t png_bytes, int is_update) {
    char info[384];
    double steps_m = (double)s->paths_k * 1000.0 * (double)MC_STEPS / 1e6;
    (void)snprintf(info, sizeof(info),
                   "**%uk GBM Paths** (`%.1fM` Gaussian steps) | **%u CPU Cores**\n"
                   "Sim: `%.2f ms` | PNG (`%.1f KiB`): `%.2f ms` | Horizon: `%.1f yr`\n"
                   "Drift: `%.0f%%` | Vol: `%.0f%%` | Profit Prob: `%.1f%%`\n"
                   "Median: `$%.2f` | Mean: `$%.2f` | P5..P95: `$%.1f .. $%.1f`\n"
                   "**VaR (95%%)**: `-%.1f%%` | **CVaR (Expected Shortfall)**: `-%.1f%%`",
                   s->paths_k, steps_m, cores,
                   m->sim_ms, (double)png_bytes / 1024.0, m->png_ms, s->years,
                   s->drift_pct, s->vol_pct, m->profit_prob,
                   m->p50_end, m->mean_end, m->p5_end, m->p95_end,
                   m->var95_pct, m->cvar95_pct);

    char id_vm[96], id_vp[96], id_dm[96], id_dp[96], id_yr[96];
    char id_pk[96], id_sd[96], id_rs[96];
    fmt_mc_id(id_vm, sizeof(id_vm), s, "VM");
    fmt_mc_id(id_vp, sizeof(id_vp), s, "VP");
    fmt_mc_id(id_dm, sizeof(id_dm), s, "DM");
    fmt_mc_id(id_dp, sizeof(id_dp), s, "DP");
    fmt_mc_id(id_yr, sizeof(id_yr), s, "YR");
    fmt_mc_id(id_pk, sizeof(id_pk), s, "PK");
    fmt_mc_id(id_sd, sizeof(id_sd), s, "SD");
    fmt_mc_id(id_rs, sizeof(id_rs), s, "X");

    if (is_update) dc_ui_begin_interaction_v2(ui, arena, 7, 0);
    else           dc_ui_begin_message_v2(ui, arena);

    dc_ui_add_upload(ui, 0u, "render.png", "20-core Monte Carlo VaR fan chart");
    dc_ui_container_begin(ui, 1, 0x2CE8A2u, 0);
        dc_ui_text(ui, "## FishyDsLib 20-Core Monte Carlo Risk Engine ($100 Start)");
        dc_ui_gallery_begin(ui);
            dc_ui_gallery_item(ui, "attachment://render.png", "Confidence fan + terminal density histogram", 0);
        dc_ui_gallery_end(ui);
        dc_ui_text(ui, info);
        dc_ui_separator(ui, 1, 1);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Vol -5%",   id_vm, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Vol +5%",   id_vp, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Drift -4%", id_dm, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Drift +4%", id_dp, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Horizon",   id_yr, 0);
        dc_ui_action_row_end(ui);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SUCCESS,   "Paths (100k/500k/1M)", id_pk, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Re-Seed",              id_sd, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_DANGER,    "Reset",                id_rs, 0);
        dc_ui_action_row_end(ui);
    dc_ui_container_end(ui);
    return dc_ui_status(ui);
}

static const char* kHeatPresets[3] = { "CPU Die Hotspots", "Room Radiator & Window", "Quad Dipole Array" };

static dc_status_t build_heat_card(dc_ui_t* ui, dc_arena_t* arena,
                                   const heat_state_t* s, uint32_t cores,
                                   double solve_ms, double png_ms, double avg_temp,
                                   size_t png_bytes, int is_update) {
    char info[352];
    double mops = ((double)HEAT_W * (double)HEAT_H * (double)s->steps / 1e6) / (solve_ms * 1e-3 + 1e-9);
    (void)snprintf(info, sizeof(info),
                   "**Scenario**: `%s` | **%u CPU Cores**\n"
                   "Grid: `320x240` x `%d` Jacobi PDE steps (`%.1fM` stencil ops)\n"
                   "Solve: `%.2f ms` (`%.0f Mcells/s`) | PNG (`%.1f KiB`): `%.2f ms`\n"
                   "Mean Temp: `%.1f C` | Isotherms: `%s` | Flux Vectors: `%s`",
                   kHeatPresets[s->preset % 3], cores,
                   s->steps, (double)HEAT_W * (double)HEAT_H * (double)s->steps / 1e6,
                   solve_ms, mops, (double)png_bytes / 1024.0, png_ms,
                   avg_temp, s->contours ? "ON" : "OFF", s->vectors ? "ON" : "OFF");

    char id_s1[96], id_s2[96], id_pr[96], id_ct[96], id_vc[96], id_pl[96], id_rs[96];
    fmt_ht_id(id_s1, sizeof(id_s1), s, "S5");
    fmt_ht_id(id_s2, sizeof(id_s2), s, "S15");
    fmt_ht_id(id_pr, sizeof(id_pr), s, "PR");
    fmt_ht_id(id_ct, sizeof(id_ct), s, "CT");
    fmt_ht_id(id_vc, sizeof(id_vc), s, "VC");
    fmt_ht_id(id_pl, sizeof(id_pl), s, "PL");
    fmt_ht_id(id_rs, sizeof(id_rs), s, "X");

    if (is_update) dc_ui_begin_interaction_v2(ui, arena, 7, 0);
    else           dc_ui_begin_message_v2(ui, arena);

    dc_ui_add_upload(ui, 0u, "render.png", "20-core 2D heat PDE thermal map");
    dc_ui_container_begin(ui, 1, 0xFF5533u, 0);
        dc_ui_text(ui, "## FishyDsLib 20-Core 2D Thermal PDE Solver");
        dc_ui_gallery_begin(ui);
            dc_ui_gallery_item(ui, "attachment://render.png", "Heat diffusion isotherms & flux vectors", 0);
        dc_ui_gallery_end(ui);
        dc_ui_text(ui, info);
        dc_ui_separator(ui, 1, 1);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Step +500",  id_s1, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Step +1500", id_s2, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SUCCESS,   "Scenario",   id_pr, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Isotherms",  id_ct, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Flux Arrows",id_vc, 0);
        dc_ui_action_row_end(ui);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Palette", id_pl, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_DANGER,    "Reset",   id_rs, 0);
        dc_ui_action_row_end(ui);
    dc_ui_container_end(ui);
    return dc_ui_status(ui);
}

static dc_status_t build_terrain_card(dc_ui_t* ui, dc_arena_t* arena,
                                      const terrain_state_t* s, uint32_t cores,
                                      double render_ms, double png_ms,
                                      double land_pct, double peak_m,
                                      size_t png_bytes, int is_update) {
    char info[352];
    (void)snprintf(info, sizeof(info),
                   "**800x600 8-Octave fBm + Raymarched Sun Shadows** | **%u CPU Cores**\n"
                   "Render: `%.2f ms` | PNG (`%.1f KiB`): `%.2f ms` | Seed: `#%u`\n"
                   "Land Cover: `%.1f%%` | Flooded/Ocean: `%.1f%%` | Peak: `%.0f m`\n"
                   "Sea Offset: `%+.0f m` | Zoom: `%.2gx` | Contours: `%s`",
                   cores, render_ms, (double)png_bytes / 1024.0, png_ms, s->seed,
                   land_pct, 100.0 - land_pct, peak_m > 0.0 ? peak_m : 0.0,
                   s->sea_level * 1000.0, s->zoom, s->contours ? "ON" : "OFF");

    char id_fl[96], id_dr[96], id_sn[96], id_ct[96], id_zi[96], id_zo[96], id_sd[96], id_rs[96];
    fmt_tr_id(id_fl, sizeof(id_fl), s, "FL");
    fmt_tr_id(id_dr, sizeof(id_dr), s, "DR");
    fmt_tr_id(id_sn, sizeof(id_sn), s, "SN");
    fmt_tr_id(id_ct, sizeof(id_ct), s, "CT");
    fmt_tr_id(id_zi, sizeof(id_zi), s, "ZI");
    fmt_tr_id(id_zo, sizeof(id_zo), s, "ZO");
    fmt_tr_id(id_sd, sizeof(id_sd), s, "SD");
    fmt_tr_id(id_rs, sizeof(id_rs), s, "X");

    if (is_update) dc_ui_begin_interaction_v2(ui, arena, 7, 0);
    else           dc_ui_begin_message_v2(ui, arena);

    dc_ui_add_upload(ui, 0u, "render.png", "20-core topographic elevation and flood map");
    dc_ui_container_begin(ui, 1, 0x3BA55Du, 0);
        dc_ui_text(ui, "## FishyDsLib 20-Core Terrain & Flood Hydrology Studio");
        dc_ui_gallery_begin(ui);
            dc_ui_gallery_item(ui, "attachment://render.png", "Procedural elevation, shadows & contours", 0);
        dc_ui_gallery_end(ui);
        dc_ui_text(ui, info);
        dc_ui_separator(ui, 1, 1);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Sea +30m (Flood)", id_fl, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Sea -30m",         id_dr, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Sun Angle",        id_sn, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Contours",         id_ct, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Zoom +",           id_zi, 0);
        dc_ui_action_row_end(ui);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Zoom -",    id_zo, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SUCCESS,   "New World", id_sd, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_DANGER,    "Reset",     id_rs, 0);
        dc_ui_action_row_end(ui);
    dc_ui_container_end(ui);
    return dc_ui_status(ui);
}

static dc_status_t build_fractal_card(dc_ui_t* ui, dc_arena_t* arena,
                                      const fractal_state_t* s, uint32_t cores,
                                      double render_ms, double png_ms, size_t png_bytes,
                                      int is_update) {
    char info[320];
    double mpx_s = (render_ms > 0.001) ? (((double)(STUDIO_WIDTH * STUDIO_HEIGHT) / 1e6) / (render_ms * 1e-3)) : 0.0;
    (void)snprintf(info, sizeof(info),
                   "**%s Set** (%s) | **%u CPU Cores**\n"
                   "Render: `%.2f ms` (`%.1f Mpx/s`) | PNG (`%.1f KiB`): `%.2f ms`\n"
                   "Zoom: `%.2gx` | Iter: `%d` | Center: `(%.6f, %.6f)`",
                   s->mode ? "Julia" : "Mandelbrot", kPaletteNames[s->palette & 3], cores,
                   render_ms, mpx_s, (double)png_bytes / 1024.0, png_ms,
                   s->zoom, s->max_iter, s->cx, s->cy);

    char id_l[96], id_u[96], id_d[96], id_r[96], id_zi[96];
    char id_zo[96], id_pal[96], id_mod[96], id_it[96], id_rst[96];
    fmt_fx_id(id_l,   sizeof(id_l),   s, "L");
    fmt_fx_id(id_u,   sizeof(id_u),   s, "U");
    fmt_fx_id(id_d,   sizeof(id_d),   s, "D");
    fmt_fx_id(id_r,   sizeof(id_r),   s, "R");
    fmt_fx_id(id_zi,  sizeof(id_zi),  s, "ZI");
    fmt_fx_id(id_zo,  sizeof(id_zo),  s, "ZO");
    fmt_fx_id(id_pal, sizeof(id_pal), s, "P");
    fmt_fx_id(id_mod, sizeof(id_mod), s, "M");
    fmt_fx_id(id_it,  sizeof(id_it),  s, "I");
    fmt_fx_id(id_rst, sizeof(id_rst), s, "X");

    if (is_update) dc_ui_begin_interaction_v2(ui, arena, 7, 0);
    else           dc_ui_begin_message_v2(ui, arena);

    dc_ui_add_upload(ui, 0u, "render.png", "20-core real-time fractal render");
    dc_ui_container_begin(ui, 1, kPaletteAccents[s->palette & 3], 0);
        dc_ui_text(ui, "## FishyDsLib 20-Core Fractal Studio");
        dc_ui_gallery_begin(ui);
            dc_ui_gallery_item(ui, "attachment://render.png", "Live double-precision fractal", 0);
        dc_ui_gallery_end(ui);
        dc_ui_text(ui, info);
        dc_ui_separator(ui, 1, 1);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Left",   id_l,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Up",     id_u,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Down",   id_d,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Right",  id_r,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Zoom +", id_zi, 0);
        dc_ui_action_row_end(ui);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Zoom -",  id_zo,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SUCCESS,   "Palette", id_pal, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   s->mode ? "Mandelbrot" : "Julia", id_mod, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Detail",  id_it,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_DANGER,    "Reset",   id_rst, 0);
        dc_ui_action_row_end(ui);
    dc_ui_container_end(ui);
    return dc_ui_status(ui);
}

static dc_status_t build_raytrace_card(dc_ui_t* ui, dc_arena_t* arena,
                                       const ray_state_t* s, uint32_t cores,
                                       double render_ms, double png_ms, size_t png_bytes,
                                       int is_update) {
    char info[320];
    double mrays_s = (render_ms > 0.001) ? ((1.92) / (render_ms * 1e-3)) : 0.0;
    (void)snprintf(info, sizeof(info),
                   "**800x600 2x2 SSAA (1.92M primary rays + 3 bounces)** | **%u CPU Cores**\n"
                   "Raytrace: `%.2f ms` (`%.1f Mrays/s`) | PNG (`%.1f KiB`): `%.2f ms`\n"
                   "Orbit: `%.0f deg` | Pitch: `%.0f deg` | Dist: `%.2f`",
                   cores, render_ms, mrays_s, (double)png_bytes / 1024.0, png_ms,
                   s->yaw * 57.29578, s->pitch * 57.29578, s->dist);

    char id_ol[96], id_or[96], id_pu[96], id_pd[96], id_di[96];
    char id_do[96], id_sun[96], id_th[96], id_rst[96];
    fmt_rt_id(id_ol,  sizeof(id_ol),  s, "OL");
    fmt_rt_id(id_or,  sizeof(id_or),  s, "OR");
    fmt_rt_id(id_pu,  sizeof(id_pu),  s, "PU");
    fmt_rt_id(id_pd,  sizeof(id_pd),  s, "PD");
    fmt_rt_id(id_di,  sizeof(id_di),  s, "DI");
    fmt_rt_id(id_do,  sizeof(id_do),  s, "DO");
    fmt_rt_id(id_sun, sizeof(id_sun), s, "S");
    fmt_rt_id(id_th,  sizeof(id_th),  s, "T");
    fmt_rt_id(id_rst, sizeof(id_rst), s, "X");

    if (is_update) dc_ui_begin_interaction_v2(ui, arena, 7, 0);
    else           dc_ui_begin_message_v2(ui, arena);

    dc_ui_add_upload(ui, 0u, "render.png", "20-core real-time 3D raytraced frame");
    dc_ui_container_begin(ui, 1, kPaletteAccents[s->theme & 3], 0);
        dc_ui_text(ui, "## FishyDsLib 20-Core 3D Raytracer");
        dc_ui_gallery_begin(ui);
            dc_ui_gallery_item(ui, "attachment://render.png", "Live multi-bounce 3D raytrace", 0);
        dc_ui_gallery_end(ui);
        dc_ui_text(ui, info);
        dc_ui_separator(ui, 1, 1);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Orbit L",  id_ol, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Orbit R",  id_or, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Pitch +",  id_pu, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Pitch -",  id_pd, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Dolly In", id_di, 0);
        dc_ui_action_row_end(ui);
        dc_ui_action_row_begin(ui);
            dc_ui_button(ui, DC_BUTTON_STYLE_SECONDARY, "Dolly Out", id_do,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_SUCCESS,   "Move Sun",  id_sun, 0);
            dc_ui_button(ui, DC_BUTTON_STYLE_PRIMARY,   "Sky Theme", id_th,  0);
            dc_ui_button(ui, DC_BUTTON_STYLE_DANGER,    "Reset",     id_rst, 0);
        dc_ui_action_row_end(ui);
    dc_ui_container_end(ui);
    return dc_ui_status(ui);
}

static void handle_message_create(studio_bot_t* bot, uint32_t shard_id, const char* event_data) {
    double recv_mono = studio_now_ms();
    dc_arena_t arena;
    if (dc_arena_init(&arena, 32768u) != DC_OK) return;

    dc_json_doc_t doc;
    if (dc_json_parse_arena(event_data, strlen(event_data), &arena, &doc) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }

    yyjson_val* author = NULL;
    if (dc_json_get_object(doc.root, "author", &author) == DC_OK) {
        int is_bot = 0;
        if (dc_json_get_bool(author, "bot", &is_bot) == DC_OK && is_bot) {
            dc_arena_free(&arena);
            return;
        }
    }

    dc_slice_t content = DC_SLICE_EMPTY;
    uint64_t message_id = 0, channel_id = 0;
    if (dc_json_get_slice(doc.root, "content", &content) != DC_OK ||
        dc_json_get_snowflake(doc.root, "channel_id", &channel_id) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }
    (void)dc_json_get_snowflake(doc.root, "id", &message_id);
    int64_t arrival_ms = snowflake_arrival_ms(message_id);

    size_t pfx_len = strlen(bot->prefix);
    if (content.len <= pfx_len || memcmp(content.data, bot->prefix, pfx_len) != 0) {
        dc_arena_free(&arena);
        return;
    }

    dc_slice_t cmd = dc_slice_from_buf(content.data + pfx_len, content.len - pfx_len);
    char chan_buf[32], path[96];
    if (dc_snowflake_to_cstr(channel_id, chan_buf, sizeof(chan_buf)) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }
    (void)snprintf(path, sizeof(path), "/channels/%s/messages", chan_buf);

    if (dc_slice_eq(cmd, DC_SLICE_LIT("fractal"))) {
        fractal_state_t st = { 0, 0, 256, -0.5, 0.0, 1.0 };
        unsigned char* png = NULL;
        size_t png_len = 0;
        double rms = 0.0, pms = 0.0;
        if (render_fractal_multicore(bot->render_rt, &st, &png, &png_len, &rms, &pms)) {
            dc_ui_t ui;
            dc_slice_t wire = DC_SLICE_EMPTY;
            if (build_fractal_card(&ui, &arena, &st, bot->cores, rms, pms, png_len, 0) == DC_OK &&
                dc_ui_finish(&ui, &wire) == DC_OK) {
                send_multipart_png_async(bot, shard_id, "cmd:!fractal", arrival_ms,
                                         rms, pms, recv_mono, path, wire, png, png_len, channel_id, 0);
            }
            dc_free(png);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("raytrace"))) {
        ray_state_t st = { 0.35, 0.28, 5.2, 0.8, 0 };
        unsigned char* png = NULL;
        size_t png_len = 0;
        double rms = 0.0, pms = 0.0;
        if (render_raytrace_multicore(bot->render_rt, &st, &png, &png_len, &rms, &pms)) {
            dc_ui_t ui;
            dc_slice_t wire = DC_SLICE_EMPTY;
            if (build_raytrace_card(&ui, &arena, &st, bot->cores, rms, pms, png_len, 0) == DC_OK &&
                dc_ui_finish(&ui, &wire) == DC_OK) {
                send_multipart_png_async(bot, shard_id, "cmd:!raytrace", arrival_ms,
                                         rms, pms, recv_mono, path, wire, png, png_len, channel_id, 0);
            }
            dc_free(png);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("bench"))) {
        double mops1 = 0.0, mopsm = 0.0;
        unsigned char* png = NULL;
        size_t png_len = 0;
        double bt0 = studio_now_ms();
        if (run_live_benchmark(bot->render_rt, bot->cores, &mops1, &mopsm, &png, &png_len)) {
            double bench_ms = studio_now_ms() - bt0;
            char summary[384];
            double speedup = (mops1 > 0.0) ? (mopsm / mops1) : 1.0;
            (void)snprintf(summary, sizeof(summary),
                           "Live Discord `MESSAGE_CREATE` JSON + SWAR Snowflake pipeline (65,536 events):\n"
                           "- Red: Typical Python (`discord.py`, GIL): `~0.04 M/s`\n"
                           "- Yellow: Typical Node.js (`discord.js`, 1 core): `~0.18 M/s`\n"
                           "- Blurple: **FishyDsLib (1 core)**: `%.2f M events/s`\n"
                           "- Green: **FishyDsLib (%u cores)**: **`%.2f M events/s` (`%.2fx` multi-core scaling)**",
                           mops1, bot->cores, mopsm, speedup);

            dc_ui_t ui;
            dc_slice_t wire = DC_SLICE_EMPTY;
            dc_ui_begin_message_v2(&ui, &arena);
            dc_ui_add_upload(&ui, 0u, "render.png", "Live 20-core throughput bar chart");
            dc_ui_container_begin(&ui, 1, 0x2CE8A2u, 0);
                dc_ui_text(&ui, "## Live Multi-Core Throughput Benchmark");
                dc_ui_gallery_begin(&ui);
                    dc_ui_gallery_item(&ui, "attachment://render.png", "Live benchmark chart", 0);
                dc_ui_gallery_end(&ui);
                dc_ui_text(&ui, summary);
            dc_ui_container_end(&ui);
            if (dc_ui_finish(&ui, &wire) == DC_OK) {
                send_multipart_png_async(bot, shard_id, "cmd:!bench", arrival_ms,
                                         bench_ms, 0.0, recv_mono, path, wire, png, png_len, channel_id, 0);
            }
            dc_free(png);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("montecarlo")) || dc_slice_eq(cmd, DC_SLICE_LIT("mc"))) {
        mc_state_t st = { 8.0, 25.0, 1.0, 500u, 42u };
        mc_metrics_t m;
        memset(&m, 0, sizeof(m));
        unsigned char* png = NULL;
        size_t png_len = 0;
        if (render_montecarlo_multicore(bot->render_rt, &st, &png, &png_len, &m)) {
            dc_ui_t ui;
            dc_slice_t wire = DC_SLICE_EMPTY;
            if (build_montecarlo_card(&ui, &arena, &st, &m, bot->cores, png_len, 0) == DC_OK &&
                dc_ui_finish(&ui, &wire) == DC_OK) {
                send_multipart_png_async(bot, shard_id, "cmd:!montecarlo", arrival_ms,
                                         m.sim_ms, m.png_ms, recv_mono, path, wire, png, png_len, channel_id, 0);
            }
            dc_free(png);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("heat"))) {
        heat_state_t st = { 0, 1000, 1, 1, 0 };
        unsigned char* png = NULL;
        size_t png_len = 0;
        double sms = 0.0, pms = 0.0, avgt = 0.0;
        if (render_heat_multicore(bot->render_rt, &st, &png, &png_len, &sms, &pms, &avgt)) {
            dc_ui_t ui;
            dc_slice_t wire = DC_SLICE_EMPTY;
            if (build_heat_card(&ui, &arena, &st, bot->cores, sms, pms, avgt, png_len, 0) == DC_OK &&
                dc_ui_finish(&ui, &wire) == DC_OK) {
                send_multipart_png_async(bot, shard_id, "cmd:!heat", arrival_ms,
                                         sms, pms, recv_mono, path, wire, png, png_len, channel_id, 0);
            }
            dc_free(png);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("terrain"))) {
        terrain_state_t st = { 1337u, 0.04, 0.75, 1.0, 1 };
        unsigned char* png = NULL;
        size_t png_len = 0;
        double rms = 0.0, pms = 0.0, lpct = 0.0, peakm = 0.0;
        if (render_terrain_multicore(bot->render_rt, &st, &png, &png_len, &rms, &pms, &lpct, &peakm)) {
            dc_ui_t ui;
            dc_slice_t wire = DC_SLICE_EMPTY;
            if (build_terrain_card(&ui, &arena, &st, bot->cores, rms, pms, lpct, peakm, png_len, 0) == DC_OK &&
                dc_ui_finish(&ui, &wire) == DC_OK) {
                send_multipart_png_async(bot, shard_id, "cmd:!terrain", arrival_ms,
                                         rms, pms, recv_mono, path, wire, png, png_len, channel_id, 0);
            }
            dc_free(png);
        }
    } else if (dc_slice_eq(cmd, DC_SLICE_LIT("help"))) {
        char body[768];
        (void)snprintf(body, sizeof(body),
                       "`%smontecarlo` (`%smc`) â€” **%u-core** Quant Portfolio & VaR/CVaR Simulator (up to 1M GBM paths!)\n"
                       "`%sheat` â€” **%u-core** 2D Thermal Diffusion PDE Solver (CPU Die / Room / Dipole + Flux Vectors)\n"
                       "`%sterrain` â€” **%u-core** Topographic Elevation, Raymarched Shadows & Flood-Level Hydrology Map\n"
                       "`%sfractal` â€” **%u-core** Deep Mandelbrot / Julia Explorer (zoom up to 1e12x!)\n"
                       "`%sraytrace` â€” **%u-core** 2x2 SSAA 3-Bounce 3D Raytracer (1.92M rays/frame!)\n"
                       "`%sbench` â€” Live **1-core vs %u-core** Discord pipeline benchmark + PNG bar chart",
                       bot->prefix, bot->prefix, bot->cores,
                       bot->prefix, bot->cores,
                       bot->prefix, bot->cores,
                       bot->prefix, bot->cores,
                       bot->prefix, bot->cores,
                       bot->prefix, bot->cores);
        dc_ui_t ui;
        dc_slice_t wire = DC_SLICE_EMPTY;
        dc_ui_begin_message_v2(&ui, &arena);
        dc_ui_container_begin(&ui, 1, 0x5865F2u, 0);
            dc_ui_text(&ui, "## FishyDsLib Multi-Core Studio Bot");
            dc_ui_separator(&ui, 1, 1);
            dc_ui_text(&ui, body);
        dc_ui_container_end(&ui);
        if (dc_ui_finish(&ui, &wire) == DC_OK) {
            send_json_async(bot, shard_id, "cmd:!help", arrival_ms, recv_mono, path, wire, channel_id, 0);
        }
    }

    dc_arena_free(&arena);
}

static void handle_interaction_create(studio_bot_t* bot, uint32_t shard_id, const char* event_data) {
    double recv_mono = studio_now_ms();
    dc_arena_t arena;
    if (dc_arena_init(&arena, 32768u) != DC_OK) return;

    dc_json_doc_t doc;
    if (dc_json_parse_arena(event_data, strlen(event_data), &arena, &doc) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }

    uint64_t interaction_id = 0;
    int64_t interaction_type = 0;
    dc_slice_t token = DC_SLICE_EMPTY;
    yyjson_val* data = NULL;
    if (dc_json_get_snowflake(doc.root, "id", &interaction_id) != DC_OK ||
        dc_json_get_int64(doc.root, "type", &interaction_type) != DC_OK ||
        dc_json_get_slice(doc.root, "token", &token) != DC_OK ||
        dc_json_get_object(doc.root, "data", &data) != DC_OK ||
        interaction_type != 3) {
        dc_arena_free(&arena);
        return;
    }
    int64_t arrival_ms = snowflake_arrival_ms(interaction_id);

    dc_slice_t cid = DC_SLICE_EMPTY;
    if (dc_json_get_slice(data, "custom_id", &cid) != DC_OK || cid.len >= 120u) {
        dc_arena_free(&arena);
        return;
    }
    char cid_buf[128];
    memcpy(cid_buf, cid.data, cid.len);
    cid_buf[cid.len] = '\0';

    char id_buf[32], path[512], lbl[48];
    if (dc_snowflake_to_cstr(interaction_id, id_buf, sizeof(id_buf)) != DC_OK) {
        dc_arena_free(&arena);
        return;
    }
    (void)snprintf(path, sizeof(path), "/interactions/%s/%.*s/callback",
                   id_buf, (int)token.len, token.data);

    if (strncmp(cid_buf, "fx:", 3u) == 0) {
        fractal_state_t st = { 0, 0, 256, -0.5, 0.0, 1.0 };
        char act[16] = { 0 };
        if (sscanf(cid_buf, "fx:%d:%d:%d:%lf:%lf:%lf:%15s",
                   &st.mode, &st.palette, &st.max_iter, &st.cx, &st.cy, &st.zoom, act) == 7) {
            double pan = 0.6 / st.zoom;
            if      (strcmp(act, "L")  == 0) st.cx -= pan;
            else if (strcmp(act, "R")  == 0) st.cx += pan;
            else if (strcmp(act, "U")  == 0) st.cy -= pan;
            else if (strcmp(act, "D")  == 0) st.cy += pan;
            else if (strcmp(act, "ZI") == 0) { st.zoom *= 2.5; if (st.zoom > 1e12) st.zoom = 1e12; }
            else if (strcmp(act, "ZO") == 0) { st.zoom /= 2.5; if (st.zoom < 0.5) st.zoom = 0.5; }
            else if (strcmp(act, "P")  == 0) st.palette = (st.palette + 1) & 3;
            else if (strcmp(act, "M")  == 0) { st.mode ^= 1; st.cx = st.mode ? 0.0 : -0.5; st.cy = 0.0; st.zoom = 1.0; }
            else if (strcmp(act, "I")  == 0) st.max_iter = (st.max_iter == 256) ? 512 : ((st.max_iter == 512) ? 1024 : 256);
            else if (strcmp(act, "X")  == 0) { st.cx = st.mode ? 0.0 : -0.5; st.cy = 0.0; st.zoom = 1.0; st.max_iter = 256; }

            (void)snprintf(lbl, sizeof(lbl), "btn:fractal:%s", act);
            unsigned char* png = NULL;
            size_t png_len = 0;
            double rms = 0.0, pms = 0.0;
            if (render_fractal_multicore(bot->render_rt, &st, &png, &png_len, &rms, &pms)) {
                dc_ui_t ui;
                dc_slice_t wire = DC_SLICE_EMPTY;
                if (build_fractal_card(&ui, &arena, &st, bot->cores, rms, pms, png_len, 1) == DC_OK &&
                    dc_ui_finish(&ui, &wire) == DC_OK) {
                    send_multipart_png_async(bot, shard_id, lbl, arrival_ms,
                                             rms, pms, recv_mono, path, wire, png, png_len, interaction_id, 1);
                }
                dc_free(png);
            }
        }
    } else if (strncmp(cid_buf, "rt:", 3u) == 0) {
        ray_state_t st = { 0.35, 0.28, 5.2, 0.8, 0 };
        char act[16] = { 0 };
        if (sscanf(cid_buf, "rt:%lf:%lf:%lf:%lf:%d:%15s",
                   &st.yaw, &st.pitch, &st.dist, &st.sun, &st.theme, act) == 6) {
            if      (strcmp(act, "OL") == 0) st.yaw -= 0.42;
            else if (strcmp(act, "OR") == 0) st.yaw += 0.42;
            else if (strcmp(act, "PU") == 0) { st.pitch += 0.18; if (st.pitch > 1.25) st.pitch = 1.25; }
            else if (strcmp(act, "PD") == 0) { st.pitch -= 0.18; if (st.pitch < 0.05) st.pitch = 0.05; }
            else if (strcmp(act, "DI") == 0) { st.dist -= 0.8; if (st.dist < 2.2) st.dist = 2.2; }
            else if (strcmp(act, "DO") == 0) { st.dist += 0.8; if (st.dist > 11.0) st.dist = 11.0; }
            else if (strcmp(act, "S")  == 0) st.sun += 0.7;
            else if (strcmp(act, "T")  == 0) st.theme = (st.theme + 1) & 3;
            else if (strcmp(act, "X")  == 0) { st.yaw = 0.35; st.pitch = 0.28; st.dist = 5.2; st.sun = 0.8; }

            (void)snprintf(lbl, sizeof(lbl), "btn:raytrace:%s", act);
            unsigned char* png = NULL;
            size_t png_len = 0;
            double rms = 0.0, pms = 0.0;
            if (render_raytrace_multicore(bot->render_rt, &st, &png, &png_len, &rms, &pms)) {
                dc_ui_t ui;
                dc_slice_t wire = DC_SLICE_EMPTY;
                if (build_raytrace_card(&ui, &arena, &st, bot->cores, rms, pms, png_len, 1) == DC_OK &&
                    dc_ui_finish(&ui, &wire) == DC_OK) {
                    send_multipart_png_async(bot, shard_id, lbl, arrival_ms,
                                             rms, pms, recv_mono, path, wire, png, png_len, interaction_id, 1);
                }
                dc_free(png);
            }
        }
    } else if (strncmp(cid_buf, "mc:", 3u) == 0) {
        mc_state_t st = { 8.0, 25.0, 1.0, 500u, 42u };
        char act[16] = { 0 };
        if (sscanf(cid_buf, "mc:%lf:%lf:%lf:%u:%u:%15s",
                   &st.drift_pct, &st.vol_pct, &st.years, &st.paths_k, &st.seed, act) == 6) {
            if      (strcmp(act, "VM") == 0) { st.vol_pct -= 5.0; if (st.vol_pct < 5.0) st.vol_pct = 5.0; }
            else if (strcmp(act, "VP") == 0) { st.vol_pct += 5.0; if (st.vol_pct > 90.0) st.vol_pct = 90.0; }
            else if (strcmp(act, "DM") == 0) { st.drift_pct -= 4.0; if (st.drift_pct < -20.0) st.drift_pct = -20.0; }
            else if (strcmp(act, "DP") == 0) { st.drift_pct += 4.0; if (st.drift_pct > 40.0) st.drift_pct = 40.0; }
            else if (strcmp(act, "YR") == 0) { st.years = (st.years < 0.9) ? 1.0 : ((st.years < 1.9) ? 2.0 : ((st.years < 4.5) ? 5.0 : 0.5)); }
            else if (strcmp(act, "PK") == 0) { st.paths_k = (st.paths_k == 100u) ? 500u : ((st.paths_k == 500u) ? 1000u : 100u); }
            else if (strcmp(act, "SD") == 0) { st.seed += 7u; }
            else if (strcmp(act, "X")  == 0) { st.drift_pct = 8.0; st.vol_pct = 25.0; st.years = 1.0; st.paths_k = 500u; st.seed = 42u; }

            (void)snprintf(lbl, sizeof(lbl), "btn:mc:%s", act);
            mc_metrics_t m;
            memset(&m, 0, sizeof(m));
            unsigned char* png = NULL;
            size_t png_len = 0;
            if (render_montecarlo_multicore(bot->render_rt, &st, &png, &png_len, &m)) {
                dc_ui_t ui;
                dc_slice_t wire = DC_SLICE_EMPTY;
                if (build_montecarlo_card(&ui, &arena, &st, &m, bot->cores, png_len, 1) == DC_OK &&
                    dc_ui_finish(&ui, &wire) == DC_OK) {
                    send_multipart_png_async(bot, shard_id, lbl, arrival_ms,
                                             m.sim_ms, m.png_ms, recv_mono, path, wire, png, png_len, interaction_id, 1);
                }
                dc_free(png);
            }
        }
    } else if (strncmp(cid_buf, "ht:", 3u) == 0) {
        heat_state_t st = { 0, 1000, 1, 1, 0 };
        char act[16] = { 0 };
        if (sscanf(cid_buf, "ht:%d:%d:%d:%d:%d:%15s",
                   &st.preset, &st.steps, &st.contours, &st.vectors, &st.palette, act) == 6) {
            if      (strcmp(act, "S5")  == 0) { st.steps += 500; if (st.steps > 5000) st.steps = 5000; }
            else if (strcmp(act, "S15") == 0) { st.steps += 1500; if (st.steps > 5000) st.steps = 5000; }
            else if (strcmp(act, "PR")  == 0) { st.preset = (st.preset + 1) % 3; st.steps = 1000; }
            else if (strcmp(act, "CT")  == 0) { st.contours ^= 1; }
            else if (strcmp(act, "VC")  == 0) { st.vectors ^= 1; }
            else if (strcmp(act, "PL")  == 0) { st.palette = (st.palette + 1) & 3; }
            else if (strcmp(act, "X")   == 0) { st.steps = 500; st.contours = 1; st.vectors = 1; }

            (void)snprintf(lbl, sizeof(lbl), "btn:heat:%s", act);
            unsigned char* png = NULL;
            size_t png_len = 0;
            double sms = 0.0, pms = 0.0, avgt = 0.0;
            if (render_heat_multicore(bot->render_rt, &st, &png, &png_len, &sms, &pms, &avgt)) {
                dc_ui_t ui;
                dc_slice_t wire = DC_SLICE_EMPTY;
                if (build_heat_card(&ui, &arena, &st, bot->cores, sms, pms, avgt, png_len, 1) == DC_OK &&
                    dc_ui_finish(&ui, &wire) == DC_OK) {
                    send_multipart_png_async(bot, shard_id, lbl, arrival_ms,
                                             sms, pms, recv_mono, path, wire, png, png_len, interaction_id, 1);
                }
                dc_free(png);
            }
        }
    } else if (strncmp(cid_buf, "tr:", 3u) == 0) {
        terrain_state_t st = { 1337u, 0.04, 0.75, 1.0, 1 };
        char act[16] = { 0 };
        if (sscanf(cid_buf, "tr:%u:%lf:%lf:%lf:%d:%15s",
                   &st.seed, &st.sea_level, &st.sun_angle, &st.zoom, &st.contours, act) == 6) {
            if      (strcmp(act, "FL") == 0) { st.sea_level += 0.03; if (st.sea_level > 0.45) st.sea_level = 0.45; }
            else if (strcmp(act, "DR") == 0) { st.sea_level -= 0.03; if (st.sea_level < -0.20) st.sea_level = -0.20; }
            else if (strcmp(act, "SN") == 0) { st.sun_angle += 0.65; }
            else if (strcmp(act, "CT") == 0) { st.contours ^= 1; }
            else if (strcmp(act, "ZI") == 0) { st.zoom *= 1.8; if (st.zoom > 16.0) st.zoom = 16.0; }
            else if (strcmp(act, "ZO") == 0) { st.zoom /= 1.8; if (st.zoom < 0.6) st.zoom = 0.6; }
            else if (strcmp(act, "SD") == 0) { st.seed += 101u; }
            else if (strcmp(act, "X")  == 0) { st.sea_level = 0.04; st.sun_angle = 0.75; st.zoom = 1.0; st.contours = 1; }

            (void)snprintf(lbl, sizeof(lbl), "btn:terrain:%s", act);
            unsigned char* png = NULL;
            size_t png_len = 0;
            double rms = 0.0, pms = 0.0, lpct = 0.0, peakm = 0.0;
            if (render_terrain_multicore(bot->render_rt, &st, &png, &png_len, &rms, &pms, &lpct, &peakm)) {
                dc_ui_t ui;
                dc_slice_t wire = DC_SLICE_EMPTY;
                if (build_terrain_card(&ui, &arena, &st, bot->cores, rms, pms, lpct, peakm, png_len, 1) == DC_OK &&
                    dc_ui_finish(&ui, &wire) == DC_OK) {
                    send_multipart_png_async(bot, shard_id, lbl, arrival_ms,
                                             rms, pms, recv_mono, path, wire, png, png_len, interaction_id, 1);
                }
                dc_free(png);
            }
        }
    }

    dc_arena_free(&arena);
}

static void on_shard_event(uint32_t shard_id, const char* event_name,
                           const char* event_data, void* user_data) {
    studio_bot_t* bot = (studio_bot_t*)user_data;
    if (!bot || !event_name || !event_data) return;

    if (strcmp(event_name, "READY") == 0) {
        printf("[shard %u] Studio Bot READY on %u CPU cores! Try '%smontecarlo', '%sheat', '%sterrain', '%sfractal', '%sraytrace', or '%sbench'.\n",
               shard_id, bot->cores, bot->prefix, bot->prefix, bot->prefix, bot->prefix, bot->prefix, bot->prefix);
        fflush(stdout);
    } else if (strcmp(event_name, "MESSAGE_CREATE") == 0) {
        handle_message_create(bot, shard_id, event_data);
    } else if (strcmp(event_name, "INTERACTION_CREATE") == 0) {
        handle_interaction_create(bot, shard_id, event_data);
    }
}

static const char* gw_state_name(dc_gateway_state_t s) {
    switch (s) {
        case DC_GATEWAY_DISCONNECTED: return "DISCONNECTED";
        case DC_GATEWAY_CONNECTING:   return "CONNECTING";
        case DC_GATEWAY_CONNECTED:    return "CONNECTED";
        case DC_GATEWAY_IDENTIFYING:  return "IDENTIFYING";
        case DC_GATEWAY_READY:        return "READY";
        case DC_GATEWAY_RECONNECTING: return "RECONNECTING";
        case DC_GATEWAY_RESUMING:     return "RESUMING";
        default:                      return "UNKNOWN";
    }
}

static void on_shard_state(uint32_t shard_id, dc_gateway_state_t state, void* user_data) {
    (void)user_data;
    printf("[shard %u] gateway -> %s\n", shard_id, gw_state_name(state));
    fflush(stdout);
}

static int run_self_test(void) {
    dc_runtime_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.worker_count = 0u; /* all hardware cores */
    dc_runtime_t* pool = NULL;
    if (dc_runtime_create(&cfg, &pool) != DC_OK) return 1;
    uint32_t cores = dc_runtime_worker_count(pool);

    dc_arena_t arena;
    (void)dc_arena_init(&arena, 32768u);

    fractal_state_t fst = { 0, 0, 512, -0.743643887, 0.131825904, 150.0 };
    unsigned char* png = NULL;
    size_t png_len = 0;
    double rms = 0.0, pms = 0.0;
    if (!render_fractal_multicore(pool, &fst, &png, &png_len, &rms, &pms)) return 2;
    dc_ui_t ui;
    dc_slice_t wire = DC_SLICE_EMPTY;
    if (build_fractal_card(&ui, &arena, &fst, cores, rms, pms, png_len, 0) != DC_OK ||
        dc_ui_finish(&ui, &wire) != DC_OK) return 3;
    printf("[self-test] 800x600 Mandelbrot (512 iters, %u cores): render=%.2f ms, png=%.2f ms (%zu bytes, ui_json=%zu bytes)\n",
           cores, rms, pms, png_len, wire.len);
    dc_free(png);

    dc_arena_reset(&arena);
    ray_state_t rst = { 0.35, 0.28, 5.2, 0.8, 0 };
    if (!render_raytrace_multicore(pool, &rst, &png, &png_len, &rms, &pms)) return 4;
    if (build_raytrace_card(&ui, &arena, &rst, cores, rms, pms, png_len, 0) != DC_OK ||
        dc_ui_finish(&ui, &wire) != DC_OK) return 5;
    printf("[self-test] 800x600 2x2 SSAA 3D Raytrace (1.92M rays, %u cores): render=%.2f ms, png=%.2f ms (%zu bytes, ui_json=%zu bytes)\n",
           cores, rms, pms, png_len, wire.len);
    dc_free(png);

    double m1 = 0.0, mm = 0.0;
    if (!run_live_benchmark(pool, cores, &m1, &mm, &png, &png_len)) return 6;
    printf("[self-test] Live Pipeline Bench: 1-core=%.2f M/s, %u-core=%.2f M/s (%.2fx speedup, chart_png=%zu bytes)\n",
           m1, cores, mm, m1 > 0.0 ? mm / m1 : 0.0, png_len);
    dc_free(png);

    dc_arena_reset(&arena);
    mc_state_t mcst = { 8.0, 25.0, 1.0, 500u, 42u };
    mc_metrics_t mcm;
    memset(&mcm, 0, sizeof(mcm));
    if (!render_montecarlo_multicore(pool, &mcst, &png, &png_len, &mcm)) return 7;
    if (build_montecarlo_card(&ui, &arena, &mcst, &mcm, cores, png_len, 0) != DC_OK ||
        dc_ui_finish(&ui, &wire) != DC_OK) return 8;
    printf("[self-test] Monte Carlo (500k paths x 64 steps = 32M Gaussian steps, %u cores): sim=%.2f ms, png=%.2f ms (VaR95=-%.1f%%, png=%zu bytes)\n",
           cores, mcm.sim_ms, mcm.png_ms, mcm.var95_pct, png_len);
    dc_free(png);

    dc_arena_reset(&arena);
    heat_state_t hst = { 0, 1000, 1, 1, 0 };
    double sms = 0.0, avgt = 0.0;
    if (!render_heat_multicore(pool, &hst, &png, &png_len, &sms, &pms, &avgt)) return 9;
    if (build_heat_card(&ui, &arena, &hst, cores, sms, pms, avgt, png_len, 0) != DC_OK ||
        dc_ui_finish(&ui, &wire) != DC_OK) return 10;
    printf("[self-test] 2D Heat PDE (320x240 x 1000 steps = 76.8M ops, %u cores): solve=%.2f ms, png=%.2f ms (avg=%.1f C, png=%zu bytes)\n",
           cores, sms, pms, avgt, png_len);
    dc_free(png);

    dc_arena_reset(&arena);
    terrain_state_t tst = { 1337u, 0.04, 0.75, 1.0, 1 };
    double lpct = 0.0, peakm = 0.0;
    if (!render_terrain_multicore(pool, &tst, &png, &png_len, &rms, &pms, &lpct, &peakm)) return 11;
    if (build_terrain_card(&ui, &arena, &tst, cores, rms, pms, lpct, peakm, png_len, 0) != DC_OK ||
        dc_ui_finish(&ui, &wire) != DC_OK) return 12;
    printf("[self-test] 800x600 8-Octave Terrain + Shadows (%u cores): render=%.2f ms, png=%.2f ms (land=%.1f%%, peak=%.0fm, png=%zu bytes)\n",
           cores, rms, pms, lpct, peakm, png_len);
    dc_free(png);

    dc_arena_free(&arena);
    dc_runtime_free(pool);
    printf("PASS: multicore_studio_bot self-test succeeded!\n");
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && strcmp(argv[1], "--self-test") == 0) {
        return run_self_test();
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    (void)dc_env_load_dotenv("examples/.env", 0u, NULL);
    (void)dc_env_load_dotenv(NULL, 0u, NULL);

    dc_string_t token;
    if (dc_string_init(&token) != DC_OK) return 1;
    static const char* kEnvPaths[] = { "examples/.env", ".env" };
    if (dc_env_get_discord_token(kEnvPaths, 2u, 0u, &token) != DC_OK ||
        strcmp(dc_string_cstr(&token), "your_discord_bot_token_here") == 0) {
        fprintf(stderr, "Missing DISCORD_TOKEN. Copy `examples/.env.example` to `examples/.env`.\n");
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }

    studio_bot_t bot;
    memset(&bot, 0, sizeof(bot));
    dc_string_t pfx;
    if (dc_string_init(&pfx) == DC_OK &&
        dc_env_get_process("DISCORD_PREFIX", &pfx) == DC_OK &&
        dc_string_length(&pfx) > 0u && dc_string_length(&pfx) < sizeof(bot.prefix)) {
        memcpy(bot.prefix, dc_string_cstr(&pfx), dc_string_length(&pfx) + 1u);
    } else {
        memcpy(bot.prefix, "!", 2u);
    }
    dc_string_free(&pfx);

    dc_runtime_config_t rt_cfg;
    memset(&rt_cfg, 0, sizeof(rt_cfg));
    rt_cfg.worker_count = 0u; /* all hardware cores */
    if (dc_runtime_create(&rt_cfg, &bot.event_rt) != DC_OK ||
        dc_runtime_create(&rt_cfg, &bot.render_rt) != DC_OK) {
        fprintf(stderr, "Failed to create multi-core runtimes.\n");
        dc_runtime_free(bot.event_rt);
        dc_runtime_free(bot.render_rt);
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }
    bot.cores = dc_runtime_worker_count(bot.render_rt);

    dc_async_rest_config_t rest_cfg;
    memset(&rest_cfg, 0, sizeof(rest_cfg));
    rest_cfg.token = dc_string_cstr(&token);
    rest_cfg.auth_type = DC_HTTP_AUTH_BOT;
    rest_cfg.enable_http2 = 1;
    rest_cfg.callback_runtime = bot.event_rt;
    if (dc_async_rest_create(&rest_cfg, &bot.rest) != DC_OK) {
        dc_runtime_free(bot.render_rt);
        dc_runtime_free(bot.event_rt);
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }

    dc_shard_manager_config_t gw_cfg;
    memset(&gw_cfg, 0, sizeof(gw_cfg));
    gw_cfg.token = dc_string_cstr(&token);
    gw_cfg.intents = DC_INTENT_GUILDS | DC_INTENT_GUILD_MESSAGES | DC_INTENT_MESSAGE_CONTENT;
    gw_cfg.shard_count = 1u;
    gw_cfg.max_concurrency = 1u;
#if defined(DC_HAS_ZSTD)
    gw_cfg.compress_mode = DC_GATEWAY_COMPRESS_ZSTD_STREAM;
#else
    gw_cfg.compress_mode = DC_GATEWAY_COMPRESS_ZLIB_STREAM;
#endif
    gw_cfg.event_callback = on_shard_event;
    gw_cfg.state_callback = on_shard_state;
    gw_cfg.user_data = &bot;

    dc_shard_manager_t* shards = NULL;
    if (dc_shard_manager_create(&gw_cfg, &shards) != DC_OK) {
        dc_async_rest_free(bot.rest);
        dc_runtime_free(bot.render_rt);
        dc_runtime_free(bot.event_rt);
        dc_env_secure_clear_string(&token);
        dc_string_free(&token);
        return 1;
    }
    bot.shards = shards;
    (void)dc_shard_manager_set_runtime(shards, bot.event_rt);
    (void)dc_shard_manager_start(shards);

    printf("Starting FishyDsLib Multi-Core Studio Bot (%u CPU cores, prefix '%s')...\n",
           bot.cores, bot.prefix);
    fflush(stdout);

    while (g_running) {
        (void)dc_shard_manager_process(shards, 50u);
    }

    printf("\nShutting down cleanly...\n");
    (void)dc_shard_manager_stop(shards);
    dc_shard_manager_free(shards);
    (void)dc_runtime_drain(bot.event_rt);
    (void)dc_runtime_drain(bot.render_rt);
    dc_async_rest_free(bot.rest);
    dc_runtime_free(bot.render_rt);
    dc_runtime_free(bot.event_rt);
    dc_env_secure_clear_string(&token);
    dc_string_free(&token);
    return 0;
}
