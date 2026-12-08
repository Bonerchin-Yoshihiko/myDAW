#include "UI/PitchView.h"

namespace
{
    bool isBlackKey (int midiNote)
    {
        const auto pc = ((midiNote % 12) + 12) % 12;
        return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }
}

//==============================================================================
PitchView::PitchView()
{
    setTooltip ("The notes found in the sound. Click a note to select it; drag to select, Ctrl+wheel to zoom (as on the waveform).");
    setViewportIgnoreDragFlag (true);   // dragging selects (also inside a scrollable window on phones)
}

void PitchView::setAnalysis (std::shared_ptr<const PitchAnalysis::Track> t, const PitchAnalysis::Summary* whole)
{
    track = std::move (t);
    notes = whole != nullptr ? whole->notes : std::vector<PitchAnalysis::Note>();
    key = whole != nullptr && whole->keyIsReliable ? whole->key : PitchAnalysis::Key();
    updateNoteRange();
    repaint();
}

void PitchView::setMessage (const String& m)
{
    if (message != m)
    {
        message = m;
        repaint();
    }
}

void PitchView::setNoteColour (Colour c)
{
    noteColour = c;
    repaint();
}

void PitchView::setVisibleRange (Range<double> r)
{
    visible = r;
    repaint();
}

void PitchView::setSelection (Range<int> r)
{
    selection = r;
    repaint();
}

void PitchView::setPlayPosition (double frame)
{
    if (std::abs (frame - playPosition) > 0.5)
    {
        playPosition = frame;
        repaint();
    }
}

void PitchView::updateNoteRange()
{
    std::vector<float> pitches;

    if (track != nullptr)
        for (int f = 0; f < track->getNumFrames(); ++f)
            if (track->isPitched (f, track->peakLevel))
                pitches.push_back (track->pitch[(size_t) f]);

    if (pitches.empty())
    {
        lowNote = 47.5f;   // C3 .. C5
        highNote = 72.5f;
        return;
    }

    // the range of the melody (ignoring rare outliers), with some room above and below
    std::sort (pitches.begin(), pitches.end());
    const auto middle = pitches[pitches.size() / 2];
    auto lo = pitches[(size_t) ((double) (pitches.size() - 1) * 0.02)];
    auto hi = pitches[(size_t) ((double) (pitches.size() - 1) * 0.98)];

    for (auto& n : notes)
    {
        lo = jmin (lo, (float) n.midiNote);
        hi = jmax (hi, (float) n.midiNote);
    }

    lo = std::floor (lo) - 2.0f;
    hi = std::ceil (hi) + 2.0f;

    if (hi - lo < 12.0f)
    {
        const auto centre = std::round ((lo + hi) * 0.5f);
        lo = centre - 6.0f;
        hi = centre + 6.0f;
    }

    if (hi - lo > 48.0f)
    {
        lo = std::round (middle) - 24.0f;
        hi = std::round (middle) + 24.0f;
    }

    lowNote = lo - 0.5f;
    highNote = hi + 0.5f;
}

float PitchView::noteToY (float note) const
{
    return (highNote - note) / jmax (1.0f, highNote - lowNote) * (float) getHeight();
}

float PitchView::frameToX (double frame) const
{
    return (float) ((frame - visible.getStart()) / jmax (1.0e-9, visible.getLength()) * getWidth());
}

double PitchView::xToFrame (float x) const
{
    return visible.getStart() + (double) x / jmax (1, getWidth()) * visible.getLength();
}

int PitchView::findNoteAt (Point<float> p) const
{
    for (int i = 0; i < (int) notes.size(); ++i)
    {
        const auto& n = notes[(size_t) i];
        const auto x1 = frameToX (n.samples.getStart()), x2 = jmax (x1 + 4.0f, frameToX (n.samples.getEnd()));

        if (p.x >= x1 && p.x < x2 && p.y >= noteToY ((float) n.midiNote + 0.5f) - 2.0f && p.y < noteToY ((float) n.midiNote - 0.5f) + 2.0f)
            return i;
    }

    return -1;
}

