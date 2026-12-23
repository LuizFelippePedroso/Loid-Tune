// Loid-Tune: ligacao entre o motor de audio e a DAW (JUCE) + interface.
#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine.h"

namespace {
// nome, transpose, retune, formant, synth, timbre, bright, humanize, consonant, vibrato  (tudo em unidades do painel)
// os 6 ultimos sao os controles novos; nos presets antigos ficam no valor neutro (som classico)
struct Preset { const char* name; float transpose, speed, formant, synth, timbre, bright, humanize, consonant, vibrato,
                flex = 0, keepvib = 0, glide = 0, tension = 0, breath = 0, vibrate = 5.5f; };
const Preset presets[] = {
    // CLASSIC
    { "Classic Vocaloid",   0, 15,  1,  85,   0,  35,  0,  50,  0 },
    { "Anime Idol",         0, 15,  4,  80, -30,  75,  5,  65, 35 },
    { "Digital Diva",       0,  8,  6, 100,  15,  65,  0,  60, 20 },
    { "Synthetic Boy",      0, 12, -3,  90,  30,  40,  0,  55, 10 },
    { "Androgynoid",        0, 10,  2, 100,  65,  30,  0,  45,  0 },
    // MODERN
    { "Crystal Voice",      0, 12,  2,  70, -55, 100,  0,  80, 15 },
    { "Soft Vocaloid",      0, 40,  3,  40, -70,   0, 20,  20, 30 },
    { "Hyper Vocaloid",     0,  0,  7, 100,  35,  90,  0,  60,  0 },
    { "Future Diva",        0,  5,  5,  95, -20, 100,  0,  70, 50 },
    { "Darkloid",           0, 15, -5,  90,  55,   0,  0,  35, 15 },
    // EXPERIMENTAL
    { "Robot Singer",       0,  0,  0, 100,  75,  40,  0,  40,  0 },
    { "Vocal Synth",        0,  0,  1, 100, 100,  60,  0,   0,  0 },
    { "Glitchloid",         0,  0,  9, 100, 100,  85,  0, 100,  0 },
    { "Retro Synth Vocal",  0,  5, -2, 100, 100,   0,  0,   0,  0 },
    { "Cyber Diva",         0,  3,  3, 100,  45, 100,  0,  85, 45 },
    // MALE
    { "Vocaloid Tenor",     0, 15, -1,  80,   0,  65,  5,  55, 20 },
    { "Vocaloid Baritone",  0, 18, -4,  80,  15,  30,  5,  50, 15 },
    { "Vocaloid Bass",      0, 22, -7,  80,   0,  10,  5,  45, 10 },
    { "Male Idol",          0, 15, -2,  65, -40,  55, 10,  60, 30 },
    { "Digital Prince",     0, 30, -2,  55, -35,  15, 20,  40, 40 },
    // NEW VOICES        tr spd  fm  syn  tim  bri  hum con  vib | flex keep glide ten  bre  vibHz
    { "Soft Breath Diva",   0, 20,  3,  70, -40,  30, 10,  45, 20,   0, 30,  60, -50, 25, 5.5f },
    { "Bright Idol",        0,  5,  4,  90, -10,  85,  0,  60, 30,   0,  0,  40,  40,  0, 6.0f },
    { "Deep Synth Male",    0, 10, -7,  90,  20,  15,  5,  45, 10,   0,  0,  80,  20,  0, 5.0f },
    { "Androgyne Glide",    0,  8,  1,  95,  40,  40,  0,  45, 15,   0,  0, 140,   0, 10, 5.5f },
    { "Natural Singer",     0, 35,  1,  55,   0,  30, 40,  70,  0,  35, 80,   0,   0,  0, 5.5f },
};
const char* presetIds[] = { "transpose", "speed", "formant", "synth", "timbre", "bright", "humanize", "consonant", "vibrato",
                            "flex", "keepvib", "glide", "tension", "breath", "vibrate" };

juce::AudioProcessorValueTreeState::ParameterLayout layout() {
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto knob = [&l](const char* id, const char* name, float lo, float hi, float def, int version = 1) {
        l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { id, version }, name,
              juce::NormalisableRange<float>(lo, hi, 1.0f), def,
              juce::AudioParameterFloatAttributes().withStringFromValueFunction(
                  [](float v, int) { return juce::String(juce::roundToInt(v)); })));
    };
    l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "key", 1 }, "Key",
          juce::StringArray { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" }, 0));
    l.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID { "scale", 1 }, "Scale",
          juce::StringArray { "CHROMATIC", "MAJOR", "MINOR", "MINOR PENT." }, 0));
    l.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID { "hold", 1 }, "Hold", false));
    knob("speed", "Retune", 0, 200, 15);
    knob("formant", "Formant", -12, 12, 0);
    knob("vibrato", "Vibrato", 0, 100, 0);
    knob("humanize", "Humanize", 0, 100, 0);
    knob("transpose", "Pitch (semitones)", -24, 24, 0);
    knob("synth", "Synthetic Amount", 0, 100, 85);
    knob("timbre", "Timbre", -100, 100, 0);
    knob("bright", "Brightness", 0, 100, 35);
    knob("consonant", "Consonant Clarity", 0, 100, 50);
    knob("mix", "Mix", 0, 100, 100);
    knob("expression", "Expression", 0, 100, 70);
    knob("output", "Output (dB)", -24, 12, 0);
    // controles novos (versao 2); em 0 o som fica como antes
    knob("flex", "Flex Tune", 0, 100, 0, 2);
    knob("keepvib", "Keep Natural Vibrato", 0, 100, 0, 2);
    knob("glide", "Portamento (ms)", 0, 300, 0, 2);
    knob("tension", "Tension", -100, 100, 0, 2);
    knob("breath", "Breathiness", 0, 100, 0, 2);
    l.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID { "vibrate", 2 }, "Vibrato Speed (Hz)",
          juce::NormalisableRange<float>(3.0f, 8.0f, 0.1f), 5.5f,
          juce::AudioParameterFloatAttributes().withStringFromValueFunction(
              [](float v, int) { return juce::String(v, 1); })));
    return l;
}
}

