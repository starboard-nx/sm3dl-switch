// Host unit tests for SM3DL's Super Mario 3D World-style couch co-op overlay:
// Join Pill (Mario+Luigi and Luigi+Mario reverse pairing), overhead P2 pin
// height and colours, clamped off-screen medallion, volumetric bubble + (A)
// prompt gating, and disconnected '?' badge.

#include "sm3dl_coop.h"
#include "sm3dl_coop_overlay.h"
#include "sm3dl_switch_hooks.h"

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
#if defined(STARBOARD_CTR_HAS_TITLE_FONT_GLYPH_MATCH_SCALE)
std::optional<TitleOverlayPixels> ReadTitleFontGlyph(std::string_view, std::string_view, uint32_t, uint32_t, bool) {
    return std::nullopt;
}
#else
std::optional<TitleOverlayPixels> ReadTitleFontGlyph(std::string_view, std::string_view, uint32_t, uint32_t) {
    return std::nullopt;
}
#endif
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
    std::vector<char> DrawOrder; // 'I' = Image, 'T' = Text
    int RectCount = 0;
    int TriCount = 0;

    void Clear() {
        Texts.clear();
        Circles.clear();
        Images.clear();
        DrawOrder.clear();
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
        DrawOrder.push_back('T');
    }
    void Image(uint32_t texture, const StarboardCtr::TitleOverlayRect& rect,
               float, float, float, float, uint32_t) override {
        Images.push_back({texture, rect});
        DrawOrder.push_back('I');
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
        // Both shoulder-cap Image() calls must batch BEFORE the L / + / R / P2 Text() pass
        // so the font atlas is never broken mid-pill by texture bind switches.
        size_t lastImagePos = 0U;
        size_t firstTextPos = canvas.DrawOrder.size();
        for (size_t i = 0U; i < canvas.DrawOrder.size(); ++i) {
            if (canvas.DrawOrder[i] == 'I') lastImagePos = i;
            if (canvas.DrawOrder[i] == 'T' && firstTextPos == canvas.DrawOrder.size()) firstTextPos = i;
        }
        Check(canvas.Images.size() >= 2U && firstTextPos < canvas.DrawOrder.size() &&
                  lastImagePos < firstTextPos,
              "Join Pill batches shoulder-cap images before all L/+/R/P2 text labels (zero font-atlas split)");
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
    //    or bottom-right Join Pill, while rendering the top-left Dual Lives partner face badge
    //    neatly next to P1's Lives face ONLY when LivesIconValid is true (never jumping on exit!).
    const auto overlayProv = Sm3dlSwitch::MakeSm3dlCoopOverlayProvider();
    auto setLiveLivesIcon = [&](bool valid, float rightFrac = 0.068F, float centerYFrac = 0.072F,
                                float heightFrac = 0.068F) {
        StarboardCtr::TitleOverlayInput in{};
        in.LivesIconValid = valid;
        in.LivesIconRightFrac = rightFrac;
        in.LivesIconCenterYFrac = centerYFrac;
        in.LivesIconHeightFrac = heightFrac;
        (void)overlayProv.HandleInput(in);
    };
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        // Course exit / fade (LivesIconValid == false): Luigi MUST hide 1:1 with Mario (zero fallback jump!).
        setLiveLivesIcon(false);
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.Texts.empty() && canvas.Circles.empty(),
              "when P1 lives icon disappears on course exit, P2 lives icon hides with zero hardcoded jump");

        setLiveLivesIcon(true);
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        const float sc = canvas.H / 720.0F;
        Check(canvas.Texts.empty(),
              "active Mario+Luigi draws zero permanent overhead P1/P2 text pins or Join Pill");
        Check(canvas.HasGreenCircle(),
              "active Mario+Luigi draws top-left Luigi dual-lives partner badge");
        const bool allTopLeftRightOfMario = std::all_of(
            canvas.Circles.begin(), canvas.Circles.end(),
            [sc](const RecordedCanvas::CircleDraw& c) {
                return c.Cx > 85.0F * sc && c.Cx < 145.0F * sc &&
                       c.Cy > 25.0F * sc && (c.Cy + c.R) < 90.0F * sc;
            });
        Check(!canvas.Circles.empty() && allTopLeftRightOfMario,
              "dual-lives partner badge sits right beside Mario at equal size without overlapping Coins");
    }
    {
        auto s = MakeBaseSnapshot();
        s.P1Luigi = true;
        s.P2Luigi = false;
        s.State = sm3dl::coop::P2State::Active;
        setLiveLivesIcon(true);
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.Texts.empty() && canvas.HasRedCircle(),
              "active Luigi+Mario draws Mario red dual-lives partner badge and zero overhead P1/P2 pins");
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

    // 4b. Zero-margin on-screen check: a player very close to the screen border (within 5 px)
    //     must NOT trigger a false P1/P2 off-screen edge medallion.
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        // At eye=(0,300,1000) -> target=(0,0,0), fovY=0.785, aspect=16/9, body y=76:
        // half-width at z=0 is ~752 world units; x=735 projects ~14 px inside right edge
        // (would falsely trigger under old 34 px margin, must stay on-screen under 0 px margin).
        s.P2Pos = {735.0F, 0.0F, 0.0F};
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.TriCount == 0 && !canvas.HasText("P2") && !canvas.HasText("P1"),
              "near-border on-screen player does not trigger false off-screen edge medallion");
    }

    // 4c. Dual-lives partner icon stays visible during Pause and on the World Map when LivesIconValid.
    {
        auto s = MakeBaseSnapshot();
        s.HudInPlay = false;
        s.InPause = true;
        s.State = sm3dl::coop::P2State::Active;
        setLiveLivesIcon(true, 0.068F, 0.072F, 0.068F);
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.HasGreenCircle() && canvas.Texts.empty(),
              "Pause screen keeps top-left dual-lives partner icon visible");

        sm3dl::coop::CoopHudSnapshot mapSnap{};
        mapSnap.Enabled = true;
        mapSnap.InCourse = false;
        mapSnap.InMap = true;
        mapSnap.Port1Joined = true;
        mapSnap.Port1Connected = true;
        mapSnap.P1Luigi = false;
        mapSnap.P2Luigi = true;
        setLiveLivesIcon(true, 0.855F, 0.075F, 0.062F);
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, mapSnap, 1.0);
        const float sc = canvas.H / 720.0F;
        Check(canvas.HasGreenCircle() && !canvas.Circles.empty() &&
                  canvas.Circles[0].Cx > canvas.W - 250.0F * sc,
              "World Map renders dual-lives partner icon beside top-right Lives HUD");
        setLiveLivesIcon(false);
    }

    // 5. Active 2P off-screen:
    //    - Close separation (< 400u) suppresses off-screen medallions.
    //    - 3-frame off-screen hysteresis suppresses frames 1-2 and shows on frame 3.
    //    - Bottom-edge medallion (ny > 0.45) flips label ABOVE ring so it clears the downward arrow.
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        s.P1Pos = {0.0F, 0.0F, 0.0F};
        s.P2Pos = {0.0F, 0.0F, 1200.0F}; // behind camera, but test < 400 separation first
        s.P1Pos = {0.0F, 0.0F, 1050.0F}; // dist = 150 < 400 -> suppressed even over 4 frames
        for (int f = 0; f < 4; ++f) {
            canvas.Clear();
            Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0 + 0.016 * f);
        }
        Check(canvas.TriCount == 0 && !canvas.HasText("P1") && !canvas.HasText("P2"),
              "players within 400 units never show spurious off-screen medallions");
    }
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        s.P2Pos = {4000.0F, 0.0F, 0.0F};
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        Check(canvas.TriCount == 0 && !canvas.HasText("P2"),
              "3-frame hysteresis suppresses off-screen P2 on frame 1");
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.016);
        Check(canvas.TriCount == 0 && !canvas.HasText("P2"),
              "3-frame hysteresis suppresses off-screen P2 on frame 2");
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.033);
        Check(canvas.TriCount >= 1 && canvas.HasText("P2") && !canvas.HasText("P1"),
              "off-screen P2 draws clamped edge medallion with arrow on frame 3");
    }
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        s.P1Pos = {-4000.0F, 0.0F, 0.0F};
        for (int f = 0; f < 3; ++f) {
            canvas.Clear();
            Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0 + 0.016 * f);
        }
        Check(canvas.TriCount >= 1 && canvas.HasText("P1") && !canvas.HasText("P2"),
              "off-screen P1 draws clamped edge medallion with arrow after 3 frames");
    }
    {
        // Bottom off-screen P2 (far below camera): label flips ABOVE ring center!
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Active;
        s.P2Pos = {0.0F, -2500.0F, 0.0F};
        for (int f = 0; f < 3; ++f) {
            canvas.Clear();
            Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0 + 0.016 * f);
        }
        Check(canvas.TriCount >= 1 && canvas.HasText("P2"),
              "bottom off-screen P2 draws clamped edge medallion");
        float ringCy = 0.0F;
        for (const auto& c : canvas.Circles) {
            if (c.Cy > canvas.H * 0.5F) {
                ringCy = c.Cy;
                break;
            }
        }
        float labelY = canvas.H;
        for (const auto& t : canvas.Texts) {
            if (t.Text == "P2") {
                labelY = std::min(labelY, t.Y);
            }
        }
        Check(ringCy > canvas.H * 0.5F && labelY < ringCy,
              "bottom off-screen medallion flips P2 label ABOVE the ring clear of downward arrow");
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
        // Bubble quad radius respects SM3DW 42..132 * s clamp (quad W = 2 * rx / 0.94).
        const float sc = canvas.H / 720.0F;
        const float maxAllowedQuadW = (132.0F * 1.05F / 0.94F) * 2.0F * sc;
        const float minAllowedQuadW = (42.0F * 0.95F / 0.94F) * 2.0F * sc;
        Check(canvas.Images[0].Rect.W >= minAllowedQuadW && canvas.Images[0].Rect.W <= maxAllowedQuadW,
              "soap bubble quad stays within SM3DW 42..132 * s screen radius");

        // GBAtemp #9: Camera Distance zoom (Very Far 0.78x / Normal 1.0x / Close 1.15x) scales
        // projected 2D bubble offset from screen center and size in lockstep with 3D zoomed Luigi!
        auto sZoom = MakeBaseSnapshot();
        sZoom.State = sm3dl::coop::P2State::Hidden;
        sZoom.BubbledPlayer = 2U;
        sZoom.BubbleHas3DModel = true;
        sZoom.Reason = sm3dl::coop::BubbleReason::Manual;
        sZoom.BubblePosValid = true;
        sZoom.BubblePos = {260.0F, 120.0F, 0.0F};
        sZoom.CanPopBubble = false;

        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, sZoom, 1.0, 1.0F);
        const float normalCx = canvas.Images[0].Rect.X + canvas.Images[0].Rect.W * 0.5F;
        const float normalDx = normalCx - canvas.W * 0.5F;
        const float normalW = canvas.Images[0].Rect.W;

        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, sZoom, 1.0, 0.78F);
        const float farCx = canvas.Images[0].Rect.X + canvas.Images[0].Rect.W * 0.5F;
        const float farDx = farCx - canvas.W * 0.5F;
        const float farW = canvas.Images[0].Rect.W;

        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, sZoom, 1.0, 1.15F);
        const float closeCx = canvas.Images[0].Rect.X + canvas.Images[0].Rect.W * 0.5F;
        const float closeDx = closeCx - canvas.W * 0.5F;
        const float closeW = canvas.Images[0].Rect.W;

        Check(normalDx > 100.0F &&
                  std::fabs(farDx - normalDx * 0.78F) < 2.0F &&
                  std::fabs(closeDx - normalDx * 1.15F) < 2.0F &&
                  farW < normalW && normalW < closeW,
              "3D soap bubble projection tracks Camera Distance zoom (0.78x Very Far / 1.0x / 1.15x Close)");
    }
    // 6c. Off-screen 2D indicator bubble stays compact (~80 px at 720p, NEVER balloons!)
    //     and clears bottom-left Reserve Item/FPS corner and top viewport edge.
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Hidden;
        s.BubbledPlayer = 2U;
        s.BubbleHas3DModel = false;
        s.Reason = sm3dl::coop::BubbleReason::Rescue;
        s.BubblePosValid = true;
        s.BubblePos = {-220.0F, -180.0F, 920.0F}; // very close depth (would balloon to 285px before!)
        s.CanPopBubble = true;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        const float sc = canvas.H / 720.0F;
        const float expectedQuadW = (40.0F / 0.94F) * 2.0F * sc;
        Check(!canvas.Images.empty() &&
                  std::fabs(canvas.Images[0].Rect.W - expectedQuadW) < 8.0F * sc,
              "off-screen 2D indicator bubble uses compact fixed ~80px diameter (never balloons)");
        const float bubCy = canvas.Images[0].Rect.Y + canvas.Images[0].Rect.H * 0.5F;
        const float bubCx = canvas.Images[0].Rect.X + canvas.Images[0].Rect.W * 0.5F;
        Check(bubCy >= 85.0F * sc && bubCy <= canvas.H - 70.0F * sc &&
                  !(bubCx < 225.0F * sc && bubCy > canvas.H - 160.0F * sc),
              "off-screen 2D indicator bubble stays inside viewport and clears bottom-left Reserve HUD");
    }
    // 6b. Visible 3D bubbled player near the screen border never draws the 2D fallback blue disc/head on top!
    {
        auto s = MakeBaseSnapshot();
        s.State = sm3dl::coop::P2State::Hidden;
        s.BubbledPlayer = 2U;
        s.BubbleHas3DModel = true;
        s.Reason = sm3dl::coop::BubbleReason::Manual;
        s.BubblePosValid = true;
        // At y=120, half-width at z=0 is ~742.8 world units; x=728 projects ~13 px inside right edge
        // (would falsely draw 2D fallback under old 56 px margin, must stay 3D-only under 0 px margin).
        s.BubblePos = {728.0F, 120.0F, 0.0F};
        s.CanPopBubble = false;
        canvas.Clear();
        Sm3dlSwitch::RenderSm3dlCoopOverlayForTest(canvas, s, 1.0);
        const bool hasSkyBlueFallbackDisc = std::any_of(
            canvas.Circles.begin(), canvas.Circles.end(), [](const RecordedCanvas::CircleDraw& c) {
                return c.Colour == StarboardCtr::PackRgba32(74, 190, 248, 128);
            });
        Check(!canvas.Images.empty() && !hasSkyBlueFallbackDisc,
              "visible 3D bubbled player near border never draws 2D fallback head/disc over 3D model");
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

    // 7. Disconnected P2 corner indicator renders '?' badge (and omits dual lives face).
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

    // 8. Co-op keeps toasts anchored flush bottom-left (BottomLeftAvoidWidth = 0)
    //    and lifts the bottom-left toast stack cleanly above the in-course Reserve
    //    Item ring during active gameplay (Akokoo rc.9 item 3 + Fable P2 review).
    {
        const auto checkAvoidHeight = [](const auto& res, float expected, const char* msg) {
            if constexpr (requires { res.BottomLeftAvoidHeight; }) {
                Check(std::fabs(res.BottomLeftAvoidHeight - expected) < 1e-3F, msg);
            } else {
                (void)res;
                (void)expected;
                (void)msg;
            }
        };
        const auto activeSnap = MakeBaseSnapshot();
        StarboardCtr::TitleOverlayInput in{};
        const auto activeRes = Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, activeSnap);
        Check(activeRes.BottomLeftAvoidWidth == 0.0F,
              "active course overlay anchors toasts flush bottom-left (avoid width 0)");
        Check(std::fabs(activeRes.CourseLivesValueOffsetX - 21.5F) < 1e-3F,
              "active course overlay shifts Lives digits right by 21.5 3DS px for clean [P1][P2] x N spacing");

        const float lift1x = Sm3dlSwitch::Sm3dlCoopToastBottomLeftLift720p(true, 1.0F);
        const float lift125x = Sm3dlSwitch::Sm3dlCoopToastBottomLeftLift720p(true, 1.25F);
        const float lift075x = Sm3dlSwitch::Sm3dlCoopToastBottomLeftLift720p(true, 0.75F);
        Check(lift1x > 140.0F && lift1x < 160.0F,
              "in-course bottom-left toast lift clears 1.0x Reserve Item ring top (~139 px) cleanly");
        Check(lift125x > lift1x && lift075x < lift1x && lift075x > 115.0F,
              "in-course bottom-left toast lift tracks HUD scale monotonically");
        Check(Sm3dlSwitch::Sm3dlCoopToastBottomLeftLift720p(false, 1.0F) == 0.0F,
              "no toast lift outside active course gameplay");
        checkAvoidHeight(activeRes, lift1x, "active course sets BottomLeftAvoidHeight above Reserve Item ring");

        auto outCourse = activeSnap;
        outCourse.InCourse = false;
        const auto outRes = Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, outCourse);
        Check(outRes.BottomLeftAvoidWidth == 0.0F,
              "enabled co-op outside course (Title/World Map) keeps toasts bottom-left");
        checkAvoidHeight(outRes, 0.0F, "outside course uses normal bottom-left toast stack (lift 0)");

        auto paused = activeSnap;
        paused.InPause = true;
        const auto pauseRes = Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, paused);
        Check(pauseRes.BottomLeftAvoidWidth == 0.0F, "paused course keeps BottomLeftAvoidWidth 0");
        checkAvoidHeight(pauseRes, 0.0F, "paused course (Reserve Item ring hidden) keeps toast lift 0");

        auto intro = activeSnap;
        intro.HudInPlay = false;
        const auto introRes = Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, intro);
        Check(introRes.BottomLeftAvoidWidth == 0.0F, "course intro/cutscene keeps BottomLeftAvoidWidth 0");
        checkAvoidHeight(introRes, 0.0F, "course intro/cutscene (Reserve Item ring hidden) keeps toast lift 0");

        auto disabled = activeSnap;
        disabled.Enabled = false;
        Check(Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, disabled).BottomLeftAvoidWidth == 0.0F,
              "disabled co-op keeps BottomLeftAvoidWidth 0");

        in.HideHud = true;
        const auto hideRes = Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, activeSnap);
        Check(hideRes.BottomLeftAvoidWidth == 0.0F, "HideHud keeps BottomLeftAvoidWidth 0");
        checkAvoidHeight(hideRes, 0.0F, "HideHud clears BottomLeftAvoidHeight");
        in.HideHud = false;
        in.Blocked = true;
        const auto blockedRes = Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, activeSnap);
        Check(blockedRes.BottomLeftAvoidWidth == 0.0F, "Blocked menu keeps BottomLeftAvoidWidth 0");
        checkAvoidHeight(blockedRes, 0.0F, "Blocked menu clears BottomLeftAvoidHeight");
        in.Blocked = false;
        in.ScopeHudHideProgress = 1.0F;
        const auto scopeRes = Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, activeSnap);
        Check(scopeRes.BottomLeftAvoidWidth == 0.0F, "Binoculars scope keeps BottomLeftAvoidWidth 0");
        checkAvoidHeight(scopeRes, 0.0F, "Binoculars scope clears BottomLeftAvoidHeight");
    }

    // 9. World Map 'x N' shift follows P2's measured head (Akokoo rc.9 item 4).
    {
        // P1's map icon: 0.70 x 25 upper px = 17.5 px of 240 rows; Luigi's head 0.92 wide.
        const float frac = 17.5F / 240.0F;
        const float shift = Sm3dlSwitch::Sm3dlCoopMapLivesValueShift(true, frac, 0.92F, 1.0F);
        const float head = 17.5F * 0.903F;
        Check(std::fabs(shift - (head * 0.92F + 1.0F)) < 1e-3F,
              "map shift = P2 head width + its 1 px gap, so 'x N' keeps the game's gap after Luigi");
        Check(shift < 21.5F - 4.0F && shift > 21.5F - 7.0F,
              "map shift closes the excessive gap of the fixed 21.5");
        Check(std::fabs(Sm3dlSwitch::Sm3dlCoopMapLivesValueShift(true, frac * 1.25F, 0.92F, 1.25F) -
                        (17.5F * 1.25F * 0.903F * 0.92F + 1.0F) / 1.25F) < 1e-3F,
              "map shift is divided by the HUD scale the composer multiplies back");
        Check(Sm3dlSwitch::Sm3dlCoopMapLivesValueShift(false, frac, 0.92F, 1.0F) == 21.5F,
              "no measured icon keeps 21.5");
        Check(Sm3dlSwitch::Sm3dlCoopMapLivesValueShift(true, frac, 0.0F, 1.0F) == 21.5F,
              "head not loaded keeps 21.5");
        StarboardCtr::TitleOverlayInput in{};
        in.LivesIconValid = true;
        in.LivesIconHeightFrac = frac;
        [](auto& inp) noexcept {
            if constexpr (requires { inp.HudScale; }) {
                inp.HudScale = 1.0F;
            }
        }(in);
        auto map = MakeBaseSnapshot();
        map.InCourse = false;
        map.InMap = true;
        Check(std::fabs(Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, map, 0.92F).CourseLivesValueOffsetX -
                        shift) < 1e-3F,
              "map overlay result uses the measured shift");
        Check(std::fabs(Sm3dlSwitch::EvaluateSm3dlCoopOverlayInputForTest(in, MakeBaseSnapshot(), 0.92F)
                            .CourseLivesValueOffsetX - 21.5F) < 1e-3F,
              "course keeps 21.5");
    }

    const auto overlayProvider = Sm3dlSwitch::MakeSm3dlCoopOverlayProvider();
    Check(overlayProvider.OnVisualFrameCommitted != nullptr,
          "overlay provider wires OnVisualFrameCommitted for 60 Hz bubble sync");
    overlayProvider.Shutdown();

    const auto titleHooks = Sm3dlSwitch::MakeSm3dlTitleHooks();
    Check(titleHooks.CutsceneSkip.HiddenUntilPressed &&
              titleHooks.CutsceneSkip.AccentRgba32 == StarboardCtr::kCutsceneSkipAccentWarmGold &&
              titleHooks.BootPrewarmTextures.size() == Sm3dlSwitch::kSm3dlBootPrewarmTextures.size() &&
              titleHooks.BootPrewarmTextures.size() == 160U &&
              titleHooks.BuildVirtualRomFsFiles == &Sm3dlSwitch::BuildSm3dlBootVirtualRomFsFiles,
          "SM3DL TitleHooks configures HiddenUntilPressed, WarmGold cutscene skip accent, 160 boot prewarm seeds, and BuildSm3dlBootVirtualRomFsFiles");
    Check(titleHooks.Identity.GameFontArchive == "LocalizedData/EuEnglish/LayoutData/Font.szs" &&
              titleHooks.Identity.GameFontArchiveFallbacks[0] == "LocalizedData/UsEnglish/LayoutData/Font.szs" &&
              titleHooks.Identity.GameFontArchiveFallbacks[1] == "LocalizedData/CnSimpChinese/LayoutData/Font.szs" &&
              titleHooks.Identity.GameFontArchiveFallbacks[2] == "LocalizedData/TwTradChinese/LayoutData/Font.szs" &&
              titleHooks.Identity.GameFontArchiveFallbacks[3] == "LocalizedData/KrKorean/LayoutData/Font.szs" &&
              titleHooks.Identity.GameFontArchiveFallbacks[4] == "LocalizedData/JpJapanese/LayoutData/Font.szs" &&
              titleHooks.DefaultDeko3dMsaa == 0U,
          "SM3DL TitleHooks covers font archives for all 6 retail regions (CN/TW/KR ahead of JP stub) and keeps DefaultDeko3dMsaa=0");
    {
        bool foundFxaa = false;
        bool foundPostTune = false;
        for (const auto& entry : titleHooks.DefaultConfigFiles) {
            if (entry.Filename == "fxaa") {
                foundFxaa = (entry.Contents == "1\n");
            } else if (entry.Filename == "post_tune") {
                foundPostTune = (entry.Contents == Sm3dlSwitch::kSm3dlDefaultPostTune);
            }
        }
        Check(foundFxaa && foundPostTune,
              "SM3DL TitleHooks DefaultConfigFiles enables fxaa=1 and calibrated v2 post_tune");
    }
    for (const sm3dl::coop::CoopBuild& b : sm3dl::coop::kCoopBuilds) {
        Check(b.PlayerModelAppear.Slot != 0U && b.CourseSelectMove.Slot != 0U &&
                  b.CourseSelectDtor.Slot != 0U && b.PlayerSeStartSe.Slot != 0U &&
                  b.RailMoveMove.Slot != 0U && b.KeyMoveMove.Slot != 0U,
              "every SM3DL CoopBuild entry supports World Map, Build 6, and triggered platform hooks");
    }

    if (gFailures == 0) {
        std::printf("sm3dl_coop_overlay_tests: %d checks, 0 failures\n", gChecks);
        return EXIT_SUCCESS;
    }
    std::fprintf(stderr, "sm3dl_coop_overlay_tests: %d/%d failed\n", gFailures, gChecks);
    return EXIT_FAILURE;
}
