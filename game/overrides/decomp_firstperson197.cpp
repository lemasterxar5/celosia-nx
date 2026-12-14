// v197: first person (Switch menu: Extras > First person), back after v171 (game/disabled/decomp_firstperson171.cpp.off).
//
// What changed from v171, from the research (sm64coopdx's first_person_cam.c, cylfox/sotc-camera-patches):
//  - the eye is not glued to a head bone (v171n-w chased the bone through the palettes and never sat right): like
//    sm64coopdx it is the player's physical position (the layout class centre: no animation bob) raised by a fixed
//    height (the menu's eye height x the class's bounding radius) and moved a little along the view (a neck pivot);
//  - nothing of the game's model hiding is changed: the game hides the models near its camera itself
//    (SetDisplayModelNearClippingSwitch, its skinned near clipping), so Wander's head is never in view;
//  - the view is a free camera of its own (yaw / pitch from the right stick, the menu's inversion included, pitch
//    limited to +-80 degrees: no auto-centring, cylfox's "autofocus" problem does not arise since the game's
//    direction is not used while first person applies);
//  - gameplay only: the game's near switch on (off in every demo), no event script, no title flow; the bow's aim
//    camera and any camera other than the main one keep the game's view.
// v198 (user, v197: "ni el cuerpo ni la espada se ven", Agro not drawn and flickering, first / third person flicker;
// "si quiero el cuerpo y lo demas, lo que no quiero es la cabeza"):
//  - while first person applies the game's near-model hiding is ignored by the clip functions (modelClipSkin here:
//    clipSkin; modelClipSolid in decomp_walk: nearOff): Wander's body, the sword, the bow and Agro are drawn;
//  - the head only is cut (headCut, called by sotc_native.cpp's palette readers): in the palette (camera space) of
//    a skinned model with Wander's head bone (19) near the eye, bone 19 and any bone near it on the head's side
//    (away from the neck bone 15) has its linear part zeroed: its vertices collapse onto the bone (not drawn);
//  - a camera other than the main one near the player (within 30 radii) gets the eye too (its own direction);
//  - [fp198] diagnosis: the eye calls by outcome every 600 calls, each new camera object, eye jumps.
// The game's camera keeps running unchanged (its springs, its collision): the eye and the free direction are put in
// the main camera object (+0x1E0 position, +0x1F0 direction, +0x200 up) only while update_camera_obj (0x1162E30)
// and update_camera_context (0x1160570) build the view, and the game's values are put back right after. The game
// maps the left stick with the view it is given, so the walk follows where the player looks (v171m).
#include "sotc_decomp.h"

#include "ps2_runtime_macros.h"
#include "runtime/ps2_memory.h"

