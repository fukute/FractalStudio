#include "Tr.h"

Retranslator &Retranslator::shared() {
    static Retranslator r;
    return r;
}

void Retranslator::add(QObject *owner, std::function<void()> apply) {
    entries_.push_back({QPointer<QObject>(owner), std::move(apply)});
}

void Retranslator::runAll() {
    // すでに消えた相手は取り除く
    std::vector<Entry> alive;
    alive.reserve(entries_.size());
    for (Entry &e : entries_) {
        if (e.owner.isNull()) continue;
        e.apply();
        alive.push_back(std::move(e));
    }
    entries_.swap(alive);
}
