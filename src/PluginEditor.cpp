#include "PluginEditor.h"

using namespace juce;

namespace Colours_ {
    const Colour bg      { 0xff14161a };
    const Colour panel   { 0xff1d2026 };
    const Colour edge    { 0xff2b2f37 };
    const Colour text    { 0xffe6e8eb };
    const Colour dim     { 0xff8a919c };
    const Colour accent  { 0xff4fd1c5 };
    const Colour warm    { 0xfff6ad55 };
    const Colour bad     { 0xfff56565 };
}
using namespace Colours_;

static String noteName(int n) {
    if (n < 0) return "--";
    return String(v2m::keyNames()[n % 12]) + String(n / 12 - 1); // MIDI 60 = C4
}

// ---------------------------------------------------------------- look and feel
V2mLookAndFeel::V2mLookAndFeel() {
    setColour(ResizableWindow::backgroundColourId, bg);
    setColour(Slider::textBoxTextColourId, text);
    setColour(Slider::textBoxOutlineColourId, Colours::transparentBlack);
    setColour(Slider::textBoxBackgroundColourId, Colours::transparentBlack);
    setColour(Slider::textBoxHighlightColourId, accent.withAlpha(0.4f));
    setColour(Label::outlineColourId, Colours::transparentBlack);
    setColour(TextEditor::outlineColourId, Colours::transparentBlack);
    setColour(TextEditor::focusedOutlineColourId, accent);
    setColour(Slider::rotarySliderFillColourId, accent);
    setColour(Slider::rotarySliderOutlineColourId, edge);
    setColour(Label::textColourId, dim);
    setColour(ComboBox::backgroundColourId, panel.brighter(0.08f));
    setColour(ComboBox::outlineColourId, edge);
    setColour(ComboBox::textColourId, text);
    setColour(ComboBox::arrowColourId, dim);
    setColour(PopupMenu::backgroundColourId, panel);
    setColour(PopupMenu::highlightedBackgroundColourId, accent.withAlpha(0.3f));
    setColour(ToggleButton::textColourId, text);
    setColour(ToggleButton::tickColourId, accent);
    setColour(ToggleButton::tickDisabledColourId, dim);
    setColour(TextButton::buttonColourId, panel.brighter(0.08f));
    setColour(TextButton::buttonOnColourId, accent.withAlpha(0.75f));
    setColour(TextButton::textColourOffId, dim);
    setColour(TextButton::textColourOnId, bg);
}

void V2mLookAndFeel::drawRotarySlider(Graphics& g, int x, int y, int w, int h, float pos,
                                      float start, float end, Slider& s) {
    const auto area = Rectangle<int>(x, y, w, h).toFloat().reduced(6.0f);
    const float r = jmin(area.getWidth(), area.getHeight()) * 0.5f;
    const auto c = area.getCentre();
    const float angle = start + pos * (end - start);
    const float alpha = s.isEnabled() ? 1.0f : 0.35f;

    Path track; track.addCentredArc(c.x, c.y, r, r, 0.0f, start, end, true);
    g.setColour(edge.withMultipliedAlpha(alpha));
    g.strokePath(track, PathStrokeType(4.0f, PathStrokeType::curved, PathStrokeType::rounded));

    Path value; value.addCentredArc(c.x, c.y, r, r, 0.0f, start, angle, true);
    g.setColour(accent.withMultipliedAlpha(alpha));
    g.strokePath(value, PathStrokeType(4.0f, PathStrokeType::curved, PathStrokeType::rounded));

    const Point<float> tip(c.x + (r - 8.0f) * std::sin(angle), c.y - (r - 8.0f) * std::cos(angle));
    g.setColour(text.withMultipliedAlpha(alpha));
    g.drawLine(Line<float>(c, tip), 2.0f);
}

// ---------------------------------------------------------------- tuner display
void TunerDisplay::refresh() {
    auto& m = proc.engine.meters;
    sung = m.sungNote.load();
    held = m.heldNote.load();
    cents = m.centsOff.load();
    drift = m.driftCents.load();
    level = m.levelDb.load();
    conf = m.confidence.load();
    const bool adv = proc.apvts.getRawParameterValue(ParamID::advanced)->load() > 0.5f;
    gateDb = adv ? proc.apvts.getRawParameterValue(ParamID::gate)->load()
                 : -30.0f - 40.0f * proc.apvts.getRawParameterValue(ParamID::sensitivity)->load();
    repaint();
}

