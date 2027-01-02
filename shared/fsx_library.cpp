#include "fsx_library.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <random>

#include "fsx_l10n.h"

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  undef RGB   // windows.h の色のマクロ。こちらの fsx::RGB とぶつかる
#else
#  include <sys/stat.h>
#  include <sys/types.h>
#  include <unistd.h>
#endif

namespace fsx {

// ------------------------------------------------------------------ 小物
namespace {

const char *kMappingNames[] = {"線形", "平方根", "対数"};

std::string mappingToString(ColorMapping m) {
    int i = int(m);
    if (i < 0 || i > 2) i = 2;
    return kMappingNames[i];
}

ColorMapping mappingFromString(const std::string &s, ColorMapping fallback) {
    for (int i = 0; i < 3; i++)
        if (s == kMappingNames[i]) return ColorMapping(i);
    return fallback;
}

Json regionToJson(const Region2D &r) {
    Json j = Json::object();
    j.set("cx", Json(r.cx));
    j.set("cy", Json(r.cy));
    j.set("scale", Json(r.scale));
    return j;
}

Region2D regionFromJson(const Json &j, const Region2D &fallback) {
    if (!j.isObject()) return fallback;
    Region2D r;
    r.cx = j["cx"].str(fallback.cx);
    r.cy = j["cy"].str(fallback.cy);
    r.scale = j["scale"].num(fallback.scale);
    return r;
}

Json gradientToJson(const GradientPalette &g) {
    Json j = Json::object();
    j.set("name", Json(g.name));
    Json arr = Json::array();
    for (const ColorStop &s : g.stops) {
        Json st = Json::object();
        // macOS 版の ColorStop は id を持つ。値は使われないが、形をそろえておく
        st.set("id", Json(Library::newUUID()));
        st.set("position", Json(s.position));
        st.set("color", rgbToJson(s.color));
        arr.push(std::move(st));
    }
    j.set("stops", std::move(arr));
    return j;
}

GradientPalette gradientFromJson(const Json &j, const GradientPalette &fallback) {
    if (!j.isObject() || !j["stops"].isArray()) return fallback;
    GradientPalette g;
    g.name = j["name"].str();
    for (const Json &st : j["stops"].items()) {
        ColorStop s;
        s.position = st["position"].num(0);
        s.color = rgbFromJson(st["color"]);
        g.stops.push_back(s);
    }
    if (g.stops.empty()) return fallback;
    return g;
}

std::string joinPath(const std::string &a, const std::string &b) {
#if defined(_WIN32)
    const char sep = '\\';
#else
    const char sep = '/';
#endif
    if (a.empty()) return b;
    std::string out = a;
    if (out.back() != '/' && out.back() != '\\') out.push_back(sep);
    out += b;
    return out;
}

/// 途中のフォルダも作る
void makeDirs(const std::string &path) {
    std::string cur;
    for (size_t i = 0; i <= path.size(); i++) {
        if (i == path.size() || path[i] == '/' || path[i] == '\\') {
            if (cur.size() > 1) makeDir(cur);
            if (i == path.size()) break;
        }
        cur.push_back(path[i]);
    }
    makeDir(path);
}

}  // namespace

// ------------------------------------------------------------------ Snapshot
std::string Snapshot::kindName() const {
    if (isNature()) return "自然物";
    if (mode == Mode::Relief) return "高低差";
    if (mode == Mode::Space) return "3D";
    if (mode == Mode::Buddha) return "ブッダブロ";
    return "平面";
}

double Snapshot::magnitude() const {
    if (isNature() || mode == Mode::Space) return 1;
    double s = region.scale;
    if (s < 1e-300) s = 1e-300;
    return baseRegion.scale / s;
}

// --------------------------------------------------------- JSON との変換
Json snapshotToJson(const Snapshot &s, const Json &base) {
    // base に読み込んだ元の JSON を渡すと、こちらが知らない項目がそのまま残る
    Json j = base.isObject() ? base : Json::object();

    j.set("mode", Json(modeName(s.mode)));
    j.set("region", regionToJson(s.region));
    j.set("baseRegion", regionToJson(s.baseRegion));

    Json st = base.isObject() && base["settings2D"].isObject() ? base["settings2D"] : Json::object();
    st.set("formula", Json(s.settings.formula));
    st.set("z0", Json(s.settings.z0));
    st.set("julia", Json(s.settings.julia));
    st.set("cRe", Json(s.settings.cRe));
    st.set("cIm", Json(s.settings.cIm));
    st.set("convergence", Json(s.settings.convergence));
    st.set("bailout", Json(s.settings.bailout));
    st.set("epsilon", Json(s.settings.epsilon));
    st.set("maxIter", Json(s.settings.maxIter));
    st.set("autoIter", Json(s.settings.autoIter));
    st.set("precision", Json(int(s.settings.precision)));
    st.set("supersample", Json(s.settings.supersample));
    st.set("periodicity", Json(s.settings.periodicity));
    j.set("settings2D", std::move(st));

    const ColorSettings &c = s.colors;
    Json cj = base.isObject() && base["colors"].isObject() ? base["colors"] : Json::object();
    cj.set("density", Json(c.density));
    cj.set("offset", Json(c.offset));
    cj.set("mapping", Json(mappingToString(c.mapping)));
    cj.set("hillshade", Json(c.hillshade));
    cj.set("contours", Json(c.contours));
    cj.set("exposure", Json(c.exposure));
    cj.set("contrast", Json(c.contrast));
    cj.set("saturation", Json(c.saturation));
    cj.set("gamma", Json(c.gamma));
    cj.set("dither", Json(c.dither));
    cj.set("specular", Json(c.specular));
    cj.set("shininess", Json(c.shininess));
    cj.set("contourStrength", Json(c.contourStrength));
    cj.set("grain", Json(c.grain));
    cj.set("interior", rgbToJson(c.interior));
    cj.set("method", Json(int(c.method)));
    cj.set("trapX", Json(c.trapX));
    cj.set("trapY", Json(c.trapY));
    cj.set("trapRadius", Json(c.trapRadius));
    cj.set("stripeDensity", Json(c.stripeDensity));
    cj.set("patternCells", Json(c.patternCells));
    cj.set("petals", Json(c.petals));
    cj.set("patternLine", Json(c.patternLine));
    cj.set("patternSize", Json(c.patternSize));
    cj.set("interiorByMethod", Json(c.interiorByMethod));
    cj.set("slopeStrength", Json(c.slopeStrength));
    cj.set("slopeAngle", Json(c.slopeAngle));
    j.set("colors", std::move(cj));

    j.set("gradient", gradientToJson(s.gradient));

    j.set("relief", toJson(s.relief, base["relief"]));
    j.set("reliefCamera", toJson(s.reliefCamera, base["reliefCamera"]));
    j.set("settings3D", toJson(s.settings3D, base["settings3D"]));
    j.set("camera", toJson(s.camera, base["camera"]));
    j.set("buddha", toJson(s.buddha, base["buddha"]));
    j.set("anim", toJson(s.anim, base["anim"]));
    Json keys = Json::array();
    for (const Region2D &r : s.keyframes2D) keys.push(regionToJson(r));
    j.set("keyframes2D", std::move(keys));

    if (s.isNature()) {
        j.set("natureID", Json(s.natureID));
        Json v = Json::object();
        for (const auto &kv : s.natureValues) v.set(kv.first, Json(kv.second));
        j.set("natureValues", std::move(v));
        Json p = Json::array();
        for (const RGB &c2 : s.naturePalette) p.push(rgbToJson(c2));
        j.set("naturePalette", std::move(p));
    }
    return j;
}

void snapshotFromJson(const Json &j, Snapshot &out) {
    if (!j.isObject()) return;
    out.mode = modeFromName(j["mode"].str(), out.mode);
    out.region = regionFromJson(j["region"], out.region);
    out.baseRegion = regionFromJson(j["baseRegion"], out.region);

    const Json &st = j["settings2D"];
    if (st.isObject()) {
        Settings2D &s = out.settings;
        s.formula = st["formula"].str(s.formula);
        s.z0 = st["z0"].str(s.z0);
        s.julia = st["julia"].boolean(s.julia);
        s.cRe = st["cRe"].num(s.cRe);
        s.cIm = st["cIm"].num(s.cIm);
        s.convergence = st["convergence"].boolean(s.convergence);
        s.bailout = st["bailout"].num(s.bailout);
        s.epsilon = st["epsilon"].num(s.epsilon);
        s.maxIter = st["maxIter"].integer(s.maxIter);
        s.autoIter = st["autoIter"].boolean(s.autoIter);
        int pr = st["precision"].integer(int(s.precision));
        if (pr >= 0 && pr <= 3) s.precision = Precision(pr);
        s.supersample = st["supersample"].integer(s.supersample);
        s.periodicity = st["periodicity"].boolean(s.periodicity);
    }

    const Json &cj = j["colors"];
    if (cj.isObject()) {
        ColorSettings &c = out.colors;
        c.density = cj["density"].num(c.density);
        c.offset = cj["offset"].num(c.offset);
        c.mapping = mappingFromString(cj["mapping"].str(), c.mapping);
        c.hillshade = cj["hillshade"].num(c.hillshade);
        c.contours = cj["contours"].integer(c.contours);
        c.exposure = cj["exposure"].num(c.exposure);
        c.contrast = cj["contrast"].num(c.contrast);
        c.saturation = cj["saturation"].num(c.saturation);
        c.gamma = cj["gamma"].num(c.gamma);
        c.dither = cj["dither"].boolean(c.dither);
        c.specular = cj["specular"].num(c.specular);
        c.shininess = cj["shininess"].num(c.shininess);
        c.contourStrength = cj["contourStrength"].num(c.contourStrength);
        c.grain = cj["grain"].num(c.grain);
        c.interior = rgbFromJson(cj["interior"], c.interior);
        int m = cj["method"].integer(int(c.method));
        if (m >= 0 && m < colorMethodCount()) c.method = ColorMethod(m);
        c.trapX = cj["trapX"].num(c.trapX);
        c.trapY = cj["trapY"].num(c.trapY);
        c.trapRadius = cj["trapRadius"].num(c.trapRadius);
        c.stripeDensity = cj["stripeDensity"].num(c.stripeDensity);
        c.patternCells = cj["patternCells"].integer(c.patternCells);
        c.petals = cj["petals"].integer(c.petals);
        c.patternLine = cj["patternLine"].num(c.patternLine);
        c.patternSize = cj["patternSize"].num(c.patternSize);
        c.interiorByMethod = cj["interiorByMethod"].boolean(c.interiorByMethod);
        c.slopeStrength = cj["slopeStrength"].num(c.slopeStrength);
        c.slopeAngle = cj["slopeAngle"].num(c.slopeAngle);
    }

    out.gradient = gradientFromJson(j["gradient"], out.gradient);
    if (out.gradient.stops.empty() && !GradientPalette::presets().empty())
        out.gradient = GradientPalette::presets()[0];

    fromJson(j["relief"], out.relief);
    fromJson(j["reliefCamera"], out.reliefCamera);
    fromJson(j["settings3D"], out.settings3D);
    fromJson(j["camera"], out.camera);
    fromJson(j["buddha"], out.buddha);
    fromJson(j["anim"], out.anim);
    out.keyframes2D.clear();
    for (const Json &k : j["keyframes2D"].items()) out.keyframes2D.push_back(regionFromJson(k, out.region));

    out.natureID = j["natureID"].str();
    out.natureValues.clear();
    for (const auto &kv : j["natureValues"].fields()) out.natureValues[kv.first] = kv.second.num(0);
    out.naturePalette.clear();
    for (const Json &c2 : j["naturePalette"].items()) out.naturePalette.push_back(rgbFromJson(c2));
}

// ------------------------------------------------------------------ Library
static std::string &folderOverride() {
    static std::string s;
    return s;
}

void Library::setDefaultFolder(const std::string &path) { folderOverride() = path; }

std::string Library::defaultFolder() {
    if (!folderOverride().empty()) return folderOverride();
#if defined(_WIN32)
    std::string base = envUTF8("APPDATA");
    if (base.empty()) base = ".";
    return joinPath(joinPath(base, "FractalStudio"), "Library");
#elif defined(__APPLE__)
    const char *home = std::getenv("HOME");
    std::string base = home && *home ? home : ".";
    return joinPath(joinPath(joinPath(base, "Library"), "Application Support"), "FractalStudio/Library");
#else
    const char *xdg = std::getenv("XDG_DATA_HOME");
    std::string base;
    if (xdg && *xdg) {
        base = xdg;
    } else {
        const char *home = std::getenv("HOME");
        base = joinPath(home && *home ? home : ".", ".local/share");
    }
    return joinPath(joinPath(base, "FractalStudio"), "Library");
#endif
}

Library::Library(std::string folder) : folder_(std::move(folder)) {
    makeDirs(folder_);
}

std::string Library::thumbnailPath(const std::string &id) const {
    return joinPath(folder_, id + ".png");
}

std::string Library::newUUID() {
    static std::mt19937_64 rng{std::random_device{}()};
    static const char *hex = "0123456789ABCDEF";
    uint64_t a = rng(), b = rng();
    unsigned char by[16];
    for (int i = 0; i < 8; i++) by[i] = (unsigned char)((a >> (i * 8)) & 0xFF);
    for (int i = 0; i < 8; i++) by[8 + i] = (unsigned char)((b >> (i * 8)) & 0xFF);
    by[6] = (unsigned char)((by[6] & 0x0F) | 0x40);   // version 4
    by[8] = (unsigned char)((by[8] & 0x3F) | 0x80);   // variant
    std::string s;
    s.reserve(36);
    for (int i = 0; i < 16; i++) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s.push_back('-');
        s.push_back(hex[by[i] >> 4]);
        s.push_back(hex[by[i] & 0x0F]);
    }
    return s;
}

