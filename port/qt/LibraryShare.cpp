#include "LibraryShare.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>
#include <functional>
#include <memory>

#include "TouchUI.h"
#include "Tr.h"

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

static const char *kKey = "library/shareFile";
static const int kThumbWidth = 360;

// ------------------------------------------------------------------ 別スレッドでする仕事
struct LibraryShare::Job {
    QString path;
    bool create = false;       // 中身が共有ファイルでなくても、作り直してよい
    QString skipIf;            // ファイルがこの大きさと時刻のままなら、何もしない
    std::vector<fsx::LibraryItem> items;
    fsx::LibraryDeletions deleted;
    unsigned revision = 0;
    std::function<QString(const std::string &)> thumb;
};

struct LibraryShare::Result {
    bool skipped = false;
    const char *problem = nullptr;
    uint broken = 0;
    fsx::LibraryMerge merge;
    unsigned revision = 0;
    QString stamp;
};

/// ファイルが変わったかを見るための印。Android の content://… では分からないので空
static QString fileStamp(const QString &path) {
    if (path.startsWith("content:")) return QString();
    const QFileInfo f(path);
    return f.exists() ? QString("%1/%2").arg(f.size()).arg(f.lastModified().toMSecsSinceEpoch()) : QString();
}

static std::string thumbToText(const QString &png) {
    QImage img(png);
    if (img.isNull()) return std::string();
    if (img.width() > kThumbWidth) img = img.scaledToWidth(kThumbWidth, Qt::SmoothTransformation);
    QByteArray bytes;
    QBuffer buf(&bytes);
    buf.open(QIODevice::WriteOnly);
    img.convertToFormat(QImage::Format_RGB32).save(&buf, "JPEG", 82);
    return bytes.toBase64().toStdString();
}

static void textToThumb(const std::string &text, const QString &png) {
    if (text.size() > 4u << 20) return;
    const QImage img = QImage::fromData(QByteArray::fromBase64(QByteArray(text.data(), int(text.size()))), "JPEG");
    if (!img.isNull()) img.save(png, "PNG");
}

LibraryShare::Result LibraryShare::run(const Job &job) {
    Result r;
    r.revision = job.revision;
    const bool content = job.path.startsWith("content:");
    fsx::LibraryThumbIO io;
    io.load = [&](const std::string &id) { return thumbToText(job.thumb(id)); };
    io.save = [&](const std::string &id, const std::string &t) { textToThumb(t, job.thumb(id)); };
    io.exists = [&](const std::string &id) { return QFileInfo::exists(job.thumb(id)); };

    for (int attempt = 0; attempt < 3; attempt++) {
        r.stamp = fileStamp(job.path);
        if (!job.skipIf.isEmpty() && r.stamp == job.skipIf) { r.skipped = true; return r; }
        QByteArray text;
        // クラウドにつながっていない・消された場所に、勝手に新しく作らない（作るのは共有を始めるときだけ）
        if (!content && !QFileInfo::exists(job.path)) {
            if (!job.create) { r.problem = "共有ファイルが見つかりません"; return r; }
        } else {
            QFile f(job.path);
            if (!f.open(QIODevice::ReadOnly)) {
                if (!job.create) { r.problem = "共有ファイルを読めません"; return r; }
            } else {
                text = f.readAll();
                if (f.error() != QFileDevice::NoError) { r.problem = "共有ファイルを読めません"; return r; }
            }
        }
        r.merge = fsx::Library::merge(job.items, job.deleted, std::string(text.constData(), size_t(text.size())), io);
        if (r.merge.error != fsx::LibraryMerge::Error::None) {
            if (!job.create) {
                const bool broken = r.merge.error == fsx::LibraryMerge::Error::Broken;
                r.problem = broken ? "共有ファイルの中身が壊れています" : "お気に入りの共有ファイルではありません";
                if (broken) r.broken = uint(qHash(text)) | 1u;
                return r;
            }
            r.merge = fsx::Library::merge(job.items, job.deleted, std::string(), io);
        }
        if (!r.merge.fileChanged) return r;
        // 読んでから書くまでの間に、ほかの端末の変更が届いていたらやり直す
        if (fileStamp(job.path) != r.stamp) continue;
        // 別のファイルを作って置き換えると、クラウドの側では「違うファイル」になり、ほかの端末が
        // 見失うことがある。同じファイルに上書きする（途中で失敗しても、中身はどの端末にもある）
        QFile f(job.path);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) { r.problem = "共有ファイルに書き込めません"; return r; }
        const qint64 size = qint64(r.merge.text.size());
        bool ok = f.write(r.merge.text.data(), size) == size && f.flush();
        f.close();
        if (!ok || f.error() != QFileDevice::NoError) { r.problem = "共有ファイルに書き込めません"; return r; }
        r.stamp = fileStamp(job.path);
        return r;
    }
    return r;   // 届き続けているときは、次の機会に書く
}