void TunerDisplay::paint(Graphics& g) {
    auto b = getLocalBounds().toFloat();
    g.setColour(panel);
    g.fillRoundedRectangle(b, 10.0f);
    g.setColour(edge);
    g.drawRoundedRectangle(b.reduced(0.5f), 10.0f, 1.0f);

    auto area = getLocalBounds().reduced(18, 14);

    // Left: held note name and sung pitch.
    auto left = area.removeFromLeft(220);
    g.setColour(held >= 0 ? text : dim);
    g.setFont(FontOptions(72.0f, Font::bold));
    g.drawText(noteName(held), left.removeFromTop(90), Justification::centredLeft);
    g.setFont(FontOptions(14.0f));
    g.setColour(dim);
    const String sungText = sung >= 0 ? "Sung: " + noteName((int) std::lround(sung)) + String::formatted("  %+.0f ct", (sung - std::round(sung)) * 100.0f)
                                      : "Sung: -";
    g.drawText(sungText, left.removeFromTop(22), Justification::centredLeft);
    g.drawText(String::formatted("Drift: %+.1f ct", drift), left.removeFromTop(22), Justification::centredLeft);

    // Right: input level meter with gate line.
    auto right = area.removeFromRight(70);
    g.setFont(FontOptions(12.0f));
    g.drawText("INPUT", right.removeFromTop(16), Justification::centred);
    auto meter = right.reduced(22, 4).toFloat();
    g.setColour(bg);
    g.fillRoundedRectangle(meter, 3.0f);
    auto toY = [&](float db) { return jmap(jlimit(-80.0f, 0.0f, db), -80.0f, 0.0f, meter.getBottom(), meter.getY()); };
    const float ly = toY(level);
    g.setColour(level > gateDb ? accent : dim);
    g.fillRoundedRectangle(meter.withTop(ly), 3.0f);
    g.setColour(warm);
    g.drawLine(meter.getX() - 6, toY(gateDb), meter.getRight() + 6, toY(gateDb), 2.0f);

    // Centre: cents meter (flat <- 0 -> sharp) and confidence.
    area.removeFromLeft(10); area.removeFromRight(16);
    auto top = area.removeFromTop(24);
    g.setColour(dim);
    g.setFont(FontOptions(13.0f));
    g.drawText("FLAT", top, Justification::centredLeft);
    g.drawText("SHARP", top, Justification::centredRight);
    g.drawText("in tune", top, Justification::centred);

    auto bar = area.removeFromTop(46).toFloat().reduced(0, 8);
    g.setColour(bg);
    g.fillRoundedRectangle(bar, 6.0f);
    const float cx = bar.getCentreX();
    g.setColour(edge);
    for (int k = -50; k <= 50; k += 10) {
        const float x = jmap((float) k, -50.0f, 50.0f, bar.getX() + 6, bar.getRight() - 6);
        g.drawLine(x, bar.getY() + (k == 0 ? 2.0f : 10.0f), x, bar.getBottom() - (k == 0 ? 2.0f : 10.0f), k == 0 ? 2.0f : 1.0f);
    }
    if (held >= 0 && sung >= 0) {
        const float cl = jlimit(-50.0f, 50.0f, cents);
        const float x = jmap(cl, -50.0f, 50.0f, bar.getX() + 6, bar.getRight() - 6);
        const Colour col = std::abs(cl) < 10.0f ? accent : (std::abs(cl) < 30.0f ? warm : bad);
        g.setColour(col);
        g.fillRoundedRectangle(Rectangle<float>(x - 4, bar.getY() - 4, 8, bar.getHeight() + 8), 3.0f);
        g.setColour(text);
        g.setFont(FontOptions(13.0f));
        g.drawText(String::formatted("%+.0f ct", cents), Rectangle<float>(cx - 50, bar.getBottom() + 4, 100, 18), Justification::centred);
    }
    area.removeFromTop(24);
    auto confRow = area.removeFromTop(20);
    g.setColour(dim);
    g.setFont(FontOptions(12.0f));
    g.drawText("PITCH CONFIDENCE", confRow.removeFromLeft(130), Justification::centredLeft);
    auto cb = confRow.toFloat().reduced(0, 6);
    g.setColour(bg);
    g.fillRoundedRectangle(cb, 3.0f);
    g.setColour(accent.withAlpha(0.8f));
    g.fillRoundedRectangle(cb.withWidth(cb.getWidth() * jlimit(0.0f, 1.0f, conf)), 3.0f);
}