static std::string isoText(const std::tm &t) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    return buf;
}

std::string Library::nowISO8601() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &t);
#else
    gmtime_r(&t, &tmv);
#endif
    return isoText(tmv);
}

int Library::indexOf(const std::string &id) const {
    for (size_t i = 0; i < items_.size(); i++)
        if (items_[i].id == id) return int(i);
    return -1;
}

const LibraryItem *Library::find(const std::string &id) const {
    int i = indexOf(id);
    return i < 0 ? nullptr : &items_[size_t(i)];
}

bool Library::isUUID(const std::string &s) {
    if (s.size() != 36) return false;
    for (size_t i = 0; i < s.size(); i++) {
        const bool dash = (i == 8 || i == 13 || i == 18 || i == 23);
        if (dash ? s[i] != '-' : !std::isxdigit((unsigned char)s[i])) return false;
    }
    return true;
}

// ------------------------------------------------------------------ 1 件分の読み書き
static LibraryItem itemFromJson(const Json &j) {
    LibraryItem it;
    it.id = j["id"].str();
    // id はサムネイルのファイル名にもなる。よそから来たファイルに変なものが入っていても、外の場所を指さないように
    if (!Library::isUUID(it.id)) it.id = Library::newUUID();
    it.name = j["name"].str();
    it.created = j["created"].isString() ? j["created"].str() : Library::nowISO8601();
    it.modified = j["modified"].str();
    it.note = j["note"].str();
    for (const Json &t : j["tags"].items()) it.tags.push_back(t.str());
    it.raw = j["snapshot"];
    snapshotFromJson(it.raw, it.snapshot);
    return it;
}

