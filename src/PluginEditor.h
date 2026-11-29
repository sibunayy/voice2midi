#pragma once
#include "PluginProcessor.h"
#include <juce_audio_utils/juce_audio_utils.h>

// Dark look with accent arcs on knobs.
class V2mLookAndFeel final : public juce::LookAndFeel_V4 {
public:
    V2mLookAndFeel();
    void drawRotarySlider(juce::Graphics&, int x, int y, int w, int h, float pos,
                          float start, float end, juce::Slider&) override;
};

// Big note readout, cents meter, drift readout, level meter.
class TunerDisplay final : public juce::Component {
public:
    explicit TunerDisplay(Voice2MidiProcessor& p) : proc(p) {}
    void paint(juce::Graphics&) override;
    void refresh();

private:
    Voice2MidiProcessor& proc;
    float sung = -1.0f, cents = 0.0f, drift = 0.0f, level = -120.0f, conf = 0.0f, gateDb = -50.0f;
    int held = -1;
};

class Voice2MidiEditor final : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit Voice2MidiEditor(Voice2MidiProcessor&);
    ~Voice2MidiEditor() override;
    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    struct Item {
        enum Kind { Knob, Choice, Toggle, Action } kind;
        std::unique_ptr<juce::Component> control;
        std::unique_ptr<juce::Label> label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> sAtt;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> cAtt;
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bAtt;
    };
    struct Column {
        juce::String title;
        std::vector<std::unique_ptr<Item>> items;
        juce::Rectangle<int> bounds;
    };

    juce::Slider* addKnob(Column&, const juce::String& id, const juce::String& text);
    juce::ComboBox* addChoice(Column&, const juce::String& id, const juce::String& text);
    juce::Button* addToggle(Column&, const juce::String& id, const juce::String& text);
    juce::Button* addAction(Column&, const juce::String& text, std::function<void()> onClick);
    void layoutColumn(Column&);

    Voice2MidiProcessor& proc;
    V2mLookAndFeel lnf;
    TunerDisplay display;
    std::array<Column, 4> columns;

    juce::Slider *gateKnob = nullptr, *confKnob = nullptr, *velKnob = nullptr, *driftSpeedKnob = nullptr;
    juce::Slider *bendRangeKnob = nullptr, *bendAmountKnob = nullptr, *bendSmoothKnob = nullptr;
    juce::Slider *inversionKnob = nullptr;
    juce::Label customLabel;
    std::array<juce::TextButton, 12> customButtons;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>, 12> customAtts;
    juce::Rectangle<int> customArea;
    juce::TextButton saveTakeButton { "Save debug take" };
    juce::TextButton openTakesButton { "Open folder" };
    juce::Label takeStatus;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Voice2MidiEditor)
};
