#include "ui.h"
#include "i18n.h"
#include "pad_input.h"
#include "onefamily_version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#ifndef APP_ROOT
#define APP_ROOT "/app0"    // replaced by tests/ui_preview.cpp
#endif
#define ASSETS APP_ROOT "/assets/"

// Layout grid (1920x1080). Every page uses the same areas; the margins keep clear of the TV overscan.
//   header   y 48..144     brand on the left, page title on the right
//   sidebar  x 80..384     content x 424..1840     y 168..912
//   footer   y 936..1012
static const int MARGIN_L  = 80;
static const int MARGIN_R  = 1840;
static const int HEADER_Y  = 48;
static const int SIDEBAR_W = 304;
static const int CONTENT_X = 424;
static const int CONTENT_W = MARGIN_R - CONTENT_X;  // 1416
static const int CONTENT_Y = 168;
static const int CONTENT_H = 744;
static const int FOOTER_Y  = 936;
static const int GAP       = 16;
static const int PAD       = 24;    // inside the cards

static const Color COLOR_WHITE       = { 255, 255, 255 };
static const Color COLOR_TEXT        = { 214, 226, 242 };
static const Color COLOR_TEXT_DIM    = { 146, 166, 192 };
static const Color COLOR_BLUE        = { 0, 112, 220 };
static const Color COLOR_BLUE_BRIGHT = { 84, 176, 255 };
static const Color COLOR_GREEN       = { 52, 220, 150 };
static const Color COLOR_YELLOW      = { 245, 200, 80 };
static const Color COLOR_RED         = { 255, 104, 104 };
static const Color COLOR_CARD        = { 13, 21, 36 };
static const Color COLOR_CARD_BORDER = { 32, 48, 74 };
static const Color COLOR_SELECTED    = { 18, 46, 88 };
static const Color COLOR_RED_CARD    = { 44, 18, 24 };
static const Color COLOR_YELLOW_CARD = { 44, 37, 16 };
static const Color COLOR_GREEN_CARD  = { 12, 48, 40 };
static const Color COLOR_WELL        = { 26, 38, 60 };    // bars, value fields, inactive buttons
static const Color COLOR_OFF         = { 78, 94, 118 };

static const char* const ICON_FILES[] = {
    "settings", "tester", "dualsense", "remap", "info", "deadzone", "trigger", "swap", "vibration", "layout", "bell",
    "back", "touchpad", "lightbar", "color", "brightness", "effect", "target", "players", "speaker", "mute",
    "bluetooth", "download", "ok", "fail", "refresh", "usb", "buttons", "offline", "prev", "next", "keyboard", "mouse", "heart", "language"
};
static const char* const BUTTON_FILES[] = {
    "cross_blue", "circle", "square", "triangle", "l1", "r1", "l2", "r2", "l3", "r3", "options", "share", "ps",
    "touchpad", "arrows", "dpad_up", "dpad_down", "dpad_left", "dpad_right"
};

static const std::string& option(const std::vector<std::string>& options, int index) {
    static const std::string unknown = "-";
    return index >= 0 && index < (int)options.size() ? options[index] : unknown;
}

// =============================================================================
// Resources
// =============================================================================
UI::UI() : fontBrand(NULL), fontTitle(NULL), fontSubtitle(NULL), fontCardTitle(NULL),
           fontCardDesc(NULL), fontValue(NULL), fontFooter(NULL),
           cached_bg(NULL), bg_width(0), bg_height(0), toast(NULL) {}

UI::~UI() {
    free(cached_bg);
    cached_bg = NULL;
    free_icon(logo);
    for (int i = 0; i < ICON_COUNT; i++) free_icon(icons[i]);
    for (int i = 0; i < BTN_COUNT; i++) free_icon(buttons[i]);
}

ImageRGBA UI::load_icon(const char* path) {
    ImageRGBA img;
    int channels = 0;
    unsigned char* data = stbi_load(path, &img.width, &img.height, &channels, 4);
    if (data) {
        int total = img.width * img.height;
        img.pixels = (uint32_t*)malloc(total * sizeof(uint32_t));
        if (img.pixels) {
            for (int i = 0; i < total; i++) {
                const unsigned char* p = data + i * 4;
                img.pixels[i] = ((uint32_t)p[3] << 24) | ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | p[2];
            }
        }
        stbi_image_free(data);
    }
    return img;
}

void UI::free_icon(ImageRGBA& img) {
    free(img.pixels);
    img.pixels = NULL;
}

bool UI::init(Scene2D* scene) {
    if (!scene) return false;

    // Wallpaper, darkened so that the cards and texts above it stay readable
    int channels = 0;
    unsigned char* data = stbi_load(ASSETS "images/bg_native.png", &bg_width, &bg_height, &channels, 4);
    if (data && bg_width == 1920 && bg_height == 1080) {
        cached_bg = (uint32_t*)malloc(1920 * 1080 * 4);
        if (cached_bg) {
            for (int i = 0; i < 1920 * 1080; i++) {
                // Almost no light behind the cards, where the bright logo would show through the gaps
                float dx = (i % 1920 - 960) / 760.0f, dy = (i / 1920 - 520) / 520.0f, d = dx * dx + dy * dy;
                int light = d >= 1.0f ? 100 : 25 + (int)(75.0f * d * d);
                const unsigned char* p = data + i * 4;
                uint32_t r = 4 + p[0] * 20 * light / 10000, g = 8 + p[1] * 22 * light / 10000, b = 18 + p[2] * 28 * light / 10000;
                cached_bg[i] = 0x80000000 | (r << 16) | (g << 8) | b;
            }
        }
    }
    if (data) stbi_image_free(data);

    psBg.init();

    logo = load_icon(ASSETS "icons/xbox_logo.png");
    for (int i = 0; i < ICON_COUNT; i++) {
        icons[i] = load_icon(format(ASSETS "icons/ui_%s.png", ICON_FILES[i]).c_str());
    }
    for (int i = 0; i < BTN_COUNT; i++) {
        buttons[i] = load_icon(format(ASSETS "icons/btn_%s.png", BUTTON_FILES[i]).c_str());
    }

    // Titles in semibold; the regular font replaces it if it cannot be loaded
    const char* regular = ASSETS "fonts/font.ttf";
    const char* bold = ASSETS "fonts/font_semibold.ttf";
    struct { FT_Face* face; const char* path; int size; } fonts[] = {
        { &fontBrand, bold, 30 }, { &fontTitle, bold, 36 }, { &fontSubtitle, regular, 20 }, { &fontCardTitle, bold, 22 },
        { &fontCardDesc, regular, 19 }, { &fontValue, bold, 19 }, { &fontFooter, regular, 18 }
    };
    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        if (!scene->InitFont(fonts[i].face, fonts[i].path, fonts[i].size)) {
            scene->InitFont(fonts[i].face, regular, fonts[i].size);
        }
        // Chinese, also for the name of the language in the settings
        FT_Face chinese = NULL;
        if (scene->InitFont(&chinese, fonts[i].path == bold ? ASSETS "fonts/font_cjk_semibold.ttf" : ASSETS "fonts/font_cjk.ttf", fonts[i].size)) {
            scene->SetFallbackFont(*fonts[i].face, chinese);
        }
    }
    return true;
}

// =============================================================================
// Shapes
// =============================================================================
void UI::draw_image(Scene2D* scene, const ImageRGBA& img, int startX, int startY, const Color* tint, int opacity) {
    if (!scene || !img.pixels) return;
    for (int y = 0; y < img.height; y++) {
        for (int x = 0; x < img.width; x++) {
            uint32_t p = img.pixels[y * img.width + x];
            int a = (int)(p >> 24) * opacity / 255;
            if (a == 0) continue;
            Color c = { (uint8_t)(p >> 16), (uint8_t)(p >> 8), (uint8_t)p };
            scene->DrawPixelBlend(startX + x, startY + y, tint ? *tint : c, (uint8_t)a);
        }
    }
}

void UI::draw_icon(Scene2D* scene, IconId id, int centerX, int centerY, Color color) {
    draw_image(scene, icons[id], centerX - icons[id].width / 2, centerY - icons[id].height / 2, &color);
}

void UI::draw_button(Scene2D* scene, ButtonId id, int centerX, int centerY, int opacity) {
    if (id >= BTN_COUNT) return;
    draw_image(scene, buttons[id], centerX - buttons[id].width / 2, centerY - buttons[id].height / 2, NULL, opacity);
}

// Share of a pixel at distance d that lies inside a circle of radius r, 0..255
static inline int coverage(float r, float d) {
    float c = r - d + 0.5f;
    return c <= 0.0f ? 0 : c >= 1.0f ? 255 : (int)(c * 255.0f);
}

// Filled rectangle with smooth round corners and an optional border
void UI::draw_panel(Scene2D* scene, int x, int y, int w, int h, int r, Color fill, Color border, int thickness) {
    if (!scene || w <= 0 || h <= 0) return;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    int t = thickness;
    scene->DrawRectangle(x + r, y + t, w - 2 * r, h - 2 * t, fill);
    scene->DrawRectangle(x + t, y + r, r - t, h - 2 * r, fill);
    scene->DrawRectangle(x + w - r, y + r, r - t, h - 2 * r, fill);
    if (t > 0) {
        scene->DrawRectangle(x + r, y, w - 2 * r, t, border);
        scene->DrawRectangle(x + r, y + h - t, w - 2 * r, t, border);
        scene->DrawRectangle(x, y + r, t, h - 2 * r, border);
        scene->DrawRectangle(x + w - t, y + r, t, h - 2 * r, border);
    }
    for (int cy = 0; cy < r; cy++) {
        for (int cx = 0; cx < r; cx++) {
            float dx = r - cx - 0.5f, dy = r - cy - 0.5f;
            float d = sqrtf(dx * dx + dy * dy);
            int outer = coverage((float)r, d);
            if (outer == 0) continue;
            int inner = t > 0 ? coverage((float)(r - t), d) : outer;
            int px[2] = { x + cx, x + w - 1 - cx }, py[2] = { y + cy, y + h - 1 - cy };
            for (int i = 0; i < 4; i++) {
                if (t > 0) scene->DrawPixelBlend(px[i & 1], py[i >> 1], border, (uint8_t)outer);
                scene->DrawPixelBlend(px[i & 1], py[i >> 1], fill, (uint8_t)inner);
            }
        }
    }
}

void UI::draw_card(Scene2D* scene, int x, int y, int w, int h, bool selected) {
    draw_panel(scene, x, y, w, h, 14, selected ? COLOR_SELECTED : COLOR_CARD,
               selected ? COLOR_BLUE_BRIGHT : COLOR_CARD_BORDER, selected ? 2 : 1);
}

void UI::draw_circle(Scene2D* scene, int centerX, int centerY, int radius, Color color) {
    draw_ring(scene, centerX, centerY, radius, radius + 1, color);
}

void UI::draw_ring(Scene2D* scene, int centerX, int centerY, int radius, int thickness, Color color) {
    if (!scene || radius <= 0) return;
    for (int dy = -radius; dy <= radius; dy++) {
        for (int dx = -radius; dx <= radius; dx++) {
            int d2 = dx * dx + dy * dy;
            int inside = radius - thickness - 1;
            if (d2 > (radius + 1) * (radius + 1) || (inside > 0 && d2 < inside * inside)) continue;
            float d = sqrtf((float)d2);
            int a = coverage((float)radius, d) - (thickness > radius ? 0 : coverage((float)(radius - thickness), d));
            if (a > 0) scene->DrawPixelBlend(centerX + dx, centerY + dy, color, (uint8_t)a);
        }
    }
}

void UI::draw_bar(Scene2D* scene, int x, int y, int w, int h, int percent, Color color) {
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    draw_panel(scene, x, y, w, h, h / 2, COLOR_WELL, COLOR_WELL, 0);
    int fill = w * percent / 100;
    if (fill > 0) draw_panel(scene, x, y, fill < h ? h : fill, h, h / 2, color, color, 0);
}

// =============================================================================
// Texts
// =============================================================================
// Shortens a text (UTF-8) until it fits
static std::string fit_text(Scene2D* scene, const std::string& text, FT_Face face, int maxW) {
    if (scene->GetTextWidth(text.c_str(), face) <= maxW) return text;
    std::string cut = text;
    while (!cut.empty()) {
        size_t n = cut.size() - 1;
        while (n > 0 && ((unsigned char)cut[n] & 0xC0) == 0x80) n--;
        cut.resize(n);
        std::string shorter = cut + "...";
        if (scene->GetTextWidth(shorter.c_str(), face) <= maxW) return shorter;
    }
    return cut;
}

void UI::draw_exact(Scene2D* scene, const std::string& text, FT_Face face, int x, int centerY, Color color) {
    if (!scene || !face || !face->size) return;
    int baseline = centerY + (face->size->metrics.y_ppem * 35 + 50) / 100; // capital letters are 0.7 em high
    Color unused = { 0, 0, 0 };
    scene->DrawText((char*)text.c_str(), face, x, baseline, unused, color);
}

// These four translate the text
int UI::draw_text(Scene2D* scene, const std::string& text, FT_Face face, int x, int centerY, int maxW, Color color) {
    if (!scene || !face) return 0;
    std::string shown = fit_text(scene, tr(text), face, maxW);
    draw_exact(scene, shown, face, x, centerY, color);
    return scene->GetTextWidth(shown.c_str(), face);
}

void UI::draw_text_centered(Scene2D* scene, const std::string& text, FT_Face face, int centerX, int centerY, int maxW, Color color) {
    if (!scene || !face) return;
    std::string shown = fit_text(scene, tr(text), face, maxW);
    draw_exact(scene, shown, face, centerX - scene->GetTextWidth(shown.c_str(), face) / 2, centerY, color);
}

void UI::draw_text_right(Scene2D* scene, const std::string& text, FT_Face face, int right, int centerY, int maxW, Color color) {
    if (!scene || !face) return;
    std::string shown = fit_text(scene, tr(text), face, maxW);
    draw_exact(scene, shown, face, right - scene->GetTextWidth(shown.c_str(), face), centerY, color);
}

// Chinese has no spaces: a line can end after any character, but not before the marks that close and after the ones that open
static bool is_one_of(const std::string& text, size_t pos, const char* marks) {
    for (; *marks; marks += 3) if (text.compare(pos, 3, marks, 3) == 0) return true;
    return false;
}

static bool can_break_before(const std::string& text, size_t pos, size_t previous) {
    unsigned char now = (unsigned char)text[pos], before = (unsigned char)text[previous];
    if (now == ' ' || before == ' ' || (now < 0xE3 && before < 0xE3)) return false;
    return !is_one_of(text, pos, "，。、！？：；）」』》…") && !is_one_of(text, previous, "（「『《");
}

// Breaks the text at spaces, and between Chinese characters; centerY is the middle of the first line
void UI::draw_paragraph(Scene2D* scene, const std::string& english, FT_Face face, int x, int centerY, int maxW, int lineH, Color color) {
    if (!scene || !face) return;
    const std::string text = tr(english);
    for (size_t start = 0; start < text.size();) {
        size_t pos = start, previous = start, end = 0, next = 0; // the last place where this line can end, and where the next one starts
        int width = 0;
        while (pos < text.size()) {
            size_t after = pos + 1;
            while (after < text.size() && ((unsigned char)text[after] & 0xC0) == 0x80) after++;
            if (text[pos] == ' ' && pos > start) { end = pos; next = after; }
            else if (pos > start && can_break_before(text, pos, previous)) end = next = pos;
            width += scene->GetTextWidth(text.substr(pos, after - pos).c_str(), face);
            if (width > maxW && end) break;
            previous = pos;
            pos = after;
        }
        if (pos >= text.size()) end = next = text.size(); // the rest fits, or it is one long word: it is shortened
        draw_exact(scene, fit_text(scene, text.substr(start, end - start), face, maxW), face, x, centerY, color);
        centerY += lineH;
        start = next;
    }
}

// =============================================================================
// Parts shared by the pages
// =============================================================================
void UI::draw_brand(Scene2D* scene) {
    draw_image(scene, logo, MARGIN_L - 8, HEADER_Y);
    draw_text(scene, "OneFamily", fontBrand, MARGIN_L + 100, HEADER_Y + 34, SIDEBAR_W - 100, COLOR_WHITE);
    draw_text(scene, "Companion", fontSubtitle, MARGIN_L + 101, HEADER_Y + 68, SIDEBAR_W - 100, COLOR_BLUE_BRIGHT);
}

void UI::draw_page_title(Scene2D* scene, const char* title, const std::string& desc, int maxW) {
    draw_text(scene, title, fontTitle, CONTENT_X, HEADER_Y + 34, maxW, COLOR_WHITE);
    draw_text(scene, desc, fontSubtitle, CONTENT_X, HEADER_Y + 72, maxW, COLOR_TEXT_DIM);
}

static const int TEST_CARD_W = 380;

void UI::draw_test_mode(Scene2D* scene, bool active, int leaveFrames, const char* hint) {
    int x = MARGIN_R - TEST_CARD_W, y = HEADER_Y + 8, h = 76;
    draw_panel(scene, x, y, TEST_CARD_W, h, 14, active ? COLOR_GREEN_CARD : COLOR_CARD,
               active ? COLOR_GREEN : COLOR_CARD_BORDER, active ? 2 : 1);
    draw_button(scene, BTN_R3, x + PAD + 18, y + h / 2);
    draw_text(scene, active ? "Test mode is on" : "Test mode is off", fontCardTitle, x + 80, y + 26, TEST_CARD_W - 100,
              active ? COLOR_GREEN : COLOR_WHITE);
    draw_text(scene, active ? "Hold R3 for 1 second to leave" : hint, fontFooter, x + 80, y + 52, TEST_CARD_W - 100, COLOR_TEXT_DIM);
    if (active && leaveFrames > 0) draw_bar(scene, x + 14, y + h - 8, TEST_CARD_W - 28, 4, leaveFrames * 100 / TEST_MODE_LEAVE_FRAMES, COLOR_GREEN);
}

void UI::draw_card_title(Scene2D* scene, IconId icon, const std::string& title, int x, int y, int w) {
    draw_icon(scene, icon, x + PAD + 16, y + 36, COLOR_BLUE_BRIGHT);
    draw_text(scene, title, fontCardTitle, x + PAD + 48, y + 36, w - 2 * PAD - 48, COLOR_WHITE);
}

void UI::draw_stepper(Scene2D* scene, int x, int y, int w, int h, const SettingRow& row, bool selected) {
    draw_panel(scene, x, y, w, h, 10, selected ? Color{ 10, 28, 58 } : COLOR_WELL, COLOR_BLUE, selected ? 1 : 0);
    int cy = y + h / 2;
    if (selected) {
        draw_icon(scene, ICON_PREV, x + 22, cy, row.canPrev ? COLOR_WHITE : COLOR_OFF);
        draw_icon(scene, ICON_NEXT, x + w - 22, cy, row.canNext ? COLOR_WHITE : COLOR_OFF);
    }
    int cx = x + w / 2, maxW = w - 80;
    const std::string value = row.translated ? row.value : tr(row.value);
    if (row.dot) {
        int tw = scene->GetTextWidth(value.c_str(), fontValue);
        draw_circle(scene, cx - tw / 2 - 4, cy, 9, *row.dot);
        cx += 14;
        maxW -= 28;
    }
    if (row.bar >= 0) {
        cy -= 6;
        draw_panel(scene, x + 44, y + h - 13, w - 88, 6, 3, COLOR_CARD_BORDER, COLOR_CARD_BORDER, 0);
        int fill = (w - 88) * row.bar / 100;
        if (fill >= 6) draw_panel(scene, x + 44, y + h - 13, fill, 6, 3, COLOR_BLUE_BRIGHT, COLOR_BLUE_BRIGHT, 0);
    }
    const std::string shown = fit_text(scene, value, fontValue, maxW);
    draw_exact(scene, shown, fontValue, cx - scene->GetTextWidth(shown.c_str(), fontValue) / 2, cy, selected ? COLOR_WHITE : COLOR_TEXT);
}

void UI::draw_rows(Scene2D* scene, const SettingRow* rows, int count, int selected, int x, int w, int rowH, int stepperW) {
    for (int i = 0; i < count; i++) {
        int rowY = CONTENT_Y + i * (CONTENT_H - rowH) / (count - 1), stepperX = x + w - PAD - stepperW;
        bool isSelected = i == selected;
        draw_card(scene, x, rowY, w, rowH, isSelected);
        draw_icon(scene, rows[i].icon, x + PAD + 16, rowY + rowH / 2, isSelected ? COLOR_WHITE : COLOR_BLUE_BRIGHT);
        int textX = x + PAD + 56, textW = stepperX - PAD - textX;
        const int lines = rowH < 62 ? 12 : 14, stepperH = rowH < 62 ? 42 : 48; // a long list is closer together
        draw_text(scene, rows[i].title, fontCardTitle, textX, rowY + rowH / 2 - lines, textW, COLOR_WHITE);
        draw_text(scene, rows[i].desc, fontCardDesc, textX, rowY + rowH / 2 + lines + (rowH < 62 ? 0 : 1), textW, isSelected ? COLOR_TEXT : COLOR_TEXT_DIM);
        draw_stepper(scene, stepperX, rowY + (rowH - stepperH) / 2, stepperW, stepperH, rows[i], isSelected);
    }
}

