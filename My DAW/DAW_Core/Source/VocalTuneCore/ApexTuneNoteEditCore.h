#pragma once
#include "ApexTuneTypes.h"
#include <algorithm>

namespace apex { namespace vocaltune {

// Message-thread edit plan. Build before starting the existing undo transaction;
// applying the plan preserves original note IDs and all non-boundary decisions.
struct ApexTuneNoteSplitPlan
{
    std::vector<ApexTuneNote> notes;
    std::vector<int> selectedIndices;
    bool changed = false;
};

inline ApexTuneNoteSplitPlan planNoteSplit(const std::vector<ApexTuneNote>& source,
                                          std::vector<int> selected)
{
    ApexTuneNoteSplitPlan plan;
    std::sort(selected.begin(), selected.end());
    selected.erase(std::unique(selected.begin(), selected.end()), selected.end());
    plan.notes.reserve(source.size() + selected.size());
    for (size_t i = 0; i < source.size(); ++i)
    {
        const bool chosen = std::binary_search(selected.begin(), selected.end(), static_cast<int>(i));
        auto left = source[i];
        const int outputIndex = static_cast<int>(plan.notes.size());
        if (chosen) plan.selectedIndices.push_back(outputIndex);
        if (chosen && left.endSample > left.startSample && left.startSample >= 0
            && left.endSample - left.startSample >= 8)
        {
            auto right = left;
            const int64_t middle = left.startSample + (left.endSample - left.startSample) / 2;
            left.endSample = middle;
            right.startSample = middle;
            // Suffixes such as "_b" collide when the same left note is split
            // twice. New notes need a fresh persistent identity every time.
            do {
                right.noteId = juce::Uuid().toString();
            } while (std::any_of(source.begin(), source.end(), [&](const auto& n){return n.noteId == right.noteId;})
                || std::any_of(plan.notes.begin(), plan.notes.end(), [&](const auto& n){return n.noteId == right.noteId;}));
            plan.notes.push_back(std::move(left));
            plan.notes.push_back(std::move(right));
            plan.selectedIndices.push_back(outputIndex + 1);
            plan.changed = true;
        }
        else
            plan.notes.push_back(std::move(left));
    }
    return plan;
}

}} // namespace apex::vocaltune