static Json itemToJson(const LibraryItem &it) {
    Json j = Json::object();
    j.set("id", Json(it.id));
    j.set("name", Json(it.name));
    j.set("created", Json(it.created));
    if (!it.modified.empty()) j.set("modified", Json(it.modified));
    j.set("note", Json(it.note));
    Json tags = Json::array();
    for (const std::string &t : it.tags) tags.push(Json(t));
    j.set("tags", std::move(tags));
    j.set("snapshot", snapshotToJson(it.snapshot, it.raw));
    return j;
}

static bool parseItems(const std::string &text, std::vector<LibraryItem> &out, std::string &err) {
    Json root = Json::parse(text, &err);
    if (!root.isArray()) {
        if (err.empty()) err = "形式が違います（配列ではありません）";
        return false;
    }
    for (const Json &j : root.items()) out.push_back(itemFromJson(j));
    return true;
}

static LibraryDeletions deletionsFromJson(const Json &j) {
    LibraryDeletions out;
    for (const Json &d : j.items()) {
        const std::string id = d["id"].str(), at = d["at"].str();
        if (!Library::isUUID(id) || at.empty()) continue;
        std::string &v = out[id];
        if (at > v) v = at;
    }
    return out;
}

static Json deletionsToJson(const LibraryDeletions &m) {
    Json a = Json::array();
    for (const auto &kv : m) {
        Json d = Json::object();
        d.set("id", Json(kv.first));
        d.set("at", Json(kv.second));
        a.push(std::move(d));
    }
    return a;
}

