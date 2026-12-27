// 時間のかかる処理を、画面を止めずに待つ（途中でやめられる）
#pragma once
#include <QString>
#include <functional>

#include "fsx_render.h"

class QWidget;

/// work を別スレッドで実行し、終わるまで「計算中」の窓を出しておく。
/// 最後まで終わったら true、使う人が「やめる」を押したら false。
/// work は token->cancelled() を見て、途中で戻れるようにしておくこと
bool runBusy(QWidget *parent, const QString &text, const std::function<void(fsx::CancelToken *)> &work);
