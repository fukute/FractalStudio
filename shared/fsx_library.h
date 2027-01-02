// お気に入りライブラリ（macOS 版 Library/LibraryStore.swift に対応）
//
// 保存ファイルの形は macOS 版とそろえてある。index.json は Swift の Codable が
// 書いたものをそのまま読めるし、こちらが書いたものを macOS 版でも読める。
//
// こちらが知らない項目（macOS 版だけにある設定など）は、読み込んだ JSON を
// そのまま持ち回して書き戻す。Mac で作ったものを Windows 版で開いて名前を
// 変えても、知らない設定が消えない。
#pragma once
#include <functional>
#include <map>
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
    std::string modified;    // 最後に変えた時刻（変えていなければ空）。共有のとき、新しい方を残すのに使う
    std::string note;
    std::vector<std::string> tags;
    Snapshot snapshot;
    Json raw;                // 読み込んだ元の JSON（知らない項目を残すため）

    /// 新しさを比べる時刻
    const std::string &stamp() const { return modified > created ? modified : created; }
};

/// 消したものの記録（id → 消した時刻）。共有しているほかの端末からも消すために残す
using LibraryDeletions = std::map<std::string, std::string>;

/// 共有ファイルに入れる小さな絵（JPEG を base64 にしたもの）の出し入れ。画像の変換は画面側の仕事
struct LibraryThumbIO {
    std::function<std::string(const std::string &id)> load;                     // 無ければ空
    std::function<void(const std::string &id, const std::string &data)> save;
    std::function<bool(const std::string &id)> exists;
};

/// 手元のライブラリと共有ファイルを合わせた結果
struct LibraryMerge {
    enum class Error { None, Broken, NotShareFile };
    Error error = Error::None;
    std::vector<LibraryItem> items;      // 合わせたあとの手元の一覧
    LibraryDeletions deleted;
    std::vector<std::string> removed;    // 手元から消えるもの
    int received = 0;                    // 共有ファイルから受け取った件数（新しいもの・変わったもの）
    bool localChanged = false;           // 手元を書き換える必要がある
    bool fileChanged = false;            // 共有ファイルを書き換える必要がある
    std::string text;                    // そのときに書く中身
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

    // ---- クラウドのフォルダに置いた 1 つのファイルで、ほかの端末と合わせる
    //
    // 手元の一覧はそのまま持っておき、共有ファイルとは「id ごとに新しい方」で合わせる。
    // 消したものは時刻と一緒に残す。どの端末も全部の中身を持っているので、2 台が同時に
    // 書いて片方が消えても、次に合わせたときに元へ戻る。
    // ファイルの形は FractalStudio/Library/LibraryShare.swift と同じ：
    //   { "kind": "FractalStudioLibrary", "version": 1,
    //     "items": [ { …index.json の 1 件…, "thumb": "<JPEG の base64>" } ],
    //     "deleted": [ { "id": …, "at": … } ] }

    /// 消した記録を残すか（共有している間だけ残す）。やめると記録も捨てる
    void setSharing(bool on);
    const LibraryDeletions &deletions() const { return deleted_; }
    /// 中身が変わるたびに増える番号。合わせている間に手元が変わったかを見るのに使う
    unsigned revision() const { return revision_; }
    /// 合わせるだけで、手元には触らない（別スレッドで動かしてよい）
    static LibraryMerge merge(const std::vector<LibraryItem> &items, const LibraryDeletions &deleted,
                              const std::string &fileText, const LibraryThumbIO &io);
    /// 合わせた結果を手元に入れる
    bool apply(const LibraryMerge &m);

    static std::string newUUID();
    static bool isUUID(const std::string &s);
    static std::string nowISO8601();

private:
    int indexOf(const std::string &id) const;

    std::string folder_;
    std::string lastError_;
    std::vector<LibraryItem> items_;
    LibraryDeletions deleted_;
    bool sharing_ = false;
    unsigned revision_ = 0;

    void touch(LibraryItem &it);
    void saveDeletions() const;
};

// JSON との変換（単体で使えるようにしておく。設定の書き出しにも使う）
Json  snapshotToJson(const Snapshot &s, const Json &base = Json());
void  snapshotFromJson(const Json &j, Snapshot &out);

}  // namespace fsx
