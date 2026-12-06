// 自然物フラクタル（macOS 版 Nature/NatureCatalog.swift・NatureModel.swift に対応）
//
// NatureCatalog.json を読み、C コアの fc_nature_render を呼ぶ。
// プリセットの id・name・category・engine 名は macOS 版と同じ文字列のまま扱う。
// 保存データの識別子になるため、英語表示は表示の瞬間に訳す。
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "fsx_color.h"

namespace fsx {

// ------------------------------------------------------- パラメータの仕様
struct ParamSpec {
    std::string key;
    std::string label;
    double min = 0;
    double max = 1;
    double def = 0;
    bool   isInteger = false;
};

// ------------------------------------------------------------- プリセット
struct NaturePreset {
    std::string id;
    std::string name;
    std::string category;
    std::string engine;
    int mode = 0;
    std::map<std::string, double> values;
    std::vector<std::string> palette;    // "#RRGGBB"

    std::vector<RGB> paletteRGB() const;
};

// ----------------------------------------------------------- カタログ全体
class NatureCatalog {
public:
    /// NatureCatalog.json を読む。一度読めば以後は同じものを返す
    static bool load(const std::string &path);
    /// 中身を直接渡す（Qt のリソースに埋め込んだものを読むときに使う）
    static bool loadText(const std::string &text);
    static bool loaded();

    static const std::vector<NaturePreset> &all();
    static const std::vector<std::string> &categories();
    static const std::vector<ParamSpec> &commonSpecs();

    static const NaturePreset *byID(const std::string &id);
    static const std::vector<ParamSpec> &specs(const std::string &engine);
    static const std::vector<std::string> &paletteLabels(const std::string &engine);

    /// プリセットの初期値（共通 + エンジン固有 + プリセットの上書き）
    static std::map<std::string, double> defaults(const NaturePreset &p);
};

// ------------------------------------------------------------- 描画
/// 自然物を 1 枚描く。返り値は RGBX 32bit（R,G,B,255 の順）。失敗したら空
std::vector<uint32_t> renderNature(const NaturePreset &preset,
                                   const std::map<std::string, double> &values,
                                   const std::vector<RGB> &palette,
                                   int width, int height,
                                   const volatile int *cancel);

/// パレットに 1 色足す（最後の 2 色の中間を色相でずらす）
RGB nextPaletteColor(const std::vector<RGB> &palette, uint64_t &seed);

}  // namespace fsx
