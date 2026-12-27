// Localized text (docs/ui-program/ui-input.md section 8): message catalogs with ICU-style patterns, CLDR plurals and
// number formats. Knows nothing of elements; access.hpp reads an element's text through it.
//
// Patterns: {name}  {n, number[, integer|percent]}  {n, plural, [offset:1] =0 {none} one {# item} other {# items}}
// {g, select, female {her} other {their}}; '' is an apostrophe, '{...}' quotes. A missing argument shows as {name}.
#pragma once

#include "value.hpp"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

// Locales are BCP 47 tags as Java's Locale.toLanguageTag writes them ("de-AT", "und").
class Localizer {
public:
    explicit Localizer(std::string fallback_locale = "en");

    // Replaces the locale's catalog. Throws std::invalid_argument naming the first message that does not parse and
    // where (in UTF-16 units); the old catalog stays.
    void set_catalog(const std::string& locale, const std::map<std::string, std::string>& messages);
    void set_locale(const std::string& locale);
    void set_pseudo(bool on);  // accented, bracketed, 40% longer text: shows what is hard-coded or does not fit

    const std::string& locale() const { return locale_; }
    int revision() const { return revision_; }  // grows whenever a text could change

    // Looked up in de-AT, de, then the same for the fallback locale; the catalog that has the key also decides the
    // plural rules and the number format.
    bool has(std::string_view key) const { return catalog_for(key) != nullptr; }
    // `args` is an object of booleans, numbers and strings. An unknown key gives `fallback`, or itself when that is empty.
    std::string text(std::string_view key, const Value& args = {}, std::string_view fallback = {}) const;

private:
    struct Catalog;
    const Catalog* catalog_for(std::string_view key) const;

    const std::string fallback_;
    std::string locale_;
    std::vector<std::string> chain_;
    std::map<std::string, std::shared_ptr<const Catalog>> catalogs_;
    bool pseudo_ = false;
    int revision_ = 0;
};

}  // namespace mason::ui
