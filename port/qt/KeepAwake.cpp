#include "KeepAwake.h"

#include <QtGlobal>

#if defined(Q_OS_WIN)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
KeepAwake::KeepAwake() { SetThreadExecutionState(ES_CONTINUOUS | ES_SYSTEM_REQUIRED); }
KeepAwake::~KeepAwake() { SetThreadExecutionState(ES_CONTINUOUS); }

#elif defined(Q_OS_ANDROID)
#include <QCoreApplication>
#include <QJniObject>
static void keepScreen(bool on) {
    // 窓の設定は、Android の側の画面のスレッドからしか変えられない
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([on] {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.isValid()) return;
        QJniObject window = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
        if (window.isValid()) window.callMethod<void>(on ? "addFlags" : "clearFlags", "(I)V", 0x80);   // FLAG_KEEP_SCREEN_ON
    });
}
KeepAwake::KeepAwake() { keepScreen(true); }
KeepAwake::~KeepAwake() { keepScreen(false); }

#else
KeepAwake::KeepAwake() {}
KeepAwake::~KeepAwake() {}
#endif