// ---------------------------------------------------------------- editor
Voice2MidiEditor::Voice2MidiEditor(Voice2MidiProcessor& p)
    : AudioProcessorEditor(&p), proc(p), display(p) {
    setLookAndFeel(&lnf);
    addAndMakeVisible(display);

    auto& in = columns[0];  in.title = "INPUT";
    auto& sc = columns[1];  sc.title = "NOTES & SCALE";
    auto& dr = columns[2];  dr.title = "DRIFT & PITCH BEND";
    auto& out = columns[3]; out.title = "OUTPUT";

    addKnob(in, ParamID::sensitivity, "Sensitivity");
    addKnob(in, ParamID::inputGain, "Input Gain");
    addKnob(in, ParamID::lowest, "Lowest Pitch");
    addKnob(in, ParamID::highest, "Highest Pitch");
    addToggle(in, ParamID::advanced, "Advanced gate");
    gateKnob = addKnob(in, ParamID::gate, "Gate");
    confKnob = addKnob(in, ParamID::confidence, "Confidence");
    addKnob(in, ParamID::minNote, "Min Length");
    addKnob(in, ParamID::release, "Release Hold");

    addChoice(sc, ParamID::key, "Key");
    addChoice(sc, ParamID::scale, "Scale");
    addKnob(sc, ParamID::snap, "Snap Strength");
    addKnob(sc, ParamID::hysteresis, "Note Hold");
    addKnob(sc, ParamID::changeTime, "Change Time");
    addKnob(sc, ParamID::settle, "Attack Settle");
    addToggle(sc, ParamID::retrigger, "Retrigger on attack");

    addToggle(dr, ParamID::driftOn, "Drift compensation");
    driftSpeedKnob = addKnob(dr, ParamID::driftSpeed, "Drift Speed");
    addAction(dr, "Reset drift", [this] { proc.engine.requestDriftReset(); });
    addToggle(dr, ParamID::bendOn, "Pitch bend output");
    bendRangeKnob = addKnob(dr, ParamID::bendRange, "Bend Range");
    bendAmountKnob = addKnob(dr, ParamID::bendAmount, "Bend Amount");
    bendSmoothKnob = addKnob(dr, ParamID::bendSmooth, "Smoothing");
    addToggle(dr, ParamID::passAudio, "Pass audio through");
    addToggle(dr, ParamID::reportLatency, "Report latency to host");

    addChoice(out, ParamID::chord, "Chord");
    inversionKnob = addKnob(out, ParamID::inversion, "Inversion");
    addKnob(out, ParamID::octave, "Octave");
    addKnob(out, ParamID::transpose, "Transpose");
    addKnob(out, ParamID::channel, "MIDI Channel");
    addChoice(out, ParamID::velMode, "Velocity");
    velKnob = addKnob(out, ParamID::velocity, "Fixed Velocity");
    addToggle(out, ParamID::openVoicing, "Open voicing");
    addToggle(out, ParamID::legato, "Legato");

    customLabel.setText("Custom scale notes", dontSendNotification);
    customLabel.setFont(FontOptions(12.0f));
    addAndMakeVisible(customLabel);
    for (int pc = 0; pc < 12; ++pc) {
        auto& b = customButtons[(size_t) pc];
        b.setButtonText(v2m::keyNames()[pc]);
        b.setClickingTogglesState(true);
        addAndMakeVisible(b);
        customAtts[(size_t) pc] = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment>(proc.apvts, ParamID::custom(pc), b);
    }

    saveTakeButton.setTooltip("Saves the last 30 seconds of input, analysis and MIDI to Documents/Voice2Midi/Debug Takes.");
    saveTakeButton.onClick = [this] {
        const auto wav = proc.saveDebugTake();
        if (wav == File {}) {
            takeStatus.setText("Could not save the debug take.", dontSendNotification);
        } else {
            takeStatus.setText("Saved " + wav.getFileName() + " (last 30 s)", dontSendNotification);
        }
    };
    openTakesButton.onClick = [] {
        auto dir = Voice2MidiProcessor::debugTakeFolder();
        dir.createDirectory();
        dir.startAsProcess();
    };
    takeStatus.setFont(FontOptions(12.0f));
    takeStatus.setJustificationType(Justification::centredRight);
    takeStatus.setColour(Label::textColourId, dim);
    addAndMakeVisible(saveTakeButton);
    addAndMakeVisible(openTakesButton);
    addAndMakeVisible(takeStatus);

    setSize(1060, 760);
    startTimerHz(30);
}

