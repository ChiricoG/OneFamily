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
           smallSubtitle(NULL), smallCardTitle(NULL), smallCardDesc(NULL), smallValue(NULL), smallFooter(NULL),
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
        { &fontBrand, bold, 30 }, { &fontTitle, bold, 36 }, { &fontSubtitle, regular, 23 }, { &fontCardTitle, bold, 26 },
        { &fontCardDesc, regular, 23 }, { &fontValue, bold, 23 }, { &fontFooter, regular, 21 },
        { &smallSubtitle, regular, 20 }, { &smallCardTitle, bold, 22 }, { &smallCardDesc, regular, 19 }, { &smallValue, bold, 19 }, { &smallFooter, regular, 18 }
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

FT_Face UI::smaller(FT_Face face) const {
    FT_Face small = face == fontSubtitle ? smallSubtitle : face == fontCardTitle ? smallCardTitle : face == fontCardDesc ? smallCardDesc :
                    face == fontValue ? smallValue : face == fontFooter ? smallFooter : NULL;
    return small ? small : face;
}

FT_Face UI::fitting(Scene2D* scene, const std::string& text, FT_Face face, int maxW) const {
    return scene->GetTextWidth(text.c_str(), face) <= maxW ? face : smaller(face);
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
    face = fitting(scene, tr(text), face, maxW);
    std::string shown = fit_text(scene, tr(text), face, maxW);
    draw_exact(scene, shown, face, x, centerY, color);
    return scene->GetTextWidth(shown.c_str(), face);
}

void UI::draw_text_centered(Scene2D* scene, const std::string& text, FT_Face face, int centerX, int centerY, int maxW, Color color) {
    if (!scene || !face) return;
    face = fitting(scene, tr(text), face, maxW);
    std::string shown = fit_text(scene, tr(text), face, maxW);
    draw_exact(scene, shown, face, centerX - scene->GetTextWidth(shown.c_str(), face) / 2, centerY, color);
}

void UI::draw_text_right(Scene2D* scene, const std::string& text, FT_Face face, int right, int centerY, int maxW, Color color) {
    if (!scene || !face) return;
    face = fitting(scene, tr(text), face, maxW);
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
static std::vector<std::string> break_lines(Scene2D* scene, const std::string& text, FT_Face face, int maxW) {
    std::vector<std::string> lines;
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
        lines.push_back(fit_text(scene, text.substr(start, end - start), face, maxW));
        start = next;
    }
    return lines;
}

static int line_height(FT_Face face) { return face->size->metrics.y_ppem * 29 / 20; }

void UI::draw_paragraph(Scene2D* scene, const std::string& english, FT_Face face, int x, int centerY, int maxW, int bottom, Color color) {
    if (!scene || !face) return;
    const std::string text = tr(english);
    std::vector<std::string> lines = break_lines(scene, text, face, maxW);
    if (centerY + ((int)lines.size() * 2 - 1) * line_height(face) / 2 > bottom) lines = break_lines(scene, text, face = smaller(face), maxW);
    for (size_t i = 0; i < lines.size(); i++) draw_exact(scene, lines[i], face, x, centerY + (int)i * line_height(face), color);
}

int UI::draw_note(Scene2D* scene, const std::string& english, int x, int bottom, int maxW, Color color) {
    if (!scene || english.empty()) return bottom;
    FT_Face face = fontFooter;
    const std::string text = tr(english);
    std::vector<std::string> lines = break_lines(scene, text, face, maxW);
    if (lines.size() > 3) lines = break_lines(scene, text, face = smaller(face), maxW);
    const int lineH = line_height(face), top = bottom - (int)lines.size() * lineH;
    for (size_t i = 0; i < lines.size(); i++) draw_exact(scene, lines[i], face, x, top + lineH / 2 + (int)i * lineH, color);
    return top;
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

static const int TEST_CARD_W = 420;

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
        maxW -= 28;
        int tw = scene->GetTextWidth(value.c_str(), fitting(scene, value, fontValue, maxW));
        draw_circle(scene, cx - tw / 2 - 4, cy, 9, *row.dot);
        cx += 14;
    }
    if (row.bar >= 0) {
        cy -= 6;
        draw_panel(scene, x + 44, y + h - 13, w - 88, 6, 3, COLOR_CARD_BORDER, COLOR_CARD_BORDER, 0);
        int fill = (w - 88) * row.bar / 100;
        if (fill >= 6) draw_panel(scene, x + 44, y + h - 13, fill, 6, 3, COLOR_BLUE_BRIGHT, COLOR_BLUE_BRIGHT, 0);
    }
    FT_Face face = fitting(scene, value, fontValue, maxW);
    const std::string shown = fit_text(scene, value, face, maxW);
    draw_exact(scene, shown, face, cx - scene->GetTextWidth(shown.c_str(), face) / 2, cy, selected ? COLOR_WHITE : COLOR_TEXT);
}

void UI::draw_rows(Scene2D* scene, const SettingRow* rows, int count, int selected, int x, int w, int rowH, int gap, int stepperW) {
    for (int i = 0; i < count; i++) {
        const SettingRow& row = rows[i];
        const bool isSelected = i == selected;
        const int rowY = CONTENT_Y + i * (rowH + gap), cy = rowY + rowH / 2, right = x + w - PAD, textX = x + PAD + 60;
        const int textW = right - stepperW - 16 - textX;
        draw_card(scene, x, rowY, w, rowH, isSelected);
        draw_icon(scene, row.icon, x + PAD + 18, cy, isSelected ? COLOR_WHITE : COLOR_BLUE_BRIGHT);
        draw_text(scene, row.title, fontCardTitle, textX, cy - 17, textW, COLOR_WHITE);
        draw_text(scene, row.desc, fontCardDesc, textX, cy + 17, textW, isSelected ? COLOR_TEXT : COLOR_TEXT_DIM);
        if (row.page) {
            draw_icon(scene, ICON_NEXT, right - 12, cy, isSelected ? COLOR_WHITE : COLOR_TEXT_DIM);
            draw_text_right(scene, row.value, fontValue, right - 40, cy, stepperW - 40, isSelected ? COLOR_WHITE : COLOR_TEXT);
        } else {
            draw_stepper(scene, right - stepperW, cy - 26, stepperW, 52, row, isSelected);
        }
    }
}

// Names and values, one below the other. Returns where the next card starts
int UI::draw_facts(Scene2D* scene, IconId icon, const std::string& title, const Fact* facts, int count, int x, int y, int w) {
    const int h = 84 + count * 52;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, icon, title, x, y, w);
    for (int i = 0; i < count; i++) {
        const int cy = y + 92 + i * 52;
        draw_text(scene, facts[i].label, fontCardDesc, x + PAD, cy, 300, COLOR_TEXT_DIM);
        draw_text_right(scene, facts[i].value, fontValue, x + w - PAD, cy, w - 2 * PAD - 20 - std::min(300, scene->GetTextWidth(tr(facts[i].label), fontCardDesc)), facts[i].color);
        if (i < count - 1) scene->DrawRectangle(x + PAD, cy + 26, w - 2 * PAD, 1, COLOR_CARD_BORDER);
    }
    return y + h + GAP;
}

void UI::draw_action(Scene2D* scene, ButtonId button, const char* title, const char* desc, int x, int y, int w) {
    draw_button(scene, button, x + PAD + 18, y);
    draw_text(scene, title, fontValue, x + PAD + 54, y - 15, w - 2 * PAD - 54, COLOR_WHITE);
    draw_text(scene, desc, fontFooter, x + PAD + 54, y + 15, w - 2 * PAD - 54, COLOR_TEXT_DIM);
}

// An explanation, and a note at the bottom
void UI::draw_text_card(Scene2D* scene, IconId icon, const std::string& title, const std::string& text, const std::string& note, int x, int y, int w, int h) {
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, icon, title, x, y, w);
    const int bottom = draw_note(scene, note, x + PAD, y + h - 18, w - 2 * PAD, COLOR_YELLOW);
    draw_paragraph(scene, text, fontCardDesc, x + PAD, y + 86, w - 2 * PAD, bottom - 8, COLOR_TEXT);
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
    draw_text(scene, title, fontValue, MARGIN_L + 48, cy - 15, maxW, COLOR_WHITE);
    draw_text(scene, desc, fontFooter, MARGIN_L + 48, cy + 15, maxW, descColor);
}

static bool needs_restart(HealthState state) {
    return state == HEALTH_RESTART || state == HEALTH_OLD_RUNNING;
}

