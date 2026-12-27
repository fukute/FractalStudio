// お気に入りライブラリ（macOS 版 Library/LibraryStore.swift に対応）
//
// 保存ファイルの形は macOS 版とそろえてある。index.json は Swift の Codable が
// 書いたものをそのまま読めるし、こちらが書いたものを macOS 版でも読める。
//
// こちらが知らない項目（macOS 版だけにある設定など）は、読み込んだ JSON を
// そのまま持ち回して書き戻す。Mac で作ったものを Windows 版で開いて名前を
// 変えても、知らない設定が消えない。
#pragma once
#include <string>
#include <vector>

#include "fsx_color.h"
#include "fsx_json.h"
#include "fsx_modes.h"
#include "fsx_nature.h"
#include "fsx_types.h"

namespace fsx {

/// 画面の状態 1 件分
struct Snapshot {
    Mode mode = Mode::Plane;
    Region2D region{-0.6, 0.0, 3.6};
    Region2D baseRegion{-0.6, 0.0, 3.6};
    Settings2D settings;
    ColorSettings colors;
    GradientPalette gradient;
    ReliefSettings relief;
    Camera3D reliefCamera = reliefDefaultCamera();
    Settings3D settings3D;
    Camera3D camera = spaceDefaultCamera(SpaceType::Mandelbulb);
    BuddhaSettings buddha;
    AnimationSettings anim;
    std::vector<Region2D> keyframes2D;

    // 自然物（使わないときは natureID が空）
    std::string natureID;
    std::map<std::string, double> natureValues;
    std::vector<RGB> naturePalette;

    bool isNature() const { return !natureID.empty(); }
    /// 一覧に出す種類の名前。絞り込みの突き合わせに使うので日本語のまま返す
    std::string kindName() const;
    double magnitude() const;
};

struct LibraryItem {
    std::string id;          // UUID（大文字・ハイフン区切り）
    std::string name;
    std::string created;     // ISO8601
    std::string note;
    std::vector<std::string> tags;
    Snapshot snapshot;
    Json raw;                // 読み込んだ元の JSON（知らない項目を残すため）
};

class Library {
public:
    /// 保存先フォルダ。macOS と同じ役割の場所を OS ごとに選ぶ
    ///   Windows  %APPDATA%\FractalStudio\Library
    ///   Linux    ~/.local/share/FractalStudio/Library
    static std::string defaultFolder();
    /// OS ごとの既定を使わず、置き場所を指定する（Android のようにアプリ専用の
    /// 場所が決まっている環境で、起動時に 1 回呼ぶ）
    static void setDefaultFolder(const std::string &path);

    explicit Library(std::string folder);

    bool load();
    bool save();

    const std::vector<LibraryItem> &items() const { return items_; }
    const std::string &lastError() const { return lastError_; }
    const std::string &folder() const { return folder_; }
    std::string thumbnailPath(const std::string &id) const;

    /// 追加（新しいものが先頭）。戻り値は作られた id
    std::string add(const std::string &name, const Snapshot &s);
    bool remove(const std::string &id);
    bool rename(const std::string &id, const std::string &name);
    bool setNote(const std::string &id, const std::string &note);
    bool duplicate(const std::string &id, std::string *newID = nullptr);
    bool update(const std::string &id, const Snapshot &s);

    const LibraryItem *find(const std::string &id) const;

    bool exportAll(const std::string &path) const;
    /// 取り込み（同じ id は飛ばす）。戻り値は増えた件数、失敗は -1
    int importFile(const std::string &path);

    static std::string newUUID();
    static std::string nowISO8601();

private:
    int indexOf(const std::string &id) const;

    std::string folder_;
    std::string lastError_;
    std::vector<LibraryItem> items_;
};

// JSON との変換（単体で使えるようにしておく。設定の書き出しにも使う）
Json  snapshotToJson(const Snapshot &s, const Json &base = Json());
void  snapshotFromJson(const Json &j, Snapshot &out);

}  // namespace fsx
