#include "fsx_l10n.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <vector>

namespace fsx {

namespace {
Lang g_lang = Lang::JA;
}

void setLanguage(Lang l) { g_lang = l; }
Lang language() { return g_lang; }
const char *languageCode() { return g_lang == Lang::EN ? "en" : "ja"; }

Lang languageFromCode(const std::string &code, Lang fallback) {
    if (code.size() >= 2) {
        if (code.compare(0, 2, "ja") == 0) return Lang::JA;
        if (code.compare(0, 2, "en") == 0) return Lang::EN;
    }
    return fallback;
}

const char *languageNativeName(Lang l) { return l == Lang::EN ? "English" : "日本語"; }

const char *T(const char *ja) {
    if (!ja) return "";
    if (g_lang == Lang::JA) return ja;

    // 表は UTF-8 のバイト順に並んでいる
    int lo = 0, hi = l10n_table::kCount - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        int c = std::strcmp(l10n_table::kEntries[mid].ja, ja);
        if (c == 0) return l10n_table::kEntries[mid].en;
        if (c < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return ja;   // 未訳はそのまま出す（空白より読める）
}

std::string TF(const char *ja, ...) {
    const char *fmt = T(ja);
    va_list ap;
    va_start(ap, ja);
    va_list ap2;
    va_copy(ap2, ap);
    int n = std::vsnprintf(nullptr, 0, fmt, ap);
    va_end(ap);
    if (n < 0) { va_end(ap2); return fmt; }
    std::vector<char> buf(size_t(n) + 1);
    std::vsnprintf(buf.data(), buf.size(), fmt, ap2);
    va_end(ap2);
    return std::string(buf.data(), size_t(n));
}

}  // namespace fsx