void UI::render_sidebar(Scene2D* scene, int currentTabId, const PkgUpdater* updater) {
    struct SidebarTab { int tabId; const char* label; IconId icon; };
    const SidebarTab tabs[TAB_COUNT] = {
        { TAB_CONTROLLERS, "Controllers",  ICON_TESTER },
        { TAB_TESTER,      "Input Tester", ICON_BUTTONS },
        { TAB_SETTINGS,    "Settings",     ICON_SETTINGS },
        { TAB_DIAGNOSTICS, "Diagnostics",  ICON_TARGET },
        { TAB_INFO,        "Info",         ICON_INFO }
    };
    bool update = updater && updater->get_state() == UPDATER_UPDATE_AVAILABLE;
    int y = CONTENT_Y, h = 66;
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
        y += h + 12;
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

    toast = toastFrames <= 0 ? NULL : (toastMsg && toastMsg[0]) ? toastMsg : "Saved";
    draw_brand(scene);
    render_sidebar(scene, currentTabId, updater);

    if (currentTabId == TAB_SETTINGS) {
        render_settings(scene, cfg, selectedCard);
    } else if (currentTabId == TAB_TESTER) {
        render_tester(scene, cfg, padData, tester);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page == ControllersView::BUTTONS) {
        render_buttons(scene, controllers, padData, tester.leaveFrames);
        if (controllers.dialog != ControllersView::NO_DIALOG) render_dialog(scene, controllers, padData);
    } else if (currentTabId == TAB_CONTROLLERS && controllers.page >= ControllersView::PAD && controllers.page <= ControllersView::SOUND) {
        render_pad(scene, cfg, controllers);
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
    draw_page_title(scene, "Settings", "For all controllers.", CONTENT_W);

    #define STEPS(list, index) option(ConfigManager::list, index), (index) > 0, (index) < (int)ConfigManager::list.size() - 1, NULL, -1, false, false
    #define TOGGLE(list, index) option(ConfigManager::list, index), true, true, NULL, -1, false, false
    #define PAGE(value) value, false, true, NULL, -1, false, true
    const SettingRow rows[SETTINGS_ROWS] = {
        { ICON_DEADZONE, "Stick Deadzone", "Ignores small stick movements. Raise it if a stick drifts.", STEPS(DEADZONE_OPTIONS, cfg.deadzone_index) },
        { ICON_TRIGGER, "Trigger Sensitivity", "How far a trigger must be pulled to count as pressed.", STEPS(TRIGGER_OPTIONS, cfg.trigger_index) },
        { ICON_SWAP, "Swap Bumpers and Triggers", "L1 and R1 act as triggers, L2 and R2 as bumpers.", TOGGLE(SWAP_OPTIONS, cfg.swap_index) },
        { ICON_VIBRATION, "Vibration", "For every controller that has it.", TOGGLE(RUMBLE_OPTIONS, cfg.rumble_index) },
        { ICON_BELL, "Notifications", "Messages when a controller connects or disconnects.", TOGGLE(NOTIFICATIONS_OPTIONS, cfg.notifications_index) },
        { ICON_LANGUAGE, "Language", "Language of this app. Automatic follows the PS4.", I18n::LANGUAGES[cfg.language].name,
          cfg.language > 0, cfg.language < (int)I18n::LANGUAGES.size() - 1, NULL, -1, false, false }
    };
    draw_rows(scene, rows, SETTINGS_ROWS, selectedCard, CONTENT_X, CONTENT_W, 110, GAP, 340);

    const Hint hints[] = { { BTN_L1, BTN_R1, "Tabs", false }, { BTN_ARROWS, BTN_NONE, "Change", true }, { BTN_OPTIONS, BTN_NONE, "Exit", false } };
    draw_footer(scene, ICON_SETTINGS, "Saved at once", "No restart of the game needed", COLOR_TEXT_DIM, hints, 3);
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
            { BTN_L1, BTN_R1, "Tabs", false }, { BTN_ARROWS, BTN_NONE, "Player", true }, tester.fromPage ? Hint{ BTN_CIRCLE, BTN_NONE, "Back", true } : Hint{ BTN_OPTIONS, BTN_NONE, "Exit", false }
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
    hints[count++] = tester.fromPage ? Hint{ BTN_CIRCLE, BTN_NONE, "Back", true } : Hint{ BTN_OPTIONS, BTN_NONE, "Exit", false };
    draw_footer(scene, ICON_TESTER, footerTitle, "Live values from the PS4", COLOR_TEXT_DIM, hints, count);
}

// =============================================================================
// Controllers
// =============================================================================
static Color battery_color(int percent) {
    return percent <= 20 ? COLOR_RED : percent <= 50 ? COLOR_YELLOW : COLOR_GREEN;
}

static std::string battery_text(const PadStatus& pad) {
    if (pad.battery < 0) return "Not known";
    return pad.charging ? format("%d%%, charging", pad.battery) : format("%d%%", pad.battery);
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

UI::PadState UI::pad_state(const PadCard& card, const ControllersView& view) const {
    const PadStatus& pad = card.pad;
    if (card.native && view.ds4.enabled) return PadState{ ICON_OK, COLOR_GREEN, "Your changes are on in games" };
    if (card.native) return PadState{ ICON_INFO, COLOR_TEXT_DIM, "It works without OneFamily" };
    if (pad.silent == 1) return PadState{ ICON_FAIL, COLOR_RED, "Connected, but it sends nothing" };
    if (pad.wait_cross) return PadState{ ICON_INFO, COLOR_YELLOW, "Hold Cross on a pad to start" };
    if (pad.waits_for_grip()) return PadState{ ICON_INFO, COLOR_YELLOW, "Choose how to hold it" };
    if (pad.silent == 2) return PadState{ ICON_INFO, COLOR_YELLOW, "Press a button to check it" };
    if (pad.slot == 0) return PadState{ ICON_INFO, COLOR_YELLOW, "Waiting for a free player" };
    if (pad.is_dualsense() && pad.bluetooth && !pad.extended) return PadState{ ICON_INFO, COLOR_YELLOW, "Working in Safe mode" };
    return PadState{ ICON_OK, COLOR_GREEN, "Working" };
}

static const char* kbm_state(const ControllersView& view, Color& color) {
    const KbmStatus& kbm = view.status.kbm;
    const bool on = view.kbm.cfg.enabled != 0;
    color = !on ? COLOR_TEXT_DIM : kbm.paused || (kbm.slot == 0 && !kbm.ready) ? COLOR_YELLOW : COLOR_GREEN;
    return !on ? "Off" : kbm.paused ? "Paused" : kbm.slot > 0 ? "Working" : kbm.ready ? "Press a key" : kbm.failed ? "Not working" : kbm.keyboard || kbm.mouse ? "Starting" : "On";
}

static const char* kbm_found(const KbmStatus& kbm) {
    return kbm.keyboard && kbm.mouse ? "Mouse and keyboard connected" : kbm.keyboard ? "Only a keyboard connected" : kbm.mouse ? "Only a mouse connected" : "Not connected";
}

// OneFamily has no controller yet: how to connect one, and what the others can do
void UI::render_first_time(Scene2D* scene, const ControllersView& view) {
    const bool running = health.state == HEALTH_RUNNING;
    const ControllersView::Line line = view.shown_line();
    draw_page_title(scene, "Controllers", view.cards.empty() ? "No controller is connected yet." : "Only PS4 controllers are connected.", CONTENT_W);

    const int h = 360, w = (CONTENT_W - GAP) / 2;
    static const struct { IconId icon; const char *title, *which, *how; } WAYS[2] = {
        { ICON_BLUETOOTH, "Connect by Bluetooth", "DualSense, Xbox, Switch Pro and Joy-Con.", "You choose the controller, and OneFamily says what to do, step by step." },
        { ICON_USB, "Connect with a cable", "All of them, also PC gamepads.", "Plug it into the PS4 and press a button: it appears here by itself." }
    };
    for (int i = 0; i < 2; i++) {
        const int x = CONTENT_X + i * (w + GAP), y = CONTENT_Y;
        const bool selected = i == 0 && line == ControllersView::CONNECT_LINE;
        draw_card(scene, x, y, w, h, selected);
        draw_circle(scene, x + 72, y + 76, 40, i == 0 ? COLOR_BLUE : COLOR_WELL);
        draw_icon(scene, WAYS[i].icon, x + 72, y + 76, COLOR_WHITE);
        draw_text(scene, WAYS[i].title, fontTitle, x + 136, y + 76, w - 160, COLOR_WHITE);
        draw_paragraph(scene, WAYS[i].which, fontCardDesc, x + 32, y + 156, w - 64, y + 200, COLOR_WHITE);
        draw_paragraph(scene, WAYS[i].how, fontCardDesc, x + 32, y + 212, w - 64, y + h - 80, COLOR_TEXT_DIM);
        if (i == 0) {
            draw_button(scene, BTN_CROSS, x + 50, y + h - 44, selected ? 255 : 130);
            draw_text(scene, "Start", fontValue, x + 84, y + h - 44, 300, selected ? COLOR_WHITE : COLOR_TEXT_DIM);
        }
    }

    Color color = COLOR_TEXT_DIM;
    const char* keyboard = kbm_state(view, color);
    const struct { ControllersView::Line line; IconId icon; const char *title, *desc, *value; Color color; } rows[3] = {
        { ControllersView::KBM_LINE, ICON_KEYBOARD, "Mouse and Keyboard", "Use them as a controller, in games and in the menus.", keyboard, color },
        { ControllersView::DS4_LINE, ICON_TESTER, "DualShock 4", "It works without OneFamily. Here you can move its buttons and set its deadzones.",
          view.ds4.enabled ? "On in games" : "", COLOR_GREEN },
        { ControllersView::HELP_LINE, ICON_TARGET, "It does not connect?", running ? "Diagnostics checks the PS4 and says what to do." :
          "OneFamily is not running, so no controller can work. Diagnostics says what to do.", "", COLOR_TEXT_DIM }
    };
    for (int i = 0; i < 3; i++) {
        const int rowH = 112, y = CONTENT_Y + h + GAP + i * (rowH + GAP), cy = y + rowH / 2, right = CONTENT_X + CONTENT_W - PAD;
        const bool selected = line == rows[i].line;
        const Color text = i == 2 && !running ? COLOR_YELLOW : selected ? COLOR_TEXT : COLOR_TEXT_DIM;
        draw_card(scene, CONTENT_X, y, CONTENT_W, rowH, selected);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, selected ? COLOR_BLUE : COLOR_WELL);
        draw_icon(scene, rows[i].icon, CONTENT_X + PAD + 32, cy, selected ? COLOR_WHITE : COLOR_TEXT);
        draw_text(scene, rows[i].title, fontCardTitle, CONTENT_X + 116, cy - 18, 700, COLOR_WHITE);
        draw_text(scene, rows[i].desc, fontCardDesc, CONTENT_X + 116, cy + 19, 990, text);
        draw_icon(scene, ICON_NEXT, right - 12, cy, selected ? COLOR_WHITE : COLOR_TEXT_DIM);
        draw_text_right(scene, rows[i].value, fontValue, right - 40, cy, 236, rows[i].color);
    }

    const Hint hints[] = { { BTN_L1, BTN_R1, "Tabs", false }, { BTN_ARROWS, BTN_NONE, "Choose", true },
                           { BTN_CROSS, BTN_NONE, line == ControllersView::CONNECT_LINE ? "Start" : "Open", true }, { BTN_OPTIONS, BTN_NONE, "Exit", false } };
    draw_footer(scene, ICON_TESTER, view.cards.empty() ? "No controller connected" : "No other controller connected", "Up to 4 at the same time", COLOR_TEXT_DIM, hints, 4);
}

void UI::render_controllers(Scene2D* scene, const ControllersView& view) {
    if (view.first_time()) return render_first_time(scene, view);
    draw_page_title(scene, "Controllers", "Open a controller to change it.", CONTENT_W);
    const ControllersView::Line line = view.shown_line();
    const KbmStatus& kbm = view.status.kbm;

    // The controllers, then how to connect another one
    const int listW = 860, cardH = 122, count = (int)view.cards.size(), lineH = count < 4 ? cardH : 88, right = CONTENT_X + listW - PAD, tx = CONTENT_X + 116;
    for (int i = 0; i < count; i++) {
        const PadCard& card = view.cards[i];
        const PadStatus& pad = card.pad;
        const int y = CONTENT_Y + i * (cardH + GAP), cy = y + cardH / 2;
        draw_card(scene, CONTENT_X, y, listW, cardH, line == ControllersView::PADS && i == view.selected);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, COLOR_BLUE);
        if (pad.slot > 0) draw_text_centered(scene, format("P%d", pad.player), fontCardTitle, CONTENT_X + PAD + 32, cy, 60, COLOR_WHITE);
        else draw_icon(scene, ICON_TESTER, CONTENT_X + PAD + 32, cy, COLOR_WHITE);
        draw_text(scene, card.native ? "DualShock 4" : pad.name, fontCardTitle, tx, y + 42, 500, COLOR_WHITE);
        const PadState state = pad_state(card, view);
        draw_icon(scene, state.icon, tx + 12, y + 82, state.color);
        draw_text(scene, state.text, fontValue, tx + 38, y + 82, 420, state.color);
        if (card.native) continue;
        const char* link = pad.bluetooth ? "Bluetooth" : "USB";
        draw_text_right(scene, link, fontValue, right, y + 42, 160, COLOR_TEXT);
        draw_icon(scene, pad.bluetooth ? ICON_BLUETOOTH : ICON_USB, right - scene->GetTextWidth(link, fontValue) - 26, y + 42, COLOR_BLUE_BRIGHT);
        if (pad.battery >= 0) {
            draw_text_right(scene, format("%d%%", pad.battery), fontValue, right, y + 82, 80, COLOR_TEXT);
            draw_bar(scene, right - 210, y + 77, 136, 10, pad.battery, battery_color(pad.battery));
        }
    }
    const int places = 4 - count - (kbm.slot > 0 ? 1 : 0);
    Color kbmColor = COLOR_TEXT_DIM;
    const char* kbmText = kbm_state(view, kbmColor);
    const struct { ControllersView::Line line; IconId icon; const char *title, *desc; std::string value; Color color; } lines[2] = {
        { ControllersView::CONNECT_LINE, ICON_BLUETOOTH, "Connect Another", "By Bluetooth, or just plug in its cable.",
          places <= 0 ? std::string("No place free") : format(places == 1 ? "%d place free" : "%d places free", places), COLOR_TEXT_DIM },
        { ControllersView::KBM_LINE, ICON_KEYBOARD, "Mouse and Keyboard", kbm_found(kbm), kbmText, kbmColor }
    };
    for (int i = 0; i < 2; i++) {
        const int y = CONTENT_Y + count * (cardH + GAP) + i * (lineH + GAP), cy = y + lineH / 2;
        const bool selected = line == lines[i].line, player = i == 1 && kbm.slot > 0;
        draw_card(scene, CONTENT_X, y, listW, lineH, selected);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, selected || player ? COLOR_BLUE : COLOR_WELL);
        if (player) draw_text_centered(scene, format("P%d", kbm.player), fontCardTitle, CONTENT_X + PAD + 32, cy, 60, COLOR_WHITE);
        else draw_icon(scene, lines[i].icon, CONTENT_X + PAD + 32, cy, selected ? COLOR_WHITE : COLOR_TEXT);
        draw_text(scene, lines[i].title, fontCardTitle, tx, cy - 17, 500, COLOR_WHITE);
        draw_text(scene, lines[i].desc, fontCardDesc, tx, cy + 17, 500, selected ? COLOR_TEXT : COLOR_TEXT_DIM);
        draw_text_right(scene, lines[i].value, fontValue, right, cy, 210, lines[i].color);
    }

    // What is selected
    const int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, bottom = CONTENT_Y + CONTENT_H;
    int y = CONTENT_Y;
    const PadCard* current = line == ControllersView::PADS ? view.current() : NULL;
    bool open = true, canFind = false;
    if (line == ControllersView::CONNECT_LINE) {
        const HidStatus& st = view.status;
        static const char* const BRANDS[] = { "None", "Nintendo", "Nintendo", "Older Xbox One", "Xbox", "Nintendo and Xbox" };
        const bool brandOn = st.more_bluetooth == 1 && st.more_setting > 0 && st.more_setting <= 5;
        const Fact facts[] = {
            { "DualSense", st.bluetooth_ready > 0 ? "Yes" : "No", st.bluetooth_ready > 0 ? COLOR_GREEN : COLOR_TEXT_DIM },
            { "DualSense Edge", st.edge_state == 1 ? "Yes" : "No", st.edge_state == 1 ? COLOR_GREEN : COLOR_TEXT_DIM },
            { "Other brands", brandOn ? BRANDS[st.more_setting] : BRANDS[0], brandOn ? COLOR_GREEN : COLOR_TEXT_DIM }
        };
        y = draw_facts(scene, ICON_BLUETOOTH, "Ready for Bluetooth", facts, 3, x, y, w);
        draw_card(scene, x, y, w, bottom - y);
        draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
        draw_action(scene, BTN_CROSS, "Connect by Bluetooth", "OneFamily says what to do", x, y + 98, w);
        draw_paragraph(scene, st.bluetooth_both == 1 ? "This PS4 can use Nintendo and Xbox at the same time, next to a DualSense." :
                       st.bluetooth_both == 0 ? "A DualSense and one other brand can be used at the same time. The others work with a cable." :
                       "The other brands are used next to a DualSense. With a cable every controller works.",
                       fontCardDesc, x + PAD, y + 172, w - 2 * PAD, bottom - 16, COLOR_TEXT);
    } else if (line == ControllersView::KBM_LINE) {
        const bool on = view.kbm.cfg.enabled != 0;
        const Fact facts[] = {
            { "Use as a controller", on ? "On" : "Off", on ? COLOR_GREEN : COLOR_TEXT_DIM },
            { "Player", kbm.slot > 0 ? format("%d", kbm.player) : std::string("None"), COLOR_WHITE },
            { "Keys", changes_text(view.kbm.changes()), view.kbm.changes() ? COLOR_BLUE_BRIGHT : COLOR_WHITE },
            { "Mouse speed", format("%d", view.kbm.cfg.speed), COLOR_WHITE }
        };
        y = draw_facts(scene, ICON_MOUSE, "Mouse and Keyboard", facts, 4, x, y, w);
        draw_card(scene, x, y, w, bottom - y);
        draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
        draw_action(scene, BTN_CROSS, on ? "Open" : "Open and turn it on", "Keys, mouse speed, try the aim", x, y + 98, w);
        const int note = draw_note(scene, "By USB, also with one wireless receiver for both.", x + PAD, bottom - 18, w - 2 * PAD, COLOR_YELLOW);
        draw_paragraph(scene, "Together they are one player, as a DualShock 4, in games and in the PS4 menus.", fontCardDesc, x + PAD, y + 166, w - 2 * PAD, note - 8, COLOR_TEXT);
    } else if (current && current->native) {
        const Fact facts[] = {
            { "Changes in games", view.ds4.enabled ? "On" : "Off", view.ds4.enabled ? COLOR_GREEN : COLOR_TEXT_DIM },
            { "Buttons", changes_text(current->changes), current->changes ? COLOR_BLUE_BRIGHT : COLOR_WHITE },
            { "Users with their own", format("%d", view.ds4.count - 1), COLOR_WHITE }
        };
        y = draw_facts(scene, ICON_INFO, "DualShock 4", facts, 3, x, y, w);
        draw_card(scene, x, y, w, bottom - y);
        draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
        draw_action(scene, BTN_CROSS, "Open", "Buttons, deadzones and vibration", x, y + 98, w);
        draw_note(scene, "Only for games. On the home screen and in the menus the controller stays as it is.", x + PAD, bottom - 18, w - 2 * PAD, COLOR_YELLOW);
    } else if (current) {
        const PadStatus& pad = current->pad;
        const bool sense = pad.is_dualsense() && pad.bluetooth;
        open = !pad.waits_for_grip();
        canFind = pad.vibration && pad.slot > 0 && pad.silent != 1;
        if (pad.waits_for_grip()) {
            render_grip_help(scene, x, y, w);
        } else if (pad.silent == 1 || (pad.silent == 2 && sense)) {
            render_silent_help(scene, x, y, w, pad.silent == 1);
        } else {
            const std::string player = player_name(pad);
            const Fact facts[] = {
                { "Player", player, COLOR_WHITE },
                { "Connection", pad.bluetooth ? "Bluetooth" : "USB", COLOR_WHITE },
                { "Battery", battery_text(pad), pad.battery < 0 ? COLOR_TEXT_DIM : COLOR_WHITE },
                { "Buttons", changes_text(current->changes), current->changes ? COLOR_BLUE_BRIGHT : COLOR_WHITE }
            };
            y = draw_facts(scene, ICON_INFO, pad.name, facts, 4, x, y, w);
            draw_card(scene, x, y, w, bottom - y);
            draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
            draw_action(scene, BTN_CROSS, "Open", sense ? "Buttons, lights, vibration, sound" : "Buttons and settings, and try it", x, y + 98, w);
            if (canFind) draw_action(scene, BTN_SQUARE, "Find it", "It vibrates for a moment", x, y + 180, w);
        }
    }

    Hint hints[5] = { { BTN_L1, BTN_R1, "Tabs", false }, { BTN_ARROWS, BTN_NONE, "Choose", true } };
    int n = 2;
    if (open) hints[n++] = Hint{ BTN_CROSS, BTN_NONE, line == ControllersView::CONNECT_LINE ? "Connect" : "Open", true };
    if (canFind) hints[n++] = Hint{ BTN_SQUARE, BTN_NONE, "Find", false };
    hints[n++] = Hint{ BTN_OPTIONS, BTN_NONE, "Exit", false };
    draw_footer(scene, ICON_TESTER, format(count == 1 ? "%d controller connected" : "%d controllers connected", count), "Up to 4 at the same time", COLOR_TEXT_DIM, hints, n);
}