class LoidTune : public juce::AudioProcessor, private juce::AudioProcessorValueTreeState::Listener {
public:
    LoidTune() : AudioProcessor(BusesProperties().withInput("In", juce::AudioChannelSet::stereo(), true)
                                                 .withOutput("Out", juce::AudioChannelSet::stereo(), true)),
                 state(*this, nullptr, "LoidTune", layout()) {
        state.addParameterListener("key", this);
        state.addParameterListener("scale", this);
        updateMask();
    }
    ~LoidTune() override { state.removeParameterListener("key", this); state.removeParameterListener("scale", this); }

    void parameterChanged(const juce::String&, float) override { updateMask(); }
    void updateMask() { mask = loid::makeMask((int)get("key"), (int)get("scale")); }
    float get(const char* id) const { return state.getRawParameterValue(id)->load(); }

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
        auto& p = engine.p;
        p.key = (int)get("key"); p.scale = (int)get("scale"); p.mask = mask.load();
        p.speed = get("speed"); p.formant = get("formant"); p.vibrato = get("vibrato") / 100;
        p.humanize = get("humanize") / 100; p.transpose = get("transpose");
        p.synth = get("synth") / 100; p.timbre = get("timbre") / 100; p.bright = get("bright") / 100;
        p.expression = get("expression") / 100;
        p.consonant = get("consonant") / 100; p.mix = get("mix") / 100; p.outputDb = get("output");
        p.hold = get("hold") > 0.5f;
        p.flex = get("flex") / 100; p.keepVibrato = get("keepvib") / 100; p.glide = get("glide");
        p.tension = get("tension") / 100; p.breath = get("breath") / 100; p.vibRate = get("vibrate");
        const int channels = buffer.getNumChannels();
        float peakIn = 0, peakOut = 0;
        for (int i = 0; i < buffer.getNumSamples(); ++i) {
            float mono = 0;
            for (int c = 0; c < channels; ++c) mono += buffer.getSample(c, i);
            mono /= (float)juce::jmax(1, channels);
            const float out = engine.process(mono);
            peakIn = juce::jmax(peakIn, std::abs(mono)); peakOut = juce::jmax(peakOut, std::abs(out));
            for (int c = 0; c < channels; ++c) buffer.setSample(c, i, out);
        }
        detHz = engine.detectedHz(); outHz = engine.outputHz(); noteNow = engine.targetNote();
        levelOut = peakOut; levelIn = peakIn;
    }

    int getNumPrograms() override { return juce::numElementsInArray(presets); }
    int getCurrentProgram() override { return program; }
    const juce::String getProgramName(int i) override { return presets[i].name; }
    void changeProgramName(int, const juce::String&) override {}
    void setCurrentProgram(int i) override { if (i != program && i >= 0 && i < getNumPrograms()) applyPreset(i); }
    void applyPreset(int i) {
        program = i;
        const auto& s = presets[i];
        const float v[] = { s.transpose, s.speed, s.formant, s.synth, s.timbre, s.bright, s.humanize, s.consonant, s.vibrato,
                            s.flex, s.keepvib, s.glide, s.tension, s.breath, s.vibrate };
        for (int k = 0; k < 15; ++k)
            if (auto* param = state.getParameter(presetIds[k]))
                param->setValueNotifyingHost(param->convertTo0to1(v[k]));
    }

    void getStateInformation(juce::MemoryBlock& data) override {
        auto tree = state.copyState();
        tree.setProperty("program", program, nullptr);
        tree.setProperty("mask", mask.load(), nullptr);
        if (auto xml = tree.createXml()) copyXmlToBinary(*xml, data);
    }
    void setStateInformation(const void* data, int size) override {
        if (auto xml = getXmlFromBinary(data, size))
            if (xml->hasTagName(state.state.getType())) {
                state.replaceState(juce::ValueTree::fromXml(*xml));
                program = state.state.getProperty("program", 0);
                updateMask();
                if (state.state.hasProperty("mask")) mask = (int)state.state.getProperty("mask");
            }
    }

    const juce::String getName() const override { return "Loid-Tune"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0; }
    bool hasEditor() const override { return true; }
    juce::AudioProcessorEditor* createEditor() override;

    juce::AudioProcessorValueTreeState state;
    std::atomic<int> mask { 0xFFF };
    std::atomic<float> detHz { 0.0f }, outHz { 0.0f }, noteNow { -1.0f }, levelIn { 0.0f }, levelOut { 0.0f };
