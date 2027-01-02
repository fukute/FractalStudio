// お気に入りの追加と、共有ファイルを使った合わせ方の確認
//     QT_QPA_PLATFORM=offscreen ./fsx_share [絵を置くフォルダ] [Mac 版と受け渡しする共有ファイル]
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest/QtTest>
#include <cstdio>

#include "FractalPane.h"
#include "ImageView.h"
#include "LibraryPane.h"
#include "LibraryShare.h"
#include "MainWindow.h"
#include "fsx_json.h"
#include "fsx_l10n.h"
#include "fsx_nature.h"

using fsx::Library;

static int bad = 0;
static void check(bool ok, const char *what) {
    std::printf("%s  %s\n", ok ? "OK " : "NG ", what);
    std::fflush(stdout);
    if (!ok) bad++;
}

static std::string names(const Library &l) {
    std::string s;
    for (const auto &it : l.items()) s += (s.empty() ? "" : ",") + it.name;
    return s;
}
static std::string sorted(const Library &l) {
    std::vector<std::string> v;
    for (const auto &it : l.items()) v.push_back(it.name);
    std::sort(v.begin(), v.end());
    std::string s;
    for (auto &n : v) s += (s.empty() ? "" : ",") + n;
    return s;
}

/// 1 台分。ファイルの代わりに、渡した文字列を読み書きする
struct Device {
    explicit Device(const QString &folder) : lib((QDir().mkpath(folder), folder.toUtf8().constData())) { lib.setSharing(true); }
    Library lib;
    bool sync(std::string &file, bool write = true) {
        fsx::LibraryThumbIO io;
        io.load = [&](const std::string &id) { std::string t; fsx::readFile(lib.thumbnailPath(id), t); return t; };
        io.save = [&](const std::string &id, const std::string &t) { fsx::writeFile(lib.thumbnailPath(id), t); };
        io.exists = [&](const std::string &id) { std::string t; return fsx::readFile(lib.thumbnailPath(id), t); };
        const fsx::LibraryMerge m = Library::merge(lib.items(), lib.deletions(), file, io);
        if (m.error != fsx::LibraryMerge::Error::None) return false;
        if (m.fileChanged && write) file = m.text;
        wrote = m.fileChanged;
        lib.apply(m);
        return true;
    }
    bool wrote = false;
};

