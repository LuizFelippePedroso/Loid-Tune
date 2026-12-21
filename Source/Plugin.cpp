// Loid-Tune: ligacao entre o motor de audio e a DAW (JUCE).
#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine.h"

namespace {
struct Preset { const char* name; float transpose, speed, formant, synth, timbre, bright, humanize, consonant, vibrato; };
const Preset presets[] = {
    { "Classic Vocaloid",    0,  10,  1, .85f,  0,   .35f, .10f, .5f, .10f },
    { "Bright Anime Voice",  0,  15,  3, .75f,  0,   .70f, .20f, .6f, .35f },
    { "Synthetic Male",      0,  12, -1, .80f,  0,   .25f, .15f, .5f, .10f },
    { "Synthetic Female",    0,  12,  3, .80f,  0,   .40f, .15f, .5f, .15f },
    { "Deep Vocaloid",       0,  15, -4, .85f, -.2f, .20f, .10f, .5f, .10f },
    { "Robotic Vocal",       0,   0,  0, 1.0f,  .6f, .40f, 0,    .4f, 0    },
    { "Soft Vocaloid",       0,  40,  2, .60f, -.3f, .10f, .30f, .3f, .25f },
    { "Aggressive Vocaloid", 0,   3,  1, .90f,  0,   .90f, 0,    1.0f, .10f },
    { "J-Pop Vocal",         0,  20,  2, .75f,  0,   .55f, .20f, .7f, .30f },
    { "Hyper Digital",       0,   0,  5, 1.0f,  .3f, .80f, 0,    .6f, 0    },
};
const char* ids[] = { "transpose", "speed", "formant", "synth", "timbre", "bright", "humanize", "consonant", "vibrato" };

juce::AudioProcessorValueTreeState::ParameterLayout layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto knob = [&l](const char* id, const char* name, float lo, float hi, float def) {
        l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id, 1 }, name, lo, hi, def));
    };
    l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "key", 1 }, "Key",
          juce::StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0));
    l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "scale", 1 }, "Scale",
          juce::StringArray { "Chromatic", "Major", "Minor", "Minor Pentatonic" }, 1));
    knob("transpose", "Pitch (semitones)", -24, 24, 0);
    knob("speed", "Correction / Transition (ms)", 0, 200, 10);
    knob("formant", "Formant / Gender (semitones)", -12, 12, 1);
    knob("synth", "Synthetic Amount", 0, 1, .85f);
    knob("timbre", "Timbre (soft / hollow)", -1, 1, 0);
    knob("bright", "Brightness", 0, 1, .35f);
    knob("humanize", "Humanize", 0, 1, .1f);
    knob("consonant", "Consonant Clarity", 0, 1, .5f);
    knob("vibrato", "Vibrato", 0, 1, .1f);
    knob("mix", "Mix (dry / wet)", 0, 1, 1);
    knob("output", "Output (dB)", -24, 12, 0);
    return l;
}
}

class LoidTune : public juce::AudioProcessor {
public:
    LoidTune() : AudioProcessor(BusesProperties().withInput("In", juce::AudioChannelSet::stereo(), true)
                                                 .withOutput("Out", juce::AudioChannelSet::stereo(), true)),
                 state(*this, nullptr, "LoidTune", layout()) {}