// ------------------------------------------------------------------ 本体
LibraryShare::LibraryShare(fsx::Library *store, QObject *parent) : QObject(parent), store_(store) {
    pool_ = new QThreadPool;
    pool_->setMaxThreadCount(1);
    path_ = QSettings().value(kKey).toString();

    soon_ = new QTimer(this);
    soon_->setSingleShot(true);
    soon_->setInterval(1200);
    connect(soon_, &QTimer::timeout, this, [this] { launch(false); });

    watch_ = new QTimer(this);
    watch_->setInterval(10000);
    connect(watch_, &QTimer::timeout, this, [this] { launch(true); });

    // 別のアプリから戻ってきたときは、ほかの端末で変わっているかもしれない
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState s) {
        if (s == Qt::ApplicationActive) launch(true);
        else if (soon_->isActive()) syncNow();   // 変えた直後に別のアプリへ移っても、書いてから休む
    });

    if (isOn()) {
        store_->setSharing(true);
        soon_->start();
        if (!path_.startsWith("content:")) watch_->start();
    }
}

LibraryShare::~LibraryShare() {
    // 変えた直後に閉じたときも、共有ファイルに書いてから終わる（クラウドが返事をしないときは待ち続けない）
    bool idle = pool_->waitForDone(4000);
    if (idle && isOn() && (soon_->isActive() || again_)) {
        Job job;
        job.path = path_;
        job.items = store_->items();
        job.deleted = store_->deletions();
        const QString folder = QString::fromUtf8(store_->folder().c_str());
        job.thumb = [folder](const std::string &id) { return folder + "/" + QString::fromStdString(id) + ".png"; };
        pool_->start([job] { run(job); });
        idle = pool_->waitForDone(4000);
    }
    if (idle) delete pool_;   // 片づけは仕事が終わるまで待つので、返事が無いときはそのままにして終わる
}

QString LibraryShare::place() const {
    if (!path_.startsWith("content:")) return QDir::toNativeSeparators(path_);
    return QFileInfo(path_).fileName();   // content://… は Qt が実際の名前に直してくれる
}

void LibraryShare::launch(bool onlyIfFileChanged) {
    const QString path = trying_.isEmpty() ? path_ : trying_;
    if (path.isEmpty()) return;
    if (busy_) {
        again_ = again_ || !onlyIfFileChanged;
        return;
    }
    busy_ = true;
    Job job;
    job.path = path;
    // 壊れた中身がそのまま 1 分続くなら、書きかけで終わったもの。手元の中身で作り直す
    job.create = create_ || (broken_ && brokenFor_.elapsed() > 60000);
    if (onlyIfFileChanged && problem_.isEmpty()) job.skipIf = stamp_;
    job.items = store_->items();
    job.deleted = store_->deletions();
    job.revision = store_->revision();
    const QString folder = QString::fromUtf8(store_->folder().c_str());
    job.thumb = [folder](const std::string &id) { return folder + "/" + QString::fromStdString(id) + ".png"; };
    if (!onlyIfFileChanged) emit stateChanged();
    pool_->start([self = QPointer<LibraryShare>(this), job] {
        auto r = std::make_shared<Result>(run(job));
        if (!qApp) return;
        QMetaObject::invokeMethod(qApp, [self, r, path = job.path] {
            if (self) self->done(path, *r);
        }, Qt::QueuedConnection);
    });
}

