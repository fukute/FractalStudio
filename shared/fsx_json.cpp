#include "fsx_json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <direct.h>
#  include <windows.h>
#  undef RGB
#else
#  include <sys/stat.h>
#  include <sys/types.h>
#endif

namespace fsx {

static const Json kNull;

bool Json::boolean(bool fallback) const {
    if (type_ == Type::Bool) return num_ != 0;
    if (type_ == Type::Number) return num_ != 0;
    return fallback;
}

const Json &Json::at(size_t i) const { return i < arr_.size() ? arr_[i] : kNull; }

const Json &Json::operator[](const std::string &key) const {
    auto it = obj_.find(key);
    return it == obj_.end() ? kNull : it->second;
}

// ------------------------------------------------------------------ 読み取り
namespace {

struct Parser {
    const std::string &s;
    size_t i = 0;
    std::string err;

    explicit Parser(const std::string &src) : s(src) {}

    void skip() {
        while (i < s.size()) {
            char c = s[i];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { i++; continue; }
            break;
        }
    }
    bool eat(char c) { skip(); if (i < s.size() && s[i] == c) { i++; return true; } return false; }
    bool lit(const char *w) {
        skip();
        size_t n = 0;
        while (w[n]) n++;
        if (s.compare(i, n, w) == 0) { i += n; return true; }
        return false;
    }

    bool fail(const char *msg) {
        if (err.empty()) {
            char buf[128];
            std::snprintf(buf, sizeof buf, "%s (%zu 文字目)", msg, i);
            err = buf;
        }
        return false;
    }

