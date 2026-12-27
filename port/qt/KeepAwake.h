// 時間のかかる書き出しの間、画面が消えたり、パソコンが眠ったりしないようにする。
// 作っている間だけ効き、消えると元に戻る
#pragma once

class KeepAwake {
public:
    KeepAwake();
    ~KeepAwake();
    KeepAwake(const KeepAwake &) = delete;
    KeepAwake &operator=(const KeepAwake &) = delete;
};
