// 保存の確認：画面のボタンを押して、保存画面で場所を決めて、できたファイルを開き直す
//     QT_QPA_PLATFORM=offscreen ./fsx_save      Qt の保存画面で一通り
//     FSX_NATIVE=1 ./fsx_save                   Windows 本来の保存画面で（画面のある環境だけ）
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest/QtTest>
#include <atomic>
#include <cstdio>
#include <functional>
#include <thread>

#include "FractalPane.h"
#include "LibraryPane.h"
#include "MainWindow.h"
#include "NaturePane.h"
#include "VideoWriter.h"
#include "fsx_l10n.h"
#include "fsx_nature.h"
#ifdef _WIN32
#include <windows.h>
#endif

static int bad = 0;
static void check(bool ok, const QString &what) {
    std::printf("%s  %s\n", ok ? "OK " : "NG ", qUtf8Printable(what));
    std::fflush(stdout);
    if (!ok) bad++;
}

static QString want;          // 保存画面で決める場所
static QStringList warned;    // 出てきた知らせ

#ifdef _WIN32
/// Windows 本来の保存画面に、場所を書き込んで「保存」を押す
static void driveNative(const std::atomic<bool> &stop, const std::wstring &path, std::atomic<int> &seen) {
    struct Find { HWND dlg = nullptr, edit = nullptr; };
    while (!stop) {
        Sleep(300);
        Find f;
        EnumWindows([](HWND h, LPARAM p) -> BOOL {
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            wchar_t c[64] = L"";
            GetClassNameW(h, c, 64);
            if (pid == GetCurrentProcessId() && IsWindowVisible(h) && !wcscmp(c, L"#32770")) { reinterpret_cast<Find *>(p)->dlg = h; return FALSE; }
            return TRUE;
        }, LPARAM(&f));
        if (!f.dlg) continue;
        EnumChildWindows(f.dlg, [](HWND h, LPARAM p) -> BOOL {
            wchar_t c[64] = L"";
            GetClassNameW(h, c, 64);
            if (GetDlgCtrlID(h) == 1001 && !wcscmp(c, L"Edit")) { reinterpret_cast<Find *>(p)->edit = h; return FALSE; }
            return TRUE;
        }, LPARAM(&f));
        if (!f.edit) continue;
        Sleep(700);
        SendMessageW(f.edit, WM_SETTEXT, 0, LPARAM(path.c_str()));
        Sleep(200);
        PostMessageW(f.dlg, WM_COMMAND, IDOK, 0);
        seen++;
        Sleep(1500);
    }
}
#endif

static QPushButton *button(QWidget *in, const char *text) {
    for (QPushButton *b : in->findChildren<QPushButton *>())
        if (b->text() == text) return b;
    return nullptr;
}