// Context or toast on the left, button hints on the right
void UI::draw_footer(Scene2D* scene, IconId icon, const std::string& title, const std::string& desc, Color descColor,
                     const Hint* hints, int hintCount) {
    scene->DrawRectangle(MARGIN_L, FOOTER_Y, MARGIN_R - MARGIN_L, 1, COLOR_CARD_BORDER);

    int cy = FOOTER_Y + 42, right = MARGIN_R;
    for (int i = hintCount - 1; i >= 0; i--) {
        const Hint& hint = hints[i];
        right -= scene->GetTextWidth(tr(hint.label), fontFooter);
        draw_text(scene, hint.label, fontFooter, right, cy, 400, hint.highlight ? COLOR_WHITE : COLOR_TEXT_DIM);
        right -= 12;
        ButtonId pair[2] = { hint.button2, hint.button };
        for (int b = 0; b < 2; b++) {
            if (pair[b] >= BTN_COUNT) continue;
            int bw = buttons[pair[b]].width;
            draw_button(scene, pair[b], right - bw / 2, cy);
            right -= bw + (b == 0 ? 6 : 0);
        }
        right -= 28;
    }

    int maxW = right - MARGIN_L - 48;
    if (toast) {
        int w = scene->GetTextWidth(tr(toast), fontValue) + 76;
        if (w > maxW + 48) w = maxW + 48;
        draw_panel(scene, MARGIN_L, cy - 26, w, 52, 14, COLOR_GREEN_CARD, COLOR_GREEN, 2);
        draw_icon(scene, ICON_INFO, MARGIN_L + 32, cy, COLOR_GREEN);
        draw_text(scene, toast, fontValue, MARGIN_L + 58, cy, w - 70, COLOR_WHITE);
        return;
    }
    draw_icon(scene, icon, MARGIN_L + 16, cy, COLOR_TEXT_DIM);
    draw_text(scene, title, fontValue, MARGIN_L + 48, cy - 13, maxW, COLOR_WHITE);
    draw_text(scene, desc, fontFooter, MARGIN_L + 48, cy + 13, maxW, descColor);
}

static bool needs_restart(HealthState state) {
    return state == HEALTH_RESTART || state == HEALTH_OLD_RUNNING;
}

void UI::render_sidebar(Scene2D* scene, int currentTabId, const PkgUpdater* updater) {
    struct SidebarTab { int tabId; const char* label; IconId icon; };
    const SidebarTab tabs[TAB_COUNT] = {
        { TAB_SETTINGS,    "Settings",     ICON_SETTINGS },
        { TAB_TESTER,      "Input Tester", ICON_BUTTONS },
        { TAB_CONTROLLERS, "Controllers",  ICON_TESTER },
        { TAB_DIAGNOSTICS, "Diagnostics",  ICON_TARGET },
        { TAB_INFO,        "Info",         ICON_INFO }
    };
    bool update = updater && updater->get_state() == UPDATER_UPDATE_AVAILABLE;
    int y = CONTENT_Y, h = 64;
    for (int i = 0; i < TAB_COUNT; i++) {
        bool isCurrent = tabs[i].tabId == currentTabId;
        if (isCurrent) {
            draw_panel(scene, MARGIN_L, y, SIDEBAR_W, h, 14, COLOR_BLUE, COLOR_BLUE_BRIGHT, 1);
        } else {
            draw_card(scene, MARGIN_L, y, SIDEBAR_W, h);
        }
        draw_icon(scene, tabs[i].icon, MARGIN_L + PAD + 16, y + h / 2, isCurrent ? COLOR_WHITE : COLOR_TEXT_DIM);
        draw_text(scene, tabs[i].label, fontCardTitle, MARGIN_L + PAD + 50, y + h / 2, SIDEBAR_W - 120,
                  isCurrent ? COLOR_WHITE : COLOR_TEXT_DIM);
        if (update && tabs[i].tabId == TAB_INFO) draw_circle(scene, MARGIN_L + SIDEBAR_W - PAD - 8, y + h / 2, 6, COLOR_GREEN);
        y += h + 10;
    }

    // Version, or the available update
    int bottom = CONTENT_Y + CONTENT_H;
    if (health.state != HEALTH_RUNNING) {
        bool restart = needs_restart(health.state);
        Color color = restart ? COLOR_YELLOW : COLOR_RED;
        draw_panel(scene, MARGIN_L, bottom - 84, SIDEBAR_W, 84, 14, restart ? COLOR_YELLOW_CARD : COLOR_RED_CARD, color, 1);
        draw_icon(scene, restart ? ICON_REFRESH : ICON_FAIL, MARGIN_L + PAD + 16, bottom - 42, color);
        draw_text(scene, restart ? "Restart needed" : "Not running", fontValue, MARGIN_L + PAD + 50, bottom - 55, SIDEBAR_W - 90, COLOR_WHITE);
        draw_text(scene, "See Diagnostics", fontFooter, MARGIN_L + PAD + 50, bottom - 29, SIDEBAR_W - 90, color);
        bottom -= 94;
    }
    if (update) {
        draw_panel(scene, MARGIN_L, bottom - 84, SIDEBAR_W, 84, 14, COLOR_GREEN_CARD, COLOR_GREEN, 1);
        draw_icon(scene, ICON_DOWNLOAD, MARGIN_L + PAD + 16, bottom - 42, COLOR_GREEN);
        draw_text(scene, "Update available", fontValue, MARGIN_L + PAD + 50, bottom - 55, SIDEBAR_W - 90, COLOR_WHITE);
        draw_text(scene, updater->get_latest_version(), fontFooter, MARGIN_L + PAD + 50, bottom - 29, SIDEBAR_W - 90, COLOR_GREEN);
    } else if (health.state == HEALTH_RUNNING) {
        draw_text(scene, ONEFAMILY_VERSION_STRING, fontFooter, MARGIN_L + 4, bottom - 10, SIDEBAR_W, COLOR_TEXT_DIM);
    }
}

void UI::render(Scene2D* scene, const AppConfig& cfg, int currentTabId, int selectedCard,
                int toastFrames, const OrbisPadData& padData, const TesterState& tester,
                const char* toastMsg, const ControllersView& controllers, const DiagnosticsView& diagnostics,
                const PkgUpdater* updater) {
    if (!scene) return;

    psBg.update(0.01666f);
    psBg.render(scene, cached_bg);

    toast = toastFrames <= 0 ? NULL : (toastMsg && toastMsg[0]) ? toastMsg : "Settings saved";
    draw_brand(scene);
    render_sidebar(scene, currentTabId, updater);

    if (currentTabId == TAB_SETTINGS) {
        render_settings(scene, cfg, selectedCard);
    } else if (currentTabId == TAB_TESTER) {
        render_tester(scene, cfg, padData, tester);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page == ControllersView::BUTTONS) {
        render_buttons(scene, controllers, padData, tester.leaveFrames);
        if (controllers.dialog != ControllersView::NO_DIALOG) render_dialog(scene, controllers, padData);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page == ControllersView::DUALSENSE) {
        render_dualsense(scene, cfg, controllers.dsCard, controllers.status);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page == ControllersView::DUALSHOCK) {
        render_dualshock(scene, controllers);
        if (controllers.dialog != ControllersView::NO_DIALOG) render_dialog(scene, controllers, padData);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page == ControllersView::KBM) {
        render_kbm(scene, controllers, tester.leaveFrames);
        if (controllers.dialog != ControllersView::NO_DIALOG) render_dialog(scene, controllers, padData);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page == ControllersView::KEYS) {
        render_keys(scene, controllers, padData, tester.leaveFrames);
        if (controllers.dialog != ControllersView::NO_DIALOG) render_dialog(scene, controllers, padData);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page == ControllersView::CONNECT) {
        render_search(scene, controllers.search);
    } else if (currentTabId == TAB_DIAGNOSTICS && diagnostics.log) {
        render_log(scene, diagnostics);
    } else if (currentTabId == TAB_DIAGNOSTICS) {
        render_diagnostics(scene, diagnostics);
    } else if (currentTabId == TAB_CONTROLLERS) {
        render_controllers(scene, controllers);
    } else {
        render_info(scene, updater);
    }
}

// =============================================================================
// Settings
// =============================================================================
void UI::render_settings(Scene2D* scene, const AppConfig& cfg, int selectedCard) {
    draw_page_title(scene, "Settings", "For all controllers. Changes are saved and applied at once.", CONTENT_W);

    #define STEPS(list, index) option(ConfigManager::list, index), (index) > 0, (index) < (int)ConfigManager::list.size() - 1, NULL, -1
    #define TOGGLE(list, index) option(ConfigManager::list, index), true, true, NULL, -1
    const SettingRow rows[] = {
        { ICON_DEADZONE, "Stick Deadzone", "Ignores small stick movements. Raise it if a stick drifts.", STEPS(DEADZONE_OPTIONS, cfg.deadzone_index) },
        { ICON_TRIGGER, "Trigger Sensitivity", "How far a trigger must be pulled to count as pressed.", STEPS(TRIGGER_OPTIONS, cfg.trigger_index) },
        { ICON_SWAP, "Swap Bumpers & Triggers", "LB and RB act as triggers, LT and RT as bumpers.", TOGGLE(SWAP_OPTIONS, cfg.swap_index) },
        { ICON_VIBRATION, "Controller Vibration", "Rumble in games.", TOGGLE(RUMBLE_OPTIONS, cfg.rumble_index) },
        { ICON_LAYOUT, "Switch Controller Layout", "By position (bottom button = Cross) or by letter (A = Circle, B = Cross).", TOGGLE(SWITCH_OPTIONS, cfg.switch_index) },
        { ICON_BLUETOOTH, "More Bluetooth Controllers", cfg.more_bluetooth == 5 ? "Switch and Xbox at the same time, from firmware 9.00. See Controllers > Connect by Bluetooth." :
            cfg.more_bluetooth == 4 ? "Xbox Series, Xbox One and Elite 2. The first time: Controllers > Connect by Bluetooth." :
            cfg.more_bluetooth == 3 ? "Xbox One S with older software. For newer ones choose Xbox Series." :
            cfg.more_bluetooth == 2 ? "Buttons and sticks only. Choose it if a controller stops answering." :
            cfg.more_bluetooth == 1 ? "Switch Pro and Joy-Con. Hold the sync button, then pair it in the PS4 settings." :
            "Switch and Xbox without a cable. Controllers > Connect by Bluetooth does it for you.", STEPS(MORE_BT_OPTIONS, cfg.more_bluetooth) },
        { ICON_DUALSENSE, "DualSense Edge", cfg.dualsense_edge ? "Pair it in the PS4 settings: Devices > Bluetooth Devices. It works like a DualSense." :
            "Turn it on to connect this model by Bluetooth. Other controllers do not change.", TOGGLE(EDGE_OPTIONS, cfg.dualsense_edge) },
        { ICON_USB, "Pair DualSense by Cable", cfg.ds_usb_pair ? "Connect the cable and press PS. One from another console has its Bluetooth off until then." :
            "Turn it on to pair a DualSense with its cable. Now the cable only charges it.", TOGGLE(EDGE_OPTIONS, cfg.ds_usb_pair) },
        { ICON_BELL, "System Notifications", "Pop-up messages when a controller connects or disconnects.", TOGGLE(NOTIFICATIONS_OPTIONS, cfg.notifications_index) },
        { ICON_BACK, "Back / View Button", "What the Xbox View / Back or the Switch Minus button does.", TOGGLE(BACK_BUTTON_OPTIONS, cfg.back_button_index) },
        { ICON_TOUCHPAD, "Touchpad Combo Button", "Hold it with a direction for touchpad clicks. With Deferred, Share alone still works.", STEPS(COMBO_MODIFIER_OPTIONS, cfg.combo_modifier_index) },
        { ICON_LANGUAGE, "Language", "Language of this app. Automatic follows the PS4.", I18n::LANGUAGES[cfg.language].name,
          cfg.language > 0, cfg.language < (int)I18n::LANGUAGES.size() - 1, NULL, -1 }
    };
    draw_rows(scene, rows, sizeof(rows) / sizeof(rows[0]), selectedCard, CONTENT_X, CONTENT_W, 58, 340);

    const Hint hints[] = {
        { BTN_L1, BTN_R1, "Tabs", false }, { BTN_ARROWS, BTN_NONE, "Change", true },
        { BTN_CROSS, BTN_NONE, "Save", true }, { BTN_OPTIONS, BTN_NONE, "Exit", false }
    };
    draw_footer(scene, ICON_SETTINGS, "Settings file", "/data/onefamily/onefamily.ini", COLOR_TEXT_DIM, hints, 4);
}

// =============================================================================
// Input Tester
// =============================================================================
void UI::render_stick(Scene2D* scene, int x, int y, int w, int h, const char* title, const char* click, int rawX, int rawY,
                      bool pressed, int deadzone) {
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_DEADZONE, title, x, y, w);

    const int radius = 88;
    int cx = x + PAD + radius, cy = y + 64 + (h - 64 - PAD) / 2;
    draw_circle(scene, cx, cy, radius, COLOR_WELL);
    scene->DrawRectangle(cx - radius, cy, 2 * radius, 1, COLOR_OFF);
    scene->DrawRectangle(cx, cy - radius, 1, 2 * radius, COLOR_OFF);
    draw_ring(scene, cx, cy, radius, 2, pressed ? COLOR_BLUE_BRIGHT : COLOR_OFF);

    int devX = rawX - 128, devY = rawY - 128;
    float dist = sqrtf((float)(devX * devX + devY * devY));
    bool idle = (int)dist <= deadzone;
    float limit = dist > 128.0f ? 128.0f / dist : 1.0f; // the corners would leave the circle
    int px = cx + (int)(devX * limit * (radius - 10) / 128), py = cy + (int)(devY * limit * (radius - 10) / 128);
    draw_circle(scene, px, py, 10, COLOR_WHITE);
    draw_circle(scene, px, py, 7, idle ? COLOR_OFF : COLOR_BLUE);
    if (deadzone > 0) draw_ring(scene, cx, cy, deadzone * radius / 128, 2, COLOR_YELLOW);

    int textX = cx + radius + PAD + 4, valueX = textX + 40, right = x + w - PAD;
    const char* axes[2] = { "X", "Y" };
    int raw[2] = { rawX, rawY }, dev[2] = { devX, devY };
    for (int i = 0; i < 2; i++) {
        int lineY = y + 92 + i * 34;
        draw_text(scene, axes[i], fontCardDesc, textX, lineY, 30, COLOR_TEXT_DIM);
        draw_text(scene, format("%d", raw[i]), fontValue, valueX, lineY, 60, COLOR_WHITE);
        draw_text_right(scene, format("%+d%%", dev[i] * 100 / 128), fontCardDesc, right, lineY, 80, COLOR_TEXT);
    }
    struct { const char* label; const char* value; bool on; } lines[] = {
        { click, pressed ? "Pressed" : "Released", pressed },
        { "Stick", idle ? "At rest" : "Moving", !idle }
    };
    for (int i = 0; i < 2; i++) {
        int lineY = y + 176 + i * 34;
        draw_text(scene, lines[i].label, fontCardDesc, textX, lineY, 70, COLOR_TEXT_DIM);
        draw_text_right(scene, lines[i].value, fontValue, right, lineY, right - textX - 70, lines[i].on ? COLOR_BLUE_BRIGHT : COLOR_TEXT);
    }
    draw_ring(scene, textX + 7, y + 248, 7, 2, COLOR_YELLOW);
    draw_text(scene, "Deadzone", fontFooter, textX + 26, y + 248, right - textX - 26, COLOR_TEXT_DIM);
}