void LibraryShare::done(const QString &path, const Result &r) {
    busy_ = false;
    // 待っている間に、共有をやめた・相手を変えたときは捨てる
    if (path == (trying_.isEmpty() ? path_ : trying_)) finish(r);
    if (again_) {
        again_ = false;
        launch(false);
    }
}

void LibraryShare::finish(const Result &r) {
    if (r.skipped) return;
    const bool first = !trying_.isEmpty();
    problem_ = r.problem ? QString::fromUtf8(r.problem) : QString();
    if (r.broken != broken_) {
        broken_ = r.broken;
        brokenFor_.restart();
    }
    if (r.problem) {
        if (first) {
            const QString why = problem_;
            trying_.clear();
            create_ = false;
            problem_.clear();
            if (!isOn()) store_->setSharing(false);
            emit began(false, why);
        }
        emit stateChanged();
        return;
    }
    if (first) {
        path_ = trying_;
        trying_.clear();
        create_ = false;
        QSettings().setValue(kKey, path_);
        if (path_.startsWith("content:")) watch_->stop();
        else watch_->start();
    }
    stamp_ = r.stamp;
    last_ = QDateTime::currentDateTime();
    if (r.merge.localChanged) {
        if (r.revision != store_->revision()) {
            again_ = true;   // 合わせている間に手元が変わった。新しい手元でもう一度
        } else {
            store_->apply(r.merge);
            if (r.merge.received || !r.merge.removed.empty())
                emit merged(r.merge.received, int(r.merge.removed.size()));
        }
    }
    if (first) emit began(true, QString());
    emit stateChanged();
}

void LibraryShare::begin(const QString &path, bool create) {
#ifdef Q_OS_ANDROID
    if (path.startsWith("content:")) {
        // 選んだファイルを、次にアプリを開いたときも読み書きできるようにする
        QJniEnvironment env;
        const QJniObject ctx = QNativeInterface::QAndroidApplication::context();
        const QJniObject resolver = ctx.callObjectMethod("getContentResolver", "()Landroid/content/ContentResolver;");
        const QJniObject uri = QJniObject::callStaticObjectMethod(
            "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
            QJniObject::fromString(path).object<jstring>());
        if (resolver.isValid() && uri.isValid())
            resolver.callMethod<void>("takePersistableUriPermission", "(Landroid/net/Uri;I)V", uri.object(), jint(3));
        env.checkAndClearExceptions();
    }
#endif
    // 合わせる前の一覧を、念のため手元に残しておく
    store_->exportAll(store_->folder() + "/before-share.json");
    store_->setSharing(true);
    trying_ = path;
    create_ = create;
    if (busy_) again_ = true;
    else launch(false);
}

void LibraryShare::end() {
    path_.clear();
    trying_.clear();
    problem_.clear();
    stamp_.clear();
    last_ = QDateTime();
    broken_ = 0;
    again_ = false;
    soon_->stop();
    watch_->stop();
    QSettings().remove(kKey);
    store_->setSharing(false);
    emit stateChanged();
}

void LibraryShare::poke() {
    if (isOn()) soon_->start();
}

void LibraryShare::syncNow() {
    if (!isOn()) return;
    soon_->stop();
    launch(false);
}

QString LibraryShare::cloudFolder() {
    const QString home = QDir::homePath();
    QStringList all;
#ifdef Q_OS_WIN
    for (char c = 'D'; c <= 'Z'; c++)
        for (const char *name : {"マイドライブ", "My Drive"}) all << QString("%1:/%2").arg(QChar(c)).arg(QString::fromUtf8(name));
#endif
    for (const char *name : {"マイドライブ", "My Drive", "Google Drive", "GoogleDrive"}) all << home + "/" + QString::fromUtf8(name);
    for (const char *env : {"OneDrive", "OneDriveConsumer", "OneDriveCommercial"}) {
        const QString v = qEnvironmentVariable(env);
        if (!v.isEmpty()) all << QDir::fromNativeSeparators(v);
    }
    all << home + "/OneDrive" << home + "/Dropbox" << home + "/iCloudDrive" << home + "/Nextcloud";
    for (const QString &p : all)
        if (QFileInfo(p).isDir()) return p;
    return home;
}