int main(int argc, char **argv) {
    Q_INIT_RESOURCE(resources);
    QApplication app(argc, argv);
    QApplication::setOrganizationName("FractalStudio");
    QApplication::setApplicationName("FractalStudioSave");
    fsx::setLanguage(fsx::Lang::JA);
    QFile cat(":/NatureCatalog.json");
    if (cat.open(QIODevice::ReadOnly)) {
        const QByteArray d = cat.readAll();
        fsx::NatureCatalog::loadText(std::string(d.constData(), size_t(d.size())));
    }
    // 日本語と空白の入った場所で確かめる
    QTemporaryDir tmp;
    const QString dir = tmp.path() + "/保存 先フォルダ";
    QDir().mkpath(dir);
    fsx::Library::setDefaultFolder((tmp.path() + "/太郎/Library").toUtf8().constData());

    MainWindow w;
    w.resize(1200, 760);
    w.show();
    auto *pane = w.findChild<FractalPane *>();
    auto *nature = w.findChild<NaturePane *>();
    auto *library = w.findChild<LibraryPane *>();
    QTest::qWait(3000);

    // 出てきた窓を片づける係
    QTimer t;
    QObject::connect(&t, &QTimer::timeout, [&] {
        QWidget *m = QApplication::activeModalWidget();
        if (auto *d = qobject_cast<QFileDialog *>(m)) {
            if (d->acceptMode() == QFileDialog::AcceptSave || QFile::exists(want))
                if (auto *e = d->findChild<QLineEdit *>("fileNameEdit")) {
                    e->setText(want);
                    QMetaObject::invokeMethod(d, "accept");
                }
        } else if (auto *b = qobject_cast<QMessageBox *>(m)) {
            warned << b->text();
            b->accept();
        } else if (auto *in = qobject_cast<QInputDialog *>(m)) {
            in->accept();
        }
    });
    auto press = [&](QWidget *in, const char *text, const QString &path) {
        want = path;
        warned.clear();
        QPushButton *b = button(in, text);
        if (!b) { check(false, QString("ボタンが無い: ") + text); return; }
        b->click();
    };
    // 書き出しの大きさ（初めの値で探す）
    auto setSize = [&](QWidget *in, int w0, int h0, int w1, int h1) {
        for (QSpinBox *s : in->findChildren<QSpinBox *>()) {
            if (s->maximum() != 20000) continue;
            if (s->value() == w0) s->setValue(w1);
            else if (s->value() == h0) s->setValue(h1);
        }
    };
    setSize(pane, 2560, 1600, 640, 400);
    setSize(nature, 1600, 1200, 320, 240);

#ifdef _WIN32
    if (qEnvironmentVariableIsSet("FSX_NATIVE")) {
        for (int i = 0; i < 2; i++) {
            const QString p = dir + (i ? "/自然.png" : "/数式.png");
            std::atomic<bool> stop{false};
            std::atomic<int> seen{0};
            std::thread th(driveNative, std::cref(stop), QDir::toNativeSeparators(p).toStdWString(), std::ref(seen));
            press(i ? static_cast<QWidget *>(nature) : pane, "PNG で保存", p);
            stop = true;
            th.join();
            const QImage img(p);
            check(seen > 0 && !img.isNull(), QString("Windows の保存画面 → %1 %2x%3").arg(QFileInfo(p).fileName()).arg(img.width()).arg(img.height()));
        }
        return bad;
    }
#endif
    t.start(20);

    // ---- 静止画：4 つの表示方式。拡張子を書かなくても .png になる
    for (int m = 0; m < 4; m++) {
        fsx::Snapshot s = pane->snapshot();
        s.mode = fsx::Mode(m);
        s.buddha.targetMillions = 0.3;
        pane->applySnapshot(s);
        press(pane, "PNG で保存", dir + QString("/絵 %1").arg(m));
        const QImage img(dir + QString("/絵 %1.png").arg(m));
        QSet<QRgb> colors;
        for (int y = 0; y < img.height(); y += 5)
            for (int x = 0; x < img.width(); x += 5) colors.insert(img.pixel(x, y));
        check(img.size() == QSize(640, 400) && colors.size() > 20 && warned.isEmpty(), QString("静止画 %1：%2 色").arg(m).arg(colors.size()));
    }

    // ---- 自然物：全種類を、画面が勧める名前そのままで
    int made = 0, all = 0;
    for (const fsx::NaturePreset &p : fsx::NatureCatalog::all()) {
        fsx::Snapshot s;
        s.natureID = p.id;
        nature->applySnapshot(s);
        const QString f = dir + "/" + QString::fromUtf8(p.name.c_str()) + ".png";
        press(nature, "PNG で保存", f);
        all++;
        if (QImage(f).size() == QSize(320, 240) && warned.isEmpty()) made++;
        else std::printf("    だめ: %s\n", p.name.c_str());
    }
    check(all > 0 && made == all, QString("自然物 %1 / %2").arg(made).arg(all));

    // ---- 書けない場所。黙って終わらずに知らせる
    press(pane, "PNG で保存", tmp.path() + "/無い/a.png");
    check(!warned.isEmpty(), "数式：書けない場所は知らせる");
    press(nature, "PNG で保存", tmp.path() + "/無い/a.png");
    check(!warned.isEmpty(), "自然物：書けない場所は知らせる");

    // ---- 動画：1 本と、イン・アウトの 2 本
    {
        fsx::Snapshot s = pane->snapshot();
        s.mode = fsx::Mode::Plane;
        s.keyframes2D = {fsx::Region2D(-0.7436, 0.1318, 3.6), fsx::Region2D(-0.7436, 0.1318, 0.5)};
        s.anim.width = 320;
        s.anim.height = 180;
        s.anim.duration = 0.5;
        const QString ext = VideoWriter::extension();
        pane->applySnapshot(s);
        press(pane, "MP4 動画を書き出す", dir + "/動画 1本");
        check(QFileInfo(dir + "/動画 1本." + ext).size() > 1000 && warned.isEmpty(), "動画 1 本 " + warned.join(" "));
        s.anim.direction = fsx::ZoomDirection::Both;
        pane->applySnapshot(s);
        press(pane, "MP4 動画を書き出す", dir + "/動画 2本." + ext);
        check(QFileInfo(dir + "/動画 2本-in." + ext).size() > 1000 && QFileInfo(dir + "/動画 2本-out." + ext).size() > 1000 && warned.isEmpty(),
              "動画 2 本 " + warned.join(" "));
    }

    // ---- ライブラリ：保存 → 書き出す → 取り込む
    {
        for (QAction *a : w.findChildren<QAction *>())
            if (a->shortcut() == QKeySequence("Ctrl+D")) QTimer::singleShot(0, a, &QAction::trigger);
        QTest::qWait(1500);                       // 名前を聞く窓は、係がそのまま決定する
        check(QFile::exists(tmp.path() + "/太郎/Library/index.json"), "ライブラリが日本語の入ったフォルダに入る");
        press(library, "書き出す", dir + "/一覧");
        check(QFileInfo(dir + "/一覧.json").size() > 100 && warned.isEmpty(), "ライブラリを書き出す");
        press(library, "取り込む", dir + "/一覧.json");
        check(warned.isEmpty(), "書き出したものを取り込む " + warned.join(" "));
    }
    std::printf("できたファイル %d 個、だめ %d\n", int(QDir(dir).entryList(QDir::Files).size()), bad);
    return bad ? 1 : 0;
}
