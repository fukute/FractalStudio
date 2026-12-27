#include "fsx_nature.h"

#include <cmath>
#include <cstdlib>

#include "fsx_json.h"
#include "fsx_render.h"

extern "C" {
#include "fcore.h"
}

namespace fsx {

// ------------------------------------------------------------------ 内部状態
namespace {

struct EngineInfo {
    std::vector<ParamSpec> specs;
    std::vector<std::string> palette;
};

struct Catalog {
    bool ok = false;
    std::vector<ParamSpec> common;
    std::map<std::string, EngineInfo> engines;
    std::vector<std::string> categories;
    std::vector<NaturePreset> presets;
    std::map<std::string, size_t> index;
};

Catalog &catalog() {
    static Catalog c;
    return c;
}

const std::vector<ParamSpec> kNoSpecs;
const std::vector<std::string> kNoStrings;

ParamSpec readSpec(const Json &j) {
    ParamSpec s;
    s.key = j["key"].str();
    s.label = j["label"].str();
    s.min = j["min"].num(0);
    s.max = j["max"].num(1);
    s.def = j["def"].num(s.min);
    s.isInteger = j["int"].boolean(false);
    return s;
}

}  // namespace

// ------------------------------------------------------------------ 読み込み
bool NatureCatalog::load(const std::string &path) {
    if (catalog().ok) return true;
    std::string text;
    if (!readFile(path, text)) return false;
    return loadText(text);
}

bool NatureCatalog::loadText(const std::string &text) {
    Catalog &c = catalog();
    if (c.ok) return true;

    std::string err;
    Json root = Json::parse(text, &err);
    if (!root.isObject()) return false;

    for (const Json &j : root["common"].items()) c.common.push_back(readSpec(j));

    for (const auto &kv : root["engines"].fields()) {
        EngineInfo e;
        for (const Json &j : kv.second["specs"].items()) e.specs.push_back(readSpec(j));
        for (const Json &j : kv.second["palette"].items()) e.palette.push_back(j.str());
        c.engines[kv.first] = std::move(e);
    }

    for (const Json &j : root["categories"].items()) c.categories.push_back(j.str());

    for (const Json &j : root["presets"].items()) {
        NaturePreset p;
        p.id = j["id"].str();
        p.name = j["name"].str();
        p.category = j["category"].str();
        p.engine = j["engine"].str();
        p.mode = j["mode"].integer(0);
        for (const auto &kv : j["values"].fields()) p.values[kv.first] = kv.second.num(0);
        for (const Json &s : j["palette"].items()) p.palette.push_back(s.str());
        c.index[p.id] = c.presets.size();
        c.presets.push_back(std::move(p));
    }

    c.ok = !c.presets.empty();
    return c.ok;
}

bool NatureCatalog::loaded() { return catalog().ok; }

const std::vector<NaturePreset> &NatureCatalog::all() { return catalog().presets; }
const std::vector<std::string> &NatureCatalog::categories() { return catalog().categories; }
const std::vector<ParamSpec> &NatureCatalog::commonSpecs() { return catalog().common; }

const NaturePreset *NatureCatalog::byID(const std::string &id) {
    Catalog &c = catalog();
    auto it = c.index.find(id);
    return it == c.index.end() ? nullptr : &c.presets[it->second];
}

const std::vector<ParamSpec> &NatureCatalog::specs(const std::string &engine) {
    Catalog &c = catalog();
    auto it = c.engines.find(engine);
    return it == c.engines.end() ? kNoSpecs : it->second.specs;
}

const std::vector<std::string> &NatureCatalog::paletteLabels(const std::string &engine) {
    Catalog &c = catalog();
    auto it = c.engines.find(engine);
    return it == c.engines.end() ? kNoStrings : it->second.palette;
}

std::map<std::string, double> NatureCatalog::defaults(const NaturePreset &p) {
    std::map<std::string, double> v;
    for (const ParamSpec &s : specs(p.engine)) v[s.key] = s.def;
    for (const ParamSpec &s : commonSpecs()) v[s.key] = s.def;
    for (const auto &kv : p.values) v[kv.first] = kv.second;
    return v;
}

// ------------------------------------------------------------------ パレット
std::vector<RGB> NaturePreset::paletteRGB() const {
    std::vector<RGB> out;
    out.reserve(palette.size());
    for (const std::string &s : palette) {
        const char *p = s.c_str();
        while (*p == '#' || *p == ' ') p++;
        uint32_t h = uint32_t(std::strtoul(p, nullptr, 16));
        out.push_back(RGB::hex(h));
    }
    return out;
}

RGB nextPaletteColor(const std::vector<RGB> &palette, uint64_t &seed) {
    if (palette.empty()) return RGB(0.5f, 0.5f, 0.5f);
    RGB last = palette.back();
    RGB prev = palette.size() > 1 ? palette[palette.size() - 2] : last;
    RGB mid = prev.mix(last, 0.5f);
    // はっきり違いが分かる色（色相を大きくずらす）
    seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
    float r = float((seed >> 33) % 1000) / 1000.f;          // 0..1
    float shift = (palette.size() % 2 == 0 ? 1.f : -1.f) * (35.f + r * 35.f);
    return mid.adjusted(shift, 1.2f, 1.05f);
}

// ------------------------------------------------------------------ 描画
std::vector<uint32_t> renderNature(const NaturePreset &preset,
                                   const std::map<std::string, double> &valuesIn,
                                   const std::vector<RGB> &palette,
                                   int width, int height,
                                   const volatile int *cancel) {
    if (width <= 0 || height <= 0) return {};
    clearVectorState();

    std::map<std::string, double> values = valuesIn;

    auto get = [&](const char *k, double d) {
        auto it = values.find(k);
        return it == values.end() ? d : it->second;
    };
    float hue = float(get("hue", 0));
    float sat = float(get("saturation", 1));
    float bri = float(get("brightness", 1));

    std::vector<float> flat;
    flat.reserve(palette.size() * 3);
    for (const RGB &c : palette) {
        RGB a = c.adjusted(hue, sat, bri);
        flat.push_back(a.r);
        flat.push_back(a.g);
        flat.push_back(a.b);
    }

    // 追加した色の数を C コアに伝える（元の色の役割は変えず、追加分は色の変化に使う）
    int base = int(preset.palette.size());
    values["extraColors"] = double(palette.size() > size_t(base) ? int(palette.size()) - base : 0);

    std::vector<const char *> keys;
    std::vector<double> vals;
    keys.reserve(values.size());
    vals.reserve(values.size());
    for (const auto &kv : values) {
        keys.push_back(kv.first.c_str());
        vals.push_back(kv.second);
    }

    std::vector<uint32_t> out(size_t(width) * size_t(height), 0xFF000000u);
    int ok = fc_nature_render(preset.engine.c_str(), preset.mode,
                              int(keys.size()), keys.data(), vals.data(),
                              int(palette.size()), flat.empty() ? nullptr : flat.data(),
                              width, height, out.data(), cancel);
    if (!ok) return {};
    if (cancel && *cancel) return {};
    return out;
}

}  // namespace fsx
