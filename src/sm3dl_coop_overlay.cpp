// Super Mario 3D World-style native couch co-op overlay for Super Mario 3D Land.
//
// Combines SM3DL's own RomFS UI assets (4x UI-upscaled & HD-pack compatible)
// with pre-rendered 4x-supersampled Nintendo-style glossy HUD sprites so every
// element matches Nintendo's cartridge HUD outline weight, gloss, and charm:
//   - Painted 3D Mario ('S') and Luigi ('T') heads from PictureFont20.bcfnt
//   - Chunky MarioFont32.bcfnt glyphs (pure white fill using Nintendo's native
//     built-in dark letter outline for razor-sharp contrast over any background)
//   - Glossy circular HUD ring + shadow from LayoutData/ButtonItemStock.szs
//     (MyItemFrame.bclim + MyItemShadow.bclim)
//   - 256x256 precomputed volumetric Fresnel soap bubble with iridescent thin-film
//     rim and curved spherical specular crescent
//   - Unified supersampled glossy Nintendo overhead player pins ('P1' / 'P2') with
//     smooth rounded pointer tails, white rims, and crisp dark outer contours
//
// Visual discipline (Super Mario 3D World style):
//   - Active 2P gameplay keeps all corners completely uncluttered.
//   - Bottom-right displays a single compact SM3DL-native indicator ONLY when P2
//     has not joined yet or is disconnected/sitting out (never duplicating an
//     on-screen floating bubble).

#include "sm3dl_coop_overlay.h"

#include "sm3dl_coop.h"
#include "starboard_title_hooks.h"
#include "ctr_single_screen_layout.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#if defined(__SWITCH__)
namespace Sm3dlNativeGame::SettingsMenuRuntime {
[[nodiscard]] float CameraZoomFactor();
} // namespace Sm3dlNativeGame::SettingsMenuRuntime
#endif

namespace Sm3dlSwitch {
namespace {

using StarboardCtr::PackRgba32;
using StarboardCtr::TitleOverlayCanvas;
using StarboardCtr::TitleOverlayFont;
using StarboardCtr::TitleOverlayInput;
using StarboardCtr::TitleOverlayInputResult;
using StarboardCtr::TitleOverlayRect;

constexpr float kPi = 3.14159265358979323846F;

struct ProjectedPoint {
    bool InFront = false;
    bool OnScreen = false;
    float X = 0.0F;
    float Y = 0.0F;
    float Depth = 1.0F;
    float DirX = 0.0F;
    float DirY = 0.0F;
};

struct CameraProjection {
    bool Valid = false;
    starboard::coop::Vec3 Eye{};
    starboard::coop::Vec3 XAxis{1.0F, 0.0F, 0.0F};
    starboard::coop::Vec3 YAxis{0.0F, 1.0F, 0.0F};
    starboard::coop::Vec3 ZAxis{0.0F, 0.0F, 1.0F};
    float ScreenW = 0.0F;
    float ScreenH = 0.0F;
    float InvTanHalfX = 1.0F;
    float InvTanHalfY = 1.0F;
    float HalfScreenHOverTanHalfY = 1.0F;
};

[[nodiscard]] CameraProjection MakeCameraProjection(const sm3dl::coop::CoopHudSnapshot& snap,
                                                    float screenW, float screenH,
                                                    float cameraZoom = 1.0F) noexcept {
    CameraProjection cam{};
    if (!snap.CamValid || screenW <= 1.0F || screenH <= 1.0F) {
        return cam;
    }
    namespace sc = starboard::coop;
    const auto safeNorm = [](sc::Vec3 v, sc::Vec3 fallback) noexcept -> sc::Vec3 {
        const float len = sc::Length(v);
        return len > 1e-5F ? (v * (1.0F / len)) : fallback;
    };
    cam.Valid = true;
    cam.Eye = snap.CamEye;
    cam.ZAxis = safeNorm(snap.CamEye - snap.CamTarget, sc::Vec3{0.0F, 0.0F, 1.0F});
    const sc::Vec3 upRef = safeNorm(snap.CamUp, sc::Vec3{0.0F, 1.0F, 0.0F});
    cam.XAxis = safeNorm(sc::Cross(upRef, cam.ZAxis), sc::Vec3{1.0F, 0.0F, 0.0F});
    cam.YAxis = sc::Cross(cam.ZAxis, cam.XAxis);
    cam.ScreenW = screenW;
    cam.ScreenH = screenH;
    const float fovY = std::clamp(snap.CamFovY, 0.25F, 2.0F);
    // Match ctr_single_screen.cpp TransformNextDrawProjectionRows(row0 * zoom, row1 * zoom / wide)
    // so the 3D soap bubble, pop burst, and pins stay dead-centered on Luigi at Close/Far/Very Far.
    const float zoom = std::clamp(cameraZoom, 0.5F, 1.5F);
    const float tanHalfY = std::tan(fovY * 0.5F);
    const float tanHalfX = tanHalfY * (screenW / screenH);
    cam.InvTanHalfY = (1.0F / tanHalfY) * zoom;
    cam.InvTanHalfX = (1.0F / tanHalfX) * zoom;
    cam.HalfScreenHOverTanHalfY = (screenH * 0.5F) * cam.InvTanHalfY;
    return cam;
}

[[nodiscard]] float LiveCourseCameraZoom() noexcept {
#if defined(__SWITCH__)
    return Sm3dlNativeGame::SettingsMenuRuntime::CameraZoomFactor();
#else
    return 1.0F;
#endif
}

[[nodiscard]] ProjectedPoint ProjectWorldPoint(const CameraProjection& cam,
                                               starboard::coop::Vec3 worldPos,
                                               float marginPx) noexcept {
    ProjectedPoint out{};
    if (!cam.Valid) {
        return out;
    }
    namespace sc = starboard::coop;
    const sc::Vec3 d = worldPos - cam.Eye;
    const float vx = sc::Dot(d, cam.XAxis);
    const float vy = sc::Dot(d, cam.YAxis);
    const float vz = -sc::Dot(d, cam.ZAxis);

    out.Depth = vz;
    if (vz > 5.0F) {
        out.InFront = true;
        const float invDepth = 1.0F / vz;
        const float ndcX = vx * invDepth * cam.InvTanHalfX;
        const float ndcY = vy * invDepth * cam.InvTanHalfY;
        out.X = (ndcX * 0.5F + 0.5F) * cam.ScreenW;
        out.Y = (0.5F - ndcY * 0.5F) * cam.ScreenH;
        out.OnScreen = out.X >= marginPx && out.X <= (cam.ScreenW - marginPx) &&
                       out.Y >= marginPx && out.Y <= (cam.ScreenH - marginPx);
        out.DirX = out.X - cam.ScreenW * 0.5F;
        out.DirY = out.Y - cam.ScreenH * 0.5F;
    } else {
        out.InFront = false;
        out.OnScreen = false;
        out.DirX = vx;
        out.DirY = -vy;
    }
    const float dirLen = std::sqrt(out.DirX * out.DirX + out.DirY * out.DirY);
    if (dirLen > 1e-4F) {
        const float invDirLen = 1.0F / dirLen;
        out.DirX *= invDirLen;
        out.DirY *= invDirLen;
    } else {
        out.DirX = 0.0F;
        out.DirY = 1.0F;
    }
    return out;
}

[[nodiscard]] float WorldRadiusToScreenPx(const CameraProjection& cam,
                                          float worldRadius, float depth) noexcept {
    if (depth <= 10.0F || !cam.Valid) {
        return 56.0F * (cam.ScreenH / 720.0F);
    }
    return (worldRadius / depth) * cam.HalfScreenHOverTanHalfY;
}

[[nodiscard]] inline float Smoothstep(float e0, float e1, float x) noexcept {
    const float t = std::clamp((x - e0) / (e1 - e0), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

[[nodiscard]] inline uint8_t ToU8(float v) noexcept {
    return static_cast<uint8_t>(std::clamp(std::lround(v * 255.0F), 0L, 255L));
}

// Precomputes a crisp 256x256 volumetric Nintendo-style soap bubble texture:
// subtle translucent sky-aqua glass hemisphere across the center (so Luigi feels
// enclosed inside a real 3D sphere), taut razor-crisp soap-film meniscus rim
// (zero blurry halo), vibrant pastel rainbow soap iridescence around the edge,
// and an unmistakable sharp curved glossy window-reflection crescent at upper-left.
std::vector<uint8_t> GenerateSoapBubbleRgba8(uint32_t size) {
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4U, 0U);
    const float invHalf = 2.0F / static_cast<float>(size);
    const float maxR = 0.94F;
    for (uint32_t y = 0U; y < size; ++y) {
        const float py = (static_cast<float>(y) + 0.5F) * invHalf - 1.0F;
        for (uint32_t x = 0U; x < size; ++x) {
            const float px = (static_cast<float>(x) + 0.5F) * invHalf - 1.0F;
            const float rRaw = std::sqrt(px * px + py * py);
            const float r = rRaw / maxR;

            float rr = 0.0F;
            float gg = 0.0F;
            float bb = 0.0F;
            float aa = 0.0F;

            // Subtle dark-teal micro-contour right at the outer glass silhouette
            // so the bubble edge reads crisp even over bright sand or white clouds.
            if (r >= 0.975F && r <= 1.035F) {
                const float outline = (1.0F - Smoothstep(0.995F, 1.028F, r)) *
                                      Smoothstep(0.975F, 0.992F, r) * 0.36F;
                rr = 0.08F * outline;
                gg = 0.30F * outline;
                bb = 0.44F * outline;
                aa = outline;
            }

            if (r < 1.0F) {
                const float nz = std::sqrt(std::max(0.0F, 1.0F - r * r));
                const float fresnel = std::pow(1.0F - nz, 2.0F);
                const float edgeCut = 1.0F - Smoothstep(0.978F, 1.0F, r);

                // Playful Super Mario 3D World pastel rainbow soap-film iridescence.
                const float ang = std::atan2(py, px);
                const float cyanW = 0.5F + 0.5F * std::cos(ang + 2.30F);   // upper-left vivid aqua
                const float pinkW = 0.5F + 0.5F * std::cos(ang - 0.55F);   // right/lower-right magenta-rose
                const float goldW = 0.5F + 0.5F * std::cos(ang - 2.15F);   // lower-left sunny gold-mint

                const float irid = Smoothstep(0.42F, 0.95F, r);
                const float baseR = 0.52F * (1.0F - irid) + (0.42F + 0.58F * pinkW + 0.24F * goldW) * irid;
                const float baseG = 0.88F * (1.0F - irid) + (0.70F + 0.28F * cyanW + 0.24F * goldW) * irid;
                const float baseB = 1.00F * (1.0F - irid) + (0.86F + 0.14F * cyanW + 0.14F * pinkW) * irid;

                // Translucent spherical glass dome (center alpha 0.14 -> rim alpha 0.68).
                const float domeA = (0.14F + 0.54F * fresnel) * edgeCut;
                rr = std::min(1.0F, baseR) * domeA + rr * (1.0F - domeA);
                gg = std::min(1.0F, baseG) * domeA + gg * (1.0F - domeA);
                bb = std::min(1.0F, baseB) * domeA + bb * (1.0F - domeA);
                aa = domeA + aa * (1.0F - domeA);

                // Taut, razor-crisp soap-film inner rim line (NOT a blurry Gaussian ring!).
                const float tautRim = Smoothstep(0.928F, 0.964F, r) * edgeCut * 0.88F;
                rr = 0.96F * tautRim + rr * (1.0F - tautRim);
                gg = 0.99F * tautRim + gg * (1.0F - tautRim);
                bb = 1.00F * tautRim + bb * (1.0F - tautRim);
                aa = tautRim + aa * (1.0F - tautRim);

                // Softly feathered curved glossy window-reflection crescent at upper-left (10:00..11:30).
                const float dAng = std::atan2(std::sin(ang + 2.32F), std::cos(ang + 2.32F));
                const float arcRadMask = Smoothstep(0.54F, 0.62F, r) * (1.0F - Smoothstep(0.73F, 0.82F, r));
                const float arcAngMask = 1.0F - Smoothstep(0.24F, 0.50F, std::fabs(dAng));
                const float crescent = arcRadMask * arcAngMask * 0.90F * edgeCut;

                // Soft glass specular droplet bead slightly clockwise along the curve.
                const float beadDx = px - (-0.16F);
                const float beadDy = py - (-0.64F);
                const float beadDist = std::sqrt(beadDx * beadDx + beadDy * beadDy);
                const float bead = (1.0F - Smoothstep(0.040F, 0.082F, beadDist)) * 0.86F * edgeCut;

                // Soft lower-right glossy rim bounce arc.
                const float dAng3 = std::atan2(std::sin(ang - 0.78F), std::cos(ang - 0.78F));
                const float bounceRad = Smoothstep(0.75F, 0.82F, r) * (1.0F - Smoothstep(0.88F, 0.93F, r));
                const float bounceAng = 1.0F - Smoothstep(0.26F, 0.58F, std::fabs(dAng3));
                const float bounce = bounceRad * bounceAng * 0.52F * edgeCut;

                const float spec = std::clamp(crescent + bead + bounce, 0.0F, 0.95F);
                rr = 1.0F * spec + rr * (1.0F - spec);
                gg = 1.0F * spec + gg * (1.0F - spec);
                bb = 1.0F * spec + bb * (1.0F - spec);
                aa = spec + aa * (1.0F - spec);
            }

            if (aa > 1e-4F) {
                const float invA = 1.0F / aa;
                const size_t idx = (static_cast<size_t>(y) * size + x) * 4U;
                rgba[idx + 0U] = ToU8(rr * invA);
                rgba[idx + 1U] = ToU8(gg * invA);
                rgba[idx + 2U] = ToU8(bb * invA);
                rgba[idx + 3U] = ToU8(aa);
            }
        }
    }
    return rgba;
}

// Smooth minimum (polynomial smin) for blending rounded pill + pointer tail
// into a single unified organic Nintendo badge silhouette with zero harsh corners.
[[nodiscard]] inline float SmoothMin(float a, float b, float k) noexcept {
    const float h = std::clamp(0.5F + 0.5F * (b - a) / k, 0.0F, 1.0F);
    return b * (1.0F - h) + a * h - k * h * (1.0F - h);
}

[[nodiscard]] inline float SdRoundedBox(float px, float py, float bx, float by, float r) noexcept {
    const float qx = std::fabs(px) - bx + r;
    const float qy = std::fabs(py) - by + r;
    const float outD = std::sqrt(std::max(qx, 0.0F) * std::max(qx, 0.0F) +
                                 std::max(qy, 0.0F) * std::max(qy, 0.0F));
    const float inD = std::min(std::max(qx, qy), 0.0F);
    return outD + inD - r;
}

// Exact signed distance to a strictly symmetric downward-pointing isosceles triangle
// with rounded corners (base at y = topY from -halfW..+halfW, tip at (0, tipY)).
[[nodiscard]] inline float SdSymDownTri(float px, float py, float topY, float tipY, float halfW, float cornerR) noexcept {
    const float ax = std::fabs(px);
    const float h = std::max(1.0F, tipY - topY);
    // Project (ax, py) onto right sloped edge A=(halfW, topY) -> B=(0, tipY).
    const float abx = -halfW;
    const float aby = h;
    const float t1 = std::clamp(((ax - halfW) * abx + (py - topY) * aby) / (abx * abx + aby * aby), 0.0F, 1.0F);
    const float dSlope = std::hypot(ax - (halfW + abx * t1), py - (topY + aby * t1));
    // Project onto top horizontal edge (0..halfW, topY).
    const float tx = std::clamp(ax, 0.0F, halfW);
    const float dTop = std::hypot(ax - tx, py - topY);
    const float dEdge = std::min(dSlope, dTop);
    // Strictly inside iff py in [topY, tipY] and ax <= halfW * (tipY - py) / h.
    const bool inside = (py >= topY) && (py <= tipY) && (ax * h <= halfW * (tipY - py));
    return (inside ? -dEdge : dEdge) - cornerR;
}

// Precomputes a razor-sharp 256x168 Super Mario 3D World style unified glossy player badge:
// roomy rounded character-coloured pill smoothly welded via SmoothMin to a strictly symmetric
// downward pointer tip (zero colliding inner black divider bar!), framed by a crisp white inner
// rim and SM3DL's signature thick dark outer contour.
std::vector<uint8_t> GeneratePlayerPinRgba8(uint32_t w, uint32_t h,
                                            std::array<float, 3> topRgb,
                                            std::array<float, 3> botRgb) {
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4U, 0U);
    const float cx = static_cast<float>(w) * 0.5F;
    const float pillCy = static_cast<float>(h) * 0.37F;
    const float pillHalfW = static_cast<float>(w) * 0.38F;
    const float pillHalfH = static_cast<float>(h) * 0.285F;
    const float pillR = pillHalfH;
    // Start the triangle base inside the lower pill body and weld with SmoothMin so the
    // badge and pointer form ONE seamless, symmetric Nintendo speech-pin silhouette!
    const float triTopY = pillCy + pillHalfH * 0.52F;
    const float triTipY = static_cast<float>(h) * 0.885F;
    const float triHalfW = static_cast<float>(w) * 0.115F;
    const float triCornerR = 4.0F;

    auto shapeSdf = [&](float x, float y) noexcept -> float {
        const float dBox = SdRoundedBox(x - cx, y - pillCy, pillHalfW, pillHalfH, pillR);
        const float dTri = SdSymDownTri(x - cx, y, triTopY, triTipY, triHalfW, triCornerR);
        return SmoothMin(dBox, dTri, 7.0F);
    };

    const float whiteBand = 4.2F;
    const float darkBand = 10.6F;
    for (uint32_t y = 0U; y < h; ++y) {
        const float fy = static_cast<float>(y) + 0.5F;
        for (uint32_t x = 0U; x < w; ++x) {
            const float fx = static_cast<float>(x) + 0.5F;
            const float d = shapeSdf(fx, fy);
            const float dSh = shapeSdf(fx, fy - 5.5F);

            // Soft warm drop shadow underneath unified pin.
            const float shAlpha = (1.0F - Smoothstep(darkBand - 1.5F, darkBand + 8.5F, dSh)) * 0.42F;
            float r = 0.06F * shAlpha;
            float g = 0.04F * shAlpha;
            float b = 0.02F * shAlpha;
            float a = shAlpha;

            // Thick dark SM3DL outer contour.
            const float outerCov = 1.0F - Smoothstep(darkBand - 1.2F, darkBand + 1.1F, d);
            if (outerCov > 1e-4F) {
                const float cr = 0.11F, cg = 0.08F, cb = 0.06F;
                r = cr * outerCov + r * (1.0F - outerCov);
                g = cg * outerCov + g * (1.0F - outerCov);
                b = cb * outerCov + b * (1.0F - outerCov);
                a = outerCov + a * (1.0F - outerCov);
            }

            // Crisp glossy white Nintendo inner rim right inside the dark contour.
            const float rimCov = 1.0F - Smoothstep(whiteBand - 1.1F, whiteBand + 1.0F, d);
            if (rimCov > 1e-4F) {
                r = 1.0F * rimCov + r * (1.0F - rimCov);
                g = 1.0F * rimCov + g * (1.0F - rimCov);
                b = 1.0F * rimCov + b * (1.0F - rimCov);
                a = rimCov + a * (1.0F - rimCov);
            }

            // Vibrant glossy Nintendo character-coloured interior + soft upper toy highlight.
            const float fillCov = 1.0F - Smoothstep(-1.1F, 1.0F, d);
            if (fillCov > 1e-4F) {
                const float vt = std::clamp((fy - (pillCy - pillHalfH)) / (triTipY - (pillCy - pillHalfH)), 0.0F, 1.0F);
                float fr = topRgb[0] * (1.0F - vt) + botRgb[0] * vt;
                float fg = topRgb[1] * (1.0F - vt) + botRgb[1] * vt;
                float fb = topRgb[2] * (1.0F - vt) + botRgb[2] * vt;
                const float gloss = (1.0F - Smoothstep(pillCy - pillHalfH * 0.14F, pillCy + pillHalfH * 0.12F, fy)) *
                                    Smoothstep(0.0F, -6.5F, d) * 0.28F;
                fr = std::min(1.0F, fr + gloss);
                fg = std::min(1.0F, fg + gloss);
                fb = std::min(1.0F, fb + gloss);
                r = fr * fillCov + r * (1.0F - fillCov);
                g = fg * fillCov + g * (1.0F - fillCov);
                b = fb * fillCov + b * (1.0F - fillCov);
                a = fillCov + a * (1.0F - fillCov);
            }

            if (a > 1e-4F) {
                const float invA = 1.0F / a;
                const size_t idx = (static_cast<size_t>(y) * w + x) * 4U;
                rgba[idx + 0U] = ToU8(r * invA);
                rgba[idx + 1U] = ToU8(g * invA);
                rgba[idx + 2U] = ToU8(b * invA);
                rgba[idx + 3U] = ToU8(a);
            }
        }
    }
    return rgba;
}

// Precomputes an authentic angled Nintendo Switch/3DS shoulder-button silhouette
// (generous curved outer upper shoulder on left for L, right for R) with thick SM3DL
// dark contour, crisp white inner rim, and glossy dark-charcoal keycap face.
std::vector<uint8_t> GenerateShoulderCapRgba8(uint32_t w, uint32_t h, bool rightSide) {
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4U, 0U);
    const float cx = static_cast<float>(w) * 0.5F;
    const float cy = static_cast<float>(h) * 0.5F;
    const float bx = static_cast<float>(w) * 0.37F;
    const float by = static_cast<float>(h) * 0.34F;

