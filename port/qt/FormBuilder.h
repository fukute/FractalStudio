// 設定の欄を並べる道具
//
// 「名前・範囲・つなぐ変数」を 1 行書くと、部品を作って並べ、
//   使う人が動かしたら   変数に入れて changed を呼ぶ
//   sync() を呼んだら    変数の値を部品に戻す（信号は出さない）
// までを引き受ける。高低差・立体・ブッダブロ・動画の欄（ModePanels）で使う。
#pragma once
#include <QVBoxLayout>
#include <functional>
#include <vector>

#include "fsx_color.h"

class QCheckBox;
class QLabel;
class QPushButton;
class QWidget;
class ParamSlider;
class ChoiceBox;

class FormBuilder {
public:
    FormBuilder(QWidget *owner, QVBoxLayout *layout, std::function<void()> changed);

    ParamSlider *slider(const char *ja, double lo, double hi, double *v, int decimals = 2);
    ParamSlider *slider(const char *ja, int lo, int hi, int *v);
    /// 印を付ける欄。文が長いときは折り返す（QCheckBox だけでは折り返せない）
    QWidget *check(const char *ja, bool *v);
    /// 選択肢。get / set で変数との間を取り持つ
    ChoiceBox *choice(const char *ja, const std::vector<const char *> &items,
                      std::function<int()> get, std::function<void(int)> set);
    /// 選ぶとその場で実行する一覧（おすすめの設定など）。1 行目は見出し
    ChoiceBox *action(const char *ja, const std::vector<const char *> &items, std::function<void(int)> run);
    /// 色の四角。続けて呼ぶと横に並ぶ
    QWidget *color(const char *ja, fsx::RGB *v);
    QLabel *heading(const char *ja);
    QLabel *note(const char *ja);
    /// ボタンを並べる
    std::vector<QPushButton *> buttons(const std::vector<std::pair<const char *, std::function<void()>>> &items);
    void add(QWidget *w);

    /// 条件に合うときだけ見せる。値が変わるたびに確かめる
    void showWhen(QWidget *w, std::function<bool()> cond);
    void onSync(std::function<void()> f) { syncs_.push_back(std::move(f)); }
    void sync();

private:
    void touched();
    QWidget *owner_;
    QVBoxLayout *v_;
    std::function<void()> changed_;
    std::vector<std::function<void()>> syncs_, shows_;
    class QHBoxLayout *colorRow_ = nullptr;
    int colorCount_ = 0;
    bool loading_ = false;
};
