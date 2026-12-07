#include "Audio/PitchAnalysis.h"

#include <juce_dsp/juce_dsp.h>

#include <numeric>

namespace PitchAnalysis
{
    namespace
    {
        constexpr float lowestFrequency = 30.0f;      // a little below B0
        constexpr float highestFrequency = 2500.0f;   // around D#7
        constexpr float clarityThreshold = 0.8f;      // frames more periodic than this have a pitch
        constexpr float relativeGate = 0.03f;         // frames 30 dB below the loudest one are ignored ...
        constexpr float absoluteGate = 3.0e-4f;       // ... and so is anything below -70 dBFS
        constexpr float silence = 1.0e-5f;

        // Krumhansl & Kessler's key profiles: how well each step of the scale fits a major / minor key
        constexpr float majorProfile[12] = { 6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f };
        constexpr float minorProfile[12] = { 6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f };

        constexpr int majorScale[7] = { 0, 2, 4, 5, 7, 9, 11 };
        constexpr int minorScale[7] = { 0, 2, 3, 5, 7, 8, 10 };   // natural minor

        struct ChordShape
        {
            const char* suffix;
            int steps[4];           // semitones above the root
            int letters[4];         // letter names above the root (for spelling: the 3rd of C is E, not Fb)
            int numSteps;
            float preference;
        };

        constexpr ChordShape chordShapes[] = {
            { "",     { 0, 4, 7 },     { 0, 2, 4 },    3, 0.03f },
            { "m",    { 0, 3, 7 },     { 0, 2, 4 },    3, 0.03f },
            { "7",    { 0, 4, 7, 10 }, { 0, 2, 4, 6 }, 4, 0.0f },
            { "maj7", { 0, 4, 7, 11 }, { 0, 2, 4, 6 }, 4, 0.0f },
            { "m7",   { 0, 3, 7, 10 }, { 0, 2, 4, 6 }, 4, 0.0f },
            { "dim",  { 0, 3, 6 },     { 0, 2, 4 },    3, 0.0f },
            { "aug",  { 0, 4, 8 },     { 0, 2, 4 },    3, 0.0f },
            { "sus4", { 0, 5, 7 },     { 0, 3, 4 },    3, 0.0f },
            { "sus2", { 0, 2, 7 },     { 0, 1, 4 },    3, 0.0f },
        };

        constexpr int numChordShapes = (int) (sizeof (chordShapes) / sizeof (chordShapes[0]));

        int pitchClassOf (int midiNote) noexcept     { return ((midiNote % 12) + 12) % 12; }

        // how keys and chords are usually written: Bb major, C# minor, Eb (chord) ...
        const char* const majorKeyRoots[] = { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
        const char* const minorKeyRoots[] = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "G#", "A", "Bb", "B" };
        const char* const chordRoots[]    = { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };

        /** The name of the note `semitones` / `letters` above a root, spelled from the root's letter
            (so the scale of F has Bb, not A#). */
        String spellNote (const String& rootName, int semitones, int letters)
        {
            static const String letterNames ("CDEFGAB");
            constexpr int naturalPitchClass[7] = { 0, 2, 4, 5, 7, 9, 11 };

            const auto rootLetter = letterNames.indexOfChar (rootName[0]);
            auto rootPitchClass = naturalPitchClass[rootLetter];

            for (int i = 1; i < rootName.length(); ++i)
                rootPitchClass += rootName[i] == '#' ? 1 : (rootName[i] == 'b' ? -1 : 0);

            const auto letter = (rootLetter + letters) % 7;
            const auto difference = pitchClassOf (rootPitchClass + semitones - naturalPitchClass[letter] + 6) - 6;   // -6..5
            String name = String::charToString (letterNames[letter]);

            for (int i = 0; i < std::abs (difference); ++i)
                name << (difference > 0 ? "#" : "b");

            return name;
        }

