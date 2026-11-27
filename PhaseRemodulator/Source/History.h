#pragma once
#include <vector>
#include <juce_audio_processors/juce_audio_processors.h>

namespace vd
{
// Undo / redo for the whole parameter set.  The editor polls it (message thread):
// a change is recorded as one step once the user has finished the gesture (mouse released / wheel idle / value typed).
// Changes that come from the host (automation) while the user does nothing are adopted silently, they never fill the history.
class ParamHistory
{
public:
    explicit ParamHistory (juce::AudioProcessor& p) : proc (p) {}

    void reset() { undoStack.clear(); redoStack.clear(); committed = capture(); userFlag = false; busyUntil = 0; }
    void userTouch (int holdMs = 0)                       // call on any user interaction (mouse down / wheel / typed value / menu choice)
    {
        userFlag = true;
        busyUntil = juce::jmax (busyUntil, juce::Time::getMillisecondCounter() + (juce::uint32) holdMs);
    }
    void setMouseBusy (bool b) { mouseBusy = b; }

    void poll()
    {
        if (mouseBusy || juce::Time::getMillisecondCounter() < busyUntil) return;
        auto now = capture();
        if (committed.empty()) { committed = std::move (now); return; }
        if (now != committed)
        {
            if (userFlag) { undoStack.push_back ({ committed, now }); if (undoStack.size() > 200) undoStack.erase (undoStack.begin()); redoStack.clear(); }
            committed = std::move (now);
        }
        userFlag = false;
    }
    bool canUndo() const { return ! undoStack.empty(); }
    bool canRedo() const { return ! redoStack.empty(); }
    bool undo() { return step (undoStack, redoStack, true); }
    bool redo() { return step (redoStack, undoStack, false); }

private:
    struct Step;
    std::vector<float> capture() const
    {
        std::vector<float> v;
        for (auto* p : proc.getParameters())
        {
            const auto cat = p->getCategory();
            if (cat == juce::AudioProcessorParameter::inputMeter || cat == juce::AudioProcessorParameter::outputMeter) { v.push_back (0.f); continue; }
            v.push_back (p->getValue());
        }
        return v;
    }
    struct Step { std::vector<float> before, after; };
    bool step (std::vector<Step>& from, std::vector<Step>& to, bool undoing)
    {
        poll();                                            // settle anything pending so it becomes its own step
        if (from.empty()) return false;
        const auto s = from.back(); from.pop_back(); to.push_back (s);
        const auto& target = undoing ? s.before : s.after;
        const auto& ps = proc.getParameters();
        for (size_t i = 0; i < ps.size() && i < target.size(); ++i)
        {
            if (std::abs (s.before[i] - s.after[i]) < 1.0e-6f) continue;       // only what this step changed (automation elsewhere stays)
            if (std::abs (ps[(int) i]->getValue() - target[i]) > 1.0e-6f)
            { ps[(int) i]->beginChangeGesture(); ps[(int) i]->setValueNotifyingHost (target[i]); ps[(int) i]->endChangeGesture(); }
        }
        committed = capture(); userFlag = false; busyUntil = 0;
        return true;
    }

    juce::AudioProcessor& proc;
    std::vector<Step> undoStack, redoStack;
    std::vector<float> committed;
    bool userFlag = false, mouseBusy = false; juce::uint32 busyUntil = 0;
};
}