Voice2MidiEditor::~Voice2MidiEditor() {
    stopTimer();
    setLookAndFeel(nullptr);
}

Slider* Voice2MidiEditor::addKnob(Column& col, const String& id, const String& text) {
    auto item = std::make_unique<Item>();
    item->kind = Item::Knob;
    auto s = std::make_unique<Slider>(Slider::RotaryHorizontalVerticalDrag, Slider::TextBoxBelow);
    s->setTextBoxStyle(Slider::TextBoxBelow, false, 80, 16);
    s->setPopupDisplayEnabled(false, false, this);
    s->setColour(Slider::textBoxOutlineColourId, Colours::transparentBlack);
    s->setColour(Slider::textBoxBackgroundColourId, Colours::transparentBlack);
    item->sAtt = std::make_unique<AudioProcessorValueTreeState::SliderAttachment>(proc.apvts, id, *s);
    item->label = std::make_unique<Label>(String(), text);
    item->label->setJustificationType(Justification::centred);
    item->label->setFont(FontOptions(12.0f));
    addAndMakeVisible(*s);
    addAndMakeVisible(*item->label);
    auto* raw = s.get();
    item->control = std::move(s);
    col.items.push_back(std::move(item));
    return raw;
}

ComboBox* Voice2MidiEditor::addChoice(Column& col, const String& id, const String& text) {
    auto item = std::make_unique<Item>();
    item->kind = Item::Choice;
    auto c = std::make_unique<ComboBox>();
    if (auto* param = dynamic_cast<AudioParameterChoice*>(proc.apvts.getParameter(id)))
        c->addItemList(param->choices, 1);
    item->cAtt = std::make_unique<AudioProcessorValueTreeState::ComboBoxAttachment>(proc.apvts, id, *c);
    item->label = std::make_unique<Label>(String(), text);
    item->label->setFont(FontOptions(12.0f));
    addAndMakeVisible(*c);
    addAndMakeVisible(*item->label);
    auto* raw = c.get();
    item->control = std::move(c);
    col.items.push_back(std::move(item));
    return raw;
}

Button* Voice2MidiEditor::addToggle(Column& col, const String& id, const String& text) {
    auto item = std::make_unique<Item>();
    item->kind = Item::Toggle;
    auto b = std::make_unique<ToggleButton>(text);
    item->bAtt = std::make_unique<AudioProcessorValueTreeState::ButtonAttachment>(proc.apvts, id, *b);
    addAndMakeVisible(*b);
    auto* raw = b.get();
    item->control = std::move(b);
    col.items.push_back(std::move(item));
    return raw;
}

Button* Voice2MidiEditor::addAction(Column& col, const String& text, std::function<void()> onClick) {
    auto item = std::make_unique<Item>();
    item->kind = Item::Action;
    auto b = std::make_unique<TextButton>(text);
    b->onClick = std::move(onClick);
    addAndMakeVisible(*b);
    auto* raw = b.get();
    item->control = std::move(b);
    col.items.push_back(std::move(item));
    return raw;
}