/// いまの時刻。ほかの端末の時計が進んでいても、前の時刻より必ず後になるようにする
static std::string nowAfter(const std::string &prev) {
    const std::string now = Library::nowISO8601();
    int y, mo, d, h, mi, s;
    if (now > prev || std::sscanf(prev.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) != 6) return now;
    std::tm t{};
    t.tm_year = y - 1900; t.tm_mon = mo - 1; t.tm_mday = d; t.tm_hour = h; t.tm_min = mi; t.tm_sec = s + 1;
#if defined(_WIN32)
    const std::time_t v = _mkgmtime(&t);
    gmtime_s(&t, &v);
#else
    const std::time_t v = timegm(&t);
    gmtime_r(&v, &t);
#endif
    return isoText(t);
}

// ------------------------------------------------------------------ 読み書き
bool Library::load() {
    items_.clear();
    std::string text;
    if (!readFile(joinPath(folder_, "index.json"), text)) return true;   // 無ければ空のまま
    std::string err;
    if (!parseItems(text, items_, err)) {
        lastError_ = std::string(T("取り込めませんでした（形式が違います）")) + " " + err;
        return false;
    }
    lastError_.clear();
    return true;
}

bool Library::save() {
    revision_++;
    if (!exportAll(joinPath(folder_, "index.json"))) {
        lastError_ = "ライブラリを保存できませんでした";
        return false;
    }
    lastError_.clear();
    return true;
}

