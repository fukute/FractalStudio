// ごく小さい JSON 読み取り（NatureCatalog.json とライブラリの保存ファイル用）
//
// Qt にも何にも依存しない。読み書きの両方に使う。
// 必要なのは数値・文字列・真偽・配列・オブジェクトだけで、
// 規格の隅（巨大な指数、サロゲート対、コメント）には踏み込まない。
#pragma once
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace fsx {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    explicit Json(bool b) : type_(Type::Bool), num_(b ? 1 : 0) {}
    explicit Json(double d) : type_(Type::Number), num_(d) {}
    explicit Json(int i) : type_(Type::Number), num_(i) {}
    explicit Json(std::string s) : type_(Type::String), str_(std::move(s)) {}
    explicit Json(const char *s) : type_(Type::String), str_(s ? s : "") {}

    static Json array() { Json j; j.type_ = Type::Array; return j; }
    static Json object() { Json j; j.type_ = Type::Object; return j; }

    /// 読み取り。失敗したら Null を返し、err に理由を入れる
    static Json parse(const std::string &text, std::string *err = nullptr);

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray() const { return type_ == Type::Array; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }

    double      num(double fallback = 0) const { return type_ == Type::Number ? num_ : fallback; }
    bool        boolean(bool fallback = false) const;
    int         integer(int fallback = 0) const { return type_ == Type::Number ? int(num_ < 0 ? num_ - 0.5 : num_ + 0.5) : fallback; }
    std::string str(const std::string &fallback = std::string()) const { return type_ == Type::String ? str_ : fallback; }

    /// 配列として
    size_t size() const { return arr_.size(); }
    const Json &at(size_t i) const;
    void push(Json v) { type_ = Type::Array; arr_.push_back(std::move(v)); }
    const std::vector<Json> &items() const { return arr_; }

    /// オブジェクトとして。無いキーは Null が返る
    const Json &operator[](const std::string &key) const;
    bool has(const std::string &key) const { return obj_.find(key) != obj_.end(); }
    void set(const std::string &key, Json v) { type_ = Type::Object; obj_[key] = std::move(v); }
    const std::map<std::string, Json> &fields() const { return obj_; }

    /// 書き出し。indent < 0 で1行、0以上で字下げ
    std::string dump(int indent = -1) const;

private:
    void dumpTo(std::string &out, int indent, int depth) const;

    Type type_ = Type::Null;
    double num_ = 0;
    std::string str_;
    std::vector<Json> arr_;
    std::map<std::string, Json> obj_;
};

/// ファイル全体を読む / 書く（UTF-8）
// 場所の名前はどの OS でも UTF-8 で渡す（日本語の入ったフォルダでも動くように、Windows では中で変換する）
bool readFile(const std::string &path, std::string &out);
bool writeFile(const std::string &path, const std::string &text);
void removeFile(const std::string &path);
void makeDir(const std::string &path);
/// 環境変数を UTF-8 で返す（無ければ空）
std::string envUTF8(const char *name);

}  // namespace fsx