void UI::render_tester(Scene2D* scene, const AppConfig& cfg, const OrbisPadData& padData, const TesterState& tester) {
    int deadzone = cfg.deadzone_raw >= 0 ? cfg.deadzone_raw : ConfigManager::DEADZONE_VALUES[cfg.deadzone_index];
    int threshold = cfg.trigger_raw >= 0 ? cfg.trigger_raw : ConfigManager::TRIGGER_VALUES[cfg.trigger_index];

    // Without the test mode some buttons control the app (L1 changes page), so they are not offered for a test
    draw_page_title(scene, "Input Tester", tester.testMode ? "Press anything: no button controls the app now."
                                                           : "Live sticks and triggers. Test mode is for the buttons.",
                    CONTENT_W - TEST_CARD_W - PAD);
    draw_test_mode(scene, tester.testMode, tester.leaveFrames, "Press R3 to test every button");

    // Player selection
    const int pillGap = 12, pillW = (CONTENT_W - 3 * pillGap) / 4, pillH = 52;
    for (int s = 0; s < 4; s++) {
        int x = CONTENT_X + s * (pillW + pillGap), cy = CONTENT_Y + pillH / 2;
        bool isSelected = s == tester.selectedSlot, isConnected = tester.slotConnected[s];
        draw_card(scene, x, CONTENT_Y, pillW, pillH, isSelected);
        draw_circle(scene, x + PAD + 4, cy, 6, isConnected ? COLOR_GREEN : COLOR_OFF);
        draw_text(scene, format("Player %d", s + 1), fontCardTitle, x + PAD + 24, cy, 140, isSelected || isConnected ? COLOR_WHITE : COLOR_TEXT_DIM);
        draw_text_right(scene, isConnected ? "Connected" : "Empty", fontFooter, x + pillW - PAD, cy, 120, COLOR_TEXT_DIM);
    }
    std::string footerTitle = format("Player %d", tester.selectedSlot + 1);
    int y = CONTENT_Y + pillH + GAP;

    if (!padData.connected) {
        int h = CONTENT_Y + CONTENT_H - y, cx = CONTENT_X + CONTENT_W / 2, cy = y + h / 2;
        draw_card(scene, CONTENT_X, y, CONTENT_W, h);
        draw_circle(scene, cx, cy - 90, 44, COLOR_WELL);
        draw_icon(scene, ICON_TESTER, cx, cy - 90, COLOR_TEXT_DIM);
        draw_text_centered(scene, format("No controller for Player %d", tester.selectedSlot + 1), fontCardTitle, cx, cy - 10, CONTENT_W - 2 * PAD, COLOR_WHITE);
        draw_text_centered(scene, "Connect a controller by USB, or a DualSense over Bluetooth.", fontCardDesc, cx, cy + 30, CONTENT_W - 2 * PAD, COLOR_TEXT_DIM);
        draw_text_centered(scene, "Press Left or Right on the D-pad to switch to another connected player.", fontCardDesc, cx, cy + 60, CONTENT_W - 2 * PAD, COLOR_TEXT_DIM);
        if (tester.testMode) {
            const Hint leave[] = { { BTN_R3, BTN_NONE, "Hold to leave test mode", true } };
            draw_footer(scene, ICON_TESTER, footerTitle, "Waiting for the controller", COLOR_YELLOW, leave, 1);
            return;
        }
        const Hint hints[] = {
            { BTN_L1, BTN_R1, "Tabs", false }, { BTN_ARROWS, BTN_NONE, "Player", true }, { BTN_OPTIONS, BTN_NONE, "Exit", false }
        };
        draw_footer(scene, ICON_TESTER, footerTitle, "Waiting for a controller", COLOR_YELLOW, hints, 3);
        return;
    }

    // Sticks and buttons
    const int stickW = 440, stickH = 288;
    render_stick(scene, CONTENT_X, y, stickW, stickH, "Left Stick", "L3", padData.leftStick.x, padData.leftStick.y,
                 (padData.buttons & ORBIS_PAD_BUTTON_L3) != 0, deadzone);
    render_stick(scene, CONTENT_X + stickW + GAP, y, stickW, stickH, "Right Stick", "R3", padData.rightStick.x, padData.rightStick.y,
                 (padData.buttons & ORBIS_PAD_BUTTON_R3) != 0, deadzone);

    int bx = CONTENT_X + 2 * (stickW + GAP), bw = CONTENT_X + CONTENT_W - bx;
    draw_card(scene, bx, y, bw, stickH);
    draw_card_title(scene, ICON_BUTTONS, "Buttons", bx, y, bw);
    if (!tester.testMode) draw_text_right(scene, "Press R3 to test", fontFooter, bx + bw - PAD, y + 36, 220, COLOR_BLUE_BRIGHT);
    int dpadX = bx + 122, faceX = bx + bw - 122, padY = y + 146;
    struct { ButtonId id; uint32_t bit; int x, y; } keys[] = {
        { BTN_UP, ORBIS_PAD_BUTTON_UP, dpadX, padY - 46 }, { BTN_DOWN, ORBIS_PAD_BUTTON_DOWN, dpadX, padY + 46 },
        { BTN_LEFT, ORBIS_PAD_BUTTON_LEFT, dpadX - 46, padY }, { BTN_RIGHT, ORBIS_PAD_BUTTON_RIGHT, dpadX + 46, padY },
        { BTN_TRIANGLE, ORBIS_PAD_BUTTON_TRIANGLE, faceX, padY - 46 }, { BTN_CROSS, ORBIS_PAD_BUTTON_CROSS, faceX, padY + 46 },
        { BTN_SQUARE, ORBIS_PAD_BUTTON_SQUARE, faceX - 46, padY }, { BTN_CIRCLE, ORBIS_PAD_BUTTON_CIRCLE, faceX + 46, padY },
        { BTN_SHARE, 0x00000001, bx + 76, y + 250 }, { BTN_TOUCHPAD, ORBIS_PAD_BUTTON_TOUCH_PAD, bx + 180, y + 250 },
        { BTN_PS, 0x00010000, bx + bw - 158, y + 250 }, { BTN_OPTIONS, ORBIS_PAD_BUTTON_OPTIONS, bx + bw - 76, y + 250 }
    };
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        bool pressed = tester.testMode && (padData.buttons & keys[i].bit) != 0;
        const ImageRGBA& img = buttons[keys[i].id];
        if (pressed) {
            int w = img.width + 8, h = img.height + 8;
            draw_panel(scene, keys[i].x - w / 2, keys[i].y - h / 2, w, h, w > h ? 12 : 22, COLOR_BLUE, COLOR_WHITE, 2);
        }
        draw_button(scene, keys[i].id, keys[i].x, keys[i].y, pressed ? 255 : 130);
    }
    y += stickH + GAP;

    // Triggers and bumpers
    const int trigH = 148, halfW = (CONTENT_W - GAP) / 2;
    for (int i = 0; i < 2; i++) {
        int x = CONTENT_X + i * (halfW + GAP);
        int raw = i == 0 ? padData.analogButtons.l2 : padData.analogButtons.r2;
        bool pulled = (padData.buttons & (i == 0 ? ORBIS_PAD_BUTTON_L2 : ORBIS_PAD_BUTTON_R2)) != 0;
        bool bumper = tester.testMode && (padData.buttons & (i == 0 ? ORBIS_PAD_BUTTON_L1 : ORBIS_PAD_BUTTON_R1)) != 0;
        draw_card(scene, x, y, halfW, trigH);
        draw_card_title(scene, ICON_TRIGGER, i == 0 ? "Left Trigger (LT / L2)" : "Right Trigger (RT / R2)", x, y, halfW - 130);
        draw_panel(scene, x + halfW - PAD - 110, y + 16, 110, 40, 10, bumper ? COLOR_BLUE : COLOR_WELL, COLOR_WHITE, bumper ? 2 : 0);
        draw_text_centered(scene, i == 0 ? "LB / L1" : "RB / R1", fontValue, x + halfW - PAD - 55, y + 36, 100, bumper ? COLOR_WHITE : COLOR_TEXT_DIM);

        int barX = x + PAD, barW = halfW - 2 * PAD, barY = y + 76;
        draw_bar(scene, barX, barY, barW, 18, raw * 100 / 255, pulled ? COLOR_BLUE_BRIGHT : COLOR_OFF);
        int marker = barX + threshold * barW / 255;
        scene->DrawRectangle(marker - 1, barY - 5, 3, 28, COLOR_YELLOW);
        draw_text(scene, format("%d / 255", raw), fontValue, barX, y + 120, 160, COLOR_WHITE);
        draw_text_right(scene, pulled ? "Pressed" : "Released", fontValue, barX + barW, y + 120, 160, pulled ? COLOR_BLUE_BRIGHT : COLOR_TEXT);
    }
    y += trigH + GAP;

    // Vibration and drift
    int h = CONTENT_Y + CONTENT_H - y, x = CONTENT_X;
    draw_card(scene, x, y, halfW, h);
    draw_card_title(scene, ICON_VIBRATION, "Vibration Test", x, y, halfW);
    static const char* const phases[] = { "", "Left motor (strong)", "Right motor (light)", "Both motors" };
    bool canVibrate = !tester.testMode && !tester.calib.active;
    draw_button(scene, BTN_SQUARE, x + PAD + 18, y + 88, canVibrate ? 255 : 90);
    draw_text(scene, canVibrate ? "Try both motors for 3 seconds" : tester.testMode ? "Not in test mode" : "Wait for the drift check",
              fontCardDesc, x + PAD + 52, y + 88, halfW - 100, canVibrate ? COLOR_TEXT : COLOR_TEXT_DIM);
    if (tester.rumblePhase > 0 && tester.rumblePhase < 4) {
        draw_text(scene, format("Now: %s", tr(phases[tester.rumblePhase])), fontValue, x + PAD, y + 144, halfW - 2 * PAD, COLOR_BLUE_BRIGHT);
    } else {
        draw_text(scene, "Left (strong), right (light), then both together.", fontCardDesc, x + PAD, y + 144, halfW - 2 * PAD, COLOR_TEXT_DIM);
    }

    x += halfW + GAP;
    draw_card(scene, x, y, halfW, h);
    draw_card_title(scene, ICON_DEADZONE, "Stick Drift Check", x, y, halfW);
    if (tester.calib.active) {
        int percent = tester.calib.currentFrame * 100 / tester.calib.totalFrames;
        draw_bar(scene, x + PAD, y + 80, halfW - 2 * PAD, 16, percent, COLOR_BLUE_BRIGHT);
        draw_text(scene, format("Do not touch the sticks. Drift so far: %d", tester.calib.maxNoise), fontCardDesc, x + PAD, y + 144, halfW - 150, COLOR_TEXT);
        draw_text_right(scene, format("%d%%", percent), fontValue, x + halfW - PAD, y + 144, 90, COLOR_WHITE);
    } else if (tester.calib.completed) {
        draw_text(scene, format("Drift: %d. Suggested deadzone: %s", tester.calib.maxNoise,
                                option(ConfigManager::DEADZONE_OPTIONS, tester.calib.suggestedIndex).c_str()),
                  fontValue, x + PAD, y + 88, halfW - 2 * PAD, COLOR_WHITE);
        draw_button(scene, BTN_CROSS, x + PAD + 18, y + 144, tester.testMode ? 90 : 255);
        draw_text(scene, tester.testMode ? "Leave the test mode to use it" : "Use and save this deadzone", fontCardDesc, x + PAD + 52, y + 144,
                  halfW - 100, tester.testMode ? COLOR_TEXT_DIM : COLOR_TEXT);
    } else {
        draw_button(scene, BTN_TRIANGLE, x + PAD + 18, y + 88, tester.testMode ? 90 : 255);
        draw_text(scene, tester.testMode ? "Not in test mode" : "Measure the sticks at rest for 3 seconds", fontCardDesc, x + PAD + 52, y + 88,
                  halfW - 100, tester.testMode ? COLOR_TEXT_DIM : COLOR_TEXT);
        draw_text(scene, "Finds the smallest deadzone that hides the drift.", fontCardDesc, x + PAD, y + 144, halfW - 2 * PAD, COLOR_TEXT_DIM);
    }

    if (tester.testMode) {
        const Hint hints[] = { { BTN_R3, BTN_NONE, "Hold to leave test mode", true } };
        draw_footer(scene, ICON_TESTER, footerTitle, "Test mode: only PS and Share still open the PS4 menus", COLOR_GREEN, hints, 1);
        return;
    }
    Hint hints[7] = { { BTN_L1, BTN_R1, "Tabs", false }, { BTN_R3, BTN_NONE, "Test mode", true } };
    int count = 2;
    if (!tester.calib.active) {
        hints[count++] = Hint{ BTN_ARROWS, BTN_NONE, "Player", false };
        hints[count++] = Hint{ BTN_SQUARE, BTN_NONE, "Vibration", true };
    }
    hints[count++] = Hint{ BTN_TRIANGLE, BTN_NONE, tester.calib.active ? "Restart" : "Drift", true };
    if (tester.calib.completed) hints[count++] = Hint{ BTN_CROSS, BTN_NONE, "Apply", true };
    hints[count++] = Hint{ BTN_OPTIONS, BTN_NONE, "Exit", false };
    draw_footer(scene, ICON_TESTER, footerTitle, "Live values from the PS4", COLOR_TEXT_DIM, hints, count);
}

// =============================================================================
// Controllers
// =============================================================================
static Color battery_color(int percent) {
    return percent <= 20 ? COLOR_RED : percent <= 50 ? COLOR_YELLOW : COLOR_GREEN;
}

static std::string battery_text(const PadStatus& pad) {
    if (pad.battery < 0) return "Battery unknown";
    return format(pad.charging ? "Battery %d%%, charging" : "Battery %d%%", pad.battery);
}

// The user chosen in the PS4 screen is not always known: the payload then says "User 2"
static std::string player_name(const PadStatus& pad) {
    if (pad.slot == 0) return "No player yet";
    std::string player = format("Player %d", pad.player);
    return pad.user.empty() || pad.user.compare(0, 5, "User ") == 0 || pad.user == player ? player : format("Player %d (%s)", pad.player, pad.user.c_str());
}

// The sticks of a generic controller can be changed too
static std::string buttons_changed(int changes, bool sticks) {
    if (changes == 0) return sticks ? "Default settings" : "Default buttons";
    return format(sticks ? (changes == 1 ? "%d change" : "%d changes") : changes == 1 ? "%d button changed" : "%d buttons changed", changes);
}

static std::string changes_text(int changes) {
    return changes == 0 ? std::string("Default") : changes == 1 ? std::string("1 changed") : format("%d changed", changes);
}

void UI::render_controllers(Scene2D* scene, const ControllersView& view) {
    draw_page_title(scene, "Controllers", "Choose a controller to change its buttons or settings.", CONTENT_W);

    const int listW = 860, cardH = 122, lineH = (CONTENT_H - 4 * cardH - 5 * GAP) / 2;
    for (int i = 0; i < 4; i++) {
        int x = CONTENT_X, y = CONTENT_Y + i * (cardH + GAP), tx = x + PAD + 92, right = x + listW - PAD;
        bool used = i < (int)view.cards.size(), selected = used && view.line == ControllersView::PADS && i == view.selected;
        draw_card(scene, x, y, listW, cardH, selected);
        draw_circle(scene, x + PAD + 32, y + cardH / 2, 32, used ? COLOR_BLUE : COLOR_WELL);
        if (!used) {
            draw_icon(scene, ICON_TESTER, x + PAD + 32, y + cardH / 2, COLOR_OFF);
            bool taken = i == 3 && view.status.kbm.slot > 0;    // four players at most
            draw_text(scene, taken ? "Not free" : "Free", fontCardTitle, tx, y + cardH / 2 - 15, 400, COLOR_TEXT_DIM);
            draw_text(scene, taken ? "The mouse and the keyboard use this place." : "Connect a controller by USB or by Bluetooth.", fontCardDesc, tx, y + cardH / 2 + 17, 700, COLOR_TEXT_DIM);
            continue;
        }
        const PadCard& card = view.cards[i];
        const PadStatus& pad = card.pad;
        if (pad.slot > 0) draw_text_centered(scene, format("P%d", pad.player), fontCardTitle, x + PAD + 32, y + cardH / 2, 60, COLOR_WHITE);
        else draw_icon(scene, ICON_TESTER, x + PAD + 32, y + cardH / 2, COLOR_WHITE);

        draw_text(scene, card.native ? "DualShock 4" : pad.name, fontCardTitle, tx, y + 28, 460, COLOR_WHITE);
        draw_text(scene, card.native ? std::string("PS4 controller") : player_name(pad), fontCardDesc, tx, y + 56, 460, selected ? COLOR_TEXT : COLOR_TEXT_DIM);
        if (!card.native) {
            const char* link = pad.bluetooth ? "Bluetooth" : "USB";
            draw_text_right(scene, link, fontValue, right, y + 28, 200, COLOR_TEXT);
            draw_icon(scene, pad.bluetooth ? ICON_BLUETOOTH : ICON_USB, right - scene->GetTextWidth(link, fontValue) - 28, y + 28, COLOR_BLUE_BRIGHT);
        }

        IconId icon = ICON_OK;
        Color color = COLOR_GREEN;
        const char* text = "Working";
        if (card.native && view.ds4.enabled) { text = "Your changes are on in games"; }
        else if (card.native) { icon = ICON_INFO; color = COLOR_TEXT_DIM; text = "Used by the PS4 without OneFamily"; }
        else if (pad.silent == 1) { icon = ICON_FAIL; color = COLOR_RED; text = "Connected, but it sends nothing"; }
        else if (pad.wait_cross) { icon = ICON_INFO; color = COLOR_YELLOW; text = "Hold Cross on a pad to start"; }
        else if (pad.waits_for_grip()) { icon = ICON_INFO; color = COLOR_YELLOW; text = "Choose how to hold it"; }
        else if (pad.silent == 2) { icon = ICON_INFO; color = COLOR_YELLOW; text = "Press a button to check it"; }
        else if (pad.slot == 0) { icon = ICON_INFO; color = COLOR_YELLOW; text = "Waiting for a free player"; }
        else if (pad.is_dualsense() && !pad.extended) { icon = ICON_INFO; color = COLOR_YELLOW; text = "Working in Safe mode"; }
        draw_icon(scene, icon, tx + 12, y + 94, color);
        draw_text(scene, text, fontValue, tx + 38, y + 94, 420, color);
        if (pad.battery >= 0) {
            draw_text_right(scene, battery_text(pad), fontCardDesc, right, y + 76, 260, COLOR_TEXT);
            draw_bar(scene, right - 220, y + 98, 220, 10, pad.battery, battery_color(pad.battery));
        } else if (card.changes > 0) {
            draw_text_right(scene, buttons_changed(card.changes, card.pad.is_generic()),
                            fontCardDesc, right, y + 94, 260, COLOR_BLUE_BRIGHT);
        }
    }

    const KbmStatus& kbm = view.status.kbm;
    const bool kbmOn = view.kbm.cfg.enabled != 0, kbmFound = kbm.keyboard || kbm.mouse;
    const char* found = kbm.keyboard && kbm.mouse ? "Mouse and keyboard connected" : kbm.keyboard ? "Only a keyboard connected" : kbm.mouse ? "Only a mouse connected" : "Not connected";
    {
        const bool sel = view.line == ControllersView::CONNECT_LINE;
        int x0 = CONTENT_X, y0 = CONTENT_Y + CONTENT_H - 2 * lineH - GAP, cy = y0 + lineH / 2;
        draw_card(scene, x0, y0, listW, lineH, sel);
        draw_circle(scene, x0 + PAD + 32, cy, 28, COLOR_WELL);
        draw_icon(scene, ICON_BLUETOOTH, x0 + PAD + 32, cy, COLOR_TEXT);
        draw_text(scene, "Connect by Bluetooth", fontCardTitle, x0 + PAD + 92, cy - 15, 460, COLOR_WHITE);
        draw_text(scene, "DualSense, Xbox, Switch Pro and Joy-Con", fontCardDesc, x0 + PAD + 92, cy + 16, 460, sel ? COLOR_TEXT : COLOR_TEXT_DIM);
    }
    {
        int x0 = CONTENT_X, y0 = CONTENT_Y + CONTENT_H - lineH, cy = y0 + lineH / 2;
        draw_card(scene, x0, y0, listW, lineH, view.line == ControllersView::KBM_LINE);
        draw_circle(scene, x0 + PAD + 32, cy, 28, kbm.slot > 0 ? COLOR_BLUE : COLOR_WELL);
        if (kbm.slot > 0) draw_text_centered(scene, format("P%d", kbm.player), fontCardTitle, x0 + PAD + 32, cy, 50, COLOR_WHITE);
        else draw_icon(scene, ICON_KEYBOARD, x0 + PAD + 32, cy, COLOR_TEXT);
        draw_text(scene, "Mouse and keyboard", fontCardTitle, x0 + PAD + 92, cy - 15, 460, COLOR_WHITE);
        draw_text(scene, found, fontCardDesc, x0 + PAD + 92, cy + 16, 460, view.line == ControllersView::KBM_LINE ? COLOR_TEXT : COLOR_TEXT_DIM);
        draw_text_right(scene, !kbmOn ? "Off" : kbm.paused ? "Paused" : kbm.slot > 0 ? "Working" : kbm.ready ? "Press a key" : kbm.failed ? "Not working" : kbmFound ? "Starting" : "On", fontValue, x0 + listW - PAD, cy, 200,
                        !kbmOn ? COLOR_TEXT_DIM : kbm.paused || (kbm.slot == 0 && !kbm.ready) ? COLOR_YELLOW : COLOR_GREEN);
    }

    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y;
    const PadCard* current = view.current();
    Hint hints[6] = { { BTN_L1, BTN_R1, "Tabs", false } };
    int hintCount = 1;
    hints[hintCount++] = Hint{ BTN_ARROWS, BTN_NONE, "Choose", true };

    if (view.line == ControllersView::CONNECT_LINE) {
        int h = 296;
        const HidStatus& st = view.status;
        static const char* const BRANDS[] = { "None", "Nintendo", "Nintendo", "Older Xbox One", "Xbox", "Nintendo and Xbox" };
        const bool brandOn = st.more_bluetooth == 1 && st.more_setting > 0 && st.more_setting <= 5;
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_BLUETOOTH, "Without a cable", x, y, w);
        draw_paragraph(scene, "Choose your controller: OneFamily prepares the PS4 for it and says what to do.", fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
        draw_button(scene, BTN_CROSS, x + PAD + 16, y + h - 52);
        draw_text(scene, "Connect one", fontValue, x + PAD + 52, y + h - 65, w - 2 * PAD - 52, COLOR_WHITE);
        draw_text(scene, "Only the first time", fontFooter, x + PAD + 52, y + h - 39, w - 2 * PAD - 52, COLOR_TEXT_DIM);
        y += h + GAP;
        h = CONTENT_Y + CONTENT_H - y;
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_INFO, "Ready to connect", x, y, w);
        struct { const char* label; const char* value; bool on; } ready[] = {
            { "DualSense", st.bluetooth_ready > 0 ? "Yes" : "No", st.bluetooth_ready > 0 },
            { "DualSense Edge", st.edge_state == 1 ? "Yes" : "No", st.edge_state == 1 },
            { "Other brands", brandOn ? BRANDS[st.more_setting] : BRANDS[0], brandOn }
        };
        for (int i = 0; i < 3; i++) {
            int lineY = y + 94 + i * 52;
            draw_text(scene, ready[i].label, fontCardDesc, x + PAD, lineY, 240, COLOR_TEXT_DIM);
            draw_text_right(scene, ready[i].value, fontValue, x + w - PAD, lineY, 240, ready[i].on ? COLOR_GREEN : COLOR_TEXT_DIM);
            if (i < 2) scene->DrawRectangle(x + PAD, lineY + 26, w - 2 * PAD, 1, COLOR_CARD_BORDER);
        }
        draw_paragraph(scene, st.bluetooth_both == 1 ? "This PS4 can use Nintendo and Xbox at the same time, next to a DualSense." :
                       st.bluetooth_both == 0 ? "A DualSense and one other brand can be used at the same time. The others work with a cable." :
                       "The other brands are used next to a DualSense. With a cable every controller works.",
                       fontCardDesc, x + PAD, y + 256, w - 2 * PAD, 30, COLOR_TEXT);
        hints[hintCount++] = Hint{ BTN_CROSS, BTN_NONE, "Open", true };
    } else if (view.line == ControllersView::KBM_LINE) {
        struct { const char* label; std::string value; Color color; } details[] = {
            { "Use as a controller", kbmOn ? "On" : "Off", kbmOn ? COLOR_GREEN : COLOR_TEXT_DIM },
            { "Player", kbm.slot > 0 ? format("%d", kbm.player) : std::string("None"), COLOR_WHITE },
            { "Keys", changes_text(view.kbm.changes()), view.kbm.changes() ? COLOR_BLUE_BRIGHT : COLOR_WHITE },
            { "Mouse speed", format("%d", view.kbm.cfg.speed), COLOR_WHITE }
        };
        int h = 104 + 4 * 52;
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_MOUSE, "Mouse and keyboard", x, y, w);
        for (int i = 0; i < 4; i++) {
            int lineY = y + 94 + i * 52;
            draw_text(scene, details[i].label, fontCardDesc, x + PAD, lineY, 250, COLOR_TEXT_DIM);
            draw_text_right(scene, details[i].value, fontValue, x + w - PAD, lineY, 220, details[i].color);
            if (i < 3) scene->DrawRectangle(x + PAD, lineY + 26, w - 2 * PAD, 1, COLOR_CARD_BORDER);
        }
        y += h + GAP;
        h = CONTENT_Y + CONTENT_H - y;
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
        draw_button(scene, BTN_CROSS, x + PAD + 16, y + 98);
        draw_text(scene, kbmOn ? "Open the settings" : "Open and turn it on", fontValue, x + PAD + 52, y + 85, w - 2 * PAD - 52, COLOR_WHITE);
        draw_text(scene, "Keys, mouse speed, try the aim", fontFooter, x + PAD + 52, y + 111, w - 2 * PAD - 52, COLOR_TEXT_DIM);
        draw_paragraph(scene, "Mouse and keyboard together are one player, as a DualShock 4, in games and in the PS4 menus.", fontCardDesc, x + PAD, y + 172, w - 2 * PAD, 30, COLOR_TEXT);
        draw_paragraph(scene, "By USB, also with one wireless receiver for both.", fontFooter, x + PAD, y + h - 64, w - 2 * PAD, 28, COLOR_YELLOW);
        hints[hintCount++] = Hint{ BTN_CROSS, BTN_NONE, "Open", true };
    } else if (!current) {
        draw_card(scene, x, y, w, CONTENT_H);
        draw_card_title(scene, ICON_INFO, "No controller", x, y, w);
        draw_paragraph(scene, health.state == HEALTH_RUNNING ? "The controllers that OneFamily uses are shown here as soon as you connect them." :
                       "OneFamily is not running, so it cannot use any controller. The Info page says what to do.",
                       fontCardDesc, x + PAD, y + 92, w - 2 * PAD, 30, COLOR_TEXT);
    } else if (current->native) {
        struct { const char* label; std::string value; Color color; } details[] = {
            { "Changes in games", view.ds4.enabled ? "On" : "Off", view.ds4.enabled ? COLOR_GREEN : COLOR_TEXT_DIM },
            { "Buttons, all users", changes_text(current->changes), current->changes ? COLOR_BLUE_BRIGHT : COLOR_WHITE },
            { "Users with own settings", format("%d", view.ds4.count - 1), COLOR_WHITE }
        };
        int h = 104 + 3 * 52;
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_INFO, "DualShock 4", x, y, w);
        for (int i = 0; i < 3; i++) {
            int lineY = y + 94 + i * 52;
            draw_text(scene, details[i].label, fontCardDesc, x + PAD, lineY, 250, COLOR_TEXT_DIM);
            draw_text_right(scene, details[i].value, fontValue, x + w - PAD, lineY, 220, details[i].color);
            if (i < 2) scene->DrawRectangle(x + PAD, lineY + 26, w - 2 * PAD, 1, COLOR_CARD_BORDER);
        }
        y += h + GAP;
        h = CONTENT_Y + CONTENT_H - y;
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
        draw_button(scene, BTN_CROSS, x + PAD + 16, y + 98);
        draw_text(scene, "Change buttons", fontValue, x + PAD + 52, y + 85, w - 2 * PAD - 52, COLOR_WHITE);
        draw_text(scene, "Move a button, or turn it off", fontFooter, x + PAD + 52, y + 111, w - 2 * PAD - 52, COLOR_TEXT_DIM);
        draw_button(scene, BTN_TRIANGLE, x + PAD + 16, y + 170);
        draw_text(scene, "DualShock 4 settings", fontValue, x + PAD + 52, y + 157, w - 2 * PAD - 52, COLOR_WHITE);
        draw_text(scene, "Deadzones and vibration", fontFooter, x + PAD + 52, y + 183, w - 2 * PAD - 52, COLOR_TEXT_DIM);
        draw_paragraph(scene, "Only for games. On the home screen and in the menus the controller stays as it is.",
                       fontFooter, x + PAD, y + h - 92, w - 2 * PAD, 28, COLOR_YELLOW);
        hints[hintCount++] = Hint{ BTN_CROSS, BTN_NONE, "Buttons", true };
        hints[hintCount++] = Hint{ BTN_TRIANGLE, BTN_NONE, "DualShock 4", true };
    } else {
        const PadStatus& pad = current->pad;
        bool settings = pad.is_dualsense() && pad.bluetooth;
        if (pad.waits_for_grip()) {
            render_grip_help(scene, x, y, w);
        } else if (pad.silent == 1 || (pad.silent == 2 && settings)) {
            render_silent_help(scene, x, y, w, pad.silent == 1);
        } else {
            struct { const char* label; std::string value; Color color; } details[] = {
                { "Connection", pad.bluetooth ? "Bluetooth" : "USB", COLOR_WHITE },
                { "Controller ID", format("%04X:%04X", pad.vid, pad.pid), COLOR_WHITE },
                { "Vibration", pad.vibration ? (pad.is_generic() ? "If it has motors" : "Available") : "Not available", pad.vibration ? COLOR_GREEN : COLOR_TEXT_DIM },
                { "Motion", pad.motion ? "Available" : "Not available", pad.motion ? COLOR_GREEN : COLOR_TEXT_DIM },
                { "Buttons", changes_text(current->changes), current->changes ? COLOR_BLUE_BRIGHT : COLOR_WHITE },
                { "Mode", pad.extended ? "Extended" : "Safe", pad.extended ? COLOR_GREEN : COLOR_YELLOW }
            };
            int count = settings ? 6 : 5, h = 104 + count * 52;
            draw_card(scene, x, y, w, h);
            draw_card_title(scene, ICON_INFO, pad.name, x, y, w);
            for (int i = 0; i < count; i++) {
                int lineY = y + 94 + i * 52;
                draw_text(scene, details[i].label, fontCardDesc, x + PAD, lineY, 220, COLOR_TEXT_DIM);
                draw_text_right(scene, details[i].value, fontValue, x + w - PAD, lineY, 260, details[i].color);
                if (i < count - 1) scene->DrawRectangle(x + PAD, lineY + 26, w - 2 * PAD, 1, COLOR_CARD_BORDER);
            }
            y += h + GAP;
            h = CONTENT_Y + CONTENT_H - y;
            draw_card(scene, x, y, w, h);
            draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
            struct { ButtonId button; const char* title; const char* desc; bool shown; } actions[] = {
                { BTN_CROSS, "Change buttons", "Choose what every button does", true },
                { BTN_SQUARE, "Find controller", "It vibrates for a moment", pad.vibration && pad.slot > 0 },
                { BTN_TRIANGLE, "DualSense settings", "Lights, triggers, Bluetooth mode", settings }
            };
            int lineY = y + 98;
            for (int i = 0; i < 3; i++) {
                if (!actions[i].shown) continue;
                draw_button(scene, actions[i].button, x + PAD + 16, lineY);
                draw_text(scene, actions[i].title, fontValue, x + PAD + 52, lineY - 13, w - 2 * PAD - 52, COLOR_WHITE);
                draw_text(scene, actions[i].desc, fontFooter, x + PAD + 52, lineY + 13, w - 2 * PAD - 52, COLOR_TEXT_DIM);
                lineY += 72;
            }
        }
        if (!pad.waits_for_grip()) hints[hintCount++] = Hint{ BTN_CROSS, BTN_NONE, "Buttons", true };
        if (pad.vibration && pad.slot > 0 && pad.silent != 1) hints[hintCount++] = Hint{ BTN_SQUARE, BTN_NONE, "Find", false };
        if (settings) hints[hintCount++] = Hint{ BTN_TRIANGLE, BTN_NONE, "DualSense", true };
    }
    hints[hintCount++] = Hint{ BTN_OPTIONS, BTN_NONE, "Exit", false };

    size_t count = view.cards.size();
    draw_footer(scene, ICON_TESTER, count == 0 ? std::string("No controller connected") : format(count == 1 ? "%d controller connected" : "%d controllers connected", (int)count), "Up to 4 at the same time", COLOR_TEXT_DIM, hints, hintCount);
}