    void prepareToPlay(double sampleRate, int) override { engine.prepare(sampleRate); setLatencySamples(engine.latency()); }
    void releaseResources() override {}
    void reset() override { engine.reset(); }
    bool isBusesLayoutSupported(const BusesLayout& b) const override {
        const auto out = b.getMainOutputChannelSet();
        return b.getMainInputChannelSet() == out
            && (out == juce::AudioChannelSet::mono() || out == juce::AudioChannelSet::stereo());
    }
    void processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) override {
        juce::ScopedNoDenormals noDenormals;
        auto get = [this](const char* id) { return state.getRawParameterValue(id)->load(); };
        engine.p = { (int)get("key"), (int)get("scale"), get("transpose"), get("speed"), get("formant"),
                     get("synth"), get("timbre"), get("bright"), get("humanize"), get("consonant"),
                     get("vibrato"), get("mix"), get("output") };
        const int channels = buffer.getNumChannels();
        for (int i = 0; i < buffer.getNumSamples(); ++i) {
            float mono = 0;
            for (int c = 0; c < channels; ++c) mono += buffer.getSample(c, i);
            const float out = engine.process(mono / (float)juce::jmax(1, channels));
            for (int c = 0; c < channels; ++c) buffer.setSample(c, i, out);
        }
        detHz = engine.detectedHz();
        outHz = engine.outputHz();
    }

    int getNumPrograms() override { return juce::numElementsInArray(presets); }
    int getCurrentProgram() override { return program; }
    const juce::String getProgramName(int i) override { return presets[i].name; }
    void changeProgramName(int, const juce::String&) override {}
    void setCurrentProgram(int i) override {
        if (i == program || i < 0 || i >= getNumPrograms()) return;
        applyPreset(i);
    }
    void applyPreset(int i) {
        program = i;
        const auto& s = presets[i];
        const float v[] = { s.transpose, s.speed, s.formant, s.synth, s.timbre, s.bright, s.humanize, s.consonant, s.vibrato };
        for (int k = 0; k < 9; ++k)
            if (auto* param = state.getParameter(ids[k]))
                param->setValueNotifyingHost(param->convertTo0to1(v[k]));
    }

    void getStateInformation(juce::MemoryBlock& data) override {
        auto tree = state.copyState();
        tree.setProperty("program", program, nullptr);
        if (auto xml = tree.createXml()) copyXmlToBinary(*xml, data);
    }
    void setStateInformation(const void* data, int size) override {
        if (auto xml = getXmlFromBinary(data, size))
            if (xml->hasTagName(state.state.getType())) {
                state.replaceState(juce::ValueTree::fromXml(*xml));
                program = state.state.getProperty("program", 0);
            }
    }

    const juce::String getName() const override { return "Loid-Tune"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    juce::AudioProcessorValueTreeState state;
    std::atomic<float> detHz { 0.0f }, outHz { 0.0f };
private:
    loid::Engine engine;
    int program = 0;
};

// ---------------- Interface ----------------
namespace ui {
const juce::Colour cyan(0xff19c8ff), amber(0xffe0a43a);

struct Look : juce::LookAndFeel_V4 {
    Look() {
        setColour(juce::ComboBox::backgroundColourId, juce::Colour(0xff0d1116));
        setColour(juce::ComboBox::textColourId, cyan);
        setColour(juce::ComboBox::outlineColourId, juce::Colour(0xff35414e));
        setColour(juce::ComboBox::arrowColourId, cyan);
        setColour(juce::PopupMenu::backgroundColourId, juce::Colour(0xff0d1116));
        setColour(juce::PopupMenu::textColourId, juce::Colours::white);
        setColour(juce::PopupMenu::highlightedBackgroundColourId, juce::Colour(0xff0f6a8f));
        setColour(juce::Slider::textBoxTextColourId, cyan);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    }
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider&) override {
        auto b = juce::Rectangle<float>((float)x, (float)y, (float)w, (float)h).reduced(5);
        const float r = juce::jmin(b.getWidth(), b.getHeight()) / 2;
        const auto c = b.getCentre();
        const float a = a0 + pos * (a1 - a0);
        juce::Path track, val;
        track.addCentredArc(c.x, c.y, r, r, 0, a0, a1, true);
        g.setColour(juce::Colour(0xff28323d));
        g.strokePath(track, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (pos > 0.002f) {
            val.addCentredArc(c.x, c.y, r, r, 0, a0, a, true);
            g.setColour(cyan.withAlpha(0.22f));
            g.strokePath(val, juce::PathStrokeType(10.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(cyan);
            g.strokePath(val, juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        const float k = r * 0.74f;
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff535d69), c.x - k * 0.5f, c.y - k * 0.6f,
                                               juce::Colour(0xff0e1217), c.x + k * 0.6f, c.y + k * 0.7f, true));
        g.fillEllipse(c.x - k, c.y - k, 2 * k, 2 * k);
        g.setColour(juce::Colours::black.withAlpha(0.6f));
        g.drawEllipse(c.x - k, c.y - k, 2 * k, 2 * k, 1.5f);
        juce::Path tip;
        tip.addTriangle(0, -k * 0.88f, -k * 0.13f, -k * 0.55f, k * 0.13f, -k * 0.55f);
        g.setColour(cyan);
        g.fillPath(tip, juce::AffineTransform::rotation(a).translated(c.x, c.y));
    }
};

struct Knob : juce::Component {
    Knob(juce::AudioProcessorValueTreeState& st, const char* id, const char* title) {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setRotaryParameters(juce::MathConstants<float>::pi * 1.2f, juce::MathConstants<float>::pi * 2.8f, true);
        s.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 90, 16);
        name.setText(title, juce::dontSendNotification);
        name.setJustificationType(juce::Justification::centred);
        name.setFont(juce::Font(juce::FontOptions(12.0f, juce::Font::bold)));
        name.setColour(juce::Label::textColourId, juce::Colour(0xffc9d2dc));
        addAndMakeVisible(s); addAndMakeVisible(name);
        att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(st, id, s);
    }
    void resized() override { auto b = getLocalBounds(); name.setBounds(b.removeFromBottom(16)); s.setBounds(b); }
    juce::Slider s; juce::Label name;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};
}