    auto capSdf = [&](float x, float y) noexcept -> float {
        const float lx = rightSide ? -(x - cx) : (x - cx);
        const float ly = y - cy;
        // Per-corner radii: large sloped outer-top shoulder (top-left for L), crisp smaller inner corners.
        const float rad = (ly < 0.0F)
                              ? (lx < 0.0F ? by * 1.48F : by * 0.44F)
                              : (lx < 0.0F ? by * 0.48F : by * 0.44F);
        const float r = std::min(rad, std::min(bx, by));
        const float qx = std::fabs(lx) - bx + r;
        const float qy = std::fabs(ly) - by + r;
        const float outD = std::sqrt(std::max(qx, 0.0F) * std::max(qx, 0.0F) +
                                     std::max(qy, 0.0F) * std::max(qy, 0.0F));
        return outD + std::min(std::max(qx, qy), 0.0F) - r;
    };

    const float whiteBand = 3.2F;
    const float darkBand = 7.4F;
    for (uint32_t y = 0U; y < h; ++y) {
        const float fy = static_cast<float>(y) + 0.5F;
        for (uint32_t x = 0U; x < w; ++x) {
            const float fx = static_cast<float>(x) + 0.5F;
            const float d = capSdf(fx, fy);
            const float dSh = capSdf(fx, fy - 4.0F);
            const float shA = (1.0F - Smoothstep(darkBand - 1.2F, darkBand + 6.0F, dSh)) * 0.38F;
            float r = 0.06F * shA, g = 0.04F * shA, b = 0.02F * shA, a = shA;

            const float outerCov = 1.0F - Smoothstep(darkBand - 1.1F, darkBand + 1.0F, d);
            if (outerCov > 1e-4F) {
                r = 0.10F * outerCov + r * (1.0F - outerCov);
                g = 0.07F * outerCov + g * (1.0F - outerCov);
                b = 0.05F * outerCov + b * (1.0F - outerCov);
                a = outerCov + a * (1.0F - outerCov);
            }
            const float rimCov = 1.0F - Smoothstep(whiteBand - 1.0F, whiteBand + 1.0F, d);
            if (rimCov > 1e-4F) {
                r = 0.98F * rimCov + r * (1.0F - rimCov);
                g = 0.98F * rimCov + g * (1.0F - rimCov);
                b = 0.98F * rimCov + b * (1.0F - rimCov);
                a = rimCov + a * (1.0F - rimCov);
            }
            const float fillCov = 1.0F - Smoothstep(-1.0F, 1.0F, d);
            if (fillCov > 1e-4F) {
                const float vt = std::clamp((fy - (cy - by)) / (2.0F * by), 0.0F, 1.0F);
                const float gloss = (1.0F - Smoothstep(cy - by * 0.12F, cy + by * 0.15F, fy)) * 0.14F;
                const float fr = std::min(1.0F, 0.25F * (1.0F - vt) + 0.14F * vt + gloss);
                const float fg = std::min(1.0F, 0.27F * (1.0F - vt) + 0.15F * vt + gloss);
                const float fb = std::min(1.0F, 0.32F * (1.0F - vt) + 0.19F * vt + gloss);
                r = fr * fillCov + r * (1.0F - fillCov);
                g = fg * fillCov + g * (1.0F - fillCov);
                b = fb * fillCov + b * (1.0F - fillCov);
                a = fillCov + a * (1.0F - fillCov);
            }
            if (a > 1e-4F) {
                const float invA = 1.0F / a;
                const size_t idx = (static_cast<size_t>(y) * w + x) * 4U;
                rgba[idx + 0U] = ToU8(r * invA);
                rgba[idx + 1U] = ToU8(g * invA);
                rgba[idx + 2U] = ToU8(b * invA);
                rgba[idx + 3U] = ToU8(a);
            }
        }
    }
    return rgba;
}

struct CoopOverlayAssets {
    struct StagedImage {
        std::vector<uint8_t> Rgba8{};
        uint32_t Width = 0U;
        uint32_t Height = 0U;
    };

    struct StagedBundle {
        uint64_t Generation = ~uint64_t{0ULL};
        StagedImage MarioHead{};
        StagedImage LuigiHead{};
        float MarioHeadAspect = 1.0F;
        float LuigiHeadAspect = 1.0F;
        StagedImage ItemFrame{};
        StagedImage ItemShadow{};
        StagedImage Bubble{};
        StagedImage PinRed{};
        StagedImage PinGreen{};
        StagedImage PinBlue{};
        StagedImage CapL{};
        StagedImage CapR{};
    };