        /** Mono, low-passed and decimated to about 22 kHz: plenty for pitches up to 2.5 kHz and
            their first overtones, and 2-4 times less work than the original rate. */
        bool prepareSignal (const SampleData& data, Range<int> range, std::vector<float>& out, int& factor,
                            const ProgressFn& progress)
        {
            factor = jmax (1, (int) (data.sampleRate / 22050.0 + 0.01));
            const auto numChannels = data.buffer.getNumChannels();
            const auto length = range.getLength();

            IIRFilter filters[2];

            if (factor > 1)
                for (auto& f : filters)
                    f.setCoefficients (IIRCoefficients::makeLowPass (data.sampleRate, 0.4 * data.sampleRate / factor));

            out.clear();
            out.reserve ((size_t) (length / factor + 1));

            constexpr int chunkSize = 1 << 16;
            std::vector<float> chunk;

            for (int pos = 0; pos < length; pos += chunkSize)
            {
                const auto n = jmin (chunkSize, length - pos);
                chunk.assign ((size_t) n, 0.0f);

                for (int ch = 0; ch < numChannels; ++ch)
                    FloatVectorOperations::add (chunk.data(), data.buffer.getReadPointer (ch, range.getStart() + pos), n);

                if (numChannels > 1)
                    FloatVectorOperations::multiply (chunk.data(), 1.0f / (float) numChannels, n);

                if (factor > 1)
                    for (auto& f : filters)
                        f.processSamples (chunk.data(), n);

                for (int i = (factor - pos % factor) % factor; i < n; i += factor)
                    out.push_back (chunk[(size_t) i]);

                if (progress && ! progress (0.1f * (float) (pos + n) / (float) length))
                    return false;
            }

            return true;
        }

        /** The chord that the pitch-class profile (max 1) matches best, if any. */
        Chord matchChord (const std::array<float, 12>& profile, int bassPitchClass)
        {
            float norm = 0.0f;

            for (auto v : profile)
                norm += v * v;

            norm = std::sqrt (norm);
            Chord result;
            float bestRank = -1.0f;

            for (int root = 0; root < 12; ++root)
            {
                for (int type = 0; type < numChordShapes; ++type)
                {
                    const auto& shape = chordShapes[type];
                    float sum = 0.0f, weakest = 1.0f;

                    for (int i = 0; i < shape.numSteps; ++i)
                    {
                        const auto v = profile[(size_t) pitchClassOf (root + shape.steps[i])];
                        sum += v;
                        weakest = jmin (weakest, v);
                    }

                    const auto similarity = norm > 0.0f ? sum / (norm * std::sqrt ((float) shape.numSteps)) : 0.0f;

                    // all its notes must be there; plain triads and a root in the bass win close calls
                    const auto rank = similarity + shape.preference + (root == bassPitchClass ? 0.05f : 0.0f);

                    if (weakest >= 0.25f && similarity >= 0.8f && rank > bestRank)
                    {
                        bestRank = rank;
                        result = { root, type, similarity };
                    }
                }
            }

            return result;
        }

        float median (std::vector<float>& values)
        {
            const auto mid = values.begin() + (std::ptrdiff_t) (values.size() / 2);
            std::nth_element (values.begin(), mid, values.end());
            return *mid;
        }

        float correlation (const std::array<float, 12>& profile, const float* keyProfile, int root)
        {
            float meanA = 0.0f, meanB = 0.0f;

            for (int pc = 0; pc < 12; ++pc)
            {
                meanA += profile[(size_t) pc];
                meanB += keyProfile[pc];
            }

            meanA /= 12.0f;
            meanB /= 12.0f;
            float cov = 0.0f, varA = 0.0f, varB = 0.0f;

            for (int pc = 0; pc < 12; ++pc)
            {
                const auto a = profile[(size_t) pc] - meanA;
                const auto b = keyProfile[(pc - root + 12) % 12] - meanB;
                cov += a * b;
                varA += a * a;
                varB += b * b;
            }

            return varA > 0.0f && varB > 0.0f ? cov / std::sqrt (varA * varB) : 0.0f;
        }
    }

    //==============================================================================
    int Track::getNearestFrame (double samplePosition) const noexcept
    {
        return pitch.empty() ? 0 : jlimit (0, getNumFrames() - 1, roundToInt ((samplePosition - start) / hop));
    }

    bool Track::isAudible (int frame, float referenceLevel) const noexcept
    {
        return isPositiveAndBelow (frame, getNumFrames())
                && level[(size_t) frame] >= jmax (referenceLevel * relativeGate, absoluteGate);
    }