String PitchView::describePosition (float x) const
{
    if (track == nullptr || track->getNumFrames() == 0)
        return {};

    const auto frame = track->getNearestFrame (xToFrame (x));

    if (! track->isPitched (frame, track->peakLevel))
        return {};

    const auto pitch = track->pitch[(size_t) frame];
    const auto nearest = roundToInt (pitch);
    return PitchAnalysis::getNoteName (nearest) + "  " + PitchAnalysis::formatCents ((pitch - (float) nearest) * 100.0f)
           + "  " + String (PitchAnalysis::noteToFrequency (pitch), 1) + " Hz";
}

void PitchView::paint (Graphics& g)
{
    const auto w = (float) getWidth(), h = (float) getHeight();
    const auto rowHeight = h / jmax (1.0f, highNote - lowNote);
    const auto firstRow = (int) std::ceil (lowNote), lastRow = (int) std::floor (highNote);
    g.fillAll (Theme::panel);

    // piano-roll rows: black keys darker, the notes of the detected key tinted
    for (int n = firstRow; n <= lastRow; ++n)
    {
        const auto top = noteToY ((float) n + 0.5f), bottom = noteToY ((float) n - 0.5f);
        auto c = isBlackKey (n) ? Theme::background.interpolatedWith (Theme::panel, 0.4f) : Theme::panel;

        if (key.isValid() && PitchAnalysis::isInScale (key, n))
            c = c.interpolatedWith (Theme::accentWarm, (n % 12 + 12) % 12 == key.root ? 0.1f : 0.035f);

        g.setColour (c);
        g.fillRect (Rectangle<float> (0.0f, top, w, bottom - top));

        if ((n % 12 + 12) % 12 == 0)
        {
            g.setColour (Theme::barLine.withAlpha (0.7f));
            g.drawHorizontalLine (roundToInt (bottom), 0.0f, w);
        }
    }

    // selection
    if (! selection.isEmpty())
    {
        const auto x1 = frameToX (selection.getStart()), x2 = frameToX (selection.getEnd());
        g.setColour (Theme::accent.withAlpha (0.15f));
        g.fillRect (Rectangle<float> (x1, 0.0f, jmax (1.0f, x2 - x1), h));
        g.setColour (Theme::accent.withAlpha (0.8f));
        g.drawVerticalLine (roundToInt (x1), 0.0f, h);
        g.drawVerticalLine (roundToInt (x2), 0.0f, h);
    }

    // note blocks, with their names (allowed to be a little taller than a row, with a shadow to stay readable)
    const auto labelFont = Theme::font (jlimit (10.0f, 12.0f, rowHeight + 1.0f), true);

    for (auto& n : notes)
    {
        const auto x1 = frameToX (n.samples.getStart()), x2 = frameToX (n.samples.getEnd());

        if (x2 < 0.0f || x1 > w)
            continue;

        const auto r = Rectangle<float> (x1, noteToY ((float) n.midiNote + 0.5f), jmax (2.0f, x2 - x1), rowHeight)
                           .reduced (0.0f, rowHeight > 6.0f ? 0.5f : 0.0f);
        g.setColour (noteColour.withAlpha (0.5f));
        g.fillRoundedRectangle (r, 2.5f);
        g.setColour (noteColour.brighter (0.3f));
        g.drawRoundedRectangle (r, 2.5f, 1.0f);

        const auto name = PitchAnalysis::getNoteName (n.midiNote);

        if (rowHeight >= 5.0f && r.getWidth() >= GlyphArrangement::getStringWidth (labelFont, name) + 8.0f)
        {
            const auto textArea = Rectangle<float> (r.getX() + 4.0f, r.getCentreY() - 8.0f, r.getWidth() - 4.0f, 16.0f);
            g.setFont (labelFont);
            g.setColour (Colours::black.withAlpha (0.7f));
            g.drawText (name, textArea.translated (1.0f, 1.0f), Justification::centredLeft, false);
            g.setColour (Colours::white);
            g.drawText (name, textArea, Justification::centredLeft, false);
        }
    }

    // the exact pitch (a median over 5 frames hides single-frame octave jumps)
    if (track != nullptr && track->getNumFrames() > 0 && ! visible.isEmpty())
    {
        const auto reference = track->peakLevel;
        const auto numFrames = track->getNumFrames();
        float values[5];

        auto smoothPitch = [&] (int frame)
        {
            int count = 0;

            for (int f = jmax (0, frame - 2); f <= jmin (numFrames - 1, frame + 2); ++f)
                if (track->isPitched (f, reference))
                    values[count++] = track->pitch[(size_t) f];

            std::sort (values, values + count);
            return values[count / 2];
        };

        const auto framesPerPixel = visible.getLength() / track->hop / jmax (1.0f, w);
        g.setColour (Colours::white.withAlpha (0.85f));

        if (framesPerPixel <= 1.0)
        {
            Path line;
            bool drawing = false;
            float previous = 0.0f;
            const auto from = jmax (0, track->getNearestFrame (visible.getStart()) - 1);
            const auto to = jmin (numFrames - 1, track->getNearestFrame (visible.getEnd()) + 1);

            for (int f = from; f <= to; ++f)
            {
                if (! track->isPitched (f, reference))
                {
                    drawing = false;
                    continue;
                }

                const auto pitch = smoothPitch (f);
                const Point<float> p (frameToX (track->getFramePosition (f)), noteToY (pitch));

                // glides are drawn connected, jumps (a new note far away) are not
                if (drawing && std::abs (pitch - previous) < 2.5f)
                    line.lineTo (p);
                else
                    line.startNewSubPath (p);

                drawing = true;
                previous = pitch;
            }

            g.strokePath (line, PathStrokeType (1.6f, PathStrokeType::curved, PathStrokeType::rounded));
        }
        else
        {
            for (int x = 0; x < (int) w; ++x)
            {
                const auto f1 = track->getNearestFrame (xToFrame ((float) x));
                const auto f2 = track->getNearestFrame (xToFrame ((float) x + 1.0f));
                auto lo = 1000.0f, hi = -1000.0f;

                for (int f = f1; f <= f2; ++f)
                {
                    if (track->isPitched (f, reference))
                    {
                        const auto pitch = smoothPitch (f);
                        lo = jmin (lo, pitch);
                        hi = jmax (hi, pitch);
                    }
                }

                if (hi >= lo)
                    g.fillRect (Rectangle<float> ((float) x, noteToY (hi) - 0.8f, 1.0f, jmax (1.6f, noteToY (lo) - noteToY (hi) + 1.6f)));
            }
        }
    }

    // note names on the left (every row if there is room, otherwise the Cs)
    g.setFont (Theme::font (jlimit (8.5f, 10.5f, rowHeight), false));

    for (int n = firstRow; n <= lastRow; ++n)
    {
        if (rowHeight < 11.0f && (n % 12 + 12) % 12 != 0)
            continue;

        const auto label = PitchAnalysis::getNoteName (n);
        const auto r = Rectangle<float> (2.0f, noteToY ((float) n + 0.5f), 26.0f, rowHeight)
                           .withSizeKeepingCentre (26.0f, jmax (rowHeight, 11.0f));
        g.setColour (Theme::panel.withAlpha (0.75f));
        g.fillRect (r);
        g.setColour (isBlackKey (n) ? Theme::dimText.darker (0.2f) : Theme::dimText);
        g.drawText (label, r.withTrimmedLeft (2.0f), Justification::centredLeft, false);
    }

    if (notes.empty() && message.isNotEmpty())
    {
        g.setColour (Theme::dimText);
        g.setFont (Theme::font (13.0f));
        g.drawFittedText (message, getLocalBounds().reduced (40, 4), Justification::centred, 2);
    }

    if (playPosition >= 0.0)
    {
        g.setColour (Theme::playhead);
        const auto x = frameToX (playPosition);
        g.drawLine (x, 0.0f, x, h, 1.5f);
    }

    // what is under the mouse
    if (mouseInside)
    {
        const auto text = describePosition (mouse.x);

        if (text.isNotEmpty())
        {
            const auto font = Theme::font (11.5f);
            const auto textWidth = GlyphArrangement::getStringWidth (font, text) + 12.0f;
            const auto gap = fingerDown ? 28.0f : 12.0f;   // keep clear of the finger
            auto box = Rectangle<float> (mouse.x + gap, 3.0f, textWidth, 18.0f);

            if (box.getRight() > w - 2.0f)
                box.setX (mouse.x - gap - textWidth);

            g.setColour (Theme::background.withAlpha (0.9f));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (Theme::text);
            g.setFont (font);
            g.drawText (text, box, Justification::centred, false);
        }
    }

    g.setColour (Theme::outline);
    g.drawRect (getLocalBounds());
}