void Voice2MidiEditor::paint(Graphics& g) {
    g.fillAll(bg);
    g.setColour(text);
    g.setFont(FontOptions(18.0f, Font::bold));
    g.drawText("VOICE2MIDI", 20, 10, 200, 24, Justification::centredLeft);
    g.setColour(dim);
    g.setFont(FontOptions(12.0f));
    g.drawText("Sing in. MIDI out.", 140, 10, 200, 24, Justification::centredLeft);

    for (auto& col : columns) {
        g.setColour(panel);
        g.fillRoundedRectangle(col.bounds.toFloat(), 10.0f);
        g.setColour(edge);
        g.drawRoundedRectangle(col.bounds.toFloat().reduced(0.5f), 10.0f, 1.0f);
        g.setColour(dim);
        g.setFont(FontOptions(12.0f, Font::bold));
        g.drawText(col.title, col.bounds.reduced(14, 8).removeFromTop(18), Justification::centredLeft);
    }
}

void Voice2MidiEditor::layoutColumn(Column& col) {
    auto area = col.bounds.reduced(12, 8);
    area.removeFromTop(24);
    const int knobW = area.getWidth() / 2, knobH = 90;
    int knobSlot = 0;
    Rectangle<int> knobRow;
    for (auto& item : col.items) {
        if (item->kind == Item::Knob) {
            if (knobSlot == 0) knobRow = area.removeFromTop(knobH);
            auto cell = knobSlot == 0 ? knobRow.removeFromLeft(knobW) : knobRow;
            item->label->setBounds(cell.removeFromBottom(16));
            item->control->setBounds(cell);
            knobSlot = (knobSlot + 1) % 2;
            continue;
        }
        knobSlot = 0;
        if (item->kind == Item::Choice) {
            item->label->setBounds(area.removeFromTop(16));
            item->control->setBounds(area.removeFromTop(26));
            area.removeFromTop(6);
        } else if (item->kind == Item::Toggle) {
            item->control->setBounds(area.removeFromTop(26));
        } else {
            item->control->setBounds(area.removeFromTop(28).reduced(0, 2));
            area.removeFromTop(4);
        }
    }
    if (&col == &columns[1]) customArea = area;
}

void Voice2MidiEditor::resized() {
    auto area = getLocalBounds().reduced(16);
    {
        auto top = area.removeFromTop(28);
        openTakesButton.setBounds(top.removeFromRight(100).reduced(0, 2));
        top.removeFromRight(6);
        saveTakeButton.setBounds(top.removeFromRight(130).reduced(0, 2));
        top.removeFromRight(8);
        takeStatus.setBounds(top.removeFromRight(320));
    }
    display.setBounds(area.removeFromTop(170));
    area.removeFromTop(12);
    const int gap = 12;
    const int colW = (area.getWidth() - 3 * gap) / 4;
    for (size_t k = 0; k < columns.size(); ++k) {
        columns[k].bounds = area.removeFromLeft(colW);
        area.removeFromLeft(gap);
        layoutColumn(columns[k]);
    }
    // Custom scale buttons under the scale column items.
    auto c = customArea.reduced(0, 4);
    customLabel.setBounds(c.removeFromTop(18));
    const int bw = c.getWidth() / 6;
    for (int row = 0; row < 2; ++row) {
        auto r = c.removeFromTop(26);
        for (int k = 0; k < 6; ++k) customButtons[(size_t) (row * 6 + k)].setBounds(r.removeFromLeft(bw).reduced(2));
        c.removeFromTop(2);
    }
}

void Voice2MidiEditor::timerCallback() {
    display.refresh();
    auto on = [this](const char* id) { return proc.apvts.getRawParameterValue(id)->load() > 0.5f; };
    const bool adv = on(ParamID::advanced);
    gateKnob->setEnabled(adv);
    confKnob->setEnabled(adv);
    velKnob->setEnabled((int) proc.apvts.getRawParameterValue(ParamID::velMode)->load() == 1);
    driftSpeedKnob->setEnabled(on(ParamID::driftOn));
    const bool bend = on(ParamID::bendOn);
    bendRangeKnob->setEnabled(bend);
    bendAmountKnob->setEnabled(bend);
    bendSmoothKnob->setEnabled(bend);
    inversionKnob->setEnabled((int) proc.apvts.getRawParameterValue(ParamID::chord)->load() != 0);
    const bool custom = (int) proc.apvts.getRawParameterValue(ParamID::scale)->load() == (int) v2m::ScaleType::Custom;
    for (auto& b : customButtons) b.setEnabled(custom);
    customLabel.setEnabled(custom);
}