// A Joy-Con has no virtual pad until two buttons tell how it is held
void UI::render_grip_help(Scene2D* scene, int x, int y, int w) {
    draw_card(scene, x, y, w, CONTENT_H);
    draw_card_title(scene, ICON_INFO, "How do you hold it?", x, y, w);
    draw_paragraph(scene, "As on the Nintendo Switch, two buttons choose it:", fontCardDesc, x + PAD, y + 92, w - 2 * PAD, 30, COLOR_TEXT);
    static const char* const HOW[2][2] = { { "L + R", "Left and right Joy-Con together, as one controller." }, { "SL + SR", "One Joy-Con sideways, for one player." } };
    for (int i = 0; i < 2; i++) {
        int cy = y + 200 + i * 128;
        draw_panel(scene, x + PAD, cy - 26, 124, 52, 12, COLOR_SELECTED, COLOR_BLUE, 2);
        draw_text_centered(scene, HOW[i][0], fontValue, x + PAD + 62, cy, 120, COLOR_WHITE);
        draw_paragraph(scene, HOW[i][1], fontCardDesc, x + PAD + 144, cy - 14, w - 2 * PAD - 144, 30, COLOR_TEXT);
    }
    draw_paragraph(scene, "The PS4 asks who uses the controller only after this choice.", fontFooter, x + PAD, y + CONTENT_H - 70, w - 2 * PAD, 28, COLOR_TEXT_DIM);
}

// Issues #120, #125: the link is up, but the DualSense stops after two reports
// In Safe mode it may also just wait for a button: certain = false
void UI::render_silent_help(Scene2D* scene, int x, int y, int w, bool certain) {
    draw_card(scene, x, y, w, CONTENT_H);
    draw_card_title(scene, certain ? ICON_FAIL : ICON_INFO, certain ? "It sends nothing" : "No buttons yet", x, y, w);
    draw_paragraph(scene, certain ? "The PS4 and the DualSense are connected, but no buttons arrive." :
                   "Press a button on the DualSense. If nothing changes here:", fontCardDesc, x + PAD, y + 92, w - 2 * PAD, 30, COLOR_TEXT);
    static const char* const steps[3] = {
        "Hold PS on the DualSense for 10 seconds, until its light turns off.",
        "Do not touch it for 6 minutes.",
        "Press PS once."
    };
    for (int i = 0; i < 3; i++) {
        int cy = y + 214 + i * 104;
        draw_circle(scene, x + PAD + 20, cy, 20, COLOR_SELECTED);
        draw_text_centered(scene, format("%d", i + 1), fontValue, x + PAD + 20, cy, 30, COLOR_WHITE);
        draw_paragraph(scene, steps[i], fontCardDesc, x + PAD + 60, cy - 14, w - 2 * PAD - 60, 30, COLOR_TEXT);
    }
    draw_paragraph(scene, "Known problem, not solved yet. Your settings are not the cause.", fontFooter, x + PAD, y + CONTENT_H - 70,
                   w - 2 * PAD, 28, COLOR_YELLOW);
}

void UI::render_buttons(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData, int leaveFrames) {
    const ButtonProfile& profile = view.profile;
    bool testMode = view.testMode;
    draw_page_title(scene, "Buttons", view.pad.type == "ds4" ? "For the original PS4 controllers, only in games." : "For every controller of this model.", CONTENT_W - TEST_CARD_W - PAD);
    draw_test_mode(scene, testMode, leaveFrames, "Press R3 to try the buttons");

    int cy = CONTENT_Y + 26, changes = profile.changes();
    draw_card(scene, CONTENT_X, CONTENT_Y, CONTENT_W, 52);
    draw_icon(scene, view.pad.type == "ds4" ? ICON_TESTER : view.pad.bluetooth ? ICON_BLUETOOTH : ICON_USB, CONTENT_X + PAD + 16, cy, COLOR_BLUE_BRIGHT);
    draw_text(scene, view.pad.name + "   \xE2\x80\xA2   " + tr(view.pad.type == "ds4" ? view.ds4_user_name() : player_name(view.pad)), fontValue, CONTENT_X + PAD + 48, cy, 900, COLOR_WHITE);
    draw_text_right(scene, buttons_changed(changes, view.pad.is_generic()),
                    fontCardDesc, CONTENT_X + CONTENT_W - PAD, cy, 360, changes ? COLOR_BLUE_BRIGHT : COLOR_TEXT_DIM);

    static const ButtonId rowButtons[ACT_COUNT] = {
        BTN_CROSS, BTN_CIRCLE, BTN_SQUARE, BTN_TRIANGLE, BTN_L1, BTN_R1, BTN_L2, BTN_R2, BTN_SHARE, BTN_OPTIONS,
        BTN_PS, BTN_TOUCHPAD, BTN_L3, BTN_R3
    };
    const int extras = profile.extra_count(), sticks = profile.stick_count(), extraRows = sticks ? 1 : (extras + 2) / 3, headH = extraRows ? 40 : 0;
    const int rows = ACT_COUNT / 2, colW = (CONTENT_W - GAP) / 2, rowGap = extraRows ? 8 : 10, valueW = 260;
    const int gridY = CONTENT_Y + 52 + GAP;
    const int rowH = (CONTENT_Y + CONTENT_H - gridY - headH - (rows + extraRows - 1) * rowGap) / (rows + extraRows);
    for (int i = 0; i < ACT_COUNT; i++) {
        int x = CONTENT_X + (i / rows) * (colW + GAP), y = gridY + (i % rows) * (rowH + rowGap);
        bool selected = !testMode && view.row == i;
        if (view.pad.type == "ds4" && (i == ACT_PS || i == ACT_SHARE)) {   // the PS4 keeps these two, games never see them
            draw_card(scene, x, y, colW, rowH, false);
            draw_button(scene, rowButtons[i], x + PAD + 41, y + rowH / 2, 90);
            draw_text(scene, ButtonProfile::ACTIONS[i].display_name, fontCardTitle, x + PAD + 104, y + rowH / 2, 240, COLOR_OFF);
            draw_text_right(scene, "Used by the PS4", fontCardDesc, x + colW - PAD, y + rowH / 2, valueW, COLOR_TEXT_DIM);
            continue;
        }
        if (testMode && (padData.buttons & ButtonProfile::ACTIONS[i].ds4_bit)) {
            draw_panel(scene, x, y, colW, rowH, 14, COLOR_GREEN_CARD, COLOR_GREEN, 2);
        } else {
            draw_card(scene, x, y, colW, rowH, selected);
        }
        draw_button(scene, rowButtons[i], x + PAD + 41, y + rowH / 2);
        draw_text(scene, ButtonProfile::ACTIONS[i].display_name, fontCardTitle, x + PAD + 104, y + rowH / 2, 240, COLOR_WHITE);

        SettingRow value = { ICON_REMAP, "", "", profile.value(i), true, true, NULL, -1, true };
        int vx = x + colW - PAD - valueW, vy = y + (rowH - 48) / 2;
        draw_stepper(scene, vx, vy, valueW, 48, value, selected);
        if (profile.is_changed(i)) draw_circle(scene, vx - 20, vy + 24, 6, COLOR_BLUE_BRIGHT);
    }

    // Buttons that a DualShock 4 does not have: here the row is the button, and the value what it does
    const int extraY = gridY + rows * (rowH + rowGap), extraW = (CONTENT_W - 2 * GAP) / 3, actionW = 232;
    if (extras) {
        draw_text(scene, extras == 1 ? "Extra button" : "Extra buttons", fontCardTitle, CONTENT_X + 4, extraY + headH / 2 - 4, 200, COLOR_WHITE);
        draw_text_right(scene, "They do this in addition to the buttons above.", fontCardDesc, CONTENT_X + CONTENT_W - 4, extraY + headH / 2 - 4, 700, COLOR_TEXT_DIM);
    }
    for (int i = 0; i < extras; i++) {
        int x = CONTENT_X + (i % 3) * (extraW + GAP), y = extraY + headH + (i / 3) * (rowH + rowGap);
        bool selected = !testMode && view.row == ACT_COUNT + i;
        draw_card(scene, x, y, extraW, rowH, selected);
        draw_text(scene, profile.extra_name(i), fontCardTitle, x + PAD, y + rowH / 2, 140, COLOR_WHITE);
        SettingRow value = { ICON_REMAP, "", "", profile.extra_value(i), true, true, NULL, -1, true };
        int vx = x + extraW - 12 - actionW, vy = y + (rowH - 48) / 2;
        draw_stepper(scene, vx, vy, actionW, 48, value, selected);
        if (profile.extra_changed(i)) draw_circle(scene, vx - 16, vy + 24, 6, COLOR_BLUE_BRIGHT);
    }

    // Generic controllers: the sticks can be on other axes, or the other way round
    if (sticks) {
        draw_text(scene, "Sticks", fontCardTitle, CONTENT_X + 4, extraY + headH / 2 - 4, 200, COLOR_WHITE);
        draw_text_right(scene, "For a stick that moves the wrong way.", fontCardDesc, CONTENT_X + CONTENT_W - 4, extraY + headH / 2 - 4, 700, COLOR_TEXT_DIM);
    }
    for (int i = 0; i < sticks; i++) {
        int x = CONTENT_X + i * (colW + GAP), y = extraY + headH;
        bool selected = !testMode && view.row == ACT_COUNT + i;
        draw_card(scene, x, y, colW, rowH, selected);
        draw_icon(scene, ICON_DEADZONE, x + PAD + 41, y + rowH / 2, COLOR_BLUE_BRIGHT);
        draw_text(scene, i ? "Right Stick" : "Left Stick", fontCardTitle, x + PAD + 104, y + rowH / 2, 240, COLOR_WHITE);
        SettingRow value = { ICON_REMAP, "", "", profile.stick_changed(i) ? "Changed" : "Default", false, false, NULL, -1 };
        int vx = x + colW - PAD - valueW, vy = y + (rowH - 48) / 2;
        draw_stepper(scene, vx, vy, valueW, 48, value, false);
        if (profile.stick_changed(i)) draw_circle(scene, vx - 20, vy + 24, 6, COLOR_BLUE_BRIGHT);
    }

    if (testMode) {
        const Hint hints[] = { { BTN_R3, BTN_NONE, "Hold to leave test mode", true } };
        draw_footer(scene, ICON_REMAP, "Test mode", "Press the buttons of the controller to see what they do", COLOR_GREEN, hints, 1);
        return;
    }
    const Hint hints[] = {
        { BTN_CROSS, BTN_NONE, "Assign", true }, { BTN_ARROWS, BTN_NONE, "Change", false }, { BTN_SQUARE, BTN_NONE, "Defaults", false },
        { BTN_TRIANGLE, BTN_NONE, "Undo", false }, { BTN_CIRCLE, BTN_NONE, profile.edited() ? "Save and go back" : "Back", true }
    };
    if (sticks && view.row >= ACT_COUNT) {
        const Hint stick[] = { { BTN_CROSS, BTN_NONE, "Set the stick", true }, { BTN_SQUARE, BTN_NONE, "Defaults", false },
            { BTN_TRIANGLE, BTN_NONE, "Undo", false }, { BTN_CIRCLE, BTN_NONE, profile.edited() ? "Save and go back" : "Back", true } };
        draw_footer(scene, ICON_DEADZONE, "Press Cross to set it", "Then push the stick two times", COLOR_TEXT_DIM, stick, 4);
        return;
    }
    bool extra = view.row >= ACT_COUNT;
    draw_footer(scene, ICON_REMAP, extra ? "Left and right to choose" : "Press Cross to assign", extra ? "Or Cross, then the button to copy" : "Then press the button you want", COLOR_TEXT_DIM, hints, 5);
}

void UI::render_dialog(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData) {
    // Darken the page. Blending every pixel would be too slow for 60 frames per second
    uint32_t* px = scene->GetActiveFrameBuffer();
    if (px) for (int i = 0; i < 1920 * 1080; i++) px[i] = 0x80000000 | ((px[i] >> 2) & 0x003F3F3F);
    int w = 820, h = 400, cx = 960, x = cx - w / 2, y = 540 - h / 2;
    int percent = view.dialogFrames * 100 / view.dialogTotal, seconds = (view.dialogFrames + 59) / 60;
    if (view.dialog == ControllersView::STICK || view.dialog == ControllersView::KEEP_STICK) {
        const bool keep = view.dialog == ControllersView::KEEP_STICK;
        const bool left = view.row == ACT_COUNT;
        h = keep ? 560 : 520; y = 540 - h / 2;
        draw_panel(scene, x, y, w, h, 18, COLOR_CARD, COLOR_BLUE_BRIGHT, 2);
        draw_text_centered(scene, keep ? (left ? "Try the left stick" : "Try the right stick") : view.stickStep ? "Now push it to the right" : left ? "Push the left stick up" : "Push the right stick up", fontTitle, cx, y + 60, w - 60, COLOR_WHITE);
        draw_text_centered(scene, keep ? std::string("The dot must follow your finger.") : format("Step %d of 2. All the way, then let it go.", view.stickStep + 1), fontCardDesc, cx, y + 106, w - 60, COLOR_TEXT);
        const int sy = y + 242, r = 100;
        int px = cx, py = sy;
        if (keep) {
            px += ((left ? padData.leftStick.x : padData.rightStick.x) - 128) * (r - 14) / 128;
            py += ((left ? padData.leftStick.y : padData.rightStick.y) - 128) * (r - 14) / 128;
        }
        else if (view.stickStep) px += r - 14;
        else py -= r - 14;
        draw_circle(scene, cx, sy, r, COLOR_WELL);
        draw_ring(scene, cx, sy, r, 2, COLOR_BLUE_BRIGHT);
        scene->DrawRectangle(cx - r + 8, sy, 2 * r - 16, 1, COLOR_OFF);
        scene->DrawRectangle(cx, sy - r + 8, 1, 2 * r - 16, COLOR_OFF);
        if (!keep) {        // the way to go, as a trail of dots
            for (int i = 1; i < 4; i++) draw_circle(scene, cx + (px - cx) * i / 5, sy + (py - sy) * i / 5, 5 + i, COLOR_BLUE);
        }
        draw_circle(scene, px, py, 16, COLOR_WHITE);
        draw_circle(scene, px, py, 12, COLOR_BLUE);
        draw_bar(scene, x + 120, y + 380, w - 240, 10, percent, COLOR_BLUE_BRIGHT);
        draw_text_centered(scene, format(keep ? (seconds == 1 ? "Old setting in %d second" : "Old setting in %d seconds") :
                                  seconds == 1 ? "Closes in %d second, nothing changes" : "Closes in %d seconds, nothing changes", seconds), fontFooter, cx, y + 418, w - 80, COLOR_TEXT_DIM);
        if (keep) {
            draw_button(scene, BTN_CROSS, cx - 160, y + 492);
            draw_text(scene, "Keep", fontValue, cx - 132, y + 492, 100, COLOR_WHITE);
            draw_button(scene, BTN_CIRCLE, cx + 40, y + 492);
            draw_text(scene, "Old setting", fontValue, cx + 68, y + 492, 160, COLOR_WHITE);
        } else {
            draw_text_centered(scene, format("Use the controller of Player %d. It does not control the app now.", view.pad.player), fontCardDesc, cx, y + 470, w - 60, COLOR_TEXT);
        }
        return;
    }
    draw_panel(scene, x, y, w, h, 18, COLOR_CARD, COLOR_BLUE_BRIGHT, 2);
    if (view.dialog == ControllersView::ASSIGN && view.page == ControllersView::KEYS) {
        char now[24];
        of_kbm_key_text(view.kbm.cfg.key[view.kbm.row], 1, now);
        draw_icon(scene, ICON_KEYBOARD, cx, y + 66, COLOR_BLUE_BRIGHT);
        draw_text_centered(scene, format("Press the key for %s", tr(OF_KBM_ACTIONS[view.kbm.row].title)), fontTitle, cx, y + 128, w - 60, COLOR_WHITE);
        draw_text_centered(scene, "A key, a mouse button or the wheel. It does not control the app.", fontCardDesc, cx, y + 186, w - 60, COLOR_TEXT);
        draw_bar(scene, x + 120, y + 226, w - 240, 10, percent, COLOR_BLUE_BRIGHT);
        draw_text_centered(scene, format(seconds == 1 ? "Closes in %d second, nothing changes" : "Closes in %d seconds, nothing changes", seconds),
                           fontFooter, cx, y + 262, w - 80, COLOR_TEXT_DIM);
        draw_text_centered(scene, format("Now: %s", tr(now)), fontValue, cx, y + 306, w - 80, COLOR_TEXT);
        draw_button(scene, BTN_CIRCLE, cx - 110, y + 356);
        draw_text(scene, "Cancel, on a controller", fontFooter, cx - 82, y + 356, 260, COLOR_TEXT_DIM);
        return;
    }
    if (view.dialog == ControllersView::TURN_ON && view.page == ControllersView::KBM) {
        draw_icon(scene, ICON_KEYBOARD, cx, y + 66, COLOR_BLUE_BRIGHT);
        draw_text_centered(scene, "Turn on mouse and keyboard?", fontTitle, cx, y + 128, w - 80, COLOR_WHITE);
        draw_text_centered(scene, "They become a controller, and the PS4 cannot use them to type.", fontCardDesc, cx, y + 182, w - 60, COLOR_TEXT);
        draw_text_centered(scene, "To type again: turn this off, then plug them in again.", fontCardDesc, cx, y + 212, w - 60, COLOR_TEXT);
        draw_text_centered(scene, "Leave it off for games with their own mouse support.", fontCardDesc, cx, y + 256, w - 60, COLOR_YELLOW);
        draw_button(scene, BTN_CROSS, cx - 160, y + 334);
        draw_text(scene, "Turn on", fontValue, cx - 132, y + 334, 120, COLOR_WHITE);
        draw_button(scene, BTN_CIRCLE, cx + 40, y + 334);
        draw_text(scene, "Not now", fontValue, cx + 68, y + 334, 160, COLOR_WHITE);
        return;
    }
    if (view.dialog == ControllersView::ASSIGN) {
        draw_icon(scene, ICON_REMAP, cx, y + 66, COLOR_BLUE_BRIGHT);
        bool extra = view.row >= ACT_COUNT;
        draw_text_centered(scene, extra ? format("Which button should %s copy?", view.profile.extra_name(view.row - ACT_COUNT).c_str()) :
                           format("Press the button for %s", tr(ButtonProfile::ACTIONS[view.row].display_name)), fontTitle, cx, y + 128, w - 60, COLOR_WHITE);
        draw_text_centered(scene, view.pad.type == "ds4" ? std::string("Only this press is read, it does not control the app.") :
                           format("Use the controller of Player %d. Only this press is read, it does not control the app.", view.pad.player),
                           fontCardDesc, cx, y + 186, w - 60, COLOR_TEXT);
        draw_bar(scene, x + 120, y + 240, w - 240, 10, percent, COLOR_BLUE_BRIGHT);
        draw_text_centered(scene, format(seconds == 1 ? "Closes in %d second, nothing changes" : "Closes in %d seconds, nothing changes", seconds),
                           fontFooter, cx, y + 280, w - 80, COLOR_TEXT_DIM);
        draw_text_centered(scene, format("Now: %s", (extra ? view.profile.extra_value(view.row - ACT_COUNT) : view.profile.value(view.row)).c_str()), fontValue, cx, y + 338, w - 80, COLOR_TEXT);
        return;
    }
    if (view.dialog == ControllersView::TURN_ON) {
        draw_icon(scene, ICON_TESTER, cx, y + 66, COLOR_BLUE_BRIGHT);
        draw_text_centered(scene, "Turn on the changes in games?", fontTitle, cx, y + 128, w - 80, COLOR_WHITE);
        draw_text_centered(scene, "OneFamily adds a small GoldHEN plugin that starts with every game.", fontCardDesc, cx, y + 182, w - 60, COLOR_TEXT);
        draw_text_centered(scene, "Restart the game that is open now to use it.", fontCardDesc, cx, y + 212, w - 60, COLOR_TEXT);
        draw_text_centered(scene, "If a game does not start any more, turn it off here.", fontCardDesc, cx, y + 256, w - 60, COLOR_YELLOW);
        draw_button(scene, BTN_CROSS, cx - 160, y + 334);
        draw_text(scene, "Turn on", fontValue, cx - 132, y + 334, 120, COLOR_WHITE);
        draw_button(scene, BTN_CIRCLE, cx + 40, y + 334);
        draw_text(scene, "Not now", fontValue, cx + 68, y + 334, 160, COLOR_WHITE);
        return;
    }
    draw_icon(scene, ICON_REMAP, cx, y + 66, COLOR_BLUE_BRIGHT);
    draw_text_centered(scene, "Keep the new buttons?", fontTitle, cx, y + 128, w - 80, COLOR_WHITE);
    draw_text_centered(scene, "They are already active. Without an answer the old ones come back,", fontCardDesc, cx, y + 178, w - 60, COLOR_TEXT);
    draw_text_centered(scene, "so a wrong choice cannot lock you out.", fontCardDesc, cx, y + 206, w - 60, COLOR_TEXT);
    draw_bar(scene, x + 120, y + 246, w - 240, 10, percent, COLOR_BLUE_BRIGHT);
    draw_text_centered(scene, format(seconds == 1 ? "Old buttons in %d second" : "Old buttons in %d seconds", seconds), fontFooter, cx, y + 284, w - 80, COLOR_TEXT_DIM);
    draw_button(scene, BTN_CROSS, cx - 160, y + 344);
    draw_text(scene, "Keep", fontValue, cx - 132, y + 344, 100, COLOR_WHITE);
    draw_button(scene, BTN_CIRCLE, cx + 40, y + 344);
    draw_text(scene, "Old buttons", fontValue, cx + 68, y + 344, 160, COLOR_WHITE);
}