static void mergeTests(const QString &root) {
    std::string file;
    Device a(root + "/a"), b(root + "/b"), c(root + "/c");
    fsx::Snapshot s;
    s.region = fsx::Region2D(-0.75, 0.1, 1e-3);
    const std::string a1 = a.lib.add("a1", s);
    fsx::writeFile(a.lib.thumbnailPath(a1), "THUMB");
    b.lib.add("b1", s);
    a.sync(file); b.sync(file); a.sync(file); c.sync(file);
    check(sorted(a.lib) == "a1,b1" && sorted(b.lib) == "a1,b1" && sorted(c.lib) == "a1,b1", "3 台の一覧がそろう");
    std::string t;
    check(fsx::readFile(c.lib.thumbnailPath(a1), t) && t == "THUMB", "小さな絵も届く");
    check(c.lib.find(a1)->snapshot.region.scale == 1e-3, "座標や設定も届く");
    a.sync(file); b.sync(file); c.sync(file);
    check(!a.wrote && !b.wrote && !c.wrote, "変わっていなければ書かない");

    b.lib.rename(a1, "改名");
    c.sync(file); b.sync(file); a.sync(file); c.sync(file);
    check(a.lib.find(a1)->name == "改名" && c.lib.find(a1)->name == "改名", "名前の変更が届く");
    c.lib.rename(a1, "もう一度"); a.lib.setNote(a1, "前の覚え書き");
    c.lib.setNote(a1, "後の覚え書き");   // 同じ 1 秒の中でも、後から変えた方が残る
    a.sync(file); c.sync(file); a.sync(file); b.sync(file);
    check(a.lib.find(a1)->name == "もう一度" && b.lib.find(a1)->note == "後の覚え書き", "両方で変えたら新しい方が残る");

    a.lib.remove(a1);
    a.sync(file); b.sync(file); c.sync(file);
    check(sorted(b.lib) == "b1" && sorted(c.lib) == "b1" && !fsx::readFile(b.lib.thumbnailPath(a1), t), "削除が届く");
    a.sync(file);
    check(sorted(a.lib) == "b1", "消したものが戻ってこない");

    // 2 台が同時に書いて、片方の書き込みが失われても元に戻る
    std::string mine = file, theirs = file;
    a.lib.add("a2", s); b.lib.add("b2", s);
    a.sync(mine); b.sync(theirs);
    file = theirs;                      // a の分が消えた
    c.sync(file); a.sync(file); b.sync(file); c.sync(file);
    check(sorted(a.lib) == "a2,b1,b2" && sorted(b.lib) == "a2,b1,b2" && sorted(c.lib) == "a2,b1,b2", "同時に書いて片方が消えても戻る");
    file.clear();                       // 中身が空になっても、どれか 1 台から戻る
    c.sync(file); Device d(root + "/d"); d.sync(file);
    check(sorted(d.lib) == "a2,b1,b2", "空になった共有ファイルを作り直せる");

    // 消した後に、ほかの端末で変えていたら残す
    const std::string b1 = b.lib.items().back().id;
    a.lib.remove(b1);
    QTest::qWait(2100);
    b.lib.rename(b1, "b1 改");
    a.sync(file); b.sync(file); a.sync(file);
    check(a.lib.find(b1) && a.lib.find(b1)->name == "b1 改", "消した後に変えたものは残る");

    // 知らない項目・知らない種類
    fsx::Json j = fsx::Json::parse(file);
    fsx::Json items = fsx::Json::array();
    for (const fsx::Json &x : j["items"].items()) {
        fsx::Json y = x, sn = x["snapshot"];
        sn.set("future", fsx::Json(7));
        y.set("snapshot", sn);
        y.set("rating", fsx::Json(5));
        items.push(y);
    }
    fsx::Json odd = fsx::Json::object();
    odd.set("id", fsx::Json("../../evil"));
    items.push(odd);
    j.set("items", items);
    j.set("future", fsx::Json("x"));
    file = j.dump();
    d.lib.add("d1", s);
    d.sync(file);
    const fsx::Json k = fsx::Json::parse(file);
    int kept = 0;
    for (const fsx::Json &x : k["items"].items()) kept += x["rating"].integer() == 5 && x["snapshot"]["future"].integer() == 7;
    check(kept == 3 && k["future"].str() == "x" && d.lib.items().size() == 4, "新しい版が書いた知らない項目を消さない");
    for (const auto &it : d.lib.items()) check(Library::isUUID(it.id), "変な id のものは一覧に入れない");

    std::string broken = file.substr(0, file.size() / 2), other = "[]";
    check(!d.sync(broken) && !d.sync(other) && broken.size() == file.size() / 2 && other == "[]", "壊れたもの・別のファイルには触らない");

    // 共有をやめると記録を捨てる。また始めても、やめている間に消したものは共有側から消えない
    a.sync(file);
    const size_t n = a.lib.items().size();
    a.lib.setSharing(false);
    a.lib.remove(a.lib.items().front().id);
    a.lib.setSharing(true);
    a.sync(file); b.sync(file);
    check(a.lib.items().size() == n && b.lib.items().size() == n, "共有をやめている間の削除は、ほかへ広がらない");
}

static bool waitFor(std::function<bool()> f, int ms = 8000) { return QTest::qWaitFor(f, ms); }

