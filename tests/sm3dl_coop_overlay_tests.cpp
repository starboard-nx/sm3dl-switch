// Host unit tests for SM3DL's Super Mario 3D World-style couch co-op overlay:
// Join Pill (Mario+Luigi and Luigi+Mario reverse pairing), overhead P2 pin
// height and colours, clamped off-screen medallion, volumetric bubble + (A)
// prompt gating, and disconnected '?' badge.

#include "sm3dl_coop.h"
#include "sm3dl_coop_overlay.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace StarboardCtr {

namespace {
uint32_t gNextTexId = 1U;
}

uint32_t RegisterTitleOverlayTexture(uint32_t existingKey, std::span<const uint8_t> rgba8,
                                     uint32_t width, uint32_t height) {
    (void)rgba8;
    (void)width;
    (void)height;
    return existingKey != 0U ? existingKey : gNextTexId++;
}

void UnregisterTitleOverlayTexture(uint32_t key) { (void)key; }

std::optional<std::vector<uint8_t>> ReadTitleGameFile(std::string_view) { return std::nullopt; }
std::optional<std::vector<uint8_t>> ReadTitleGameArchive(std::string_view) { return std::nullopt; }
std::string TitleActiveLanguageCode() { return "en"; }
uint64_t TitleOverlayAssetGeneration() noexcept { return 1U; }
float TitleOverlayVisualAlpha() noexcept { return 1.0F; }
std::optional<TitleOverlayPixels> ReadTitleLayoutImage(std::string_view, std::string_view, uint32_t) {
    return std::nullopt;
}
std::optional<TitleOverlayPixels> ReadTitleFontGlyph(std::string_view, std::string_view, uint32_t, uint32_t) {
    return std::nullopt;
}
void ReleaseTitleLayoutArchive() {}

} // namespace StarboardCtr

namespace {

int gChecks = 0;
int gFailures = 0;

void Check(bool ok, const char* msg) {
    ++gChecks;
    if (!ok) {
        ++gFailures;
        std::fprintf(stderr, "FAIL: %s\n", msg);
    }
}

struct RecordedCanvas final : StarboardCtr::TitleOverlayCanvas {
    struct TextDraw {
        std::string Text;
        float X = 0.0F;
        float Y = 0.0F;
        uint32_t Colour = 0U;
    };
    struct CircleDraw {
        float Cx = 0.0F;
        float Cy = 0.0F;
        float R = 0.0F;
        uint32_t Colour = 0U;
    };
    struct ImageDraw {
        uint32_t Tex = 0U;
        StarboardCtr::TitleOverlayRect Rect{};
    };

    float W = 1920.0F;
    float H = 1080.0F;
    std::vector<TextDraw> Texts;
    std::vector<CircleDraw> Circles;
    std::vector<ImageDraw> Images;
    int RectCount = 0;
    int TriCount = 0;

    void Clear() {
        Texts.clear();
        Circles.clear();
        Images.clear();
        RectCount = 0;
        TriCount = 0;
    }

    float Width() const noexcept override { return W; }
    float Height() const noexcept override { return H; }
    void FillRect(const StarboardCtr::TitleOverlayRect&, uint32_t, float) override { ++RectCount; }
    void StrokeRect(const StarboardCtr::TitleOverlayRect&, uint32_t, float, float) override { ++RectCount; }
    void FillCircle(float cx, float cy, float radius, uint32_t colour) override {
        Circles.push_back({cx, cy, radius, colour});
    }
    void StrokeCircle(float, float, float, uint32_t, float) override {}
    void FillTriangle(float, float, float, float, float, float, uint32_t) override { ++TriCount; }
    StarboardCtr::TitleOverlaySize MeasureText(StarboardCtr::TitleOverlayFont, float size,
                                               std::string_view text) override {
        return {static_cast<float>(text.size()) * size * 0.6F, size};
    }
    void Text(StarboardCtr::TitleOverlayFont, float, float x, float y, uint32_t colour,
              std::string_view text, float) override {
        Texts.push_back({std::string(text), x, y, colour});
    }
    void Image(uint32_t texture, const StarboardCtr::TitleOverlayRect& rect,
               float, float, float, float, uint32_t) override {
        Images.push_back({texture, rect});
    }
    void ButtonGlyph(uint32_t, float, float, float, float) override {}
    void ScreenRegion(const StarboardCtr::TitleOverlayScreenRegion&) override {}

    bool HasText(std::string_view needle) const {
        return std::any_of(Texts.begin(), Texts.end(),
                           [&](const TextDraw& t) { return t.Text == needle; });
    }
    bool HasGreenCircle() const {
        return std::any_of(Circles.begin(), Circles.end(), [](const CircleDraw& c) {
            const uint8_t r = static_cast<uint8_t>(c.Colour & 0xFFU);
            const uint8_t g = static_cast<uint8_t>((c.Colour >> 8U) & 0xFFU);
            return g > 150U && g > r + 80U;
        });
    }
    bool HasRedCircle() const {
        return std::any_of(Circles.begin(), Circles.end(), [](const CircleDraw& c) {
            const uint8_t r = static_cast<uint8_t>(c.Colour & 0xFFU);
            const uint8_t g = static_cast<uint8_t>((c.Colour >> 8U) & 0xFFU);
            return r > 180U && r > g + 80U;
        });
    }
};

sm3dl::coop::CoopHudSnapshot MakeBaseSnapshot() {
    sm3dl::coop::CoopHudSnapshot s{};
    s.Enabled = true;
    s.InCourse = true;
    s.InPlay = true;
    s.HudInPlay = true;
    s.CamValid = true;
    s.CamEye = {0.0F, 300.0F, 1000.0F};
    s.CamTarget = {0.0F, 0.0F, 0.0F};
    s.Port1Joined = true;
    s.Port1Connected = true;
    s.CamUp = {0.0F, 1.0F, 0.0F};
    s.CamFovY = 0.785F;
    s.P1PosValid = true;
    s.P1Pos = {-100.0F, 0.0F, 0.0F};
    s.P2PosValid = true;
    s.P2Pos = {100.0F, 0.0F, 0.0F};
    s.P1Luigi = false;
    s.P2Luigi = true;
    return s;
}

} // namespace