    uint64_t Generation = ~uint64_t{0ULL};
    bool AttemptedLoad = false;

    uint32_t MarioHeadTex = 0U;
    uint32_t LuigiHeadTex = 0U;
    float MarioHeadAspect = 1.0F;
    float LuigiHeadAspect = 1.0F;

    uint32_t ItemFrameTex = 0U;   // ButtonItemStock.szs :: timg/MyItemFrame.bclim
    uint32_t ItemShadowTex = 0U;  // ButtonItemStock.szs :: timg/MyItemShadow.bclim

    uint32_t BubbleTex = 0U;      // 256x256 precomputed volumetric Fresnel soap bubble
    uint32_t PinRedTex = 0U;      // 256x168 unified glossy Nintendo Mario-Red overhead pin
    uint32_t PinGreenTex = 0U;    // 256x168 unified glossy Nintendo Luigi-Green overhead pin
    uint32_t PinBlueTex = 0U;     // 256x168 unified glossy Nintendo Sky-Blue overhead pin
    uint32_t CapLTex = 0U;        // 128x96 angled Switch/3DS L shoulder cap
    uint32_t CapRTex = 0U;        // 128x96 angled Switch/3DS R shoulder cap

    std::mutex StagingMutex{};
    std::atomic<bool> CancelWorker{false};
    bool WorkerInFlight = false;
    bool StagedReady = false;
    uint64_t StagedGeneration = ~uint64_t{0ULL};
    StagedBundle Staged{};
    std::thread Worker{};

    static void ReleaseTex(uint32_t& tex) noexcept {
        if (tex != 0U) {
            StarboardCtr::UnregisterTitleOverlayTexture(tex);
            tex = 0U;
        }
    }

    static void UploadStagedTex(uint32_t& dstTex, StagedImage& img) noexcept {
        if (!img.Rgba8.empty() && img.Width > 0U && img.Height > 0U) {
            dstTex = StarboardCtr::RegisterTitleOverlayTexture(dstTex, img.Rgba8, img.Width, img.Height);
        }
        img = {};
    }

    static StagedBundle BuildStagedBundle(uint64_t gen, const std::atomic<bool>* cancel) noexcept {
        StagedBundle out{};
        out.Generation = gen;
        const auto cancelled = [cancel]() noexcept {
            return cancel != nullptr && cancel->load(std::memory_order_relaxed);
        };

        // 1. Official painted 3D Mario ('S') and Luigi ('T') head icons from PictureFont20.bcfnt.
        static constexpr std::array<std::string_view, 15> kFontArchives{{
            "LocalizedData/EuEnglish/LayoutData/Font.szs",
            "LocalizedData/UsEnglish/LayoutData/Font.szs",
            "LocalizedData/CnSimpChinese/LayoutData/Font.szs",
            "LocalizedData/TwTradChinese/LayoutData/Font.szs",
            "LocalizedData/KrKorean/LayoutData/Font.szs",
            "LocalizedData/JpJapanese/LayoutData/Font.szs",
            "LocalizedData/EuFrench/LayoutData/Font.szs",
            "LocalizedData/EuGerman/LayoutData/Font.szs",
            "LocalizedData/EuSpanish/LayoutData/Font.szs",
            "LocalizedData/EuItalian/LayoutData/Font.szs",
            "LocalizedData/EuDutch/LayoutData/Font.szs",
            "LocalizedData/EuPortuguese/LayoutData/Font.szs",
            "LocalizedData/EuRussian/LayoutData/Font.szs",
            "LocalizedData/UsFrench/LayoutData/Font.szs",
            "LocalizedData/UsSpanish/LayoutData/Font.szs",
        }};
        for (const std::string_view fontArchive : kFontArchives) {
            if (cancelled()) {
                return out;
            }
            const auto readMatchedGlyph = [&](uint32_t charCode) {
#if defined(STARBOARD_CTR_HAS_TITLE_FONT_GLYPH_MATCH_SCALE)
                return StarboardCtr::ReadTitleFontGlyph(fontArchive, "PictureFont20.bcfnt", charCode, 256U,
                                                        /*matchGameSheetScale=*/true);
#else
                return StarboardCtr::ReadTitleFontGlyph(fontArchive, "PictureFont20.bcfnt", charCode, 256U);
#endif
            };
            auto marioHead = readMatchedGlyph('S');
            if (!marioHead.has_value() || marioHead->Width == 0U || marioHead->Height == 0U) {
                continue;
            }
            StarboardCtr::TrimRgba8AlphaBounds(marioHead->Rgba8, marioHead->Width, marioHead->Height, 12U, 2U);
            out.MarioHeadAspect = static_cast<float>(marioHead->Width) / static_cast<float>(std::max(1U, marioHead->Height));
            out.MarioHead = {std::move(marioHead->Rgba8), marioHead->Width, marioHead->Height};
            if (!cancelled()) {
                if (auto luigiHead = readMatchedGlyph('T');
                    luigiHead.has_value() && luigiHead->Width > 0U && luigiHead->Height > 0U) {
                    StarboardCtr::TrimRgba8AlphaBounds(luigiHead->Rgba8, luigiHead->Width, luigiHead->Height, 12U, 2U);
                    out.LuigiHeadAspect = static_cast<float>(luigiHead->Width) / static_cast<float>(std::max(1U, luigiHead->Height));
                    out.LuigiHead = {std::move(luigiHead->Rgba8), luigiHead->Width, luigiHead->Height};
                }
            }
            break;
        }

        // 2. Official SM3DL HUD chrome ring & shadow (4x UI-upscaled & HD-pack aware).
        if (!cancelled()) {
            if (auto img = StarboardCtr::ReadTitleLayoutImage("LayoutData/ButtonItemStock.szs",
                                                              "timg/MyItemFrame.bclim", 256U);
                img.has_value() && img->Width > 0U && img->Height > 0U) {
                out.ItemFrame = {std::move(img->Rgba8), img->Width, img->Height};
            }
        }
        if (!cancelled()) {
            if (auto img = StarboardCtr::ReadTitleLayoutImage("LayoutData/ButtonItemStock.szs",
                                                              "timg/MyItemShadow.bclim", 64U);
                img.has_value() && img->Width > 0U && img->Height > 0U) {
                out.ItemShadow = {std::move(img->Rgba8), img->Width, img->Height};
            }
        }
        StarboardCtr::ReleaseTitleLayoutArchive();

        // 3. Precomputed volumetric soap bubble + unified glossy Nintendo pins + angled L/R caps.
        if (!cancelled()) {
            out.Bubble = {GenerateSoapBubbleRgba8(256U), 256U, 256U};
        }
        if (!cancelled()) {
            out.PinRed = {GeneratePlayerPinRgba8(256U, 168U, {1.00F, 0.28F, 0.22F}, {0.84F, 0.09F, 0.08F}), 256U, 168U};
        }
        if (!cancelled()) {
            out.PinGreen = {GeneratePlayerPinRgba8(256U, 168U, {0.28F, 0.90F, 0.36F}, {0.08F, 0.64F, 0.16F}), 256U, 168U};
        }
        if (!cancelled()) {
            out.PinBlue = {GeneratePlayerPinRgba8(256U, 168U, {0.26F, 0.72F, 1.00F}, {0.08F, 0.44F, 0.88F}), 256U, 168U};
        }
        if (!cancelled()) {
            out.CapL = {GenerateShoulderCapRgba8(128U, 96U, false), 128U, 96U};
        }
        if (!cancelled()) {
            out.CapR = {GenerateShoulderCapRgba8(128U, 96U, true), 128U, 96U};
        }
        return out;
    }

    void AdoptBundle(StagedBundle&& bundle) noexcept {
        Generation = bundle.Generation;
        AttemptedLoad = true;
        MarioHeadAspect = bundle.MarioHeadAspect;
        LuigiHeadAspect = bundle.LuigiHeadAspect;
        UploadStagedTex(MarioHeadTex, bundle.MarioHead);
        UploadStagedTex(LuigiHeadTex, bundle.LuigiHead);
        UploadStagedTex(ItemFrameTex, bundle.ItemFrame);
        UploadStagedTex(ItemShadowTex, bundle.ItemShadow);
        UploadStagedTex(BubbleTex, bundle.Bubble);
        UploadStagedTex(PinRedTex, bundle.PinRed);
        UploadStagedTex(PinGreenTex, bundle.PinGreen);
        UploadStagedTex(PinBlueTex, bundle.PinBlue);
        UploadStagedTex(CapLTex, bundle.CapL);
        UploadStagedTex(CapRTex, bundle.CapR);
    }

    void StopWorker() noexcept {
        std::thread workerToJoin;
        {
            std::lock_guard<std::mutex> lock(StagingMutex);
            CancelWorker.store(true, std::memory_order_relaxed);
            workerToJoin = std::move(Worker);
            StagedReady = false;
            Staged = {};
        }
        if (workerToJoin.joinable()) {
            workerToJoin.join();
        }
    }

    void Release() noexcept {
        StopWorker();
        ReleaseTex(MarioHeadTex);
        ReleaseTex(LuigiHeadTex);
        ReleaseTex(ItemFrameTex);
        ReleaseTex(ItemShadowTex);
        ReleaseTex(BubbleTex);
        ReleaseTex(PinRedTex);
        ReleaseTex(PinGreenTex);
        ReleaseTex(PinBlueTex);
        ReleaseTex(CapLTex);
        ReleaseTex(CapRTex);
        AttemptedLoad = false;
        Generation = ~uint64_t{0ULL};
    }

