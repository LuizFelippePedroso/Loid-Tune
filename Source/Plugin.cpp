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
private:
    loid::Engine engine;
    int program = 0;
};

// Tela simples: lista de presets em cima, controles embaixo.
class Editor : public juce::AudioProcessorEditor {
public:
    explicit Editor(LoidTune& p) : AudioProcessorEditor(p), controls(p) {
        for (int i = 0; i < p.getNumPrograms(); ++i) box.addItem(p.getProgramName(i), i + 1);
        box.setSelectedId(p.getCurrentProgram() + 1, juce::dontSendNotification);
        box.onChange = [this, &p] { p.applyPreset(box.getSelectedId() - 1); };
        addAndMakeVisible(box);
        addAndMakeVisible(controls);
        setSize(520, 420);
    }
    void paint(juce::Graphics& g) override { g.fillAll(juce::Colour(0xff17202b)); }
    void resized() override {
        auto area = getLocalBounds().reduced(8);
        box.setBounds(area.removeFromTop(32));
        area.removeFromTop(8);
        controls.setBounds(area);
    }
private:
    juce::ComboBox box;
    juce::GenericAudioProcessorEditor controls;
};

juce::AudioProcessorEditor* LoidTune::createEditor() { return new Editor(*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LoidTune(); }
