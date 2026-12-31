#include "i18n.h"

#include <map>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <orbis/SystemService.h>

#ifndef APP_ROOT
#define APP_ROOT "/app0"    // replaced by tests/ui_preview.cpp
#endif

const std::vector<Language> I18n::LANGUAGES = {
    { "auto", "Automatic" }, { "en", "English" }, { "it", "Italiano" }, { "es", "Español" }, { "pt", "Português (Brasil)" },
    { "fr", "Français" }, { "de", "Deutsch" }, { "zh_Hant", "繁體中文" }
};

static std::map<std::string, std::string> s_texts;
static std::string s_current = "en";

// ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG
static const char* console_language() {
    int32_t value = -1;
    if (sceSystemServiceParamGetInt(1, &value) != 0) return "en";
    switch (value) {
        case 2: case 22: return "fr";   // France, Canada
        case 3: case 20: return "es";   // Spain, Latin America
        case 4:          return "de";
        case 5:          return "it";
        case 7: case 17: return "pt";   // Portugal, Brazil
        case 10:         return "zh_Hant";
        default:         return "en";
    }
}

// "text" of a .po line, with \n, \" and \\.
static void add_quoted(const char* line, std::string& out) {
    const char* p = strchr(line, '"');
    if (!p) return;
    for (p++; *p && *p != '"'; p++) {
        if (*p == '\\' && p[1]) {
            p++;
            out += *p == 'n' ? '\n' : *p;
        } else {
            out += *p;
        }
    }
}

// The part of the gettext format that the files use: msgid, msgstr, texts on more lines, comments
static bool load(const std::string& code) {
    FILE* f = fopen((APP_ROOT "/assets/lang/" + code + ".po").c_str(), "rb");
    if (!f) return false;
    std::string text, id, value;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof(buf), f)) > 0;) text.append(buf, n);
    fclose(f);
    text += '\n';
    std::string* target = NULL;
    for (size_t pos = 0; pos <= text.size();) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(pos, end - pos);
        pos = end + 1;
        if (line.compare(0, 6, "msgid ") == 0 || pos > text.size()) { // the one before is complete
            if (!id.empty() && !value.empty()) s_texts[id] = value;
            id.clear();
            value.clear();
            target = &id;
        } else if (line.compare(0, 7, "msgstr ") == 0) {
            target = &value;
        } else if (line.empty() || line[0] != '"') {
            continue;
        }
        if (target) add_quoted(line.c_str(), *target);
    }
    return !s_texts.empty();
}

void I18n::use(const std::string& code) {
    std::string wanted = "en";
    for (size_t i = 1; i < LANGUAGES.size(); i++) if (code == LANGUAGES[i].code) wanted = code;
    if (code == "auto") wanted = console_language();
    if (wanted == s_current) return;
    s_texts.clear();
    s_current = wanted == "en" || load(wanted) ? wanted : "en";
}

const std::string& I18n::current() { return s_current; }

const char* tr(const char* text) {
    if (s_texts.empty() || !text || !text[0]) return text;
    std::map<std::string, std::string>::const_iterator it = s_texts.find(text);
    return it == s_texts.end() ? text : it->second.c_str();
}

std::string tr(const std::string& text) { return tr(text.c_str()); }

std::string format(const char* text, ...) {
    char buf[768];
    va_list args;
    va_start(args, text);
    vsnprintf(buf, sizeof(buf), tr(text), args);
    va_end(args);
    return buf;
}

std::string sentences(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return tr(a) + tr(b);
    const std::string first = tr(a);
    const bool chinese = first.size() >= 3 && first.compare(first.size() - 3, 3, "。") == 0;
    return first + (chinese ? "" : " ") + tr(b);
}
