// パラメータ入力の部品（macOS 版 Common/ParamControls.swift に対応）
#pragma once
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QSlider>
#include <QWidget>
#include <vector>

/// 「名前・スライダ・数値欄」を1行にまとめたもの。
/// 整数のパラメータは decimals=0 で作ると 1 刻みになる。
/// 名前が長いときは twoLine で、1 段目に名前と数値、2 段目にスライダを置く
/// （指で使う画面ではいつもこの形になる）
class ParamSlider : public QWidget {
    Q_OBJECT
public:
    ParamSlider(const char *jaLabel, double lo, double hi, double value,
                int decimals = 3, QWidget *parent = nullptr, bool twoLine = false);

    double value() const;
    void setValue(double v);
    /// 値を変えるが信号は出さない（読み込み時などに使う）
    void setValueQuiet(double v);
    void setRange(double lo, double hi);

signals:
    void valueChanged(double v);

private:
    void syncFromSpin();
    void syncFromSlider();

    QDoubleSpinBox *spin_ = nullptr;
    QSlider *slider_ = nullptr;
    double lo_ = 0, hi_ = 1;
    bool guard_ = false;
};

/// 選択肢をひとつ選ぶ。表示は訳すが、保存に使う値は添字で持つ
class ChoiceBox : public QComboBox {
    Q_OBJECT
public:
    explicit ChoiceBox(QWidget *parent = nullptr);
    /// 日本語の選択肢を並べる。表示だけ訳す
    void setChoices(const std::vector<const char *> &jaItems);
    void setIndexQuiet(int i);

private:
    std::vector<const char *> ja_;
};