static void fileTests(const QString &root) {
    Library la((root + "/fa").toUtf8().constData()), lb((root + "/fb").toUtf8().constData());
    QSettings().clear();
    LibraryShare *a = new LibraryShare(&la), *b = new LibraryShare(&lb);
    const QString path = root + "/クラウド/お気に入り.json";
    QDir().mkpath(root + "/クラウド");
    QString why;
    int began = 0;
    for (LibraryShare *s : {a, b})
        QObject::connect(s, &LibraryShare::began, [&](bool ok, const QString &w) { began++; why = ok ? "ok" : w; });
    auto begin = [&](LibraryShare *s, const QString &p, bool create) {
        began = 0;
        s->begin(p, create);
        waitFor([&] { return began > 0; });
        return why;
    };
    check(begin(b, path, false) == "共有ファイルが見つかりません" && !b->isOn(), "無いファイルは開けない（有効にもならない）");
    QFile other(root + "/クラウド/別.json");
    other.open(QIODevice::WriteOnly); other.write("{\"a\":1}"); other.close();
    check(begin(b, other.fileName(), false) == "お気に入りの共有ファイルではありません" && !b->isOn(), "別のファイルは開けない");

    QImage img(1200, 700, QImage::Format_RGB32);
    for (int y = 0; y < 700; y++) for (int x = 0; x < 1200; x++) img.setPixel(x, y, qRgb(x / 5, y / 3, (x ^ y) & 255));
    const std::string one = la.add("一つ目", fsx::Snapshot());
    img.save(QString::fromUtf8(la.thumbnailPath(one).c_str()), "PNG");
    check(begin(a, path, true) == "ok" && a->isOn() && QFile::exists(path), "共有ファイルを作れる");
    check(begin(b, path, false) == "ok" && names(lb) == "一つ目", "2 台目で開くと同じ一覧になる");
    const QImage got(QString::fromUtf8(lb.thumbnailPath(one).c_str()));
    const QColor p = got.isNull() ? QColor() : got.pixelColor(got.width() / 2, got.height() / 2), q = img.pixelColor(600, 350);
    check(got.width() == 360 && qAbs(p.red() - q.red()) < 12 && qAbs(p.green() - q.green()) < 12, "小さな絵が届く");
    std::printf("      共有ファイル %lld バイト（1 件）\n", (long long)QFileInfo(path).size());

    lb.add("二つ目", fsx::Snapshot());
    b->poke();
    check(waitFor([&] { return QFile(path).size() > 0 && la.items().size() == 2; }, 16000), "手を触れなくても、もう 1 台に届く");
    lb.remove(one);
    b->poke();
    QTest::qWait(1800);
    a->syncNow();
    check(waitFor([&] { return names(la) == "二つ目"; }), "削除も届く");

    // 書きかけで終わったファイル
    QFile f(path);
    f.open(QIODevice::ReadOnly); const QByteArray whole = f.readAll(); f.close();
    f.open(QIODevice::WriteOnly); f.write(whole.left(whole.size() / 2)); f.close();
    a->syncNow();
    check(waitFor([&] { return a->problem() == "共有ファイルの中身が壊れています"; }) && names(la) == "二つ目", "壊れていても手元は無事");
    f.open(QIODevice::WriteOnly); f.write(whole); f.close();
    a->syncNow();
    check(waitFor([&] { return a->problem().isEmpty(); }), "直れば続きから合う");

    QFile::rename(path, path + "x");
    a->syncNow();
    check(waitFor([&] { return a->problem() == "共有ファイルが見つかりません"; }) && !QFile::exists(path), "見えない間は、勝手に作らない");
    QFile::rename(path + "x", path);

    // 変えてすぐ閉じる
    la.add("閉じる直前", fsx::Snapshot());
    a->poke();
    delete a;
    b->syncNow();
    check(waitFor([&] { return lb.items().size() == 2; }), "変えてすぐ閉じても届く");
    b->end();
    check(!b->isOn() && lb.items().size() == 2 && !QFile::exists(root + "/fb/deleted.json"), "やめても手元には残る");
    delete b;
}

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QApplication app(argc, argv);
    QApplication::setOrganizationName("FractalStudio");
    QApplication::setApplicationName("FractalStudioShare");
    fsx::setLanguage(fsx::Lang::JA);
    QFile cat(":/NatureCatalog.json");
    if (cat.open(QIODevice::ReadOnly)) fsx::NatureCatalog::loadText(cat.readAll().toStdString());
    QTemporaryDir tmp;

    if (argc > 2) {
        // Mac 版が書いた共有ファイルを読み、こちらの 1 件を足して書き戻す
        QSettings().clear();
        Library l((tmp.path() + "/mac").toUtf8().constData());
        fsx::Snapshot s;
        s.mode = fsx::Mode::Relief;
        s.gradient = fsx::GradientPalette::presets()[0];
        s.region = fsx::Region2D(-0.7436, 0.1318, 0.02);
        const std::string id = l.add("Windows から", s);
        QImage img(320, 200, QImage::Format_RGB32);
        img.fill(QColor(40, 120, 200));
        img.save(QString::fromUtf8(l.thumbnailPath(id).c_str()), "PNG");
        LibraryShare share(&l);
        bool ok = false, done = false;
        QObject::connect(&share, &LibraryShare::began, [&](bool o, const QString &) { ok = o; done = true; });
        share.begin(argv[2], !QFile::exists(argv[2]));
        waitFor([&] { return done; });
        check(ok, "共有ファイルを読み書きできる");
        for (const auto &it : l.items())
            std::printf("      %s ／ %s ／ %.6g ／ 絵 %d\n", it.name.c_str(), it.snapshot.kindName().c_str(), it.snapshot.magnitude(),
                        QImage(QString::fromUtf8(l.thumbnailPath(it.id).c_str())).width());
        return bad;
    }

    mergeTests(tmp.path());
    fileTests(tmp.path());

    // ---- 画面
    QSettings().clear();
    Library::setDefaultFolder((tmp.path() + "/ui").toUtf8().constData());
    MainWindow w;
    w.resize(1200, 760);
    w.show();
    auto *pane = w.findChild<FractalPane *>();
    auto *nature = w.findChild<NaturePane *>();
    auto *library = w.findChild<LibraryPane *>();
    auto *tabs = w.findChild<QTabWidget *>();
    QTest::qWait(2500);
    const QString out = argc > 1 ? argv[1] : tmp.path();
    w.grab().save(out + "/share_canvas.png");

    QString title, name;
    auto answer = [&] {
        QTimer::singleShot(200, [&] {
            if (auto *in = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
                title = in->windowTitle();
                name = in->textValue();
                in->accept();
            }
        });
    };
    answer();
    pane->findChild<QToolButton *>("favoriteButton")->click();
    check(library->store().items().size() == 1 && title == "お気に入りに追加" && name == "平面 ×1", "絵の上のボタンで追加できる");
    tabs->setCurrentIndex(1);
    waitFor([&] { return !nature->currentImage().isNull(); });
    answer();
    nature->findChild<QToolButton *>("favoriteButton")->click();
    check(library->store().items().size() == 2 && library->store().items()[0].snapshot.isNature(), "自然物の画面でも追加できる");
    tabs->setCurrentIndex(2);
    answer();
    library->findChild<QPushButton *>("libraryAdd")->click();
    check(library->store().items().size() == 3 && library->store().items()[0].snapshot.isNature(),
          "ライブラリの画面では、直前に見ていた絵を追加する");
    tabs->setCurrentIndex(0);
    tabs->setCurrentIndex(2);
    answer();
    library->findChild<QPushButton *>("libraryAdd")->click();
    check(!library->store().items()[0].snapshot.isNature(), "数式の画面を見ていたら、そちらを追加する");
    QTest::qWait(200);
    w.grab().save(out + "/share_library.png");

    QTimer::singleShot(300, [&] {
        QWidget *d = QApplication::activeModalWidget();
        check(d && d->objectName() == "shareDialog", "共有の画面が開く");
        if (!d) return;
        d->grab().save(out + "/share_off.png");
        library->share()->begin(tmp.path() + "/ui.json", true);
        waitFor([&] { return library->share()->isOn() && !library->share()->isBusy(); });
        check(d->findChild<QPushButton *>("shareStop")->isVisible() && !d->findChild<QPushButton *>("shareCreate")->isVisible(),
              "共有を始めると画面が切り替わる");
        d->grab().save(out + "/share_on.png");
        static_cast<QDialog *>(d)->accept();
    });
    library->findChild<QPushButton *>("libraryShare")->click();
    check(library->findChild<QPushButton *>("libraryShare")->text() == "✓ 共有中", "ライブラリの画面に共有中と出る");
    w.resize(430, 800);
    tabs->setCurrentIndex(0);
    QTest::qWait(400);
    w.grab().save(out + "/share_narrow.png");
    std::printf(bad ? "NG %d 件\n" : "すべて OK\n", bad);
    return bad ? 1 : 0;
}
