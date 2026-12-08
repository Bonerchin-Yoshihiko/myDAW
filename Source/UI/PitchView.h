#pragma once

#include "Audio/PitchAnalysis.h"
#include "UI/Theme.h"
#include "UI/Touch.h"

/** A small piano roll under a waveform: the notes found in a sample as labelled blocks and the
    exact pitch as a line, on the same time axis as the waveform. */
class PitchView : public Component,
                  public SettableTooltipClient
{
public:
    PitchView();

    /** `whole` describes the whole track (its notes are drawn); nullptr clears the view. */
    void setAnalysis (std::shared_ptr<const PitchAnalysis::Track>, const PitchAnalysis::Summary* whole);
    void setMessage (const String&);              // shown when there is nothing to draw
    void setNoteColour (Colour);
    void setVisibleRange (Range<double> frames);
    void setSelection (Range<int>);
    void setPlayPosition (double frame);          // < 0 hides the playhead

    /** Clicks on the background, drags and the mouse wheel are passed on to this component (the
        waveform), so selecting and zooming work the same in both. */
    Component* mouseTarget = nullptr;

    /** Clicking a note block selects that note. */
    std::function<void (Range<int>)> onNoteClicked;

    void paint (Graphics&) override;
    void mouseMove (const MouseEvent&) override;
    void mouseExit (const MouseEvent&) override;
    void mouseDown (const MouseEvent&) override;
    void mouseDrag (const MouseEvent&) override;
    void mouseUp (const MouseEvent&) override;
    void mouseDoubleClick (const MouseEvent&) override;
    void mouseWheelMove (const MouseEvent&, const MouseWheelDetails&) override;

private:
    float noteToY (float note) const;
    float frameToX (double frame) const;
    double xToFrame (float x) const;
    int findNoteAt (Point<float>) const;
    void updateNoteRange();
    String describePosition (float x) const;

    std::shared_ptr<const PitchAnalysis::Track> track;
    std::vector<PitchAnalysis::Note> notes;
    PitchAnalysis::Key key;
    float lowNote = 48.0f, highNote = 72.0f;     // shown range (MIDI notes)
    Range<double> visible;
    Range<int> selection;
    double playPosition = -1.0;
    String message;
    Colour noteColour { Theme::accent };
    Point<float> mouse;
    bool mouseInside = false, forwardingDrag = false;
    bool fingerDown = false;   // a finger has no hover: the readout follows it while it touches the lane
};

//==============================================================================
/** A PitchView with a one-line description of the selection ("Note A4 +3 ct", "Melody C4 E4 G4",
    "Chord Am", "Key A minor ...") underneath. Analyses each sample it is given in the background
    and remembers the last few results (undo, switching between stems). */
class PitchPanel : public Component,
                   private Timer
{
public:
    PitchPanel();
    ~PitchPanel() override;

    void setSample (std::shared_ptr<const SampleData>, Colour);
    void setVisibleRange (Range<double> frames)       { view.setVisibleRange (frames); }
    void setSelection (Range<int>);
    void setPlayPosition (double frame)                { view.setPlayPosition (frame); }

    /** An inactive (hidden) panel doesn't analyse anything. */
    void setActive (bool);
    bool isActive() const noexcept                     { return active; }

    /** nullptr while the analysis is running. */
    std::shared_ptr<const PitchAnalysis::Track> getTrack() const noexcept { return track; }
    const PitchAnalysis::Summary* getSelectionSummary() const noexcept    { return track != nullptr ? &selected : nullptr; }

    PitchView& getView() noexcept                      { return view; }

    /** A control shown at the right end of the summary line. */
    void setExtraControl (Component*, int width);

    std::function<void()> onTrackChanged;              // an analysis arrived (or was cleared)
    std::function<void()> onSummaryChanged;            // the selection's description changed

    /** One line for the summary bar, and the details for its tooltip. */
    static String describe (const PitchAnalysis::Summary&, bool forSelection);
    static String describeDetails (const PitchAnalysis::Summary&);

    void resized() override;

    /** With a finger (no tooltips), tapping the summary line shows its details. */
    void mouseUp (const MouseEvent&) override;

    static constexpr int summaryHeight = Touch::isMobile() ? 32 : 26;

private:
    void timerCallback() override;
    void startAnalysis();
    void setTrack (std::shared_ptr<const PitchAnalysis::Track>);
    void updateSummary();

    struct CacheEntry
    {
        std::weak_ptr<const SampleData> sample;
        std::shared_ptr<const PitchAnalysis::Track> track;
    };

    std::vector<CacheEntry> cache;
    std::shared_ptr<const SampleData> sample;
    std::shared_ptr<const PitchAnalysis::Track> track;
    std::unique_ptr<PitchAnalysisJob> job;
    PitchAnalysis::Summary whole, selected;
    Range<int> selection;
    bool active = true;

    PitchView view;
    Label titleLabel { {}, "PITCH" }, summaryLabel;
    Component* extraControl = nullptr;
    int extraWidth = 0;
};