// ------------------------------------------------------------------ 設定画面
void showShareDialog(QWidget *parent, LibraryShare *share) {
    QDialog d(parent);
    d.setObjectName("shareDialog");
    d.setWindowTitle(TQ("クラウドで共有"));
    auto *v = new QVBoxLayout(&d);
    v->setSpacing(10);
    auto *text = new QLabel(&d);
    text->setObjectName("shareText");
    text->setWordWrap(true);
    text->setTextInteractionFlags(Qt::TextSelectableByMouse);
    text->setMinimumWidth(isTouchUI() ? 260 : 460);
    v->addWidget(text);

    auto button = [&](const char *ja, const char *name) {
        auto *b = new QPushButton(TQ(ja), &d);
        b->setObjectName(name);
        b->setAutoDefault(false);
        v->addWidget(b);
        return b;
    };
    QPushButton *create = button("共有を始める（1 台目）…", "shareCreate");
    QPushButton *open = button("共有ファイルを開く（2 台目から）…", "shareOpen");
    QPushButton *sync = button("いますぐ合わせる", "shareSync");
    QPushButton *stop = button("この端末での共有をやめる", "shareStop");
    QPushButton *close = button("閉じる", "shareClose");

    auto refresh = [&] {
        const bool on = share->isOn();
        create->setVisible(!on);
        open->setVisible(!on);
        sync->setVisible(on);
        stop->setVisible(on);
        for (QPushButton *b : {create, open, sync}) b->setEnabled(!share->isBusy());
        QString s;
        if (on) {
            s = TQ("共有ファイル") + ": " + share->place() + "\n\n";
            if (!share->problem().isEmpty()) s += TQ(share->problem());
            else if (share->lastSync().isValid())
                s += TQ("最後に合わせた時刻") + ": " + QLocale().toString(share->lastSync().time(), "HH:mm:ss");
            else s += TQ("合わせています…");
        } else {
            s = TQ("お気に入りを、ほかのパソコンやスマートフォンと同じ内容に保ちます。クラウドのフォルダに共有ファイルを 1 つ置き、どの端末のアプリもそれに合わせます。") + "\n\n" +
                TQ("1 台目では「共有を始める」で、クラウドのフォルダにファイルを作ります。2 台目からは「共有ファイルを開く」で、同じファイルを選びます。") + "\n\n" +
                TQ("Windows・Mac・iPhone・Android のどれからも使うなら、Google ドライブが向いています。");
        }
        text->setText(s);
    };
    refresh();
    QObject::connect(share, &LibraryShare::stateChanged, &d, refresh);
    QObject::connect(share, &LibraryShare::began, &d, [&](bool ok, const QString &why) {
        if (!ok) QMessageBox::warning(&d, TQ("クラウドで共有"), TQ(why));
    });
    const QString filter = "FractalStudio (*.json)";
    QObject::connect(create, &QPushButton::clicked, &d, [&] {
        const QString start = isTouchUI() ? QString("FractalStudio Favorites.json")
                                          : LibraryShare::cloudFolder() + "/FractalStudio Favorites.json";
        const QString path = withSuffix(QFileDialog::getSaveFileName(&d, TQ("共有ファイルを作る場所"), start, filter), "json");
        if (!path.isEmpty()) share->begin(path, true);
    });
    QObject::connect(open, &QPushButton::clicked, &d, [&] {
        // Android では、クラウドが付ける種類の名前がまちまちなので絞り込まない
        const QString path = QFileDialog::getOpenFileName(&d, TQ("共有ファイルを開く"),
                                                          isTouchUI() ? QString() : LibraryShare::cloudFolder(),
                                                          isTouchUI() ? QString() : filter);
        if (!path.isEmpty()) share->begin(path, false);
    });
    QObject::connect(sync, &QPushButton::clicked, &d, [&] { share->syncNow(); });
    QObject::connect(stop, &QPushButton::clicked, &d, [&] { share->end(); });
    QObject::connect(close, &QPushButton::clicked, &d, &QDialog::accept);
    d.exec();
}