    void EnsureLoaded(bool synchronous = false) noexcept {
        const uint64_t gen = StarboardCtr::TitleOverlayAssetGeneration();
        if (AttemptedLoad && gen == Generation) {
            return;
        }
        if (synchronous) {
            StopWorker();
            AdoptBundle(BuildStagedBundle(gen, nullptr));
            return;
        }

        // Non-blocking adoption / background staging: RomFS SZS decode, 4x UI
        // upscaling, and procedural SDF sprite synthesis never stall live frames.
        std::thread prevWorker;
        bool launchWorker = false;
        {
            std::unique_lock<std::mutex> lock(StagingMutex);
            if (StagedReady && StagedGeneration == gen) {
                StagedBundle ready = std::move(Staged);
                StagedReady = false;
                Staged = {};
                lock.unlock();
                AdoptBundle(std::move(ready));
                return;
            }
            if (!WorkerInFlight) {
                prevWorker = std::move(Worker);
                WorkerInFlight = true;
                StagedReady = false;
                StagedGeneration = gen;
                CancelWorker.store(false, std::memory_order_relaxed);
                launchWorker = true;
            }
        }
        if (!launchWorker) {
            return;
        }
        if (prevWorker.joinable()) {
            prevWorker.join();
        }
        std::thread spawned([this, gen]() noexcept {
            StagedBundle built = BuildStagedBundle(gen, &CancelWorker);
            std::lock_guard<std::mutex> lock(StagingMutex);
            if (!CancelWorker.load(std::memory_order_relaxed)) {
                Staged = std::move(built);
                StagedGeneration = gen;
                StagedReady = true;
            }
            WorkerInFlight = false;
        });
        std::lock_guard<std::mutex> lock(StagingMutex);
        Worker = std::move(spawned);
    }
};

constexpr double kUnjoinedPromptHoldSeconds = 4.4;
constexpr double kUnjoinedPromptFadeSeconds = 0.6;
constexpr double kUnjoinedPromptTotalSeconds =
    kUnjoinedPromptHoldSeconds + kUnjoinedPromptFadeSeconds;

struct CoopOverlayRuntime {
    CoopOverlayAssets Assets{};
    bool HideHud = false;
    bool Blocked = false;
    float ScopeHudHideProgress = 0.0F;
    float UpperFadeAlpha = 0.0F;
    bool LivesIconValid = false;
    float LivesIconRightFrac = 0.0F;
    float LivesIconCenterYFrac = 0.0F;
    float LivesIconHeightFrac = 0.0F;
    uint32_t LastPopSeq = 0U;
    double LastInputSec = 0.0;
    double PopBurstStartSec = -10.0;
    starboard::coop::Vec3 PopBurstPos{};
    uint8_t P1OffscreenFrames = 0U;
    uint8_t P2OffscreenFrames = 0U;
    bool JoinPromptTrackingInit = false;
    bool PrevJoinPromptEnabled = false;
    bool PrevJoinPromptInCourse = false;
    bool PrevJoinPromptHudVisible = false;
    bool PrevJoinPromptJoined = false;
    bool PrevJoinPromptConnected = false;
    double JoinPromptStartSec = -100.0;
    float JoinPromptAlpha = 0.0F;
};

[[nodiscard]] constexpr uint32_t ScaleRgba32Alpha(uint32_t rgba, float alphaScale) noexcept {
    if (alphaScale >= 0.999F) return rgba;
    if (alphaScale <= 0.0F) return rgba & 0x00FFFFFFU;
    const uint32_t a = (rgba >> 24U) & 0xFFU;
    const uint32_t scaled = static_cast<uint32_t>(static_cast<float>(a) * alphaScale + 0.5F);
    return (rgba & 0x00FFFFFFU) | ((scaled > 255U ? 255U : scaled) << 24U);
}

[[nodiscard]] constexpr uint8_t ScaleByteAlpha(uint8_t a, float alphaScale) noexcept {
    if (alphaScale >= 0.999F) return a;
    if (alphaScale <= 0.0F) return 0U;
    const uint32_t scaled = static_cast<uint32_t>(static_cast<float>(a) * alphaScale + 0.5F);
    return static_cast<uint8_t>(scaled > 255U ? 255U : scaled);
}

CoopOverlayRuntime& Overlay() noexcept {
    static CoopOverlayRuntime* state = new CoopOverlayRuntime();
    return *state;
}

void DrawHeadIcon(TitleOverlayCanvas& canvas, uint32_t headTex, float aspect,
                  float cx, float cy, float maxBoxPx, uint32_t tint = 0xFFFFFFFFU) noexcept {
    if (headTex == 0U || maxBoxPx <= 1.0F) {
        return;
    }
    const float a = std::clamp(aspect, 0.5F, 2.0F);
    const float w = a >= 1.0F ? maxBoxPx : maxBoxPx * a;
    const float h = a >= 1.0F ? maxBoxPx / a : maxBoxPx;
    const TitleOverlayRect dst{cx - w * 0.5F, cy - h * 0.5F, w, h};
    canvas.Image(headTex, dst, 0.0F, 0.0F, 1.0F, 1.0F, tint);
}

void DrawHeadIconByHeight(TitleOverlayCanvas& canvas, uint32_t headTex, float aspect,
                          float cx, float cy, float heightPx,
                          uint32_t tint = 0xFFFFFFFFU) noexcept {
    if (headTex == 0U || heightPx <= 1.0F) {
        return;
    }
    const float a = std::clamp(aspect, 0.70F, 1.25F);
    const float h = heightPx;
    const float w = heightPx * a;
    const TitleOverlayRect dst{cx - w * 0.5F, cy - h * 0.5F, w, h};
    canvas.Image(headTex, dst, 0.0F, 0.0F, 1.0F, 1.0F, tint);
}

void DrawNintendoCircleShadow(TitleOverlayCanvas& canvas, const CoopOverlayAssets& assets,
                              float cx, float cy, float radius, uint8_t alpha) noexcept {
    if (assets.ItemShadowTex != 0U) {
        const float r = radius * 1.16F;
        const uint32_t tint = PackRgba32(28, 18, 10, alpha);
        canvas.Image(assets.ItemShadowTex, TitleOverlayRect{cx - r, cy - r, r, r}, 0.0F, 0.0F, 1.0F, 1.0F, tint);
        canvas.Image(assets.ItemShadowTex, TitleOverlayRect{cx, cy - r, r, r}, 1.0F, 0.0F, 0.0F, 1.0F, tint);
        canvas.Image(assets.ItemShadowTex, TitleOverlayRect{cx - r, cy, r, r}, 0.0F, 1.0F, 1.0F, 0.0F, tint);
        canvas.Image(assets.ItemShadowTex, TitleOverlayRect{cx, cy, r, r}, 1.0F, 1.0F, 0.0F, 0.0F, tint);
    } else {
        canvas.FillCircle(cx, cy, radius * 1.05F, PackRgba32(24, 16, 8, alpha));
    }
}

void DrawNintendoItemRing(TitleOverlayCanvas& canvas, const CoopOverlayAssets& assets,
                          float cx, float cy, float rx, float ry, uint32_t tint, float s) noexcept {
    if (assets.ItemFrameTex != 0U) {
        canvas.Image(assets.ItemFrameTex, TitleOverlayRect{cx - rx, cy - ry, rx, ry * 2.0F},
                     0.0F, 0.0F, 1.0F, 1.0F, tint);
        canvas.Image(assets.ItemFrameTex, TitleOverlayRect{cx, cy - ry, rx, ry * 2.0F},
                     1.0F, 0.0F, 0.0F, 1.0F, tint);
    } else {
        canvas.StrokeCircle(cx, cy, (rx + ry) * 0.5F, tint, 3.2F * s);
    }
}

void DrawNintendoGlossyPill(TitleOverlayCanvas& canvas, const CoopOverlayAssets& /*assets*/,
                            float x, float y, float w, float h, uint32_t tint, float s,
                            float alphaScale = 1.0F) noexcept {
    const float r = h * 0.5F;
    const float border = 3.2F * s;
    const float innerRim = 1.6F * s;
    // Uniform dark SM3DL outer contour + warm drop shadow + crisp white inner rim + sunny glossy fill
    // (avoids 9-slice aspect pinch at the semicircular end-caps!).
    canvas.FillRect(TitleOverlayRect{x - border, y - border + 3.2F * s, w + border * 2.0F, h + border * 2.0F},
                    ScaleRgba32Alpha(PackRgba32(24, 14, 6, 108), alphaScale), r + border);
    canvas.FillRect(TitleOverlayRect{x - border, y - border, w + border * 2.0F, h + border * 2.0F},
                    ScaleRgba32Alpha(PackRgba32(36, 22, 12, 246), alphaScale), r + border);
    canvas.FillRect(TitleOverlayRect{x, y, w, h}, ScaleRgba32Alpha(PackRgba32(255, 255, 255, 250), alphaScale), r);
    canvas.FillRect(TitleOverlayRect{x + innerRim, y + innerRim, w - innerRim * 2.0F, h - innerRim * 2.0F},
                    ScaleRgba32Alpha(tint, alphaScale), std::max(1.0F, r - innerRim));
    // Soft glossy upper toy highlight band across the cream pill.
    canvas.FillRect(TitleOverlayRect{x + innerRim * 2.0F, y + innerRim * 1.5F,
                                     w - innerRim * 4.0F, (h - innerRim * 2.0F) * 0.42F},
                    ScaleRgba32Alpha(PackRgba32(255, 255, 255, 92), alphaScale),
                    std::max(1.0F, (r - innerRim) * 0.65F));
}

// Nintendo-style circular character medallion matching SM3DL's bottom-left Reserve Item
// outline weight: crisp dark outer contour + MyItemFrame glossy white ring + vibrant
// character disc + 4x-upscaled painted 3D Mario/Luigi head.
void DrawNintendoCharacterRing(TitleOverlayCanvas& canvas, float cx, float cy, float radius,
                               bool isLuigi, bool sameCharP2, const CoopOverlayAssets& assets,
                               bool dimmed, float s, float alphaScale = 1.0F) noexcept {
    const uint32_t darkOutline = ScaleRgba32Alpha(PackRgba32(34, 24, 16, 240), alphaScale);
    DrawNintendoCircleShadow(canvas, assets, cx, cy + 2.4F * s, radius, ScaleByteAlpha(108U, alphaScale));
    // Crisp dark outer contour matching SM3DL's native Reserve Item circle & x7 outlines.
    canvas.FillCircle(cx, cy, radius + 2.2F * s, darkOutline);

    uint32_t discCol = isLuigi ? PackRgba32(44, 194, 72, 244) : PackRgba32(236, 48, 38, 244);
    if (sameCharP2) {
        discCol = PackRgba32(40, 150, 246, 244);
    } else if (dimmed) {
        discCol = PackRgba32(120, 128, 140, 228);
    }
    canvas.FillCircle(cx, cy, radius * 0.90F, ScaleRgba32Alpha(discCol, alphaScale));
    // Warm upper-half toy gloss sheen.
    canvas.FillCircle(cx, cy - radius * 0.24F, radius * 0.56F,
                      ScaleRgba32Alpha(PackRgba32(255, 255, 255, 38), alphaScale));

    const uint32_t headTex = isLuigi ? assets.LuigiHeadTex : assets.MarioHeadTex;
    const float headAspect = isLuigi ? assets.LuigiHeadAspect : assets.MarioHeadAspect;
    const uint32_t headTint = ScaleRgba32Alpha(dimmed ? PackRgba32(215, 220, 228, 220) : 0xFFFFFFFFU, alphaScale);
    if (headTex != 0U) {
        DrawHeadIcon(canvas, headTex, headAspect, cx, cy - 0.5F * s, radius * 1.46F, headTint);
    }

    DrawNintendoItemRing(canvas, assets, cx, cy, radius, radius,
                         ScaleRgba32Alpha(PackRgba32(255, 255, 255, 254), alphaScale), s);
}

[[nodiscard]] StarboardCtr::TitleOverlayPoint MeasureCenteredTextOrigin(
    TitleOverlayCanvas& canvas, TitleOverlayFont font, float size,
    std::string_view text, float cx, float cy) noexcept {
    StarboardCtr::TitleOverlayInkBounds ink = canvas.MeasureTextInkBounds(font, size, text);
    if (!ink.Valid && ink.AdvanceW <= 0.0F && !text.empty()) {
        const StarboardCtr::TitleOverlaySize fallback = canvas.MeasureText(font, size, text);
        ink.AdvanceW = fallback.W;
        ink.LineH = fallback.H > 0.0F ? fallback.H : size;
    }
    return StarboardCtr::ComputeCenteredInkOrigin(ink, cx, cy);
}

// Clean native MarioFont32 renderer: MarioFont32.bcfnt already has Nintendo's signature
// bold black outline baked directly into its font atlas, so drawing it cleanly once
// (plus a subtle downward drop shadow) preserves crisp open letter counters ('P', 'A', 'R')
// instead of bloating outlines into black blobs.
void DrawChunkyMarioText(TitleOverlayCanvas& canvas, float size, float x, float y,
                         uint32_t fill, std::string_view text, float s,
                         float alphaScale = 1.0F) noexcept {
    if (text.empty()) {
        return;
    }
    canvas.Text(TitleOverlayFont::Title, size, x, y + 1.6F * s,
                ScaleRgba32Alpha(PackRgba32(26, 16, 8, 130), alphaScale), text);
    canvas.Text(TitleOverlayFont::Title, size, x, y, ScaleRgba32Alpha(fill, alphaScale), text);
}

// Computes exact float ink-centered origin ONCE via MeasureTextInkBounds +
// ComputeCenteredInkOrigin and reuses it identically for both shadow and fill
// (zero 1-frame jump, zero motion jitter, zero hardcoded pixel nudges).
void DrawChunkyMarioTextCentered(TitleOverlayCanvas& canvas, float size, float cx, float cy,
                                 uint32_t fill, std::string_view text, float s,
                                 float alphaScale = 1.0F) noexcept {
    if (text.empty()) {
        return;
    }
    const auto origin = MeasureCenteredTextOrigin(canvas, TitleOverlayFont::Title, size, text, cx, cy);
    DrawChunkyMarioText(canvas, size, origin.X, origin.Y, fill, text, s, alphaScale);
}

// Nintendo-weight tactile glossy circular button cap matching SM3DL's bottom-left '+' button:
// dark outer contour + crisp white ring + glossy spherical red button fill + crisp white MarioFont32 glyph.
void DrawNintendoButtonCap(TitleOverlayCanvas& canvas, float cx, float cy, float radius,
                           uint32_t fillCol, std::string_view glyph, float s,
                           float alphaScale = 1.0F) noexcept {
    canvas.FillCircle(cx, cy + 3.0F * s, radius + 3.2F * s, ScaleRgba32Alpha(PackRgba32(20, 12, 6, 140), alphaScale));
    canvas.FillCircle(cx, cy, radius + 2.6F * s, ScaleRgba32Alpha(PackRgba32(30, 20, 12, 248), alphaScale));
    canvas.FillCircle(cx, cy, radius, ScaleRgba32Alpha(PackRgba32(255, 255, 255, 254), alphaScale));
    canvas.FillCircle(cx, cy, radius - 2.3F * s, ScaleRgba32Alpha(fillCol, alphaScale));
    // Subtle upper glossy dome reflection so the solid red button face remains unmistakable.
    canvas.FillCircle(cx, cy - radius * 0.30F, radius * 0.42F, ScaleRgba32Alpha(PackRgba32(255, 255, 255, 42), alphaScale));
    canvas.FillCircle(cx - radius * 0.28F, cy - radius * 0.42F, radius * 0.12F,
                      ScaleRgba32Alpha(PackRgba32(255, 255, 255, 96), alphaScale));

    const float fsz = radius * 1.44F;
    DrawChunkyMarioTextCentered(canvas, fsz, cx, cy, 0xFFFFFFFFU, glyph, s, alphaScale);
}

// Authentic angled Nintendo Switch/3DS shoulder button cap silhouette ([L] / [R])
// without text so callers can emit both cap textures before a single batched text pass.
void DrawNintendoShoulderCapBackground(TitleOverlayCanvas& canvas, const CoopOverlayAssets& assets,
                                       float cx, float cy, float w, float h, bool rightSide,
                                       float s, float alphaScale = 1.0F) noexcept {
    const uint32_t tex = rightSide ? assets.CapRTex : assets.CapLTex;
    if (tex != 0U) {
        const float drawW = w * 1.32F;
        const float drawH = h * 1.44F;
        canvas.Image(tex, TitleOverlayRect{cx - drawW * 0.5F, cy - drawH * 0.5F, drawW, drawH},
                     0.0F, 0.0F, 1.0F, 1.0F, ScaleRgba32Alpha(0xFFFFFFFFU, alphaScale));
    } else {
        const float x = cx - w * 0.5F;
        const float y = cy - h * 0.5F;
        const float r = h * 0.36F;
        canvas.FillRect(TitleOverlayRect{x - 1.8F * s, y - 1.8F * s, w + 3.6F * s, h + 3.6F * s},
                        ScaleRgba32Alpha(PackRgba32(255, 255, 255, 242), alphaScale), r + 1.8F * s);
        canvas.FillRect(TitleOverlayRect{x, y, w, h}, ScaleRgba32Alpha(PackRgba32(46, 48, 56, 255), alphaScale), r);
    }
}

void DrawNintendoShoulderCapLabel(TitleOverlayCanvas& canvas, float cx, float cy, float h,
                                  std::string_view label, float s, float alphaScale = 1.0F) noexcept {
    // Size to ~0.88x cap height and lift 1.5 px optically to counter MarioFont32's
    // downward drop shadow and upper-cap rim/gloss contrast so the white glyph sits
    // vertically centered inside the dark charcoal face.
    const float fsz = h * 0.88F;
    DrawChunkyMarioTextCentered(canvas, fsz, cx, cy - 1.5F * s, 0xFFFFFFFFU, label, s, alphaScale);
}

// Unified Super Mario 3D World glossy overhead badge ('P1' / 'P2') with generous padding.
void DrawOverheadPlayerPin(TitleOverlayCanvas& canvas,
                           float cx, float tipY, std::string_view label,
                           uint32_t pinTex, double seconds, float s) noexcept {
    const float bob = std::sin(static_cast<float>(seconds) * 5.0F) * 2.2F * s;
    const float y = tipY + bob;
    const float pinW = 68.0F * s;
    const float pinH = 44.625F * s; // exact 256:168 ratio
    const float topY = y - pinH * 0.885F;
    const float leftX = cx - pinW * 0.5F;

    if (pinTex != 0U) {
        canvas.Image(pinTex, TitleOverlayRect{leftX, topY, pinW, pinH}, 0.0F, 0.0F, 1.0F, 1.0F, 0xFFFFFFFFU);
    }

    // Crisp pure-white MarioFont32 label with generous padding inside the glossy badge (y = 0.37 * pinH).
    const float fsz = 19.0F * s;
    DrawChunkyMarioTextCentered(canvas, fsz, cx, topY + pinH * 0.37F, 0xFFFFFFFFU, label, s);
}

void DrawSoapBubble3D(TitleOverlayCanvas& canvas, const sm3dl::coop::CoopHudSnapshot& snap,
                      const CameraProjection& cam, const CoopOverlayAssets& assets,
                      double seconds, float s) noexcept {
    const uint8_t bubbled =
        snap.BubbledPlayer != 0U
            ? snap.BubbledPlayer
            : ((snap.State == sm3dl::coop::P2State::Hidden && snap.Port1Joined &&
                snap.Port1Connected && !snap.SitsOut &&
                snap.Reason != sm3dl::coop::BubbleReason::Waiting)
                   ? 2U
                   : 0U);
    if (bubbled == 0U || !snap.BubblePosValid || !cam.Valid) {
        return;
    }
    const bool isLuigi = (bubbled == 1U) ? snap.P1Luigi : snap.P2Luigi;
    const bool isSmall = (bubbled == 1U) ? snap.P1IsSmall : snap.P2IsSmall;
    const float w = canvas.Width();
    const float h = canvas.Height();
    // Center dead-on the bubbled player's vertical body midpoint so boots and
    // cap float cleanly inside the glass sphere with generous margin.
    const auto bubbleCenter = snap.BubblePos;

    // Generous visibility margin (-64*s) when the real 3D bubbled character is rendered
    // so a partially-visible 3D player near any border never gets covered by a 2D indicator.
    const float visMargin = snap.BubbleHas3DModel ? (-64.0F * s) : 0.0F;
    const auto proj = ProjectWorldPoint(cam, bubbleCenter, visMargin);

    float bx = proj.X;
    float by = proj.Y;
    const bool offScreen = !proj.InFront || !proj.OnScreen;
    float baseR = 40.0F * s;
    if (offScreen) {
        // Compact, fixed-size off-screen 2D indicator bubble (~80 px diameter at 720p)
        // with generous border padding and corner HUD clearance (Reserve Item / FPS / Lives).
        const float padX = 68.0F * s;
        const float padTop = 88.0F * s;
        const float padBottom = 72.0F * s;
        const float cxMid = w * 0.5F;
        const float cyMid = (padTop + (h - padBottom)) * 0.5F;
        const float halfW = std::max(1.0F, cxMid - padX);
        const float halfH = std::max(1.0F, (h - padTop - padBottom) * 0.5F);
        const float tx = std::fabs(proj.DirX) > 1e-4F ? halfW / std::fabs(proj.DirX) : 1e6F;
        const float ty = std::fabs(proj.DirY) > 1e-4F ? halfH / std::fabs(proj.DirY) : 1e6F;
        const float t = std::min(tx, ty);
        bx = std::clamp(cxMid + proj.DirX * t, padX, w - padX);
        by = std::clamp(cyMid + proj.DirY * t, padTop, h - padBottom);
        if (bx < 225.0F * s && by > h - 165.0F * s) {
            by = h - 165.0F * s;
        }
        if (bx < 245.0F * s && by < 120.0F * s) {
            by = 120.0F * s;
        }
        baseR = 40.0F * s;
    } else {
        // Super Mario 3D World-proportioned 3D soap bubble: wraps the full 3D character
        // including Luigi's taller green cap and boots comfortably inside the rim.
        const float worldR = isSmall ? 104.0F : 136.0F;
        const float rawRadius = WorldRadiusToScreenPx(cam, worldR, proj.Depth);
        baseR = std::clamp(rawRadius, 42.0F * s, 152.0F * s);
    }
    // Playful Nintendo soap-bubble squash-and-stretch wobble.
    const float wobble = 0.030F * std::sin(static_cast<float>(seconds) * 4.8F);
    const float rx = baseR * (1.0F + wobble);
    const float ry = baseR * (1.0F - wobble);

    const bool show3DInside = snap.BubbleHas3DModel && !offScreen;

    // Fallback painted 3D head inside the bubble ONLY when off-screen or 3D model is hidden.
    if (!show3DInside) {
        canvas.FillCircle(bx, by, baseR * 0.86F, PackRgba32(74, 190, 248, 128));
        const uint32_t headTex = isLuigi ? assets.LuigiHeadTex : assets.MarioHeadTex;
        const float headAspect = isLuigi ? assets.LuigiHeadAspect : assets.MarioHeadAspect;
        const float spriteBob = std::sin(static_cast<float>(seconds) * 5.2F) * 2.2F * s;
        if (headTex != 0U) {
            DrawHeadIcon(canvas, headTex, headAspect, bx, by + spriteBob, baseR * 1.06F);
        }
    }

    // Volumetric 256x256 Fresnel soap bubble texture (rim sits at 0.94 of quad half-size).
    if (assets.BubbleTex != 0U) {
        const float qx = rx / 0.94F;
        const float qy = ry / 0.94F;
        canvas.Image(assets.BubbleTex, TitleOverlayRect{bx - qx, by - qy, qx * 2.0F, qy * 2.0F},
                     0.0F, 0.0F, 1.0F, 1.0F, 0xFFFFFFFFU);
    } else {
        DrawNintendoItemRing(canvas, assets, bx, by, rx, ry, PackRgba32(226, 252, 255, 232), s);
    }

    // Crisp glossy Nintendo [A] button floating cleanly off the bubble's upper-right rim (~1:30),
    // clamped strictly inside viewport bounds so it never clips off the top edge.
    if (snap.CanPopBubble && !snap.SitsOut) {
        const float bounce = std::sin(static_cast<float>(seconds) * 6.4F) * 2.5F * s;
        const float btnR = 17.5F * s;
        const float px = std::clamp(bx + rx * 0.78F, btnR + 10.0F * s, w - btnR - 10.0F * s);
        const float py = std::clamp(by - ry * 0.74F + bounce, btnR + 10.0F * s, h - btnR - 10.0F * s);
        DrawNintendoButtonCap(canvas, px, py, btnR, PackRgba32(236, 48, 40, 255), "A", s);
    }
}

void DrawPopBurst3D(TitleOverlayCanvas& canvas, const sm3dl::coop::CoopHudSnapshot& snap,
                    const CameraProjection& cam, CoopOverlayRuntime& rt,
                    double seconds, float s) noexcept {
    if (snap.PopBurstSeq != rt.LastPopSeq) {
        rt.LastPopSeq = snap.PopBurstSeq;
        if (snap.PopBurstSeq != 0U) {
            rt.PopBurstStartSec = seconds;
            rt.PopBurstPos = snap.PopBurstPos;
        }
    }
    const double elapsed = seconds - rt.PopBurstStartSec;
    constexpr double kDuration = 0.38;
    if (elapsed < 0.0 || elapsed > kDuration || !cam.Valid) {
        return;
    }
    const float t = static_cast<float>(elapsed / kDuration);
    const starboard::coop::Vec3 burstCenter = rt.PopBurstPos;
    const auto proj = ProjectWorldPoint(cam, burstCenter, 0.0F);
    if (!proj.InFront) {
        return;
    }
    const float worldR = snap.P2IsSmall ? 104.0F : 136.0F;
    const float baseR = std::clamp(WorldRadiusToScreenPx(cam, worldR, proj.Depth), 42.0F * s, 132.0F * s);
    const float ringR = baseR * (0.95F + t * 0.95F);
    const uint8_t alpha = static_cast<uint8_t>((1.0F - t) * (1.0F - t) * 235.0F);
    canvas.StrokeCircle(proj.X, proj.Y, ringR, PackRgba32(220, 252, 255, alpha), (3.8F - 2.2F * t) * s);
    for (int i = 0; i < 6; ++i) {
        const float ang = static_cast<float>(i) * (kPi / 3.0F) + 0.35F;
        const float dr = baseR * (0.75F + t * 1.25F);
        const float px = proj.X + std::cos(ang) * dr;
        const float py = proj.Y + std::sin(ang) * dr;
        const float dotR = (5.4F - 3.6F * t) * s;
        canvas.FillCircle(px, py, dotR, PackRgba32(255, 255, 255, alpha));
    }
}

void DrawPlayerMarkersOrOffscreen(TitleOverlayCanvas& canvas, const sm3dl::coop::CoopHudSnapshot& snap,
                                  const CameraProjection& cam, CoopOverlayRuntime& rt,
                                  const CoopOverlayAssets& assets, double seconds, float s) noexcept {
    if (!snap.HudInPlay || !cam.Valid) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        return;
    }
    const float w = canvas.Width();
    const float h = canvas.Height();
    const bool sameChar = (snap.P1Luigi == snap.P2Luigi);