class Editor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    static constexpr int W = 1000, H = 620;
    explicit Editor(LoidTune& p)
        : AudioProcessorEditor(p), proc(p),
          speed(p.state, "speed", "RETUNE SPEED (ms)"), formant(p.state, "formant", "FORMANT"),
          bright(p.state, "bright", "BRIGHTNESS"), humanize(p.state, "humanize", "HUMANIZE"),
          vibrato(p.state, "vibrato", "VIBRATO"), timbre(p.state, "timbre", "TIMBRE"),
          synth(p.state, "synth", "SYNTHETIC AMOUNT"), consonant(p.state, "consonant", "CONSONANT CLARITY"),
          transpose(p.state, "transpose", "TRANSPOSE"), mix(p.state, "mix", "MIX"), output(p.state, "output", "OUTPUT (dB)") {
        setLookAndFeel(&look);
        for (auto* k : { &speed, &formant, &bright, &humanize, &vibrato, &timbre, &synth, &consonant, &transpose, &mix, &output })
            addAndMakeVisible(k);
        for (int i = 0; i < p.getNumPrograms(); ++i) preset.addItem(p.getProgramName(i), i + 1);
        preset.setSelectedId(p.getCurrentProgram() + 1, juce::dontSendNotification);
        preset.onChange = [this] { proc.applyPreset(preset.getSelectedId() - 1); };
        auto fill = [this](juce::ComboBox& box, const char* id) {
            if (auto* c = dynamic_cast<juce::AudioParameterChoice*>(proc.state.getParameter(id))) box.addItemList(c->choices, 1);
        };
        fill(keyBox, "key"); fill(scaleBox, "scale");
        for (auto* c : { &preset, &keyBox, &scaleBox }) addAndMakeVisible(c);
        keyAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.state, "key", keyBox);
        scaleAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.state, "scale", scaleBox);
        setSize(W, H);
        startTimerHz(30);
    }
    ~Editor() override { setLookAndFeel(nullptr); }

    void resized() override {
        preset.setBounds(18, 46, 150, 26); keyBox.setBounds(176, 46, 64, 26); scaleBox.setBounds(248, 46, 120, 26);
        transpose.setBounds(W - 244, 6, 76, 84); mix.setBounds(W - 164, 6, 76, 84); output.setBounds(W - 84, 6, 76, 84);
        speed.setBounds(34, 112, 160, 180); humanize.setBounds(W - 194, 112, 160, 180);
        formant.setBounds(20, 306, 98, 100); bright.setBounds(118, 306, 98, 100);
        vibrato.setBounds(W - 216, 306, 98, 100); timbre.setBounds(W - 118, 306, 98, 100);
        synth.setBounds(W / 2 - 112, 414, 104, 94); consonant.setBounds(W / 2 + 8, 414, 104, 94);
    }

    void paint(juce::Graphics& g) override {
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff252d37), 0, 0, juce::Colour(0xff0c1015), 0, (float)H, false));
        g.fillAll();
        g.setColour(juce::Colour(0xff090c10)); g.fillRect(0, 0, W, 94);
        g.setColour(ui::cyan.withAlpha(0.5f)); g.fillRect(0, 94, W, 1);
        auto t = juce::Rectangle<float>(W / 2 - 135.0f, 10, 270, 74);
        g.setColour(juce::Colour(0xff151b22)); g.fillRoundedRectangle(t, 10);
        g.setColour(juce::Colour(0xff35414e)); g.drawRoundedRectangle(t, 10, 1.5f);
        g.setColour(juce::Colours::white.withAlpha(0.92f));
        g.setFont(juce::Font(juce::FontOptions(34.0f, juce::Font::bold)));
        g.drawText("LOID-TUNE", t.withTrimmedBottom(26).toNearestInt(), juce::Justification::centred);
        g.setColour(ui::cyan);
        g.setFont(juce::Font(juce::FontOptions(14.0f, juce::Font::bold)));
        g.drawText("VOCAL TRANSFORMER", t.withTrimmedTop(46).toNearestInt(), juce::Justification::centred);
        g.setColour(juce::Colour(0xffa9b4c0));
        g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
        g.drawText("PRESET", 18, 28, 150, 16, juce::Justification::left);
        g.drawText("KEY", 176, 28, 64, 16, juce::Justification::left);
        g.drawText("SCALE", 248, 28, 120, 16, juce::Justification::left);
        for (int x : { 10, W - 226 }) {
            g.setColour(juce::Colour(0xff161c23)); g.fillRoundedRectangle((float)x, 104, 216, 392, 16);
            g.setColour(juce::Colour(0xff2b3541)); g.drawRoundedRectangle((float)x, 104, 216, 392, 16, 1.5f);
        }
        drawSphere(g);
        drawPiano(g);
    }

