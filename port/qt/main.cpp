// Windows / Linux / Android 版の入口
//
// 計算部分（FractalStudio/Core の C）と、その上の共有レイヤ（shared/）は
// macOS 版とまったく同じものを使う。この下の Qt のコードが画面だけを作る。
#include <QApplication>
#include <QFile>
#include <QIcon>
#include <QLocale>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>

#include "fsx_library.h"

#include "MainWindow.h"
#include "TouchUI.h"
#include "Tr.h"
#include "fsx_l10n.h"
#include "fsx_nature.h"

#ifdef FSX_SELFTEST
#include "../tests/selftest.h"
#endif

int main(int argc, char **argv) {
    // 埋め込んだファイルは静的ライブラリ側にあるので、明示的に登録する
    Q_INIT_RESOURCE(resources);

    QApplication app(argc, argv);
    setupTouchApp();
    QApplication::setOrganizationName("FractalStudio");
    QApplication::setApplicationName("FractalStudio");
    QApplication::setApplicationDisplayName("Fractal Studio");
    QApplication::setWindowIcon(QIcon(":/icon.png"));

    // ---- 表示言語。前回選んだもの、無ければ OS の言語に合わせる
    {
        QSettings s;
        QString code = s.value("language").toString();
        if (code.isEmpty()) code = QLocale::system().name().left(2);
        fsx::setLanguage(fsx::languageFromCode(code.toUtf8().constData(), fsx::Lang::EN));
    }

#ifdef Q_OS_ANDROID
    // Android ではアプリ専用の場所にしか書けない
    fsx::Library::setDefaultFolder(
        (QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/Library")
            .toUtf8()
            .constData());
#endif

    // ---- 自然物のカタログ（実行ファイルに埋め込んである）
    {
        QFile f(":/NatureCatalog.json");
        if (f.open(QIODevice::ReadOnly)) {
            QByteArray data = f.readAll();
            fsx::NatureCatalog::loadText(std::string(data.constData(), size_t(data.size())));
        }
        if (!fsx::NatureCatalog::loaded()) {
            QMessageBox::warning(nullptr, TQ("自然物"),
                                 TQ("自然物のカタログを読めませんでした。") + "\nNatureCatalog.json");
        }
    }

    MainWindow w;
    w.show();
#ifdef FSX_SELFTEST
    selftest::runInApp(&w);
#endif
    return app.exec();
}