// A Joy-Con has no virtual pad until two buttons tell how it is held
void UI::render_grip_help(Scene2D* scene, int x, int y, int w) {
    draw_card(scene, x, y, w, CONTENT_H);
    draw_card_title(scene, ICON_INFO, "How do you hold it?", x, y, w);
    draw_paragraph(scene, "As on the Nintendo Switch, two buttons choose it:", fontCardDesc, x + PAD, y + 92, w - 2 * PAD, y + 160, COLOR_TEXT);
    static const char* const HOW[2][2] = { { "L + R", "Left and right Joy-Con together, as one controller." }, { "SL + SR", "One Joy-Con sideways, for one player." } };
    for (int i = 0; i < 2; i++) {
        int cy = y + 210 + i * 140;
        draw_panel(scene, x + PAD, cy - 28, 124, 56, 12, COLOR_SELECTED, COLOR_BLUE, 2);
        draw_text_centered(scene, HOW[i][0], fontValue, x + PAD + 62, cy, 110, COLOR_WHITE);
        draw_paragraph(scene, HOW[i][1], fontCardDesc, x + PAD + 144, cy - 16, w - 2 * PAD - 144, cy + 90, COLOR_TEXT);
    }
    draw_note(scene, "The PS4 asks who uses the controller only after this choice.", x + PAD, y + CONTENT_H - 20, w - 2 * PAD, COLOR_TEXT_DIM);
}