private:
    static float toMidi(float hz) { return 69 + 12 * std::log2(hz / 440.0f); }

    void timerCallback() override {
        const float d = proc.detHz.load(), o = proc.outHz.load();
        voiced = d > 0 && o > 0;
        if (voiced) {
            det = toMidi(d); tgt = toMidi(o);
            const float c = juce::jlimit(-50.0f, 50.0f, (det - tgt) * 100.0f);
            cents += (c - cents) * 0.35f;
        } else cents *= 0.8f;
        repaint(0, 95, W, H - 95);
    }

    void drawSphere(juce::Graphics& g) {
        const float cx = W / 2.0f, cy = 276, R = 138, rr = R - 15, sweep = 2.35f;
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff3b444f), cx, cy - R, juce::Colour(0xff0a0d11), cx, cy + R, false));
        g.fillEllipse(cx - R, cy - R, 2 * R, 2 * R);
        g.setColour(juce::Colour(0xff06080b)); g.fillEllipse(cx - R + 7, cy - R + 7, 2 * R - 14, 2 * R - 14);
        juce::Path tr; tr.addCentredArc(cx, cy, rr, rr, 0, -sweep, sweep, true);
        g.setColour(juce::Colour(0xff1d2731)); g.strokePath(tr, juce::PathStrokeType(10.0f));
        const float a = cents / 50.0f * sweep;
        if (voiced && std::abs(a) > 0.01f) {
            juce::Path v; v.addCentredArc(cx, cy, rr, rr, 0, juce::jmin(0.0f, a), juce::jmax(0.0f, a), true);
            const auto col = a < 0 ? ui::amber : ui::cyan;
            g.setColour(col.withAlpha(0.25f)); g.strokePath(v, juce::PathStrokeType(16.0f));
            g.setColour(col); g.strokePath(v, juce::PathStrokeType(8.0f));
        }
        for (int k = -5; k <= 5; ++k) {
            const float ang = k / 5.0f * sweep, s = std::sin(ang), c = -std::cos(ang), len = (k % 5 == 0) ? 14.0f : 8.0f;
            g.setColour(juce::Colour(0xff8a96a3));
            g.drawLine(cx + s * (rr + 8), cy + c * (rr + 8), cx + s * (rr + 8 + len * 0.7f), cy + c * (rr + 8 + len * 0.7f), 1.5f);
        }
        g.setColour(juce::Colour(0xffa9b4c0)); g.setFont(juce::Font(juce::FontOptions(11.0f, juce::Font::bold)));
        g.drawText("0", (int)cx - 15, (int)(cy - R - 14), 30, 14, juce::Justification::centred);
        g.drawText("-50", (int)(cx - 106), (int)(cy + 92), 30, 14, juce::Justification::centred);
        g.drawText("+50", (int)(cx + 76), (int)(cy + 92), 30, 14, juce::Justification::centred);
        const float ri = rr - 14;
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff4aa8d2), cx - ri * 0.3f, cy - ri * 0.4f,
                                               juce::Colour(0xff0a2234), cx + ri * 0.6f, cy + ri * 0.7f, true));
        g.fillEllipse(cx - ri, cy - ri, 2 * ri, 2 * ri);
        g.setColour(juce::Colour(0xff0a1620)); g.drawEllipse(cx - ri, cy - ri, 2 * ri, 2 * ri, 2.0f);
        g.setColour(juce::Colours::white);
        if (voiced) {
            const int m = juce::roundToInt(tgt);
            static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            g.setFont(juce::Font(juce::FontOptions(48.0f, juce::Font::bold)));
            g.drawText(juce::String(names[((m % 12) + 12) % 12]) + juce::String(m / 12 - 1),
                       (int)cx - 70, (int)cy - 40, 140, 56, juce::Justification::centred);
            g.setFont(juce::Font(juce::FontOptions(14.0f, juce::Font::bold)));
            g.setColour(juce::Colours::white.withAlpha(0.8f));
            g.drawText(juce::String(juce::roundToInt(cents)) + " cents", (int)cx - 70, (int)cy + 18, 140, 20, juce::Justification::centred);
        } else {
            g.setColour(juce::Colours::white.withAlpha(0.45f));
            g.setFont(juce::Font(juce::FontOptions(16.0f, juce::Font::bold)));
            g.drawText("CANTE...", (int)cx - 70, (int)cy - 12, 140, 24, juce::Justification::centred);
        }
    }

    void drawPiano(juce::Graphics& g) {
        const int first = 48, last = 95, whites = 28;
        const float x0 = 8, y0 = 514, kw = (W - 16.0f) / whites, hh = 96;
        auto fold = [&](int m) { while (m < first) m += 12; while (m > last) m -= 12; return m; };
        const int tm = voiced ? fold(juce::roundToInt(tgt)) : -1, dm = voiced ? fold(juce::roundToInt(det)) : -1;
        auto black = [](int m) { const int n = m % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; };
        int wi = 0;
        for (int m = first; m <= last; ++m) {
            if (black(m)) continue;
            juce::Rectangle<float> k(x0 + wi * kw, y0, kw - 1.5f, hh);
            g.setColour(m == tm ? ui::cyan : juce::Colour(0xffe6eaee)); g.fillRoundedRectangle(k, 3);
            if (m == dm && m != tm) { g.setColour(ui::amber); g.fillEllipse(k.getCentreX() - 4, k.getBottom() - 14, 8, 8); }
            ++wi;
        }
        wi = 0;
        for (int m = first; m <= last; ++m) {
            if (!black(m)) { ++wi; continue; }
            juce::Rectangle<float> k(x0 + wi * kw - kw * 0.3f, y0, kw * 0.6f, hh * 0.6f);
            g.setColour(m == tm ? ui::cyan.darker(0.3f) : juce::Colour(0xff11151a)); g.fillRoundedRectangle(k, 2.5f);
            if (m == dm && m != tm) { g.setColour(ui::amber); g.fillEllipse(k.getCentreX() - 3, k.getBottom() - 10, 6, 6); }
        }
    }

    ui::Look look;
    LoidTune& proc;
    ui::Knob speed, formant, bright, humanize, vibrato, timbre, synth, consonant, transpose, mix, output;
    juce::ComboBox preset, keyBox, scaleBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> keyAtt, scaleAtt;
    bool voiced = false;
    float det = 60, tgt = 60, cents = 0;
};

juce::AudioProcessorEditor* LoidTune::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LoidTune(); }