    bool string(std::string &out) {
        skip();
        if (i >= s.size() || s[i] != '"') return fail("文字列が来るはず");
        i++;
        out.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c != '\\') { out.push_back(c); continue; }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
                case '"':  out.push_back('"');  break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/');  break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    if (i + 4 > s.size()) return fail("\\u が短い");
                    unsigned cp = 0;
                    for (int k = 0; k < 4; k++) {
                        char h = s[i + size_t(k)];
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= unsigned(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= unsigned(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= unsigned(h - 'A' + 10);
                        else return fail("\\u の桁が16進でない");
                    }
                    i += 4;
                    // サロゲート上位なら下位も読んで1文字にする
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        unsigned lo = 0;
                        bool ok = true;
                        for (int k = 0; k < 4; k++) {
                            char h = s[i + 2 + size_t(k)];
                            lo <<= 4;
                            if (h >= '0' && h <= '9') lo |= unsigned(h - '0');
                            else if (h >= 'a' && h <= 'f') lo |= unsigned(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') lo |= unsigned(h - 'A' + 10);
                            else { ok = false; break; }
                        }
                        if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            i += 6;
                        }
                    }
                    // UTF-8 に直す
                    if (cp < 0x80) {
                        out.push_back(char(cp));
                    } else if (cp < 0x800) {
                        out.push_back(char(0xC0 | (cp >> 6)));
                        out.push_back(char(0x80 | (cp & 0x3F)));
                    } else if (cp < 0x10000) {
                        out.push_back(char(0xE0 | (cp >> 12)));
                        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(char(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(char(0xF0 | (cp >> 18)));
                        out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
                        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(char(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default: return fail("知らないエスケープ");
            }
        }
        return fail("文字列が閉じていない");
    }

    bool value(Json &out) {
        skip();
        if (i >= s.size()) return fail("値が来るはず");
        char c = s[i];
        if (c == '{') {
            i++;
            out = Json::object();
            skip();
            if (eat('}')) return true;
            for (;;) {
                std::string key;
                if (!string(key)) return false;
                if (!eat(':')) return fail("コロンが無い");
                Json v;
                if (!value(v)) return false;
                out.set(key, std::move(v));
                if (eat(',')) continue;
                if (eat('}')) return true;
                return fail("} か , が来るはず");
            }
        }
        if (c == '[') {
            i++;
            out = Json::array();
            skip();
            if (eat(']')) return true;
            for (;;) {
                Json v;
                if (!value(v)) return false;
                out.push(std::move(v));
                if (eat(',')) continue;
                if (eat(']')) return true;
                return fail("] か , が来るはず");
            }
        }
        if (c == '"') {
            std::string t;
            if (!string(t)) return false;
            out = Json(std::move(t));
            return true;
        }
        if (lit("true"))  { out = Json(true);  return true; }
        if (lit("false")) { out = Json(false); return true; }
        if (lit("null"))  { out = Json();      return true; }
        // 数値
        {
            const char *p = s.c_str() + i;
            char *end = nullptr;
            double d = std::strtod(p, &end);
            if (end == p) return fail("数値として読めない");
            i += size_t(end - p);
            out = Json(d);
            return true;
        }
    }
};

}  // namespace

Json Json::parse(const std::string &text, std::string *err) {
    Parser p(text);
    Json root;
    if (!p.value(root)) {
        if (err) *err = p.err;
        return Json();
    }
    p.skip();
    if (err) err->clear();
    return root;
}

// ------------------------------------------------------------------ 書き出し
static void escape(const std::string &in, std::string &out) {
    out.push_back('"');
    for (unsigned char c : in) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n";  break;
            case '\r': out += "\\r";  break;
            case '\t': out += "\\t";  break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(char(c));   // UTF-8 はそのまま通す
                }
        }
    }
    out.push_back('"');
}

static void numberTo(double d, std::string &out) {
    if (!std::isfinite(d)) { out += "0"; return; }
    char buf[40];
    // 整数なら小数点を付けない。それ以外は往復できる桁数で
    if (d == std::floor(d) && std::fabs(d) < 1e15) {
        std::snprintf(buf, sizeof buf, "%.0f", d);
    } else {
        std::snprintf(buf, sizeof buf, "%.17g", d);
        double back = std::strtod(buf, nullptr);
        if (back != d) std::snprintf(buf, sizeof buf, "%.17g", d);
        else {
            char shorter[40];
            std::snprintf(shorter, sizeof shorter, "%.15g", d);
            if (std::strtod(shorter, nullptr) == d) std::snprintf(buf, sizeof buf, "%s", shorter);
        }
    }
    out += buf;
}

void Json::dumpTo(std::string &out, int indent, int depth) const {
    auto nl = [&](int d) {
        if (indent < 0) return;
        out.push_back('\n');
        out.append(size_t(indent * d), ' ');
    };
    switch (type_) {
        case Type::Null:   out += "null"; break;
        case Type::Bool:   out += (num_ != 0 ? "true" : "false"); break;
        case Type::Number: numberTo(num_, out); break;
        case Type::String: escape(str_, out); break;
        case Type::Array:
            if (arr_.empty()) { out += "[]"; break; }
            out.push_back('[');
            for (size_t k = 0; k < arr_.size(); k++) {
                if (k) out.push_back(',');
                nl(depth + 1);
                arr_[k].dumpTo(out, indent, depth + 1);
            }
            nl(depth);
            out.push_back(']');
            break;
        case Type::Object:
            if (obj_.empty()) { out += "{}"; break; }
            out.push_back('{');
            {
                bool first = true;
                for (const auto &kv : obj_) {
                    if (!first) out.push_back(',');
                    first = false;
                    nl(depth + 1);
                    escape(kv.first, out);
                    out.push_back(':');
                    if (indent >= 0) out.push_back(' ');
                    kv.second.dumpTo(out, indent, depth + 1);
                }
            }
            nl(depth);
            out.push_back('}');
            break;
    }
}

std::string Json::dump(int indent) const {
    std::string out;
    dumpTo(out, indent, 0);
    return out;
}

// ------------------------------------------------------------------ ファイル
// Windows の fopen などは、渡した文字列を「その PC の古い文字コード」として読む。
// UTF-8 のまま渡すと、日本語の入った場所で失敗するか、化けた名前のファイルができてしまう
#if defined(_WIN32)
static std::wstring widePath(const std::string &s) {
    if (s.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), &w[0], n);
    return w;
}
static FILE *openFile(const std::string &path, bool write) { return _wfopen(widePath(path).c_str(), write ? L"wb" : L"rb"); }
void removeFile(const std::string &path) { _wremove(widePath(path).c_str()); }
void makeDir(const std::string &path) { _wmkdir(widePath(path).c_str()); }
std::string envUTF8(const char *name) {
    const wchar_t *v = _wgetenv(widePath(name).c_str());
    if (!v || !*v) return std::string();
    const int n = WideCharToMultiByte(CP_UTF8, 0, v, -1, nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, v, -1, &s[0], n, nullptr, nullptr);
    s.resize(size_t(n) - 1);
    return s;
}
#else
static FILE *openFile(const std::string &path, bool write) { return std::fopen(path.c_str(), write ? "wb" : "rb"); }
void removeFile(const std::string &path) { std::remove(path.c_str()); }
void makeDir(const std::string &path) { mkdir(path.c_str(), 0755); }
std::string envUTF8(const char *name) {
    const char *v = std::getenv(name);
    return v ? v : "";
}
#endif

bool readFile(const std::string &path, std::string &out) {
    FILE *f = openFile(path, false);
    if (!f) return false;
    out.clear();
    char buf[8192];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    std::fclose(f);
    return true;
}

bool writeFile(const std::string &path, const std::string &text) {
    FILE *f = openFile(path, true);
    if (!f) return false;
    size_t n = text.empty() ? 0 : std::fwrite(text.data(), 1, text.size(), f);
    bool ok = (n == text.size());
    if (std::fclose(f) != 0) ok = false;      // 空きが足りないと、閉じるときに初めて分かることがある
    return ok;
}

}  // namespace fsx