    bool Track::isPitched (int frame, float referenceLevel) const noexcept
    {
        return isAudible (frame, referenceLevel) && pitch[(size_t) frame] > 0.0f
                && clarity[(size_t) frame] >= clarityThreshold;
    }

    //==============================================================================
    std::shared_ptr<Track> analyse (const SampleData& data, Range<int> range, ProgressFn progress)
    {
        range = Range<int> (0, data.getLength()).getIntersectionWith (range);

        if (range.isEmpty())
            range = { 0, data.getLength() };

        auto track = std::make_shared<Track>();
        track->sampleRate = data.sampleRate;
        track->start = range.getStart();
        track->length = range.getLength();

        if (range.isEmpty() || data.buffer.getNumChannels() == 0)
            return track;

        std::vector<float> signal;
        int factor = 1;

        if (! prepareSignal (data, range, signal, factor, progress))
            return {};

        // ~90 ms windows every ~23 ms: two periods of the lowest note fit in a window
        const auto rate = data.sampleRate / factor;
        const auto window = jlimit (256, 4096, nextPowerOfTwo ((int) (rate * 0.08)));
        const auto hop = window / 4;
        const auto fftSize = window * 2;
        int order = 0;

        while ((1 << order) < fftSize)
            ++order;

        juce::dsp::FFT fft (order);

        const auto numFrames = (int) signal.size() / hop + 1;
        track->hop = hop * factor;
        track->pitch.assign ((size_t) numFrames, 0.0f);
        track->clarity.assign ((size_t) numFrames, 0.0f);
        track->level.assign ((size_t) numFrames, 0.0f);
        track->chroma.assign ((size_t) numFrames, {});
        track->bass.assign ((size_t) numFrames, 0.0f);

        const auto minLag = jmax (2, (int) std::floor (rate / highestFrequency));
        const auto maxLag = jmin (window / 2, (int) std::ceil (rate / lowestFrequency));
        const auto binHz = rate / fftSize;
        const auto firstBin = jmax (2, (int) (30.0 / binHz));
        const auto lastBin = jmin (fftSize / 2 - 2, (int) (4200.0 / binHz));

        std::vector<float> frame ((size_t) window), fftData ((size_t) fftSize * 2), nsdf ((size_t) maxLag + 2), hann ((size_t) fftSize);
        std::vector<int> maxima;
        struct Peak { float frequency, magnitude; };
        std::vector<Peak> peaks;

        for (int i = 0; i < fftSize; ++i)
            hann[(size_t) i] = 0.5f - 0.5f * std::cos (MathConstants<float>::twoPi * (float) i / (float) (fftSize - 1));

        const auto signalLength = (int) signal.size();
        auto sampleAt = [&signal, signalLength] (int i) { return isPositiveAndBelow (i, signalLength) ? signal[(size_t) i] : 0.0f; };

        for (int f = 0; f < numFrames; ++f)
        {
            if (progress && (f & 63) == 0 && ! progress (0.1f + 0.9f * (float) f / (float) numFrames))
                return {};

            const auto centre = f * hop;

            // ---- level
            double sum = 0.0;

            for (int i = 0; i < window; ++i)
            {
                frame[(size_t) i] = sampleAt (centre - window / 2 + i);
                sum += frame[(size_t) i];
            }

            const auto mean = (float) (sum / window);
            double energy = 0.0;

            for (auto& x : frame)
            {
                x -= mean;
                energy += (double) x * x;
            }

            const auto rms = (float) std::sqrt (energy / window);
            track->level[(size_t) f] = rms;
            track->peakLevel = jmax (track->peakLevel, rms);

            if (rms < silence)
                continue;

            // ---- pitch: McLeod's normalised square difference function, with the autocorrelation done by FFT
            std::fill (fftData.begin(), fftData.end(), 0.0f);
            std::copy (frame.begin(), frame.end(), fftData.begin());
            fft.performRealOnlyForwardTransform (fftData.data());

            for (int k = 0; k < fftSize; ++k)
            {
                const auto re = fftData[(size_t) (2 * k)], im = fftData[(size_t) (2 * k + 1)];
                fftData[(size_t) (2 * k)] = re * re + im * im;
                fftData[(size_t) (2 * k + 1)] = 0.0f;
            }

            fft.performRealOnlyInverseTransform (fftData.data());   // fftData[lag] = autocorrelation

            auto m = 2.0 * energy;
            nsdf[0] = 1.0f;

            for (int lag = 1; lag <= maxLag + 1; ++lag)
            {
                const auto a = frame[(size_t) (lag - 1)], b = frame[(size_t) (window - lag)];
                m -= (double) a * a + (double) b * b;
                nsdf[(size_t) lag] = m > 1.0e-12 ? (float) (2.0 * fftData[(size_t) lag] / m) : 0.0f;
            }

            // the highest point of every positive lobe after the one around lag 0 ...
            maxima.clear();
            int lag = 1;

            while (lag <= maxLag && nsdf[(size_t) lag] > 0.0f)
                ++lag;

            while (lag <= maxLag)
            {
                while (lag <= maxLag && nsdf[(size_t) lag] <= 0.0f)
                    ++lag;

                if (lag > maxLag)
                    break;

                auto peak = lag;

                while (lag <= maxLag && nsdf[(size_t) lag] > 0.0f)
                {
                    if (nsdf[(size_t) lag] > nsdf[(size_t) peak])
                        peak = lag;

                    ++lag;
                }

                if (peak >= minLag && peak < maxLag)
                    maxima.push_back (peak);
            }

            // ... and the first one that is nearly as high as the highest is the period (avoids octave errors)
            auto highest = 0.0f;

            for (auto p : maxima)
                highest = jmax (highest, nsdf[(size_t) p]);

            for (auto p : maxima)
            {
                if (nsdf[(size_t) p] < 0.9f * highest)
                    continue;

                const auto a = nsdf[(size_t) (p - 1)], b = nsdf[(size_t) p], c = nsdf[(size_t) (p + 1)];
                const auto denom = a - 2.0f * b + c;
                const auto delta = std::abs (denom) > 1.0e-9f ? jlimit (-0.5f, 0.5f, 0.5f * (a - c) / denom) : 0.0f;
                const auto hz = (float) (rate / (p + delta));

                if (hz >= lowestFrequency && hz <= highestFrequency)
                {
                    track->pitch[(size_t) f] = frequencyToNote (hz);
                    track->clarity[(size_t) f] = jlimit (0.0f, 1.0f, b - 0.25f * (a - c) * delta);
                }

                break;
            }

            // ---- pitch classes from the spectral peaks (works for chords too). A window twice as long
            //      gives the frequency resolution needed to tell neighbouring notes apart.
            for (int i = 0; i < fftSize; ++i)
                fftData[(size_t) i] = sampleAt (centre - window + i) * hann[(size_t) i];

            std::fill (fftData.begin() + fftSize, fftData.end(), 0.0f);
            fft.performFrequencyOnlyForwardTransform (fftData.data(), true);

            auto maxMagnitude = 0.0f;

            for (int k = firstBin; k <= lastBin; ++k)
                maxMagnitude = jmax (maxMagnitude, fftData[(size_t) k]);

            if (maxMagnitude <= 0.0f)
                continue;

            peaks.clear();

            for (int k = firstBin; k <= lastBin; ++k)
            {
                const auto mag = fftData[(size_t) k];

                if (mag < maxMagnitude * 0.01f || mag <= fftData[(size_t) (k - 1)] || mag < fftData[(size_t) (k + 1)])
                    continue;

                const auto la = std::log (fftData[(size_t) (k - 1)] + 1.0e-12f), lb = std::log (mag + 1.0e-12f),
                           lc = std::log (fftData[(size_t) (k + 1)] + 1.0e-12f);
                const auto denom = la - 2.0f * lb + lc;
                const auto delta = denom < 0.0f ? jlimit (-0.5f, 0.5f, 0.5f * (la - lc) / denom) : 0.0f;
                peaks.push_back ({ (float) ((k + delta) * binHz), mag });
            }

            // the lowest clear peak is the bass note (tells Dsus4 from Gsus2, C6 from Am7 ...)
            float strongestPeak = 0.0f;

            for (auto& p : peaks)
                strongestPeak = jmax (strongestPeak, p.magnitude);

            for (auto& p : peaks)
            {
                if (p.frequency >= 50.0f && p.magnitude >= 0.3f * strongestPeak)
                {
                    track->bass[(size_t) f] = frequencyToNote (p.frequency);
                    break;
                }
            }

            // Count the notes, not their overtones: a peak at a whole multiple of a strong lower peak is
            // probably an overtone (the 3rd and 5th overtones would otherwise look like the 5th and the major
            // 3rd of every note, which hides whether a key is major or minor).
            auto& chroma = track->chroma[(size_t) f];

            for (auto& p : peaks)
            {
                auto weight = p.magnitude;

                for (auto& q : peaks)
                {
                    if (q.frequency > p.frequency * 0.55f)
                        break;

                    const auto ratio = p.frequency / q.frequency;
                    const auto multiple = roundToInt (ratio);

                    // overtones get weaker the higher they are: a peak much stronger than that is a note of its own
                    if (multiple <= 8 && p.magnitude <= q.magnitude * jmin (1.0f, 2.0f / (float) multiple)
                         && std::abs (1200.0f * std::log2 (ratio / (float) multiple)) < 35.0f)
                    {
                        weight *= 0.1f;
                        break;
                    }
                }

                if (p.frequency < 50.0f)
                    continue;   // too low to tell the note reliably, but still used to spot overtones above

                const auto note = frequencyToNote (p.frequency);
                const auto nearest = roundToInt (note);
                const auto closeness = std::cos (MathConstants<float>::pi * (note - (float) nearest));
                chroma[(size_t) pitchClassOf (nearest)] += weight * closeness * closeness;
            }
        }

        if (progress)
            progress (1.0f);

        return track;
    }