void UI::render_dualshock(Scene2D* scene, const ControllersView& view) {
    draw_page_title(scene, "DualShock 4", "For the original PS4 controllers, only in games.", CONTENT_W);
    const OfDs4Settings& s = view.ds4_settings();
    const bool own = view.ds4_own() != NULL;
    ButtonProfile buttons;
    buttons.load(s);
    struct Pct { static std::string text(int v) { return v ? format("%d%%", v) : std::string("As in the game"); } };
    #define PERCENT(v) Pct::text(v), v > 0, v < 50, NULL, -1
    const SettingRow rows[] = {
        { ICON_TESTER, "Changes in Games", "Restart the game after you change this.", view.ds4.enabled ? "On" : "Off", true, true, NULL, -1 },
        { ICON_PLAYERS, "User", view.ds4User == 0 ? "Every PS4 user without own settings." : own ? "This user has own settings." : "Same as All users until a change.",
          view.ds4_user_name(), view.ds4User > 0, view.ds4User + 1 < (int)view.ds4Users.size(), NULL, -1 },
        { ICON_REMAP, "Buttons", "Move them, or turn off a broken one.", changes_text(buttons.changes()), false, true, NULL, -1 },
        { ICON_DEADZONE, "Left Stick Deadzone", "Raise it if the left stick drifts.", PERCENT(s.left) },
        { ICON_DEADZONE, "Right Stick Deadzone", "Raise it if the right stick drifts.", PERCENT(s.right) },
        { ICON_TRIGGER, "L2 Deadzone", "Ignores the first part of the trigger.", PERCENT(s.l2) },
        { ICON_TRIGGER, "R2 Deadzone", "Raise it if R2 is pressed by itself.", PERCENT(s.r2) },
        { ICON_VIBRATION, "Vibration Strength", "Less vibration also saves battery.", s.vibration == 0 ? "Off" : s.vibration < 50 ? "Weak" : s.vibration < 100 ? "Medium" : "Full", s.vibration > 0, s.vibration < 100, NULL, -1 }
    };
    const int listW = 860;
    #undef PERCENT
    draw_rows(scene, rows, sizeof(rows) / sizeof(rows[0]), view.ds4Card, CONTENT_X, listW, 84, 330);

    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y, h = 330;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_INFO, "Where it works", x, y, w);
    struct { bool yes; const char* title; const char* desc; } where[] = {
        { true, "Games", "All the settings of this page" },
        { false, "Home screen and menus", "The PS4 reads the controller there" },
        { false, "Other controllers", "They have their own settings" }
    };
    for (int i = 0; i < 3; i++) {
        int cy = y + 104 + i * 80;
        draw_icon(scene, where[i].yes ? ICON_OK : ICON_FAIL, x + PAD + 16, cy, where[i].yes ? COLOR_GREEN : COLOR_OFF);
        draw_text(scene, where[i].title, fontValue, x + PAD + 48, cy - 14, w - 2 * PAD - 48, COLOR_WHITE);
        draw_text(scene, where[i].desc, fontFooter, x + PAD + 48, cy + 14, w - 2 * PAD - 48, COLOR_TEXT_DIM);
    }
    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    if (view.ds4Conflict) {
        draw_panel(scene, x, y, w, h, 14, COLOR_YELLOW_CARD, COLOR_YELLOW, 2);
        draw_card_title(scene, ICON_INFO, "Another plugin is on", x, y, w);
        draw_paragraph(scene, "gamepad_helper changes the same buttons. Use only one of the two.", fontCardDesc, x + PAD, y + 92, w - 2 * PAD, 30, COLOR_TEXT);
        draw_paragraph(scene, "Remove its line from /data/GoldHEN/plugins.ini, or turn the changes off here.", fontCardDesc, x + PAD, y + 196, w - 2 * PAD, 30, COLOR_TEXT);
    } else {
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, view.ds4.enabled ? ICON_OK : ICON_INFO, view.ds4.enabled ? "On" : "Off", x, y, w);
        draw_paragraph(scene, view.ds4.enabled ? "New games use these settings. Restart a game that is already open." :
                       "Games read the controller directly. Turn it on to use your settings.", fontCardDesc, x + PAD, y + 92, w - 2 * PAD, 30, COLOR_TEXT);
        draw_paragraph(scene, "Plugins must be on in the GoldHEN settings. If a game does not start, turn this off.", fontFooter, x + PAD, y + h - 120, w - 2 * PAD, 28, COLOR_YELLOW);
    }
    Hint hints[4] = { { BTN_ARROWS, BTN_NONE, "Change", true } };
    int count = 1;
    if (view.ds4Card == 2) hints[count++] = Hint{ BTN_CROSS, BTN_NONE, "Open", true };
    if (own) hints[count++] = Hint{ BTN_SQUARE, BTN_NONE, "Same as All users", false };
    hints[count++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, ICON_TESTER, view.ds4.enabled ? "On in games" : "Off", "Settings follow the PS4 user, not the controller", view.ds4.enabled ? COLOR_GREEN : COLOR_TEXT_DIM, hints, count);
}

// =============================================================================
// Mouse and keyboard
// =============================================================================
void UI::render_kbm(Scene2D* scene, const ControllersView& view, int leaveFrames) {
    const KbmView& k = view.kbm;
    const OfKbmConfig& c = k.cfg;
    const KbmStatus& status = view.status.kbm;
    static const char* const SMOOTHING[4] = { "Off", "Low", "Medium", "High" };
    draw_page_title(scene, "Mouse and keyboard", "Together they are one DualShock 4, in games and in menus.", CONTENT_W - TEST_CARD_W - PAD);
    draw_test_mode(scene, view.testMode, leaveFrames, "Press R3 to try the aim");

    const SettingRow rows[] = {
        { ICON_KEYBOARD, "Use as a Controller", "The PS4 stops using them to type.", c.enabled ? "On" : "Off", true, true, NULL, -1 },
        { ICON_REMAP, "Keys", "What every key and mouse button does.", changes_text(k.changes()), false, true, NULL, -1 },
        { ICON_MOUSE, "Mouse Speed", "How far the camera turns.", format("%d", c.speed), c.speed > 1, c.speed < 20, NULL, c.speed * 5 },
        { ICON_TARGET, "Speed While Aiming", "Used while L2 is pressed.", format("%d%%", c.aim), c.aim > 25, c.aim < 100, NULL, c.aim },
        { ICON_SWAP, "Up and Down", "Which way the mouse moves the camera.", c.invert ? "Inverted" : "Normal", true, true, NULL, -1 },
        { ICON_DEADZONE, "Deadzone of the Game", "Raise it if slow movements do nothing.", format("%d%%", c.deadzone), c.deadzone > 0, c.deadzone < 40, NULL, -1 },
        { ICON_EFFECT, "Smoothing", "Softer, but later. Low suits 30 fps.", SMOOTHING[c.smoothing & 3], c.smoothing > 0, c.smoothing < 3, NULL, -1 },
        { ICON_TRIGGER, "Aim Key (L2)", "Hold it, or press it once.", c.aim_toggle ? "Press once" : "Hold", true, true, NULL, -1 }
    };
    const int listW = 860;
    draw_rows(scene, rows, sizeof(rows) / sizeof(rows[0]), view.testMode ? -1 : k.card, CONTENT_X, listW, 84, 330);

    // Try the aim: 60 degrees wide
    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y, h = 454;
    if (view.testMode) draw_panel(scene, x, y, w, h, 14, COLOR_CARD, COLOR_GREEN, 2);
    else draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_TARGET, "Try the aim", x, y, w);
    if (view.testMode || k.hits > 0) draw_text_right(scene, format(k.hits == 1 ? "%d hit" : "%d hits", k.hits), fontValue, x + w - PAD, y + 36, 120, COLOR_GREEN);
    const int vx = x + PAD, vy = y + 72, vw = w - 2 * PAD, vh = 296, mx = vx + vw / 2, my = vy + vh / 2;
    const float scale = vw / 60.0f;
    scene->DrawRectangle(vx, vy, vw, vh, Color{ 8, 14, 26 });
    for (int d = (int)floorf((k.yaw - 30) / 10) * 10; d <= k.yaw + 30; d += 10) {
        int gx = mx + (int)((d - k.yaw) * scale);
        if (gx >= vx && gx < vx + vw) scene->DrawRectangle(gx, vy, 1, vh, COLOR_CARD_BORDER);
    }
    for (int d = -60; d <= 60; d += 10) {
        int gy = my + (int)((d - k.pitch) * scale);
        if (gy >= vy && gy < vy + vh) scene->DrawRectangle(vx, gy, vw, d == 0 ? 3 : 1, d == 0 ? COLOR_OFF : COLOR_CARD_BORDER);
    }
    int tx = mx + (int)((k.targetYaw - k.yaw) * scale), ty = my + (int)((k.targetPitch - k.pitch) * scale);
    bool visible = tx > vx + 20 && tx < vx + vw - 20 && ty > vy + 20 && ty < vy + vh - 20;
    if (visible) {
        draw_circle(scene, tx, ty, 17, COLOR_BLUE);
        draw_circle(scene, tx, ty, 9, COLOR_WHITE);
    } else if (view.testMode) { // it is outside the picture: show where
        draw_circle(scene, tx < vx + 20 ? vx + 12 : tx > vx + vw - 20 ? vx + vw - 12 : tx, ty < vy + 20 ? vy + 12 : ty > vy + vh - 20 ? vy + vh - 12 : ty, 7, COLOR_BLUE_BRIGHT);
    }
    Color cross = k.hitFrames > 0 ? COLOR_GREEN : k.firing ? COLOR_YELLOW : COLOR_WHITE;
    scene->DrawRectangle(mx - 16, my - 1, 11, 3, cross); scene->DrawRectangle(mx + 6, my - 1, 11, 3, cross);
    scene->DrawRectangle(mx - 1, my - 16, 3, 11, cross); scene->DrawRectangle(mx - 1, my + 6, 3, 11, cross);
    draw_text(scene, view.testMode ? "Aim at the blue circle and press the key of R2." : "Set the speed until this feels right.", fontFooter, x + PAD, y + h - 58, w - 2 * PAD, COLOR_TEXT);
    draw_text(scene, "Every game turns at its own speed.", fontFooter, x + PAD, y + h - 30, w - 2 * PAD, COLOR_TEXT_DIM);

    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    draw_card(scene, x, y, w, h);
    bool any = status.keyboard || status.mouse;
    std::string title = !c.enabled ? std::string("Off") : status.paused ? std::string("Paused") : status.slot > 0 ? format("On, Player %d", status.player) :
                        status.ready ? std::string("Ready") : status.failed ? std::string("Not working") : any ? std::string("Starting") : std::string("Waiting");
    draw_card_title(scene, c.enabled && (status.slot > 0 || status.ready) && !status.paused ? ICON_OK : ICON_INFO, title, x, y, w);
    char pause[24], drive[24];
    of_kbm_key_text(c.key[KBM_PAUSE], 1, pause);
    of_kbm_key_text(c.key[KBM_DRIVE], 1, drive);
    std::string text = !c.enabled ? (any ? "They are connected, but the PS4 uses them. Turn this on to play with them." : "Connect a mouse and a keyboard by USB, then turn this on.") :
                       status.paused ? (c.key[KBM_PAUSE] ? format("Nothing they do reaches the game. Press %s to go on.", tr(pause)) : std::string("Nothing they do reaches the game.")) :
                       status.slot == 0 ? (status.ready ? "Press a key or click to join. The PS4 asks who uses this controller." :
                                           status.failed ? "The PS4 does not release them. Unplug them, then plug them in again." :
                                           any ? "This takes a few seconds." : "Connect a mouse and a keyboard by USB.") :
                       status.driving ? (c.key[KBM_DRIVE] ? format("Driving mode: forward is R2, back is L2. %s leaves it.", tr(drive)) : std::string("Driving mode: forward is R2, back is L2.")) :
                       !status.mouse ? "Only the keyboard is connected." : !status.keyboard ? "Only the mouse is connected." :
                       c.key[KBM_PAUSE] ? format("%s pauses them at any time.", tr(pause)) : std::string("Mouse and keyboard work.");
    draw_paragraph(scene, text, fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
    draw_paragraph(scene, c.enabled ? "To type on the PS4 again: turn this off, then plug them in again." : "Leave it off for games with their own mouse support.",
                   fontFooter, x + PAD, y + h - 92, w - 2 * PAD, 28, COLOR_YELLOW);

    if (view.testMode) {
        const Hint hints[] = { { BTN_R3, BTN_NONE, "Hold to leave test mode", true } };
        draw_footer(scene, ICON_MOUSE, "Test mode", "Mouse, keyboard and controllers do not control the app", COLOR_GREEN, hints, 1);
        return;
    }
    Hint hints[3] = { { BTN_ARROWS, BTN_NONE, "Change", true } };
    int count = 1;
    if (k.card == 1) hints[count++] = Hint{ BTN_CROSS, BTN_NONE, "Open", true };
    hints[count++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, ICON_KEYBOARD, "Changes are saved at once", "You do not need to restart the game", COLOR_TEXT_DIM, hints, count);
}

void UI::render_keys(Scene2D* scene, const ControllersView& view, const OrbisPadData& padData, int leaveFrames) {
    const KbmView& k = view.kbm;
    const KbmStatus& status = view.status.kbm;
    draw_page_title(scene, "Keys", "One key or mouse button for every action.", CONTENT_W - TEST_CARD_W - PAD);
    draw_test_mode(scene, view.testMode, leaveFrames, "Press R3 to try the keys");

    int cy = CONTENT_Y + 26, changes = k.changes();
    draw_card(scene, CONTENT_X, CONTENT_Y, CONTENT_W, 52);
    draw_icon(scene, ICON_KEYBOARD, CONTENT_X + PAD + 16, cy, COLOR_BLUE_BRIGHT);
    draw_text(scene, tr(std::string("Mouse and keyboard")) + "   \xE2\x80\xA2   " + tr(status.slot > 0 ? format("Player %d", status.player) : !k.cfg.enabled ? std::string("Off") : status.ready ? std::string("Ready") : std::string("Not connected")),
              fontValue, CONTENT_X + PAD + 48, cy, 900, COLOR_WHITE);
    draw_text_right(scene, changes == 0 ? std::string("Default keys") : format(changes == 1 ? "%d key changed" : "%d keys changed", changes),
                    fontCardDesc, CONTENT_X + CONTENT_W - PAD, cy, 360, changes ? COLOR_BLUE_BRIGHT : COLOR_TEXT_DIM);

    static const ButtonId ICONS[KBM_ACTIONS] = {
        BTN_NONE, BTN_NONE, BTN_NONE, BTN_NONE, BTN_NONE, BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT,
        BTN_CROSS, BTN_CIRCLE, BTN_SQUARE, BTN_TRIANGLE, BTN_L1, BTN_R1, BTN_L2, BTN_R2, BTN_L3,
        BTN_R3, BTN_OPTIONS, BTN_TOUCHPAD, BTN_SHARE, BTN_PS, BTN_NONE, BTN_NONE
    };
    const int rows = 9, colW = (CONTENT_W - 2 * GAP) / 3, rowGap = 8, gridY = CONTENT_Y + 52 + GAP, valueW = 176;
    const int rowH = (CONTENT_Y + CONTENT_H - gridY - (rows - 1) * rowGap) / rows;
    int lx = (int)padData.leftStick.x - 128, ly = (int)padData.leftStick.y - 128;
    for (int i = 0; i < KBM_ACTIONS; i++) {
        int x = CONTENT_X + (i / rows) * (colW + GAP), y = gridY + (i % rows) * (rowH + rowGap), my = y + rowH / 2;
        bool selected = !view.testMode && k.row == i;
        bool pressed = view.testMode && ((padData.buttons & OF_KBM_ACTIONS[i].bit) || (i == KBM_FORWARD && ly < -40) || (i == KBM_BACK && ly > 40) ||
                       (i == KBM_LEFT && lx < -40) || (i == KBM_RIGHT && lx > 40) || (i == KBM_DRIVE && status.driving) || (i == KBM_PAUSE && status.paused));
        if (pressed) draw_panel(scene, x, y, colW, rowH, 14, COLOR_GREEN_CARD, COLOR_GREEN, 2);
        else draw_card(scene, x, y, colW, rowH, selected);
        int textX = x + PAD;
        if (ICONS[i] != BTN_NONE) {
            draw_button(scene, ICONS[i], x + PAD + 33, my);
            textX += 84;
        }
        int vx = x + colW - 14 - valueW;
        draw_text(scene, OF_KBM_ACTIONS[i].title, fontCardTitle, textX, my, vx - textX - 20, COLOR_WHITE);
        char key[24];
        of_kbm_key_text(k.cfg.key[i], 1, key);
        draw_panel(scene, vx, my - 21, valueW, 42, 10, selected ? Color{ 10, 28, 58 } : COLOR_WELL, COLOR_BLUE, selected ? 1 : 0);
        draw_text_centered(scene, key, fontValue, vx + valueW / 2, my, valueW - 16, k.cfg.key[i] ? selected ? COLOR_WHITE : COLOR_TEXT : COLOR_TEXT_DIM);
        if (k.cfg.key[i] != OF_KBM_ACTIONS[i].key) draw_circle(scene, vx - 12, my, 5, COLOR_BLUE_BRIGHT);
    }
    // The free place of the grid
    int fx = CONTENT_X + 2 * (colW + GAP), fy = gridY + 7 * (rowH + rowGap);
    draw_icon(scene, ICON_MOUSE, fx + PAD + 16, fy + 40, COLOR_BLUE_BRIGHT);
    draw_paragraph(scene, "The mouse moves the right stick. Side buttons and the wheel can be used too.", fontFooter, fx + PAD + 48, fy + 26, colW - 2 * PAD - 48, 28, COLOR_TEXT_DIM);

    if (view.testMode) {
        const Hint hints[] = { { BTN_R3, BTN_NONE, "Hold to leave test mode", true } };
        draw_footer(scene, ICON_KEYBOARD, "Test mode", "Press the keys to see what they do", COLOR_GREEN, hints, 1);
        return;
    }
    const Hint hints[] = {
        { BTN_CROSS, BTN_NONE, "Assign", true }, { BTN_ARROWS, BTN_NONE, "Choose", false }, { BTN_TRIANGLE, BTN_NONE, "No key", false },
        { BTN_SQUARE, BTN_NONE, "Defaults", false }, { BTN_CIRCLE, BTN_NONE, "Back", true }
    };
    draw_footer(scene, ICON_REMAP, "Press Cross to assign", "Then press the key you want", COLOR_TEXT_DIM, hints, 5);
}

