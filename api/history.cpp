// History of api/project.h: 1.0 main.Desk.remember/undo.
#include "project.h"

void History::remember(const Edit& before) {
    undo_.push_back(before);
    if (undo_.size() > limit) undo_.erase(undo_.begin());
    redo_.clear();
}

std::optional<Edit> History::undo(const Edit& current) {
    if (undo_.empty()) return std::nullopt;
    redo_.push_back(current);
    Edit e = undo_.back();
    undo_.pop_back();
    return e;
}

std::optional<Edit> History::redo(const Edit& current) {
    if (redo_.empty()) return std::nullopt;
    undo_.push_back(current);
    Edit e = redo_.back();
    redo_.pop_back();
    return e;
}