    //==============================================================================
    Summary summarise (const Track& track, Range<int> range)
    {
        Summary s;
        const Range<int> analysed (track.start, track.start + track.length);
        range = range.isEmpty() ? analysed : analysed.getIntersectionWith (range);
        const auto numFrames = track.getNumFrames();

        if (numFrames == 0 || range.isEmpty())
            return s;

        s.seconds = range.getLength() / track.sampleRate;

        // the frames whose centre lies inside the range (at least the nearest one)
        auto first = jlimit (0, numFrames, (int) std::ceil ((range.getStart() - track.start) / (double) track.hop));
        auto end = jlimit (0, numFrames, (int) std::ceil ((range.getEnd() - track.start) / (double) track.hop));

        if (end <= first)
        {
            first = track.getNearestFrame ((range.getStart() + range.getEnd()) * 0.5);
            end = first + 1;
        }

        const auto n = end - first;
        auto frameLevel = [&track, first] (int i) { return track.level[(size_t) (first + i)]; };
        auto framePitch = [&track, first] (int i) { return track.pitch[(size_t) (first + i)]; };

        float reference = 0.0f;

        for (int i = 0; i < n; ++i)
            reference = jmax (reference, frameLevel (i));

        std::vector<char> pitched ((size_t) n, 0), audible ((size_t) n, 0);
        int numPitched = 0, numAudible = 0;

        for (int i = 0; i < n; ++i)
        {
            audible[(size_t) i] = track.isAudible (first + i, reference) ? 1 : 0;
            pitched[(size_t) i] = track.isPitched (first + i, reference) ? 1 : 0;
            numAudible += audible[(size_t) i];
            numPitched += pitched[(size_t) i];
        }

        s.pitchedFraction = numAudible > 0 ? (float) numPitched / (float) numAudible : 0.0f;

        // a median over the neighbouring frames removes single-frame octave jumps
        std::vector<float> smooth ((size_t) n, 0.0f), values;

        for (int i = 0; i < n; ++i)
        {
            if (! pitched[(size_t) i])
                continue;

            values.clear();

            for (int j = jmax (0, i - 2); j <= jmin (n - 1, i + 2); ++j)
                if (pitched[(size_t) j])
                    values.push_back (framePitch (j));

            smooth[(size_t) i] = median (values);
        }

        // ---- notes: runs of frames that stay near one note
        const auto hopSeconds = track.getHopSeconds();
        const auto maxGap = jmax (1, roundToInt (0.05 / hopSeconds));       // short dropouts inside a note
        const auto minLength = jmax (2, roundToInt (0.06 / hopSeconds));    // shorter blips are not notes

        struct Run { int first, last, note; };
        std::vector<Run> runs;

        for (int i = 0; i < n; ++i)
        {
            if (! pitched[(size_t) i])
                continue;

            const auto p = smooth[(size_t) i];

            if (! runs.empty() && i - runs.back().last <= maxGap + 1 && std::abs (p - (float) runs.back().note) < 0.75f)
                runs.back().last = i;
            else
                runs.push_back ({ i, i, roundToInt (p) });
        }

        runs.erase (std::remove_if (runs.begin(), runs.end(), [minLength] (const Run& r) { return r.last - r.first + 1 < minLength; }),
                    runs.end());

        std::vector<Run> merged;

        for (auto& r : runs)
        {
            if (! merged.empty() && merged.back().note == r.note && r.first - merged.back().last <= maxGap + minLength)
                merged.back().last = r.last;
            else
                merged.push_back (r);
        }

        int notesLength = 0;

        for (auto& r : merged)
        {
            Note note;
            note.midiNote = r.note;
            double cents = 0.0, level = 0.0;
            int count = 0;

            for (int i = r.first; i <= r.last; ++i)
            {
                if (pitched[(size_t) i])
                {
                    cents += jlimit (-50.0, 50.0, (smooth[(size_t) i] - r.note) * 100.0);
                    level += frameLevel (i);
                    ++count;
                }
            }

            note.cents = count > 0 ? (float) (cents / count) : 0.0f;
            note.level = count > 0 ? (float) (level / count) : 0.0f;
            const auto from = track.getFramePosition (first + r.first) - track.hop * 0.5;
            const auto to = track.getFramePosition (first + r.last) + track.hop * 0.5;
            note.samples = Range<int> (roundToInt (from), roundToInt (to)).getIntersectionWith (range);
            notesLength += r.last - r.first + 1;
            s.notes.push_back (note);
        }

        // ---- the main note: the one that sounds longest and loudest
        std::map<int, double> weightPerNote;

        for (int i = 0; i < n; ++i)
            if (pitched[(size_t) i])
                weightPerNote[roundToInt (smooth[(size_t) i])] += frameLevel (i);

        if (numPitched >= jmin (2, n) && s.pitchedFraction >= 0.25f && ! weightPerNote.empty())
        {
            const auto best = std::max_element (weightPerNote.begin(), weightPerNote.end(),
                                                [] (const auto& a, const auto& b) { return a.second < b.second; });
            s.hasPitch = true;
            s.midiNote = best->first;

            double deviation = 0.0, weight = 0.0;

            for (int i = 0; i < n; ++i)
            {
                const auto d = framePitch (i) - (float) s.midiNote;

                if (pitched[(size_t) i] && std::abs (d) < 0.5f)
                {
                    deviation += d * frameLevel (i);
                    weight += frameLevel (i);
                }
            }

            s.cents = weight > 0.0 ? (float) (100.0 * deviation / weight) : 0.0f;
            s.frequency = noteToFrequency ((float) s.midiNote + s.cents * 0.01f);
        }

        // a melody: more than one note, without the main one taking (nearly) all the time
        std::map<int, int> lengthPerNote, lengthPerPitchClass;

        for (size_t i = 0; i < s.notes.size(); ++i)
        {
            const auto length = merged[i].last - merged[i].first + 1;
            lengthPerNote[s.notes[i].midiNote] += length;
            lengthPerPitchClass[pitchClassOf (s.notes[i].midiNote)] += length;
        }

        std::set<int> distinctPitchClasses;

        for (auto& [pc, length] : lengthPerPitchClass)
            if (length >= 0.05 * notesLength)
                distinctPitchClasses.insert (pc);

        const auto mainLength = s.hasPitch && lengthPerNote.count (s.midiNote) > 0 ? lengthPerNote[s.midiNote] : 0;
        s.isMelody = s.hasPitch && lengthPerNote.size() >= 2 && mainLength < 0.8 * notesLength;

        // ---- which pitch classes are used, from the spectrum (which also sees chords). The pitch track
        //      is not used here: for chords it finds a "virtual" pitch (usually the root), not the notes.
        std::array<double, 12> spectral {};
        double polyphony = 0.0;
        int polyphonyFrames = 0;

        for (int i = 0; i < n; ++i)
        {
            if (! audible[(size_t) i])
                continue;

            const auto& chroma = track.chroma[(size_t) (first + i)];
            const auto loudest = *std::max_element (chroma.begin(), chroma.end());

            for (size_t pc = 0; pc < 12; ++pc)
                spectral[pc] += chroma[pc];

            if (loudest > 0.0f)
            {
                polyphony += (double) std::count_if (chroma.begin(), chroma.end(), [loudest] (float v) { return v >= 0.15f * loudest; });
                ++polyphonyFrames;
            }
        }

        s.polyphony = polyphonyFrames > 0 ? (float) (polyphony / polyphonyFrames) : 0.0f;

        // ---- several notes at once (chords, a mix): the pitch found above is then a "virtual" one or
        //      jumps between instruments; the lowest note is the useful one
        if (s.isChordal())
        {
            s.isMelody = false;
            std::map<int, double> weightPerBassNote;
            double audibleWeight = 0.0;

            for (int i = 0; i < n; ++i)
            {
                if (! audible[(size_t) i])
                    continue;

                audibleWeight += frameLevel (i);

                if (track.bass[(size_t) (first + i)] > 0.0f)
                    weightPerBassNote[roundToInt (track.bass[(size_t) (first + i)])] += frameLevel (i);
            }

            const auto best = std::max_element (weightPerBassNote.begin(), weightPerBassNote.end(),
                                                [] (const auto& a, const auto& b) { return a.second < b.second; });

            // a real bass note stays put for a while (in noise, the lowest peak is anywhere)
            s.hasPitch = false;

            if (best != weightPerBassNote.end() && best->second >= 0.3 * audibleWeight)
            {
                double deviation = 0.0, weight = 0.0;

                for (int i = 0; i < n; ++i)
                {
                    const auto d = track.bass[(size_t) (first + i)] - (float) best->first;

                    if (audible[(size_t) i] && std::abs (d) < 0.5f)
                    {
                        deviation += d * frameLevel (i);
                        weight += frameLevel (i);
                    }
                }

                s.hasPitch = true;
                s.midiNote = best->first;
                s.cents = weight > 0.0 ? (float) (100.0 * deviation / weight) : 0.0f;
                s.frequency = noteToFrequency ((float) s.midiNote + s.cents * 0.01f);
            }
        }
        const auto highest = *std::max_element (spectral.begin(), spectral.end());

        if (highest <= 0.0)
            return s;

        for (size_t pc = 0; pc < 12; ++pc)
            s.profile[pc] = (float) (spectral[pc] / highest);

        // ---- key: the major / minor key whose profile matches best
        std::vector<Key> keys;

        for (int root = 0; root < 12; ++root)
        {
            keys.push_back ({ root, false, correlation (s.profile, majorProfile, root) });
            keys.push_back ({ root, true, correlation (s.profile, minorProfile, root) });
        }

        std::sort (keys.begin(), keys.end(), [] (const Key& a, const Key& b) { return a.score > b.score; });
        s.key = keys[0];
        s.alternativeKey = keys[1];

        const auto strongPitchClasses = std::count_if (s.profile.begin(), s.profile.end(), [] (float v) { return v >= 0.3f; });
        const auto singleNote = s.hasPitch && ! s.isMelody && ! s.isChordal();
        s.keyIsReliable = s.key.score >= 0.4f
                           && (distinctPitchClasses.size() >= 3 || (! singleNote && s.seconds >= 2.0 && strongPitchClasses >= 4));

        // ---- chord: several notes at once, where most of the range is the same chord
        if (s.isChordal())
        {
            std::map<int, double> votes;   // root * 16 + type -> loudness
            double total = 0.0;
            std::array<float, 12> frameProfile {};

            for (int i = 0; i < n; ++i)
            {
                const auto& chroma = track.chroma[(size_t) (first + i)];
                const auto loudest = *std::max_element (chroma.begin(), chroma.end());

                if (! audible[(size_t) i] || loudest <= 0.0f)
                    continue;

                for (size_t pc = 0; pc < 12; ++pc)
                    frameProfile[pc] = chroma[pc] / loudest;

                const auto bassNote = track.bass[(size_t) (first + i)];
                const auto chord = matchChord (frameProfile, bassNote > 0.0f ? pitchClassOf (roundToInt (bassNote)) : -1);
                total += frameLevel (i);

                if (chord.isValid())
                    votes[chord.root * 16 + chord.type] += frameLevel (i);
            }

            const auto best = std::max_element (votes.begin(), votes.end(), [] (const auto& a, const auto& b) { return a.second < b.second; });

            if (best != votes.end() && best->second >= 0.6 * total)
                s.chord = { best->first / 16, best->first % 16, (float) (best->second / total) };

            // the note to play the chord from (e.g. a sampler's root note): its root, at or just below the bass
            if (s.chord.isValid() && s.hasPitch)
            {
                s.midiNote -= pitchClassOf (s.midiNote - s.chord.root);
                s.frequency = noteToFrequency ((float) s.midiNote + s.cents * 0.01f);
            }
        }

        return s;
    }