    const auto drawOffscreenMedallion = [&](const ProjectedPoint& proj, bool isLuigi, bool blueTint,
                                            const char* label) noexcept {
        const float padX = 64.0F * s;
        const float padY = 64.0F * s;
        const float halfW = w * 0.5F - padX;
        const float halfH = h * 0.5F - padY;
        const float tx = std::fabs(proj.DirX) > 1e-4F ? halfW / std::fabs(proj.DirX) : 1e6F;
        const float ty = std::fabs(proj.DirY) > 1e-4F ? halfH / std::fabs(proj.DirY) : 1e6F;
        const float t = std::min(tx, ty);
        const float ex = w * 0.5F + proj.DirX * t;
        float ey = h * 0.5F + proj.DirY * t;
        if (ex < 230.0F * s || ex > w - 230.0F * s) {
            ey = std::clamp(ey, 134.0F * s, h - 134.0F * s);
        }

        const float pulse = 1.0F + 0.028F * std::sin(static_cast<float>(seconds) * 5.8F);
        const float badgeR = 32.0F * s * pulse;

        const uint32_t darkOutline = PackRgba32(34, 24, 16, 242);
        const uint32_t white = PackRgba32(255, 255, 255, 255);
        const uint32_t arrowCol = blueTint
            ? PackRgba32(40, 150, 246, 255)
            : (isLuigi ? PackRgba32(40, 194, 68, 255) : PackRgba32(236, 48, 38, 255));

        const float nx = proj.DirX;
        const float ny = proj.DirY;
        const float px = -ny;
        const float py = nx;
        const float baseDist = badgeR + 1.0F * s;
        const float tipDist = badgeR + 18.0F * s;
        const float halfBase = 10.5F * s;
        canvas.FillTriangle(ex + nx * (tipDist + 4.4F * s), ey + ny * (tipDist + 4.4F * s),
                            ex + nx * (baseDist - 2.0F * s) + px * (halfBase + 4.0F * s),
                            ey + ny * (baseDist - 2.0F * s) + py * (halfBase + 4.0F * s),
                            ex + nx * (baseDist - 2.0F * s) - px * (halfBase + 4.0F * s),
                            ey + ny * (baseDist - 2.0F * s) - py * (halfBase + 4.0F * s),
                            darkOutline);
        canvas.FillTriangle(ex + nx * (tipDist + 2.0F * s), ey + ny * (tipDist + 2.0F * s),
                            ex + nx * (baseDist - 1.0F * s) + px * (halfBase + 1.8F * s),
                            ey + ny * (baseDist - 1.0F * s) + py * (halfBase + 1.8F * s),
                            ex + nx * (baseDist - 1.0F * s) - px * (halfBase + 1.8F * s),
                            ey + ny * (baseDist - 1.0F * s) - py * (halfBase + 1.8F * s),
                            white);
        canvas.FillTriangle(ex + nx * (tipDist - 1.0F * s), ey + ny * (tipDist - 1.0F * s),
                            ex + nx * (baseDist + 1.2F * s) + px * (halfBase - 1.2F * s),
                            ey + ny * (baseDist + 1.2F * s) + py * (halfBase - 1.2F * s),
                            ex + nx * (baseDist + 1.2F * s) - px * (halfBase - 1.2F * s),
                            ey + ny * (baseDist + 1.2F * s) - py * (halfBase - 1.2F * s),
                            arrowCol);

        DrawNintendoCharacterRing(canvas, ex, ey, badgeR, isLuigi, blueTint, assets, false, s);

        const float fsz = 18.0F * s;
        // Flip P1/P2 label ABOVE the ring when the arrow points downward so they never collide.
        const float labelCy = (ny > 0.45F) ? (ey - badgeR) : (ey + badgeR);
        DrawChunkyMarioTextCentered(canvas, fsz, ex, labelCy, white, label, s);
    };