void PitchView::mouseMove (const MouseEvent& e)
{
    mouse = e.position;
    mouseInside = true;
    repaint();
}

void PitchView::mouseExit (const MouseEvent&)
{
    mouseInside = false;
    repaint();
}

void PitchView::mouseDown (const MouseEvent& e)
{
    forwardingDrag = false;

    if (Touch::isTouch (e))
    {
        fingerDown = true;
        mouseInside = true;
        mouse = e.position;
        repaint();
    }

    if (! e.mods.isShiftDown() && ! e.mods.isPopupMenu())
    {
        const auto index = findNoteAt (e.position);

        if (index >= 0)
        {
            if (onNoteClicked)
                onNoteClicked (notes[(size_t) index].samples);

            return;
        }
    }

    if (mouseTarget != nullptr)
    {
        forwardingDrag = true;
        mouseTarget->mouseDown (e.getEventRelativeTo (mouseTarget));
    }
}

void PitchView::mouseDrag (const MouseEvent& e)
{
    mouse = e.position;

    if (forwardingDrag && mouseTarget != nullptr)
        mouseTarget->mouseDrag (e.getEventRelativeTo (mouseTarget));

    repaint();
}

void PitchView::mouseUp (const MouseEvent& e)
{
    if (forwardingDrag && mouseTarget != nullptr)
        mouseTarget->mouseUp (e.getEventRelativeTo (mouseTarget));

    forwardingDrag = false;

    if (fingerDown)
    {
        fingerDown = false;
        mouseInside = false;
        repaint();
    }
}