    std::optional<int> detectRootNote (const SampleData& data)
    {
        if (data.getLength() <= 0)
            return {};

        const auto track = analyse (data, { 0, jmin (data.getLength(), (int) (data.sampleRate * 30.0)) });

        if (track == nullptr)
            return {};

        const auto s = summarise (*track);
        return s.hasPitch ? std::optional<int> (s.midiNote) : std::nullopt;
    }

    //==============================================================================
    String getNoteName (int midiNote)
    {
        return MidiMessage::getMidiNoteName (jlimit (0, 127, midiNote), true, true, 4);
    }

    String getPitchClassName (int pitchClass, bool flats)
    {
        static const char* const sharpNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        static const char* const flatNames[]  = { "C", "Db", "D", "Eb", "E", "F", "Gb", "G", "Ab", "A", "Bb", "B" };
        const auto pc = pitchClassOf (pitchClass);
        return flats ? flatNames[pc] : sharpNames[pc];
    }

    String getKeyName (const Key& key)
    {
        if (! key.isValid())
            return "?";

        return String (key.minor ? minorKeyRoots[key.root] : majorKeyRoots[key.root]) + (key.minor ? " minor" : " major");
    }

    String getScaleNoteNames (const Key& key)
    {
        if (! key.isValid())
            return {};

        const String root (key.minor ? minorKeyRoots[key.root] : majorKeyRoots[key.root]);
        StringArray names;

        for (int i = 0; i < 7; ++i)
            names.add (spellNote (root, (key.minor ? minorScale : majorScale)[i], i));

        return names.joinIntoString (" ");
    }

