// ブッダブロの蓄積（macOS 版 Fractal/BuddhaEngine.swift に対応）。標本を足すたびに像が細かくなる
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "fsx_modes.h"
#include "fsx_render.h"

namespace fsx {

class BuddhaSession {
public:
    /// 作れなければ null
    static std::unique_ptr<BuddhaSession> create(const CompiledFormula &f, const BuddhaSettings &s, const Settings2D &s2,
                                                 const Region2D &region, int w, int h, uint32_t seed = 1);
    /// 蓄積をやり直す必要がある設定を並べたもの（同じなら続きから足せる）
    static std::string key(const BuddhaSettings &s, const Settings2D &s2, const Region2D &region, int w, int h);
    ~BuddhaSession();

    void run(long long samples, CancelToken *token);
    long long samples() const;
    const char *methodName() const;
    std::vector<uint32_t> image(const BuddhaSettings &look, const std::vector<uint32_t> &lut) const;
    int width() const { return w_; }
    int height() const { return h_; }

private:
    BuddhaSession() = default;
    void *ptr_ = nullptr;
    int w_ = 0, h_ = 0, layers_ = 1;
};

}  // namespace fsx
