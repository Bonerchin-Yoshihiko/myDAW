#pragma once

#include "Audio/SampleData.h"

#include <optional>

/** Musical pitch analysis of samples: which note a sound plays, the melody it plays (as a
    sequence of notes) and the key / scale of a phrase or of a whole song.

    analyse() runs once per sample and keeps a few values for every ~23 ms of audio (a whole
    song takes a moment, so call it from a background thread, e.g. with PitchAnalysisJob).
    summarise() then describes any range of the sample instantly, so the result can follow
    the selection while the user drags. */
namespace PitchAnalysis
{
    /** The per-frame analysis of (a range of) a sample. */
    struct Track
    {
        double sampleRate = 44100.0;    // of the analysed sample
        int start = 0;                  // first analysed sample frame
        int length = 0;                 // number of analysed sample frames
        int hop = 1;                    // sample frames from one analysis frame to the next
        float peakLevel = 0.0f;         // highest frame level

        std::vector<float> pitch;       // fractional MIDI note (69 = A4 = 440 Hz), 0 = no pitch found
        std::vector<float> clarity;     // 0..1: how clearly periodic the sound is (1 = a pure tone)
        std::vector<float> level;       // RMS level
        std::vector<std::array<float, 12>> chroma;   // energy per pitch class C, C#, ... B (also for chords)
        std::vector<float> bass;        // the lowest clear note in the spectrum (fractional MIDI), 0 = none

        int getNumFrames() const noexcept                      { return (int) pitch.size(); }
        double getFramePosition (int frame) const noexcept     { return start + (double) frame * hop; }
        int getNearestFrame (double samplePosition) const noexcept;
        double getHopSeconds() const noexcept                  { return hop / sampleRate; }

        /** True when the frame has a clear pitch and is loud enough compared to `referenceLevel`. */
        bool isPitched (int frame, float referenceLevel) const noexcept;
        bool isAudible (int frame, float referenceLevel) const noexcept;
    };

    /** Called now and then with 0..1; return false to cancel. */
    using ProgressFn = std::function<bool (float progress)>;

    /** Analyses a range of the sample (an empty range = all of it). nullptr if cancelled. */
    std::shared_ptr<Track> analyse (const SampleData&, Range<int> range = {}, ProgressFn progress = {});

    struct Note
    {
        Range<int> samples;             // where it sounds (sample frames)
        int midiNote = 60;
        float cents = 0.0f;             // average deviation from the exact note, -50..50
        float level = 0.0f;
    };

    struct Key
    {
        int root = -1;                  // pitch class: 0 = C ... 11 = B, -1 = unknown
        bool minor = false;
        float score = 0.0f;             // correlation with the key's profile, -1..1

        bool isValid() const noexcept   { return root >= 0; }
        bool operator== (const Key& other) const noexcept { return root == other.root && minor == other.minor; }
        bool operator!= (const Key& other) const noexcept { return ! operator== (other); }
    };

    struct Chord
    {
        int root = -1;                  // pitch class, -1 = no chord
        int type = 0;                   // major, minor, 7, maj7, m7, dim, aug, sus4, sus2
        float score = 0.0f;             // how much of the range is this chord, 0..1

        bool isValid() const noexcept   { return root >= 0; }
    };

    /** Ranges where more different notes than this sound at once (on average) are chords or a mix ...
        unless it is so many that it is noise (every pitch class at once). */
    constexpr float chordalPolyphony = 2.0f, noisePolyphony = 8.0f;

    struct Summary
    {
        bool hasPitch = false;          // a clear main note was found
        int midiNote = 60;              // the main note: the one that sounds longest / loudest. For chords and
                                        // mixes: the chord's root (or else the bass note), in the bass's octave
        float cents = 0.0f;             // its tuning compared to A = 440 Hz
        float frequency = 0.0f;         // Hz
        float pitchedFraction = 0.0f;   // share of the audible part that has a clear pitch
        double seconds = 0.0;           // length of the summarised range
        bool isMelody = false;          // more than one note
        std::vector<Note> notes;        // the melody, in time order
        std::array<float, 12> profile {}; // how much each pitch class is used (max = 1)
        Key key, alternativeKey;        // best and second best guess
        bool keyIsReliable = false;     // enough different notes for a meaningful key
        float polyphony = 0.0f;         // how many different notes sound at once, on average (~1 = one voice)
        Chord chord;                    // set when the range is mostly one chord

        bool isChordal() const noexcept { return polyphony >= chordalPolyphony && polyphony < noisePolyphony; }
    };

    /** Describes a range (sample frames; empty = everything that was analysed). */
    Summary summarise (const Track&, Range<int> range = {});

    /** The main note of a sound, e.g. for a sampler channel's root note (looks at up to 30 s). */
    std::optional<int> detectRootNote (const SampleData&);

    //==============================================================================
    String getNoteName (int midiNote);                       // 61 -> "C#4" (middle C = C4, as in the piano roll)
    String getPitchClassName (int pitchClass, bool flats = false);
    String getKeyName (const Key&);                          // "A minor", "Bb major"
    String getScaleNoteNames (const Key&);                   // "A B C D E F G"
    String getChordName (const Chord&);                      // "Am", "G7", "Ebmaj7"
    String getChordNoteNames (const Chord&);                 // "A C E"
    bool isInScale (const Key&, int pitchClass);
    String formatCents (float cents);                        // "+12 ct"
    float noteToFrequency (float midiNote);
    float frequencyToNote (float hz);
}

//==============================================================================
/** Background job: analyses a whole sample. */
class PitchAnalysisJob : public Thread
{
public:
    explicit PitchAnalysisJob (std::shared_ptr<const SampleData>);
    ~PitchAnalysisJob() override;

    void run() override;

    const std::shared_ptr<const SampleData>& getInput() const noexcept  { return input; }
    float getProgress() const noexcept       { return progress.load(); }
    bool isFinished() const noexcept         { return finished.load(); }

    /** Valid once isFinished() returns true. */
    std::shared_ptr<const PitchAnalysis::Track> getResult() const noexcept { return result; }

private:
    const std::shared_ptr<const SampleData> input;
    std::shared_ptr<const PitchAnalysis::Track> result;
    std::atomic<float> progress { 0.0f };
    std::atomic<bool> finished { false };
};