// Issues #120, #125: the link is up, but the DualSense stops after two reports
// In Safe mode it may also just wait for a button: certain = false
void UI::render_silent_help(Scene2D* scene, int x, int y, int w, bool certain) {
    draw_card(scene, x, y, w, CONTENT_H);
    draw_card_title(scene, certain ? ICON_FAIL : ICON_INFO, certain ? "It sends nothing" : "No buttons yet", x, y, w);
    draw_paragraph(scene, certain ? "The PS4 and the DualSense are connected, but no buttons arrive." :
                   "Press a button on the DualSense. If nothing changes here:", fontCardDesc, x + PAD, y + 92, w - 2 * PAD, y + 178, COLOR_TEXT);
    static const char* const steps[3] = {
        "Hold PS on the DualSense for 10 seconds, until its light turns off.",
        "Do not touch it for 6 minutes.",
        "Press PS once."
    };
    for (int i = 0; i < 3; i++) {
        int cy = y + 226 + i * 112;
        draw_circle(scene, x + PAD + 20, cy, 20, COLOR_SELECTED);
        draw_text_centered(scene, format("%d", i + 1), fontValue, x + PAD + 20, cy, 30, COLOR_WHITE);
        draw_paragraph(scene, steps[i], fontCardDesc, x + PAD + 60, cy - (i == 0 ? 16 : 0), w - 2 * PAD - 60, cy + 60, COLOR_TEXT);
    }
    draw_note(scene, "Known problem, not solved yet. Your settings are not the cause.", x + PAD, y + CONTENT_H - 20, w - 2 * PAD, COLOR_YELLOW);
}