// =============================================================================
// DualSense settings
// =============================================================================
void UI::render_dualsense(Scene2D* scene, const AppConfig& cfg, int selectedCard, const HidStatus& status) {
    draw_page_title(scene, "DualSense", "Changes are saved and sent to the controller at once.", CONTENT_W);

    static const Color samples[6] = {
        Color{ 0, 112, 209 }, Color{ 255, 40, 40 }, Color{ 40, 220, 40 }, Color{ 160, 40, 255 }, Color{ 0, 230, 255 }, Color{ 245, 245, 245 }
    };
    int color = cfg.ds_lightbar_color, vibration = cfg.ds_vibration;
    const SettingRow rows[] = {
        { ICON_LIGHTBAR, "Lightbar Mode", "What the lightbar shows while you play.", STEPS(DS_LIGHTBAR_OPTIONS, cfg.ds_lightbar_mode) },
        { ICON_COLOR, "Lightbar Color", "Used when the mode is Static Color.", option(ConfigManager::DS_COLOR_OPTIONS, color),
          color > 0, color < (int)ConfigManager::DS_COLOR_OPTIONS.size() - 1, color >= 0 && color < 6 ? &samples[color] : NULL, -1 },
        { ICON_BRIGHTNESS, "LED Brightness", "Lightbar and player lights.", STEPS(DS_BRIGHTNESS_OPTIONS, cfg.ds_brightness) },
        { ICON_VIBRATION, "Vibration Strength", cfg.rumble_index == 1 ? "Vibration is off in Settings." : cfg.ds_bt_mode == 0 ? "Needs Extended mode." : "Lower it if it is too strong.",
          vibration == 0 ? "Off" : vibration < 50 ? "Weak" : vibration < 75 ? "Medium" : vibration < 100 ? "Strong" : "Full", vibration > 0, vibration < 100, NULL, vibration },
        { ICON_EFFECT, "Adaptive Triggers", "Resistance or vibration of the triggers.", STEPS(DS_TRIGGER_OPTIONS, cfg.ds_trigger_mode) },
        { ICON_TARGET, "Trigger Effect Target", "Which triggers use the effect.", STEPS(DS_TRIGGER_TARGET_OPTIONS, cfg.ds_trigger_target) },
        { ICON_PLAYERS, "Player Lights", "White lights below the touchpad.", STEPS(DS_PLAYER_LEDS_OPTIONS, cfg.ds_player_leds) },
        { ICON_DUALSENSE, "Game Audio", status.fw_bcd && status.fw_bcd < 0x0900 ? "Needs firmware 9.00 or later." :
          status.audio_state == 2 ? "Not available on this firmware yet." : status.audio_state == 3 || status.audio_state == 4 ? "Off after a problem, see Diagnostics." :
          status.fw_bcd == 0 || status.fw_bcd == 0x0900 || status.audio_state == 5 ? "Controller sounds of games." : "Not tried on this firmware yet.",
          TOGGLE(DS_GAME_AUDIO_OPTIONS, cfg.ds_game_audio) },
        { ICON_SPEAKER, "Speaker Volume", cfg.ds_game_audio ? "Volume of Game Audio." : "Used when Game Audio is on.",
          cfg.ds_speaker_volume <= 0 ? std::string("Muted") : format("%d%%", cfg.ds_speaker_volume),
          cfg.ds_speaker_volume > 0, cfg.ds_speaker_volume < 100, NULL, cfg.ds_speaker_volume },
        { ICON_MUTE, "Mute Button", "Other actions are in Buttons.", TOGGLE(DS_MUTE_OPTIONS, cfg.ds_mute_action) },
        { ICON_BLUETOOTH, "Bluetooth Mode", cfg.ds_bt_mode == 1 ? "With vibration, motion and triggers." : "Buttons and sticks only.",
          STEPS(DS_BT_MODE_OPTIONS, cfg.ds_bt_mode) }
    };
    const int listW = 860;
    draw_rows(scene, rows, sizeof(rows) / sizeof(rows[0]), selectedCard, CONTENT_X, listW, 62, 316);

    // Connected controllers
    std::vector<PadStatus> devices;
    for (size_t i = 0; i < status.pads.size(); i++) {
        if (status.pads[i].is_dualsense() && status.pads[i].bluetooth) devices.push_back(status.pads[i]);
    }
    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y;
    const int devH = 174;
    for (size_t i = 0; i < devices.size() && i < 4; i++, y += devH + GAP) {
        const PadStatus& dev = devices[i];
        draw_card(scene, x, y, w, devH);
        draw_circle(scene, x + PAD + 22, y + 46, 22, COLOR_BLUE);
        draw_text_centered(scene, format("P%d", dev.player), fontValue, x + PAD + 22, y + 46, 40, COLOR_WHITE);
        draw_text(scene, player_name(dev), fontCardTitle, x + PAD + 60, y + 34, w - 2 * PAD - 60, COLOR_WHITE);
        draw_text(scene, dev.extended ? "Extended mode" : "Safe mode", fontCardDesc, x + PAD + 60, y + 62, w - 2 * PAD - 60,
                  dev.extended ? COLOR_GREEN : COLOR_YELLOW);
        draw_bar(scene, x + PAD, y + 96, w - 2 * PAD, 14, dev.battery < 0 ? 0 : dev.battery, battery_color(dev.battery));
        draw_text(scene, battery_text(dev), fontValue, x + PAD, y + 138, w - 2 * PAD, dev.battery < 0 ? COLOR_TEXT_DIM : COLOR_WHITE);
    }

    // Details, useful in bug reports
    if (devices.size() == 1) {
        bool ext = devices[0].extended;
        std::string firmware = status.fw_bcd ? format("%X.%02X", (status.fw_bcd >> 8) & 0xFF, status.fw_bcd & 0xFF) : std::string();
        const char* reason = ext ? "" :
            status.extended_state == 3 || (status.extended_state < 0 && status.fw_bcd && status.fw_bcd < 0x0900) ? "Extended mode is not available on this firmware." :
            status.extended_state == 4 ? "Off: the PS4 stopped after the last try of Extended mode." :
            status.extended_state == 2 ? "Off: no buttons arrived with Extended mode on this PS4." :
            devices[0].extended_refused ? "The PS4 does not accept Extended mode for this controller." :
            "Extended mode is off, or the controller is still connecting.";
        struct { const char* label; std::string value; Color color; } details[] = {
            { "Bluetooth reports", ext ? "0x31, 78 bytes" : "0x01, 10 bytes", COLOR_WHITE },
            { "Vibration", ext ? "Available" : "Not available", ext ? COLOR_GREEN : COLOR_YELLOW },
            { "Motion and touchpad", ext ? "Available" : "Not available", ext ? COLOR_GREEN : COLOR_YELLOW },
            { "Adaptive triggers", ext ? "Available" : "Not available", ext ? COLOR_GREEN : COLOR_YELLOW },
            { "Controller ID", format("%04X:%04X", devices[0].vid, devices[0].pid), COLOR_WHITE },
            { "PS4 firmware", firmware, COLOR_WHITE }
        };
        int h = CONTENT_Y + CONTENT_H - y;
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_INFO, "Connection details", x, y, w);
        for (size_t i = 0; i < sizeof(details) / sizeof(details[0]); i++) {
            if (details[i].value.empty()) continue;
            int lineY = y + 94 + (int)i * 52;
            draw_text(scene, details[i].label, fontCardDesc, x + PAD, lineY, 250, COLOR_TEXT_DIM);
            draw_text_right(scene, details[i].value, fontValue, x + w - PAD, lineY, 220, details[i].color);
            scene->DrawRectangle(x + PAD, lineY + 26, w - 2 * PAD, 1, COLOR_CARD_BORDER);
        }
        draw_paragraph(scene, reason, fontFooter, x + PAD, y + h - 92, w - 2 * PAD, 28, COLOR_YELLOW);
    }

    Hint hints[3] = { { BTN_ARROWS, BTN_NONE, "Change", true } };
    int count = 1;
    if (selectedCard == 3 && vibration > 0 && cfg.rumble_index == 0 && cfg.ds_bt_mode == 1) hints[count++] = Hint{ BTN_SQUARE, BTN_NONE, "Try", true };
    if (selectedCard == 8) hints[count++] = Hint{ BTN_SQUARE, BTN_NONE, "Mute", true };
    hints[count++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, ICON_DUALSENSE, devices.size() > 1 ? format("%d DualSense connected", (int)devices.size()) : std::string("DualSense connected"),
                "The settings apply to every DualSense", COLOR_TEXT_DIM, hints, count);
}

// =============================================================================
// Diagnostics
// =============================================================================
void UI::render_diagnostics(Scene2D* scene, const DiagnosticsView& view) {
    draw_page_title(scene, "Diagnostics", "What works, what does not, and a file for your bug report.", CONTENT_W);
    static const IconId icons[DiagnosticsView::CHECKS] = { ICON_REFRESH, ICON_SETTINGS, ICON_LAYOUT, ICON_BLUETOOTH, ICON_TESTER, ICON_EFFECT, ICON_BELL };
    const int listW = 860, rowH = 98;
    int count = (int)view.items.size(), problems = 0;
    if (count < 2 || count > DiagnosticsView::CHECKS || view.row < 0 || view.row >= count) return;
    for (int i = 0; i < count; i++) {
        const DiagItem& it = view.items[i];
        bool sel = i == view.row;
        int y = CONTENT_Y + i * (CONTENT_H - rowH) / (count - 1), cy = y + rowH / 2;
        Color color = it.state == DIAG_OK ? COLOR_GREEN : it.state == DIAG_NOTE ? COLOR_YELLOW : it.state == DIAG_BAD ? COLOR_RED : COLOR_TEXT_DIM;
        if (it.state == DIAG_BAD || it.state == DIAG_NOTE) problems++;
        draw_card(scene, CONTENT_X, y, listW, rowH, sel);
        draw_icon(scene, icons[i], CONTENT_X + PAD + 16, cy, sel ? COLOR_WHITE : COLOR_BLUE_BRIGHT);
        draw_text(scene, it.title, fontCardTitle, CONTENT_X + PAD + 56, cy, 300, COLOR_WHITE);
        IconId mark = it.state == DIAG_OK ? ICON_OK : it.state == DIAG_BAD ? ICON_FAIL : ICON_INFO;
        draw_icon(scene, mark, CONTENT_X + listW - PAD - 16, cy, color);
        draw_text_right(scene, it.value, fontValue, CONTENT_X + listW - PAD - 48, cy, 420, it.state == DIAG_OFF ? COLOR_TEXT_DIM : COLOR_WHITE);
    }

    // The selected check
    const DiagItem& it = view.items[view.row];
    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y, h = 430;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, icons[view.row], it.title, x, y, w);
    draw_paragraph(scene, it.found, fontCardDesc, x + PAD, y + 92, w - 2 * PAD, 30, COLOR_TEXT);
    if (!it.todo.empty()) {
        scene->DrawRectangle(x + PAD, y + 236, w - 2 * PAD, 1, COLOR_CARD_BORDER);
        draw_text(scene, "What to do", fontValue, x + PAD, y + 268, w - 2 * PAD, COLOR_YELLOW);
        draw_paragraph(scene, it.todo, fontCardDesc, x + PAD, y + 306, w - 2 * PAD, 30, COLOR_TEXT);
    }

    // The report
    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    if (view.reportKb) {
        draw_panel(scene, x, y, w, h, 14, COLOR_GREEN_CARD, COLOR_GREEN, 2);
        draw_card_title(scene, ICON_OK, format("Report ready, %d KB", view.reportKb), x, y, w);
        draw_text(scene, view.reportPath, fontValue, x + PAD, y + 88, w - 2 * PAD, COLOR_WHITE);
        draw_paragraph(scene, "Copy it to your PC by FTP and attach it to an issue on github.com/ChiricoG/OneFamily.", fontCardDesc, x + PAD, y + 128, w - 2 * PAD, 30, COLOR_TEXT);
        draw_paragraph(scene, "Add your GoldHEN version: the app cannot read it.", fontFooter, x + PAD, y + 226, w - 2 * PAD, 28, COLOR_YELLOW);
    } else {
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_DOWNLOAD, "Report for a bug", x, y, w);
        draw_paragraph(scene, "One file with these checks, your settings, the buttons you changed and the logs.", fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
        draw_paragraph(scene, "PS4 user names and Bluetooth addresses are hidden.", fontFooter, x + PAD, y + 166, w - 2 * PAD, 28, COLOR_TEXT_DIM);
        draw_button(scene, BTN_CROSS, x + PAD + 16, y + h - 44);
        draw_text(scene, "Create the report", fontValue, x + PAD + 48, y + h - 44, w - 2 * PAD - 48, COLOR_WHITE);
    }
    const Hint hints[] = {
        { BTN_L1, BTN_R1, "Tabs", false }, { BTN_ARROWS, BTN_NONE, "Choose", true }, { BTN_CROSS, BTN_NONE, "Report", true },
        { BTN_TRIANGLE, BTN_NONE, "Log", true }, { BTN_SQUARE, BTN_NONE, "Check again", false }, { BTN_OPTIONS, BTN_NONE, "Exit", false }
    };
    draw_footer(scene, problems ? ICON_INFO : ICON_OK, problems ? format(problems == 1 ? "%d thing to look at" : "%d things to look at", problems) : std::string("No problems found"),
                problems ? "Choose it to see what to do" : "OneFamily works as it should", problems ? COLOR_YELLOW : COLOR_GREEN, hints, 6);
}

// Why a connection stopped: BLE_ERROR_* in daemon/include/ble_search.h
static const char ASK_FOR_REPORT[] = "If it happens again, create a report with Square and open an issue on github.com/ChiricoG/OneFamily.";

static std::string link_problem(int error, bool alone) {
    if (alone) return "Nintendo and Xbox at the same time do not work on this PS4. Try again: only Xbox is used, and your Nintendo controllers need a cable.";
    static const char* const TEXTS[] = {
        "It stopped.",
        "OneFamily could not get this PS4 ready. If the PS4 stopped before, turn More Bluetooth Controllers off and on in Settings.",
        "The Bluetooth of the PS4 was busy. Close the Bluetooth page of the PS4 settings, wait a moment and try again.",
        "The controller did not answer. Hold the small button until the Xbox logo blinks fast, keep it near and try again.",
        "The pairing did not work. Make the controller blink fast and try again.",
        "This PS4 did not accept the model.",
        "Too many controllers. Turn one off, or remove old ones in the PS4: Settings > Devices > Bluetooth Devices.",
        "It is connected, but no button arrived.",
        "The connection ended. Make the controller blink fast and try again.",
        "It was stopped."
    };
    return error == LinkView::NO_PAYLOAD ? "OneFamily did not answer. Open Diagnostics and press Square to check it." :
           TEXTS[error > 0 && error < (int)(sizeof(TEXTS) / sizeof(TEXTS[0])) ? error : 0];
}

void UI::render_link(Scene2D* scene, const LinkView& v) {
    const bool done = v.step == LinkView::DONE, failed = v.error != 0;
    draw_page_title(scene, "Connect a Controller", format("%s by Bluetooth", tr(v.name.c_str())), CONTENT_W);
    static const struct { const char *title, *before, *during, *after, *failed; } STEPS[LinkView::STEPS] = {
        { "Connection", "The PS4 and the controller are paired", "Waiting for the controller", "Paired, and the PS4 accepts the model", "Not connected" },
        { "Saved", "To connect again without pairing", "Saving", "The PS4 remembers it", "The PS4 did not save it" },
        { "Buttons", "The first button arrives", "Press a button on the controller", "Buttons, sticks and triggers arrive", "No button arrived" }
    };
    const int listW = 860, rows = LinkView::STEPS, rowH = (CONTENT_H - (rows - 1) * GAP) / rows;
    for (int i = 0; i < rows; i++) {
        int y = CONTENT_Y + i * (rowH + GAP), cy = y + rowH / 2, tx = CONTENT_X + PAD + 88, right = CONTENT_X + listW - PAD;
        const bool now = i + 1 == v.step, past = i + 1 < v.step, bad = now && failed, warn = past && i == 1 && v.unsaved;
        draw_card(scene, CONTENT_X, y, listW, rowH, now && !failed);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, now && !bad ? COLOR_BLUE : COLOR_WELL);
        if (bad || past) draw_icon(scene, bad ? ICON_FAIL : warn ? ICON_INFO : ICON_OK, CONTENT_X + PAD + 32, cy, bad ? COLOR_RED : warn ? COLOR_YELLOW : COLOR_GREEN);
        else draw_text_centered(scene, format("%d", i + 1), fontValue, CONTENT_X + PAD + 32, cy, 40, now ? COLOR_WHITE : COLOR_OFF);
        draw_text(scene, STEPS[i].title, fontCardTitle, tx, cy - 20, 500, now || past ? COLOR_WHITE : COLOR_TEXT_DIM);
        draw_text(scene, bad || warn ? STEPS[i].failed : past ? STEPS[i].after : now ? STEPS[i].during : STEPS[i].before, fontCardDesc, tx, cy + 18, 560,
                  bad ? COLOR_RED : warn ? COLOR_YELLOW : past ? COLOR_GREEN : now ? COLOR_TEXT : COLOR_TEXT_DIM);
        if (now && !failed && v.seconds > 0) draw_text_right(scene, format("%d s", v.seconds), fontCardTitle, right, cy, 120, COLOR_BLUE_BRIGHT);
    }
    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y, h = 400;
    draw_card(scene, x, y, w, h);
    draw_circle(scene, x + w / 2, y + 128, 64, done ? COLOR_BLUE : COLOR_WELL);
    draw_icon(scene, ICON_TESTER, x + w / 2, y + 128, done ? COLOR_WHITE : COLOR_TEXT_DIM);
    draw_text_centered(scene, v.name, fontCardTitle, x + w / 2, y + 238, w - 2 * PAD, COLOR_WHITE);
    draw_text_centered(scene, done ? (v.player ? format("Player %d", v.player) : std::string("Connected")) : std::string(failed ? "Not connected" : "Keep it near the PS4"),
                       fontCardDesc, x + w / 2, y + 280, w - 2 * PAD, done ? COLOR_GREEN : COLOR_TEXT_DIM);
    draw_text_centered(scene, done ? "Try it in the Input Tester" : v.step > 1 && !failed ? "" : "Its logo must blink fast", fontCardDesc, x + w / 2, y + 334, w - 2 * PAD, COLOR_TEXT);
    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    draw_panel(scene, x, y, w, h, 14, done ? COLOR_GREEN_CARD : failed ? COLOR_RED_CARD : COLOR_CARD, done ? COLOR_GREEN : failed ? COLOR_RED : COLOR_CARD_BORDER, 2);
    draw_card_title(scene, done ? ICON_OK : failed ? ICON_FAIL : ICON_BLUETOOTH, done ? "It works" : failed ? format("Stopped at step %d", v.step) : std::string("Connecting"), x, y, w);
    draw_paragraph(scene, done ? (v.unsaved ? "You can go back and play. The PS4 did not save it: after you turn it off, connect it again from here." :
                                   "You can go back and play. Next time, press the Xbox button to turn it on.") :
        failed ? sentences(link_problem(v.error, v.alone), v.needs_report() ? ASK_FOR_REPORT : "") :
        std::string("Do not turn it off. This takes up to 30 seconds."), fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
    if (v.runs()) draw_bar(scene, x + PAD, y + h - 60, w - 2 * PAD, 12, (v.step - 1) * 100 / LinkView::STEPS, COLOR_BLUE_BRIGHT);
    Hint hints[3]; int n = 0;
    if (failed) hints[n++] = Hint{ BTN_CROSS, BTN_NONE, "Try again", true };
    if (v.needs_report()) hints[n++] = Hint{ BTN_SQUARE, BTN_NONE, "Report", true };
    hints[n++] = Hint{ BTN_CIRCLE, BTN_NONE, done ? "Done" : failed ? "Back" : "Cancel", true };
    draw_footer(scene, ICON_BLUETOOTH, done ? "Connected" : failed ? "Not connected" : "Connecting", "Bluetooth", COLOR_TEXT_DIM, hints, n);
}

