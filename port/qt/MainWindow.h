// 窓とメニュー（macOS 版 App/FractalStudioApp.swift に対応）
#pragma once
#include <QElapsedTimer>
#include <QMainWindow>
#include <QTabWidget>
#include <vector>

#include "FractalPane.h"
#include "LibraryPane.h"
#include "NaturePane.h"
#include "fsx_l10n.h"

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

protected:
    void resizeEvent(QResizeEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;

private:
    void buildMenus();
    void setLanguage(fsx::Lang l);
    void saveToLibrary();
    /// 電話の画面用：上の帯を使わず、タブの右端の「⋮」にまとめる
    void buildTouchMenu();
    /// 画面の下に少しの間だけ出す知らせ
    void toast(const QString &text);

    QTabWidget *tabs_ = nullptr;
    FractalPane *fractal_ = nullptr;
    NaturePane *nature_ = nullptr;
    LibraryPane *library_ = nullptr;
    QAction *langJA_ = nullptr;
    QAction *langEN_ = nullptr;
    class QLabel *statusLabel_ = nullptr;
    class QLabel *toast_ = nullptr;
    class QTimer *toastTimer_ = nullptr;
    std::vector<QAction *> touchActions_;
    QElapsedTimer backTime_;
};