// One row of the page of a controller, or of a page that it opens, and its explanation
UI::SettingRow UI::pad_row(PadRow row, const AppConfig& cfg, const ControllersView& view, const char** help) const {
    static const Color SAMPLES[6] = { { 0, 112, 209 }, { 255, 40, 40 }, { 40, 220, 40 }, { 160, 40, 255 }, { 0, 230, 255 }, { 245, 245, 245 } };
    const PadStatus& pad = view.pad;
    const HidStatus& st = view.status;
    const int color = cfg.ds_lightbar_color, vibration = cfg.ds_vibration, volume = cfg.ds_speaker_volume;
    const bool noAudio = st.fw_bcd && st.fw_bcd < 0x0900;
    switch (row) {
        case ROW_BUTTONS:
            *help = pad.is_generic() ? "Move a button, turn off a broken one, or set a stick that moves the wrong way." : "Move a button, turn off a broken one, or use an extra button for something else.";
            return SettingRow{ ICON_REMAP, "Buttons", "What every button does.", PAGE(changes_text(view.pad_changes())) };
        case ROW_LIGHTS:
            *help = "Color and brightness of the lightbar, and the white lights below the touchpad.";
            return SettingRow{ ICON_LIGHTBAR, "Lights", "Lightbar and player lights.", PAGE(option(ConfigManager::DS_LIGHTBAR_OPTIONS, cfg.ds_lightbar_mode)) };
        case ROW_VIBRATION:
            *help = "Square tries it now. Less vibration also saves battery.";
            return SettingRow{ ICON_VIBRATION, "Vibration Strength", cfg.rumble_index == 1 ? "Vibration is off in Settings." : cfg.ds_bt_mode == 0 ? "Needs Extended mode." : "Lower it if it is too strong.",
                vibration == 0 ? "Off" : vibration < 50 ? "Weak" : vibration < 75 ? "Medium" : vibration < 100 ? "Strong" : "Full", vibration > 0, vibration < 100, NULL, vibration, false, false };
        case ROW_TRIGGERS:
            *help = "L2 and R2 can become harder to pull, or vibrate. It stays the same in every game.";
            return SettingRow{ ICON_TRIGGER, "Adaptive Triggers", "Resistance of L2 and R2.", PAGE(option(ConfigManager::DS_TRIGGER_OPTIONS, cfg.ds_trigger_mode)) };
        case ROW_SOUND:
            *help = "Game sounds from the speaker of the controller, their volume, and the mute button.";
            return SettingRow{ ICON_SPEAKER, "Sound", "Game sounds and mute button.", PAGE(cfg.ds_game_audio ? "On" : "Off") };
        case ROW_BT_MODE:
            *help = "Extended: with vibration, motion sensors, touchpad and triggers. Safe: only buttons and sticks, if Extended does not work well.";
            return SettingRow{ ICON_BLUETOOTH, "Bluetooth Mode", cfg.ds_bt_mode == 1 ? "Everything works." : "Buttons and sticks only.", STEPS(DS_BT_MODE_OPTIONS, cfg.ds_bt_mode) };
        case ROW_LAYOUT:
            *help = "By position: the bottom button is Cross, as on a PS4 controller. By letter: A is Circle and B is Cross.";
            return SettingRow{ ICON_LAYOUT, "Layout", "For every Nintendo controller.", TOGGLE(SWITCH_OPTIONS, cfg.switch_index) };
        case ROW_BACK_BUTTON:
            *help = "The Back or View button of Xbox controllers and the Minus button of Nintendo controllers always do the same.";
            return SettingRow{ ICON_BACK, pad.is_nintendo() ? "Minus Button" : pad.is_xbox() ? "View Button" : "Back Button",
                pad.is_nintendo() ? "The Xbox View button follows it." : "The Nintendo Minus follows it.", TOGGLE(BACK_BUTTON_OPTIONS, cfg.back_button_index) };
        case ROW_SHORTCUT:
            *help = "Hold this button with Up, Left or Right for a click of the touchpad, or with the right stick for a swipe. Alone it still works.";
            return SettingRow{ ICON_TOUCHPAD, "Touchpad Shortcut", "For every controller.", STEPS(COMBO_MODIFIER_OPTIONS, cfg.combo_modifier_index) };
        case ROW_SIMPLE:
            *help = "Turn it on if the controller stops answering. Then it has no vibration and no motion sensors.";
            return SettingRow{ ICON_BLUETOOTH, "Simple Mode", "Buttons and sticks only.", cfg.more_bluetooth == 2 ? "On" : "Off", true, true, NULL, -1, false, false };
        case ROW_TRY:
            *help = "The Input Tester shows this controller. Circle comes back here.";
            return SettingRow{ ICON_BUTTONS, "Try It", "Buttons, sticks and triggers, live.", PAGE("") };
        case ROW_LIGHTBAR:
            *help = "From the game: most games show the color of the player. Battery: green, yellow or red.";
            return SettingRow{ ICON_LIGHTBAR, "Lightbar", "What it shows while you play.", STEPS(DS_LIGHTBAR_OPTIONS, cfg.ds_lightbar_mode) };
        case ROW_COLOR:
            *help = "Used when the lightbar shows one color.";
            return SettingRow{ ICON_COLOR, "Color", "For a lightbar with one color.", option(ConfigManager::DS_COLOR_OPTIONS, color),
                color > 0, color < (int)ConfigManager::DS_COLOR_OPTIONS.size() - 1, color >= 0 && color < 6 ? &SAMPLES[color] : NULL, -1, false, false };
        case ROW_BRIGHTNESS:
            *help = "Less light also saves battery.";
            return SettingRow{ ICON_BRIGHTNESS, "Brightness", "Lightbar and player lights.", STEPS(DS_BRIGHTNESS_OPTIONS, cfg.ds_brightness) };
        case ROW_PLAYER_LIGHTS:
            *help = "They show which player you are.";
            return SettingRow{ ICON_PLAYERS, "Player Lights", "White lights below the touchpad.", STEPS(DS_PLAYER_LEDS_OPTIONS, cfg.ds_player_leds) };
        case ROW_TRIGGER_EFFECT:
            *help = cfg.ds_trigger_mode == 1 ? "Hair Trigger: a short pull with a click, for shooters." : cfg.ds_trigger_mode == 2 ? "Resistance: the trigger is harder to pull all the way." :
                    cfg.ds_trigger_mode == 3 ? "Vibration: the trigger vibrates while you pull it." : cfg.ds_trigger_mode == 4 ? "Stop at the End: only the last part is hard, like a brake." :
                    "Off: the triggers are like the ones of a DualShock 4.";
            return SettingRow{ ICON_EFFECT, "Effect", "The same in every game.", STEPS(DS_TRIGGER_OPTIONS, cfg.ds_trigger_mode) };
        case ROW_TRIGGER_TARGET:
            *help = "The other trigger stays normal.";
            return SettingRow{ ICON_TARGET, "Triggers", "Which ones have the effect.", STEPS(DS_TRIGGER_TARGET_OPTIONS, cfg.ds_trigger_target) };
        case ROW_GAME_AUDIO:
            *help = "The sounds that a game sends to the speaker of a DualShock 4. OneFamily adds a small GoldHEN plugin for it. Restart the game after a change.";
            return SettingRow{ ICON_DUALSENSE, "Game Audio", noAudio ? "Needs firmware 9.00 or later." :
                st.audio_state == 2 ? "Not available on this firmware yet." : st.audio_state == 3 || st.audio_state == 4 ? "Off after a problem, see Diagnostics." :
                st.fw_bcd == 0 || st.fw_bcd == 0x0900 || st.audio_state == 5 ? "Controller sounds of games." : "Not tried on this firmware yet.", TOGGLE(DS_GAME_AUDIO_OPTIONS, cfg.ds_game_audio) };
        case ROW_VOLUME:
            *help = "Square mutes the speaker, and turns it on again.";
            return SettingRow{ ICON_SPEAKER, "Speaker Volume", cfg.ds_game_audio ? "Volume of Game Audio." : "Used when Game Audio is on.",
                volume <= 0 ? std::string("Muted") : format("%d%%", volume), volume > 0, volume < 100, NULL, volume, false, false };
        default:
            *help = "Default: it does nothing in games. More choices are in Buttons.";
            return SettingRow{ ICON_MUTE, "Mute Button", "The one below the PS button.", TOGGLE(DS_MUTE_OPTIONS, cfg.ds_mute_action) };
    }
}

// What the controller shows with these settings
void UI::render_lights(Scene2D* scene, const AppConfig& cfg, const ControllersView& view, int x, int y, int w, int h) {
    static const Color COLORS[6] = { { 0, 112, 209 }, { 255, 40, 40 }, { 40, 220, 40 }, { 160, 40, 255 }, { 0, 230, 255 }, { 245, 245, 245 } };
    static const int PLAYERS[4] = { 0x04, 0x0A, 0x15, 0x1B };
    const int player = view.pad.player >= 1 && view.pad.player <= 4 ? view.pad.player - 1 : 0;
    Color bar = cfg.ds_lightbar_mode == 1 ? COLORS[cfg.ds_lightbar_color >= 0 && cfg.ds_lightbar_color < 6 ? cfg.ds_lightbar_color : 0] :
                cfg.ds_lightbar_mode == 2 ? battery_color(view.pad.battery < 0 ? 100 : view.pad.battery) : cfg.ds_lightbar_mode == 3 ? COLOR_OFF : COLORS[player];
    const int light = cfg.ds_brightness == 2 ? 45 : cfg.ds_brightness == 1 ? 70 : 100;
    if (cfg.ds_lightbar_mode != 3) bar = Color{ (uint8_t)(bar.r * light / 100), (uint8_t)(bar.g * light / 100), (uint8_t)(bar.b * light / 100) };
    const int leds = cfg.ds_player_leds == 1 ? 0x1F : cfg.ds_player_leds == 2 ? 0 : PLAYERS[player], cx = x + w / 2, ty = y + 96;
    const uint8_t white = (uint8_t)(255 * light / 100);
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_DUALSENSE, cfg.ds_lightbar_mode == 0 ? "For example" : "Now", x, y, w);
    draw_panel(scene, cx - 150, ty, 300, 116, 22, COLOR_WELL, COLOR_OFF, 2);
    draw_panel(scene, cx - 164, ty + 8, 8, 92, 4, bar, bar, 0);
    draw_panel(scene, cx + 156, ty + 8, 8, 92, 4, bar, bar, 0);
    draw_text_centered(scene, "Touchpad", fontCardDesc, cx, ty + 58, 260, COLOR_TEXT_DIM);
    for (int i = 0; i < 5; i++) draw_circle(scene, cx - 56 + i * 28, ty + 150, 6, leds >> i & 1 ? Color{ white, white, white } : COLOR_WELL);
}