    String getChordName (const Chord& chord)
    {
        if (! chord.isValid() || ! isPositiveAndBelow (chord.type, numChordShapes))
            return {};

        return String (chordRoots[chord.root]) + chordShapes[chord.type].suffix;
    }

    String getChordNoteNames (const Chord& chord)
    {
        if (! chord.isValid() || ! isPositiveAndBelow (chord.type, numChordShapes))
            return {};

        const auto& shape = chordShapes[chord.type];
        StringArray names;

        for (int i = 0; i < shape.numSteps; ++i)
            names.add (spellNote (chordRoots[chord.root], shape.steps[i], shape.letters[i]));

        return names.joinIntoString (" ");
    }

    bool isInScale (const Key& key, int pitchClass)
    {
        if (! key.isValid())
            return false;

        const auto step = pitchClassOf (pitchClass - key.root);
        const auto* scale = key.minor ? minorScale : majorScale;
        return std::find (scale, scale + 7, step) != scale + 7;
    }

    String formatCents (float cents)
    {
        const auto c = roundToInt (cents);
        return (c > 0 ? "+" : "") + String (c) + " ct";
    }

    float noteToFrequency (float midiNote)
    {
        return 440.0f * std::pow (2.0f, (midiNote - 69.0f) / 12.0f);
    }

    float frequencyToNote (float hz)
    {
        return hz > 0.0f ? 69.0f + 12.0f * std::log2 (hz / 440.0f) : 0.0f;
    }
}

//==============================================================================
PitchAnalysisJob::PitchAnalysisJob (std::shared_ptr<const SampleData> data)
    : Thread ("Pitch analysis"), input (std::move (data))
{
}

PitchAnalysisJob::~PitchAnalysisJob()
{
    stopThread (10000);
}

void PitchAnalysisJob::run()
{
    if (input != nullptr)
        result = PitchAnalysis::analyse (*input, {}, [this] (float p)
        {
            progress = p;
            return ! threadShouldExit();
        });

    finished = true;
}