void PitchView::mouseDoubleClick (const MouseEvent& e)
{
    if (mouseTarget != nullptr && findNoteAt (e.position) < 0)
        mouseTarget->mouseDoubleClick (e.getEventRelativeTo (mouseTarget));
}

void PitchView::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& wheel)
{
    if (mouseTarget != nullptr)
        mouseTarget->mouseWheelMove (e.getEventRelativeTo (mouseTarget), wheel);
}

//==============================================================================
PitchPanel::PitchPanel()
{
    titleLabel.setFont (Theme::font (12.0f, true));
    titleLabel.setColour (Label::textColourId, Theme::dimText);
    summaryLabel.setFont (Theme::font (12.5f));
    summaryLabel.setColour (Label::textColourId, Theme::text);
    summaryLabel.setMinimumHorizontalScale (0.8f);

    addAndMakeVisible (view);
    addAndMakeVisible (titleLabel);
    addAndMakeVisible (summaryLabel);
    summaryLabel.addMouseListener (this, false);
}

PitchPanel::~PitchPanel()
{
    summaryLabel.removeMouseListener (this);
    job.reset();
}

void PitchPanel::setSample (std::shared_ptr<const SampleData> s, Colour colour)
{
    view.setNoteColour (colour);

    if (s == sample)
    {
        startAnalysis();   // in case it was inactive before
        return;
    }

    sample = std::move (s);
    job.reset();
    stopTimer();

    cache.erase (std::remove_if (cache.begin(), cache.end(), [] (const CacheEntry& e) { return e.sample.expired(); }), cache.end());

    for (auto& entry : cache)
    {
        if (sample != nullptr && entry.sample.lock() == sample)
        {
            setTrack (entry.track);
            return;
        }
    }

    setTrack (nullptr);
    startAnalysis();
}