// One page for every controller, and Lights, Adaptive Triggers and Sound of a DualSense
void UI::render_pad(Scene2D* scene, const AppConfig& cfg, const ControllersView& view) {
    const PadStatus& pad = view.pad;
    const bool sub = view.page != ControllersView::PAD, sense = pad.is_dualsense() && pad.bluetooth;
    if (sub) {
        draw_page_title(scene, view.page == ControllersView::LIGHTS ? "DualSense Lights" : view.page == ControllersView::SOUND ? "DualSense Sound" : "Adaptive Triggers", "Changes are for every DualSense.", CONTENT_W);
    } else {
        draw_page_title(scene, pad.name.c_str(), sentences(std::string(tr(player_name(pad))) + ", " + tr(pad.bluetooth ? "Bluetooth" : "USB") + ".",
                        sense ? "Changes are for every DualSense." : "Changes are for every controller of this kind."), CONTENT_W);
    }
    const std::vector<PadRow> kinds = view.rows(cfg);
    const int count = (int)kinds.size(), selected = std::min(view.selected_row(), count - 1), listW = 860;
    std::vector<SettingRow> rows;
    const char *help = "", *text = "";
    for (int i = 0; i < count; i++) {
        rows.push_back(pad_row(kinds[i], cfg, view, &help));
        if (i == selected) text = help;
    }
    draw_rows(scene, &rows[0], count, selected, CONTENT_X, listW, sub ? 110 : count > 7 ? 82 : 94, sub ? GAP : count > 7 ? 12 : 14, sub ? 300 : 280);

    const int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x, bottom = CONTENT_Y + CONTENT_H;
    int y = CONTENT_Y;
    const bool silent = pad.silent == 1 || (pad.silent == 2 && sense);
    if (!sub && silent) {
        render_silent_help(scene, x, y, w, pad.silent == 1);
    } else if (sub) {
        if (view.page == ControllersView::LIGHTS) {
            render_lights(scene, cfg, view, x, y, w, 292);
            y += 292 + GAP;
        }
        draw_text_card(scene, rows[selected].icon, rows[selected].title, text, view.page != ControllersView::SOUND && !pad.extended ? "Needs Extended mode." : "", x, y, w, 300);
    } else {
        PadCard card;
        card.pad = pad;
        const PadState state = pad_state(card, view);
        const bool ext = pad.extended;
        const char* const yes = "Available", *const no = "Not available";
        char id[16];
        snprintf(id, sizeof(id), "%04X:%04X", pad.vid, pad.pid);
        Fact facts[5] = {
            { "Battery", battery_text(pad), pad.battery < 0 ? COLOR_TEXT_DIM : COLOR_WHITE },
            { "Vibration", !pad.vibration ? no : pad.is_generic() ? "If it has motors" : yes, pad.vibration ? COLOR_GREEN : COLOR_TEXT_DIM },
            { sense ? "Motion, touchpad" : "Motion", pad.motion || (sense && ext) ? yes : no, pad.motion || (sense && ext) ? COLOR_GREEN : sense ? COLOR_YELLOW : COLOR_TEXT_DIM },
            { "Adaptive Triggers", ext ? yes : no, ext ? COLOR_GREEN : COLOR_YELLOW },
            { "Controller ID", id, COLOR_TEXT_DIM }
        };
        if (!sense) facts[3] = facts[4];
        y = draw_facts(scene, state.icon, !strcmp(state.text, "Working") ? "It works" : state.text, facts, sense ? 5 : 4, x, y, w);

        const HidStatus& st = view.status;
        const char* reason = !sense || ext ? "" :
            st.extended_state == 3 || (st.extended_state < 0 && st.fw_bcd && st.fw_bcd < 0x0900) ? "Extended mode is not available on this firmware." :
            st.extended_state == 4 ? "Off: the PS4 stopped after the last try of Extended mode." :
            st.extended_state == 2 ? "Off: no buttons arrived with Extended mode on this PS4." :
            pad.extended_refused ? "The PS4 does not accept Extended mode for this controller." :
            cfg.ds_bt_mode == 0 ? "" : "Extended mode is off, or the controller is still connecting.";
        draw_text_card(scene, rows[selected].icon, rows[selected].title, text, reason, x, y, w, bottom - y);
    }

    Hint hints[4];
    int n = 0;
    const SettingRow& row = rows[selected];
    if (row.page) { hints[n++] = Hint{ BTN_ARROWS, BTN_NONE, "Choose", false }; hints[n++] = Hint{ BTN_CROSS, BTN_NONE, "Open", true }; }
    else hints[n++] = Hint{ BTN_ARROWS, BTN_NONE, "Change", true };
    if (!sub && pad.vibration && pad.slot > 0 && pad.silent != 1 && !(sense && cfg.ds_vibration == 0) && cfg.rumble_index == 0)
        hints[n++] = Hint{ BTN_SQUARE, BTN_NONE, kinds[selected] == ROW_VIBRATION ? "Try" : "Find", kinds[selected] == ROW_VIBRATION };
    if (kinds[selected] == ROW_VOLUME) hints[n++] = Hint{ BTN_SQUARE, BTN_NONE, "Mute", true };
    hints[n++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, sense ? ICON_DUALSENSE : ICON_TESTER, "Saved at once", kinds[selected] == ROW_GAME_AUDIO ? "Restart the game to use it" : "No restart of the game needed", COLOR_TEXT_DIM, hints, n);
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

        SettingRow value = { ICON_REMAP, "", "", profile.value(i), true, true, NULL, -1, true, false };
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
        SettingRow value = { ICON_REMAP, "", "", profile.extra_value(i), true, true, NULL, -1, true, false };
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
        SettingRow value = { ICON_REMAP, "", "", profile.stick_changed(i) ? "Changed" : "Default", false, false, NULL, -1, false, false };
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
    int w = 940, h = 400, cx = 960, x = cx - w / 2, y = 540 - h / 2;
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
        draw_text_centered(scene, "To type again: turn this off, then plug them in again.", fontCardDesc, cx, y + 216, w - 60, COLOR_TEXT);
        draw_text_centered(scene, "Leave it off for games with their own mouse support.", fontCardDesc, cx, y + 262, w - 60, COLOR_YELLOW);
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
        draw_text_centered(scene, "Restart the game that is open now to use it.", fontCardDesc, cx, y + 216, w - 60, COLOR_TEXT);
        draw_text_centered(scene, "If a game does not start any more, turn it off here.", fontCardDesc, cx, y + 262, w - 60, COLOR_YELLOW);
        draw_button(scene, BTN_CROSS, cx - 160, y + 334);
        draw_text(scene, "Turn on", fontValue, cx - 132, y + 334, 120, COLOR_WHITE);
        draw_button(scene, BTN_CIRCLE, cx + 40, y + 334);
        draw_text(scene, "Not now", fontValue, cx + 68, y + 334, 160, COLOR_WHITE);
        return;
    }
    draw_icon(scene, ICON_REMAP, cx, y + 66, COLOR_BLUE_BRIGHT);
    draw_text_centered(scene, "Keep the new buttons?", fontTitle, cx, y + 128, w - 80, COLOR_WHITE);
    draw_text_centered(scene, "They are already active. Without an answer the old ones come back,", fontCardDesc, cx, y + 178, w - 60, COLOR_TEXT);
    draw_text_centered(scene, "so a wrong choice cannot lock you out.", fontCardDesc, cx, y + 212, w - 60, COLOR_TEXT);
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
    #define PERCENT(v) Pct::text(v), v > 0, v < 50, NULL, -1, false, false
    const SettingRow rows[] = {
        { ICON_TESTER, "Changes in Games", "Restart the game after you change this.", view.ds4.enabled ? "On" : "Off", true, true, NULL, -1, false, false },
        { ICON_PLAYERS, "User", view.ds4User == 0 ? "Every PS4 user without own settings." : own ? "This user has own settings." : "Same as All users until a change.",
          view.ds4_user_name(), view.ds4User > 0, view.ds4User + 1 < (int)view.ds4Users.size(), NULL, -1, false, false },
        { ICON_REMAP, "Buttons", "Move them, or turn off a broken one.", PAGE(changes_text(buttons.changes())) },
        { ICON_DEADZONE, "Left Stick Deadzone", "Raise it if the left stick drifts.", PERCENT(s.left) },
        { ICON_DEADZONE, "Right Stick Deadzone", "Raise it if the right stick drifts.", PERCENT(s.right) },
        { ICON_TRIGGER, "L2 Deadzone", "Ignores the first part of the trigger.", PERCENT(s.l2) },
        { ICON_TRIGGER, "R2 Deadzone", "Raise it if R2 is pressed by itself.", PERCENT(s.r2) },
        { ICON_VIBRATION, "Vibration Strength", "Less vibration also saves battery.", s.vibration == 0 ? "Off" : s.vibration < 50 ? "Weak" : s.vibration < 100 ? "Medium" : "Full", s.vibration > 0, s.vibration < 100, NULL, -1, false, false }
    };
    const int listW = 860;
    #undef PERCENT
    draw_rows(scene, rows, sizeof(rows) / sizeof(rows[0]), view.ds4Card, CONTENT_X, listW, 82, 12, 300);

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
        draw_paragraph(scene, "gamepad_helper changes the same buttons. Use only one of the two.", fontCardDesc, x + PAD, y + 92, w - 2 * PAD, y + 180, COLOR_TEXT);
        draw_paragraph(scene, "Remove its line from /data/GoldHEN/plugins.ini, or turn the changes off here.", fontCardDesc, x + PAD, y + 204, w - 2 * PAD, y + h - 16, COLOR_TEXT);
    } else {
        draw_text_card(scene, view.ds4.enabled ? ICON_OK : ICON_INFO, view.ds4.enabled ? "On" : "Off", view.ds4.enabled ? "New games use these settings. Restart a game that is already open." :
                       "Games read the controller directly. Turn it on to use your settings.", "Plugins must be on in the GoldHEN settings. If a game does not start, turn this off.", x, y, w, h);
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
        { ICON_KEYBOARD, "Use as a Controller", "The PS4 stops using them to type.", c.enabled ? "On" : "Off", true, true, NULL, -1, false, false },
        { ICON_REMAP, "Keys", "What every key and mouse button does.", PAGE(changes_text(k.changes())) },
        { ICON_MOUSE, "Mouse Speed", "How far the camera turns.", format("%d", c.speed), c.speed > 1, c.speed < 20, NULL, c.speed * 5, false, false },
        { ICON_TARGET, "Speed While Aiming", "Used while L2 is pressed.", format("%d%%", c.aim), c.aim > 25, c.aim < 100, NULL, c.aim, false, false },
        { ICON_SWAP, "Up and Down", "Which way the mouse moves the camera.", c.invert ? "Inverted" : "Normal", true, true, NULL, -1, false, false },
        { ICON_DEADZONE, "Deadzone of the Game", "Raise it if slow movements do nothing.", format("%d%%", c.deadzone), c.deadzone > 0, c.deadzone < 40, NULL, -1, false, false },
        { ICON_EFFECT, "Smoothing", "Softer, but later. Low suits 30 fps.", SMOOTHING[c.smoothing & 3], c.smoothing > 0, c.smoothing < 3, NULL, -1, false, false },
        { ICON_TRIGGER, "Aim Key (L2)", "Hold it, or press it once.", c.aim_toggle ? "Press once" : "Hold", true, true, NULL, -1, false, false }
    };
    const int listW = 860;
    draw_rows(scene, rows, sizeof(rows) / sizeof(rows[0]), view.testMode ? -1 : k.card, CONTENT_X, listW, 82, 12, 300);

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
    const int note = draw_note(scene, c.enabled ? "To type on the PS4 again: turn this off, then plug them in again." : "Leave it off for games with their own mouse support.",
                               x + PAD, y + h - 18, w - 2 * PAD, COLOR_YELLOW);
    draw_paragraph(scene, text, fontCardDesc, x + PAD, y + 84, w - 2 * PAD, note - 6, COLOR_TEXT);

    if (view.testMode) {
        const Hint hints[] = { { BTN_R3, BTN_NONE, "Hold to leave test mode", true } };
        draw_footer(scene, ICON_MOUSE, "Test mode", "Mouse, keyboard and controllers do not control the app", COLOR_GREEN, hints, 1);
        return;
    }
    Hint hints[3] = { { BTN_ARROWS, BTN_NONE, "Change", true } };
    int count = 1;
    if (k.card == 1) hints[count++] = Hint{ BTN_CROSS, BTN_NONE, "Open", true };
    hints[count++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, ICON_KEYBOARD, "Saved at once", "No restart of the game needed", COLOR_TEXT_DIM, hints, count);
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
    draw_paragraph(scene, "The mouse moves the right stick. Side buttons and the wheel can be used too.", fontFooter, fx + PAD + 48, fy + 22, colW - 2 * PAD - 48, CONTENT_Y + CONTENT_H, COLOR_TEXT_DIM);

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
    draw_paragraph(scene, it.found, fontCardDesc, x + PAD, y + 88, w - 2 * PAD, y + (it.todo.empty() ? h - 12 : 226), COLOR_TEXT);
    if (!it.todo.empty()) {
        scene->DrawRectangle(x + PAD, y + 236, w - 2 * PAD, 1, COLOR_CARD_BORDER);
        draw_text(scene, "What to do", fontValue, x + PAD, y + 268, w - 2 * PAD, COLOR_YELLOW);
        draw_paragraph(scene, it.todo, fontCardDesc, x + PAD, y + 304, w - 2 * PAD, y + h - 10, COLOR_TEXT);
    }

    // The report
    y += h + GAP; h = CONTENT_Y + CONTENT_H - y;
    if (view.reportKb) {
        draw_panel(scene, x, y, w, h, 14, COLOR_GREEN_CARD, COLOR_GREEN, 2);
        draw_card_title(scene, ICON_OK, format("Report ready, %d KB", view.reportKb), x, y, w);
        draw_text(scene, view.reportPath, fontValue, x + PAD, y + 88, w - 2 * PAD, COLOR_WHITE);
        const int note = draw_note(scene, "Add your GoldHEN version: the app cannot read it.", x + PAD, y + h - 14, w - 2 * PAD, COLOR_YELLOW);
        draw_paragraph(scene, "Copy it to your PC by FTP and attach it to an issue on github.com/ChiricoG/OneFamily.", fontCardDesc, x + PAD, y + 124, w - 2 * PAD, note - 4, COLOR_TEXT);
    } else {
        draw_card(scene, x, y, w, h);
        draw_card_title(scene, ICON_DOWNLOAD, "Report for a bug", x, y, w);
        draw_paragraph(scene, "One file with these checks, your settings, the buttons you changed and the logs.", fontCardDesc, x + PAD, y + 84, w - 2 * PAD, y + 172, COLOR_TEXT);
        draw_note(scene, "PS4 user names and Bluetooth addresses are hidden.", x + PAD, y + h - 72, w - 2 * PAD, COLOR_TEXT_DIM);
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
        "OneFamily could not get this PS4 ready. If the PS4 stopped before, go back to the list, turn Xbox off with Square and choose it again.",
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
        std::string("Do not turn it off. This takes up to 30 seconds."), fontCardDesc, x + PAD, y + 88, w - 2 * PAD, y + h - (v.runs() ? 72 : 12), COLOR_TEXT);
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
    static const char IN_SETTINGS[] = "OneFamily prepares the PS4, then you pair it in the PS4 settings.", READY[] = "This PS4 accepts it. One that you already connected needs only a button.";
    static const struct { const char *name, *note, *how, *ready, *off; } KINDS[SearchView::KINDS] = {
        { "DualSense", "PS5 controller", "The first time you use its cable, or the Bluetooth menu of the PS4. After that only the PS button.", "", "" },
        { "DualSense Edge", "PS5 controller with back buttons", IN_SETTINGS, READY, "Turn off DualSense Edge" },
        { "Xbox", "Series X|S, Xbox One and Elite 2", "OneFamily searches for it and connects it. You do everything here.", "This PS4 accepts Xbox controllers. One that you already connected needs only its Xbox button.", "Turn off Xbox" },
        { "Switch Pro and Joy-Con", "Nintendo Switch controllers", IN_SETTINGS, READY, "Turn off Nintendo" },
        { "Older Xbox One S", "With its first software, and some 8BitDo and GameSir", IN_SETTINGS, READY, "Turn off older Xbox" }
    };
    const bool cannot = v.page == SearchView::CANNOT, brand = v.kind >= SearchView::XBOX, replaces = !v.otherBrand.empty(), adds = !v.addsTo.empty();
    const bool trouble = !cannot && v.trouble[v.kind], both = v.set[SearchView::SWITCH] && v.set[SearchView::XBOX];
    const int listW = 860, rows = SearchView::KINDS, rowH = (CONTENT_H - (rows - 1) * GAP) / rows;
    for (int i = 0; i < rows; i++) {
        const int y = CONTENT_Y + i * (rowH + GAP), cy = y + rowH / 2, tx = CONTENT_X + 116;
        const bool sel = i == v.kind;
        draw_card(scene, CONTENT_X, y, listW, rowH, sel);
        draw_circle(scene, CONTENT_X + PAD + 32, cy, 32, sel ? COLOR_BLUE : COLOR_WELL);
        draw_icon(scene, i < SearchView::XBOX ? ICON_DUALSENSE : ICON_TESTER, CONTENT_X + PAD + 32, cy, sel ? COLOR_WHITE : COLOR_TEXT);
        draw_text(scene, KINDS[i].name, fontCardTitle, tx, cy - 18, 510, COLOR_WHITE);
        draw_text(scene, KINDS[i].note, fontCardDesc, tx, cy + 20, 510, sel ? COLOR_TEXT : COLOR_TEXT_DIM);
        if (v.used[i] || v.trouble[i]) draw_text_right(scene, v.used[i] ? "Turned on" : "Not working", fontValue, CONTENT_X + listW - PAD, cy, 196, v.used[i] ? COLOR_GREEN : COLOR_YELLOW);
    }
    const int x = CONTENT_X + listW + GAP, w = CONTENT_X + CONTENT_W - x;
    int y = CONTENT_Y, h = 450;
    draw_panel(scene, x, y, w, h, 14, cannot ? COLOR_RED_CARD : COLOR_CARD, cannot ? COLOR_RED : trouble || replaces ? COLOR_YELLOW : COLOR_CARD_BORDER, cannot || trouble || replaces ? 2 : 1);
    draw_card_title(scene, cannot ? ICON_FAIL : trouble || replaces ? ICON_INFO : ICON_BLUETOOTH, cannot ? std::string(tr(v.title.c_str())) : trouble ? std::string("Not working") :
                    replaces ? format("It replaces %s", tr(v.otherBrand.c_str())) : adds ? format("Together with %s", tr(v.addsTo.c_str())) : std::string(KINDS[v.kind].name), x, y, w);
    const int note = cannot || v.kind == SearchView::DUALSENSE || (v.used[v.kind] && !brand) ? y + h - 16 : draw_note(scene, "Save and close your game first.", x + PAD, y + h - 18, w - 2 * PAD, COLOR_YELLOW);
    draw_paragraph(scene, cannot ? v.text :
        trouble ? std::string("It is turned on, but it does not work on this PS4. To try again, turn it off with Square and connect it again. Diagnostics says more.") :
        replaces ? format("The PS4 has room for one more brand. Your %s controllers stop working by Bluetooth until you choose them here again. You do not pair them again.", tr(v.otherBrand.c_str())) :
        adds ? sentences(KINDS[v.kind].how, "This is new. If the PS4 stops, turn it on again. After the second time OneFamily leaves it off, and one brand at a time still works.") :
        v.used[v.kind] ? std::string(KINDS[v.kind].ready) :
        sentences(KINDS[v.kind].how, brand ? "It works next to a DualSense and to the controllers by USB." : "It works next to every other controller."),
        fontCardDesc, x + PAD, y + 88, w - 2 * PAD, note - 8, COLOR_TEXT);
    y += h + GAP;
    h = CONTENT_Y + CONTENT_H - y;
    draw_card(scene, x, y, w, h);
    draw_card_title(scene, ICON_REMAP, "What you can do", x, y, w);
    draw_action(scene, BTN_CROSS, replaces ? "Replace and continue" : "Connect a new one", v.kind == SearchView::XBOX ? "OneFamily searches for it" : "OneFamily says what to do", x, y + 102, w);
    const bool cable = v.kind == SearchView::DUALSENSE;
    if (cable) draw_action(scene, BTN_SQUARE, v.cablePairs ? "Cable pairs it: On" : "Cable pairs it: Off", v.cablePairs ? "Off: the cable only charges it" : "On: connect the cable and press PS", x, y + 190, w);
    else if (v.set[v.kind]) draw_action(scene, BTN_SQUARE, both && brand && v.kind != SearchView::SWITCH ? "Turn off Xbox" : KINDS[v.kind].off,
                                        both && brand && v.kind != SearchView::SWITCH ? "The new and the older ones" : "If you do not use them any more", x, y + 190, w);
    Hint hints[4]; int n = 0;
    hints[n++] = Hint{ BTN_ARROWS, BTN_NONE, "Choose", true };
    if (!cannot) hints[n++] = Hint{ BTN_CROSS, BTN_NONE, "Connect", true };
    if (!cannot && (cable || v.set[v.kind])) hints[n++] = Hint{ BTN_SQUARE, BTN_NONE, cable ? "Cable" : "Turn off", false };
    hints[n++] = Hint{ BTN_CIRCLE, BTN_NONE, "Back", true };
    draw_footer(scene, ICON_BLUETOOTH, "Connect by Bluetooth", "Choose your controller", COLOR_TEXT_DIM, hints, n);
}