    // Super Mario 3D World visual discipline:
    // - Distinct Mario & Luigi NEVER carry a permanent overhead P1/P2 badge.
    // - Same-character co-op (e.g. Mario + Mario) shows matching P1/P2 pins on-screen.
    // - Either player genuinely off-screen (outside -28*s margin for 3+ frames while >= 400u apart)
    //   gets an equal clamped edge medallion.
    const bool p1Active = snap.BubbledPlayer != 1U && snap.P1PosValid;
    const bool p2Active = snap.State == sm3dl::coop::P2State::Active && snap.BubbledPlayer != 2U && snap.P2PosValid;
    if (!(p1Active && p2Active)) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        return;
    }
    const float playerSep = starboard::coop::Length(snap.P1Pos - snap.P2Pos);
    const float offMargin = -28.0F * s;

    auto p1Head = snap.P1Pos;
    p1Head.y += snap.P1IsSmall ? 132.0F : 168.0F;
    auto p1Body = snap.P1Pos;
    p1Body.y += snap.P1IsSmall ? 48.0F : 66.0F;
    const auto p1HeadProj = ProjectWorldPoint(cam, p1Head, offMargin);
    const auto p1BodyProj = ProjectWorldPoint(cam, p1Body, offMargin);
    const bool p1OnScreen = (p1HeadProj.InFront && p1HeadProj.OnScreen) ||
                            (p1BodyProj.InFront && p1BodyProj.OnScreen);
    if (p1OnScreen) {
        rt.P1OffscreenFrames = 0U;
        if (sameChar && p1HeadProj.InFront) {
            const uint32_t p1Pin = snap.P1Luigi ? assets.PinGreenTex : assets.PinRedTex;
            const float px = std::clamp(p1HeadProj.X, 40.0F * s, w - 40.0F * s);
            const float py = std::clamp(p1HeadProj.Y, 52.0F * s, h - 12.0F * s);
            DrawOverheadPlayerPin(canvas, px, py, "P1", p1Pin, seconds + 0.35, s);
        }
    } else if (playerSep < 400.0F) {
        rt.P1OffscreenFrames = 0U;
    } else {
        if (rt.P1OffscreenFrames < 3U) {
            ++rt.P1OffscreenFrames;
        }
        if (rt.P1OffscreenFrames >= 3U) {
            drawOffscreenMedallion(p1BodyProj, snap.P1Luigi, false, "P1");
        }
    }

    auto p2Head = snap.P2Pos;
    p2Head.y += snap.P2IsSmall ? 132.0F : 168.0F;
    auto p2Body = snap.P2Pos;
    p2Body.y += snap.P2IsSmall ? 48.0F : 66.0F;
    const auto p2HeadProj = ProjectWorldPoint(cam, p2Head, offMargin);
    const auto p2BodyProj = ProjectWorldPoint(cam, p2Body, offMargin);
    const bool p2OnScreen = (p2HeadProj.InFront && p2HeadProj.OnScreen) ||
                            (p2BodyProj.InFront && p2BodyProj.OnScreen);
    if (p2OnScreen) {
        rt.P2OffscreenFrames = 0U;
        if (sameChar && p2HeadProj.InFront) {
            const float px = std::clamp(p2HeadProj.X, 40.0F * s, w - 40.0F * s);
            const float py = std::clamp(p2HeadProj.Y, 52.0F * s, h - 12.0F * s);
            DrawOverheadPlayerPin(canvas, px, py, "P2", assets.PinBlueTex, seconds, s);
        }
    } else if (playerSep < 400.0F) {
        rt.P2OffscreenFrames = 0U;
    } else {
        if (rt.P2OffscreenFrames < 3U) {
            ++rt.P2OffscreenFrames;
        }
        if (rt.P2OffscreenFrames >= 3U) {
            drawOffscreenMedallion(p2BodyProj, snap.P2Luigi, sameChar, "P2");
        }
    }
}

// P2's partner head beside P1's lives icon: its height on the canvas from P1's
// measured icon height (fraction of the picture height). In PictureFont20.bcfnt
// both Mario ('S') and Luigi ('T') occupy 28 painted rows inside a 31-row glyph
// cell (28 / 31 = 0.9032), so 0.903x matches the native painted head height 1:1
// on both Course and World Map (Akokoo rc.9 item 4).
[[nodiscard]] float DualLivesPartnerHeadHeightPx(float livesIconHeightFrac, float canvasHeight) noexcept {
    const float s = canvasHeight / 720.0F;
    return std::clamp(livesIconHeightFrac * canvasHeight * 0.903F, 24.0F * s, 76.0F * s);
}

template <typename InputT>
[[nodiscard]] float ReadInputHudScale(const InputT& input) noexcept {
    if constexpr (requires { input.HudScale; }) {
        return input.HudScale;
    } else {
        (void)input;
        return 1.0F;
    }
}

template <typename ResultT>
void SetBottomLeftAvoidHeightIfSupported(ResultT& res, float height720p) noexcept {
    if constexpr (requires { res.BottomLeftAvoidHeight; }) {
        res.BottomLeftAvoidHeight = height720p;
    } else {
        (void)res;
        (void)height720p;
    }
}

} // namespace

// How far the World Map's 'x N' moves right while P2's head sits between it and
// P1's head, in the 3DS pixels the composer multiplies by ClampCtrHudScale
// (Akokoo rc.9 item 4). The head is drawn 3 px (720p) right of P1's icon, i.e.
// 1 upper-screen pixel, and is heightPx * aspect wide; moving 'x N' by exactly
// that keeps the game's own icon-to-'x' gap after Luigi. The fixed 21.5 of the
// course left about 4 px (17 px at 1080p) too much on the map, where P1's icon
// is 0.70x the 25 px upper glyph. 21.5 is kept when nothing was measured.
float Sm3dlCoopMapLivesValueShift(bool iconValid, float livesIconHeightFrac, float headAspect,
                                  float hudScale) noexcept {
    constexpr float kFallback = 21.5F;
    if (!iconValid || !(livesIconHeightFrac > 0.01F) || !(headAspect > 0.0F)) {
        return kFallback;
    }
    // Upper-screen pixels: the canvas is the presented picture, 240 upper rows tall
    // (a 720-row canvas is 3 canvas px per upper px).
    const float headHeight = DualLivesPartnerHeadHeightPx(livesIconHeightFrac, 720.0F) / 3.0F;
    const float aspect = std::clamp(headAspect, 0.55F, 1.8F);
    const float presentedShift = headHeight * aspect + 1.0F;
    return presentedShift / Sm3dlNativeGame::ClampCtrHudScale(hudScale);
}

// Bottom-left status toast vertical lift (logical 720p px) for active course
// gameplay (Akokoo rc.9 item 3 + Fable P2 review). Keeps toasts flush bottom-left
// (never shifted 210 px right into the screen) while clearing the in-course
// Reserve Item ring cleanly: ring bottom margin is 14 3DS px and ring diameter
// is 2 * 77 * 0.21 * ClampCtrHudScale(hudScale) 3DS px (3 px per 3DS px at 720p),
// plus 10 px vertical breathing room.
float Sm3dlCoopToastBottomLeftLift720p(bool inCourseHudVisible, float hudScale) noexcept {
    if (!inCourseHudVisible) {
        return 0.0F;
    }
    constexpr float kReserveBottomMargin3ds = 14.0F;
    constexpr float kReserveDiameterAt1x3ds = 2.0F * 77.0F * 0.21F; // 32.34 3DS px
    constexpr float kClearanceGap720p = 10.0F;
    const float s = Sm3dlNativeGame::ClampCtrHudScale(hudScale);
    const float ringTopFromBottom3ds = kReserveBottomMargin3ds + kReserveDiameterAt1x3ds * s;
    return ringTopFromBottom3ds * 3.0F + kClearanceGap720p;
}