void Library::touch(LibraryItem &it) { it.modified = nowAfter(it.stamp()); }

std::string Library::add(const std::string &name, const Snapshot &s) {
    LibraryItem it;
    it.id = newUUID();
    it.name = name;
    it.created = nowISO8601();
    it.snapshot = s;
    items_.insert(items_.begin(), std::move(it));
    save();
    return items_.front().id;
}

bool Library::remove(const std::string &id) {
    int i = indexOf(id);
    if (i < 0) return false;
    removeFile(thumbnailPath(id));
    if (sharing_) {
        deleted_[id] = nowAfter(items_[size_t(i)].stamp());
        saveDeletions();
    }
    items_.erase(items_.begin() + i);
    return save();
}

bool Library::rename(const std::string &id, const std::string &name) {
    int i = indexOf(id);
    if (i < 0) return false;
    items_[size_t(i)].name = name;
    touch(items_[size_t(i)]);
    return save();
}

bool Library::setNote(const std::string &id, const std::string &note) {
    int i = indexOf(id);
    if (i < 0) return false;
    items_[size_t(i)].note = note;
    touch(items_[size_t(i)]);
    return save();
}

bool Library::duplicate(const std::string &id, std::string *newID) {
    int i = indexOf(id);
    if (i < 0) return false;
    LibraryItem copy = items_[size_t(i)];
    copy.id = newUUID();
    copy.created = nowISO8601();
    copy.modified.clear();
    copy.name = items_[size_t(i)].name + T(" のコピー");
    // サムネイルも複製する
    std::string src;
    if (readFile(thumbnailPath(id), src)) writeFile(thumbnailPath(copy.id), src);
    if (newID) *newID = copy.id;
    items_.insert(items_.begin(), std::move(copy));
    return save();
}

bool Library::update(const std::string &id, const Snapshot &s) {
    int i = indexOf(id);
    if (i < 0) return false;
    items_[size_t(i)].snapshot = s;
    touch(items_[size_t(i)]);
    return save();
}

bool Library::exportAll(const std::string &path) const {
    Json root = Json::array();
    for (const LibraryItem &it : items_) root.push(itemToJson(it));
    return writeFile(path, root.dump(2));
}

int Library::importFile(const std::string &path) {
    std::string text;
    if (!readFile(path, text)) {
        lastError_ = "取り込めませんでした（ファイルを開けません）";
        return -1;
    }
    std::vector<LibraryItem> add;
    std::string err;
    if (!parseItems(text, add, err)) {
        lastError_ = "取り込めませんでした（形式が違います）";
        return -1;
    }
    int n = 0;
    for (auto it = add.rbegin(); it != add.rend(); ++it) {
        if (indexOf(it->id) >= 0) continue;
        // 前に消したものを入れ直したときは、消した記録より新しくする（共有ですぐ消えないように）
        auto d = deleted_.find(it->id);
        if (d != deleted_.end() && d->second >= it->stamp()) it->modified = nowAfter(d->second);
        items_.insert(items_.begin(), *it);
        n++;
    }
    if (n) save();
    lastError_.clear();
    return n;
}

// ------------------------------------------------------------------ 共有
void Library::setSharing(bool on) {
    sharing_ = on;
    deleted_.clear();
    const std::string path = joinPath(folder_, "deleted.json");
    if (!on) {
        removeFile(path);
        return;
    }
    std::string text;
    if (readFile(path, text)) deleted_ = deletionsFromJson(Json::parse(text));
}