// Which controller do you want to connect? The brand that the PS4 has to accept is not a question for the user
void UI::render_choose(Scene2D* scene, const SearchView& v) {
    draw_page_title(scene, "Connect by Bluetooth", "Which controller do you want to connect?", CONTENT_W);
    static const char IN_SETTINGS[] = "OneFamily prepares the PS4, then you pair it in the PS4 settings.";
    static const struct { const char *name, *note, *how; } KINDS[SearchView::KINDS] = {
        { "DualSense", "PS5 controller", "You pair it with its cable, or in the PS4 settings." },
        { "DualSense Edge", "PS5 controller with back buttons", IN_SETTINGS },
        { "Xbox", "Series X|S, Xbox One and Elite 2", "OneFamily searches for it and connects it. You do everything here." },
        { "Switch Pro and Joy-Con", "Nintendo Switch controllers", IN_SETTINGS },
        { "Older Xbox One S", "With its first software, and some 8BitDo and GameSir", IN_SETTINGS }
    };
    const bool cannot = v.page == SearchView::CANNOT, brand = v.kind >= SearchView::XBOX, replaces = !v.otherBrand.empty(), adds = !v.addsTo.empty();
    const int listW = 860, rows = SearchView::KINDS, rowH = (CONTENT_H - (rows - 1) * GAP) / rows;
    for (int i = 0; i < rows; i++) {
        int y = CONTENT_Y + i * (rowH + GAP), cy = y + rowH / 2, tx = CONTENT_X + PAD + 88;
        const bool sel = i == v.kind;
        draw_card(scene, CONTENT_X, y, listW, rowH, sel);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, sel ? COLOR_BLUE : COLOR_WELL);
        draw_icon(scene, i < SearchView::XBOX ? ICON_DUALSENSE : ICON_TESTER, CONTENT_X + PAD + 32, cy, sel ? COLOR_WHITE : COLOR_TEXT);
        draw_text(scene, KINDS[i].name, fontCardTitle, tx, cy - 20, 500, COLOR_WHITE);
        draw_text(scene, KINDS[i].note, fontCardDesc, tx, cy + 18, 540, sel ? COLOR_TEXT : COLOR_TEXT_DIM);
        if (v.used[i]) draw_text_right(scene, "Turned on", fontValue, CONTENT_X + listW - PAD, cy, 190, COLOR_GREEN);
    }
    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y, h = 400;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_BLUETOOTH, KINDS[v.kind].name, x, y, w);
    draw_paragraph(scene, KINDS[v.kind].how, fontCardDesc, x + PAD, y + 92, w - 2 * PAD, 30, COLOR_TEXT);
    scene->DrawRectangle(x + PAD, y + 206, w - 2 * PAD, 1, COLOR_CARD_BORDER);
    draw_text(scene, "At the same time", fontValue, x + PAD, y + 238, w - 2 * PAD, COLOR_WHITE);
    draw_paragraph(scene, !brand ? std::string("It works next to every other controller.") :
        adds ? format("It works next to a DualSense, to your %s controllers and to the ones by USB.", tr(v.addsTo.c_str())) :
        std::string("It works next to a DualSense and to the controllers by USB."), fontCardDesc, x + PAD, y + 274, w - 2 * PAD, 30, COLOR_TEXT);
    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    draw_panel(scene, x, y, w, h, 14, cannot ? COLOR_RED_CARD : COLOR_CARD, cannot ? COLOR_RED : replaces ? COLOR_YELLOW : COLOR_CARD_BORDER, 2);
    draw_card_title(scene, cannot ? ICON_FAIL : ICON_INFO, cannot ? std::string(tr(v.title.c_str())) : replaces ? format("It replaces %s", tr(v.otherBrand.c_str())) :
                    adds ? format("Together with %s", tr(v.addsTo.c_str())) : std::string("Only the first time"), x, y, w);
    draw_paragraph(scene, cannot ? v.text :
        replaces ? format("The PS4 has room for one more brand. Your %s controllers stop working by Bluetooth until you choose them here again. You do not pair them again.", tr(v.otherBrand.c_str())) :
        adds ? std::string("This is new. If the PS4 stops, turn it on again. After the second time OneFamily leaves it off, and one brand at a time still works.") :
        std::string("After that, turn the controller on: the PS4 connects it by itself while OneFamily is running."), fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
    if (!cannot && v.kind != SearchView::DUALSENSE) draw_paragraph(scene, "Save and close your game first.", fontValue, x + PAD, y + h - 60, w - 2 * PAD, 28, COLOR_YELLOW);
    Hint hints[3]; int n = 0;
    hints[n++] = Hint{ BTN_ARROWS, BTN_NONE, "Choose", true };
    if (!cannot) hints[n++] = Hint{ BTN_CROSS, BTN_NONE, replaces ? "Replace and continue" : "Continue", true };
    hints[n++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, ICON_BLUETOOTH, "Connect by Bluetooth", "Choose your controller", COLOR_TEXT_DIM, hints, n);
}

static std::string guide_problem(const GuideView& g) {
    if (g.together) return "Nintendo and Xbox at the same time do not work on this PS4. With Cross only this controller is used, and the others need a cable.";
    return g.error == GuideView::MISSING ? "This PS4 does not have what this controller needs for Bluetooth. Nothing was changed. Use a cable." :
           g.error == GuideView::CRASHED ? "It is off, because the PS4 stopped after the last try. To try again, turn its setting off and on in Settings." :
           g.error == GuideView::FAILED ? "It could not be turned on. Restart the PS4 and try again." :
           g.error == GuideView::NO_BLUETOOTH ? "OneFamily cannot use the Bluetooth of this PS4. Open Diagnostics: it says why." :
           "OneFamily did not answer. Open Diagnostics and press Square to check it.";
}

// Pairing in the PS4 settings: the steps follow what the payload sees
void UI::render_guide(Scene2D* scene, const SearchView& v) {
    const GuideView& g = v.guide;
    const bool done = g.step == GuideView::DONE, failed = g.error != GuideView::NO_ERROR, sony = v.kind < SearchView::XBOX;
    static const char CHOOSE_IT[] = "Choose the controller there, then come back here.", OPEN_IT[] = "Press PS and open Settings > Devices > Bluetooth Devices.";
    static const struct { const char *name, *hold; } KINDS[SearchView::KINDS] = {
        { "DualSense", "Hold Create and PS until the light blinks fast." },
        { "DualSense Edge", "Hold Create and PS until the light blinks fast." },
        { "Xbox", "" },
        { "Switch Pro and Joy-Con", "Hold the small sync button until the lights move." },
        { "Older Xbox One S", "Hold the small button at the top until the Xbox logo blinks fast." }
    };
    draw_page_title(scene, "Connect a Controller", format("%s by Bluetooth", tr(KINDS[v.kind].name)), CONTENT_W);
    const struct { const char *title, *before, *during, *after, *failed; } steps[GuideView::STEPS] = {
        { "Prepare the PS4", "", "One moment", "The PS4 accepts this controller now", "Not ready" },
        { g.cable ? "Pair it" : "Pair it in the PS4 settings", "Follow the three steps on the right", "Follow the three steps on the right", "The PS4 and the controller are paired", "" },
        { "Buttons", "The first button arrives", g.grip ? "Press L + R, or SL + SR" : "Press a button on the controller", "Buttons and sticks arrive", "" }
    };
    const int listW = 860, rows = GuideView::STEPS, rowH = (CONTENT_H - (rows - 1) * GAP) / rows;
    for (int i = 0; i < rows; i++) {
        int y = CONTENT_Y + i * (rowH + GAP), cy = y + rowH / 2, tx = CONTENT_X + PAD + 88;
        const bool now = i + 1 == g.step, past = i + 1 < g.step, bad = now && failed;
        draw_card(scene, CONTENT_X, y, listW, rowH, now && !failed);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, now && !bad ? COLOR_BLUE : COLOR_WELL);
        if (bad || past) draw_icon(scene, bad ? ICON_FAIL : ICON_OK, CONTENT_X + PAD + 32, cy, bad ? COLOR_RED : COLOR_GREEN);
        else draw_text_centered(scene, format("%d", i + 1), fontValue, CONTENT_X + PAD + 32, cy, 40, now ? COLOR_WHITE : COLOR_OFF);
        draw_text(scene, steps[i].title, fontCardTitle, tx, cy - 20, 640, now || past ? COLOR_WHITE : COLOR_TEXT_DIM);
        draw_text(scene, bad ? steps[i].failed : past ? steps[i].after : now ? steps[i].during : steps[i].before, fontCardDesc, tx, cy + 18, 680,
                  bad ? COLOR_RED : past ? COLOR_GREEN : now ? COLOR_TEXT : COLOR_TEXT_DIM);
    }
    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y, h = 430;
    draw_card(scene, x, y, w, h);
    if (done || g.step == 3) {
        draw_circle(scene, x + w / 2, y + 138, 64, done ? COLOR_BLUE : COLOR_WELL);
        draw_icon(scene, sony ? ICON_DUALSENSE : ICON_TESTER, x + w / 2, y + 138, done ? COLOR_WHITE : COLOR_TEXT_DIM);
        draw_text_centered(scene, g.name, fontCardTitle, x + w / 2, y + 248, w - 2 * PAD, COLOR_WHITE);
        draw_text_centered(scene, done && g.player ? format("Player %d", g.player) : std::string("Connected"), fontCardDesc, x + w / 2, y + 290, w - 2 * PAD, COLOR_GREEN);
        draw_text_centered(scene, done ? "Try it in the Input Tester" : "", fontCardDesc, x + w / 2, y + 344, w - 2 * PAD, COLOR_TEXT);
    } else {
        draw_card_title(scene, ICON_BLUETOOTH, "What to do", x, y, w);
        const char* const todo[3] = { g.cable ? "Connect it to the PS4 with its USB cable." : KINDS[v.kind].hold,
                                      g.cable ? "Press PS on it. A message says that it is paired." : OPEN_IT,
                                      g.cable ? "Press a button and choose a user. You can take the cable off." : CHOOSE_IT };
        for (int i = 0; i < 3; i++) {
            int cy = y + 120 + i * 102;
            draw_circle(scene, x + PAD + 20, cy, 20, COLOR_SELECTED);
            draw_text_centered(scene, format("%d", i + 1), fontValue, x + PAD + 20, cy, 30, COLOR_WHITE);
            draw_paragraph(scene, todo[i], fontCardDesc, x + PAD + 60, cy - 14, w - 2 * PAD - 60, 30, COLOR_TEXT);
        }
    }
    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    draw_panel(scene, x, y, w, h, 14, done ? COLOR_GREEN_CARD : failed ? COLOR_RED_CARD : COLOR_CARD, done ? COLOR_GREEN : failed ? COLOR_RED : COLOR_CARD_BORDER, 2);
    const bool quiet = g.step == 3 && g.silent && v.kind == SearchView::DUALSENSE;
    draw_card_title(scene, done ? ICON_OK : failed ? ICON_FAIL : ICON_INFO, done ? "It works" : failed ? "Not ready" : g.grip ? "How do you hold it?" : quiet ? "No button arrives?" :
                    g.cable ? "Without the cable" : v.kind == SearchView::SWITCH ? "Where is the sync button?" : "Keep it near the PS4", x, y, w);
    draw_paragraph(scene, done ? std::string(sony ? "You can go back and play. Next time, press PS on it to turn it on." : "You can go back and play. Next time, press a button on it to turn it on.") :
        failed ? guide_problem(g) :
        std::string(g.grip ? "L + R: left and right Joy-Con together, as one controller. SL + SR: one Joy-Con sideways, for one player." :
        quiet ? "Hold PS for 10 seconds to turn it off, then press PS again." :
        g.cable ? "Hold Create and PS until the light blinks fast, then choose it in the PS4: Settings > Devices > Bluetooth Devices." :
        v.kind == SearchView::SWITCH ? "Switch Pro: next to the USB port. Joy-Con: between SL and SR." : "If the PS4 does not show it, make it blink again."),
        fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
    Hint hints[3]; int n = 0;
    if (g.together) hints[n++] = Hint{ BTN_CROSS, BTN_NONE, "Only this one", true };
    else if (g.error == GuideView::NO_PAYLOAD) hints[n++] = Hint{ BTN_CROSS, BTN_NONE, "Try again", true };
    if (failed && g.error != GuideView::NO_PAYLOAD) hints[n++] = Hint{ BTN_SQUARE, BTN_NONE, "Report", true };
    hints[n++] = Hint{ BTN_CIRCLE, BTN_NONE, done ? "Done" : "Back", true };
    draw_footer(scene, ICON_BLUETOOTH, done ? "Connected" : failed ? "Not connected" : "Waiting for the controller", "Bluetooth", COLOR_TEXT_DIM, hints, n);
}

void UI::render_search(Scene2D* scene, const SearchView& v) {
    if (v.link.step) return render_link(scene, v.link);
    if (v.page == SearchView::CHOOSE || v.page == SearchView::CANNOT) return render_choose(scene, v);
    if (v.page == SearchView::GUIDE) return render_guide(scene, v);
    const bool searching = v.page == SearchView::SEARCHING, finished = v.page == SearchView::FINISHED, no = v.page == SearchView::NOT_POSSIBLE;
    draw_page_title(scene, "Connect by Bluetooth", "Xbox Series, Xbox One and Elite 2 controllers.", CONTENT_W);
    const int listW = 860, rows = 5, rowH = (CONTENT_H - (rows - 1) * GAP) / rows;
    for (int i = 0; i < rows; i++) {
        int y = CONTENT_Y + i * (rowH + GAP), cy = y + rowH / 2, tx = CONTENT_X + PAD + 88, right = CONTENT_X + listW - PAD;
        bool found = i < (int)v.pads.size();
        draw_card(scene, CONTENT_X, y, listW, rowH, found && i == v.row);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, found ? COLOR_BLUE : COLOR_WELL);
        draw_icon(scene, ICON_TESTER, CONTENT_X + PAD + 32, cy, found ? COLOR_WHITE : COLOR_OFF);
        if (!found) {
            draw_text(scene, i ? "" : searching ? "Searching" : finished ? "No controller found" : "Nothing searched yet", fontCardTitle, tx, cy, 500, COLOR_TEXT_DIM);
            continue;
        }
        const NearbyPad& p = v.pads[i];
        draw_text(scene, p.name, fontCardTitle, tx, cy - 20, 500, COLOR_WHITE);
        draw_text(scene, p.note, fontCardDesc, tx, cy + 18, 520, p.pick ? COLOR_GREEN : COLOR_TEXT_DIM);
        if (!p.signal) continue;
        draw_text_right(scene, p.signal > 2 ? "Strong signal" : p.signal > 1 ? "Good signal" : "Weak signal", fontCardDesc, right, cy - 20, 200, COLOR_TEXT);
        for (int b = 0; b < 3; b++) draw_bar(scene, right - 220 + b * 76, cy + 14, 68, 10, b < p.signal ? 100 : 0, p.signal > 1 ? COLOR_GREEN : COLOR_YELLOW);
    }
    int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, y = CONTENT_Y, h = 400;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_INFO, "Before you start", x, y, w);
    static const char* const steps[3] = { "An older controller needs an update: Xbox Accessories app on a PC.", "Turn the controller on.",
                                          "Hold the small button at the top until the Xbox logo blinks fast." };
    for (int i = 0; i < 3; i++) {
        int cy = y + 116 + i * 96;
        draw_circle(scene, x + PAD + 20, cy, 20, COLOR_SELECTED);
        draw_text_centered(scene, format("%d", i + 1), fontValue, x + PAD + 20, cy, 30, COLOR_WHITE);
        draw_paragraph(scene, steps[i], fontCardDesc, x + PAD + 60, cy - 14, w - 2 * PAD - 60, 30, COLOR_TEXT);
    }
    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    int found = (int)v.pads.size();
    const bool pick = v.can_connect();
    if (finished) draw_panel(scene, x, y, w, h, 14, pick ? COLOR_GREEN_CARD : COLOR_CARD, pick ? COLOR_GREEN : COLOR_CARD_BORDER, 2); else draw_card(scene, x, y, w, h);
    if (searching) {
        draw_card_title(scene, ICON_BLUETOOTH, format("Searching, %d seconds left", v.seconds), x, y, w);
        draw_bar(scene, x + PAD, y + 92, w - 2 * PAD, 12, (SearchView::SECONDS - v.seconds) * 100 / SearchView::SECONDS, COLOR_BLUE_BRIGHT);
        draw_paragraph(scene, !pick ? "The controller appears here as soon as the PS4 finds it. Keep it near." :
            v.otherBrand.empty() ? "You can connect it now. Save and close your game first." :
            format("You can connect it now. %s controllers by Bluetooth stop working then. Save and close your game first.", tr(v.otherBrand.c_str())), fontCardDesc, x + PAD, y + 144, w - 2 * PAD, 30, COLOR_TEXT);
    } else if (finished) {
        draw_card_title(scene, pick ? ICON_OK : ICON_INFO, found ? (pick ? "Connect it?" : "Not supported") : "Nothing found", x, y, w);
        draw_paragraph(scene, found ? (!pick ? "Only Xbox controllers can be connected here. Try this one with a cable." :
            !v.otherBrand.empty() ? format("%s controllers by Bluetooth stop working: only one brand at a time can be used next to the DualSense.", tr(v.otherBrand.c_str())) :
            std::string("It works next to the DualSense and to the controllers by USB.")) :
            std::string("No controller answered. Make it blink fast, keep it near and try again."), fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
        if (pick) draw_paragraph(scene, "Save and close your game first.", fontValue, x + PAD, y + h - 60, w - 2 * PAD, 28, COLOR_YELLOW);
        else if (v.others) draw_paragraph(scene, format(v.others == 1 ? "%d other Bluetooth device nearby." : "%d other Bluetooth devices nearby.", v.others), fontFooter, x + PAD, y + h - 76, w - 2 * PAD, 28, COLOR_TEXT_DIM);
    } else {
        draw_card_title(scene, no ? ICON_FAIL : ICON_BLUETOOTH, no ? v.title : format("%d seconds", (int)SearchView::SECONDS), x, y, w);
        draw_paragraph(scene, no ? sentences(v.text, v.report ? ASK_FOR_REPORT : "") :
            std::string(v.stopped ? "The PS4 or OneFamily stopped during the last search. You can try again, but it may happen again." :
            "OneFamily shows the controllers nearby, and you choose the one to connect."), fontCardDesc, x + PAD, y + 88, w - 2 * PAD, 30, COLOR_TEXT);
        if (!no) draw_paragraph(scene, "Save and close your game first.", fontValue, x + PAD, y + h - 60, w - 2 * PAD, 28, COLOR_YELLOW);
    }
    Hint hints[4]; int n = 0;
    if (pick) hints[n++] = Hint{ BTN_CROSS, BTN_NONE, "Connect", true };
    if (!no) hints[n++] = Hint{ pick ? BTN_TRIANGLE : BTN_CROSS, BTN_NONE, searching ? "Stop" : finished ? "Search again" : "Search", true };
    if (v.report) hints[n++] = Hint{ BTN_SQUARE, BTN_NONE, "Report", true };
    hints[n++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, ICON_BLUETOOTH, searching ? std::string("Searching") : found ? format(found == 1 ? "%d controller found" : "%d controllers found", found) : std::string("Xbox by Bluetooth"),
                found > 1 ? "Choose one with the D-pad" : "Only the first time", COLOR_TEXT_DIM, hints, n);
}

void UI::render_log(Scene2D* scene, const DiagnosticsView& view) {
    draw_page_title(scene, "Log", "What OneFamily wrote, newest at the bottom. Yellow and red lines are problems.", CONTENT_W);
    const int rows = DiagnosticsView::LOG_ROWS, lineH = 38;
    draw_card(scene, CONTENT_X, CONTENT_Y, CONTENT_W, CONTENT_H);
    for (int i = 0; i < rows && i < (int)view.lines.size(); i++) {
        const DiagLine& l = view.lines[i];
        int cy = CONTENT_Y + 48 + i * lineH;
        Color color = l.level == 'E' ? COLOR_RED : l.level == 'W' ? COLOR_YELLOW : COLOR_TEXT;
        if (l.level != 'I') draw_circle(scene, CONTENT_X + PAD + 6, cy, 5, color);
        draw_text_right(scene, l.time, fontFooter, CONTENT_X + 150, cy, 110, COLOR_TEXT_DIM);
        draw_text(scene, l.text, fontFooter, CONTENT_X + 174, cy, CONTENT_W - 174 - 60, color);
    }
    if (view.lines.empty()) {
        draw_text_centered(scene, view.logPath.empty() ? "There is no log yet" : view.problemsOnly ? "No problems in this log" : "The log is empty",
                           fontCardTitle, CONTENT_X + CONTENT_W / 2, CONTENT_Y + CONTENT_H / 2, CONTENT_W - 100, COLOR_TEXT_DIM);
    }
    // Position in the file
    if (view.logTotal > rows) {
        int barX = CONTENT_X + CONTENT_W - 24, barH = CONTENT_H - 60, thumb = barH * rows / view.logTotal;
        if (thumb < 40) thumb = 40;
        scene->DrawRectangle(barX, CONTENT_Y + 30, 6, barH, COLOR_CARD_BORDER);
        scene->DrawRectangle(barX, CONTENT_Y + 30 + (barH - thumb) * view.logFirst / (view.logTotal - rows), 6, thumb, COLOR_BLUE_BRIGHT);
    }
    const Hint hints[] = {
        { BTN_ARROWS, BTN_NONE, "Scroll", true }, { BTN_L1, BTN_R1, "Page", false },
        { BTN_SQUARE, BTN_NONE, view.problemsOnly ? "All lines" : "Only problems", true }, { BTN_CIRCLE, BTN_NONE, "Back", true }
    };
    draw_footer(scene, ICON_BELL, view.problemsOnly ? format(view.logTotal == 1 ? "%d problem" : "%d problems", view.logTotal) :
                view.lines.empty() ? std::string("Log") : format("Lines %d to %d of %d", view.logFirst + 1, view.logFirst + (int)view.lines.size(), view.logTotal),
                view.logPath, COLOR_TEXT_DIM, hints, 4);
}

