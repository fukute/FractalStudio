// 絵の右上の「☆ お気に入りに追加」（Windows / Linux / Android 共通）
#pragma once
#include <QToolButton>

class FavoriteButton : public QToolButton {
public:
    /// host（絵を出している部品）の右上に重ねる。right は右端から空けておく幅（ほかのボタンの分）
    FavoriteButton(QWidget *host, int right);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void paintEvent(QPaintEvent *e) override;

private:
    void place();
    int right_ = 0;
    bool wide_ = false;   // 広いときは文字も出す
};