void Library::saveDeletions() const {
    writeFile(joinPath(folder_, "deleted.json"), deletionsToJson(deleted_).dump(2));
}

LibraryMerge Library::merge(const std::vector<LibraryItem> &items, const LibraryDeletions &deleted,
                            const std::string &fileText, const LibraryThumbIO &io) {
    LibraryMerge out;
    Json root = Json::object();
    const bool blank = fileText.find_first_not_of(" \t\r\n") == std::string::npos;
    if (!blank) {
        root = Json::parse(fileText);
        if (root.isNull()) { out.error = LibraryMerge::Error::Broken; return out; }
        if (!root.isObject() || root["kind"].str() != "FractalStudioLibrary" || !root["items"].isArray()) {
            out.error = LibraryMerge::Error::NotShareFile;
            return out;
        }
    }

    // 消した記録は、新しい方の時刻で 1 つにまとめる
    const LibraryDeletions fileDeleted = deletionsFromJson(root["deleted"]);
    out.deleted = fileDeleted;
    for (const auto &kv : deleted) {
        std::string &v = out.deleted[kv.first];
        if (kv.second > v) v = kv.second;
    }
    auto isDeleted = [&](const std::string &id, const std::string &stamp) {
        auto d = out.deleted.find(id);
        return d != out.deleted.end() && d->second >= stamp;
    };
    out.fileChanged = blank || out.deleted != fileDeleted;
    out.localChanged = out.deleted != deleted;

    std::map<std::string, const LibraryItem *> mine;
    for (const LibraryItem &it : items) mine[it.id] = &it;

    Json list = Json::array();
    std::map<std::string, bool> done;
    for (const Json &j : root["items"].items()) {
        const std::string id = j["id"].str();
        if (!isUUID(id)) { list.push(j); continue; }   // 知らない形のものは、触らずに残す
        if (done[id]) { out.fileChanged = true; continue; }
        done[id] = true;
        const std::string stamp = std::max(j["created"].str(), j["modified"].str());
        auto m = mine.find(id);
        const LibraryItem *local = m == mine.end() ? nullptr : m->second;
        if (isDeleted(id, local ? std::max(stamp, local->stamp()) : stamp)) {
            out.fileChanged = true;
            if (local) { out.removed.push_back(id); out.localChanged = true; }
            continue;
        }
        if (local && local->stamp() > stamp) {
            // 手元の方が新しい
            Json n = itemToJson(*local);
            n.set("thumb", Json(io.load(id)));
            list.push(std::move(n));
            out.items.push_back(*local);
            out.fileChanged = true;
            continue;
        }
        const std::string thumb = j["thumb"].str();
        const bool take = !local || stamp > local->stamp();
        if (take) {
            out.items.push_back(itemFromJson(j));
            out.received++;
            out.localChanged = true;
        } else {
            out.items.push_back(*local);
        }
        if (!thumb.empty() && (take || !io.exists(id))) io.save(id, thumb);
        // 共有ファイルの中身はそのまま残す（新しい版のアプリが書いた、知らない項目を消さないため）
        Json keep = j;
        if (thumb.empty() && io.exists(id)) {
            keep.set("thumb", Json(io.load(id)));
            out.fileChanged = true;
        }
        list.push(std::move(keep));
    }
    for (const LibraryItem &it : items) {
        if (done.count(it.id)) continue;
        if (isDeleted(it.id, it.stamp())) {
            out.removed.push_back(it.id);
            out.localChanged = true;
            continue;
        }
        Json n = itemToJson(it);
        n.set("thumb", Json(io.load(it.id)));
        list.push(std::move(n));
        out.items.push_back(it);
        out.fileChanged = true;
    }
    std::stable_sort(out.items.begin(), out.items.end(),
                     [](const LibraryItem &a, const LibraryItem &b) { return a.created > b.created; });

    if (out.fileChanged) {
        root.set("kind", Json("FractalStudioLibrary"));
        if (!root.has("version")) root.set("version", Json(1));
        root.set("items", std::move(list));
        root.set("deleted", deletionsToJson(out.deleted));
        out.text = root.dump();
    }
    return out;
}

bool Library::apply(const LibraryMerge &m) {
    if (m.error != LibraryMerge::Error::None || !m.localChanged) return true;
    for (const std::string &id : m.removed) removeFile(thumbnailPath(id));
    items_ = m.items;
    deleted_ = m.deleted;
    saveDeletions();
    return save();
}

}  // namespace fsx