#if defined(__SWITCH__)
#include <switch.h>
#include "../../PS2Recomp/ps2xRuntime/platform/switch/hybrid/live_settings.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace fp197
{
    using sotc_decomp::callGuest;

    constexpr uint32_t kUpdateCameraObj = 0x01162E30u, kUpdateCameraContext = 0x01160570u;
    constexpr uint32_t kMainCameraObj = 0x0141D390u; // get_main_cameraman_camera_obj
    constexpr uint32_t kPlayerObj = 0x01343410u;     // GAMEUTIL_get_player_obj
    constexpr uint32_t kLayoutClass = 0x010F1A20u;   // GetLayoutClass (a0 object -> v0 class)
    constexpr uint32_t kPos = 0x1E0u, kDir = 0x1F0u, kUp = 0x200u;
    constexpr uint32_t kNearSwitch = 0x0118BFD4u;  // SetDisplayModelNearClippingSwitch's value: off in every demo
    constexpr uint32_t kEventScript = 0x01466B0Cu; // getNowExecEventScriptObj's: an in-engine cinematic running

    // v198: clipSkin zeroes the game's near switch while it runs (any lane): the switch is read and written under this
    // lock only, so the gameplay check never sees clipSkin's 0 and two lanes never restore each other's value.
    std::mutex g_nearLock;
    void forgetWander(); // v206 (below)

    inline bool ok(uint32_t a, uint32_t bytes = 16u) { return a >= 0x100000u && a + bytes <= PS2_RAM_SIZE; }
    inline uint32_t u32(const uint8_t *r, uint32_t a) { uint32_t v; std::memcpy(&v, r + a, 4); return v; }
    inline float f32(const uint8_t *r, uint32_t a) { float v; std::memcpy(&v, r + a, 4); return v; }

    // A guest getter called as a jal would (its frame below ours); the whole context put back after it, only v0 kept.
    uint32_t guestCall(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t target, uint32_t a0, uint32_t ra)
    {
        R5900Context saved;
        std::memcpy(&saved, ctx, sizeof(saved));
        SET_GPR_U32(ctx, 4, a0);
        callGuest(rdram, ctx, runtime, target, ra, GPR_U32(ctx, 29) - 0x80u);
        const uint32_t v0 = GPR_U32(ctx, 2);
        std::memcpy(ctx, &saved, sizeof(saved));
        return v0;
    }

#if defined(__SWITCH__)
    uint64_t nowTick() { return armGetSystemTick(); }

    // The title screen (its background is a gameplay scene with the main camera and the near switch on): the flows'
    // script threads end each frame through scrRun (decomp_scriptvm.cpp calls noteFlow with its return address).
    std::atomic<uint64_t> g_titleTick{0};
    bool titleRecent()
    {
        const uint64_t t = g_titleTick.load(std::memory_order_relaxed);
        return t != 0 && nowTick() - t < armGetSystemTickFreq() / 2u;
    }
#endif
    void noteFlow(uint32_t ra)
    {
#if defined(__SWITCH__)
        struct Range { uint32_t from, to; };
        static constexpr Range kTitle[] = {
            {0x013568C8u, 0x01357648u}, // st_opflow (the opening / title flow)
            {0x01403558u, 0x01403908u}, // titlemenu
            {0x01402FE0u, 0x014033F0u}, // demo_title
            {0x013487E8u, 0x013488C0u}, // st_activedemoflow (the attract demo)
            {0x0134CB60u, 0x0134D628u}, // st_endingflow
        };
        for (const Range &r : kTitle)
            if (ra >= r.from && ra < r.to)
            {
                g_titleTick.store(nowTick(), std::memory_order_relaxed);
                return;
            }
#else
        (void)ra;
#endif
    }

#if defined(__SWITCH__)
    // The eye for the main camera object `obj` (true: written to `eye`).
    float g_centre[3]{}, g_radius = 0.0f;
    std::atomic<float> g_cutRadius{0.0f}; // the radius the head cut reads (render threads)
    float g_upW[3] = {0.0f, 1.0f, 0.0f};  // v203: the camera's up (world, unit) at the last eye
    std::atomic<uint32_t> g_player{0};      // v204: the player's object (GAMEUTIL_get_player_obj) at the last eye
    std::atomic<uint64_t> g_skipTick{0};    // v204: the last draw of the player's object left out
    bool eyeFor(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t obj, uint32_t ra, const float view[3], float eye[3])
    {
        if (!ok(obj + kUp))
            return false;
        const uint32_t player = guestCall(rdram, ctx, runtime, kPlayerObj, 0u, ra);
        if (!ok(player, 0x40u))
            return false;
        g_player.store(player, std::memory_order_relaxed);
        const uint32_t cls = guestCall(rdram, ctx, runtime, kLayoutClass, player, ra);
        if (!ok(cls, 0x200u))
            return false;
        const uint32_t centre = u32(rdram, cls + 0x134u), rec = u32(rdram, cls + 0x184u);
        if (!ok(centre) || !ok(rec + 0x20u, 4u))
            return false;
        const uint32_t db = u32(rdram, rec + 0x20u);
        if (!ok(db + 0x2Cu, 4u))
            return false;
        const float radius = f32(rdram, db + 0x2Cu) * f32(rdram, cls + 0x90u);
        if (!std::isfinite(radius) || radius <= 0.0f || radius > 1e5f)
            return false;
        float c[3], up[3];
        for (int i = 0; i < 3; ++i)
        {
            c[i] = f32(rdram, centre + 4u * i);
            up[i] = f32(rdram, obj + kUp + 4u * i);
        }
        const float ul = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        if (!std::isfinite(ul) || ul < 1e-6f || !std::isfinite(c[0] + c[1] + c[2]))
            return false;
        for (float &v : up)
            v /= ul;
        // The view flattened onto the ground: the eye sits a little ahead of the neck, towards where it looks.
        const float du = view[0] * up[0] + view[1] * up[1] + view[2] * up[2];
        float f[3] = {view[0] - du * up[0], view[1] - du * up[1], view[2] - du * up[2]};
        const float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        for (float &v : f)
            v = fl > 1e-6f ? v / fl : 0.0f;
        static const float heights[3] = {0.75f, 0.9f, 1.05f};
        const float eyeK = heights[std::clamp(celosia::live::settings().fpEye.load(std::memory_order_relaxed), 0, 2)];
        const float fwdK = 0.2f;
        for (int i = 0; i < 3; ++i)
            eye[i] = c[i] + up[i] * eyeK * radius + f[i] * fwdK * radius;
        std::memcpy(g_centre, c, 12);
        std::memcpy(g_upW, up, 12);
        g_radius = radius;
        g_cutRadius.store(radius, std::memory_order_relaxed);
        return true;
    }

    // The free camera: yaw / pitch about the world axis nearest the camera's up (kept while first person runs).
    struct Free
    {
        bool live = false;
        uint64_t lastTick = 0;
        float yaw = 0.0f, pitch = 0.0f;
        int axis = -1;
        float sign = 1.0f;
        float dir[3]{}, up[3]{};
    } g_free;

    void stepFree(const uint8_t *rdram, uint32_t obj)
    {
        float d[3], up[3];
        for (int i = 0; i < 3; ++i)
        {
            d[i] = f32(rdram, obj + kDir + 4u * i);
            up[i] = f32(rdram, obj + kUp + 4u * i);
        }
        const uint64_t now = nowTick(), freq = armGetSystemTickFreq();
        const bool restart = !g_free.live || now - g_free.lastTick > freq / 4u;
        if (restart || g_free.axis < 0)
        {
            int k = 0;
            for (int i = 1; i < 3; ++i)
                if (std::fabs(up[i]) > std::fabs(up[k]))
                    k = i;
            g_free.axis = k;
            g_free.sign = up[k] < 0.0f ? -1.0f : 1.0f;
        }
        const int k = g_free.axis;
        float u[3] = {0.0f, 0.0f, 0.0f};
        u[k] = g_free.sign;
        float e1[3] = {0.0f, 0.0f, 0.0f};
        e1[(k + 1) % 3] = 1.0f;
        const float e2[3] = {u[1] * e1[2] - u[2] * e1[1], u[2] * e1[0] - u[0] * e1[2], u[0] * e1[1] - u[1] * e1[0]};
        if (restart)
        {
            // The view starts where the game's camera looks.
            const float a = d[0] * e1[0] + d[1] * e1[1] + d[2] * e1[2], b = d[0] * e2[0] + d[1] * e2[1] + d[2] * e2[2];
            const float cu = d[0] * u[0] + d[1] * u[1] + d[2] * u[2];
            g_free.yaw = std::atan2(b, a);
            g_free.pitch = std::atan2(cu, std::sqrt(a * a + b * b));
            g_free.lastTick = now;
            std::fprintf(stderr, "[fp197] free view from the game's: yaw %.2f pitch %.2f, up axis %d%c\n", g_free.yaw, g_free.pitch, k, u[k] < 0 ? '-' : '+');
        }
        const float dt = std::fmin(0.1f, float(now - g_free.lastTick) / float(freq));
        g_free.lastTick = now;
        g_free.live = true;
        auto &live = celosia::live::settings();
        auto dead = [](float v) { return std::fabs(v) < 0.12f ? 0.0f : (v - std::copysign(0.12f, v)) / 0.88f; };
        const float lx = dead(live.fpLookX.load(std::memory_order_relaxed)), ly = dead(live.fpLookY.load(std::memory_order_relaxed));
        // v171w's signs (the user's: right turns right, up looks up; the pad's y is negative pushed up).
        const float rate = 2.6f; // radians a second at full stick
        g_free.yaw += lx * rate * dt;
        g_free.pitch -= ly * rate * 0.7f * dt;
        g_free.pitch = std::fmax(-1.40f, std::fmin(1.40f, g_free.pitch));
        g_free.yaw = std::remainder(g_free.yaw, 6.28318531f);
        const float dl = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        const float len = dl > 1e-6f && std::isfinite(dl) ? dl : 1.0f;
        const float cp = std::cos(g_free.pitch), sp = std::sin(g_free.pitch), cy = std::cos(g_free.yaw), sy = std::sin(g_free.yaw);
        for (int i = 0; i < 3; ++i)
            g_free.dir[i] = (cp * (cy * e1[i] + sy * e2[i]) + sp * u[i]) * len;
        const float ul = std::sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
        for (int i = 0; i < 3; ++i)
            g_free.up[i] = u[i] * (ul > 1e-6f && std::isfinite(ul) ? ul : 1.0f);
    }

    // The last eye built (a call on the worker lane uses it while it is under a quarter second old).
    struct Last
    {
        std::atomic<uint64_t> tick{0};
        std::atomic<uint32_t> obj{0};
        float eye[3]{};
    } g_last;
#endif

    // Runs the recompiled `fn` with the camera object's position, direction and up swapped while it runs.
    void withEye(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t fn, uint32_t obj, bool frame)
    {
        const auto original = sotc_decomp::recompiled(fn);
        if (!original)
            return;
#if defined(__SWITCH__)
        auto &live = celosia::live::settings();
        const bool lane = sotc_decomp::onWorkerLane(runtime);
        const uint32_t eventObj = u32(rdram, kEventScript);
        uint32_t nearValue;
        {
            std::lock_guard<std::mutex> lock(g_nearLock);
            nearValue = u32(rdram, kNearSwitch);
        }
        const bool fpOn = live.firstPerson.load(std::memory_order_relaxed), near = nearValue != 0u, title = titleRecent(),
                   event = eventObj != 0u;
        const bool want = fpOn && near && !title && !event;
        if (!lane)
        {
            static int lastState = -1;
            const int state = (fpOn ? 1 : 0) | (near ? 2 : 0) | (title ? 4 : 0) | (event ? 8 : 0);
            if (state != lastState)
            {
                std::fprintf(stderr, "[fp197] state: menu %d, near switch (gameplay) %d, title flow %d, event script %08x -> first person %s\n", fpOn, near, title,
                             eventObj, want ? "on" : "off");
                lastState = state;
            }
        }
        if (!want)
        {
            if (!lane)
            {
                g_free.live = false;
                g_last.tick.store(0, std::memory_order_relaxed);
                if (live.fpApplied.exchange(false, std::memory_order_relaxed))
                    forgetWander(); // v206: the objects learned again next time (a load moves them)
            }
            return original(rdram, ctx, runtime);
        }
        float eye[3];
        bool fresh = false, useFree = false;
        // v198 diagnosis (main lane): the calls by outcome
        static uint32_t nFresh = 0, nCached = 0, nNear = 0, nOther = 0, nFail = 0, nAll = 0;
        if (!lane && ok(obj + kUp))
        {
            {
                // every new (function, camera object) logged once
                static uint32_t seen[32][2];
                static uint32_t count = 0;
                bool known = false;
                for (uint32_t i = 0; i < count && !known; ++i)
                    known = seen[i][0] == fn && seen[i][1] == obj;
                if (!known && count < 32u)
                {
                    seen[count][0] = fn, seen[count][1] = obj;
                    ++count;
                    std::fprintf(stderr, "[fp198] camera update %s: camera %08x, ra %08x (new, %u)\n", frame ? "object" : "context", obj, GPR_U32(ctx, 31), count);
                }
            }
            if (nAll++ % 600u == 599u)
                std::fprintf(stderr, "[fp198] eye calls (main lane): fresh %u, kept %u, other camera near %u, other camera left %u, eye not built %u\n", nFresh, nCached, nNear,
                             nOther, nFail);
            const uint32_t mainObj = guestCall(rdram, ctx, runtime, kMainCameraObj, 0u, GPR_U32(ctx, 31));
            if (mainObj != obj)
            {
                // v198: a camera other than the main one near the player gets the last eye (its own direction)
                const uint64_t t = g_last.tick.load(std::memory_order_acquire);
                float p[3];
                for (int i = 0; i < 3; ++i)
                    p[i] = f32(rdram, obj + kPos + 4u * i) - g_centre[i];
                const float dist = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
                const bool take = t != 0 && nowTick() - t < armGetSystemTickFreq() / 4u && std::isfinite(dist) && dist < 30.0f * g_radius;
                static uint32_t logged = 0;
                if (logged++ % 300u == 0u)
                    std::fprintf(stderr, "[fp198] camera %08x is not the main one (%08x): %.2f from the player (radius %.3f) -> %s\n", obj, mainObj, dist, g_radius,
                                 take ? "eye applied" : "left alone");
                if (!take)
                {
                    ++nOther;
                    return original(rdram, ctx, runtime);
                }
                ++nNear;
                std::memcpy(eye, g_last.eye, 12);
                goto apply;
            }
            if (frame)
                stepFree(rdram, obj);
            useFree = g_free.live;
            const float *view = g_free.live ? g_free.dir : reinterpret_cast<const float *>(rdram + obj + kDir);
            float v[3];
            std::memcpy(v, view, 12);
            fresh = eyeFor(rdram, ctx, runtime, obj, GPR_U32(ctx, 31), v, eye);
            if (fresh)
            {
                // eye jumps (more than 2 radii in a call): the centre moving under the camera
                static float prev[3]{};
                static bool have = false;
                static uint32_t jumps = 0;
                const float dx = eye[0] - prev[0], dy = eye[1] - prev[1], dz = eye[2] - prev[2];
                if (have && dx * dx + dy * dy + dz * dz > 4.0f * g_radius * g_radius && jumps++ < 40u)
                    std::fprintf(stderr, "[fp198] eye jump %.2f (%s): %.2f %.2f %.2f -> %.2f %.2f %.2f\n", std::sqrt(dx * dx + dy * dy + dz * dz), frame ? "object" : "context",
                                 prev[0], prev[1], prev[2], eye[0], eye[1], eye[2]);
                std::memcpy(prev, eye, 12);
                have = true;
                ++nFresh;
            }
        }
        if (fresh)
        {
            std::memcpy(g_last.eye, eye, 12);
            g_last.obj.store(obj, std::memory_order_relaxed);
            g_last.tick.store(nowTick(), std::memory_order_release);
        }
        else
        {
            const uint64_t t = g_last.tick.load(std::memory_order_acquire);
            if (t == 0 || nowTick() - t > armGetSystemTickFreq() / 4u || g_last.obj.load(std::memory_order_relaxed) != obj)
            {
                if (!lane)
                    ++nFail;
                return original(rdram, ctx, runtime); // not the main camera (the bow's aim): the game's view
            }
            if (!lane)
                ++nCached;
            std::memcpy(eye, g_last.eye, 12);
            useFree = g_free.live;
        }
    apply:
        if (!live.fpApplied.exchange(true, std::memory_order_relaxed))
            std::fprintf(stderr, "[fp197] first person applied: centre %.2f %.2f %.2f radius %.3f eye %.2f %.2f %.2f\n", g_centre[0], g_centre[1], g_centre[2],
                         g_radius, eye[0], eye[1], eye[2]);
        uint8_t kept[0x30];
        std::memcpy(kept, rdram + obj + kPos, 0x30);
        std::memcpy(rdram + obj + kPos, eye, 12);
        if (useFree)
        {
            std::memcpy(rdram + obj + kDir, g_free.dir, 12);
            std::memcpy(rdram + obj + kUp, g_free.up, 12);
        }
        original(rdram, ctx, runtime);
        std::memcpy(rdram + obj + kPos, kept, 12);
        std::memcpy(rdram + obj + kDir, kept + 0x10, 12);
        std::memcpy(rdram + obj + kUp, kept + 0x20, 12);
#else
        (void)obj;
        (void)frame;
        original(rdram, ctx, runtime);
#endif
    }

    void updateCameraObj(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        withEye(rdram, ctx, runtime, kUpdateCameraObj, GPR_U32(ctx, 4), true);
    }
    void updateCameraContext(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        withEye(rdram, ctx, runtime, kUpdateCameraContext, GPR_U32(ctx, 5), false);
    }

    // v198: first person applies (the near hiding ignored, the head cut).
    bool nearOff()
    {
#if defined(__SWITCH__)
        return celosia::live::settings().fpApplied.load(std::memory_order_relaxed);
#else
        return false;
#endif
    }

    // v204 (user's v203 videos: pieces of Wander still drawn here and there): the walk's draw loop (decomp_walk) can
    // leave out an object's draw callback. v204 left out the player's object (GAMEUTIL_get_player_obj): the user's v204
    // video showed the head, the hair and the cape all drawn (that object is not his visible model) and the shape cuts
    // off. v205: the walk tells which object's draw callback runs (drawing); the object whose draw reads Wander's body
    // palette (29 bones, recognised by headCut) is his visible model: learned, then its draw is left out while first
    // person applies (his skinned parts, rigid parts and cloth: DispLayoutObjModel draws them all). The shape cuts
    // (the palettes, the rigid models at the eye, the cloth near his axis) apply while no draw was left out this
    // quarter second.
    // v206 (v205 log: three objects draw the body's palette, 01de6790 = the player's and two more, and v205 kept one
    // at a time; its skip also turned the shape cuts off, so the other two were drawn whole): every object that draws
    // the body's palette is kept (up to 8, forgotten when first person stops) and none of them is drawn; the shape cuts
    // stay on as well.
    thread_local uint32_t t_drawing = 0;
    std::mutex g_wanderLock;
    uint32_t g_wander[8]{};
    std::atomic<uint32_t> g_wanderCount{0};
    // v207: the chains whose palette was cut (headCut, below)
    std::mutex g_ownLock;
    uint32_t g_owns[32]{};
    std::atomic<uint32_t> g_ownCount{0};
    void drawing(uint32_t object) { t_drawing = object; }
    void forgetWander()
    {
        std::lock_guard<std::mutex> lk(g_wanderLock);
        g_wanderCount.store(0, std::memory_order_relaxed);
        g_ownCount.store(0, std::memory_order_relaxed); // v207: the chains
    }
    void learnWander()
    {
#if defined(__SWITCH__)
        const uint32_t object = t_drawing;
        if (object == 0u)
            return;
        std::lock_guard<std::mutex> lk(g_wanderLock);
        const uint32_t n = g_wanderCount.load(std::memory_order_relaxed);
        for (uint32_t i = 0; i < n; ++i)
            if (g_wander[i] == object)
                return;
        if (n >= 8u)
            return;
        g_wander[n] = object;
        g_wanderCount.store(n + 1u, std::memory_order_release);
        std::fprintf(stderr, "[fp206] Wander's object %u: %08x (it draws his body's palette; the player's object is %08x)\n", n + 1u, object,
                     g_player.load(std::memory_order_relaxed));
#endif
    }
    bool skipDraw(uint32_t object)
    {
#if defined(__SWITCH__)
        static constexpr bool kSkip = false; // v207: nothing left out (the head draws with the body's palette)
        if (!kSkip || object == 0u || !nearOff())
            return false;
        const uint32_t n = g_wanderCount.load(std::memory_order_acquire);
        for (uint32_t i = 0; i < n && i < 8u; ++i)
            if (g_wander[i] == object)
            {
                g_skipTick.store(nowTick(), std::memory_order_relaxed);
                return true;
            }
        return false;
#else
        (void)object;
        return false;
#endif
    }
    bool shapeCuts() { return true; } // v206: always (v205 turned them off once an object was left out)

    // v202 (user, v201: the head still drawn; the v198 video: Wander's face in front of the eye while the 29- and
    // 36-bone palettes were cut): the head is a rigid model, hidden by the game's near test until v198. In first person
    // the game's near test still hides a rigid model whose origin is within 0.75 radii of the eye (the head; the sword
    // and the bow are held farther). Each model (its LOD record) the near test meets within 2 radii logged once.
    bool rigidAtEye(float distance, uint32_t model)
    {
#if defined(__SWITCH__)
        const float r = g_cutRadius.load(std::memory_order_relaxed);
        if (!(r > 0.0f) || !std::isfinite(distance) || !shapeCuts())
            return false;
        const bool at = distance < 0.75f * r;
        if (distance < 2.0f * r)
        {
            static std::mutex lock;
            static uint32_t seen[64];
            static uint32_t count = 0;
            std::lock_guard<std::mutex> lk(lock);
            bool known = false;
            for (uint32_t i = 0; i < count && !known; ++i)
                known = seen[i] == model;
            if (!known && count < 64u)
            {
                seen[count++] = model;
                std::fprintf(stderr, "[fp202] rigid model %08x %.2f radii from the eye -> %s\n", model, distance / r, at ? "hidden (the game's near test)" : "drawn");
            }
        }
        return at;
#else
        (void)distance, (void)model;
        return false;
#endif
    }

    // v203 (user's v202 video: Wander's hair (brown) and cape (the white and black pattern) fill the view): they are
    // cloth grids (meshDisp, world-space vertices simulated on the CPU), not skinned parts. In first person a grid whose
    // centre lies within 0.8 radii of Wander's body axis (the layout centre from 0.6 radii below to 1.3 above, along the
    // camera's up) is not drawn; Agro's mane and tail hang farther. Each grid object within 3 radii logged once.
    bool clothHidden(const float centre[3], uint32_t object)
    {
#if defined(__SWITCH__)
        if (!nearOff() || !shapeCuts())
            return false;
        const float r = g_radius;
        if (!(r > 0.0f) || !std::isfinite(centre[0] + centre[1] + centre[2]))
            return false;
        float d[3];
        for (int i = 0; i < 3; ++i)
            d[i] = centre[i] - g_centre[i];
        const float along = std::fmax(-0.6f * r, std::fmin(1.3f * r, d[0] * g_upW[0] + d[1] * g_upW[1] + d[2] * g_upW[2]));
        float off = 0.0f;
        for (int i = 0; i < 3; ++i)
        {
            const float e = d[i] - along * g_upW[i];
            off += e * e;
        }
        off = std::sqrt(off);
        const bool hide = off < 0.8f * r;
        if (off < 3.0f * r)
        {
            static uint32_t seen[32];
            static uint32_t count = 0;
            bool known = false;
            for (uint32_t i = 0; i < count && !known; ++i)
                known = seen[i] == object;
            if (!known && count < 32u)
            {
                seen[count++] = object;
                std::fprintf(stderr, "[fp203] cloth grid %08x %.2f radii from Wander's axis -> %s\n", object, off / r, hide ? "hidden" : "drawn");
            }
        }
        return hide;
#else
        (void)centre, (void)object;
        return false;
#endif
    }

    // modelClipSkin (0x1098450, the skinned models' near hiding reads the switch): while first person applies it runs
    // with the switch read as 0, the game's value put back right after (v171g).
    constexpr uint32_t kClipSkin = 0x01098450u;
    void clipSkin(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const auto original = sotc_decomp::recompiled(kClipSkin);
        if (!original)
            return;
        if (nearOff())
        {
            std::lock_guard<std::mutex> lock(g_nearLock);
            uint32_t kept;
            std::memcpy(&kept, rdram + kNearSwitch, 4);
            const uint32_t zero = 0;
            std::memcpy(rdram + kNearSwitch, &zero, 4);
            original(rdram, ctx, runtime);
            uint32_t now;
            std::memcpy(&now, rdram + kNearSwitch, 4);
            if (now == 0u) // (the game's own write while it ran kept)
                std::memcpy(rdram + kNearSwitch, &kept, 4);
            return;
        }
        original(rdram, ctx, runtime);
    }

    // The head cut (sotc_native.cpp's palette readers: `pal` is qwords lo..hi of the VU palette, bone n at qwords
    // 4n..4n+3, each bone x view: camera space, the eye at the origin). Wander's skeleton (v171n/o logs): bone 19 the
    // head, 15 the neck below it (0.42 radii), the shoulders 14 / 16 (0.56 / 0.86 radii).
    thread_local bool t_noHeadCut = false;
#if defined(__SWITCH__)
    // v200 (user, v199: "la cabeza wander se sigue viendo"; log: the body's 29-bone palette was cut): Wander's pieces
    // upload only the bones they use (the head piece from bone 19 on: lo > 0, not recognised by v199). The last full
    // palette recognised (camera space, before the cut) is kept; a palette whose every bone's origin is within 0.25
    // radii of that bone's in it (the last frame's) is one of Wander's pieces: cut too.
    struct Known
    {
        std::mutex lock;
        uint32_t bones = 0;
        float t[64][3]{};
        uint64_t tick = 0;
    } g_known;
    void collapse(float *pal, uint32_t lo, uint32_t first, uint32_t last, const float point[3])
    {
        for (uint32_t b = first; b < last; ++b)
        {
            float *m = pal + (b * 4u - lo) * 4u;
            for (int c = 0; c < 3; ++c)
                m[4 * c] = m[4 * c + 1] = m[4 * c + 2] = 0.0f;
            m[12] = point[0], m[13] = point[1], m[14] = point[2];
        }
    }
#endif
    // v207: the chains (`own`, the instance's +0xc) whose palette was cut: read again (the kick's copies, the jobs)
    // they are cut whatever their bones look like then.
    bool knownOwn(uint32_t own)
    {
        const uint32_t n = g_ownCount.load(std::memory_order_acquire);
        for (uint32_t i = 0; i < n && i < 32u; ++i)
            if (g_owns[i] == own)
                return true;
        return false;
    }
    void learnOwn(uint32_t own)
    {
        if (own == 0u || knownOwn(own))
            return;
        std::lock_guard<std::mutex> lk(g_ownLock);
        const uint32_t n = g_ownCount.load(std::memory_order_relaxed);
        if (n >= 32u)
            return;
        g_owns[n] = own;
        g_ownCount.store(n + 1u, std::memory_order_release);
    }
    bool wanderDrawing()
    {
        const uint32_t object = t_drawing;
        if (object == 0u)
            return false;
        const uint32_t n = g_wanderCount.load(std::memory_order_acquire);
        for (uint32_t i = 0; i < n && i < 8u; ++i)
            if (g_wander[i] == object)
                return true;
        return false;
    }
    void headCut(float *pal, uint32_t lo, uint32_t hi, uint32_t own)
    {
#if defined(__SWITCH__)
        constexpr uint32_t kHead = 19u, kNeck = 15u;
        if (t_noHeadCut || !nearOff() || hi <= lo || hi > 64u * 4u || !shapeCuts())
            return;
        const float r = g_cutRadius.load(std::memory_order_relaxed);
        if (!(r > 0.0f))
            return;
        auto bone = [&](uint32_t b) { return pal + (b * 4u - lo) * 4u; };
        const uint32_t first = (lo + 3u) / 4u, last = hi / 4u;
        if (last <= first)
            return;
        bool full = false;
        float d19 = 0.0f, al = 0.0f;
        // v201: the body's palette only (29 bones from qword 0; v200's log: a 30-bone palette, head 2.08 radii away, was
        // taken for it)
        if (lo == 0u && last == 29u)
        {
            const float *h = bone(kHead) + 12, *n = bone(kNeck) + 12;
            d19 = std::sqrt(h[0] * h[0] + h[1] * h[1] + h[2] * h[2]);
            const float ax[3] = {h[0] - n[0], h[1] - n[1], h[2] - n[2]};
            al = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
            full = std::isfinite(d19) && d19 <= 2.5f * r && std::isfinite(al) && al >= 0.1f * r && al <= 1.5f * r;
        }
        float point[3];
        // v207 (v206: the head piece has no palette of its own, it draws with the one the body's draw left in VU memory:
        // with the body's objects left out the head was drawn whole): nothing is left out; every palette read by one of
        // Wander's objects (learned from a clear body palette) or from a chain cut before is cut, whatever its bones
        // look like (v203's misses: the bone test fails now and then, an arm or the hair came back).
        const bool byObject = wanderDrawing(), byOwn = knownOwn(own);
        if (!full && (byObject || byOwn))
        {
            learnOwn(own);
            std::memcpy(point, bone(first) + 12, 12);
            if (first <= kHead && kHead < last)
                std::memcpy(point, bone(kHead) + 12, 12);
            collapse(pal, lo, first, last, point);
            static std::atomic<uint32_t> calls{0};
            if (calls.fetch_add(1, std::memory_order_relaxed) % 4000u == 0u)
                std::fprintf(stderr, "[fp207] Wander's palette cut by %s: qwords %u..%u, chain %08x\n", byObject ? "his object" : "its chain", lo, hi, own);
            return;
        }
        if (full)
        {
            learnOwn(own);
            // Wander's body (v199): kept as the reference for his other pieces, then cut
            {
                std::lock_guard<std::mutex> lk(g_known.lock);
                g_known.bones = last;
                for (uint32_t b = first; b < last; ++b)
                    std::memcpy(g_known.t[b], bone(b) + 12, 12);
                for (uint32_t b = 0; b < first; ++b)
                    g_known.t[b][0] = g_known.t[b][1] = g_known.t[b][2] = NAN;
                g_known.tick = nowTick();
            }
            learnWander(); // v205
            std::memcpy(point, bone(kHead) + 12, 12);
            collapse(pal, lo, first, last, point);
            static std::atomic<uint32_t> calls{0};
            if (calls.fetch_add(1, std::memory_order_relaxed) % 2000u == 0u)
                std::fprintf(stderr, "[fp199] Wander not drawn: palette qwords %u..%u (%u bones), head bone %.2f radii from the eye, neck %.2f radii\n", lo, hi,
                             last - first, d19 / r, al / r);
            return;
        }
        float nearest = 1e30f;
        {
            // diagnosis: each new (lo, hi) of a palette with a bone within 1.5 radii of the eye, logged once
            for (uint32_t b = first; b < last; ++b)
            {
                const float *t = bone(b) + 12;
                nearest = std::fmin(nearest, std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]));
            }
            if (nearest < 1.5f * r)
            {
                static std::mutex seenLock;
                static uint32_t seen[48];
                static uint32_t count = 0;
                std::lock_guard<std::mutex> lk(seenLock);
                bool known = false;
                for (uint32_t i = 0; i < count && !known; ++i)
                    known = seen[i] == (lo << 16 | hi);
                if (!known && count < 48u)
                {
                    seen[count++] = lo << 16 | hi;
                    std::fprintf(stderr, "[fp200] palette near the eye: qwords %u..%u, nearest bone %.2f radii\n", lo, hi, nearest / r);
                }
            }
        }
        // one of Wander's other pieces? every bone it uploads where the body's was (the last frame's, 0.25 radii)
        {
            std::lock_guard<std::mutex> lk(g_known.lock);
            // v201 (user, v200: the head still drawn; log: a 36-bone palette, qwords 0..144, a bone 0.15 radii from the
            // eye, left alone because it has more bones than the body's 29): the bones it shares with the body are
            // compared (at least 4), its own extra bones (the hair, the head's) cut with them. A palette (up to 64
            // bones) with a bone within 0.35 radii of the eye is cut too: only Wander's head is that near.
            const bool fresh = g_known.bones != 0u && nowTick() - g_known.tick <= armGetSystemTickFreq() / 4u;
            const uint32_t shared = fresh && g_known.bones > first ? std::min(last, g_known.bones) - first : 0u;
            const bool atEye = nearest < 0.35f * r;
            if (shared < 4u && !atEye)
                return;
            float worst = 0.0f;
            for (uint32_t b = first; b < first + shared && !atEye; ++b)
            {
                const float *t = bone(b) + 12, *k = g_known.t[b];
                const float dx = t[0] - k[0], dy = t[1] - k[1], dz = t[2] - k[2];
                const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                if (!std::isfinite(d) || d > 0.25f * r)
                {
                    static std::atomic<uint32_t> misses{0};
                    if (misses.fetch_add(1, std::memory_order_relaxed) % 4000u == 0u)
                        std::fprintf(stderr, "[fp200] palette qwords %u..%u near Wander's skeleton left: bone %u %.2f radii off\n", lo, hi, b, d / r);
                    return;
                }
                worst = std::fmax(worst, d);
            }
            const uint32_t pb = (kHead >= first && kHead < last) ? kHead : first;
            std::memcpy(point, bone(pb) + 12, 12);
            collapse(pal, lo, first, last, point);
            learnOwn(own);
            static std::atomic<uint32_t> calls{0};
            if (calls.fetch_add(1, std::memory_order_relaxed) % 2000u == 0u)
                std::fprintf(stderr, "[fp201] Wander's piece not drawn: palette qwords %u..%u (bones %u..%u, %u shared with the body), worst %.3f radii, nearest %.2f radii%s\n",
                             lo, hi, first, last - 1u, shared, worst / r, nearest / r, atEye ? " (at the eye)" : "");
        }
#else
        (void)pal, (void)lo, (void)hi, (void)own;
#endif
    }
    void headCutVu(float *vu, uint32_t lo, uint32_t hi, uint32_t own) { headCut(vu + lo * 4u, lo, hi, own); }
    void noHeadCut(bool on) { t_noHeadCut = on; } // the shadow pass keeps the head
}

SOTC_DECOMP_UNCHECKED(0x01162E30u, update_camera_obj, fp197::updateCameraObj);
SOTC_DECOMP_UNCHECKED(0x01160570u, update_camera_context, fp197::updateCameraContext);
SOTC_DECOMP_UNCHECKED(0x01098450u, modelClipSkin, fp197::clipSkin);