namespace {

// On the World Map the 'x N' shift follows P2's measured head instead of 21.5.
[[nodiscard]] TitleOverlayInputResult WithMapLivesValueShift(TitleOverlayInputResult res,
                                                             const TitleOverlayInput& input,
                                                             const sm3dl::coop::CoopHudSnapshot& snap,
                                                             float partnerHeadAspect) noexcept {
    if (res.CourseLivesValueOffsetX > 0.0F && !snap.InCourse && snap.InMap) {
        res.CourseLivesValueOffsetX = Sm3dlCoopMapLivesValueShift(
            input.LivesIconValid, input.LivesIconHeightFrac, partnerHeadAspect, ReadInputHudScale(input));
    }
    return res;
}

// Dual Mario + Luigi faces on the shared Lives HUD ([P1][P2] x N everywhere):
// Uses the exact runtime-measured screen bounds of P1's rendered face icon on
// Course, Pause, and World Map so P2's head matches P1's height pixel-for-pixel
// and sits cleanly between [P1] and 'x N' with zero overlap across all HUD
// scales and 1/2/3-digit life counts.
void DrawDualLivesPartnerIcon(TitleOverlayCanvas& canvas, const sm3dl::coop::CoopHudSnapshot& snap,
                              const CoopOverlayRuntime& rt, const CoopOverlayAssets& assets,
                              float s, float scopeProgress, float alphaScale = 1.0F) noexcept {
    if (alphaScale <= 0.01F || !snap.Port1Joined || !snap.Port1Connected || snap.SitsOut) {
        return;
    }
    // Strictly lock P2's face to P1's live measured Lives icon draw: never fall back to a
    // hardcoded screen position so Luigi slides/hides 1:1 with Mario during course exit/fade.
    if (!rt.LivesIconValid || rt.LivesIconHeightFrac <= 0.01F) {
        return;
    }
    const bool sameChar = (snap.P1Luigi == snap.P2Luigi);
    const float scopeEase = Smoothstep(0.0F, 1.0F, scopeProgress);
    const uint32_t headTex = snap.P2Luigi ? assets.LuigiHeadTex : assets.MarioHeadTex;
    const float headAspect = std::clamp(snap.P2Luigi ? assets.LuigiHeadAspect : assets.MarioHeadAspect,
                                        0.55F, 1.8F);
    // 0.903x matches PictureFont20's 28/31 painted-to-cell ratio 1:1 with zero vertical drift.
    const float heightPx = DualLivesPartnerHeadHeightPx(rt.LivesIconHeightFrac, canvas.Height());
    const float halfW = heightPx * headAspect * 0.5F;
    const float cx = rt.LivesIconRightFrac * canvas.Width() + halfW + 3.0F * s;
    // PictureFont20 cells are 31 rows tall with 2 empty rows above and 1 below
    // painted heads (center offset +0.5/31); shift up by that fraction so the
    // cropped partner head matches P1's painted baseline pixel-for-pixel.
    const float cy = rt.LivesIconCenterYFrac * canvas.Height() - heightPx * (0.5F / 31.0F) -
                     96.0F * s * scopeEase;

    if (headTex != 0U) {
        // Match SM3DL's subtle native ShaMario shadow (slightly left-down, never
        // extending a heavy brown shadow below the chin).
        const uint32_t shadowTint = ScaleRgba32Alpha(PackRgba32(20, 12, 4, 110), alphaScale);
        const uint32_t faceTint =
            ScaleRgba32Alpha(sameChar ? PackRgba32(190, 228, 255, 255) : 0xFFFFFFFFU, alphaScale);
        DrawHeadIconByHeight(canvas, headTex, headAspect, cx - 1.2F * s, cy + 1.0F * s, heightPx,
                             shadowTint);
        DrawHeadIconByHeight(canvas, headTex, headAspect, cx, cy, heightPx, faceTint);
    } else {
        DrawNintendoCharacterRing(canvas, cx, cy, heightPx * 0.44F, snap.P2Luigi,
                                  sameChar, assets, false, s, alphaScale);
    }
}

// Bottom-right corner: completely empty during active 2P play AND while P2's 3D
// bubble is already visible in the world (zero duplicate badges!). Shows a single
// SM3DL-native element ONLY when P2 has not joined yet or is disconnected/sitting out.
void DrawAttentionCornerBadge(TitleOverlayCanvas& canvas, const sm3dl::coop::CoopHudSnapshot& snap,
                              const CoopOverlayAssets& assets, double seconds, float s,
                              float alphaScale = 1.0F) noexcept {
    if (alphaScale <= 0.01F) {
        return;
    }
    const bool sameChar = (snap.P1Luigi == snap.P2Luigi);
    const float w = canvas.Width();
    const float h = canvas.Height();
    // Keep the bottom-right P2 badge aligned with SM3DL's right HUD margin and
    // lifted cleanly above the bottom-right clock speeds pill (~685..713 at 720p,
    // ~1028..1069 at 1080p) including outer outline and drop shadow.
    const float marginRight = 36.0F * s;
    const float marginBottom = 52.0F * s;

    // 1. Active 2P play OR on-screen floating bubble -> keep corners 100% clean!
    if (snap.Port1Joined && snap.Port1Connected && !snap.SitsOut) {
        return;
    }

    // 2. Waiting for P2 to join -> Roomy, cheerful SM3DL sunny-ivory glossy pill
    // with painted 3D partner head inside MyItemFrame ring, tactile angled
    // Nintendo [L] + [R] shoulder caps, and chunky MarioFont32 'P2'.
    if (!snap.Port1Joined) {
        const float pillH = 58.0F * s;
        const float pillW = 198.0F * s;
        const float x = w - marginRight - pillW;
        const float y = h - marginBottom - pillH;
        const float yMid = y + pillH * 0.5F;

        const float pulse = 0.5F + 0.5F * std::sin(static_cast<float>(seconds) * 3.8F);
        const uint32_t pillTint = PackRgba32(255, static_cast<uint8_t>(236.0F + 14.0F * pulse),
                                             static_cast<uint8_t>(148.0F + 36.0F * pulse), 252);
        DrawNintendoGlossyPill(canvas, assets, x, y, pillW, pillH, pillTint, s, alphaScale);

        // Evenly balanced left-to-right margins (~10.5 px on both left & right edges):
        // Luigi ring -> [L] + [R] -> P2.
        const float headBob = std::sin(static_cast<float>(seconds) * 4.5F) * 1.0F * s;
        const float medR = 22.5F * s;
        const float mx = x + 35.0F * s;
        DrawNintendoCharacterRing(canvas, mx, yMid + headBob, medR, snap.P2Luigi, sameChar, assets, false, s,
                                  alphaScale);

        // Angled Switch/3DS [L] + [R] shoulder caps: emit both cap quads first, then
        // all 4 MarioFont32 glyphs ('L', '+', 'R', 'P2') in one contiguous font-atlas
        // batch to eliminate mid-pill texture-bind splits.
        const float tabW = 30.0F * s;
        const float tabH = 25.0F * s;
        const float lx = mx + medR + 25.5F * s;
        const float plusX = lx + tabW * 0.5F + 11.5F * s;
        const float rx = plusX + 11.5F * s + tabW * 0.5F;
        DrawNintendoShoulderCapBackground(canvas, assets, lx, yMid, tabW, tabH, false, s, alphaScale);
        DrawNintendoShoulderCapBackground(canvas, assets, rx, yMid, tabW, tabH, true, s, alphaScale);

        DrawNintendoShoulderCapLabel(canvas, lx, yMid, tabH, "L", s, alphaScale);
        const float plusSz = 23.0F * s;
        DrawChunkyMarioTextCentered(canvas, plusSz, plusX, yMid - 1.5F * s,
                                    PackRgba32(72, 42, 16, 255), "+", s, alphaScale);
        DrawNintendoShoulderCapLabel(canvas, rx, yMid, tabH, "R", s, alphaScale);

        // Crisp native-outlined 'P2' aligned so its right ink edge matches the left
        // Luigi-ring edge margin (~10.5 px at 720p) on the same optical baseline.
        const uint32_t p2Fill = sameChar
            ? PackRgba32(64, 184, 255, 255)
            : (snap.P2Luigi ? PackRgba32(72, 232, 88, 255) : PackRgba32(255, 88, 72, 255));
        const float fsz = 24.0F * s;
        const auto p2Ink = canvas.MeasureTextInkBounds(TitleOverlayFont::Title, fsz, "P2");
        const float p2InkW = (p2Ink.Valid && p2Ink.MaxX > p2Ink.MinX)
            ? (p2Ink.MaxX - p2Ink.MinX)
            : canvas.MeasureText(TitleOverlayFont::Title, fsz, "P2").W;
        const float p2CenterX = x + pillW - 10.5F * s - p2InkW * 0.5F;
        DrawChunkyMarioTextCentered(canvas, fsz, p2CenterX, yMid - 1.5F * s, p2Fill, "P2", s, alphaScale);
        return;
    }

    // 3. Disconnected controller or Sitting Out -> Symmetrical Reserve-Item-scale
    // MyItemFrame circle with '?' badge matching SM3DL's bottom-left '+' badge!
    const float ringR = 40.0F * s;
    const float cx = w - marginRight - ringR;
    const float cy = h - marginBottom - ringR;
    DrawNintendoCharacterRing(canvas, cx, cy, ringR, snap.P2Luigi, sameChar, assets, true, s, alphaScale);

    if (!snap.Port1Connected) {
        const float bx = cx - ringR * 0.72F;
        const float by = cy + ringR * 0.70F;
        DrawNintendoButtonCap(canvas, bx, by, 15.5F * s, PackRgba32(246, 174, 28, 255), "?", s, alphaScale);
    } else {
        const float fsz = 19.0F * s;
        DrawChunkyMarioTextCentered(canvas, fsz, cx, cy + ringR, 0xFFFFFFFFU, "P2", s, alphaScale);
    }
}

template <typename SnapT>
[[nodiscard]] bool ShouldDrawJoinedCourseOverlayDirect(const SnapT& snap) noexcept {
    return snap.Enabled && snap.InCourse && snap.HudInPlay && snap.Port1Joined && snap.CamValid;
}

[[nodiscard]] bool ShouldDrawJoinedCourseOverlay(const CoopOverlayRuntime& rt,
                                                 const Sm3dlCoopHudFastFlags& flags) noexcept {
    if (!ShouldDrawJoinedCourseOverlayDirect(flags)) {
        return false;
    }
    // Zero-ImGui active-2P fast path: when Mario & Luigi are distinct, active,
    // close together (< 340u), nobody is bubbled/popping, and Nintendo's top-left
    // Lives HUD has auto-tucked off-screen (!LivesIconValid), all 5 draw functions
    // emit 0 quads; return false so Switch skips the empty ImGui + GPU UI pass!
    const bool dualLivesVisible =
        flags.Port1Connected && !flags.SitsOut && rt.LivesIconValid &&
        rt.LivesIconHeightFrac > 0.01F && rt.ScopeHudHideProgress < 0.99F;
    const bool attentionCornerVisible =
        !flags.Port1Connected || flags.SitsOut;
    const bool popBurstVisible =
        (flags.PopBurstSeq16 != static_cast<uint16_t>(rt.LastPopSeq & 0xFFFFU)) ||
        (rt.LastPopSeq != 0U && rt.LastInputSec >= rt.PopBurstStartSec &&
         (rt.LastInputSec - rt.PopBurstStartSec) <= 0.42);
    const bool markersVisible =
        flags.SameChar || flags.NearOffscreenRisk ||
        rt.P1OffscreenFrames > 0U || rt.P2OffscreenFrames > 0U;
    return flags.HasBubble || popBurstVisible || markersVisible ||
           dualLivesVisible || attentionCornerVisible;
}

template <typename SnapT>
[[nodiscard]] bool ShouldDrawUnjoinedCoursePrompt(const SnapT& snap,
                                                  float joinPromptAlpha,
                                                  float scopeHudHideProgress = 0.0F) noexcept {
    return snap.Enabled && snap.InCourse && snap.HudInPlay && !snap.Port1Joined &&
           joinPromptAlpha > 0.001F && scopeHudHideProgress < 0.99F;
}

template <typename SnapT>
[[nodiscard]] bool ShouldDrawDualLivesOnly(const SnapT& snap) noexcept {
    return snap.Enabled && snap.Port1Joined && snap.Port1Connected && !snap.SitsOut &&
           ((snap.InCourse && snap.InPause) || (!snap.InCourse && snap.InMap));
}

template <typename SnapT>
void UpdateUnjoinedCoursePrompt(CoopOverlayRuntime& rt, const SnapT& flags,
                                const TitleOverlayInput& input) noexcept {
    const float upperFade = std::clamp(input.UpperFadeAlpha, 0.0F, 1.0F);
    const bool hudVisible =
        flags.HudInPlay && !input.HideHud && !input.SettingsMenuOpen && !input.Blocked && upperFade < 0.99F;
    const bool eligible = flags.Enabled && flags.InCourse && hudVisible && !flags.Port1Joined;
    if (!eligible) {
        rt.JoinPromptTrackingInit = true;
        rt.PrevJoinPromptEnabled = flags.Enabled;
        rt.PrevJoinPromptInCourse = flags.InCourse;
        rt.PrevJoinPromptHudVisible = hudVisible;
        rt.PrevJoinPromptJoined = flags.Port1Joined;
        rt.PrevJoinPromptConnected = flags.Port1Connected;
        rt.JoinPromptAlpha = 0.0F;
        return;
    }
    const bool shouldArm =
        !rt.JoinPromptTrackingInit ||
        !rt.PrevJoinPromptEnabled ||
        !rt.PrevJoinPromptInCourse ||
        !rt.PrevJoinPromptHudVisible ||
        rt.PrevJoinPromptJoined ||
        rt.PrevJoinPromptConnected != flags.Port1Connected ||
        input.Seconds < rt.JoinPromptStartSec;
    if (shouldArm) {
        rt.JoinPromptStartSec = input.Seconds;
    }
    rt.JoinPromptTrackingInit = true;
    rt.PrevJoinPromptEnabled = flags.Enabled;
    rt.PrevJoinPromptInCourse = flags.InCourse;
    rt.PrevJoinPromptHudVisible = hudVisible;
    rt.PrevJoinPromptJoined = flags.Port1Joined;
    rt.PrevJoinPromptConnected = flags.Port1Connected;

    const double elapsed = input.Seconds - rt.JoinPromptStartSec;
    if (elapsed < kUnjoinedPromptHoldSeconds) {
        rt.JoinPromptAlpha = 1.0F;
    } else if (elapsed < kUnjoinedPromptTotalSeconds) {
        const float t = static_cast<float>(
            (elapsed - kUnjoinedPromptHoldSeconds) / kUnjoinedPromptFadeSeconds);
        rt.JoinPromptAlpha = 1.0F - Smoothstep(0.0F, 1.0F, t);
    } else {
        rt.JoinPromptAlpha = 0.0F;
    }
}

[[nodiscard]] bool IsCoopOverlayVisibleForState(const CoopOverlayRuntime& rt,
                                                const Sm3dlCoopHudFastFlags& flags) noexcept {
    if (rt.HideHud || rt.Blocked || rt.UpperFadeAlpha >= 0.99F) {
        return false;
    }
    const bool dualLivesVisible =
        ShouldDrawDualLivesOnly(flags) && rt.LivesIconValid && rt.LivesIconHeightFrac > 0.01F;
    return ShouldDrawJoinedCourseOverlay(rt, flags) ||
           ShouldDrawUnjoinedCoursePrompt(flags, rt.JoinPromptAlpha, rt.ScopeHudHideProgress) ||
           dualLivesVisible;
}

template <typename SnapT>
[[nodiscard]] TitleOverlayInputResult ComputeCoopOverlayInputResult(
    const TitleOverlayInput& input, const SnapT& snap) noexcept {
    TitleOverlayInputResult res{};
    if (input.SettingsMenuOpen) {
        // Strip gameplay HUD (upper Lives/Coins/Timer/Medals + lower Reserve
        // Item ring) and co-op badges cleanly behind the paused Settings menu
        // so corner HUD elements never peek out or get sliced by panel edges.
        res.HideHud = true;
        res.SuppressLowerHud = true;
    }
    const float scopeProgress = std::clamp(input.ScopeHudHideProgress, 0.0F, 1.0F);
    const float upperFade = std::clamp(input.UpperFadeAlpha, 0.0F, 1.0F);
    // Co-op toasts ("Player 2 joined", "controller disconnected") always anchor
    // flush bottom-left (BottomLeftAvoidWidth stays 0, never pushed 210 px right).
    // During active in-course gameplay where the bottom-left Reserve Item ring
    // is visible, lift the bottom-left toast stack cleanly above the ring.
    const bool courseReserveRingVisible =
        snap.InCourse && snap.HudInPlay && !snap.InPause && !input.HideHud && !input.SettingsMenuOpen &&
        !input.Blocked && upperFade < 0.99F && scopeProgress < 0.95F;
    SetBottomLeftAvoidHeightIfSupported(
        res, Sm3dlCoopToastBottomLeftLift720p(courseReserveRingVisible, ReadInputHudScale(input)));
    // Shift Lives value glyphs ('x N') right by +21.5 3DS px across Course,
    // Pause, and World Map while Player 2 is active so [P1][P2]  x N sit cleanly
    // side by side with crisp Nintendo spacing and zero crowding.
    if (!input.SettingsMenuOpen && snap.Enabled && snap.Port1Joined && snap.Port1Connected && !snap.SitsOut &&
        ((snap.InCourse && (snap.HudInPlay || snap.InPause)) || (!snap.InCourse && snap.InMap))) {
        res.CourseLivesValueOffsetX = 21.5F;
    }
    return res;
}

template <typename SnapT>
[[nodiscard]] TitleOverlayInputResult WithMapLivesValueShiftTemplated(
    TitleOverlayInputResult res, const TitleOverlayInput& input,
    const SnapT& snap, float partnerHeadAspect) noexcept {
    if (res.CourseLivesValueOffsetX > 0.0F && !snap.InCourse && snap.InMap) {
        res.CourseLivesValueOffsetX = Sm3dlCoopMapLivesValueShift(
            input.LivesIconValid, input.LivesIconHeightFrac, partnerHeadAspect, ReadInputHudScale(input));
    }
    return res;
}

TitleOverlayInputResult HandleCoopOverlayInput(const TitleOverlayInput& input) noexcept {
    auto& rt = Overlay();
    rt.HideHud = input.HideHud || input.SettingsMenuOpen;
    rt.Blocked = input.Blocked;
    rt.ScopeHudHideProgress = std::clamp(input.ScopeHudHideProgress, 0.0F, 1.0F);
    rt.UpperFadeAlpha = std::clamp(input.UpperFadeAlpha, 0.0F, 1.0F);
    rt.LivesIconValid = input.LivesIconValid;
    rt.LivesIconRightFrac = input.LivesIconRightFrac;
    rt.LivesIconCenterYFrac = input.LivesIconCenterYFrac;
    rt.LivesIconHeightFrac = input.LivesIconHeightFrac;
    rt.LastInputSec = input.Seconds;
    // Lock-free atomic read: avoids locking HudLock & copying 220B CoopHudSnapshot every frame.
    const auto flags = Sm3dlCoopReadHudFastFlags();
    UpdateUnjoinedCoursePrompt(rt, flags, input);
    // Start background decoding early while on Title/World Map so sprites are
    // already staged before entering a course (zero live-frame hitch).
    if (flags.Enabled) {
        rt.Assets.EnsureLoaded(/*synchronous=*/false);
    }
    const uint32_t headTex = flags.P2Luigi ? rt.Assets.LuigiHeadTex : rt.Assets.MarioHeadTex;
    const float headAspect =
        headTex != 0U ? (flags.P2Luigi ? rt.Assets.LuigiHeadAspect : rt.Assets.MarioHeadAspect) : 0.0F;
    return WithMapLivesValueShiftTemplated(ComputeCoopOverlayInputResult(input, flags), input, flags, headAspect);
}

bool IsCoopOverlayVisible() noexcept {
    const auto& rt = Overlay();
    const auto flags = Sm3dlCoopReadHudFastFlags();
    return IsCoopOverlayVisibleForState(rt, flags);
}

void DrawCoopOverlay(TitleOverlayCanvas& canvas, double seconds) noexcept {
    auto& rt = Overlay();
    const auto flags = Sm3dlCoopReadHudFastFlags();
    if (!IsCoopOverlayVisibleForState(rt, flags)) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        return;
    }
    const auto snap = Sm3dlCoopReadHudSnapshot(StarboardCtr::TitleOverlayVisualAlpha());
    const auto snapFlags = Sm3dlCoopFastFlagsFromSnapshot(snap);
    const bool joinedCourseActive = ShouldDrawJoinedCourseOverlay(rt, snapFlags);
    const bool unjoinedPromptActive =
        !joinedCourseActive &&
        ShouldDrawUnjoinedCoursePrompt(snap, rt.JoinPromptAlpha, rt.ScopeHudHideProgress);
    const bool dualLivesOnly =
        !joinedCourseActive && !unjoinedPromptActive && ShouldDrawDualLivesOnly(snap);
    if (!joinedCourseActive && !unjoinedPromptActive && !dualLivesOnly) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        return;
    }
    rt.Assets.EnsureLoaded(/*synchronous=*/false);
    const float s = canvas.Height() / 720.0F;
    const float fadeVis = 1.0F - rt.UpperFadeAlpha;

    if (dualLivesOnly) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        DrawDualLivesPartnerIcon(canvas, snap, rt, rt.Assets, s, 0.0F, fadeVis);
        return;
    }

    const float scopeVis = 1.0F - Smoothstep(0.0F, 1.0F, rt.ScopeHudHideProgress);
    const float hudAlpha = scopeVis * fadeVis;

    if (unjoinedPromptActive) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        DrawAttentionCornerBadge(canvas, snap, rt.Assets, seconds, s,
                                 hudAlpha * rt.JoinPromptAlpha);
        return;
    }

    // Precompute 3D camera projection basis ONCE per frame for bubble, pop burst, and pins.
    const CameraProjection cam =
        MakeCameraProjection(snap, canvas.Width(), canvas.Height(), LiveCourseCameraZoom());

    // 1. 3D-projected volumetric Fresnel soap bubble & pop sparkle burst.
    DrawSoapBubble3D(canvas, snap, cam, rt.Assets, seconds, s);
    DrawPopBurst3D(canvas, snap, cam, rt, seconds, s);

    // 2. Unified glossy Nintendo overhead pins ('P1' / 'P2') or clamped off-screen medallion.
    DrawPlayerMarkersOrOffscreen(canvas, snap, cam, rt, rt.Assets, seconds, s);

    // 3. Top-left dual Mario + Luigi Lives HUD partner face and bottom-right corner badge.
    // Smoothly fade out in lockstep with binoculars/scope entry and white screen transitions
    // so HUD elements never overlap scope prompts or sit over solid white.
    DrawDualLivesPartnerIcon(canvas, snap, rt, rt.Assets, s, rt.ScopeHudHideProgress, hudAlpha);
    DrawAttentionCornerBadge(canvas, snap, rt.Assets, seconds, s, hudAlpha);
}

