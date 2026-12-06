// 表示言語（macOS 版 Common/Localization.swift に対応）
//
// キーは画面に出る日本語そのもの。enum 相当の識別子・配色名・自然物の名前は
// 日本語のまま保存データに使い、表示する瞬間だけ訳す。この作りのおかげで
// 言語を変えても保存済みのデータが読めなくならない。
#pragma once
#include <string>

namespace fsx {

enum class Lang { JA = 0, EN = 1 };

void setLanguage(Lang l);
Lang language();
const char *languageCode();                  // "ja" / "en"
Lang languageFromCode(const std::string &code, Lang fallback = Lang::JA);
const char *languageNativeName(Lang l);      // "日本語" / "English"

/// 訳を引く。表に無ければ日本語のまま返す
const char *T(const char *ja);
inline std::string T(const std::string &ja) { return T(ja.c_str()); }

/// 書式付き（printf と同じ指定子。macOS 版の %@ はこちらでは %s）
std::string TF(const char *ja, ...);

namespace l10n_table {
struct Entry {
    const char *ja;
    const char *en;
};
extern const Entry kEntries[];
extern const int kCount;
}  // namespace l10n_table

}  // namespace fsx