static std::string guide_problem(const GuideView& g) {
    if (g.together) return "Nintendo and Xbox at the same time do not work on this PS4. With Cross only this controller is used, and the others need a cable.";
    return g.error == GuideView::MISSING ? "This PS4 does not have what this controller needs for Bluetooth. Nothing was changed. Use a cable." :
           g.error == GuideView::CRASHED ? "It is off, because the PS4 stopped after the last try. To try again, go back, turn it off with Square and choose it again." :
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
            draw_paragraph(scene, todo[i], fontCardDesc, x + PAD + 60, cy - 16, w - 2 * PAD - 60, cy + 52, COLOR_TEXT);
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
        fontCardDesc, x + PAD, y + 88, w - 2 * PAD, y + h - 12, COLOR_TEXT);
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
        draw_paragraph(scene, steps[i], fontCardDesc, x + PAD + 60, cy - 16, w - 2 * PAD - 60, cy + 54, COLOR_TEXT);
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
            format("You can connect it now. %s controllers by Bluetooth stop working then. Save and close your game first.", tr(v.otherBrand.c_str())), fontCardDesc, x + PAD, y + 140, w - 2 * PAD, y + h - 12, COLOR_TEXT);
    } else if (finished) {
        draw_card_title(scene, pick ? ICON_OK : ICON_INFO, found ? (pick ? "Connect it?" : "Not supported") : "Nothing found", x, y, w);
        draw_paragraph(scene, found ? (!pick ? "Only Xbox controllers can be connected here. Try this one with a cable." :
            !v.otherBrand.empty() ? format("%s controllers by Bluetooth stop working: only one brand at a time can be used next to the DualSense.", tr(v.otherBrand.c_str())) :
            std::string("It works next to the DualSense and to the controllers by USB.")) :
            std::string("No controller answered. Make it blink fast, keep it near and try again."), fontCardDesc, x + PAD, y + 88, w - 2 * PAD, y + h - 60, COLOR_TEXT);
        if (pick) draw_note(scene, "Save and close your game first.", x + PAD, y + h - 18, w - 2 * PAD, COLOR_YELLOW);
        else if (v.others) draw_note(scene, format(v.others == 1 ? "%d other Bluetooth device nearby." : "%d other Bluetooth devices nearby.", v.others), x + PAD, y + h - 18, w - 2 * PAD, COLOR_TEXT_DIM);
    } else {
        draw_card_title(scene, no ? ICON_FAIL : ICON_BLUETOOTH, no ? v.title : format("%d seconds", (int)SearchView::SECONDS), x, y, w);
        draw_paragraph(scene, no ? sentences(v.text, v.report ? ASK_FOR_REPORT : "") :
            std::string(v.stopped ? "The PS4 or OneFamily stopped during the last search. You can try again, but it may happen again." :
            "OneFamily shows the controllers nearby, and you choose the one to connect."), fontCardDesc, x + PAD, y + 88, w - 2 * PAD, y + h - (no ? 12 : 60), COLOR_TEXT);
        if (!no) draw_note(scene, "Save and close your game first.", x + PAD, y + h - 18, w - 2 * PAD, COLOR_YELLOW);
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