void PitchPanel::setActive (bool shouldBeActive)
{
    if (active == shouldBeActive)
        return;

    active = shouldBeActive;

    if (active)
    {
        startAnalysis();
    }
    else
    {
        job.reset();
        stopTimer();
    }
}

void PitchPanel::startAnalysis()
{
    if (! active || sample == nullptr || job != nullptr || track != nullptr)
        return;

    job = std::make_unique<PitchAnalysisJob> (sample);
    job->startThread (Thread::Priority::low);
    view.setMessage ("Analysing pitch...");
    summaryLabel.setText ("Analysing pitch...", dontSendNotification);
    startTimerHz (15);
}

void PitchPanel::timerCallback()
{
    if (job == nullptr)
    {
        stopTimer();
        return;
    }

    if (! job->isFinished())
    {
        const auto text = "Analysing pitch...  " + String (roundToInt (job->getProgress() * 100.0f)) + "%";
        view.setMessage (text);
        summaryLabel.setText (text, dontSendNotification);
        return;
    }

    const auto result = job->getResult();
    const auto input = job->getInput();
    job.reset();
    stopTimer();

    if (result == nullptr || input != sample)
        return;

    cache.push_back ({ input, result });

    if (cache.size() > 8)
        cache.erase (cache.begin());

    setTrack (result);
}

void PitchPanel::setTrack (std::shared_ptr<const PitchAnalysis::Track> t)
{
    track = std::move (t);
    whole = track != nullptr ? PitchAnalysis::summarise (*track) : PitchAnalysis::Summary();
    view.setAnalysis (track, track != nullptr ? &whole : nullptr);

    if (track == nullptr)
        view.setMessage ({});
    else if (whole.isChordal())
        view.setMessage ("Several notes at once (chords or a full mix): the chord or key is shown below.\n"
                         "Separate stems in the Sampler to see the melody of one instrument.");
    else
        view.setMessage ("No clear pitch (drums, noise ...)");

    updateSummary();

    if (onTrackChanged)
        onTrackChanged();
}

void PitchPanel::setSelection (Range<int> r)
{
    if (r == selection)
        return;

    selection = r;
    view.setSelection (r);
    updateSummary();
}

void PitchPanel::updateSummary()
{
    if (track == nullptr)
    {
        selected = {};

        if (job == nullptr)
            summaryLabel.setText ({}, dontSendNotification);

        summaryLabel.setTooltip ({});
    }
    else
    {
        selected = selection.isEmpty() ? whole : PitchAnalysis::summarise (*track, selection);
        summaryLabel.setText (describe (selected, ! selection.isEmpty()), dontSendNotification);
        summaryLabel.setTooltip (describeDetails (selected));
    }

    if (onSummaryChanged)
        onSummaryChanged();
}

void PitchPanel::setExtraControl (Component* c, int width)
{
    extraControl = c;
    extraWidth = width;

    if (c != nullptr)
        addAndMakeVisible (c);

    resized();
}

void PitchPanel::mouseUp (const MouseEvent& e)
{
    if (e.eventComponent != &summaryLabel || ! Touch::isTouch (e) || e.mouseWasDraggedSinceMouseDown()
         || track == nullptr || job != nullptr)
        return;

    const auto details = describeDetails (selected);

    if (details.isEmpty())
        return;

    // the tooltip's text, in a pop-up next to the summary line
    struct Details : public Component
    {
        explicit Details (const String& text)
        {
            AttributedString s;
            s.append (text, Theme::font (13.0f), Theme::text);
            s.setWordWrap (AttributedString::byWord);
            layout.createLayout (s, 300.0f);
            setSize (320, (int) std::ceil (layout.getHeight()) + 20);
        }

        void paint (Graphics& g) override { layout.draw (g, getLocalBounds().reduced (10).toFloat()); }

        TextLayout layout;
    };

    auto* top = getTopLevelComponent();
    CallOutBox::launchAsynchronously (std::make_unique<Details> (details),
                                      top->getLocalArea (&summaryLabel, summaryLabel.getLocalBounds()), top);
}

