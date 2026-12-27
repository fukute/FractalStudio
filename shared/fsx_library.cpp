#include "fsx_library.h"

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
#  include <direct.h>
#  include <windows.h>
#  undef RGB   // windows.h の色のマクロ。こちらの fsx::RGB とぶつかる
#  define FSX_MKDIR(p) _mkdir(p)
#else
#  include <sys/stat.h>
#  include <sys/types.h>
#  include <unistd.h>
#  define FSX_MKDIR(p) mkdir(p, 0755)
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
            if (cur.size() > 1) FSX_MKDIR(cur.c_str());
            if (i == path.size()) break;
        }
        cur.push_back(path[i]);
    }
    FSX_MKDIR(path.c_str());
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
    const char *appdata = std::getenv("APPDATA");
    std::string base = appdata && *appdata ? appdata : ".";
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

std::string Library::nowISO8601() {
    std::time_t t = std::time(nullptr);
    std::tm tmv{};
#if defined(_WIN32)
    gmtime_s(&tmv, &t);
#else
    gmtime_r(&t, &tmv);
#endif
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02dZ",
                  tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday,
                  tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    return buf;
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

static bool parseItems(const std::string &text, std::vector<LibraryItem> &out, std::string &err) {
    Json root = Json::parse(text, &err);
    if (!root.isArray()) {
        if (err.empty()) err = "形式が違います（配列ではありません）";
        return false;
    }
    for (const Json &j : root.items()) {
        LibraryItem it;
        it.id = j["id"].str();
        if (it.id.empty()) it.id = Library::newUUID();
        it.name = j["name"].str();
        it.created = j["created"].isString() ? j["created"].str() : Library::nowISO8601();
        it.note = j["note"].str();
        for (const Json &t : j["tags"].items()) it.tags.push_back(t.str());
        it.raw = j["snapshot"];
        snapshotFromJson(it.raw, it.snapshot);
        out.push_back(std::move(it));
    }
    return true;
}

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
    Json root = Json::array();
    for (const LibraryItem &it : items_) {
        Json j = Json::object();
        j.set("id", Json(it.id));
        j.set("name", Json(it.name));
        j.set("created", Json(it.created));
        j.set("note", Json(it.note));
        Json tags = Json::array();
        for (const std::string &t : it.tags) tags.push(Json(t));
        j.set("tags", std::move(tags));
        j.set("snapshot", snapshotToJson(it.snapshot, it.raw));
        root.push(std::move(j));
    }
    if (!writeFile(joinPath(folder_, "index.json"), root.dump(2))) {
        lastError_ = "ライブラリを保存できませんでした";
        return false;
    }
    lastError_.clear();
    return true;
}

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
    std::remove(thumbnailPath(id).c_str());
    items_.erase(items_.begin() + i);
    return save();
}

bool Library::rename(const std::string &id, const std::string &name) {
    int i = indexOf(id);
    if (i < 0) return false;
    items_[size_t(i)].name = name;
    return save();
}

bool Library::setNote(const std::string &id, const std::string &note) {
    int i = indexOf(id);
    if (i < 0) return false;
    items_[size_t(i)].note = note;
    return save();
}

bool Library::duplicate(const std::string &id, std::string *newID) {
    int i = indexOf(id);
    if (i < 0) return false;
    LibraryItem copy = items_[size_t(i)];
    copy.id = newUUID();
    copy.created = nowISO8601();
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
    return save();
}

bool Library::exportAll(const std::string &path) const {
    Json root = Json::array();
    for (const LibraryItem &it : items_) {
        Json j = Json::object();
        j.set("id", Json(it.id));
        j.set("name", Json(it.name));
        j.set("created", Json(it.created));
        j.set("note", Json(it.note));
        Json tags = Json::array();
        for (const std::string &t : it.tags) tags.push(Json(t));
        j.set("tags", std::move(tags));
        j.set("snapshot", snapshotToJson(it.snapshot, it.raw));
        root.push(std::move(j));
    }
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
        items_.insert(items_.begin(), *it);
        n++;
    }
    if (n) save();
    lastError_.clear();
    return n;
}

}  // namespace fsx