void ShutdownCoopOverlay() noexcept {
    auto& rt = Overlay();
    rt.P1OffscreenFrames = 0U;
    rt.P2OffscreenFrames = 0U;
    rt.LastPopSeq = 0U;
    rt.LastInputSec = 0.0;
    rt.PopBurstStartSec = -10.0;
    rt.JoinPromptTrackingInit = false;
    rt.JoinPromptStartSec = -100.0;
    rt.JoinPromptAlpha = 0.0F;
    rt.Assets.Release();
}

} // namespace

StarboardCtr::TitleNativeOverlayProvider MakeSm3dlCoopOverlayProvider() noexcept {
    StarboardCtr::TitleNativeOverlayProvider p{};
    p.HandleInput = &HandleCoopOverlayInput;
    p.Draw = &DrawCoopOverlay;
    p.Visible = &IsCoopOverlayVisible;
    p.Shutdown = &ShutdownCoopOverlay;
    p.OnVisualFrameCommitted = &Sm3dlCoopOnVisualFrameCommitted;
    p.NeedsLowerScreen = false;
    return p;
}

StarboardCtr::TitleOverlayInputResult EvaluateSm3dlCoopOverlayInputForTest(
    const StarboardCtr::TitleOverlayInput& input,
    const sm3dl::coop::CoopHudSnapshot& snap, float partnerHeadAspect) noexcept {
    return WithMapLivesValueShift(ComputeCoopOverlayInputResult(input, snap), input, snap, partnerHeadAspect);
}

void RenderSm3dlCoopOverlayForTest(StarboardCtr::TitleOverlayCanvas& canvas,
                                   const sm3dl::coop::CoopHudSnapshot& snap,
                                   double seconds, float cameraZoom) noexcept {
    auto& rt = Overlay();
    const bool joinedCourseActive = ShouldDrawJoinedCourseOverlayDirect(snap);
    const bool unjoinedPromptActive =
        !joinedCourseActive && ShouldDrawUnjoinedCoursePrompt(snap, 1.0F, 0.0F);
    const bool dualLivesOnly =
        !joinedCourseActive && !unjoinedPromptActive && ShouldDrawDualLivesOnly(snap);
    if (!joinedCourseActive && !unjoinedPromptActive && !dualLivesOnly) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        return;
    }
    rt.Assets.EnsureLoaded(/*synchronous=*/true);
    const float s = canvas.Height() / 720.0F;
    if (dualLivesOnly) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        DrawDualLivesPartnerIcon(canvas, snap, rt, rt.Assets, s, 0.0F, 1.0F);
        return;
    }
    if (unjoinedPromptActive) {
        rt.P1OffscreenFrames = 0U;
        rt.P2OffscreenFrames = 0U;
        DrawAttentionCornerBadge(canvas, snap, rt.Assets, seconds, s, 1.0F);
        return;
    }
    const CameraProjection cam = MakeCameraProjection(snap, canvas.Width(), canvas.Height(), cameraZoom);
    DrawSoapBubble3D(canvas, snap, cam, rt.Assets, seconds, s);
    DrawPopBurst3D(canvas, snap, cam, rt, seconds, s);
    DrawPlayerMarkersOrOffscreen(canvas, snap, cam, rt, rt.Assets, seconds, s);
    DrawDualLivesPartnerIcon(canvas, snap, rt, rt.Assets, s, 0.0F, 1.0F);
    DrawAttentionCornerBadge(canvas, snap, rt.Assets, seconds, s);
}

void ResetSm3dlCoopOverlayStateForTest() noexcept {
    auto& rt = Overlay();
    rt.HideHud = false;
    rt.Blocked = false;
    rt.ScopeHudHideProgress = 0.0F;
    rt.UpperFadeAlpha = 0.0F;
    rt.LivesIconValid = false;
    rt.LivesIconRightFrac = 0.0F;
    rt.LivesIconCenterYFrac = 0.0F;
    rt.LivesIconHeightFrac = 0.0F;
    rt.LastPopSeq = 0U;
    rt.LastInputSec = 0.0;
    rt.PopBurstStartSec = -10.0;
    rt.P1OffscreenFrames = 0U;
    rt.P2OffscreenFrames = 0U;
    rt.JoinPromptTrackingInit = false;
    rt.PrevJoinPromptEnabled = false;
    rt.PrevJoinPromptInCourse = false;
    rt.PrevJoinPromptHudVisible = false;
    rt.PrevJoinPromptJoined = false;
    rt.PrevJoinPromptConnected = false;
    rt.JoinPromptStartSec = -100.0;
    rt.JoinPromptAlpha = 0.0F;
}

bool EvaluateSm3dlCoopOverlayVisibleForTest(
    const StarboardCtr::TitleOverlayInput& input,
    const sm3dl::coop::CoopHudSnapshot& snap,
    float* outJoinPromptAlpha) noexcept {
    auto& rt = Overlay();
    rt.HideHud = input.HideHud || input.SettingsMenuOpen;
    rt.Blocked = input.Blocked;
    rt.ScopeHudHideProgress = std::clamp(input.ScopeHudHideProgress, 0.0F, 1.0F);
    rt.UpperFadeAlpha = std::clamp(input.UpperFadeAlpha, 0.0F, 1.0F);
    rt.LivesIconValid = input.LivesIconValid;
    rt.LivesIconRightFrac = input.LivesIconRightFrac;
    rt.LivesIconCenterYFrac = input.LivesIconCenterYFrac;
    rt.LivesIconHeightFrac = input.LivesIconHeightFrac;
    rt.LastInputSec = input.Seconds;
    const auto flags = Sm3dlCoopFastFlagsFromSnapshot(snap);
    UpdateUnjoinedCoursePrompt(rt, flags, input);
    if (outJoinPromptAlpha != nullptr) {
        *outJoinPromptAlpha = rt.JoinPromptAlpha;
    }
    return IsCoopOverlayVisibleForState(rt, flags);
}

} // namespace Sm3dlSwitch