private:
    loid::Engine engine;
    int program = 0;
};

// ---------------- Interface (claro, estilo synth-pop; desenhada em 1344x756 e escalada) ----------------
namespace ui {
using juce::Colour;
const Colour turq(0xff38d6df), turqL(0xff5ce1e6), pink(0xfff28bb2), pinkL(0xfff7a8c4),
             ink(0xff3a444e), track(0xffd5dce2), pill(0xffe3e8ec), soft(0xff8c97a2);
constexpr float S = 1120.0f / 1344.0f;
inline juce::Font font(float px, bool bold = true) {
#if JUCE_WINDOWS
    const juce::String family = "Segoe UI";
#else
    const juce::String family = juce::Font::getDefaultSansSerifFontName();
#endif
    return juce::Font(juce::FontOptions(family, px * S, bold ? juce::Font::bold : juce::Font::plain));
}
inline float textWidth(const juce::Font& f, const juce::String& t) {
    juce::GlyphArrangement ga; ga.addLineOfText(f, t, 0, 0); return ga.getBoundingBox(0, -1, true).getWidth();
}

struct Look : juce::LookAndFeel_V4 {
    Look() {
        setColour(juce::ComboBox::textColourId, ink);
        setColour(juce::ComboBox::backgroundColourId, pill);
        setColour(juce::PopupMenu::backgroundColourId, Colour(0xfff7f9fb));
        setColour(juce::PopupMenu::textColourId, ink);
        setColour(juce::PopupMenu::headerTextColourId, turq.darker(0.4f));
        setColour(juce::PopupMenu::highlightedBackgroundColourId, turq);
        setColour(juce::PopupMenu::highlightedTextColourId, juce::Colours::white);
        setColour(juce::TextButton::textColourOffId, ink);
        setColour(juce::TextButton::textColourOnId, juce::Colours::white);
        setColour(juce::Slider::thumbColourId, turq);
        setColour(juce::Slider::trackColourId, turqL);
        setColour(juce::Slider::backgroundColourId, track);
        setColour(juce::Slider::textBoxTextColourId, ink);
        setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour(juce::Label::textColourId, ink);
        setColour(juce::Label::textWhenEditingColourId, ink);
        setColour(juce::TextEditor::highlightColourId, turq.withAlpha(0.35f));
        setColour(juce::TextEditor::highlightedTextColourId, ink);
        setColour(juce::CaretComponent::caretColourId, ink);
        setColour(juce::BubbleComponent::backgroundColourId, Colour(0xfff7f9fb));
        setColour(juce::BubbleComponent::outlineColourId, Colour(0xffcfd7de));
    }
    void drawRotarySlider(juce::Graphics& g, int x, int y, int w, int h, float pos, float a0, float a1, juce::Slider& s) override {
        const auto c = juce::Rectangle<float>((float)x, (float)y, (float)w, (float)h).getCentre();
        const float half = (float)juce::jmin(w, h) / 2, ringR = half * 0.875f, bodyR = half * 0.55f;
        const float a = a0 + pos * (a1 - a0);
        auto tick = [&](float ang, Colour col) {
            const float sn = std::sin(ang), cs = -std::cos(ang);
            g.setColour(col);
            g.drawLine(c.x + sn * (ringR + half * 0.08f), c.y + cs * (ringR + half * 0.08f),
                       c.x + sn * (ringR + half * 0.17f), c.y + cs * (ringR + half * 0.17f), half * 0.03f);
        };
        tick(a0, turq); tick((a0 + a1) / 2, Colour(0xffb9c3cc)); tick(a1, pink);
        juce::Path tr, val;
        tr.addCentredArc(c.x, c.y, ringR, ringR, 0, a0, a1, true);
        g.setColour(track);
        g.strokePath(tr, juce::PathStrokeType(half * 0.05f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (pos > 0.004f) {
            val.addCentredArc(c.x, c.y, ringR, ringR, 0, a0, a, true);
            g.setColour(turq.withAlpha(0.25f));
            g.strokePath(val, juce::PathStrokeType(half * 0.15f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(turq);
            g.strokePath(val, juce::PathStrokeType(half * 0.09f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        juce::Path body; body.addEllipse(c.x - bodyR, c.y - bodyR, 2 * bodyR, 2 * bodyR);
        juce::DropShadow(juce::Colours::black.withAlpha(0.28f), (int)(half * 0.2f), { 0, (int)(half * 0.07f) }).drawForPath(g, body);
        const float bz = bodyR + half * 0.07f;
        g.setGradientFill(juce::ColourGradient(Colour(0xfff8fafb), c.x - bz, c.y - bz, Colour(0xffa9b3bd), c.x + bz, c.y + bz, false));
        g.fillEllipse(c.x - bz, c.y - bz, 2 * bz, 2 * bz);
        g.setGradientFill(juce::ColourGradient(juce::Colours::white, c.x - bodyR * 0.3f, c.y - bodyR * 0.45f,
                                               Colour(0xffe2e8ec), c.x + bodyR * 0.6f, c.y + bodyR * 0.8f, true));
        g.fillEllipse(c.x - bodyR, c.y - bodyR, 2 * bodyR, 2 * bodyR);
        g.setColour(turq);
        if ((bool)s.getProperties()["tri"]) {
            juce::Path t; t.addTriangle(0, -bodyR * 0.92f, -bodyR * 0.14f, -bodyR * 0.62f, bodyR * 0.14f, -bodyR * 0.62f);
            g.fillPath(t, juce::AffineTransform::rotation(a).translated(c.x, c.y));
        } else {
            juce::Path l; l.startNewSubPath(0, -bodyR * 0.5f); l.lineTo(0, -bodyR * 0.9f);
            g.strokePath(l, juce::PathStrokeType(half * 0.07f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded),
                         juce::AffineTransform::rotation(a).translated(c.x, c.y));
        }
    }
    void drawComboBox(juce::Graphics& g, int w, int h, bool, int, int, int, int, juce::ComboBox&) override {
        const auto r = juce::Rectangle<float>(0, 0, (float)w, (float)h).reduced(0.5f);
        g.setColour(pill); g.fillRoundedRectangle(r, h * 0.32f);
        g.setColour(Colour(0xffcfd7de)); g.drawRoundedRectangle(r, h * 0.32f, 1.0f);
        juce::Path arrow; const float ax = w - h * 0.5f, ay = h * 0.5f, k = h * 0.14f;
        arrow.addTriangle(ax - k, ay - k * 0.6f, ax + k, ay - k * 0.6f, ax, ay + k);
        g.setColour(soft); g.fillPath(arrow);
    }
    juce::Font getComboBoxFont(juce::ComboBox&) override { return font(15); }
    void positionComboBoxText(juce::ComboBox& b, juce::Label& l) override {
        l.setBounds(6, 1, b.getWidth() - (int)(b.getHeight() * 0.9f), b.getHeight() - 2); l.setFont(getComboBoxFont(b));
        l.setJustificationType(juce::Justification::centredLeft);
    }
    void drawButtonBackground(juce::Graphics& g, juce::Button& b, const Colour&, bool, bool down) override {
        const auto r = b.getLocalBounds().toFloat().reduced(2.0f);
        const bool on = b.getToggleState();
        juce::Path p; p.addRoundedRectangle(r, r.getHeight() / 2);
        juce::DropShadow(juce::Colours::black.withAlpha(down ? 0.1f : 0.2f), 6, { 0, 2 }).drawForPath(g, p);
        g.setGradientFill(juce::ColourGradient(on ? turqL : juce::Colours::white, 0, r.getY(),
                                               on ? turq : Colour(0xffe6ebef), 0, r.getBottom(), false));
        g.fillPath(p);
        g.setColour(on ? turq.darker(0.1f) : Colour(0xffc9d2d9)); g.drawRoundedRectangle(r, r.getHeight() / 2, 1.2f);
    }
    juce::Font getTextButtonFont(juce::TextButton&, int) override { return font(15); }
};

struct Knob : juce::Slider {
    Knob(juce::AudioProcessorValueTreeState& st, const char* id, bool triangle) {
        setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        setRotaryParameters(juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        getProperties().set("tri", triangle);
        att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(st, id, *this);
        if (auto* p = st.getParameter(id)) setDoubleClickReturnValue(true, p->convertFrom0to1(p->getDefaultValue()));
    }
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
};

// painel da engrenagem: controles de timbre que nao aparecem na tela principal
struct Settings : juce::Component {
    Settings(LoidTune& p) {
        static const char* ids[] = { "expression", "synth", "timbre", "bright", "consonant", "transpose", "mix", "output",
                                     "flex", "keepvib", "glide", "vibrate", "tension", "breath" };
        static const char* names[] = { "EXPRESSION", "SYNTHETIC", "TIMBRE", "BRIGHTNESS", "CONSONANT", "PITCH (st)", "MIX", "OUTPUT (dB)",
                                       "FLEX TUNE", "NATURAL VIB.", "PORTAMENTO", "VIB. SPEED", "TENSION", "BREATH" };
        for (int i = 0; i < kRows; ++i) {
            auto& s = rows[i];
            s.slider.setSliderStyle(juce::Slider::LinearHorizontal);
            s.slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 44, 20);
            // cor definida no proprio slider: sem isso a caixa nasce com texto branco
            s.slider.setColour(juce::Slider::textBoxTextColourId, ink);
            s.slider.setColour(juce::Slider::textBoxBackgroundColourId, juce::Colours::white);
            s.slider.setColour(juce::Slider::textBoxOutlineColourId, Colour(0xffcfd7de));
            s.label.setText(names[i], juce::dontSendNotification);
            s.label.setFont(font(13));
            addAndMakeVisible(s.slider); addAndMakeVisible(s.label);
            s.att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(p.state, ids[i], s.slider);
        }
        setSize(360, 24 + kRows * 30);
    }
    void paint(juce::Graphics& g) override { g.fillAll(Colour(0xfff7f9fb)); }
    void resized() override {
        auto b = getLocalBounds().reduced(12);
        for (auto& r : rows) { auto row = b.removeFromTop(30); r.label.setBounds(row.removeFromLeft(108)); r.slider.setBounds(row); }
    }
    struct Row { juce::Slider slider; juce::Label label; std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att; };
    static constexpr int kRows = 14;
    Row rows[kRows];
};
}

class Editor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    static constexpr int W = 1120, H = 630;
    explicit Editor(LoidTune& p)
        : AudioProcessorEditor(p), proc(p), retune(p.state, "speed", true), formant(p.state, "formant", false),
          vibrato(p.state, "vibrato", false), humanize(p.state, "humanize", true) {
        setLookAndFeel(&look);
        for (auto* k : { &retune, &formant, &vibrato, &humanize }) addAndMakeVisible(k);
        static const char* groups[] = { "CLASSIC", "MODERN", "EXPERIMENTAL", "MALE", "NEW VOICES" };
        for (int i = 0; i < p.getNumPrograms(); ++i) {
            if (i % 5 == 0) presetBox.addSectionHeading(groups[i / 5]);       // 5 presets por categoria
            presetBox.addItem(p.getProgramName(i), i + 1);
        }
        presetBox.setSelectedId(p.getCurrentProgram() + 1, juce::dontSendNotification);
        presetBox.onChange = [this] { proc.applyPreset(presetBox.getSelectedId() - 1); };
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*>(p.state.getParameter("key"))) keyBox.addItemList(c->choices, 1);
        if (auto* c = dynamic_cast<juce::AudioParameterChoice*>(p.state.getParameter("scale"))) scaleBox.addItemList(c->choices, 1);
        holdBtn.setClickingTogglesState(true);
        for (auto* c : { (juce::Component*)&presetBox, (juce::Component*)&keyBox, (juce::Component*)&scaleBox, (juce::Component*)&holdBtn }) addAndMakeVisible(c);
        keyAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.state, "key", keyBox);
        scaleAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(p.state, "scale", scaleBox);
        holdAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(p.state, "hold", holdBtn);
        buildKeys();
        setSize(W, H);
        startTimerHz(30);
    }
    ~Editor() override { setLookAndFeel(nullptr); }

    void resized() override {
        retune.setBounds(R(78, 176, 160, 160)); formant.setBounds(R(164, 378, 160, 160));
        vibrato.setBounds(R(1106, 176, 160, 160)); humanize.setBounds(R(1019, 378, 160, 160));
        presetBox.setBounds(R(295, 47, 190, 25)); keyBox.setBounds(R(498, 47, 50, 25)); scaleBox.setBounds(R(566, 47, 114, 25));
        holdBtn.setBounds(R(636, 513, 72, 28));
        background = {};
    }

    void paint(juce::Graphics& g) override {
        if (!background.isValid()) {
            background = juce::Image(juce::Image::ARGB, W * 2, H * 2, true);
            juce::Graphics gb(background);
            gb.addTransform(juce::AffineTransform::scale(2 * ui::S));
            drawStatic(gb);
        }
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(background, 0, 0, W, H, 0, 0, W * 2, H * 2);
        g.addTransform(juce::AffineTransform::scale(ui::S));
        drawDynamic(g);
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const auto pt = e.position / ui::S;
        if (juce::Rectangle<float>(1278, 32, 38, 38).contains(pt)) {
            auto box = std::make_unique<ui::Settings>(proc);
            juce::CallOutBox::launchAsynchronously(std::move(box), getLocalArea(this, R(1278, 32, 38, 38)), this);
            return;
        }
        for (int pass = 0; pass < 2; ++pass)                        // teclas pretas ficam por cima
            for (auto& k : keys)
                if (k.black == (pass == 0) && k.r.contains(pt)) {
                    const int next = proc.mask.load() ^ (1 << (k.midi % 12));
                    if ((next & 0xFFF) != 0) proc.mask = next;      // clique liga/desliga a nota na escala
                    return;
                }
    }

private:
    static juce::Rectangle<int> R(float x, float y, float w, float h) {
        return { juce::roundToInt(x * ui::S), juce::roundToInt(y * ui::S), juce::roundToInt(w * ui::S), juce::roundToInt(h * ui::S) };
    }
    struct Key { int midi; bool black; juce::Rectangle<float> r; };

    void buildKeys() {                                              // F2 ... 36 teclas brancas
        const float x0 = 12, y0 = 640, kw = 1320.0f / 36, hh = 112;
        int wi = 0;
        for (int m = 41; wi < 36; ++m) {
            const int n = m % 12; const bool blk = n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
            if (blk) keys.push_back({ m, true, { x0 + wi * kw - kw * 0.3f, y0, kw * 0.6f, hh * 0.62f } });
            else { keys.push_back({ m, false, { x0 + wi * kw, y0, kw, hh } }); ++wi; }
        }
    }

    void timerCallback() override {
        if (shownProgram != proc.getCurrentProgram()) {                // troca feita pelas setas do FL
            shownProgram = proc.getCurrentProgram();
            presetBox.setSelectedId(shownProgram + 1, juce::dontSendNotification);
        }
        const float d = proc.detHz.load(), n = proc.noteNow.load();
        voiced = d > 0 && n > 0;
        if (voiced) {
            det = 69 + 12 * std::log2(d / 440.0f); tgt = n;
            const float outMidi = 69 + 12 * std::log2(proc.outHz.load() / 440.0f);
            const float c = juce::jlimit(-100.0f, 100.0f, (det - outMidi) * 100.0f);
            cents += (c - cents) * 0.3f;
            phase += 0.22f;
        } else cents *= 0.85f;
        lvlOut += (proc.levelOut.load() - lvlOut) * 0.3f;
        repaint();
    }

    // ----- parte fixa (desenhada uma vez) -----
    void drawStatic(juce::Graphics& g) {
        using namespace ui;
        g.setGradientFill(juce::ColourGradient(Colour(0xfff1f4f6), 0, 0, Colour(0xffe5eaee), 1344, 756, false));
        g.fillAll();
        // barra superior
        juce::Path top; top.addRoundedRectangle(12.0f, 14.0f, 1320.0f, 74.0f, 18.0f);
        juce::DropShadow(juce::Colours::black.withAlpha(0.16f), 16, { 0, 5 }).drawForPath(g, top);
        g.setGradientFill(juce::ColourGradient(juce::Colours::white, 0, 14, Colour(0xfff3f6f8), 0, 88, false)); g.fillPath(top);
        g.setColour(Colour(0xffdfe5ea)); g.strokePath(top, juce::PathStrokeType(1.2f));
        // icone de forma de onda + titulo
        juce::Path wave; wave.startNewSubPath(34, 48);
        for (int i = 0; i <= 60; ++i) { const float u = i / 60.0f, e = std::exp(-std::pow((u - 0.45f) * 3.2f, 2));
            wave.lineTo(34 + u * 46, 48 + std::sin(u * 26) * 20 * e); }
        g.setGradientFill(juce::ColourGradient(turq, 34, 0, pink, 80, 0, false));
        g.strokePath(wave, juce::PathStrokeType(3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setGradientFill(juce::ColourGradient(turq, 90, 0, pink, 258, 0, false));
        g.setFont(font(36));
        g.drawText("LOID-TUNE", 88, 24, 200, 50, juce::Justification::centredLeft);
        g.setColour(soft); g.setFont(font(14, false));
        g.drawText("PRESET", 295, 26, 90, 18, juce::Justification::left);
        g.drawText("KEY", 498, 26, 50, 18, juce::Justification::left);
        g.drawText("SCALE", 566, 26, 110, 18, juce::Justification::left);
        // engrenagem
        juce::Path gear; const juce::Point<float> gc(1297, 50);
        for (int i = 0; i < 16; ++i) { const float a = i * juce::MathConstants<float>::twoPi / 16, r = (i % 2) ? 11.0f : 14.0f;
            const float a2 = a + juce::MathConstants<float>::twoPi / 32;
            gear.addTriangle(gc.x, gc.y, gc.x + std::sin(a) * r, gc.y - std::cos(a) * r, gc.x + std::sin(a2) * r, gc.y - std::cos(a2) * r); }
        gear.addEllipse(gc.x - 11, gc.y - 11, 22, 22);
        g.setColour(Colour(0xff9aa5b0)); g.fillPath(gear);
        g.setColour(Colour(0xfff3f6f8)); g.fillEllipse(gc.x - 5, gc.y - 5, 10, 10);
        // paineis (esquerdo e direito, com divisorias anguladas) e area central
        juce::Path center; center.startNewSubPath(268, 134); center.quadraticTo(672, 80, 1076, 134);
        center.lineTo(892, 606); center.lineTo(452, 606); center.closeSubPath();
        g.setGradientFill(juce::ColourGradient(Colour(0xffe9edf0), 0, 110, Colour(0xffdde3e7), 0, 606, false)); g.fillPath(center);
        g.setColour(Colour(0xffcdd5db)); g.strokePath(center, juce::PathStrokeType(1.5f));
        juce::Path left, right;
        left.startNewSubPath(12, 170); left.lineTo(268, 134); left.lineTo(452, 606); left.lineTo(120, 584);
        left.lineTo(76, 540); left.lineTo(12, 330); left.closeSubPath();
        right.startNewSubPath(1332, 170); right.lineTo(1076, 134); right.lineTo(892, 606); right.lineTo(1224, 584);
        right.lineTo(1268, 540); right.lineTo(1332, 330); right.closeSubPath();
        for (auto* pp : { &left, &right }) {
            auto rounded = pp->createPathWithRoundedCorners(34.0f);
            juce::DropShadow(juce::Colours::black.withAlpha(0.14f), 18, { 0, 6 }).drawForPath(g, rounded);
            g.setGradientFill(juce::ColourGradient(juce::Colours::white, 0, 134, Colour(0xfff1f4f6), 0, 606, false)); g.fillPath(rounded);
            g.setColour(Colour(0xffe0e6ea)); g.strokePath(rounded, juce::PathStrokeType(1.5f));
        }
        // mostrador central
        const float cx = 672, cy = 358;
        juce::Path bez; bez.addEllipse(cx - 214, cy - 214, 428, 428);
        juce::DropShadow(juce::Colours::black.withAlpha(0.22f), 22, { 0, 8 }).drawForPath(g, bez);
        g.setGradientFill(juce::ColourGradient(juce::Colours::white, cx - 150, cy - 180, Colour(0xffdde3e8), cx + 150, cy + 190, false)); g.fillPath(bez);
        g.setColour(Colour(0xffe6ebef)); g.fillEllipse(cx - 198, cy - 198, 396, 396);
        g.setGradientFill(juce::ColourGradient(Colour(0xffdfe5e9), cx, cy - 198, Colour(0xfff6f8fa), cx, cy + 198, false)); g.fillEllipse(cx - 198, cy - 198, 396, 396);
        const float a135 = juce::MathConstants<float>::pi * 0.75f;
        juce::Path arc; arc.addCentredArc(cx, cy, 170, 170, 0, -a135, a135, true);
        g.setGradientFill(juce::ColourGradient(turq.withAlpha(0.28f), cx, cy - 170, pink.withAlpha(0.35f), cx, cy + 170, false));
        g.strokePath(arc, juce::PathStrokeType(24.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setGradientFill(juce::ColourGradient(turq.withAlpha(0.55f), cx - 130, cy, pink.withAlpha(0.55f), cx + 130, cy, false));
        g.drawEllipse(cx - 128, cy - 128, 256, 256, 8.0f);
        juce::Path disc; disc.addEllipse(cx - 108, cy - 108, 216, 216);
        juce::DropShadow(juce::Colours::black.withAlpha(0.2f), 16, { 0, 5 }).drawForPath(g, disc);
        g.setGradientFill(juce::ColourGradient(juce::Colours::white, cx - 50, cy - 70, Colour(0xffe3e8ec), cx + 60, cy + 90, true)); g.fillPath(disc);
        g.setColour(soft); g.setFont(font(13, false));
        auto label = [&](const char* t, float ang, float r) {
            g.drawText(t, juce::Rectangle<float>(40, 18).withCentre({ cx + std::sin(ang) * r, cy - std::cos(ang) * r }), juce::Justification::centred); };
        label("0", 0, 150); label("-50", -a135 / 2, 150); label("50", a135 / 2, 150);
        label("-100", -a135, 150); label("+100", a135, 150);
        g.setFont(font(22)); label("-", -a135 - 0.1f, 190); label("+", a135 + 0.1f, 190);
        for (float v : { -100.0f, -50.0f, 0.0f, 50.0f, 100.0f }) {
            const float ang = v / 100 * a135, s = std::sin(ang), c = -std::cos(ang);
            g.setColour(Colour(0xffb4bec8));
            g.drawLine(cx + s * 186, cy + c * 186, cx + s * 205, cy + c * 205, v == 0 ? 1.0f : 2.5f);
        }
        g.setColour(Colour(0xff7d8791)); g.setFont(font(15));
        g.drawText("KEYBOARD", 26, 606, 160, 22, juce::Justification::left);
    }

    // ----- parte que se mexe (30 vezes por segundo) -----
    void drawDynamic(juce::Graphics& g) {
        using namespace ui;
        const float cx = 672, cy = 358, a135 = juce::MathConstants<float>::pi * 0.75f;
        // barras do canto superior direito
        const float lvl = juce::jlimit(0.0f, 1.0f, lvlOut * 2.0f);
        g.setColour(turq.withAlpha(voiced ? 1.0f : 0.5f)); g.fillRoundedRectangle(1190, 38, 44, 7, 3.5f);
        g.setColour(Colour(0xffd3dae0)); g.fillRoundedRectangle(1240, 38, 28, 7, 3.5f);
        g.fillRoundedRectangle(1190, 54, 44, 7, 3.5f);
        g.setColour(pink.withAlpha(0.45f + 0.55f * lvl)); g.fillRoundedRectangle(1237, 54, 30, 7, 3.5f);
        // arco ativo e marcador
        const float ang = juce::jlimit(-100.0f, 100.0f, cents) / 100.0f * a135;
        if (voiced && std::abs(ang) > 0.01f) {
            juce::Path v; v.addCentredArc(cx, cy, 170, 170, 0, juce::jmin(0.0f, ang), juce::jmax(0.0f, ang), true);
            g.setGradientFill(juce::ColourGradient(turq, cx, cy - 170, pink, cx + (ang > 0 ? 120.0f : -120.0f), cy + 150, false));
            g.strokePath(v, juce::PathStrokeType(24.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        juce::Path m; m.addTriangle(-9, -10, 9, -10, 0, 6);
        g.setColour(turq); g.fillPath(m, juce::AffineTransform::translation(0, -(214 + 6.0f)).rotated(ang).translated(cx, cy));
        // forma de onda no centro
        juce::Path w; const float amp = voiced ? 1.0f : 0.18f;
        for (int i = 0; i <= 140; ++i) { const float u = i / 70.0f - 1.0f, e = std::exp(-u * u * 3.2f);
            const float y = std::sin(u * 9.0f + phase) * e * 46 * amp * (0.55f + 0.45f * std::cos(u * 2.6f));
            if (i == 0) w.startNewSubPath(cx + u * 92, cy + y); else w.lineTo(cx + u * 92, cy + y); }
        g.setColour(Colour(0xffcfd7de)); g.drawLine(cx - 92, cy, cx + 92, cy, 1.0f);
        g.setGradientFill(juce::ColourGradient(turq, cx - 92, cy, pink, cx + 92, cy, false));
        g.strokePath(w, juce::PathStrokeType(4.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        // rotulos e valores dos knobs
        struct L { const char* name; Knob* k; float x, y; };
        for (auto& l : { L { "RETUNE", &retune, 160, 339 }, L { "FORMANT", &formant, 244, 540 },
                         L { "VIBRATO", &vibrato, 1186, 339 }, L { "HUMANIZE", &humanize, 1099, 540 } }) {
            const auto name = juce::String(l.name), val = l.k->getTextFromValue(l.k->getValue());
            const auto f1 = font(20), f2 = font(17);
            const float w1 = textWidth(f1, name), w2 = juce::jmax(34.0f, textWidth(f2, val) + 18), total = w1 + 10 + w2, x0 = l.x - total / 2;
            g.setColour(ink); g.setFont(f1); g.drawText(name, juce::Rectangle<float>(x0, l.y - 14, w1 + 2, 28), juce::Justification::centredLeft);
            g.setColour(Colour(0xffe1e7ec)); g.fillRoundedRectangle(x0 + w1 + 10, l.y - 13, w2, 26, 7);
            g.setColour(Colour(0xffcfd7de)); g.drawRoundedRectangle(x0 + w1 + 10, l.y - 13, w2, 26, 7, 1.0f);
            g.setColour(ink); g.setFont(f2); g.drawText(val, juce::Rectangle<float>(x0 + w1 + 10, l.y - 13, w2, 26), juce::Justification::centred);
        }
        drawKeyboard(g);
    }

    void drawKeyboard(juce::Graphics& g) {
        using namespace ui;
        juce::Path box; box.addRoundedRectangle(8.0f, 632.0f, 1328.0f, 140.0f, 8.0f);
        g.setGradientFill(juce::ColourGradient(Colour(0xffc4ccd3), 0, 632, Colour(0xffdfe5e9), 0, 640, false)); g.fillPath(box);
        const int mask = proc.mask.load(), tonic = (int)proc.state.getRawParameterValue("key")->load();
        auto fold = [](int m) { while (m < 41) m += 12; while (m > 106) m -= 12; return m; };
        const int tm = voiced ? fold(juce::roundToInt(tgt)) : -1, dm = voiced ? fold(juce::roundToInt(det)) : -1;
        for (int pass = 0; pass < 2; ++pass)
            for (auto& k : keys) {
                if (k.black != (pass == 1)) continue;
                const int pc = k.midi % 12; const bool inScale = (mask >> pc) & 1;
                Colour fill = k.black ? (inScale ? Colour(0xff4b5158) : Colour(0xff9aa2aa)) : (inScale ? juce::Colours::white : Colour(0xffdde2e6));
                if (inScale && pc == tonic) fill = k.black ? Colour(0xff2fb9c2) : Colour(0xffbdeef1);
                if (k.midi == tm) fill = k.black ? Colour(0xffd96c97) : Colour(0xfff9c3d6);
                g.setColour(fill);
                auto r = k.r.reduced(k.black ? 0.0f : 0.8f, 0.0f);
                juce::Path p; p.addRoundedRectangle(r.getX(), r.getY() - 6, r.getWidth(), r.getHeight() + 6, 4.0f);
                g.fillPath(p);
                g.setColour(k.black ? Colour(0xff2c3136) : Colour(0xffd1d8de)); g.strokePath(p, juce::PathStrokeType(1.0f));
                if (k.midi == dm && dm != tm) { g.setColour(turq); g.fillEllipse(r.getCentreX() - 4, r.getBottom() - 14, 8, 8); }
            }
    }

    LoidTune& proc;
    ui::Look look;
    ui::Knob retune, formant, vibrato, humanize;
    juce::ComboBox presetBox, keyBox, scaleBox;
    juce::TextButton holdBtn { "HOLD" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> keyAtt, scaleAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> holdAtt;
    std::vector<Key> keys;
    juce::Image background;
    bool voiced = false;
    int shownProgram = -1;
    float det = 60, tgt = 60, cents = 0, phase = 0, lvlOut = 0;
};

juce::AudioProcessorEditor* LoidTune::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LoidTune(); }
