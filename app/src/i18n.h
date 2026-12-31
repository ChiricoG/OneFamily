#pragma once

#include <string>
#include <vector>

// Languages of the app. The English text is the key: tr("Settings") returns the text of the chosen language, or the
// English one when it has no translation yet. The texts are in app/assets/lang/*.po, one file per language.
//
// The UI translates every text when it draws it, so a plain text only has to be written in English. A text with values
// goes through format() as one whole sentence, never as pieces: the order of the words changes between languages. In a
// translation "%2$s" is the second value. The report and the log stay in English.

struct Language {
    const char* code;   // in onefamily.ini and the name of the file
    const char* name;   // on the screen
};

namespace I18n {
    extern const std::vector<Language> LANGUAGES;   // the first one follows the PS4

    // One of the codes. "auto" = the language of the PS4, English when there is no translation
    void use(const std::string& code);
    const std::string& current();                   // "en", "it"...
}

const char* tr(const char* text);                   // valid until the language changes
std::string tr(const std::string& text);
std::string format(const char* text, ...);          // translates "text", not the values
std::string sentences(const std::string& a, const std::string& b); // both translated, with a space where the language wants it

// English until the end of the block, for the files that developers read
class EnglishTexts {
    std::string before;
public:
    EnglishTexts() : before(I18n::current()) { I18n::use("en"); }
    ~EnglishTexts() { I18n::use(before); }
};
