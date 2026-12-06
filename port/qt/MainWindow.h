// 窓とメニュー（macOS 版 App/FractalStudioApp.swift に対応）
#pragma once
#include <QMainWindow>
#include <QTabWidget>

#include "FractalPane.h"
#include "LibraryPane.h"
#include "NaturePane.h"
#include "fsx_l10n.h"

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    MainWindow(QWidget *parent = nullptr);

protected:
    void resizeEvent(QResizeEvent *e) override;

private:
    void buildMenus();
    void setLanguage(fsx::Lang l);
    void saveToLibrary();

    QTabWidget *tabs_ = nullptr;
    FractalPane *fractal_ = nullptr;
    NaturePane *nature_ = nullptr;
    LibraryPane *library_ = nullptr;
    QAction *langJA_ = nullptr;
    QAction *langEN_ = nullptr;
    class QLabel *statusLabel_ = nullptr;
};