void PitchPanel::resized()
{
    auto r = getLocalBounds();
    auto bar = r.removeFromBottom (summaryHeight);
    view.setBounds (r);

    bar.removeFromTop (3);
    titleLabel.setBounds (bar.removeFromLeft (46));

    if (extraControl != nullptr)
    {
        extraControl->setBounds (bar.removeFromRight (extraWidth));
        bar.removeFromRight (8);
    }

    summaryLabel.setBounds (bar);
}

String PitchPanel::describe (const PitchAnalysis::Summary& s, bool forSelection)
{
    using namespace PitchAnalysis;
    StringArray parts;

    if (s.chord.isValid())
    {
        parts.add ("Chord " + getChordName (s.chord) + "  (" + getChordNoteNames (s.chord) + ")");
    }
    else if (s.isChordal())
    {
        parts.add ("Several notes at once" + (s.hasPitch ? ",  bass " + getNoteName (s.midiNote) : String()));
    }
    else if (s.hasPitch && s.isMelody)
    {
        StringArray names;

        for (size_t i = 0; i < s.notes.size() && i < 12; ++i)
            names.add (getNoteName (s.notes[i].midiNote));

        parts.add ("Melody  " + names.joinIntoString (" ") + (s.notes.size() > 12 ? " ..." : ""));
    }
    else if (s.hasPitch)
    {
        parts.add ("Note " + getNoteName (s.midiNote) + "  " + formatCents (s.cents) + "  (" + String (s.frequency, 1) + " Hz)");
    }
    else
    {
        parts.add ("No clear pitch");
    }

    if (s.keyIsReliable)
    {
        auto keyText = "Key " + getKeyName (s.key) + ":  " + getScaleNoteNames (s.key);

        if (s.key.score - s.alternativeKey.score < 0.05f)
            keyText << "   (or " << getKeyName (s.alternativeKey) << ")";

        parts.add (keyText);
    }

    return String (forSelection ? "Selection" : "Whole sound") + ":   " + parts.joinIntoString ("     |     ");
}

String PitchPanel::describeDetails (const PitchAnalysis::Summary& s)
{
    using namespace PitchAnalysis;
    StringArray lines;

    if (s.hasPitch)
        lines.add (String (s.isChordal() ? "Root / bass note: " : "Main note: ") + getNoteName (s.midiNote) + " "
                   + formatCents (s.cents) + " (" + String (s.frequency, 1) + " Hz)");
    else
        lines.add ("No clear main note");

    lines.add ("Clear pitch in " + String (roundToInt (s.pitchedFraction * 100.0f)) + "% of the sound, "
               + String (s.polyphony, 1) + " notes at once on average");

    if (! s.notes.empty())
    {
        StringArray names;

        for (size_t i = 0; i < s.notes.size() && i < 40; ++i)
            names.add (getNoteName (s.notes[i].midiNote));

        lines.add ("Notes (" + String ((int) s.notes.size()) + "): " + names.joinIntoString (" ") + (s.notes.size() > 40 ? " ..." : ""));
    }

    if (s.chord.isValid())
        lines.add ("Chord: " + getChordName (s.chord) + " (" + getChordNoteNames (s.chord) + ")");

    if (s.key.isValid())
        lines.add (String (s.keyIsReliable ? "Key: " : "Key (not enough notes to be sure): ") + getKeyName (s.key)
                   + " (" + getScaleNoteNames (s.key) + "), next best: " + getKeyName (s.alternativeKey));

    lines.add ("Tuning reference: A4 = 440 Hz");
    return lines.joinIntoString ("\n");
}