int main() {
    RecordedCanvas canvas;

    // 1. Course intro suppression (HudInPlay == false draws nothing).
    {
        auto s = MakeBaseSnapshot();
        s.HudInPlay = false;
        s.State = sm3dl::coop::P2State::Hidden;
        s.Reason = sm3dl::coop::BubbleReason::Waiting;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.Texts.empty() && canvas.Images.empty() && canvas.Circles.empty(),
              "course intro suppresses co-op overlay");
    }

    // 2. Join Pill for Mario P1 + Luigi P2 (green ring, L + R + P2).
    {
        auto s = MakeBaseSnapshot();
        s.Port1Joined = false;
        s.State = sm3dl::coop::P2State::Hidden;
        s.Reason = sm3dl::coop::BubbleReason::Waiting;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.HasText("L") && canvas.HasText("+") && canvas.HasText("R") && canvas.HasText("P2"),
              "Mario+Luigi Join Pill renders L + R P2");
        Check(canvas.HasGreenCircle(), "Mario+Luigi Join Pill uses Luigi green ring");
    }

    // 3. Join Pill for Luigi P1 + Mario P2 reverse pairing (red Mario ring).
    {
        auto s = MakeBaseSnapshot();
        s.Port1Joined = false;
        s.P1Luigi = true;
        s.P2Luigi = false;
        s.State = sm3dl::coop::P2State::Hidden;
        s.Reason = sm3dl::coop::BubbleReason::Waiting;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.HasText("P2") && canvas.HasRedCircle(),
              "Luigi+Mario reverse Join Pill uses Mario red ring");
    }

    // 4. Active 2P on-screen: distinct Mario & Luigi carry ZERO permanent overhead P1/P2 badges
    //    (Super Mario 3D World style); same-character co-op draws matching P1 + P2 pins.
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.Texts.empty() && canvas.Images.empty() && canvas.Circles.empty(),
              "active Mario+Luigi draws zero permanent overhead P1/P2 badges or Join Pill");
    }
    {
        auto s = MakeBaseSnapshot();
        s.P1Luigi = true;
        s.P2Luigi = false;
        s.State = sm3dl::coop::P2State::Active;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.Texts.empty() && canvas.Images.empty() && canvas.Circles.empty(),
              "active Luigi+Mario draws zero permanent overhead P1/P2 badges");
    }
    {
        auto s = MakeBaseSnapshot();
        s.P1Luigi = false;
        s.P2Luigi = false;
        s.State = sm3dl::coop::P2State::Active;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.HasText("P1") && canvas.HasText("P2") && canvas.Images.size() >= 2U,
              "same-character Mario+Mario draws both P1 and P2 overhead pins");
    }

    // 5. Active 2P off-screen: BOTH P1 and P2 draw equal clamped edge medallions with directional arrows.
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        s.P2Pos = {4000.0F, 0.0F, 0.0F};
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.TriCount >= 1 && canvas.HasText("P2") && !canvas.HasText("P1"),
              "off-screen P2 draws clamped edge medallion with arrow");
    }
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        s.P1Pos = {-4000.0F, 0.0F, 0.0F};
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.TriCount >= 1 && canvas.HasText("P1") && !canvas.HasText("P2"),
              "off-screen P1 draws clamped edge medallion with arrow");
    }

    // 6. Volumetric bubble: works symmetrically for P2 AND P1, and (A) prompt appears only when CanPopBubble is true.
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Hidden;
        s.BubbledPlayer = 2U;
        s.Reason = sm3dl::coop::BubbleReason::Manual;
        s.BubblePosValid = true;
        s.BubblePos = {0.0F, 120.0F, 0.0F};
        s.CanPopBubble = false;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(!canvas.Images.empty() && !canvas.HasText("A"),
              "P2 bubble hides (A) pop badge before revive cooldown finishes");

        s.CanPopBubble = true;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(!canvas.Images.empty() && canvas.HasText("A"),
              "P2 bubble shows (A) pop badge once revive is ready");
    }
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        s.BubbledPlayer = 1U;
        s.Reason = sm3dl::coop::BubbleReason::Manual;
        s.BubblePosValid = true;
        s.BubblePos = {0.0F, 120.0F, 0.0F};
        s.CanPopBubble = true;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(!canvas.Images.empty() && canvas.HasText("A"),
              "P1 bubble renders volumetric bubble and (A) pop badge symmetrically");
    }

    // 7. Disconnected P2 corner indicator renders '?' badge.
    {
        auto s = MakeBaseSnapshot();
        s.Port1Joined = true;
        s.Port1Connected = false;
        s.State = sm3dl::coop::P2State::Hidden;
        s.Reason = sm3dl::coop::BubbleReason::Waiting;
        s.BubblePosValid = false;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.HasText("?"), "disconnected P2 renders '?' reconnect indicator");
    }

    Sm3dlSwitch::MakeSm3dlCoopOverlayProvider().Shutdown();

    if (gFailures == 0) {
        std::printf("sm3dl_coop_overlay_tests: %d checks, 0 failures\n", gChecks);
        return EXIT_SUCCESS;
    }
    std::fprintf(stderr, "sm3dl_coop_overlay_tests: %d/%d failed\n", gFailures, gChecks);
    return EXIT_FAILURE;
}