// =============================================================================
// Info
// =============================================================================
// QR code of https://paypal.me/chiricogdev, the address in the README (version 2, level L). Bit 0 = the left column
static const int QR_SIZE = 25, QR_MARGIN = 4, QR_SQUARE = 7;
static const uint32_t DONATE_QR[QR_SIZE] = {
    0x1FD5E7F, 0x1057041, 0x175CA5D, 0x175255D, 0x175095D, 0x1052641, 0x1FD557F, 0x0014200, 0x03076E3,
    0x0F8ED22, 0x1A493DE, 0x1278596, 0x1051F46, 0x08AADB5, 0x1B88269, 0x16E0DB5, 0x05F77F5, 0x0114900,
    0x1154B7F, 0x1918F41, 0x0DFFA5D, 0x187EE5D, 0x162865D, 0x11D5941, 0x127197F
};
static const Color QR_LIGHT = { 222, 232, 246 };
static const Color QR_DARK  = { 8, 14, 28 };

void UI::draw_donate_card(Scene2D* scene, int x, int y, int w, int h) {
    const int size = (QR_SIZE + 2 * QR_MARGIN) * QR_SQUARE, qx = x + (w - size) / 2, qy = y + 64;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_HEART, "Support the project", x, y, w);
    draw_panel(scene, qx, qy, size, size, 12, QR_LIGHT, QR_LIGHT, 1);
    for (int row = 0; row < QR_SIZE; row++) {
        for (int col = 0; col < QR_SIZE; col++) {
            if (!(DONATE_QR[row] >> col & 1)) continue;
            scene->DrawRectangle(qx + (QR_MARGIN + col) * QR_SQUARE, qy + (QR_MARGIN + row) * QR_SQUARE, QR_SQUARE, QR_SQUARE, QR_DARK);
        }
    }
    draw_text_centered(scene, "Scan to make a small donation", fontCardDesc, x + w / 2, y + 316, w - PAD, COLOR_TEXT);
    draw_text_centered(scene, "Optional: it stays free", fontCardDesc, x + w / 2, y + 342, w - PAD, COLOR_TEXT_DIM);
}

void UI::render_info(Scene2D* scene, const PkgUpdater* updater) {
    draw_page_title(scene, "Info", "No more console war - we are a family!", CONTENT_W);

    int x = CONTENT_X, w = CONTENT_W, y = CONTENT_Y, textX = x + PAD + 48, textW = w - 2 * PAD - 48;
    const int h = 174;

    // Next to the first two cards. Not while there is a problem to solve
    const int donateW = health.state == HEALTH_RUNNING ? 340 : 0;
    if (donateW) {
        draw_donate_card(scene, x + w - donateW, y, donateW, 2 * h + GAP);
        w -= donateW + GAP;
        textW -= donateW + GAP;
    }

    if (health.state != HEALTH_RUNNING) {
        bool restart = needs_restart(health.state);
        Color color = restart ? COLOR_YELLOW : COLOR_RED;
        draw_panel(scene, x, y, w, h, 14, restart ? COLOR_YELLOW_CARD : COLOR_RED_CARD, color, 2);
        draw_icon(scene, restart ? ICON_REFRESH : ICON_FAIL, x + PAD + 16, y + 36, color);
        draw_text(scene, restart ? "Restart the PS4 to use this version" : "OneFamily is not running", fontCardTitle, textX, y + 36, textW, COLOR_WHITE);
        draw_text(scene, "Press Cross to see what was found and what to do.", fontCardDesc, textX, y + 76, textW, COLOR_TEXT);
    } else {
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_INFO, "OneFamily Companion", x, y, w);
        draw_text(scene, format("Version %s", ONEFAMILY_VERSION_FULL), fontCardDesc, textX, y + 76, textW, COLOR_BLUE_BRIGHT);
    }
    draw_text(scene, "Developed by ChiricoG and the OneFamily contributors", fontCardDesc, textX, y + 107, textW, COLOR_TEXT_DIM);
    draw_text(scene, health.state == HEALTH_RUNNING ? "github.com/ChiricoG/OneFamily" : "github.com/ChiricoG/OneFamily   \xE2\x80\xA2   " ONEFAMILY_VERSION_STRING, fontCardDesc, textX, y + 138, textW, COLOR_TEXT_DIM);
    y += h + GAP;

    // Update
    UpdaterState state = updater ? updater->get_state() : UPDATER_IDLE;
    bool good = state == UPDATER_UPDATE_AVAILABLE || state == UPDATER_DOWNLOAD_SUCCESS;
    draw_panel(scene, x, y, w, h, 14, good ? COLOR_GREEN_CARD : COLOR_CARD, good ? COLOR_GREEN : COLOR_CARD_BORDER, good ? 2 : 1);
    IconId icon = ICON_REFRESH;
    std::string title, line1, line2;
    if (state == UPDATER_UPDATE_AVAILABLE) {
        icon = ICON_DOWNLOAD;
        title = format("Update available: %s", updater->get_latest_version().c_str());
        line1 = "Press Triangle to download it to /data/pkg/onefamily_companion.pkg";
        line2 = "Then install it with the GoldHEN Package Installer.";
    } else if (state == UPDATER_DOWNLOADING) {
        icon = ICON_DOWNLOAD;
        title = "Downloading the update";
        UpdaterProgress prog = updater->get_progress();
        draw_bar(scene, textX, y + 68, textW, 16, prog.percent, COLOR_BLUE_BRIGHT);
        line1 = format("%d%%   (%.1f of %.1f MB)", prog.percent, prog.bytesReceived / 1048576.0, prog.totalBytes / 1048576.0);
        line2 = "Please keep the app open.";
    } else if (state == UPDATER_DOWNLOAD_SUCCESS) {
        icon = ICON_OK;
        title = "Update downloaded";
        line1 = "Saved to /data/pkg/onefamily_companion.pkg";
        line2 = "Open PS4 Settings > GoldHEN > Package Installer to install it.";
    } else if (state == UPDATER_UP_TO_DATE) {
        icon = ICON_OK;
        title = "OneFamily is up to date";
        line1 = format("Installed: %s", ONEFAMILY_VERSION_STRING);
        line2 = "Test versions (pre-releases) are only on github.com/ChiricoG/OneFamily/releases";
    } else if (state == UPDATER_CHECKING) {
        title = "Checking for updates";
        line1 = "Contacting GitHub";
    } else {
        icon = ICON_OFFLINE;
        title = "Updates";
        line1 = updater ? updater->get_status_message() : std::string("Offline (no internet connection)");
        line2 = "All versions: github.com/ChiricoG/OneFamily/releases";
    }
    draw_icon(scene, icon, x + PAD + 16, y + 36, good ? COLOR_GREEN : COLOR_BLUE_BRIGHT);
    draw_text(scene, title, fontCardTitle, textX, y + 36, textW, COLOR_WHITE);
    int lineY = y + (state == UPDATER_DOWNLOADING ? 112 : 82);
    draw_text(scene, line1, fontCardDesc, textX, lineY, textW, COLOR_TEXT);
    draw_text(scene, line2, fontCardDesc, textX, lineY + 32, textW, COLOR_TEXT_DIM);
    y += h + GAP;

    w = CONTENT_W;
    textW = w - 2 * PAD - 48;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_TESTER, "Supported controllers", x, y, w);
    draw_text(scene, "USB: Xbox One, Series X|S and 360, Switch, PS3, Stadia and most generic gamepads", fontCardDesc, textX, y + 82, textW, COLOR_TEXT);
    draw_text(scene, "Bluetooth: DualSense, and Xbox, Switch Pro or Joy-Con. See the Controllers page", fontCardDesc, textX, y + 114, textW, COLOR_TEXT);
    y += h + GAP;

    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_TOUCHPAD, "Shortcuts", x, y, w);
    struct { const char* keys; const char* action; } shortcuts[] = {
        { "Share + Up / Left / Right", "Touchpad click in the middle, on the left or on the right" },
        { "Share + Right Stick", "Touchpad swipe" },
        { "Share + Down, or Guide", "PS button: tap for the home screen, hold for the quick menu" }
    };
    for (int i = 0; i < 3; i++) {
        draw_text(scene, shortcuts[i].keys, fontValue, textX, y + 76 + i * 31, 330, COLOR_WHITE);
        draw_text(scene, shortcuts[i].action, fontCardDesc, textX + 350, y + 76 + i * 31, textW - 350, COLOR_TEXT_DIM);
    }

    Hint hints[5] = { { BTN_L1, BTN_R1, "Tabs", false } };
    int count = 1;
    if (health.state != HEALTH_RUNNING) hints[count++] = Hint{ BTN_CROSS, BTN_NONE, "Help", true };
    if (state == UPDATER_UPDATE_AVAILABLE) hints[count++] = Hint{ BTN_TRIANGLE, BTN_NONE, "Download update", true };
    hints[count++] = Hint{ BTN_SQUARE, BTN_NONE, "Reinstall payload", false };
    hints[count++] = Hint{ BTN_OPTIONS, BTN_NONE, "Exit", false };
    draw_footer(scene, ICON_INFO, "Information & help", "Settings: /data/onefamily/onefamily.ini", COLOR_TEXT_DIM, hints, count);
}

// =============================================================================
// First start and update
// =============================================================================
void UI::render_wizard(Scene2D* scene, const InstallResult& res, int frameID) {
    if (!scene) return;
    (void)frameID;

    psBg.update(0.01666f);
    psBg.render(scene, cached_bg);
    toast = NULL;
    draw_brand(scene);

    bool ok = res.isSuccess();
    draw_page_title(scene, !ok ? "Something went wrong" : res.isUpdate ? "OneFamily is updated" : "OneFamily is installed",
                    !res.payloadCopied ? (res.isUpdate ? "The new version was not installed. The old one was not changed." : "OneFamily was not installed.") :
                    !ok ? "OneFamily was copied, but it cannot start by itself yet." :
                    res.isUpdate ? "Restart the PS4 to use the new version." : "Restart the PS4 to start using your controllers.", CONTENT_W);

    int x = MARGIN_L, w = MARGIN_R - MARGIN_L, y = CONTENT_Y;
    int count = 3 + (res.audioPluginWanted ? 1 : 0) + (res.ds4PluginWanted ? 1 : 0), step = count > 4 ? 44 : 64, h = 106 + count * step;
    draw_card(scene, x, y, w, h);
    draw_text(scene, "What was done", fontCardTitle, x + PAD + 8, y + 42, w - 80, COLOR_WHITE);
    struct { bool ok; const char* name; const char* good; const char* bad; } steps[] = {
        { res.payloadCopied, "Payload", res.isUpdate ? "Old version replaced with the new one (/data/payloads/onefamily.bin)" : "Copied to /data/payloads/onefamily.bin", "Could not be copied to /data/payloads/onefamily.bin" },
        { res.configCreated, "Settings", res.isUpdate ? "Your settings were kept (/data/onefamily/onefamily.ini)" : "Created in /data/onefamily/onefamily.ini", "The settings file could not be created" },
        { res.autobootConfigured, "Automatic start", res.isUpdate ? "Listed in /data/GoldHEN/payloads.ini" : "Added to /data/GoldHEN/payloads.ini", "Could not be added to /data/GoldHEN/payloads.ini" },
        { res.audioPluginInstalled, "Game audio", "Plugin copied to /data/GoldHEN/plugins/onefamily_audio_tap.prx",
          "The plugin could not be copied to /data/GoldHEN/plugins" },
        { res.ds4PluginInstalled, "DualShock 4", "Plugin copied to /data/GoldHEN/plugins/onefamily_dualshock4.prx",
          "The plugin could not be copied to /data/GoldHEN/plugins" }
    };
    if (!res.audioPluginWanted) steps[3] = steps[4];
    for (int i = 0; i < count; i++) {
        int cy = y + 106 + i * step;
        bool skipped = i > 0 && !res.payloadCopied; // the installer stops when it cannot copy the payload
        Color color = steps[i].ok ? COLOR_GREEN : COLOR_RED;
        if (skipped) draw_ring(scene, x + PAD + 22, cy, 12, 2, COLOR_OFF);
        else draw_icon(scene, steps[i].ok ? ICON_OK : ICON_FAIL, x + PAD + 22, cy, color);
        draw_text(scene, steps[i].name, fontCardTitle, x + PAD + 60, cy, 260, COLOR_WHITE);
        draw_text(scene, skipped ? "Skipped, nothing was changed" : steps[i].ok ? steps[i].good : steps[i].bad, fontCardDesc, x + 360, cy, w - 400,
                  skipped ? COLOR_TEXT_DIM : steps[i].ok ? COLOR_TEXT : COLOR_RED);
    }

    y += h + GAP;
    h = CONTENT_Y + CONTENT_H - y;
    draw_card(scene, x, y, w, h);
    draw_text(scene, ok ? "Next steps" : "How to fix it", fontCardTitle, x + PAD + 8, y + 42, w - 80, COLOR_WHITE);
    static const char* const fixPayload[4] = {
        "Check that the PS4 has free space: Settings > Storage.",
        "Close this page and open OneFamily again. It repeats the setup.",
        "If it fails again, install the OneFamily PKG again.",
        "Still not working? Write to github.com/ChiricoG/OneFamily/issues"
    };
    static const char* const fixAutorun[4] = {
        "Close this page and open OneFamily again. It repeats the setup.",
        "If it fails again, open /data/GoldHEN/payloads.ini with a file manager or by FTP.",
        "Add this line below [AutoRun]:  /data/payloads/onefamily.bin = 1",
        "Turn the PS4 off and on again, then start GoldHEN."
    };
    const char* const done[4] = {
        "Turn the PS4 off and on again.",
        "Start GoldHEN 2.4b18.10 or newer. Settings > GoldHEN > PayLoader > Enable AutoRun must be on.",
        "OneFamily starts by itself in the background.",
        res.isUpdate ? "Open this app at any time to change the settings." : "Connect your controller by USB or with its wireless adapter, and play."
    };
    const char* const* next = ok ? done : !res.payloadCopied ? fixPayload : fixAutorun;
    int nextStep = std::min(80, (h - 116 - 40) / 3);
    for (int i = 0; i < 4; i++) {
        int cy = y + 116 + i * nextStep;
        draw_circle(scene, x + PAD + 26, cy, 24, COLOR_SELECTED);
        draw_text_centered(scene, format("%d", i + 1), fontCardTitle, x + PAD + 26, cy, 40, COLOR_WHITE);
        draw_text(scene, next[i], fontSubtitle, x + PAD + 74, cy, w - 140, COLOR_TEXT);
    }

    const Hint hints[] = { { BTN_CROSS, BTN_NONE, "Close", true } };
    draw_footer(scene, ICON_INFO, ONEFAMILY_VERSION_STRING, ok ? std::string("Setup complete") : res.detailMessage.empty() ? std::string("Setup not complete") : res.detailMessage,
                ok ? COLOR_TEXT_DIM : COLOR_RED, hints, 1);
}

// =============================================================================
// OneFamily does not answer
// =============================================================================
void UI::render_checking(Scene2D* scene, int frame) {
    if (!scene) return;
    psBg.update(0.01666f);
    psBg.render(scene, cached_bg);
    draw_brand(scene);
    // Usually the answer comes at once: no text that only flashes
    if (frame > 40) draw_page_title(scene, "One moment", "Checking if OneFamily is running", CONTENT_W);
}

void UI::render_health(Scene2D* scene, const HealthReport& report) {
    if (!scene) return;
    psBg.update(0.01666f);
    psBg.render(scene, cached_bg);
    toast = NULL;
    draw_brand(scene);

    enum { DONE, WAIT, FAILED };
    struct { int status; const char* name; std::string text; } checks[4] = {
        { DONE, "Payload", format("Installed (%s)", ONEFAMILY_VERSION_STRING) },
        { DONE, "Automatic start", "Listed in /data/GoldHEN/payloads.ini" },
        { DONE, "PS4 restart", "Done after the installation" },
        { FAILED, "OneFamily", "" }
    };
    if (!report.autorunOn) {
        checks[1].status = FAILED;
        checks[1].text = "Switched off in /data/GoldHEN/payloads.ini";
    }

    static const char* const TURN_OFF_ON = "Turn the PS4 off and on again, then start GoldHEN.";
    static const char* const GOLDHEN = "Use GoldHEN 2.4b18.10 or newer. Older versions cannot start payloads by themselves.";
    static const char* const AUTORUN = "Turn on Settings > GoldHEN > PayLoader > Enable AutoRun.";
    static const char* const MESSAGE = "The message \"OneFamily Daemon Active\" shows that it works.";
    const char *title, *desc, *footer, *steps[4] = { TURN_OFF_ON, GOLDHEN, AUTORUN, MESSAGE };
    if (needs_restart(report.state)) {
        bool old = report.state == HEALTH_OLD_RUNNING;
        title = "Restart the PS4";
        desc = old ? "The old version is still running. The new one starts after a restart." : "OneFamily is installed. It starts after a restart.";
        footer = "Waiting for a restart";
        checks[2].status = checks[3].status = WAIT;
        checks[2].text = "Not yet since the installation";
        checks[3].text = !old ? "Starts after the restart" : report.runningVersion.empty() ? "The old version is still running" : format("%s is still running", report.runningVersion.c_str());
    } else if (report.state == HEALTH_STOPPED) {
        title = "OneFamily has stopped";
        desc = "It started after the last restart, but it does not answer any more.";
        footer = "Controllers do not work until it starts again";
        checks[2].text = "OneFamily had started after it";
        checks[3].text = "Started, then stopped";
        steps[0] = "Before a restart, copy /data/onefamily/onefamily.log to a PC or a USB drive.";
        steps[1] = TURN_OFF_ON;
        steps[2] = "If it happens again, open a ticket on github.com/ChiricoG/OneFamily/issues";
        steps[3] = "Attach the log and write your PS4 firmware and GoldHEN version.";
    } else {
        title = "OneFamily is not running";
        desc = report.restartKnown ? "GoldHEN did not start it after the last restart." : "It must be started by GoldHEN after each restart.";
        footer = "Controllers do not work until it starts";
        checks[3].text = "Not started by GoldHEN";
        if (!report.restartKnown) {
            checks[2].status = WAIT;
            checks[2].text = "Not known. If you have not restarted yet, do it first";
            checks[3].text = "Does not answer";
        }
        steps[0] = GOLDHEN;
        steps[1] = AUTORUN;
        steps[2] = TURN_OFF_ON;
    }
    if (!report.autorunOn && report.state != HEALTH_STOPPED) {
        steps[0] = "In /data/GoldHEN/payloads.ini write this line below [AutoRun]:  /data/payloads/onefamily.bin = 1";
        steps[1] = "Use GoldHEN 2.4b18.10 or newer, with Settings > GoldHEN > PayLoader > Enable AutoRun on.";
        steps[2] = TURN_OFF_ON;
    }

    draw_page_title(scene, title, desc, CONTENT_W);
    int x = MARGIN_L, w = MARGIN_R - MARGIN_L, y = CONTENT_Y, h = 332;
    draw_card(scene, x, y, w, h);
    draw_text(scene, "What was checked", fontCardTitle, x + PAD + 8, y + 42, w - 80, COLOR_WHITE);
    for (int i = 0; i < 4; i++) {
        int cy = y + 102 + i * 58, status = checks[i].status;
        if (status == WAIT) draw_ring(scene, x + PAD + 22, cy, 12, 2, COLOR_YELLOW);
        else draw_icon(scene, status == DONE ? ICON_OK : ICON_FAIL, x + PAD + 22, cy, status == DONE ? COLOR_GREEN : COLOR_RED);
        draw_text(scene, checks[i].name, fontCardTitle, x + PAD + 60, cy, 260, COLOR_WHITE);
        draw_text(scene, checks[i].text, fontCardDesc, x + 360, cy, w - 400, status == DONE ? COLOR_TEXT : status == WAIT ? COLOR_YELLOW : COLOR_RED);
    }

    y += h + GAP;
    h = CONTENT_Y + CONTENT_H - y;
    draw_card(scene, x, y, w, h);
    draw_text(scene, "What to do", fontCardTitle, x + PAD + 8, y + 42, w - 80, COLOR_WHITE);
    for (int i = 0; i < 4; i++) {
        int cy = y + 108 + i * 74;
        draw_circle(scene, x + PAD + 26, cy, 24, COLOR_SELECTED);
        draw_text_centered(scene, format("%d", i + 1), fontCardTitle, x + PAD + 26, cy, 40, COLOR_WHITE);
        draw_text(scene, steps[i], fontSubtitle, x + PAD + 74, cy, w - 140, COLOR_TEXT);
    }

    const Hint hints[] = {
        { BTN_TRIANGLE, BTN_NONE, "Check again", true }, { BTN_CROSS, BTN_NONE, "Open the app anyway", true }, { BTN_OPTIONS, BTN_NONE, "Exit", false }
    };
    draw_footer(scene, ICON_INFO, ONEFAMILY_VERSION_STRING, footer, needs_restart(report.state) ? COLOR_YELLOW : COLOR_RED, hints, 3);
}
